#include "core/HistoryPreview.hpp"

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <cmath>
#include <cstring>
#include <deque>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>
#include <unordered_set>

#include "core/Engine.hpp"
#include "doc/posix_io.hpp"
#include "lz4/lz4.h"
#include "render_cpu/CpuRenderBackend.hpp"
#include "render_cpu/PixelMath.hpp"
#include "tiles/TileConstants.hpp"

namespace esquisse {

namespace {

constexpr const char* kJournalName = "journal.bin";

// Même règle que le décompte d'étapes de `EngineV2.cpp` (`isCompletedStepRecord`).
bool completesStep(RecordType t, bool& inStroke) noexcept {
    switch (t) {
    case RecordType::STROKE_BEGIN:
        inStroke = true;
        return false;
    case RecordType::STROKE_CANCEL:
        inStroke = false;
        return false;
    case RecordType::STROKE_END:
        if (inStroke) {
            inStroke = false;
            return true;
        }
        return false;
    case RecordType::UNDO:
    case RecordType::REDO:
    case RecordType::LAYER_OP:
    case RecordType::FILL:
    case RecordType::IMPORT:
    case RecordType::TRANSFORM:
    case RecordType::SELECTION_ERASE:
    case RecordType::SELECTION_TO_LAYER:
    case RecordType::SELECTIVE_UNDO:
    case RecordType::FORK_LAYER:
    case RecordType::LAYER_EXTRA:
    case RecordType::ADJUST_COLOR:
    case RecordType::GRADIENT:
    case RecordType::PATTERN:
    case RecordType::TRANSFORM_MESH:
    case RecordType::TEXT:
    case RecordType::LIQUIFY:
        inStroke = false;
        return true;
    default:
        return false;
    }
}

void removeTree(const std::string& path) {
    DIR* dir = ::opendir(path.c_str());
    if (dir == nullptr) {
        ::unlink(path.c_str());
        return;
    }
    struct dirent* ent = nullptr;
    while ((ent = ::readdir(dir)) != nullptr) {
        if (std::strcmp(ent->d_name, ".") == 0 || std::strcmp(ent->d_name, "..") == 0) {
            continue;
        }
        const std::string child = detail::joinPath(path, ent->d_name);
        struct stat st {};
        if (::lstat(child.c_str(), &st) == 0 && S_ISDIR(st.st_mode)) {
            removeTree(child);
        } else {
            ::unlink(child.c_str());
        }
    }
    ::closedir(dir);
    ::rmdir(path.c_str());
}

// Empreinte 64 bits d'une tuile (détection des tuiles inchangées entre deux instantanés).
std::uint64_t hashTile(const std::uint8_t* px) noexcept {
    std::uint64_t h = 0x9E3779B97F4A7C15ull;
    for (std::size_t i = 0; i < kTileBytes; i += 8) {
        std::uint64_t w = 0;
        std::memcpy(&w, px + i, 8);
        h = (h ^ w) * 0xFF51AFD7ED558CCDull;
        h ^= h >> 32;
    }
    return h;
}

// Étapes minimales gagnées pour qu'un saut vers un instantané en aval du curseur vaille sa restauration.
constexpr int kMinJumpSteps = 4;

bool makeTempDir(const std::string& parent, std::string& out) {
    for (int attempt = 0; attempt < 64; ++attempt) {
        const std::string candidate = detail::joinPath(parent, ".tmp_preview_" + std::to_string(attempt));
        if (::mkdir(candidate.c_str(), 0755) == 0) {
            out = candidate;
            return true;
        }
        if (errno != EEXIST) {
            return false;
        }
    }
    return false;
}

} // namespace

// Tuile d'un instantané : les tuiles entièrement transparentes sont omises.
struct HistoryPreviewCache::SnapTile {
    enum class Kind : std::uint8_t { Uniform, Lz4, Raw };
    TileKey key = 0;
    Kind kind = Kind::Uniform;
    std::uint32_t uniform = 0;
    std::uint64_t hash = 0;
    std::shared_ptr<const std::vector<std::uint8_t>> data;   // partagé entre instantanés si inchangé
};

struct HistoryPreviewCache::Snapshot {
    int step = 0;
    std::size_t idx = 0;
    std::vector<SnapTile> tiles;   // triées par clé
    std::vector<LayerState> layers;
    std::uint32_t activeLayerId = 1;
    std::uint32_t nextLayerId = 1;
    std::uint64_t lastCompletedSeq = 0;
    std::uint32_t strokesSinceCheckpoint = 0;
    std::deque<Engine::UndoEntry> undo;   // entrées versées dans undo.pack : poignées seulement
    std::deque<Engine::UndoEntry> redo;
};

HistoryPreviewCache::HistoryPreviewCache(Engine& owner) : owner_(owner) {}

HistoryPreviewCache::~HistoryPreviewCache() {
    destroyTempEngine();
}

void HistoryPreviewCache::clearSnapshots() {
    snapshots_.clear();
    stride_ = kInitialStride;
}

std::size_t HistoryPreviewCache::snapshotBytes() const {
    std::size_t total = 0;
    std::unordered_set<const void*> seen;
    auto undoBytes = [](const std::deque<Engine::UndoEntry>& d) {
        std::size_t b = 0;
        for (const auto& e : d) {
            b += sizeof(e) + e.tiles.size() * sizeof(Engine::UndoTileSnapshot);
            for (const auto& t : e.tiles) {
                b += t.data.size();
            }
        }
        return b;
    };
    for (const auto& sp : snapshots_) {
        total += sizeof(Snapshot) + sp->layers.size() * sizeof(LayerState) + undoBytes(sp->undo) + undoBytes(sp->redo);
        for (const SnapTile& t : sp->tiles) {
            total += sizeof(SnapTile);
            if (t.data && seen.insert(t.data.get()).second) {
                total += t.data->size() + sizeof(*t.data);
            }
        }
    }
    return total;
}

void HistoryPreviewCache::notePeak() {
    peakBytes_ = std::max(peakBytes_, snapshotBytes() + thumbBytes_);
}

HistoryPreviewCache::Stats HistoryPreviewCache::stats() const {
    Stats st;
    st.snapshotBytes = snapshotBytes();
    st.thumbBytes = thumbBytes_;
    st.peakBytes = peakBytes_;
    st.snapshotCount = snapshots_.size();
    st.stride = stride_;
    if (engine_) {
        es_mem_stats ms{};
        engine_->memStats(&ms);
        st.enginePoolBytes = ms.pool_total * static_cast<std::uint32_t>(kTileBytes) + ms.arena_bytes;
    }
    return st;
}

void HistoryPreviewCache::enforceSnapshotBudget() {
    while (snapshots_.size() > 1 && snapshotBytes() > kMaxSnapshotBytes) {
        // 1. Doubler K si cela retire au moins un instantané (couverture uniforme conservée).
        if (stride_ < kMaxStride) {
            const int next = stride_ * 2;
            const bool removable = std::any_of(snapshots_.begin() + 1, snapshots_.end(),
                                               [next](const std::unique_ptr<Snapshot>& s) { return s->step % next != 0; });
            if (removable) {
                stride_ = next;
                snapshots_.erase(std::remove_if(snapshots_.begin() + 1, snapshots_.end(),
                                                [next](const std::unique_ptr<Snapshot>& s) { return s->step % next != 0; }),
                                 snapshots_.end());
                continue;
            }
        }
        // 2. Sinon évincer le plus éloigné du curseur (l'étape 0 reste toujours).
        std::size_t worst = 1;
        for (std::size_t i = 2; i < snapshots_.size(); ++i) {
            if (std::abs(snapshots_[i]->step - cursorStep_) > std::abs(snapshots_[worst]->step - cursorStep_)) {
                worst = i;
            }
        }
        snapshots_.erase(snapshots_.begin() + static_cast<std::ptrdiff_t>(worst));
    }
}

bool HistoryPreviewCache::takeSnapshot(int step, std::size_t idx) {
    Engine& e = *engine_;
    if (!e.tileStore_ || !e.readbackQueue_.empty() || !e.pendingUndoEntries_.empty() || !e.deferredReplay_.empty()) {
        return false;
    }
    // Les piles undo/redo passent dans undo.pack (disque temporaire) : l'instantané n'en garde que les poignées.
    e.spillAllUndoToDisk();
    for (auto& entry : e.redoStack_) {
        e.spillUndoEntry(entry);
    }
    e.recomputeUndoRamBytes();

    const Snapshot* prev = nullptr;
    for (const auto& sp : snapshots_) {
        if (sp->step < step) {
            prev = sp.get();
        }
    }

    auto snap = std::make_unique<Snapshot>();
    snap->step = step;
    snap->idx = idx;
    snap->layers = e.layers_;
    snap->activeLayerId = e.activeLayerId_;
    snap->nextLayerId = e.nextLayerId_;
    snap->lastCompletedSeq = e.lastCompletedSeq_;
    snap->strokesSinceCheckpoint = e.strokesSinceCheckpoint_;
    snap->undo = e.undoStack_;
    snap->redo = e.redoStack_;

    std::vector<std::uint8_t> px(kTileBytes);
    std::vector<std::uint8_t> packed(kTileBytes);
    for (const LayerState& layer : e.layers_) {
        const std::uint16_t lid = static_cast<std::uint16_t>(layer.id);
        for (std::uint16_t ty = 0; ty < e.tilesY_; ++ty) {
            for (std::uint16_t tx = 0; tx < e.tilesX_; ++tx) {
                const TileKey colorKey = makeTileKey(lid, tx, ty);
                for (const TileKey key : {colorKey, colorKey | kLayerMaskPlane}) {
                    if (e.tileStore_->state(key) == TileState::Empty) {
                        continue;
                    }
                    e.tileStore_->read(key, px.data());
                    std::uint32_t first = 0;
                    std::memcpy(&first, px.data(), 4);
                    bool uniform = true;
                    for (std::size_t i = 4; i < kTileBytes && uniform; i += 4) {
                        uniform = std::memcmp(px.data() + i, px.data(), 4) == 0;
                    }
                    SnapTile t;
                    t.key = key;
                    if (uniform) {
                        if (first == 0) {
                            continue;
                        }
                        t.kind = SnapTile::Kind::Uniform;
                        t.uniform = first;
                        snap->tiles.push_back(std::move(t));
                        continue;
                    }
                    t.hash = hashTile(px.data());
                    if (prev != nullptr) {
                        const auto it = std::lower_bound(prev->tiles.begin(), prev->tiles.end(), key,
                                                         [](const SnapTile& a, TileKey k) { return a.key < k; });
                        if (it != prev->tiles.end() && it->key == key && it->kind != SnapTile::Kind::Uniform &&
                            it->hash == t.hash) {
                            snap->tiles.push_back(*it);   // inchangée : partage des octets compressés
                            continue;
                        }
                    }
                    const int n = LZ4_compress_default(reinterpret_cast<const char*>(px.data()),
                                                       reinterpret_cast<char*>(packed.data()),
                                                       static_cast<int>(kTileBytes), static_cast<int>(kTileBytes) - 1);
                    if (n > 0) {
                        t.kind = SnapTile::Kind::Lz4;
                        t.data = std::make_shared<const std::vector<std::uint8_t>>(packed.begin(), packed.begin() + n);
                    } else {
                        t.kind = SnapTile::Kind::Raw;
                        t.data = std::make_shared<const std::vector<std::uint8_t>>(px);
                    }
                    snap->tiles.push_back(std::move(t));
                }
            }
        }
    }
    std::sort(snap->tiles.begin(), snap->tiles.end(),
              [](const SnapTile& a, const SnapTile& b) { return a.key < b.key; });

    const auto pos = std::find_if(snapshots_.begin(), snapshots_.end(),
                                  [step](const std::unique_ptr<Snapshot>& s) { return s->step >= step; });
    snapshots_.insert(pos, std::move(snap));
    enforceSnapshotBudget();
    notePeak();
    return true;
}

bool HistoryPreviewCache::restoreSnapshot(const Snapshot& snap) {
    Engine& e = *engine_;
    if (!e.tileStore_) {
        return false;
    }
    // Calques à nettoyer ou restaurer : union des calques courants et de ceux de l'instantané.
    std::vector<std::uint32_t> ids;
    for (const LayerState& l : e.layers_) ids.push_back(l.id);
    for (const LayerState& l : snap.layers) ids.push_back(l.id);
    std::sort(ids.begin(), ids.end());
    ids.erase(std::unique(ids.begin(), ids.end()), ids.end());

    std::vector<std::uint8_t> px(kTileBytes);
    const std::vector<std::uint8_t> zero(kTileBytes, 0);
    for (const std::uint32_t id : ids) {
        const std::uint16_t lid = static_cast<std::uint16_t>(id);
        for (std::uint16_t ty = 0; ty < e.tilesY_; ++ty) {
            for (std::uint16_t tx = 0; tx < e.tilesX_; ++tx) {
                const TileKey colorKey = makeTileKey(lid, tx, ty);
                for (const TileKey key : {colorKey, colorKey | kLayerMaskPlane}) {
                    const auto it = std::lower_bound(snap.tiles.begin(), snap.tiles.end(), key,
                                                     [](const SnapTile& a, TileKey k) { return a.key < k; });
                    if (it == snap.tiles.end() || it->key != key) {
                        if (e.tileStore_->state(key) != TileState::Empty) {
                            e.tileStore_->write(key, zero.data());
                        }
                        continue;
                    }
                    switch (it->kind) {
                    case SnapTile::Kind::Uniform: {
                        std::uint32_t* w = reinterpret_cast<std::uint32_t*>(px.data());
                        std::fill(w, w + kTilePixels, it->uniform);
                        break;
                    }
                    case SnapTile::Kind::Lz4:
                        if (LZ4_decompress_safe(reinterpret_cast<const char*>(it->data->data()),
                                                reinterpret_cast<char*>(px.data()),
                                                static_cast<int>(it->data->size()),
                                                static_cast<int>(kTileBytes)) != static_cast<int>(kTileBytes)) {
                            return false;
                        }
                        break;
                    case SnapTile::Kind::Raw:
                        std::memcpy(px.data(), it->data->data(), kTileBytes);
                        break;
                    }
                    e.tileStore_->write(key, px.data());
                }
            }
        }
    }
    e.layers_ = snap.layers;
    e.activeLayerId_ = snap.activeLayerId;
    e.nextLayerId_ = snap.nextLayerId;
    e.lastCompletedSeq_ = snap.lastCompletedSeq;
    e.strokesSinceCheckpoint_ = snap.strokesSinceCheckpoint;
    e.undoStack_ = snap.undo;
    e.redoStack_ = snap.redo;
    e.recomputeUndoRamBytes();
    e.uploadActiveLayerToBackend(true);
    cursorStep_ = snap.step;
    cursorIdx_ = snap.idx;
    return true;
}

void HistoryPreviewCache::destroyTempEngine() {
    if (engine_) {
        engine_->resetDocumentState();
        engine_.reset();
    }
    backend_.reset();
    if (!tempDir_.empty()) {
        removeTree(tempDir_);
        tempDir_.clear();
    }
    clearSnapshots();   // les poignées undo.pack mouraient avec le dossier temporaire
    cursorStep_ = 0;
    cursorIdx_ = 0;
}

bool HistoryPreviewCache::presentOptionsChanged() const {
    const PresentOptions& a = presentOptions_;
    const PresentOptions& b = owner_.presentOptions_;
    return a.paperColor != b.paperColor || a.paperGrain != b.paperGrain || a.grayscale != b.grayscale ||
           a.grid != b.grid || a.gridSpacing != b.gridSpacing || a.gridColor != b.gridColor;
}

int HistoryPreviewCache::rebuildTempEngine() {
    destroyTempEngine();
    if (!makeTempDir(owner_.docDir_, tempDir_)) {
        return ES_ERR_IO;
    }
    es_config tempCfg = owner_.cfg_;
    tempCfg.budget_bytes = std::min(owner_.cfg_.budget_bytes, kMaxBudgetBytes);

    backend_ = std::make_unique<CpuRenderBackend>();
    engine_ = std::make_unique<Engine>(tempCfg, backend_.get());
    engine_->assetSourceDir_ = owner_.docDir_;
    int rc = engine_->glInit();
    if (rc == ES_OK) {
        rc = engine_->openDocument(tempDir_.c_str());
    }
    if (rc != ES_OK) {
        destroyTempEngine();
        return rc;
    }
    presentOptions_ = owner_.presentOptions_;
    const PresentOptions& p = presentOptions_;
    engine_->setPresentOptions(p.paperColor, p.paperGrain, p.grayscale, static_cast<int>(p.grid),
                               p.gridSpacing, p.gridColor);
    return ES_OK;
}

int HistoryPreviewCache::reloadJournalIfChanged() {
    const std::string path = detail::joinPath(owner_.docDir_, kJournalName);
    struct stat st {};
    const std::int64_t size = (::stat(path.c_str(), &st) == 0) ? static_cast<std::int64_t>(st.st_size) : 0;
    if (journalLoaded_ && size == journalSize_) {
        return ES_OK;
    }
    const JournalReadResult jr = JournalReader::readFrom(path, 0);
    if (jr.status != DocStatus::Ok && jr.status != DocStatus::NotFound) {
        return owner_.docStatusToEs(jr.status);
    }
    // Le journal ne fait que croître : un préfixe inchangé garde curseur et vignettes. S'il a rétréci
    // (ou si le préfixe diffère), tout est invalidé.
    bool prefixKept = journalLoaded_ && size > journalSize_ && jr.records.size() >= records_.size();
    if (prefixKept && !records_.empty()) {
        prefixKept = jr.records[records_.size() - 1] == records_.back();
    }
    records_ = jr.records;
    stepEnd_.clear();
    bool inStroke = false;
    for (std::size_t i = 0; i < records_.size(); ++i) {
        if (completesStep(records_[i].type, inStroke)) {
            stepEnd_.push_back(i + 1);
        }
    }
    journalSize_ = size;
    journalLoaded_ = true;
    if (!prefixKept) {
        thumbs_.clear();
        thumbBytes_ = 0;
        destroyTempEngine();
    }
    return ES_OK;
}

const HistoryPreviewCache::Thumb* HistoryPreviewCache::findThumb(int step, int maxSide) {
    for (auto it = thumbs_.begin(); it != thumbs_.end(); ++it) {
        if (it->step == step && it->maxSide == maxSide) {
            thumbs_.splice(thumbs_.begin(), thumbs_, it);
            return &thumbs_.front();
        }
    }
    return nullptr;
}

void HistoryPreviewCache::storeThumb(int step, int maxSide, int w, int h, const std::uint8_t* rgba) {
    const std::size_t bytes = static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 4u;
    if (bytes > kMaxThumbBytes) {
        return;
    }
    Thumb t;
    t.step = step;
    t.maxSide = maxSide;
    t.w = w;
    t.h = h;
    t.rgba.assign(rgba, rgba + bytes);
    thumbs_.push_front(std::move(t));
    thumbBytes_ += bytes;
    while (thumbs_.size() > kMaxThumbs || thumbBytes_ > kMaxThumbBytes) {
        thumbBytes_ -= thumbs_.back().rgba.size();
        thumbs_.pop_back();
    }
}

int HistoryPreviewCache::preview(int step, int maxSide, std::uint8_t* out, int* outW, int* outH) {
    int rc = reloadJournalIfChanged();
    if (rc != ES_OK) {
        return rc;
    }
    if (step > static_cast<int>(stepEnd_.size())) {
        return ES_ERR_ARGUMENT;
    }
    step = std::max(step, 0);

    if (const Thumb* t = findThumb(step, maxSide)) {
        std::memcpy(out, t->rgba.data(), t->rgba.size());
        *outW = t->w;
        *outH = t->h;
        return ES_OK;
    }

    if (engine_ && presentOptionsChanged()) {
        thumbs_.clear();
        thumbBytes_ = 0;
        destroyTempEngine();
    }
    if (!engine_) {
        rc = rebuildTempEngine();
        if (rc != ES_OK) {
            return rc;
        }
        takeSnapshot(0, 0);   // état initial : retour à zéro sans reconstruire le moteur
    }

    // Point de départ : instantané le plus proche en amont de la cible, s'il fait gagner du rejeu
    // (reculer : toujours ; avancer : seulement s'il dépasse le curseur d'au moins kMinJumpSteps).
    const Snapshot* best = nullptr;
    for (const auto& sp : snapshots_) {
        if (sp->step <= step) {
            best = sp.get();
        }
    }
    if (best != nullptr && (step < cursorStep_ || best->step - cursorStep_ >= kMinJumpSteps)) {
        if (!restoreSnapshot(*best)) {
            destroyTempEngine();
            rc = rebuildTempEngine();
            if (rc != ES_OK) {
                return rc;
            }
            takeSnapshot(0, 0);
        }
    }

    // Avancée par paliers de K étapes : un instantané est posé à chaque multiple de K franchi.
    while (cursorStep_ < step) {
        const int nextMultiple = (cursorStep_ / stride_ + 1) * stride_;
        const int to = std::min(nextMultiple, step);
        const std::size_t toIdx = stepEnd_[static_cast<std::size_t>(to) - 1];
        if (toIdx > cursorIdx_) {
            rc = engine_->replayRecords(records_, cursorIdx_, toIdx);
            if (rc != ES_OK) {
                destroyTempEngine();
                return rc;
            }
        }
        cursorStep_ = to;
        cursorIdx_ = toIdx;
        if (to == nextMultiple) {
            const bool exists = std::any_of(snapshots_.begin(), snapshots_.end(),
                                            [to](const std::unique_ptr<Snapshot>& s) { return s->step == to; });
            if (!exists) {
                takeSnapshot(to, toIdx);
            }
        }
    }

    rc = engine_->renderThumbnail(maxSide, out, outW, outH);
    if (rc == ES_OK) {
        storeThumb(step, maxSide, *outW, *outH, out);
        notePeak();
    }
    return rc;
}

int HistoryPreviewCache::markers(std::vector<es_history_marker>& out) {
    out.clear();
    const int rc = reloadJournalIfChanged();
    if (rc != ES_OK) {
        return rc;
    }
    bool inStroke = false;
    int step = 0;
    for (const JournalRecord& rec : records_) {
        if (!completesStep(rec.type, inStroke)) {
            continue;
        }
        ++step;
        es_history_marker m{};
        m.step = step;
        switch (rec.type) {
        case RecordType::LAYER_OP: {
            LayerOpPayload op{};
            if (!decodeLayerOp(rec.payload, op)) {
                break;
            }
            if (op.op == LayerOpKind::Add) {
                m.kind = ES_HISTORY_MARKER_LAYER_ADD;
                m.layer_id = static_cast<std::int32_t>(op.layerId);
                out.push_back(m);
            } else if (op.op == LayerOpKind::Remove) {
                m.kind = ES_HISTORY_MARKER_LAYER_REMOVE;
                m.layer_id = static_cast<std::int32_t>(op.layerId);
                out.push_back(m);
            }
            break;
        }
        case RecordType::FILL: {
            FillPayload fp{};
            if (decodeFill(rec.payload, fp)) {
                m.kind = ES_HISTORY_MARKER_FILL;
                m.layer_id = static_cast<std::int32_t>(fp.layerId);
                out.push_back(m);
            }
            break;
        }
        case RecordType::TRANSFORM: {
            TransformRecord tr{};
            if (decodeTransform(rec.payload, tr)) {
                m.kind = ES_HISTORY_MARKER_TRANSFORM;
                m.layer_id = static_cast<std::int32_t>(tr.layerId);
                out.push_back(m);
            }
            break;
        }
        case RecordType::IMPORT: {
            ImportPayload imp{};
            if (decodeImport(rec.payload, imp)) {
                m.kind = ES_HISTORY_MARKER_IMPORT;
                m.layer_id = static_cast<std::int32_t>(imp.layerId);
                out.push_back(m);
            }
            break;
        }
        case RecordType::SELECTION_TO_LAYER: {
            SelectionToLayerRecord sr{};
            if (decodeSelectionToLayer(rec.payload, sr)) {
                m.kind = ES_HISTORY_MARKER_LAYER_ADD;
                m.layer_id = static_cast<std::int32_t>(sr.newLayerId);
                out.push_back(m);
            }
            break;
        }
        case RecordType::FORK_LAYER: {
            ForkLayerRecord fr{};
            if (decodeForkLayer(rec.payload, fr)) {
                m.kind = ES_HISTORY_MARKER_LAYER_ADD;
                m.layer_id = static_cast<std::int32_t>(fr.newLayerId);
                out.push_back(m);
            }
            break;
        }
        case RecordType::SELECTIVE_UNDO: {
            SelectiveUndoRecord sur{};
            if (decodeSelectiveUndo(rec.payload, sur)) {
                m.kind = ES_HISTORY_MARKER_SELECTIVE_UNDO;
                m.layer_id = static_cast<std::int32_t>(sur.layerId);
                out.push_back(m);
            }
            break;
        }
        default:
            break;
        }
    }
    return ES_OK;
}

int HistoryPreviewCache::forkLayer(int step, int layerId) {
    int rc = reloadJournalIfChanged();
    if (rc != ES_OK) {
        return rc;
    }
    if (step < 0 || step > static_cast<int>(stepEnd_.size()) || layerId <= 0) {
        return ES_ERR_ARGUMENT;
    }
    if (!engine_) {
        rc = rebuildTempEngine();
        if (rc != ES_OK) {
            return rc;
        }
        takeSnapshot(0, 0);
    }
    // Réutiliser preview-seek jusqu'à step via un tampon temporaire nul? Non : on avance directement.
    const Snapshot* best = nullptr;
    for (const auto& sp : snapshots_) {
        if (sp->step <= step) {
            best = sp.get();
        }
    }
    if (best != nullptr && (step < cursorStep_ || best->step - cursorStep_ >= kMinJumpSteps)) {
        if (!restoreSnapshot(*best)) {
            destroyTempEngine();
            rc = rebuildTempEngine();
            if (rc != ES_OK) {
                return rc;
            }
            takeSnapshot(0, 0);
        }
    }
    while (cursorStep_ < step) {
        const int nextMultiple = (cursorStep_ / stride_ + 1) * stride_;
        const int to = std::min(nextMultiple, step);
        const std::size_t toIdx = stepEnd_[static_cast<std::size_t>(to) - 1];
        if (toIdx > cursorIdx_) {
            rc = engine_->replayRecords(records_, cursorIdx_, toIdx);
            if (rc != ES_OK) {
                destroyTempEngine();
                return rc;
            }
        }
        cursorStep_ = to;
        cursorIdx_ = toIdx;
    }

    const int srcIdx = engine_->findLayerIndex(static_cast<std::uint32_t>(layerId));
    if (srcIdx < 0) {
        return ES_ERR_ARGUMENT;
    }
    const LayerState& srcLayer = engine_->layers_[static_cast<std::size_t>(srcIdx)];

    ForkLayerRecord rec;
    rec.step = static_cast<std::uint32_t>(step);
    rec.sourceLayerId = static_cast<std::uint32_t>(layerId);
    rec.newLayerId = owner_.nextLayerId_;
    rec.insertIndex = static_cast<std::int32_t>(owner_.layers_.size());
    rec.opacity = srcLayer.opacity;
    rec.blendMode = srcLayer.blend_mode;
    rec.flags = static_cast<std::uint8_t>((srcLayer.visible ? 1u : 0u) |
                                          (srcLayer.alpha_lock ? 2u : 0u) |
                                          (srcLayer.clip ? 4u : 0u));
    rec.name = srcLayer.name + " (copie)";

    std::vector<std::uint8_t> px(kTileBytes);
    std::vector<std::uint8_t> packed(kTileBytes);
    const std::uint16_t lid = static_cast<std::uint16_t>(layerId);
    for (std::uint16_t ty = 0; ty < engine_->tilesY_; ++ty) {
        for (std::uint16_t tx = 0; tx < engine_->tilesX_; ++tx) {
            const TileKey key = makeTileKey(lid, tx, ty);
            if (engine_->tileStore_->state(key) == TileState::Empty) {
                continue;
            }
            engine_->tileStore_->read(key, px.data());
            std::uint32_t first = 0;
            std::memcpy(&first, px.data(), 4);
            bool uniform = true;
            for (std::size_t i = 4; i < kTileBytes && uniform; i += 4) {
                uniform = std::memcmp(px.data() + i, px.data(), 4) == 0;
            }
            if (uniform && first == 0u) {
                continue;
            }
            TilePatchEntry te;
            te.tx = tx;
            te.ty = ty;
            if (uniform) {
                te.kind = 1u;
                te.uniform = first;
            } else {
                const int n = LZ4_compress_default(reinterpret_cast<const char*>(px.data()),
                                                   reinterpret_cast<char*>(packed.data()),
                                                   static_cast<int>(kTileBytes), static_cast<int>(kTileBytes) - 1);
                if (n > 0) {
                    te.kind = 2u;
                    te.data.assign(packed.begin(), packed.begin() + n);
                } else {
                    te.kind = 3u;
                    te.data = px;
                }
            }
            rec.tiles.push_back(std::move(te));
        }
    }

    return owner_.commitForkLayer(rec);
}

std::uint32_t HistoryPreviewCache::selectiveUndoTarget(int step, std::size_t& startIdx) {
    if (reloadJournalIfChanged() != ES_OK || step <= 0 || step > static_cast<int>(stepEnd_.size())) {
        return 0;
    }
    const auto index = static_cast<std::size_t>(step - 1);
    const auto previousEnd = index == 0 ? 0u : stepEnd_[index - 1];
    const auto endIdx = stepEnd_[index];
    if (endIdx <= previousEnd || endIdx > records_.size()) return 0;

    // Un trait annulé ou une commande intermédiaire peut précéder le trait validé dans la même étape.
    startIdx = endIdx - 1;
    if (records_[startIdx].type == RecordType::STROKE_END) {
        while (startIdx > previousEnd && records_[startIdx].type != RecordType::STROKE_BEGIN) {
            --startIdx;
        }
        if (records_[startIdx].type != RecordType::STROKE_BEGIN) return 0;
    }
    const JournalRecord& head = records_[startIdx];
    std::uint32_t targetLayer = 0;
    switch (head.type) {
    case RecordType::STROKE_BEGIN: {
        StrokeBeginPayload sb{};
        if (!decodeStrokeBegin(head.payload, sb)) {
            return 0;
        }
        targetLayer = sb.layerId;
        break;
    }
    case RecordType::FILL: {
        FillPayload fp{};
        if (!decodeFill(head.payload, fp)) {
            return 0;
        }
        targetLayer = fp.layerId;
        break;
    }
    case RecordType::TRANSFORM: {
        TransformRecord tr{};
        if (!decodeTransform(head.payload, tr)) {
            return 0;
        }
        targetLayer = tr.layerId;
        break;
    }
    case RecordType::SELECTION_ERASE: {
        SelectionEraseRecord sr{};
        if (!decodeSelectionErase(head.payload, sr)) {
            return 0;
        }
        targetLayer = sr.layerId;
        break;
    }
    default:
        return 0;
    }
    return owner_.findLayerIndex(targetLayer) >= 0 ? targetLayer : 0;
}

int HistoryPreviewCache::strokeAt(float x, float y, float tolerance) {
    if (reloadJournalIfChanged() != ES_OK) return 0;
    const auto activeId = owner_.activeLayerId_;
    const int activeIndex = owner_.findLayerIndex(activeId);
    if (activeIndex < 0) return 0;
    const auto& layer = owner_.layers_[static_cast<std::size_t>(activeIndex)];
    if (!layer.visible || layer.opacity <= 0.f || layer.alpha_lock || layer.clip) return 0;

    // Chercher dans la fin du journal. Les opérations raster ultérieures peuvent déplacer ou masquer un trait.
    constexpr std::size_t maxSteps = 64;
    constexpr std::size_t maxSamples = 2048;
    constexpr float maxArc = 8192.f;
    const auto first = stepEnd_.size() > maxSteps ? stepEnd_.size() - maxSteps : 0u;
    std::vector<StrokeSample> chunk;
    std::vector<BrushSample> samples;
    float searchedArc = 0.f;
    for (std::size_t step = stepEnd_.size(); step > first; --step) {
        const auto end = stepEnd_[step - 1];
        const auto previous = step == 1 ? 0u : stepEnd_[step - 2];
        if (end <= previous) return 0;
        const auto& terminal = records_[end - 1];
        if (terminal.type == RecordType::LAYER_OP) {
            LayerOpPayload op{};
            if (!decodeLayerOp(terminal.payload, op)) return 0;
            if (op.op == LayerOpKind::SetActive || op.op == LayerOpKind::SetName ||
                op.op == LayerOpKind::Add || op.op == LayerOpKind::Move) continue;
        }
        // Une opération que la recherche ne sait pas traverser (remplissage, retrait, masque...) : les traits plus
        // anciens ont pu être modifiés depuis. L'appelant l'explique au lieu de dire qu'il n'y a rien ici.
        if (terminal.type != RecordType::STROKE_END) return ES_ERR_UNSUPPORTED;
        std::size_t begin = end - 1;
        while (begin > previous && records_[begin].type != RecordType::STROKE_BEGIN) --begin;
        StrokeBeginPayload stroke{};
        if (records_[begin].type != RecordType::STROKE_BEGIN ||
            !decodeStrokeBegin(records_[begin].payload, stroke)) return 0;
        if (stroke.layerId != activeId) continue;
        if (stroke.params.erase || !stroke.selection.whole || stroke.symmetryMode != ES_SYM_NONE ||
            stroke.preset == ES_BRUSH_SMUDGE || stroke.preset == ES_BRUSH_WATERCOLOR || stroke.params.mixRatio > 0.f) {
            return ES_ERR_UNSUPPORTED;
        }
        if (stroke.opacity <= 0.f) continue;

        samples.clear();
        float arc = 0.f;
        float maxSegment = 0.f;
        float minX = x, maxX = x, minY = y, maxY = y;
        for (auto i = begin + 1; i < end - 1; ++i) {
            const auto& record = records_[i];
            if (record.type != RecordType::STROKE_SAMPLES ||
                record.payload.size() > maxSamples * 24u + 8u ||
                !decodeStrokeSamples(record.payload, chunk) || chunk.size() > maxSamples - samples.size()) {
                return ES_ERR_UNSUPPORTED;
            }
            for (const auto& p : chunk) {
                if (samples.empty()) {
                    minX = maxX = p.x;
                    minY = maxY = p.y;
                } else {
                    const float segment = std::hypot(p.x - samples.back().x, p.y - samples.back().y);
                    arc += segment;
                    maxSegment = std::max(maxSegment, segment);
                    minX = std::min(minX, p.x);
                    maxX = std::max(maxX, p.x);
                    minY = std::min(minY, p.y);
                    maxY = std::max(maxY, p.y);
                }
                if (arc > maxArc) return ES_ERR_UNSUPPORTED;
                samples.push_back(BrushSample{p.x, p.y, p.t, p.pressure, p.tilt, p.orientation});
            }
        }
        const float reach = stroke.params.baseRadius * (stroke.params.maxRadiusFactor + 1.f) *
            (stroke.params.scatter + 4.f) + maxSegment * 2.f + tolerance;
        if (x < minX - reach || x > maxX + reach || y < minY - reach || y > maxY + reach) continue;
        searchedArc += arc;
        if (searchedArc > 4.f * maxArc) return ES_ERR_UNSUPPORTED;
        const auto dabs = buildStroke(stroke.params, stroke.seed, samples.data(), static_cast<int>(samples.size()));
        for (const auto& dab : dabs) {
            const float dx = x - dab.x;
            const float dy = y - dab.y;
            const float reach = dabBoundsRadius(dab) + tolerance;
            if (std::abs(dx) > reach || std::abs(dy) > reach || dab.flow <= 0.f) continue;
            const auto frame = pixel_math::makeDabFrame(dab);
            if (pixel_math::dabDistance(frame, dx, dy) <= dab.radius + tolerance) return static_cast<int>(step);
        }
    }
    return 0;
}

int HistoryPreviewCache::canSelectiveUndo(int step) {
    std::size_t startIdx = 0;
    return selectiveUndoTarget(step, startIdx) != 0 ? 1 : 0;
}

int HistoryPreviewCache::selectiveUndo(int step) {
    std::size_t startIdx = 0;
    const auto targetLayer = selectiveUndoTarget(step, startIdx);
    if (targetLayer == 0) return ES_ERR_STATE;
    const auto endIdx = stepEnd_[static_cast<std::size_t>(step - 1)];

    int rc = ES_OK;
    if (!engine_) {
        rc = rebuildTempEngine();
        if (rc != ES_OK) {
            return rc;
        }
        takeSnapshot(0, 0);
    }

    // Repartir de l'instantané immédiatement antérieur à `step`, rejouer [snap .. startIdx) puis [endIdx .. fin).
    const Snapshot* best = nullptr;
    for (const auto& sp : snapshots_) {
        if (sp->step <= step - 1) {
            best = sp.get();
        }
    }
    if (best == nullptr || !restoreSnapshot(*best)) {
        destroyTempEngine();
        rc = rebuildTempEngine();
        if (rc != ES_OK) {
            return rc;
        }
        takeSnapshot(0, 0);
    }
    if (startIdx > cursorIdx_) {
        rc = engine_->replayRecords(records_, cursorIdx_, startIdx);
        if (rc != ES_OK) {
            destroyTempEngine();
            return rc;
        }
    }
    if (endIdx < records_.size()) {
        rc = engine_->replayRecords(records_, endIdx, records_.size());
        if (rc != ES_OK) {
            destroyTempEngine();
            return rc;
        }
    }
    // L'état du moteur temporaire ne correspond plus à la frise : on le libère après extraction.
    SelectiveUndoRecord sur;
    sur.targetStep = static_cast<std::uint32_t>(step);
    sur.layerId = targetLayer;

    std::vector<std::uint8_t> newPx(kTileBytes);
    std::vector<std::uint8_t> curPx(kTileBytes);
    std::vector<std::uint8_t> packed(kTileBytes);
    const std::uint16_t lid = static_cast<std::uint16_t>(targetLayer);
    for (std::uint16_t ty = 0; ty < engine_->tilesY_; ++ty) {
        for (std::uint16_t tx = 0; tx < engine_->tilesX_; ++tx) {
            const TileKey key = makeTileKey(lid, tx, ty);
            const bool newEmpty = (engine_->tileStore_->state(key) == TileState::Empty);
            const bool curEmpty = (owner_.tileStore_->state(key) == TileState::Empty);
            if (newEmpty && curEmpty) {
                continue;
            }
            if (newEmpty) {
                std::fill(newPx.begin(), newPx.end(), 0u);
            } else {
                engine_->tileStore_->read(key, newPx.data());
            }
            if (curEmpty) {
                std::fill(curPx.begin(), curPx.end(), 0u);
            } else {
                owner_.tileStore_->read(key, curPx.data());
            }
            if (std::memcmp(newPx.data(), curPx.data(), kTileBytes) == 0) {
                continue;
            }
            TilePatchEntry te;
            te.tx = tx;
            te.ty = ty;
            std::uint32_t first = 0;
            std::memcpy(&first, newPx.data(), 4);
            bool uniform = true;
            for (std::size_t i = 4; i < kTileBytes && uniform; i += 4) {
                uniform = std::memcmp(newPx.data() + i, newPx.data(), 4) == 0;
            }
            if (uniform && first == 0u) {
                te.kind = 0u;
            } else if (uniform) {
                te.kind = 1u;
                te.uniform = first;
            } else {
                const int n = LZ4_compress_default(reinterpret_cast<const char*>(newPx.data()),
                                                   reinterpret_cast<char*>(packed.data()),
                                                   static_cast<int>(kTileBytes), static_cast<int>(kTileBytes) - 1);
                if (n > 0) {
                    te.kind = 2u;
                    te.data.assign(packed.begin(), packed.begin() + n);
                } else {
                    te.kind = 3u;
                    te.data = newPx;
                }
            }
            sur.tiles.push_back(std::move(te));
        }
    }
    destroyTempEngine();
    return owner_.commitSelectiveUndo(sur);
}

} // namespace esquisse
