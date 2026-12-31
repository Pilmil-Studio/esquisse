#include "core/HistoryPreview.hpp"

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <cmath>
#include <cstring>
#include <deque>
#include <dirent.h>
#include <functional>
#include <map>
#include <set>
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
    case RecordType::TEXT_LAYER:
    case RecordType::LIQUIFY:
    case RecordType::VECTOR_OP:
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
                for (const TileKey key : {colorKey, colorKey | kLayerMask8Plane}) {
                    if (e.tileStore_->state(key) == TileState::Empty) {
                        continue;
                    }
                    const std::size_t bytes = tileBytes(key);
                    const bool mask = isLayerMask8Key(key);
                    e.tileStore_->read(key, px.data());
                    if (mask) {   // le reste du tampon (256 Ko) ne doit pas entrer dans l'empreinte
                        std::fill(px.begin() + static_cast<std::ptrdiff_t>(bytes), px.end(), std::uint8_t{0});
                    }
                    std::uint32_t first = 0;
                    std::memcpy(&first, px.data(), 4);
                    if (mask) {
                        first = px[0];   // tuile de masque uniforme : l'octet répété (0 compris)
                    }
                    bool uniform = true;
                    for (std::size_t i = mask ? 1u : 4u; i < bytes && uniform; i += mask ? 1u : 4u) {
                        uniform = std::memcmp(px.data() + i, px.data(), mask ? 1u : 4u) == 0;
                    }
                    SnapTile t;
                    t.key = key;
                    if (uniform) {
                        if (first == 0 && !mask) {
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
                                                       static_cast<int>(bytes), static_cast<int>(bytes) - 1);
                    if (n > 0) {
                        t.kind = SnapTile::Kind::Lz4;
                        t.data = std::make_shared<const std::vector<std::uint8_t>>(packed.begin(), packed.begin() + n);
                    } else {
                        t.kind = SnapTile::Kind::Raw;
                        t.data = std::make_shared<const std::vector<std::uint8_t>>(
                            px.begin(), px.begin() + static_cast<std::ptrdiff_t>(bytes));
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
    for (const std::uint32_t id : ids) {
        const std::uint16_t lid = static_cast<std::uint16_t>(id);
        for (std::uint16_t ty = 0; ty < e.tilesY_; ++ty) {
            for (std::uint16_t tx = 0; tx < e.tilesX_; ++tx) {
                const TileKey colorKey = makeTileKey(lid, tx, ty);
                for (const TileKey key : {colorKey, colorKey | kLayerMask8Plane}) {
                    const std::size_t bytes = tileBytes(key);
                    const auto it = std::lower_bound(snap.tiles.begin(), snap.tiles.end(), key,
                                                     [](const SnapTile& a, TileKey k) { return a.key < k; });
                    if (it == snap.tiles.end() || it->key != key) {
                        if (e.tileStore_->state(key) != TileState::Empty) {
                            e.storeTile(key, nullptr);
                        }
                        continue;
                    }
                    switch (it->kind) {
                    case SnapTile::Kind::Uniform: {
                        if (isLayerMask8Key(key)) {
                            std::memset(px.data(), static_cast<int>(it->uniform & 0xFFu), bytes);
                        } else {
                            std::uint32_t* w = reinterpret_cast<std::uint32_t*>(px.data());
                            std::fill(w, w + kTilePixels, it->uniform);
                        }
                        break;
                    }
                    case SnapTile::Kind::Lz4:
                        if (LZ4_decompress_safe(reinterpret_cast<const char*>(it->data->data()),
                                                reinterpret_cast<char*>(px.data()),
                                                static_cast<int>(it->data->size()),
                                                static_cast<int>(bytes)) != static_cast<int>(bytes)) {
                            return false;
                        }
                        break;
                    case SnapTile::Kind::Raw:
                        std::memcpy(px.data(), it->data->data(), bytes);
                        break;
                    }
                    e.storeTile(key, px.data());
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
    engine_->copySuffix_ = owner_.copySuffix_;
    engine_->brushTips_ = owner_.brushTips_;
    engine_->provenanceEnabled_ = false;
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
    JournalReadResult jr = JournalReader::readFrom(path, 0);
    if (jr.status != DocStatus::Ok && jr.status != DocStatus::NotFound) {
        return owner_.docStatusToEs(jr.status);
    }
    // Genèse et sessions n'ont aucun effet graphique : retirées ici, elles ne s'intercalent pas entre deux étapes que
    // l'analyse ci-dessous suppose voisines.
    jr.records.erase(std::remove_if(jr.records.begin(), jr.records.end(), [](const JournalRecord& rec) {
        return rec.type == RecordType::PROVENANCE_GENESIS || rec.type == RecordType::PROVENANCE_SESSION;
    }), jr.records.end());
    // Le journal ne fait que croître : un préfixe inchangé garde curseur et vignettes. S'il a rétréci
    // (ou si le préfixe diffère), tout est invalidé.
    bool prefixKept = journalLoaded_ && size > journalSize_ && jr.records.size() >= records_.size();
    if (prefixKept && !records_.empty()) {
        prefixKept = jr.records[records_.size() - 1] == records_.back();
    }
    records_ = std::move(jr.records);
    stepEnd_.clear();
    bool inStroke = false;
    for (std::size_t i = 0; i < records_.size(); ++i) {
        if (completesStep(records_[i].type, inStroke)) {
            stepEnd_.push_back(i + 1);
        }
    }
    selectiveSteps_.clear();
    bool redoLater = false;   // un « rétablir » plus loin a pu refaire le retrait annulé
    for (std::size_t s = stepEnd_.size(); s-- > 0;) {
        const JournalRecord& rec = records_[stepEnd_[s] - 1];
        redoLater = redoLater || rec.type == RecordType::REDO;
        SelectiveUndoRecord sur{};
        if (rec.type != RecordType::SELECTIVE_UNDO || !decodeSelectiveUndo(rec.payload, sur) || sur.tiles.empty()) {
            continue;
        }
        // Enregistrements voisins : une opération de toile intercalée (non comptée comme étape) serait annulée à la place.
        const bool undone = !redoLater && s + 1 < stepEnd_.size() && stepEnd_[s + 1] == stepEnd_[s] + 1 &&
                            records_[stepEnd_[s]].type == RecordType::UNDO;
        selectiveSteps_.push_back(
            {static_cast<int>(s + 1), static_cast<int>(sur.targetStep), sur.layerId, undone, sur.keep});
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
    rec.name = srcLayer.name + " (" + owner_.copySuffix_ + ")";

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

bool HistoryPreviewCache::stepHead(int step, std::size_t& startIdx) const {
    if (step <= 0 || step > static_cast<int>(stepEnd_.size())) return false;
    const auto index = static_cast<std::size_t>(step - 1);
    const auto previousEnd = index == 0 ? 0u : stepEnd_[index - 1];
    const auto endIdx = stepEnd_[index];
    if (endIdx <= previousEnd || endIdx > records_.size()) return false;

    // Un trait annulé ou une commande intermédiaire peut précéder le trait validé dans la même étape.
    startIdx = endIdx - 1;
    if (records_[startIdx].type == RecordType::STROKE_END) {
        while (startIdx > previousEnd && records_[startIdx].type != RecordType::STROKE_BEGIN) {
            --startIdx;
        }
        if (records_[startIdx].type != RecordType::STROKE_BEGIN) return false;
    }
    return true;
}

bool HistoryPreviewCache::isTargetOfSelectiveUndo(int step, std::uint32_t layerId) const {
    return std::any_of(selectiveSteps_.begin(), selectiveSteps_.end(), [&](const SelectiveStep& s) {
        return s.target == step && s.layerId == layerId && !s.undone && s.keep <= 0.f;
    });
}

bool HistoryPreviewCache::planSelectiveReplay(int step, std::uint32_t layerId, float keep, SelectiveReplay& plan) const {
    if (isTargetOfSelectiveUndo(step, layerId)) return false;
    // Étape -> part d'opacité conservée au rejeu (0 = sautée).
    std::map<int, float> altered{{step, keep}};
    std::set<int> patches;
    // Sauter un correctif antérieur oblige à réécrire sa cible, donc à repartir de plus tôt et à revoir les correctifs
    // qui suivent. Les atténuations d'un même trait se multiplient.
    for (bool grew = true; grew;) {
        grew = false;
        for (const SelectiveStep& s : selectiveSteps_) {
            if (s.undone || s.layerId != layerId || s.step <= altered.begin()->first || patches.count(s.step) != 0) continue;
            if (s.target <= 0 || s.target >= s.step) return false;
            patches.insert(s.step);
            altered[s.step] = 0.f;
            const auto target = altered.emplace(s.target, s.keep);
            if (!target.second) target.first->second *= s.keep;
            grew = true;
        }
    }
    plan.firstStep = altered.begin()->first;
    plan.skips.clear();
    plan.fades.clear();
    for (const auto& [s, factor] : altered) {
        std::size_t begin = 0;
        if (!stepHead(s, begin)) return false;
        if (factor <= 0.f) {
            plan.skips.emplace_back(begin, stepEnd_[static_cast<std::size_t>(s - 1)]);
        } else if (records_[begin].type == RecordType::STROKE_BEGIN) {
            plan.fades.emplace_back(begin, factor);
        } else {
            return false;
        }
    }
    // Une atténuation seule garde les mêmes entrées d'annulation : rien à vérifier.
    if (altered.size() == 1) return keep > 0.f || undoTargetsStayKnown(plan);
    // Plusieurs étapes modifiées : on refuse tout « annuler » ou « rétablir » plus récent, hors paire avec un retrait.
    for (int s = plan.firstStep + 1; s <= static_cast<int>(stepEnd_.size()); ++s) {
        const RecordType t = records_[stepEnd_[static_cast<std::size_t>(s - 1)] - 1].type;
        const bool undoesSelective = std::any_of(selectiveSteps_.begin(), selectiveSteps_.end(),
            [s](const SelectiveStep& sel) { return sel.undone && sel.step == s - 1; });
        if ((t == RecordType::UNDO && !undoesSelective) || t == RecordType::REDO) return false;
    }
    return true;
}

// « Annuler » et « rétablir » dépilent la dernière entrée, quelle qu'elle soit. Après un saut, ils ne sont sûrs que
// s'ils visent une entrée posée après lui, dont l'existence ne dépend pas des pixels : un trait peint sur la toile (ses
// tuiles viennent de ses tampons), un correctif ou une copie de calque déjà enregistrés. Toute autre opération rend le
// sommet incertain.
bool HistoryPreviewCache::undoTargetsStayKnown(const SelectiveReplay& plan) const {
    int depth = 0;      // entrées sûres au sommet de la pile d'annulation
    int redoable = 0;   // de même pour la pile de rétablissement
    std::size_t skip = 0;
    std::size_t begin = 0;
    const float cw = static_cast<float>(owner_.cfg_.canvas_w);
    const float ch = static_cast<float>(owner_.cfg_.canvas_h);
    const auto pushesAnEntry = [&](std::size_t beginIdx, std::size_t endIdx) {
        StrokeBeginPayload stroke{};
        if (!decodeStrokeBegin(records_[beginIdx].payload, stroke) || stroke.targetMask) return false;
        const int layer = owner_.findLayerIndex(stroke.layerId);
        if (layer >= 0 && owner_.layers_[static_cast<std::size_t>(layer)].isVector()) return false;
        std::vector<StrokeSample> samples;
        for (std::size_t i = beginIdx + 1; i < endIdx; ++i) {
            if (records_[i].type != RecordType::STROKE_SAMPLES || !decodeStrokeSamples(records_[i].payload, samples)) continue;
            for (const StrokeSample& p : samples) {
                if (p.x >= 0.f && p.y >= 0.f && p.x < cw && p.y < ch) return true;
            }
        }
        return false;
    };
    for (std::size_t i = plan.skips.front().first; i < records_.size(); ++i) {
        if (skip < plan.skips.size() && i == plan.skips[skip].first) {
            i = plan.skips[skip++].second - 1;
            continue;
        }
        const JournalRecord& rec = records_[i];
        switch (rec.type) {
        case RecordType::STROKE_BEGIN:
            begin = i;
            break;
        case RecordType::STROKE_SAMPLES:
        case RecordType::CLONE_SOURCE:
            break;
        case RecordType::STROKE_END:
            depth = pushesAnEntry(begin, i) ? depth + 1 : 0;
            redoable = 0;
            break;
        case RecordType::UNDO:
            if (depth == 0) return false;
            --depth;
            ++redoable;
            break;
        case RecordType::REDO:
            if (redoable == 0) return false;
            --redoable;
            ++depth;
            break;
        case RecordType::FORK_LAYER:
            ++depth;
            redoable = 0;
            break;
        case RecordType::SELECTIVE_UNDO: {
            SelectiveUndoRecord sur{};
            if (!decodeSelectiveUndo(rec.payload, sur)) return false;
            if (!sur.tiles.empty()) {
                ++depth;
                redoable = 0;
            }
            break;
        }
        case RecordType::LAYER_OP: {
            LayerOpPayload op{};
            if (decodeLayerOp(rec.payload, op) && op.op == LayerOpKind::SetActive) break;
            depth = redoable = 0;
            break;
        }
        default:
            depth = redoable = 0;
            break;
        }
    }
    return true;
}

std::uint32_t HistoryPreviewCache::selectiveUndoTarget(int step, std::size_t& startIdx) {
    if (reloadJournalIfChanged() != ES_OK || !stepHead(step, startIdx)) {
        return 0;
    }
    const JournalRecord& head = records_[startIdx];
    std::uint32_t targetLayer = 0;
    switch (head.type) {
    case RecordType::STROKE_BEGIN: {
        StrokeBeginPayload sb{};
        if (!decodeStrokeBegin(head.payload, sb) || sb.targetMask) {
            return 0;
        }
        targetLayer = sb.layerId;
        break;
    }
    case RecordType::FILL: {
        FillPayload fp{};
        if (!decodeFill(head.payload, fp) || fp.targetMask) {
            return 0;
        }
        targetLayer = fp.layerId;
        break;
    }
    case RecordType::TRANSFORM: {
        TransformRecord tr{};
        if (!decodeTransform(head.payload, tr) || tr.withMask) {
            return 0;
        }
        targetLayer = tr.layerId;
        break;
    }
    case RecordType::SELECTION_ERASE: {
        SelectionEraseRecord sr{};
        if (!decodeSelectionErase(head.payload, sr) || sr.targetMask) {
            return 0;
        }
        targetLayer = sr.layerId;
        break;
    }
    default:
        return 0;
    }
    const int idx = owner_.findLayerIndex(targetLayer);
    // Calque vectoriel : un différentiel de tuiles laisserait la géométrie, qui redessinerait le trait retiré.
    return idx >= 0 && !owner_.layers_[static_cast<std::size_t>(idx)].isVector() ? targetLayer : 0;
}

namespace {

constexpr std::size_t kStrokeMaxSamples = 2048;
constexpr float kStrokeMaxArc = 8192.f;

std::uint64_t strokeTileKey(std::uint32_t layerId, int tx, int ty) noexcept {
    return (static_cast<std::uint64_t>(layerId) << 32) | (static_cast<std::uint64_t>(ty & 0xFFFF) << 16) |
           static_cast<std::uint64_t>(tx & 0xFFFF);
}

}  // namespace

// Index borné des traits récents. Les étapes sont classées du plus ancien au plus récent :
//  - trait de peinture reconstructible (Stroke) : candidat, repéré par son emprise puis par ses tampons ;
//  - trait qui modifie l'existant (gomme, estompe, aquarelle, mélange, clonage) : Blocker, il n'empêche la recherche que
//    sous son emprise (ailleurs il ne change aucun pixel du trait visé) ;
//  - retrait sélectif lisible : aucune barrière ;
//  - opération raster sur un calque (remplissage, transformation, effacement de sélection, import, masque, retrait) ou
//    opération que l'on ne sait pas interpréter : barrière, elle borne la recherche pour ce calque (ou pour tous).
// Les imports raster ne sont jamais candidats ; ceux d'un autre calque ne gênent pas la recherche.
void HistoryPreviewCache::rebuildStrokeIndex() {
    StrokeIndex& idx = strokeIndex_;
    const std::uint64_t lastSeq = records_.empty() ? 0u : records_.back().seq;
    if (idx.valid && idx.journalSize == journalSize_ && idx.recordCount == records_.size() && idx.lastSeq == lastSeq) {
        return;
    }
    idx = StrokeIndex{};
    idx.valid = true;
    idx.journalSize = journalSize_;
    idx.recordCount = records_.size();
    idx.lastSeq = lastSeq;

    const int cw = static_cast<int>(owner_.cfg_.canvas_w);
    const int ch = static_cast<int>(owner_.cfg_.canvas_h);
    const int tilesX = std::max(1, (cw + kSelectionTileSize - 1) / kSelectionTileSize);
    const int tilesY = std::max(1, (ch + kSelectionTileSize - 1) / kSelectionTileSize);
    auto raise = [&](std::uint32_t layerId, std::uint32_t step) {
        std::uint32_t& b = idx.barrier[layerId];
        b = std::max(b, step);
    };
    auto insertEntry = [&](const IndexEntry& entry) {
        const bool wrapX = (entry.tileableMode == 1u || entry.tileableMode == 2u);
        const bool wrapY = (entry.tileableMode == 1u || entry.tileableMode == 3u);
        // Un trait (ou une zone) entièrement hors de la toile n'a rien de visible.
        if ((!wrapX && (entry.maxX < -kStrokeIndexMaxTolerance ||
                        entry.minX > static_cast<float>(cw) + kStrokeIndexMaxTolerance)) ||
            (!wrapY && (entry.maxY < -kStrokeIndexMaxTolerance ||
                        entry.minY > static_cast<float>(ch) + kStrokeIndexMaxTolerance))) {
            return;
        }
        const std::uint16_t id = static_cast<std::uint16_t>(idx.entries.size());
        idx.entries.push_back(entry);
        const auto toTile = [](float v, int tiles) {
            const int t = static_cast<int>(std::floor(v / static_cast<float>(kSelectionTileSize)));
            return std::clamp(t, 0, tiles - 1);
        };
        int tx0 = toTile(entry.minX - kStrokeIndexMaxTolerance, tilesX);
        int tx1 = toTile(entry.maxX + kStrokeIndexMaxTolerance, tilesX);
        int ty0 = toTile(entry.minY - kStrokeIndexMaxTolerance, tilesY);
        int ty1 = toTile(entry.maxY + kStrokeIndexMaxTolerance, tilesY);
        // Trait raccordé qui déborde : il réapparaît au bord opposé, on le range sur toute la rangée ou la colonne.
        if (wrapX && (entry.minX - kStrokeIndexMaxTolerance < 0.f ||
                      entry.maxX + kStrokeIndexMaxTolerance >= static_cast<float>(cw))) {
            tx0 = 0;
            tx1 = tilesX - 1;
        }
        if (wrapY && (entry.minY - kStrokeIndexMaxTolerance < 0.f ||
                      entry.maxY + kStrokeIndexMaxTolerance >= static_cast<float>(ch))) {
            ty0 = 0;
            ty1 = tilesY - 1;
        }
        if ((tx1 - tx0 + 1) * (ty1 - ty0 + 1) > kStrokeIndexMaxTilesPerEntry) {
            idx.wide[entry.layerId].push_back(id);
        } else {
            for (int ty = ty0; ty <= ty1; ++ty) {
                for (int tx = tx0; tx <= tx1; ++tx) {
                    idx.tiles[strokeTileKey(entry.layerId, tx, ty)].push_back(id);
                }
            }
        }
    };

    // Source de clonage en vigueur à l'enregistrement `cloneScan` : elle fait de tout trait de peinture une copie.
    bool cloneActive = false;
    std::size_t cloneScan = 0;
    const auto cloneActiveAt = [&](std::size_t recordIdx) {
        for (; cloneScan < recordIdx; ++cloneScan) {
            CloneSourceRecord source{};
            if (records_[cloneScan].type == RecordType::CLONE_SOURCE) {
                cloneActive = !decodeCloneSource(records_[cloneScan].payload, source) || source.active;
            }
        }
        return cloneActive;
    };

    const std::size_t first = stepEnd_.size() > kStrokeIndexSteps ? stepEnd_.size() - kStrokeIndexSteps : 0u;
    for (std::size_t s = first; s < stepEnd_.size(); ++s) {
        const std::uint32_t step = static_cast<std::uint32_t>(s + 1);
        const std::size_t end = stepEnd_[s];
        const std::size_t previous = s == 0 ? 0u : stepEnd_[s - 1];
        if (end <= previous || end > records_.size()) {
            raise(0, step);
            continue;
        }
        // Recadrage, retournement... ne comptent pas comme une étape : ils précèdent celle qui se termine ici et
        // déplacent les pixels de tous les traits antérieurs.
        for (std::size_t i = previous; i + 1 < end; ++i) {
            if (records_[i].type == RecordType::CANVAS_OP) raise(0, step - 1);
        }
        const JournalRecord& terminal = records_[end - 1];
        switch (terminal.type) {
        case RecordType::CLONE_SOURCE:   // choisir une source ne change aucun pixel
            break;
        case RecordType::SELECTIVE_UNDO: {
            SelectiveUndoRecord sur{};
            if (!decodeSelectiveUndo(terminal.payload, sur)) {
                raise(0, step);
            }
            break;
        }
        case RecordType::LAYER_OP: {
            LayerOpPayload op{};
            if (!decodeLayerOp(terminal.payload, op)) {
                raise(0, step);
                break;
            }
            switch (op.op) {
            case LayerOpKind::SetActive:
            case LayerOpKind::SetRelief:  // éclairage : aucun pixel ne change
            case LayerOpKind::SetName:
            case LayerOpKind::Add:
            case LayerOpKind::Move:
            case LayerOpKind::DetachRasterLink:
            case LayerOpKind::AddRasterLink:
            case LayerOpKind::SetRasterAffine:
            case LayerOpKind::SetVisibility:
            case LayerOpKind::SetProps:   // visibilité, opacité, mode : aucun pixel ne change
            case LayerOpKind::GroupAdd:
            case LayerOpKind::Reparent:
            case LayerOpKind::Ungroup:
            case LayerOpKind::GroupWrap:
            case LayerOpKind::MaskAdd:    // le masque courant est lu au moment du toucher (hiddenByMask)
            case LayerOpKind::MaskInvert:
            case LayerOpKind::MaskEnable:
                break;
            case LayerOpKind::ShadePass:   // lit l'encrage et crée le calque d'ombre
                raise(op.layerId, step);
                raise(op.newLayerId, step);
                break;
            case LayerOpKind::MaskRemove:
                if (op.maskFlag) raise(op.layerId, step);   // appliqué aux pixels
                break;
            default:   // Remove, SetMask... : ne concernent que le calque visé
                raise(op.layerId, step);
                break;
            }
            break;
        }
        case RecordType::IMPORT: {
            ImportPayload imp{};
            raise(decodeImport(terminal.payload, imp) ? imp.layerId : 0u, step);
            break;
        }
        case RecordType::FILL: {
            FillPayload fp{};
            raise(decodeFill(terminal.payload, fp) ? fp.layerId : 0u, step);
            break;
        }
        case RecordType::TRANSFORM: {
            TransformRecord tr{};
            raise(decodeTransform(terminal.payload, tr) ? tr.layerId : 0u, step);
            break;
        }
        case RecordType::TRANSFORM_MESH: {
            TransformMeshRecord tr{};
            raise(decodeTransformMesh(terminal.payload, tr) ? tr.layerId : 0u, step);
            break;
        }
        case RecordType::LIQUIFY: {
            LiquifyRecord lr{};
            if (!decodeLiquify(terminal.payload, lr)) {
                raise(0, step);
                break;
            }
            const std::size_t nPts = lr.xy.size() / 2u;
            if (nPts == 0u) break;
            float minX = lr.xy[0], maxX = lr.xy[0];
            float minY = lr.xy[1], maxY = lr.xy[1];
            for (std::size_t i = 1; i < nPts; ++i) {
                minX = std::min(minX, lr.xy[2u * i]);
                maxX = std::max(maxX, lr.xy[2u * i]);
                minY = std::min(minY, lr.xy[2u * i + 1u]);
                maxY = std::max(maxY, lr.xy[2u * i + 1u]);
            }
            const float reach = std::max(0.f, lr.radiusPx) + 2.f;
            IndexEntry entry;
            entry.step = step;
            entry.layerId = lr.layerId;
            entry.kind = IndexKind::Blocker;
            entry.minX = minX - reach;
            entry.minY = minY - reach;
            entry.maxX = maxX + reach;
            entry.maxY = maxY + reach;
            insertEntry(entry);
            break;
        }
        case RecordType::SELECTION_ERASE: {
            SelectionEraseRecord sr{};
            raise(decodeSelectionErase(terminal.payload, sr) ? sr.layerId : 0u, step);
            break;
        }
        case RecordType::STROKE_END: {
            std::size_t begin = end - 1;
            while (begin > previous && records_[begin].type != RecordType::STROKE_BEGIN) --begin;
            StrokeBeginPayload stroke{};
            if (records_[begin].type != RecordType::STROKE_BEGIN ||
                !decodeStrokeBegin(records_[begin].payload, stroke)) {
                raise(0, step);
                break;
            }
            // Trait sans effet visible, ou dans un masque : aucun pixel de calque n'en vient.
            if (stroke.opacity <= 0.f || stroke.targetMask) break;

            IndexEntry entry;
            entry.step = step;
            entry.layerId = stroke.layerId;
            entry.beginIdx = begin;
            entry.endIdx = end;
            std::vector<BrushSample> samples;
            float arc = 0.f;
            float maxSegment = 0.f;
            if (!decodeStrokeEntry(entry, stroke, samples, arc, maxSegment)) {
                raise(stroke.layerId, step);   // trop long ou illisible : on ne sait pas le repérer
                break;
            }
            if (samples.empty()) break;
            entry.arc = arc;

            const Engine::SymmetryOptions sym = Engine::symmetryOf(stroke);
            const int branches = Engine::symmetryBranchCount(sym);
            float minX = samples[0].x, maxX = samples[0].x, minY = samples[0].y, maxY = samples[0].y;
            for (const BrushSample& p : samples) {
                Dab d;
                d.x = p.x;
                d.y = p.y;
                for (int b = 0; b < branches; ++b) {
                    const Dab t = Engine::transformDabForBranch(d, sym, b);
                    minX = std::min(minX, t.x);
                    maxX = std::max(maxX, t.x);
                    minY = std::min(minY, t.y);
                    maxY = std::max(maxY, t.y);
                }
            }
            const bool modifiesPixels = stroke.params.erase || stroke.preset == ES_BRUSH_SMUDGE ||
                stroke.preset == ES_BRUSH_WATERCOLOR || stroke.params.mixRatio > 0.f || !stroke.wetMap.empty() ||
                stroke.preset == ES_BRUSH_CLONE || cloneActiveAt(begin);
            entry.tileableMode = stroke.tileableMode;
            entry.kind = modifiesPixels ? IndexKind::Blocker : IndexKind::Stroke;
            const float reach = stroke.params.baseRadius * (stroke.params.maxRadiusFactor + 1.f) *
                                    (stroke.params.scatter + 4.f) + maxSegment * 2.f;
            entry.minX = minX - reach;
            entry.minY = minY - reach;
            entry.maxX = maxX + reach;
            entry.maxY = maxY + reach;
            insertEntry(entry);
            break;
        }
        default:
            // Annuler, rétablir, effets de calque, texte, dégradé... : on ne sait pas lesquels de ces pixels le trait
            // visé a pu perdre ou gagner.
            raise(0, step);
            break;
        }
    }
    for (std::size_t i = stepEnd_.empty() ? 0u : stepEnd_.back(); i < records_.size(); ++i) {
        if (records_[i].type == RecordType::CANVAS_OP) raise(0, static_cast<std::uint32_t>(stepEnd_.size()));
    }
}

bool HistoryPreviewCache::decodeStrokeEntry(const IndexEntry& entry, StrokeBeginPayload& stroke,
                                            std::vector<BrushSample>& samples, float& arc, float& maxSegment) {
    samples.clear();
    arc = 0.f;
    maxSegment = 0.f;
    if (entry.beginIdx >= records_.size() || entry.endIdx > records_.size() || entry.endIdx < entry.beginIdx + 2 ||
        !decodeStrokeBegin(records_[entry.beginIdx].payload, stroke)) {
        return false;
    }
    std::vector<StrokeSample> chunk;
    for (auto i = entry.beginIdx + 1; i + 1 < entry.endIdx; ++i) {
        const JournalRecord& record = records_[i];
        if (record.type != RecordType::STROKE_SAMPLES ||
            record.payload.size() > kStrokeMaxSamples * 24u + 8u ||
            !decodeStrokeSamples(record.payload, chunk) || chunk.size() > kStrokeMaxSamples - samples.size()) {
            return false;
        }
        for (const auto& p : chunk) {
            if (!samples.empty()) {
                const float segment = std::hypot(p.x - samples.back().x, p.y - samples.back().y);
                arc += segment;
                maxSegment = std::max(maxSegment, segment);
            }
            if (arc > kStrokeMaxArc) return false;
            samples.push_back(BrushSample{p.x, p.y, p.t, p.pressure, p.tilt, p.orientation});
        }
    }
    return true;
}

// Reconstruit les tampons du trait (symétrie comprise) et cherche celui qui touche (x, y). La sélection active pendant
// le trait compte : un tampon dont la couverture historique est nulle autour du toucher n'a rien déposé ici.
bool HistoryPreviewCache::strokeHitsPoint(const IndexEntry& entry, float x, float y, float tolerance, float& arc,
                                          bool& unsupported) {
    StrokeBeginPayload stroke{};
    std::vector<BrushSample> samples;
    float maxSegment = 0.f;
    if (!decodeStrokeEntry(entry, stroke, samples, arc, maxSegment)) {
        unsupported = true;
        return false;
    }
    if (samples.empty()) return false;
    const auto dabs = buildStroke(stroke.params, stroke.seed, samples.data(), static_cast<int>(samples.size()));
    const Engine::SymmetryOptions sym = Engine::symmetryOf(stroke);
    const int branches = Engine::symmetryBranchCount(sym);

    const int cw = static_cast<int>(owner_.cfg_.canvas_w);
    const int ch = static_cast<int>(owner_.cfg_.canvas_h);
    std::vector<std::uint8_t> cover;
    int coverTx = -1, coverTy = -1;
    SelectionTileKind coverKind = SelectionTileKind::Full;
    const bool wrapX = (stroke.tileableMode == 1u || stroke.tileableMode == 2u);
    const bool wrapY = (stroke.tileableMode == 1u || stroke.tileableMode == 3u);
    const auto coveredAt = [&](float px, float py) {
        if (stroke.selection.whole) return true;
        const auto toPixel = [&](float v, int size, bool wraps) {
            const int i = static_cast<int>(std::floor(v));
            return wraps ? ((i % size) + size) % size : std::clamp(i, 0, size - 1);
        };
        const int ix = toPixel(px, cw, wrapX);
        const int iy = toPixel(py, ch, wrapY);
        const int tx = ix / kSelectionTileSize;
        const int ty = iy / kSelectionTileSize;
        if (tx != coverTx || ty != coverTy) {
            cover.resize(kSelectionTilePixels);
            coverKind = computeSelectionMaskTile(stroke.selection, tx, ty, cover.data());
            coverTx = tx;
            coverTy = ty;
        }
        if (coverKind == SelectionTileKind::Empty) return false;
        if (coverKind == SelectionTileKind::Full) return true;
        return cover[static_cast<std::size_t>(iy - ty * kSelectionTileSize) * kSelectionTileSize +
                     static_cast<std::size_t>(ix - tx * kSelectionTileSize)] > 0;
    };

    for (const Dab& base : dabs) {
        if (base.flow <= 0.f) continue;
        for (int b = 0; b < branches; ++b) {
            const Dab dab = Engine::transformDabForBranch(base, sym, b);
            float dx = x - dab.x;
            float dy = y - dab.y;
            if (wrapX) {   // copie du tampon la plus proche du toucher, d'un bord à l'autre
                dx = std::remainder(dx, static_cast<float>(cw));
            }
            if (wrapY) {
                dy = std::remainder(dy, static_cast<float>(ch));
            }
            const float reach = dabBoundsRadius(dab) + tolerance;
            if (std::abs(dx) > reach || std::abs(dy) > reach) continue;
            const auto frame = pixel_math::makeDabFrame(dab);
            if (pixel_math::dabDistance(frame, dx, dy) > dab.radius + tolerance) continue;
            if (coveredAt(x, y) || coveredAt(dab.x, dab.y)) return true;
        }
    }
    return false;
}

bool HistoryPreviewCache::hiddenByMask(std::uint32_t layerId, float x, float y, float radius, bool& visible) const {
    constexpr int kSide = static_cast<int>(kTileWidth);
    visible = false;
    std::vector<const LayerState*> masked;
    const LayerState* node = owner_.findNode(layerId);
    for (int guard = 0; node != nullptr && guard <= kGroupDepthHardMax; ++guard) {
        if (Engine::hasActiveMask(*node)) masked.push_back(node);
        node = node->parent_id == 0 ? nullptr : owner_.findNode(node->parent_id);
    }

    const int cw = static_cast<int>(owner_.cfg_.canvas_w);
    const int ch = static_cast<int>(owner_.cfg_.canvas_h);
    const int px = std::clamp(static_cast<int>(std::floor(x)), 0, cw - 1);
    const int py = std::clamp(static_cast<int>(std::floor(y)), 0, ch - 1);
    std::vector<std::uint8_t> maskPx(masked.empty() ? 0u : kMaskTileBytes);
    for (const LayerState* m : masked) {
        owner_.readMaskTile(*m, px / kSide, py / kSide, maskPx.data());
        if (maskPx[static_cast<std::size_t>(py % kSide) * kTileWidth + static_cast<std::size_t>(px % kSide)] == 0u) {
            return true;
        }
    }

    const int x0 = std::max(0, static_cast<int>(std::floor(x - radius)));
    const int y0 = std::max(0, static_cast<int>(std::floor(y - radius)));
    const int x1 = std::min(cw - 1, static_cast<int>(std::floor(x + radius)));
    const int y1 = std::min(ch - 1, static_cast<int>(std::floor(y + radius)));
    if (x0 > x1 || y0 > y1) return false;
    std::vector<std::uint8_t> rgba(kTileBytes);
    std::vector<std::uint8_t> shown(kMaskTileBytes);
    for (int ty = y0 / kSide; ty <= y1 / kSide && !visible; ++ty) {
        for (int tx = x0 / kSide; tx <= x1 / kSide && !visible; ++tx) {
            const TileKey key = makeTileKey(static_cast<std::uint16_t>(layerId), static_cast<std::uint16_t>(tx),
                                            static_cast<std::uint16_t>(ty));
            if (owner_.tileStore_->state(key) == TileState::Empty || !owner_.tileStore_->read(key, rgba.data())) continue;
            std::fill(shown.begin(), shown.end(), std::uint8_t{1});
            for (const LayerState* m : masked) {
                owner_.readMaskTile(*m, tx, ty, maskPx.data());
                for (std::size_t i = 0; i < shown.size(); ++i) shown[i] &= maskPx[i] != 0u ? 1u : 0u;
            }
            for (int iy = std::max(y0, ty * kSide); iy <= std::min(y1, (ty + 1) * kSide - 1) && !visible; ++iy) {
                for (int ix = std::max(x0, tx * kSide); ix <= std::min(x1, (tx + 1) * kSide - 1); ++ix) {
                    const float dx = static_cast<float>(ix) + 0.5f - x;
                    const float dy = static_cast<float>(iy) + 0.5f - y;
                    if (dx * dx + dy * dy > radius * radius) continue;
                    const std::size_t i = static_cast<std::size_t>(iy - ty * kSide) * kTileWidth +
                                          static_cast<std::size_t>(ix - tx * kSide);
                    if (rgba[i * kTileChannels + 3u] != 0u && shown[i] != 0u) {
                        visible = true;
                        break;
                    }
                }
            }
        }
    }
    return false;
}

int HistoryPreviewCache::strokeAt(float x, float y, float tolerance) {
    if (reloadJournalIfChanged() != ES_OK) return 0;
    const auto activeId = owner_.activeLayerId_;
    const int activeIndex = owner_.findLayerIndex(activeId);
    if (activeIndex < 0) return 0;
    const auto& layer = owner_.layers_[static_cast<std::size_t>(activeIndex)];
    // Visibilité effective (dossier parent compris) et opacité.
    if (!owner_.layerVisible(layer) || layer.opacity <= 0.f || owner_.ancestorOpacity(activeIndex) <= 0.f) return 0;
    bool visible = false;   // un pixel du calque se voit-il sous le toucher (un pixel de marge pour l'anticrénelage) ?
    if (hiddenByMask(activeId, x, y, tolerance + 1.f, visible)) return 0;
    // Calque écrêté : rien ne se voit hors de sa base. Un groupe ou un calque lié servant de base n'a pas de tuiles
    // propres à interroger : on s'en tient alors au calque lui-même.
    const int baseIndex = owner_.findClipBaseIndex(activeIndex);
    if (baseIndex >= 0) {
        const auto& base = owner_.layers_[static_cast<std::size_t>(baseIndex)];
        if (!owner_.layerVisible(base) || base.opacity <= 0.f) return 0;
        bool baseShows = false;
        if (!base.isGroup() && !base.requiresRasterProjection() &&
            (hiddenByMask(base.id, x, y, tolerance + 1.f, baseShows) || !baseShows)) {
            return 0;
        }
    }

    rebuildStrokeIndex();
    const StrokeIndex& idx = strokeIndex_;
    const int cw = static_cast<int>(owner_.cfg_.canvas_w);
    const int ch = static_cast<int>(owner_.cfg_.canvas_h);
    const int tilesX = std::max(1, (cw + kSelectionTileSize - 1) / kSelectionTileSize);
    const int tilesY = std::max(1, (ch + kSelectionTileSize - 1) / kSelectionTileSize);
    const int tx = std::clamp(static_cast<int>(std::floor(x / static_cast<float>(kSelectionTileSize))), 0, tilesX - 1);
    const int ty = std::clamp(static_cast<int>(std::floor(y / static_cast<float>(kSelectionTileSize))), 0, tilesY - 1);

    std::vector<std::uint16_t> candidates;
    const auto tile = idx.tiles.find(strokeTileKey(activeId, tx, ty));
    if (tile != idx.tiles.end()) candidates.insert(candidates.end(), tile->second.begin(), tile->second.end());
    const auto wide = idx.wide.find(activeId);
    if (wide != idx.wide.end()) candidates.insert(candidates.end(), wide->second.begin(), wide->second.end());
    // Les indices croissent avec l'étape : du plus récent au plus ancien, sans doublon.
    std::sort(candidates.begin(), candidates.end(), std::greater<std::uint16_t>());
    candidates.erase(std::unique(candidates.begin(), candidates.end()), candidates.end());

    std::uint32_t limit = 0;   // étape au-delà de laquelle (vers le passé) la recherche n'est plus fiable
    for (const std::uint32_t id : {0u, static_cast<std::uint32_t>(activeId)}) {
        const auto b = idx.barrier.find(id);
        if (b != idx.barrier.end()) limit = std::max(limit, b->second);
    }

    // Le toucher tombe-t-il dans l'emprise de l'entrée (d'un bord à l'autre de la toile pour un trait raccordé) ?
    const auto within = [&](float v, float lo, float hi, int size, bool wraps) {
        if (!wraps) return v >= lo - tolerance && v <= hi + tolerance;
        const float period = static_cast<float>(size);
        return std::ceil((lo - tolerance - v) / period) <= std::floor((hi + tolerance - v) / period);
    };

    // Une opération plus récente a pu déplacer, recouvrir ou effacer le trait trouvé : l'appelant l'explique au lieu de
    // dire qu'il n'y a rien ici. Sur une zone vide où aucun trait n'est passé, il n'y a rien à expliquer.
    bool blocked = false;
    float searchedArc = 0.f;
    for (const std::uint16_t id : candidates) {
        const IndexEntry& entry = idx.entries[id];
        if (entry.step <= limit) {
            blocked = true;
        } else if (isTargetOfSelectiveUndo(static_cast<int>(entry.step), activeId)) {
            continue;   // déjà retiré
        }
        const bool wrapX = (entry.tileableMode == 1u || entry.tileableMode == 2u);
        const bool wrapY = (entry.tileableMode == 1u || entry.tileableMode == 3u);
        if (!within(x, entry.minX, entry.maxX, cw, wrapX) ||
            !within(y, entry.minY, entry.maxY, ch, wrapY)) {
            continue;
        }
        if (entry.kind == IndexKind::Blocker) {
            if (visible) return ES_ERR_UNSUPPORTED;
            blocked = true;
            continue;
        }
        float arc = 0.f;
        bool unsupported = false;
        const bool hit = strokeHitsPoint(entry, x, y, tolerance, arc, unsupported);
        if (unsupported) return ES_ERR_UNSUPPORTED;
        searchedArc += arc;
        if (hit) {
            if (blocked) return ES_ERR_UNSUPPORTED;
            // Sans pixel visible, le trait n'a rien déposé ici (grain, pointe image) : chercher dessous.
            SelectiveReplay plan;
            if (visible) {
                return planSelectiveReplay(static_cast<int>(entry.step), activeId, 0.f, plan)
                    ? static_cast<int>(entry.step) : ES_ERR_UNSUPPORTED;
            }
        }
        if (searchedArc > 4.f * kStrokeMaxArc) return ES_ERR_UNSUPPORTED;
    }
    return visible && limit > 0 ? ES_ERR_UNSUPPORTED : 0;
}

int HistoryPreviewCache::canSelectiveUndo(int step) {
    std::size_t startIdx = 0;
    const std::uint32_t layerId = selectiveUndoTarget(step, startIdx);
    SelectiveReplay plan;
    return layerId != 0 && !owner_.layerHasHeights(layerId) &&
                   planSelectiveReplay(step, layerId, 0.f, plan)
               ? 1
               : 0;
}

int HistoryPreviewCache::stepLayer(int step) {
    std::size_t startIdx = 0;
    return static_cast<int>(selectiveUndoTarget(step, startIdx));
}

int HistoryPreviewCache::prepareSelective(int step, float keep, std::uint32_t& layerId, SelectiveReplay& plan) {
    if (!std::isfinite(keep) || keep < 0.f || keep >= 1.f) return ES_ERR_ARGUMENT;
    std::size_t startIdx = 0;
    layerId = selectiveUndoTarget(step, startIdx);
    // Le correctif ne porte que les pixels : l'épaisseur du trait retiré resterait, relief affiché ou non.
    if (layerId == 0 || owner_.layerHasHeights(layerId) ||
        !planSelectiveReplay(step, layerId, keep, plan)) {
        return ES_ERR_STATE;
    }
    // Seul un trait a une opacité que le rejeu sait réduire.
    return keep > 0.f && records_[startIdx].type != RecordType::STROKE_BEGIN ? ES_ERR_UNSUPPORTED : ES_OK;
}

int HistoryPreviewCache::replayAltered(const SelectiveReplay& plan, std::uint32_t layerId,
                                       std::vector<TilePatchEntry>* tiles) {
    int rc = ES_OK;
    if (!engine_) {
        rc = rebuildTempEngine();
        if (rc != ES_OK) {
            return rc;
        }
        takeSnapshot(0, 0);
    }

    // Repartir de l'instantané immédiatement antérieur à la première étape modifiée, rejouer tout le reste.
    const Snapshot* best = nullptr;
    for (const auto& sp : snapshots_) {
        if (sp->step <= plan.firstStep - 1) {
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

    // Traits atténués : leur opacité est réduite le temps du rejeu, puis le journal chargé est rendu tel quel.
    std::vector<std::pair<std::size_t, std::vector<std::uint8_t>>> originals;
    for (const auto& [index, factor] : plan.fades) {
        StrokeBeginPayload stroke{};
        if (!decodeStrokeBegin(records_[index].payload, stroke)) {
            rc = ES_ERR_CORRUPTED;
            break;
        }
        stroke.opacity *= factor;
        originals.emplace_back(index, records_[index].payload);
        records_[index].payload = encodeStrokeBegin(stroke);
    }
    std::size_t from = cursorIdx_;
    auto skips = plan.skips;
    skips.emplace_back(records_.size(), records_.size());
    for (const auto& [skipBegin, skipEnd] : skips) {
        if (rc != ES_OK) break;
        rc = engine_->replayRecords(records_, from, skipBegin);
        from = skipEnd;
    }
    for (auto& [index, payload] : originals) records_[index].payload = std::move(payload);
    if (rc != ES_OK) {
        destroyTempEngine();
        return rc;
    }

    const int index = owner_.findLayerIndex(layerId);
    const bool alphaLocked = index >= 0 && owner_.layers_[static_cast<std::size_t>(index)].alpha_lock;
    std::vector<std::uint8_t> newPx(kTileBytes);
    std::vector<std::uint8_t> curPx(kTileBytes);
    std::vector<std::uint8_t> packed(kTileBytes);
    const std::uint16_t lid = static_cast<std::uint16_t>(layerId);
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
            if (alphaLocked) {
                for (std::size_t i = 3; i < kTileBytes; i += 4) {
                    if (newPx[i] != curPx[i]) {
                        destroyTempEngine();
                        return ES_ERR_UNSUPPORTED;
                    }
                }
            }
            if (tiles == nullptr) {
                continue;   // aperçu : rien à garder, le rendu lit le moteur temporaire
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
            tiles->push_back(std::move(te));
        }
    }
    return ES_OK;
}

void HistoryPreviewCache::restoreOtherLayers(std::uint32_t layerId) {
    std::vector<std::uint8_t> current(kTileBytes);
    std::vector<std::uint8_t> replayed(kTileBytes);
    for (const LayerState& layer : owner_.layers_) {
        if (layer.id == layerId || layer.isGroup()) continue;
        const std::uint16_t lid = static_cast<std::uint16_t>(layer.id);
        for (std::uint16_t ty = 0; ty < engine_->tilesY_; ++ty) {
            for (std::uint16_t tx = 0; tx < engine_->tilesX_; ++tx) {
                const TileKey key = makeTileKey(lid, tx, ty);
                const bool curEmpty = owner_.tileStore_->state(key) == TileState::Empty;
                const bool newEmpty = engine_->tileStore_->state(key) == TileState::Empty;
                if (curEmpty && newEmpty) continue;
                if (curEmpty) {
                    std::fill(current.begin(), current.end(), 0u);
                } else {
                    owner_.tileStore_->read(key, current.data());
                }
                if (!newEmpty) {
                    engine_->tileStore_->read(key, replayed.data());
                    if (std::memcmp(current.data(), replayed.data(), kTileBytes) == 0) continue;
                }
                engine_->tileStore_->write(key, current.data());
            }
        }
    }
}

int HistoryPreviewCache::selectivePreview(int step, float keep, int maxSide, std::uint8_t* out, int* outW, int* outH) {
    std::uint32_t layerId = 0;
    SelectiveReplay plan;
    int rc = prepareSelective(step, keep, layerId, plan);
    if (rc != ES_OK) return rc;
    rc = replayAltered(plan, layerId, nullptr);
    if (rc != ES_OK) return rc;
    // La validation ne corrige que ce calque : les autres gardent leurs pixels actuels, copies clonées comprises.
    restoreOtherLayers(layerId);
    rc = engine_->renderThumbnail(maxSide, out, outW, outH);
    destroyTempEngine();   // son état n'est celui d'aucune étape de la frise
    return rc;
}

int HistoryPreviewCache::selectiveUndo(int step, float keep) {
    std::uint32_t layerId = 0;
    SelectiveReplay plan;
    int rc = prepareSelective(step, keep, layerId, plan);
    if (rc != ES_OK) return rc;
    SelectiveUndoRecord sur;
    sur.targetStep = static_cast<std::uint32_t>(step);
    sur.layerId = layerId;
    sur.keep = keep;
    rc = replayAltered(plan, layerId, &sur.tiles);
    if (rc != ES_OK) return rc;
    destroyTempEngine();   // l'état du moteur temporaire ne correspond plus à la frise
    return owner_.commitSelectiveUndo(sur);
}

} // namespace esquisse
