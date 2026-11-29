#include "core/Engine.hpp"

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstring>
#include <sys/stat.h>
#include <unistd.h>

#include "doc/checkpointer.hpp"
#include "doc/compactor.hpp"
#include "doc/posix_io.hpp"
#include "lz4/lz4.h"
#include "tiles/CompressedArena.hpp"
#include "tiles/TileConstants.hpp"

namespace esquisse {

namespace {

constexpr const char* kJournalFileName = "journal.bin";
constexpr const char* kUndoPackFileName = "undo.pack";
constexpr const char* kDefaultTilePackFileName = "tiles.pack";

constexpr std::uint8_t kUndoTagEmpty = 0;
constexpr std::uint8_t kUndoTagUniform = 1;
constexpr std::uint8_t kUndoTagCompressed = 2;
constexpr std::uint8_t kUndoTagRaw = 3;

bool ensureDirRecursive(const std::string& path) {
    if (path.empty()) {
        return false;
    }
    std::string cur;
    cur.reserve(path.size());
    for (std::size_t i = 0; i < path.size(); ++i) {
        cur.push_back(path[i]);
        if (path[i] == '/' || i + 1 == path.size()) {
            if (cur == "/") {
                continue;
            }
            if (::mkdir(cur.c_str(), 0755) != 0 && errno != EEXIST) {
                return false;
            }
        }
    }
    struct stat st {};
    if (::stat(path.c_str(), &st) != 0) {
        return false;
    }
    return S_ISDIR(st.st_mode);
}

bool fileExists(const std::string& path) {
    struct stat st {};
    return ::stat(path.c_str(), &st) == 0;
}

std::uint16_t keyLayerId(TileKey key) noexcept {
    return static_cast<std::uint16_t>((key >> 32) & 0xFFFFu);
}

std::uint16_t keyTx(TileKey key) noexcept {
    return static_cast<std::uint16_t>((key >> 16) & 0xFFFFu);
}

std::uint16_t keyTy(TileKey key) noexcept {
    return static_cast<std::uint16_t>(key & 0xFFFFu);
}

bool isAllZero(const std::uint8_t* pixels) noexcept {
    for (std::size_t i = 0; i < kTileBytes; i += 4) {
        std::uint32_t v = 0;
        std::memcpy(&v, pixels + i, sizeof(v));
        if (v != 0u) {
            return false;
        }
    }
    return true;
}

bool isUniform(const std::uint8_t* pixels, std::uint32_t& outColor) noexcept {
    std::uint32_t first = 0;
    std::memcpy(&first, pixels, sizeof(first));
    for (std::size_t i = 4; i < kTileBytes; i += 4) {
        std::uint32_t v = 0;
        std::memcpy(&v, pixels + i, sizeof(v));
        if (v != first) {
            return false;
        }
    }
    outColor = first;
    return true;
}

void fillUniform(std::uint8_t* out, std::uint32_t color) noexcept {
    for (std::size_t i = 0; i < kTileBytes; i += 4) {
        std::memcpy(out + i, &color, sizeof(color));
    }
}

void transformPoint(const float m[9], float sx, float sy, float& cx, float& cy) noexcept {
    const float w = m[6] * sx + m[7] * sy + m[8];
    const float invW = (std::abs(w) > 1e-6f) ? (1.0f / w) : 1.0f;
    cx = (m[0] * sx + m[1] * sy + m[2]) * invW;
    cy = (m[3] * sx + m[4] * sy + m[5]) * invW;
}

bool isFiniteRawSample(const es_raw_sample& s) noexcept {
    return std::isfinite(s.sx) && std::isfinite(s.sy) && std::isfinite(s.t_ms) &&
           std::isfinite(s.pressure) && std::isfinite(s.touch_major) &&
           std::isfinite(s.tilt) && std::isfinite(s.orientation);
}

RawSample toInternalRaw(const es_raw_sample& s) noexcept {
    return RawSample{s.sx, s.sy, s.t_ms, s.pressure, s.touch_major, s.tilt, s.orientation};
}

BrushSample toBrushSample(const StrokeSample& s) noexcept {
    return BrushSample{s.x, s.y, s.t, s.pressure, s.tilt, s.orientation};
}

StrokeStyle makeStrokeStyle(const BrushParams& params, std::uint32_t color, float opacity) noexcept {
    StrokeStyle style;
    style.rgba = color;
    style.opacity = opacity;
    style.erase = params.erase;
    style.hardness = params.hardness;
    style.grainStrength = params.grainStrength;
    return style;
}

} // namespace

Engine::Engine(const es_config& cfg, RenderBackend* backend)
    : cfg_(cfg),
      backend_(backend),
      tilesX_(static_cast<std::uint16_t>((cfg.canvas_w + kTileWidth - 1u) / kTileWidth)),
      tilesY_(static_cast<std::uint16_t>((cfg.canvas_h + kTileHeight - 1u) / kTileHeight)),
      scratchTileA_(kTileBytes, 0),
      scratchTileB_(kTileBytes, 0),
      scratchCompress_(CompressedArena::kClassSizes[4], 0) {
}

Engine::~Engine() {
    // Destruction sans es_doc_close : ferme les descripteurs sans écrire de checkpoint,
    // afin de préserver la sémantique de récupération après arrêt brutal.
    resetDocumentState();
}

int Engine::docStatusToEs(DocStatus s) const noexcept {
    switch (s) {
    case DocStatus::Ok:
        return ES_OK;
    case DocStatus::MemoryError:
        return ES_ERR_MEMORY;
    case DocStatus::IoError:
    case DocStatus::NotFound:
        return ES_ERR_IO;
    case DocStatus::Corrupted:
        return ES_ERR_CORRUPTED;
    case DocStatus::InvalidArgument:
        return ES_ERR_ARGUMENT;
    case DocStatus::UnsupportedVersion:
        return ES_ERR_UNSUPPORTED;
    }
    return ES_ERR_STATE;
}

bool Engine::backendReady() const noexcept {
    return backend_ != nullptr && backend_->ready();
}

int Engine::findLayerIndex(std::uint32_t id) const noexcept {
    for (std::size_t i = 0; i < layers_.size(); ++i) {
        if (layers_[i].id == id) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

bool Engine::hasMultiplyAbove(int layerIndex) const noexcept {
    for (std::size_t i = static_cast<std::size_t>(layerIndex) + 1; i < layers_.size(); ++i) {
        if (layers_[i].blend_mode != ES_BLEND_NORMAL) {
            return true;
        }
    }
    return false;
}

void Engine::renumberLayers() noexcept {
    for (std::size_t i = 0; i < layers_.size(); ++i) {
        layers_[i].order = static_cast<std::int32_t>(i);
    }
}

void Engine::resetDocumentState() noexcept {
    atomicTileStore_.store(nullptr, std::memory_order_release);
    tileStore_.reset();
    tilesPack_.close();
    undoPack_.close();
    journal_.close();

    docOpen_ = false;
    docDir_.clear();
    committedState_ = DocState{};
    layers_.clear();
    nextLayerId_ = 1;
    activeLayerId_ = 1;
    nextSeq_ = 1;
    lastCompletedSeq_ = 0;
    strokesSinceCheckpoint_ = 0;
    dirtyKeys_.clear();
    deferredReplay_.clear();

    strokeActive_ = false;
    input_.end();
    strokeHadAdd_ = false;
    strokeBounds_ = CanvasRect{};
    strokeFrameDirty_ = CanvasRect{};
    strokePrevScreenOnlyBounds_ = CanvasRect{};
    strokeProvisionalDabs_.clear();

    readbackQueue_.clear();
    pendingCountPerKey_.clear();
    pendingUndoEntries_.clear();
    nextUndoEntryId_ = 1;
    undoStack_.clear();
    redoStack_.clear();
    undoRamBytesCur_ = 0;
    undoRamBytesAtomic_.store(0, std::memory_order_relaxed);
    readbackPendingAtomic_.store(0, std::memory_order_relaxed);
}

int Engine::openDocument(const char* dir) {
    if (dir == nullptr || dir[0] == '\0') {
        return ES_ERR_ARGUMENT;
    }
    if (docOpen_) {
        return ES_ERR_STATE;
    }
    if (!ensureDirRecursive(dir)) {
        return ES_ERR_IO;
    }

    docDir_ = dir;

    const std::size_t budget = static_cast<std::size_t>(cfg_.budget_bytes);
    const std::size_t rawPoolSlots = std::max<std::size_t>(1, (budget * 52u) / (100u * kTileBytes));
    const std::size_t poolSlots = std::min<std::size_t>(rawPoolSlots, 256u);
    const std::size_t rawArenaBytes = std::max<std::size_t>(256u * 1024u, (budget * 32u) / 100u);
    const std::size_t arenaBytes = std::min<std::size_t>(rawArenaBytes, 32u * 1024u * 1024u);

    const std::string statePath = detail::joinPath(docDir_, kStateFileName);
    const bool hasExistingState = fileExists(statePath);

    std::vector<JournalRecord> pendingJournal;
    if (!hasExistingState) {
        DocState initial;
        initial.canvas_width = cfg_.canvas_w;
        initial.canvas_height = cfg_.canvas_h;
        initial.layers = {LayerState{1u, 0, 1.0f, ES_BLEND_NORMAL, true, false, false}};
        initial.seq = 0;
        initial.pack_filename = kDefaultTilePackFileName;

        const DocStatus st = saveDocStateAtomic(docDir_, initial);
        if (st != DocStatus::Ok) {
            resetDocumentState();
            return docStatusToEs(st);
        }
        committedState_ = std::move(initial);
        layers_ = committedState_.layers;
        nextLayerId_ = 2;
        activeLayerId_ = 1;
        lastCompletedSeq_ = 0;
        nextSeq_ = 1;
    } else {
        OpenDocumentResult res = ::esquisse::openDocument(docDir_);
        if (res.status != DocStatus::Ok) {
            resetDocumentState();
            return docStatusToEs(res.status);
        }
        if (res.state.canvas_width != cfg_.canvas_w ||
            res.state.canvas_height != cfg_.canvas_h ||
            res.state.layers.empty()) {
            resetDocumentState();
            return ES_ERR_CORRUPTED;
        }
        committedState_ = std::move(res.state);
        pendingJournal = std::move(res.pending_journal);

        layers_ = committedState_.layers;
        std::sort(layers_.begin(), layers_.end(), [](const LayerState& a, const LayerState& b) {
            return a.order < b.order;
        });
        renumberLayers();

        std::uint32_t maxLayerId = 0;
        for (const auto& l : layers_) {
            if (l.id == 0 || l.id > 0xFFFFu) {
                resetDocumentState();
                return ES_ERR_CORRUPTED;
            }
            maxLayerId = std::max(maxLayerId, l.id);
        }
        nextLayerId_ = maxLayerId + 1u;
        activeLayerId_ = layers_.back().id;
        lastCompletedSeq_ = committedState_.seq;

        std::uint64_t maxJournalSeq = committedState_.seq;
        if (!pendingJournal.empty()) {
            maxJournalSeq = std::max(maxJournalSeq, pendingJournal.back().seq);
        }
        nextSeq_ = maxJournalSeq + 1u;
    }

    const std::string packName = committedState_.pack_filename.empty()
        ? std::string(kDefaultTilePackFileName)
        : committedState_.pack_filename;
    const std::string packPath = detail::joinPath(docDir_, packName);
    if (tilesPack_.open(packPath) != DocStatus::Ok) {
        resetDocumentState();
        return ES_ERR_IO;
    }
    if (undoPack_.open(detail::joinPath(docDir_, kUndoPackFileName)) != DocStatus::Ok) {
        resetDocumentState();
        return ES_ERR_IO;
    }
    const DocStatus jStatus = journal_.open(detail::joinPath(docDir_, kJournalFileName));
    if (jStatus != DocStatus::Ok) {
        resetDocumentState();
        return docStatusToEs(jStatus);
    }

    tileStore_ = std::make_unique<TileStore>(poolSlots, arenaBytes, &tilesPack_);
    atomicTileStore_.store(tileStore_.get(), std::memory_order_release);

    // Recharge les tuiles indexées par state.bin dans le magasin.
    std::vector<std::uint8_t> block;
    for (const auto& [key, handle] : committedState_.tile_index) {
        if (!tilesPack_.get(handle, block) ||
            !CompressedArena::decompressPayload(block, scratchTileA_.data())) {
            resetDocumentState();
            return ES_ERR_CORRUPTED;
        }
        tileStore_->write(key, scratchTileA_.data());
    }

    // Recharge l'index d'historique antérieur au checkpoint (déjà dans undo.pack).
    for (const auto& idxEntry : committedState_.undo_history) {
        UndoEntry entry;
        entry.spilled = true;
        entry.ramBytes = 0;
        entry.tiles.reserve(idxEntry.tiles.size());
        for (const auto& ref : idxEntry.tiles) {
            UndoTileSnapshot snap;
            snap.key = ref.key;
            snap.kind = UndoTileSnapshot::Kind::Spilled;
            snap.coldHandle = ref.handle;
            entry.tiles.push_back(snap);
        }
        undoStack_.push_back(std::move(entry));
    }
    while (undoStack_.size() > kMaxUndoSteps) {
        undoStack_.pop_front();
    }

    docOpen_ = true;

    if (backendReady()) {
        uploadActiveLayerToBackend(true);
        rebuildAllComposites();
        if (!pendingJournal.empty()) {
            const int replayRc = replayJournal(pendingJournal);
            if (replayRc != ES_OK) {
                resetDocumentState();
                return replayRc;
            }
            uploadActiveLayerToBackend(true);
            rebuildAllComposites();
        }
    } else if (!pendingJournal.empty()) {
        deferredReplay_ = std::move(pendingJournal);
    }

    return ES_OK;
}

int Engine::appendJournal(RecordType type, const std::vector<std::uint8_t>& payload, std::uint64_t* outSeq) {
    const std::uint64_t seq = nextSeq_;
    const DocStatus st = journal_.append(type, seq, payload);
    if (st != DocStatus::Ok) {
        return docStatusToEs(st);
    }
    nextSeq_ = seq + 1u;
    if (outSeq != nullptr) {
        *outSeq = seq;
    }
    return ES_OK;
}

CanvasRect Engine::computeDabBounds(const Dab* dabs, int n) const noexcept {
    if (dabs == nullptr || n <= 0) {
        return CanvasRect{};
    }
    int x0 = static_cast<int>(cfg_.canvas_w);
    int y0 = static_cast<int>(cfg_.canvas_h);
    int x1 = 0;
    int y1 = 0;
    for (int i = 0; i < n; ++i) {
        const float r = std::max(1.0f, dabs[i].radius) + 2.0f;
        const int dx0 = static_cast<int>(std::floor(dabs[i].x - r));
        const int dy0 = static_cast<int>(std::floor(dabs[i].y - r));
        const int dx1 = static_cast<int>(std::ceil(dabs[i].x + r));
        const int dy1 = static_cast<int>(std::ceil(dabs[i].y + r));
        x0 = std::min(x0, dx0);
        y0 = std::min(y0, dy0);
        x1 = std::max(x1, dx1);
        y1 = std::max(y1, dy1);
    }
    return clipToCanvas(CanvasRect{x0, y0, x1, y1});
}

CanvasRect Engine::unionRect(const CanvasRect& a, const CanvasRect& b) noexcept {
    if (a.empty()) {
        return b;
    }
    if (b.empty()) {
        return a;
    }
    return CanvasRect{
        std::min(a.x0, b.x0),
        std::min(a.y0, b.y0),
        std::max(a.x1, b.x1),
        std::max(a.y1, b.y1)
    };
}

CanvasRect Engine::clipToCanvas(const CanvasRect& r) const noexcept {
    const int cw = static_cast<int>(cfg_.canvas_w);
    const int ch = static_cast<int>(cfg_.canvas_h);
    const int x0 = std::clamp(r.x0, 0, cw);
    const int y0 = std::clamp(r.y0, 0, ch);
    const int x1 = std::clamp(r.x1, 0, cw);
    const int y1 = std::clamp(r.y1, 0, ch);
    if (x1 <= x0 || y1 <= y0) {
        return CanvasRect{};
    }
    return CanvasRect{x0, y0, x1, y1};
}

void Engine::enqueueTileReadback(TileKey key, std::uint64_t undoEntryId, ReadbackTicket ticket) {
    tileStore_->markGpuPending(key);
    ++pendingCountPerKey_[key];
    readbackQueue_.push_back(ReadbackItem{ticket, key, undoEntryId});
    readbackPendingAtomic_.store(static_cast<std::uint32_t>(readbackQueue_.size()), std::memory_order_relaxed);
}

Engine::UndoTileSnapshot Engine::captureSnapshotFromStore(TileKey key) {
    UndoTileSnapshot snap;
    snap.key = key;
    tileStore_->read(key, scratchTileA_.data());

    if (isAllZero(scratchTileA_.data())) {
        snap.kind = UndoTileSnapshot::Kind::Empty;
        return snap;
    }

    std::uint32_t uniformColor = 0;
    if (isUniform(scratchTileA_.data(), uniformColor)) {
        snap.kind = UndoTileSnapshot::Kind::Uniform;
        snap.uniformColor = uniformColor;
        return snap;
    }

    const int maxCompressed = static_cast<int>(CompressedArena::kClassSizes[4]);
    const int compressedSize = LZ4_compress_default(
        reinterpret_cast<const char*>(scratchTileA_.data()),
        reinterpret_cast<char*>(scratchCompress_.data()),
        static_cast<int>(kTileBytes),
        maxCompressed);

    if (compressedSize > 0) {
        snap.kind = UndoTileSnapshot::Kind::Compressed;
        snap.data.assign(scratchCompress_.data(), scratchCompress_.data() + compressedSize);
    } else {
        snap.kind = UndoTileSnapshot::Kind::Raw;
        snap.data.assign(scratchTileA_.data(), scratchTileA_.data() + kTileBytes);
    }
    return snap;
}

bool Engine::decodeSnapshotToPixels(const UndoTileSnapshot& snap,
                                    std::vector<std::uint8_t>& outPixels,
                                    bool& outIsEmpty) {
    outPixels.resize(kTileBytes);
    outIsEmpty = false;

    switch (snap.kind) {
    case UndoTileSnapshot::Kind::Empty:
        std::memset(outPixels.data(), 0, kTileBytes);
        outIsEmpty = true;
        return true;
    case UndoTileSnapshot::Kind::Uniform:
        fillUniform(outPixels.data(), snap.uniformColor);
        return true;
    case UndoTileSnapshot::Kind::Compressed: {
        const int decoded = LZ4_decompress_safe(
            reinterpret_cast<const char*>(snap.data.data()),
            reinterpret_cast<char*>(outPixels.data()),
            static_cast<int>(snap.data.size()),
            static_cast<int>(kTileBytes));
        return decoded == static_cast<int>(kTileBytes);
    }
    case UndoTileSnapshot::Kind::Raw:
        if (snap.data.size() != kTileBytes) {
            return false;
        }
        std::memcpy(outPixels.data(), snap.data.data(), kTileBytes);
        return true;
    case UndoTileSnapshot::Kind::Spilled: {
        std::vector<std::uint8_t> block;
        if (!undoPack_.get(snap.coldHandle, block) || block.empty()) {
            return false;
        }
        const std::uint8_t tag = block[0];
        if (tag == kUndoTagEmpty && block.size() == 1) {
            std::memset(outPixels.data(), 0, kTileBytes);
            outIsEmpty = true;
            return true;
        }
        if (tag == kUndoTagUniform && block.size() == 5) {
            const std::uint32_t c = detail::decodeU32Le(block.data() + 1);
            fillUniform(outPixels.data(), c);
            return true;
        }
        if (tag == kUndoTagCompressed && block.size() > 1) {
            const int decoded = LZ4_decompress_safe(
                reinterpret_cast<const char*>(block.data() + 1),
                reinterpret_cast<char*>(outPixels.data()),
                static_cast<int>(block.size() - 1),
                static_cast<int>(kTileBytes));
            return decoded == static_cast<int>(kTileBytes);
        }
        if (tag == kUndoTagRaw && block.size() == 1 + kTileBytes) {
            std::memcpy(outPixels.data(), block.data() + 1, kTileBytes);
            return true;
        }
        return false;
    }
    }
    return false;
}

bool Engine::spillUndoEntry(UndoEntry& entry) {
    if (entry.spilled) {
        return true;
    }
    std::vector<std::uint8_t> block;
    for (auto& snap : entry.tiles) {
        if (snap.kind == UndoTileSnapshot::Kind::Spilled) {
            continue;
        }
        block.clear();
        switch (snap.kind) {
        case UndoTileSnapshot::Kind::Empty:
            block.push_back(kUndoTagEmpty);
            break;
        case UndoTileSnapshot::Kind::Uniform:
            block.reserve(5);
            block.push_back(kUndoTagUniform);
            detail::appendU32Le(block, snap.uniformColor);
            break;
        case UndoTileSnapshot::Kind::Compressed:
            block.reserve(1 + snap.data.size());
            block.push_back(kUndoTagCompressed);
            block.insert(block.end(), snap.data.begin(), snap.data.end());
            break;
        case UndoTileSnapshot::Kind::Raw:
            block.reserve(1 + snap.data.size());
            block.push_back(kUndoTagRaw);
            block.insert(block.end(), snap.data.begin(), snap.data.end());
            break;
        case UndoTileSnapshot::Kind::Spilled:
            break;
        }
        snap.coldHandle = undoPack_.put(snap.key, block);
        std::vector<std::uint8_t>().swap(snap.data);
        snap.uniformColor = 0;
        snap.kind = UndoTileSnapshot::Kind::Spilled;
    }
    if (undoRamBytesCur_ >= entry.ramBytes) {
        undoRamBytesCur_ -= entry.ramBytes;
    } else {
        undoRamBytesCur_ = 0;
    }
    entry.ramBytes = 0;
    entry.spilled = true;
    return true;
}

void Engine::spillAllUndoToDisk() {
    for (auto& entry : undoStack_) {
        if (!entry.spilled) {
            spillUndoEntry(entry);
        }
    }
    recomputeUndoRamBytes();
}

void Engine::recomputeUndoRamBytes() noexcept {
    std::size_t total = 0;
    for (const auto& pe : pendingUndoEntries_) {
        total += pe.entry.ramBytes;
    }
    for (const auto& e : undoStack_) {
        total += e.ramBytes;
    }
    for (const auto& e : redoStack_) {
        total += e.ramBytes;
    }
    undoRamBytesCur_ = total;
    undoRamBytesAtomic_.store(static_cast<std::uint32_t>(total), std::memory_order_relaxed);
}

void Engine::enforceUndoLimits() {
    while (undoStack_.size() > kMaxUndoSteps) {
        undoStack_.pop_front();
    }
    while (redoStack_.size() > kMaxUndoSteps) {
        redoStack_.pop_front();
    }
    recomputeUndoRamBytes();

    if (undoRamBytesCur_ > kMaxUndoRamBytes) {
        for (auto& entry : undoStack_) {
            if (undoRamBytesCur_ <= kMaxUndoRamBytes) {
                break;
            }
            if (!entry.spilled) {
                spillUndoEntry(entry);
            }
        }
        for (auto& entry : redoStack_) {
            if (undoRamBytesCur_ <= kMaxUndoRamBytes) {
                break;
            }
            if (!entry.spilled) {
                spillUndoEntry(entry);
            }
        }
        recomputeUndoRamBytes();
    }
}

void Engine::purgeLayerHistory(std::uint32_t layerId) {
    auto touchesLayer = [layerId](const UndoEntry& e) {
        for (const auto& t : e.tiles) {
            if (keyLayerId(t.key) == layerId) {
                return true;
            }
        }
        return false;
    };

    undoStack_.erase(
        std::remove_if(undoStack_.begin(), undoStack_.end(), touchesLayer),
        undoStack_.end());
    redoStack_.erase(
        std::remove_if(redoStack_.begin(), redoStack_.end(), touchesLayer),
        redoStack_.end());
    recomputeUndoRamBytes();
}

void Engine::collectReadyReadbacks() {
    if (!backendReady()) {
        return;
    }

    while (!readbackQueue_.empty()) {
        const ReadbackItem& front = readbackQueue_.front();
        if (!backend_->pollReadback(front.ticket, scratchTileB_.data())) {
            break; // Ordre FIFO strict
        }

        UndoTileSnapshot oldSnap = captureSnapshotFromStore(front.key);
        tileStore_->write(front.key, scratchTileB_.data());
        dirtyKeys_.insert(front.key);

        auto cntIt = pendingCountPerKey_.find(front.key);
        if (cntIt != pendingCountPerKey_.end()) {
            if (cntIt->second <= 1u) {
                pendingCountPerKey_.erase(cntIt);
                tileStore_->clearGpuPending(front.key);
            } else {
                --cntIt->second;
            }
        }

        const std::size_t snapBytes =
            (oldSnap.kind == UndoTileSnapshot::Kind::Uniform) ? 4u : oldSnap.data.size();

        for (auto& pe : pendingUndoEntries_) {
            if (pe.id == front.undoEntryId) {
                pe.entry.ramBytes += snapBytes;
                pe.entry.tiles.push_back(std::move(oldSnap));
                if (pe.remainingTiles > 0u) {
                    --pe.remainingTiles;
                }
                break;
            }
        }

        readbackQueue_.pop_front();

        while (!pendingUndoEntries_.empty() && pendingUndoEntries_.front().remainingTiles == 0u) {
            UndoEntry completed = std::move(pendingUndoEntries_.front().entry);
            pendingUndoEntries_.pop_front();
            undoStack_.push_back(std::move(completed));
            enforceUndoLimits();
        }
    }

    readbackPendingAtomic_.store(static_cast<std::uint32_t>(readbackQueue_.size()), std::memory_order_relaxed);
    recomputeUndoRamBytes();
}

void Engine::flushAndCollectReadbacks() {
    if (!backendReady() || readbackQueue_.empty()) {
        return;
    }
    backend_->flushReadbacks();
    collectReadyReadbacks();
}

void Engine::uploadActiveLayerToBackend(bool clearEmptyTiles) {
    if (!backendReady() || !tileStore_) {
        return;
    }
    const std::uint16_t lid = static_cast<std::uint16_t>(activeLayerId_);
    for (std::uint16_t ty = 0; ty < tilesY_; ++ty) {
        for (std::uint16_t tx = 0; tx < tilesX_; ++tx) {
            const TileKey k = makeTileKey(lid, tx, ty);
            if (tileStore_->state(k) == TileState::Empty) {
                if (clearEmptyTiles) {
                    backend_->uploadActiveTile(tx, ty, nullptr);
                }
            } else {
                tileStore_->read(k, scratchTileA_.data());
                backend_->uploadActiveTile(tx, ty, scratchTileA_.data());
            }
        }
    }
}

void Engine::rebuildComposite(RenderBackend::Composite which) {
    if (!backendReady() || !tileStore_) {
        return;
    }
    const int activeIdx = findLayerIndex(activeLayerId_);
    if (activeIdx < 0) {
        return;
    }

    backend_->beginComposite(which);
    for (int i = 0; i < static_cast<int>(layers_.size()); ++i) {
        if (which == RenderBackend::Composite::Below && i >= activeIdx) {
            continue;
        }
        if (which == RenderBackend::Composite::Above && i <= activeIdx) {
            continue;
        }
        const LayerState& layer = layers_[static_cast<std::size_t>(i)];
        if (!layer.visible || layer.opacity <= 0.0f) {
            continue;
        }
        const BlendMode mode =
            (layer.blend_mode == ES_BLEND_MULTIPLY) ? BlendMode::Multiply : BlendMode::Normal;
        const std::uint16_t lid = static_cast<std::uint16_t>(layer.id);
        for (std::uint16_t ty = 0; ty < tilesY_; ++ty) {
            for (std::uint16_t tx = 0; tx < tilesX_; ++tx) {
                const TileKey k = makeTileKey(lid, tx, ty);
                if (tileStore_->state(k) != TileState::Empty) {
                    tileStore_->read(k, scratchTileA_.data());
                    backend_->compositeTile(which, tx, ty, scratchTileA_.data(), layer.opacity, mode);
                }
            }
        }
    }
    backend_->endComposite(which);
}

void Engine::rebuildAllComposites() {
    rebuildComposite(RenderBackend::Composite::Below);
    rebuildComposite(RenderBackend::Composite::Above);
}

int Engine::applyLayerOp(const LayerOpPayload& op, bool updateBackend) {
    switch (op.op) {
    case LayerOpKind::Add: {
        if (op.index < 0 || op.index > static_cast<std::int32_t>(layers_.size())) {
            return ES_ERR_ARGUMENT;
        }
        if (op.layerId == 0 || op.layerId > 0xFFFFu || findLayerIndex(op.layerId) >= 0) {
            return ES_ERR_ARGUMENT;
        }
        LayerState ls;
        ls.id = op.layerId;
        ls.order = op.index;
        ls.opacity = 1.0f;
        ls.blend_mode = ES_BLEND_NORMAL;
        ls.visible = true;
        ls.alpha_lock = false;
        ls.clip = false;
        layers_.insert(layers_.begin() + op.index, ls);
        renumberLayers();
        nextLayerId_ = std::max(nextLayerId_, op.layerId + 1u);
        return ES_OK;
    }
    case LayerOpKind::Remove: {
        if (layers_.size() <= 1u) {
            return ES_ERR_STATE;
        }
        const int idx = findLayerIndex(op.layerId);
        if (idx < 0) {
            return ES_ERR_ARGUMENT;
        }
        const int activeIdx = findLayerIndex(activeLayerId_);
        const bool removingActive = (op.layerId == activeLayerId_);

        // Effacer les tuiles du calque supprimé et purger son historique.
        std::memset(scratchTileA_.data(), 0, kTileBytes);
        const std::uint16_t lid = static_cast<std::uint16_t>(op.layerId);
        for (std::uint16_t ty = 0; ty < tilesY_; ++ty) {
            for (std::uint16_t tx = 0; tx < tilesX_; ++tx) {
                const TileKey k = makeTileKey(lid, tx, ty);
                if (tileStore_->state(k) != TileState::Empty) {
                    tileStore_->write(k, scratchTileA_.data());
                }
                dirtyKeys_.insert(k);
            }
        }
        purgeLayerHistory(op.layerId);

        layers_.erase(layers_.begin() + idx);
        renumberLayers();

        if (removingActive) {
            int newActiveIdx = std::min(idx, static_cast<int>(layers_.size()) - 1);
            if (hasMultiplyAbove(newActiveIdx)) {
                newActiveIdx = static_cast<int>(layers_.size()) - 1;
            }
            activeLayerId_ = layers_[static_cast<std::size_t>(newActiveIdx)].id;
            if (updateBackend && backendReady()) {
                uploadActiveLayerToBackend(true);
                rebuildAllComposites();
            }
        } else if (updateBackend && backendReady()) {
            if (idx < activeIdx) {
                rebuildComposite(RenderBackend::Composite::Below);
            } else {
                rebuildComposite(RenderBackend::Composite::Above);
            }
        }
        return ES_OK;
    }
    case LayerOpKind::SetActive: {
        const int idx = findLayerIndex(op.layerId);
        if (idx < 0) {
            return ES_ERR_ARGUMENT;
        }
        if (hasMultiplyAbove(idx)) {
            return ES_ERR_UNSUPPORTED;
        }
        if (activeLayerId_ != op.layerId) {
            activeLayerId_ = op.layerId;
            if (updateBackend && backendReady()) {
                uploadActiveLayerToBackend(true);
                rebuildAllComposites();
            }
        }
        return ES_OK;
    }
    case LayerOpKind::SetProps: {
        const int idx = findLayerIndex(op.layerId);
        if (idx < 0) {
            return ES_ERR_ARGUMENT;
        }
        if (!std::isfinite(op.opacity) || op.opacity < 0.0f || op.opacity > 1.0f) {
            return ES_ERR_ARGUMENT;
        }
        if (op.blendMode != ES_BLEND_NORMAL && op.blendMode != ES_BLEND_MULTIPLY) {
            return ES_ERR_ARGUMENT;
        }
        const int activeIdx = findLayerIndex(activeLayerId_);
        if (idx > activeIdx && op.blendMode != ES_BLEND_NORMAL) {
            return ES_ERR_UNSUPPORTED;
        }

        LayerState& ls = layers_[static_cast<std::size_t>(idx)];
        ls.opacity = op.opacity;
        ls.blend_mode = op.blendMode;
        ls.visible = op.visible;
        ls.alpha_lock = op.alphaLock;
        ls.clip = op.clip;

        if (updateBackend && backendReady() && idx != activeIdx) {
            if (idx < activeIdx) {
                rebuildComposite(RenderBackend::Composite::Below);
            } else {
                rebuildComposite(RenderBackend::Composite::Above);
            }
        }
        return ES_OK;
    }
    }
    return ES_ERR_ARGUMENT;
}

int Engine::addLayer(int index) {
    if (!docOpen_) {
        return ES_ERR_STATE;
    }
    if (strokeActive_ || !deferredReplay_.empty()) {
        return ES_ERR_STATE;
    }
    if (index < 0 || index > static_cast<int>(layers_.size())) {
        return ES_ERR_ARGUMENT;
    }
    if (nextLayerId_ > 0xFFFFu) {
        return ES_ERR_MEMORY;
    }

    flushAndCollectReadbacks();

    const std::uint32_t newId = nextLayerId_;
    LayerOpPayload op{};
    op.op = LayerOpKind::Add;
    op.layerId = newId;
    op.index = index;

    std::uint64_t seq = 0;
    const int jrc = appendJournal(RecordType::LAYER_OP, encodeLayerOp(op), &seq);
    if (jrc != ES_OK) {
        return jrc;
    }

    const int rc = applyLayerOp(op, true);
    if (rc != ES_OK) {
        return rc;
    }
    lastCompletedSeq_ = seq;
    return static_cast<int>(newId);
}

int Engine::removeLayer(int id) {
    if (!docOpen_) {
        return ES_ERR_STATE;
    }
    if (strokeActive_ || !deferredReplay_.empty()) {
        return ES_ERR_STATE;
    }
    if (id <= 0) {
        return ES_ERR_ARGUMENT;
    }
    if (findLayerIndex(static_cast<std::uint32_t>(id)) < 0) {
        return ES_ERR_ARGUMENT;
    }
    if (layers_.size() <= 1u) {
        return ES_ERR_STATE;
    }

    flushAndCollectReadbacks();

    LayerOpPayload op{};
    op.op = LayerOpKind::Remove;
    op.layerId = static_cast<std::uint32_t>(id);

    std::uint64_t seq = 0;
    const int jrc = appendJournal(RecordType::LAYER_OP, encodeLayerOp(op), &seq);
    if (jrc != ES_OK) {
        return jrc;
    }

    const int rc = applyLayerOp(op, true);
    if (rc != ES_OK) {
        return rc;
    }
    lastCompletedSeq_ = seq;
    return ES_OK;
}

int Engine::setActiveLayer(int id) {
    if (!docOpen_) {
        return ES_ERR_STATE;
    }
    if (strokeActive_ || !deferredReplay_.empty()) {
        return ES_ERR_STATE;
    }
    if (id <= 0) {
        return ES_ERR_ARGUMENT;
    }
    const int idx = findLayerIndex(static_cast<std::uint32_t>(id));
    if (idx < 0) {
        return ES_ERR_ARGUMENT;
    }
    if (hasMultiplyAbove(idx)) {
        return ES_ERR_UNSUPPORTED;
    }

    flushAndCollectReadbacks();

    LayerOpPayload op{};
    op.op = LayerOpKind::SetActive;
    op.layerId = static_cast<std::uint32_t>(id);

    std::uint64_t seq = 0;
    const int jrc = appendJournal(RecordType::LAYER_OP, encodeLayerOp(op), &seq);
    if (jrc != ES_OK) {
        return jrc;
    }

    const int rc = applyLayerOp(op, true);
    if (rc != ES_OK) {
        return rc;
    }
    lastCompletedSeq_ = seq;
    return ES_OK;
}

int Engine::setLayerProps(int id, float opacity, int blendMode, bool visible, bool alphaLock, bool clip) {
    if (!docOpen_) {
        return ES_ERR_STATE;
    }
    if (strokeActive_ || !deferredReplay_.empty()) {
        return ES_ERR_STATE;
    }
    if (id <= 0) {
        return ES_ERR_ARGUMENT;
    }
    if (!std::isfinite(opacity) || opacity < 0.0f || opacity > 1.0f) {
        return ES_ERR_ARGUMENT;
    }
    if (blendMode != ES_BLEND_NORMAL && blendMode != ES_BLEND_MULTIPLY) {
        return ES_ERR_ARGUMENT;
    }
    const int idx = findLayerIndex(static_cast<std::uint32_t>(id));
    if (idx < 0) {
        return ES_ERR_ARGUMENT;
    }
    const int activeIdx = findLayerIndex(activeLayerId_);
    if (idx > activeIdx && blendMode != ES_BLEND_NORMAL) {
        return ES_ERR_UNSUPPORTED;
    }

    flushAndCollectReadbacks();

    LayerOpPayload op{};
    op.op = LayerOpKind::SetProps;
    op.layerId = static_cast<std::uint32_t>(id);
    op.opacity = opacity;
    op.blendMode = blendMode;
    op.visible = visible;
    op.alphaLock = alphaLock;
    op.clip = clip;

    std::uint64_t seq = 0;
    const int jrc = appendJournal(RecordType::LAYER_OP, encodeLayerOp(op), &seq);
    if (jrc != ES_OK) {
        return jrc;
    }

    const int rc = applyLayerOp(op, true);
    if (rc != ES_OK) {
        return rc;
    }
    lastCompletedSeq_ = seq;
    return ES_OK;
}

int Engine::beginStroke(int brush, float baseRadius, std::uint32_t color, float opacity,
                        std::uint64_t seed, const float viewScreenToCanvas[9],
                        const es_raw_sample* first) {
    if (!docOpen_ || !backendReady() || strokeActive_ || !deferredReplay_.empty()) {
        return ES_ERR_STATE;
    }
    if (brush < ES_BRUSH_PENCIL || brush > ES_BRUSH_ERASER ||
        !std::isfinite(baseRadius) || baseRadius <= 0.0f ||
        !std::isfinite(opacity) || opacity < 0.0f || opacity > 1.0f ||
        viewScreenToCanvas == nullptr || first == nullptr || !isFiniteRawSample(*first)) {
        return ES_ERR_ARGUMENT;
    }
    for (int i = 0; i < 9; ++i) {
        if (!std::isfinite(viewScreenToCanvas[i])) {
            return ES_ERR_ARGUMENT;
        }
    }

    collectReadyReadbacks();

    BrushParams bp = presetParams(static_cast<BrushPreset>(brush));
    bp.baseRadius = baseRadius;

    StrokeBeginPayload payload{};
    payload.layerId = activeLayerId_;
    payload.preset = static_cast<std::uint8_t>(brush);
    payload.color = color;
    payload.opacity = opacity;
    payload.seed = seed;
    payload.params = bp;

    const int jrc = appendJournal(RecordType::STROKE_BEGIN, encodeStrokeBegin(payload));
    if (jrc != ES_OK) {
        return jrc;
    }

    const RawSample rawFirst = toInternalRaw(*first);
    const InputProfile profile{};
    input_.begin(rawFirst, profile, viewScreenToCanvas, cfg_.dp_per_px);
    strokeBuilder_.begin(bp, seed);
    backend_->beginStroke(makeStrokeStyle(bp, color, opacity));

    strokeActive_ = true;
    strokeLayerId_ = activeLayerId_;
    strokeParams_ = bp;
    strokeColor_ = color;
    strokeOpacity_ = opacity;
    strokeSeed_ = seed;
    std::memcpy(strokeView_, viewScreenToCanvas, sizeof(strokeView_));
    strokeFirstRaw_ = rawFirst;
    strokeHadAdd_ = false;
    strokeLastPressure_ = (first->pressure >= 0.0f) ? std::clamp(first->pressure, 0.0f, 1.0f) : 0.78f;
    strokeBounds_ = CanvasRect{};
    strokeFrameDirty_ = CanvasRect{};
    strokePrevScreenOnlyBounds_ = CanvasRect{};
    strokeProvisionalDabs_.clear();

    return ES_OK;
}

int Engine::addStrokeSamples(const es_raw_sample* samples, int n) {
    if (!docOpen_ || !backendReady() || !strokeActive_) {
        return ES_ERR_STATE;
    }
    if (samples == nullptr || n <= 0) {
        return ES_ERR_ARGUMENT;
    }
    for (int i = 0; i < n; ++i) {
        if (!isFiniteRawSample(samples[i])) {
            return ES_ERR_ARGUMENT;
        }
    }

    collectReadyReadbacks();

    std::vector<StrokeSample> filtered;
    filtered.reserve(static_cast<std::size_t>(n) + 2u);
    for (int i = 0; i < n; ++i) {
        input_.add(toInternalRaw(samples[i]), filtered);
    }
    strokeHadAdd_ = true;

    if (!filtered.empty()) {
        strokeLastPressure_ = filtered.back().pressure;
        const int jrc = appendJournal(RecordType::STROKE_SAMPLES, encodeStrokeSamples(filtered));
        if (jrc != ES_OK) {
            return jrc;
        }

        std::vector<BrushSample> brushSamples;
        brushSamples.reserve(filtered.size());
        for (const StrokeSample& s : filtered) {
            brushSamples.push_back(toBrushSample(s));
        }

        std::vector<Dab> committed;
        strokeBuilder_.add(brushSamples.data(), static_cast<int>(brushSamples.size()),
                           committed, strokeProvisionalDabs_);

        if (!committed.empty()) {
            backend_->stampWet(committed.data(), static_cast<int>(committed.size()));
            const CanvasRect addedRect = computeDabBounds(committed.data(), static_cast<int>(committed.size()));
            strokeBounds_ = unionRect(strokeBounds_, addedRect);
            strokeFrameDirty_ = unionRect(strokeFrameDirty_, addedRect);
        }
    }

    return ES_OK;
}

void Engine::abortProvisionalStroke(bool writeJournal) {
    if (!strokeActive_) {
        return;
    }
    if (writeJournal) {
        std::uint64_t seq = 0;
        if (appendJournal(RecordType::STROKE_CANCEL, encodeEmptyRecordPayload(), &seq) == ES_OK) {
            lastCompletedSeq_ = seq;
        }
    }
    if (backendReady() && !strokeBounds_.empty()) {
        backend_->clearWet(strokeBounds_);
    }
    input_.end();
    strokeActive_ = false;
    strokeProvisionalDabs_.clear();
    strokeBounds_ = CanvasRect{};
    strokeFrameDirty_ = CanvasRect{};
    strokePrevScreenOnlyBounds_ = CanvasRect{};
}

int Engine::cancelStroke() {
    if (!docOpen_ || !backendReady() || !strokeActive_) {
        return ES_ERR_STATE;
    }

    collectReadyReadbacks();

    std::uint64_t seq = 0;
    const int jrc = appendJournal(RecordType::STROKE_CANCEL, encodeEmptyRecordPayload(), &seq);
    if (jrc != ES_OK) {
        return jrc;
    }
    lastCompletedSeq_ = seq;

    if (!strokeBounds_.empty()) {
        backend_->clearWet(strokeBounds_);
    }
    input_.end();
    strokeActive_ = false;
    strokeProvisionalDabs_.clear();
    strokeBounds_ = CanvasRect{};
    strokeFrameDirty_ = CanvasRect{};
    strokePrevScreenOnlyBounds_ = CanvasRect{};
    return ES_OK;
}

int Engine::endStroke() {
    if (!docOpen_ || !backendReady() || !strokeActive_) {
        return ES_ERR_STATE;
    }

    collectReadyReadbacks();

    // Si aucun add() n'a été appelé (clic court), émettre le premier point avant finish().
    if (!strokeHadAdd_) {
        std::vector<StrokeSample> filtered;
        input_.add(strokeFirstRaw_, filtered);
        if (!filtered.empty()) {
            const int jrc = appendJournal(RecordType::STROKE_SAMPLES, encodeStrokeSamples(filtered));
            if (jrc != ES_OK) {
                return jrc;
            }
            std::vector<BrushSample> brushSamples;
            brushSamples.reserve(filtered.size());
            for (const StrokeSample& s : filtered) {
                brushSamples.push_back(toBrushSample(s));
            }
            std::vector<Dab> committed;
            strokeBuilder_.add(brushSamples.data(), static_cast<int>(brushSamples.size()),
                               committed, strokeProvisionalDabs_);
        }
    }

    input_.end();

    std::vector<Dab> allDabs;
    strokeBuilder_.finish(allDabs);

    std::uint64_t seq = 0;
    const int jrc = appendJournal(RecordType::STROKE_END, encodeEmptyRecordPayload(), &seq);
    if (jrc != ES_OK) {
        return jrc;
    }
    lastCompletedSeq_ = seq;

    const CanvasRect allBounds = computeDabBounds(allDabs.data(), static_cast<int>(allDabs.size()));
    const CanvasRect clearRect = unionRect(strokeBounds_, allBounds);
    if (!clearRect.empty()) {
        backend_->clearWet(clearRect);
    }
    if (!allDabs.empty() && !allBounds.empty()) {
        backend_->stampWet(allDabs.data(), static_cast<int>(allDabs.size()));
        backend_->commitWet(allBounds);

        // Seules les tuiles réellement touchées par un tampon sont relues et entrent dans l'historique
        // (le rectangle englobant d'une diagonale couvrirait beaucoup de tuiles intactes).
        std::vector<std::uint32_t> touched;
        touched.reserve(64);
        for (const Dab& d : allDabs) {
            const CanvasRect r = clipToCanvas(computeDabBounds(&d, 1));
            if (r.empty()) {
                continue;
            }
            const int dtx0 = r.x0 / static_cast<int>(kTileWidth);
            const int dty0 = r.y0 / static_cast<int>(kTileHeight);
            const int dtx1 = (r.x1 - 1) / static_cast<int>(kTileWidth);
            const int dty1 = (r.y1 - 1) / static_cast<int>(kTileHeight);
            for (int ty = dty0; ty <= dty1; ++ty) {
                for (int tx = dtx0; tx <= dtx1; ++tx) {
                    touched.push_back((static_cast<std::uint32_t>(ty) << 16) | static_cast<std::uint32_t>(tx));
                }
            }
        }
        std::sort(touched.begin(), touched.end());
        touched.erase(std::unique(touched.begin(), touched.end()), touched.end());

        const std::uint64_t entryId = nextUndoEntryId_++;

        PendingUndoEntry pending;
        pending.id = entryId;
        pending.remainingTiles = touched.size();
        pending.entry.tiles.reserve(touched.size());
        pendingUndoEntries_.push_back(std::move(pending));

        const std::uint16_t lid = static_cast<std::uint16_t>(strokeLayerId_);
        for (const std::uint32_t packed : touched) {
            const int tx = static_cast<int>(packed & 0xFFFFu);
            const int ty = static_cast<int>(packed >> 16);
            const TileKey key = makeTileKey(lid, static_cast<std::uint16_t>(tx), static_cast<std::uint16_t>(ty));
            const ReadbackTicket ticket = backend_->requestReadback(tx, ty);
            enqueueTileReadback(key, entryId, ticket);
        }
    }

    redoStack_.clear();
    recomputeUndoRamBytes();

    strokeActive_ = false;
    strokeProvisionalDabs_.clear();
    strokeBounds_ = CanvasRect{};
    strokeFrameDirty_ = CanvasRect{};
    strokePrevScreenOnlyBounds_ = CanvasRect{};

    ++strokesSinceCheckpoint_;
    if (strokesSinceCheckpoint_ >= kCheckpointStrokeInterval) {
        const int ckRc = runCheckpointInternal();
        if (ckRc != ES_OK) {
            return ckRc;
        }
    }

    return ES_OK;
}

int Engine::applyUndoRedo(bool isUndo) {
    auto& srcStack = isUndo ? undoStack_ : redoStack_;
    auto& dstStack = isUndo ? redoStack_ : undoStack_;
    if (srcStack.empty()) {
        return 0;
    }

    UndoEntry entry = std::move(srcStack.back());
    srcStack.pop_back();

    UndoEntry inverse;
    inverse.spilled = false;
    inverse.ramBytes = 0;
    inverse.tiles.reserve(entry.tiles.size());

    const int activeIdx = findLayerIndex(activeLayerId_);
    bool rebuildBelow = false;
    bool rebuildAbove = false;

    std::vector<std::uint8_t> restoredPixels;
    for (const auto& snap : entry.tiles) {
        const std::uint16_t lid = keyLayerId(snap.key);
        const std::uint16_t tx = keyTx(snap.key);
        const std::uint16_t ty = keyTy(snap.key);
        const int layerIdx = findLayerIndex(lid);
        if (layerIdx < 0) {
            continue;
        }

        // Sauvegarde l'état courant avant de restaurer l'ancien (pour redo / undo).
        UndoTileSnapshot currentSnap = captureSnapshotFromStore(snap.key);
        inverse.ramBytes +=
            (currentSnap.kind == UndoTileSnapshot::Kind::Uniform) ? 4u : currentSnap.data.size();
        inverse.tiles.push_back(std::move(currentSnap));

        bool isEmpty = false;
        if (!decodeSnapshotToPixels(snap, restoredPixels, isEmpty)) {
            recomputeUndoRamBytes();
            return ES_ERR_CORRUPTED;
        }

        tileStore_->write(snap.key, restoredPixels.data());
        dirtyKeys_.insert(snap.key);

        if (lid == activeLayerId_) {
            if (backendReady()) {
                backend_->uploadActiveTile(tx, ty, isEmpty ? nullptr : restoredPixels.data());
            }
        } else if (layerIdx < activeIdx) {
            rebuildBelow = true;
        } else {
            rebuildAbove = true;
        }
    }

    if (backendReady()) {
        if (rebuildBelow) {
            rebuildComposite(RenderBackend::Composite::Below);
        }
        if (rebuildAbove) {
            rebuildComposite(RenderBackend::Composite::Above);
        }
    }

    dstStack.push_back(std::move(inverse));
    enforceUndoLimits();
    return 1;
}

int Engine::undo() {
    if (!docOpen_ || strokeActive_ || !deferredReplay_.empty()) {
        return ES_ERR_STATE;
    }
    flushAndCollectReadbacks();
    if (undoStack_.empty()) {
        return 0;
    }

    std::uint64_t seq = 0;
    const int jrc = appendJournal(RecordType::UNDO, encodeEmptyRecordPayload(), &seq);
    if (jrc != ES_OK) {
        return jrc;
    }

    const int rc = applyUndoRedo(true);
    if (rc < 0) {
        return rc;
    }
    lastCompletedSeq_ = seq;
    return rc;
}

int Engine::redo() {
    if (!docOpen_ || strokeActive_ || !deferredReplay_.empty()) {
        return ES_ERR_STATE;
    }
    flushAndCollectReadbacks();
    if (redoStack_.empty()) {
        return 0;
    }

    std::uint64_t seq = 0;
    const int jrc = appendJournal(RecordType::REDO, encodeEmptyRecordPayload(), &seq);
    if (jrc != ES_OK) {
        return jrc;
    }

    const int rc = applyUndoRedo(false);
    if (rc < 0) {
        return rc;
    }
    lastCompletedSeq_ = seq;
    return rc;
}

int Engine::replaySingleStroke(const StrokeBeginPayload& beginData, const std::vector<StrokeSample>& samples) {
    if (findLayerIndex(beginData.layerId) < 0) {
        return ES_ERR_CORRUPTED;
    }
    if (activeLayerId_ != beginData.layerId) {
        activeLayerId_ = beginData.layerId;
        uploadActiveLayerToBackend(true);
    }

    std::vector<BrushSample> brushSamples;
    brushSamples.reserve(samples.size());
    for (const StrokeSample& s : samples) {
        brushSamples.push_back(toBrushSample(s));
    }

    const std::vector<Dab> allDabs = buildStroke(
        beginData.params, beginData.seed, brushSamples.data(), static_cast<int>(brushSamples.size()));

    const CanvasRect allBounds = computeDabBounds(allDabs.data(), static_cast<int>(allDabs.size()));
    if (!allDabs.empty() && !allBounds.empty()) {
        backend_->beginStroke(makeStrokeStyle(beginData.params, beginData.color, beginData.opacity));
        backend_->stampWet(allDabs.data(), static_cast<int>(allDabs.size()));
        backend_->commitWet(allBounds);

        const int tx0 = allBounds.x0 / static_cast<int>(kTileWidth);
        const int ty0 = allBounds.y0 / static_cast<int>(kTileHeight);
        const int tx1 = (allBounds.x1 - 1) / static_cast<int>(kTileWidth);
        const int ty1 = (allBounds.y1 - 1) / static_cast<int>(kTileHeight);
        const std::size_t tileCount =
            static_cast<std::size_t>(tx1 - tx0 + 1) * static_cast<std::size_t>(ty1 - ty0 + 1);

        const std::uint64_t entryId = nextUndoEntryId_++;
        PendingUndoEntry pending;
        pending.id = entryId;
        pending.remainingTiles = tileCount;
        pending.entry.tiles.reserve(tileCount);
        pendingUndoEntries_.push_back(std::move(pending));

        const std::uint16_t lid = static_cast<std::uint16_t>(beginData.layerId);
        for (int ty = ty0; ty <= ty1; ++ty) {
            for (int tx = tx0; tx <= tx1; ++tx) {
                const TileKey key = makeTileKey(lid, static_cast<std::uint16_t>(tx), static_cast<std::uint16_t>(ty));
                const ReadbackTicket ticket = backend_->requestReadback(tx, ty);
                enqueueTileReadback(key, entryId, ticket);
            }
        }
        collectReadyReadbacks();
    }

    redoStack_.clear();
    recomputeUndoRamBytes();
    ++strokesSinceCheckpoint_;
    return ES_OK;
}

int Engine::replayJournal(const std::vector<JournalRecord>& records) {
    bool inStroke = false;
    StrokeBeginPayload strokeBegin{};
    std::vector<StrokeSample> strokeSamples;

    auto discardOpenStroke = [&]() {
        inStroke = false;
        strokeSamples.clear();
    };

    for (const JournalRecord& rec : records) {
        switch (rec.type) {
        case RecordType::STROKE_BEGIN: {
            discardOpenStroke();
            if (!decodeStrokeBegin(rec.payload, strokeBegin)) {
                return ES_ERR_CORRUPTED;
            }
            inStroke = true;
            break;
        }
        case RecordType::STROKE_SAMPLES: {
            if (!inStroke) {
                break;
            }
            std::vector<StrokeSample> chunk;
            if (!decodeStrokeSamples(rec.payload, chunk)) {
                return ES_ERR_CORRUPTED;
            }
            strokeSamples.insert(strokeSamples.end(), chunk.begin(), chunk.end());
            break;
        }
        case RecordType::STROKE_CANCEL: {
            if (!decodeEmptyRecordPayload(rec.payload)) {
                return ES_ERR_CORRUPTED;
            }
            discardOpenStroke();
            lastCompletedSeq_ = rec.seq;
            break;
        }
        case RecordType::STROKE_END: {
            if (!decodeEmptyRecordPayload(rec.payload)) {
                return ES_ERR_CORRUPTED;
            }
            if (inStroke) {
                const int rc = replaySingleStroke(strokeBegin, strokeSamples);
                if (rc != ES_OK) {
                    return rc;
                }
                discardOpenStroke();
            }
            lastCompletedSeq_ = rec.seq;
            break;
        }
        case RecordType::UNDO: {
            if (!decodeEmptyRecordPayload(rec.payload)) {
                return ES_ERR_CORRUPTED;
            }
            discardOpenStroke();
            flushAndCollectReadbacks();
            const int rc = applyUndoRedo(true);
            if (rc < 0) {
                return rc;
            }
            lastCompletedSeq_ = rec.seq;
            break;
        }
        case RecordType::REDO: {
            if (!decodeEmptyRecordPayload(rec.payload)) {
                return ES_ERR_CORRUPTED;
            }
            discardOpenStroke();
            flushAndCollectReadbacks();
            const int rc = applyUndoRedo(false);
            if (rc < 0) {
                return rc;
            }
            lastCompletedSeq_ = rec.seq;
            break;
        }
        case RecordType::LAYER_OP: {
            LayerOpPayload op{};
            if (!decodeLayerOp(rec.payload, op)) {
                return ES_ERR_CORRUPTED;
            }
            discardOpenStroke();
            flushAndCollectReadbacks();
            const int rc = applyLayerOp(op, false);
            if (rc != ES_OK) {
                return rc;
            }
            if (op.op == LayerOpKind::Remove || op.op == LayerOpKind::SetActive) {
                uploadActiveLayerToBackend(true);
            }
            lastCompletedSeq_ = rec.seq;
            break;
        }
        default:
            break;
        }
    }

    // Un STROKE_BEGIN sans STROKE_END final est ignoré.
    discardOpenStroke();
    flushAndCollectReadbacks();
    return ES_OK;
}

int Engine::runCheckpointInternal() {
    if (!docOpen_) {
        return ES_ERR_STATE;
    }
    if (!deferredReplay_.empty()) {
        return ES_ERR_STATE;
    }
    if (backendReady()) {
        flushAndCollectReadbacks();
    }

    // Assure que tout l'historique antérieur au checkpoint survit dans undo.pack.
    spillAllUndoToDisk();
    const DocStatus undoFlush = undoPack_.flush();
    if (undoFlush != DocStatus::Ok) {
        return docStatusToEs(undoFlush);
    }

    DocState nextBase = committedState_;
    nextBase.canvas_width = cfg_.canvas_w;
    nextBase.canvas_height = cfg_.canvas_h;
    nextBase.layers = layers_;
    nextBase.undo_history.clear();
    nextBase.undo_history.reserve(undoStack_.size());
    for (const auto& entry : undoStack_) {
        UndoEntryIndex idx;
        idx.tiles.reserve(entry.tiles.size());
        for (const auto& t : entry.tiles) {
            idx.tiles.push_back(UndoTileRef{t.key, t.coldHandle});
        }
        nextBase.undo_history.push_back(std::move(idx));
    }

    std::vector<DirtyTile> dirtyTiles;
    dirtyTiles.reserve(dirtyKeys_.size());
    for (const TileKey key : dirtyKeys_) {
        if (tileStore_->state(key) == TileState::Empty) {
            nextBase.tile_index.erase(key);
            continue;
        }
        tileStore_->read(key, scratchTileA_.data());
        const int maxCompressed = static_cast<int>(CompressedArena::kClassSizes[4]);
        const int compressedSize = LZ4_compress_default(
            reinterpret_cast<const char*>(scratchTileA_.data()),
            reinterpret_cast<char*>(scratchCompress_.data()),
            static_cast<int>(kTileBytes),
            maxCompressed);

        DirtyTile dt;
        dt.key = key;
        if (compressedSize > 0) {
            dt.block.assign(scratchCompress_.data(), scratchCompress_.data() + compressedSize);
        } else {
            dt.block.assign(scratchTileA_.data(), scratchTileA_.data() + kTileBytes);
        }
        dirtyTiles.push_back(std::move(dt));
    }

    // Ferme tilesPack_ avant que Checkpointer::run n'écrive dans le même fichier.
    tilesPack_.close();

    DocState newCommitted;
    const DocStatus ckStatus = Checkpointer::run(
        docDir_, nextBase, lastCompletedSeq_, dirtyTiles, newCommitted);

    const std::string packName = (ckStatus == DocStatus::Ok && !newCommitted.pack_filename.empty())
        ? newCommitted.pack_filename
        : (committedState_.pack_filename.empty() ? std::string(kDefaultTilePackFileName)
                                                 : committedState_.pack_filename);
    const DocStatus reopenPack = tilesPack_.open(detail::joinPath(docDir_, packName));

    if (ckStatus != DocStatus::Ok) {
        return docStatusToEs(ckStatus);
    }
    if (reopenPack != DocStatus::Ok) {
        return docStatusToEs(reopenPack);
    }

    committedState_ = std::move(newCommitted);
    dirtyKeys_.clear();
    strokesSinceCheckpoint_ = 0;
    return ES_OK;
}

int Engine::checkpoint() {
    if (!docOpen_ || strokeActive_ || !deferredReplay_.empty()) {
        return ES_ERR_STATE;
    }
    return runCheckpointInternal();
}

int Engine::closeDocument() {
    if (!docOpen_) {
        return ES_ERR_STATE;
    }
    if (strokeActive_) {
        abortProvisionalStroke(true);
    }

    int rc = ES_OK;
    if (deferredReplay_.empty()) {
        rc = runCheckpointInternal();
        if (rc == ES_OK) {
            CompactionStats stats{};
            if (analyzeTilePack(docDir_, committedState_, stats) == DocStatus::Ok &&
                stats.should_compact) {
                tilesPack_.close();
                const DocStatus compactStatus = compactTilePack(docDir_, committedState_);
                if (compactStatus != DocStatus::Ok) {
                    rc = docStatusToEs(compactStatus);
                }
            }
        }
    }

    resetDocumentState();
    return rc;
}

int Engine::glInit() {
    if (backend_ == nullptr) {
        return ES_ERR_STATE;
    }
    if (!backend_->init(static_cast<int>(cfg_.canvas_w), static_cast<int>(cfg_.canvas_h))) {
        return ES_ERR_STATE;
    }
    if (docOpen_) {
        uploadActiveLayerToBackend(false);
        rebuildAllComposites();
        if (!deferredReplay_.empty()) {
            const std::vector<JournalRecord> toReplay = std::move(deferredReplay_);
            deferredReplay_.clear();
            const int rc = replayJournal(toReplay);
            if (rc != ES_OK) {
                return rc;
            }
            uploadActiveLayerToBackend(true);
            rebuildAllComposites();
        }
    }
    return ES_OK;
}

void Engine::glRelease() {
    if (backend_ == nullptr) {
        return;
    }
    if (docOpen_) {
        if (strokeActive_) {
            abortProvisionalStroke(true);
        }
        if (backendReady()) {
            flushAndCollectReadbacks();
        }
        if (deferredReplay_.empty()) {
            (void)runCheckpointInternal();
        }
        if (tileStore_) {
            tileStore_->trim(1);
        }
    }
    if (backend_->ready()) {
        backend_->release();
    }
}

void Engine::renderFront(const float viewCanvasToScreen[9], const es_raw_sample* predicted, int n) {
    if (!docOpen_ || viewCanvasToScreen == nullptr || !backendReady()) {
        return;
    }
    for (int i = 0; i < 9; ++i) {
        if (!std::isfinite(viewCanvasToScreen[i])) {
            return;
        }
    }

    collectReadyReadbacks();

    std::vector<Dab> screenOnlyDabs;
    if (strokeActive_) {
        screenOnlyDabs = strokeProvisionalDabs_;
        if (predicted != nullptr && n > 0) {
            std::vector<BrushSample> predSamples;
            predSamples.reserve(static_cast<std::size_t>(n));
            for (int i = 0; i < n; ++i) {
                if (!isFiniteRawSample(predicted[i])) {
                    continue;
                }
                float cx = 0.0f;
                float cy = 0.0f;
                transformPoint(strokeView_, predicted[i].sx, predicted[i].sy, cx, cy);
                const float t = static_cast<float>(std::max(0.0, predicted[i].t_ms - strokeFirstRaw_.tMs));
                const float p = (predicted[i].pressure >= 0.0f)
                    ? std::clamp(predicted[i].pressure, 0.0f, 1.0f)
                    : strokeLastPressure_;
                predSamples.push_back(BrushSample{cx, cy, t, p, predicted[i].tilt, predicted[i].orientation});
            }
            if (!predSamples.empty()) {
                StrokeBuilder tempBuilder = strokeBuilder_;
                std::vector<Dab> predCommitted;
                std::vector<Dab> predProvisional;
                tempBuilder.add(predSamples.data(), static_cast<int>(predSamples.size()),
                                predCommitted, predProvisional);
                screenOnlyDabs.insert(screenOnlyDabs.end(), predCommitted.begin(), predCommitted.end());
                screenOnlyDabs.insert(screenOnlyDabs.end(), predProvisional.begin(), predProvisional.end());
            }
        }
    }

    const CanvasRect curScreenOnlyBounds =
        computeDabBounds(screenOnlyDabs.data(), static_cast<int>(screenOnlyDabs.size()));
    const CanvasRect dirty = clipToCanvas(
        unionRect(strokeFrameDirty_, unionRect(strokePrevScreenOnlyBounds_, curScreenOnlyBounds)));

    backend_->present(viewCanvasToScreen, dirty,
                      screenOnlyDabs.empty() ? nullptr : screenOnlyDabs.data(),
                      static_cast<int>(screenOnlyDabs.size()));

    if (strokeActive_) {
        strokeFrameDirty_ = CanvasRect{};
        strokePrevScreenOnlyBounds_ = curScreenOnlyBounds;
    }
}

void Engine::renderFull(const float viewCanvasToScreen[9]) {
    if (!docOpen_ || viewCanvasToScreen == nullptr || !backendReady()) {
        return;
    }
    for (int i = 0; i < 9; ++i) {
        if (!std::isfinite(viewCanvasToScreen[i])) {
            return;
        }
    }

    collectReadyReadbacks();
    backend_->present(viewCanvasToScreen, CanvasRect{}, nullptr, 0);
}

void Engine::trim(int level) {
    if (!docOpen_ || !tileStore_) {
        return;
    }
    tileStore_->trim(level);
    if (level >= 2) {
        spillAllUndoToDisk();
        for (auto& entry : redoStack_) {
            if (!entry.spilled) {
                spillUndoEntry(entry);
            }
        }
        recomputeUndoRamBytes();
    }
}

void Engine::memStats(es_mem_stats* out) const noexcept {
    if (out == nullptr) {
        return;
    }
    std::memset(out, 0, sizeof(*out));
    const TileStore* store = atomicTileStore_.load(std::memory_order_acquire);
    if (store != nullptr) {
        const TileStoreStats st = store->stats();
        out->pool_used = static_cast<std::uint32_t>(st.poolUsed);
        out->pool_total = static_cast<std::uint32_t>(st.poolTotal);
        out->arena_bytes = static_cast<std::uint32_t>(st.arenaBytes);
        out->tiles_hot = static_cast<std::uint32_t>(st.tilesHot);
        out->tiles_warm = static_cast<std::uint32_t>(st.tilesWarm);
        out->tiles_cold = static_cast<std::uint32_t>(st.tilesCold);
    }
    out->undo_ram_bytes = undoRamBytesAtomic_.load(std::memory_order_relaxed);
    out->readback_pending = readbackPendingAtomic_.load(std::memory_order_relaxed);
}

} // namespace esquisse
