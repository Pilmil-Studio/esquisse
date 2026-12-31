#include "core/Engine.hpp"
#include "innovations/JournalWorkflow.hpp"
#include "core/Effects.hpp"
#include "core/HistoryPreview.hpp"
#include "render_cpu/CpuRenderBackend.hpp"

#include <algorithm>
#include <chrono>
#include <cerrno>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <ctime>
#include <limits>
#include <sys/stat.h>
#include <unistd.h>

#include "brush/QuickShape.hpp"
#include "doc/checkpointer.hpp"
#include "doc/compactor.hpp"
#include "doc/posix_io.hpp"
#include "formats/Premul.hpp"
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

// Marque un rejeu en cours (imbriqué ou non) et rétablit l'état précédent en sortie.
class ReplayScope {
public:
    explicit ReplayScope(bool& flag) noexcept : flag_(flag), previous_(flag) { flag_ = true; }
    ~ReplayScope() { flag_ = previous_; }
    ReplayScope(const ReplayScope&) = delete;
    ReplayScope& operator=(const ReplayScope&) = delete;

private:
    bool& flag_;
    bool previous_;
};

std::uint16_t keyLayerId(TileKey key) noexcept {
    return static_cast<std::uint16_t>((key >> 32) & 0xFFFFu);
}

std::uint16_t keyTx(TileKey key) noexcept {
    return static_cast<std::uint16_t>((key >> 16) & 0xFFFFu);
}

std::uint16_t keyTy(TileKey key) noexcept {
    return static_cast<std::uint16_t>(key & 0xFFFFu);
}

bool isUniformBytes(const std::uint8_t* bytes, std::size_t n) noexcept {
    return std::all_of(bytes, bytes + n, [bytes](std::uint8_t b) { return b == bytes[0]; });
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

// Encodeur du travailleur (fil à part) : même résultat que Engine::snapshotFromPixels.
void encodeSnapshotPixels(const std::uint8_t* pixels, std::vector<std::uint8_t>& scratch,
                          SnapshotWorker::Result& out) {
    out.data.clear();
    if (isAllZero(pixels)) {
        out.kind = SnapshotWorker::Kind::Empty;
        return;
    }
    std::uint32_t uniformColor = 0;
    if (isUniform(pixels, uniformColor)) {
        out.kind = SnapshotWorker::Kind::Uniform;
        out.uniformColor = uniformColor;
        return;
    }
    const int maxCompressed = static_cast<int>(CompressedArena::kClassSizes[4]);
    const int compressedSize = LZ4_compress_default(reinterpret_cast<const char*>(pixels),
                                                    reinterpret_cast<char*>(scratch.data()),
                                                    static_cast<int>(kTileBytes), maxCompressed);
    if (compressedSize > 0) {
        out.kind = SnapshotWorker::Kind::Compressed;
        out.data.assign(scratch.data(), scratch.data() + compressedSize);
    } else {
        out.kind = SnapshotWorker::Kind::Raw;
        out.data.assign(pixels, pixels + kTileBytes);
    }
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

BlendMode toBlendMode(int mode) noexcept {
    switch (mode) {
    case ES_BLEND_MULTIPLY: return BlendMode::Multiply;
    case ES_BLEND_SCREEN: return BlendMode::Screen;
    case ES_BLEND_OVERLAY: return BlendMode::Overlay;
    case ES_BLEND_DARKEN: return BlendMode::Darken;
    case ES_BLEND_LIGHTEN: return BlendMode::Lighten;
    case ES_BLEND_COLOR_DODGE: return BlendMode::ColorDodge;
    case ES_BLEND_ADD: return BlendMode::Add;
    case ES_BLEND_SOFT_LIGHT: return BlendMode::SoftLight;
    case ES_BLEND_HUE: return BlendMode::Hue;
    case ES_BLEND_COLOR: return BlendMode::Color;
    case ES_BLEND_COLOR_BURN: return BlendMode::ColorBurn;
    case ES_BLEND_HARD_LIGHT: return BlendMode::HardLight;
    case ES_BLEND_DIFFERENCE: return BlendMode::Difference;
    case ES_BLEND_EXCLUSION: return BlendMode::Exclusion;
    case ES_BLEND_SATURATION: return BlendMode::Saturation;
    case ES_BLEND_LUMINOSITY: return BlendMode::Luminosity;
    default: return BlendMode::Normal;
    }
}

StrokeStyle makeStrokeStyle(int brush, const BrushParams& params, std::uint32_t color,
                            float opacity, bool alphaLock) noexcept {
    StrokeStyle style;
    style.rgba = color;
    style.opacity = opacity;
    style.erase = params.erase;
    style.hardness = params.hardness;
    style.grainStrength = params.grainStrength;
    style.grainAnchor = params.grainAnchor;
    style.mixRatio = params.mixRatio;
    style.alphaLock = alphaLock;
    style.pigment = (brush == ES_BRUSH_WATERCOLOR);
    style.spectral = params.spectralMix && !params.erase;
    style.grainLift = params.grainLift && params.erase;
    if (style.grainLift) {
        style.grainStrength = 0.0f;
    }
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
    resetDocumentState(false);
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

int Engine::findClipBaseIndex(int layerIndex) const noexcept {
    if (layerIndex <= 0 || layerIndex >= static_cast<int>(layers_.size()) ||
        !layers_[static_cast<std::size_t>(layerIndex)].clip) {
        return -1;
    }
    // La base se cherche parmi les frères : l'écrêtage ne traverse jamais une frontière de groupe.
    const std::uint32_t parent = layers_[static_cast<std::size_t>(layerIndex)].parent_id;
    for (int i = layerIndex - 1; i >= 0; --i) {
        const LayerState& node = layers_[static_cast<std::size_t>(i)];
        if (parent != 0 && node.id == parent) {
            return -1;   // premier enfant du groupe
        }
        if (node.parent_id == parent && !node.clip) {
            // Un groupe Transmettre n'a pas de forme propre : il ne peut pas servir de base.
            return node.isGroup() && node.blend_mode == ES_BLEND_PASS_THROUGH ? -1 : i;
        }
    }
    return -1;
}

bool Engine::isValidBlendMode(int mode) noexcept {
    // ES_BLEND_PASS_THROUGH (32) est réservé aux groupes : refusé ici, sur un calque.
    return mode >= ES_BLEND_NORMAL && mode <= ES_BLEND_LUMINOSITY;
}

bool Engine::isValidNodeBlendMode(const LayerState& node, int mode) noexcept {
    return isValidBlendMode(mode) || (node.isGroup() && mode == ES_BLEND_PASS_THROUGH);
}

bool Engine::layerVisible(const LayerState& layer) const noexcept {
    const LayerState* node = &layer;
    for (int guard = 0; node != nullptr && guard <= kGroupDepthHardMax; ++guard) {
        if (!node->visible || std::binary_search(groupHidden_.begin(), groupHidden_.end(), node->id)) {
            return false;
        }
        if (node->parent_id == 0) {
            return true;
        }
        const int parent = findLayerIndex(node->parent_id);
        node = parent < 0 ? nullptr : &layers_[static_cast<std::size_t>(parent)];
    }
    return true;
}

int Engine::setGroupHiddenLayers(const std::int32_t* ids, int count) {
    if (!docOpen_) return ES_ERR_STATE;
    if (count < 0 || count > 0xFFFF || (count > 0 && ids == nullptr)) return ES_ERR_ARGUMENT;

    std::vector<std::uint32_t> hidden;
    hidden.reserve(static_cast<std::size_t>(count));
    for (int i = 0; i < count; ++i) {
        if (ids[i] <= 0 || ids[i] > 0xFFFF) return ES_ERR_ARGUMENT;
        hidden.push_back(static_cast<std::uint32_t>(ids[i]));
    }
    std::sort(hidden.begin(), hidden.end());
    hidden.erase(std::unique(hidden.begin(), hidden.end()), hidden.end());
    if (groupHidden_ != hidden) {
        groupHidden_ = std::move(hidden);
        syncBackendLayersAndComposites();
    }
    return ES_OK;
}

bool Engine::needsFinalMode(int activeIdx, bool previewOpacity) const noexcept {
    if (activeIdx < 0) {
        return false;
    }
    if (layers_[static_cast<std::size_t>(activeIdx)].requiresRasterProjection() ||
        reliefShown(layers_[static_cast<std::size_t>(activeIdx)])) {
        return true;
    }
    for (int i = activeIdx + 1; i < static_cast<int>(layers_.size()); ++i) {
        const LayerState& l = layers_[static_cast<std::size_t>(i)];
        if (!layerVisible(l) || effectiveLayerOpacity(l, previewOpacity) <= 0.0f) {
            continue;
        }
        // Un groupe Transmettre vaut ses enfants à plat (examinés à leur tour) ; un groupe isolé n'est « Normal
        // simple » que de mode Normal avec tout son sous-arbre Normal.
        if ((l.blend_mode != ES_BLEND_NORMAL && l.blend_mode != ES_BLEND_PASS_THROUGH) || l.clip ||
            l.kind == ES_NODE_ADJUSTMENT) {
            return true;
        }
    }
    return false;
}

bool Engine::hasVisibleAdjustAbove(int activeIdx) const noexcept {
    if (activeIdx < 0) {
        return false;
    }
    for (int i = activeIdx + 1; i < static_cast<int>(layers_.size()); ++i) {
        const LayerState& l = layers_[static_cast<std::size_t>(i)];
        if (l.kind == ES_NODE_ADJUSTMENT && layerVisible(l) && effectiveLayerOpacity(l, true) > 0.0f) {
            return true;
        }
    }
    return false;
}

bool Engine::finalComposedFromStore() const noexcept {
    return finalMode_ && (groupedFinalFallback_ || hasVisibleAdjustAbove(findLayerIndex(activeLayerId_)));
}

bool Engine::needsGroupedFinal(int activeIdx, bool previewOpacity) const noexcept {
    if (activeIdx < 0 || !hasGroups() || !backend_->supportsGroupedFinal()) return false;
    for (int i = 0; i < static_cast<int>(layers_.size()); ++i) {
        const LayerState& node = layers_[static_cast<std::size_t>(i)];
        if (!node.isGroup() || subtreeEnd(i) <= activeIdx || !layerVisible(node)) continue;
        if (node.blend_mode != ES_BLEND_PASS_THROUGH || effectiveLayerOpacity(node, previewOpacity) < 1.0f ||
            hasActiveMask(node)) {
            return true;
        }
    }
    return needsFinalMode(activeIdx, previewOpacity);
}

void Engine::renumberLayers() noexcept {
    for (std::size_t i = 0; i < layers_.size(); ++i) {
        layers_[i].order = static_cast<std::int32_t>(i);
    }
}

void Engine::resetDocumentState(bool resetBackend) noexcept {
    sheetRasterSources_.clear();
    if (resetBackend && transform_.active && backendReady()) {
        backend_->liftedEnd();
    }
    transform_ = TransformSession{};
    selection_ = SelectionDesc{};
    if (resetBackend) {
        refreshSelectionVeil();
    }
    timelapseClose();
    assetSourceDir_.clear();
    atomicTileStore_.store(nullptr, std::memory_order_release);
    tileStore_.reset();
    tilesPack_.close();
    undoPack_.close();
    journal_.close();

    docOpen_ = false;
    docDir_.clear();
    committedState_ = DocState{};
    layers_.clear();
    groupHidden_.clear();
    releaseGroupBuffers();
    if (resetBackend && backendReady()) backend_->releaseGroupBuffers();
    treeRepairs_ = 0;
    maskTiles_.store(0, std::memory_order_relaxed);
    editTarget_ = ES_TARGET_PIXELS;
    maskNodeId_ = 0;
    targetActiveId_ = 0;
    if (resetBackend && maskSurfaceLive_ && backendReady()) {
        backend_->setActiveTarget(ActiveTarget::Pixels);
    }
    maskSurfaceLive_ = false;
    strokeTargetMask_ = false;
    strokeDeferred_ = false;
    nextLayerId_ = 1;
    activeLayerId_ = 1;
    nextSeq_ = 1;
    lastCompletedSeq_ = 0;
    provenanceSessionIndex_ = 0;
    provenanceSessionOpen_ = false;
    provenanceEngineVersion_.clear();
    provenancePlatform_.clear();
    nextStrokeMeta_ = StrokeInputMeta{};
    strokeMeta_ = StrokeInputMeta{};
    hasLastStrokeEnd_ = false;
    clearWetTiles();
    clearLiquifySession();
    opacityPreviewLayerId_ = 0;
    opacityPreviewValue_ = -1.0f;
    importedPaperPresent_ = false;
    importedPaperArgb_ = 0xFFF7F4EEu;
    importedPaperStrength_ = 0.0f;
    importedPaperGrainId_.clear();
    gridSnapEnabled_ = false;
    gridSnapType_ = ES_GRID_NONE;
    gridSnapSpacingPx_ = 64.0f;
    input_.setGridSnap(GridSnapConfig{});
    tileableMode_ = 0;
    cloneSource_ = CloneSourceRecord{};
    cloneOffsetSet_ = false;
    cloneOffsetX_ = 0.0f;
    cloneOffsetY_ = 0.0f;
    adjustPreviewActive_ = false;
    adjustPreview_ = makeDefaultAdjustV2();
    if (resetBackend && backendReady()) {
        backend_->clearWetTiles();
        backend_->clearCloneSource();
        backend_->clearCloneSourceTiles();
        backend_->setCloneActiveBrush(false);
        backend_->setTileableMode(0);
    }
    strokesSinceCheckpoint_ = 0;
    dirtyKeys_.clear();
    deferredReplay_.clear();

    finalMode_ = false;
    groupedFinal_ = false;
    groupedFinalFallback_ = false;
    finalDirtyRect_ = CanvasRect{};

    strokeActive_ = false;
    strokeIsDirect_ = false;
    strokeQuickShapeApplied_ = false;
    directStampedCount_ = 0;
    input_.end();
    strokeHadAdd_ = false;
    strokeBounds_ = CanvasRect{};
    strokeFrameDirty_ = CanvasRect{};
    strokePrevScreenOnlyBounds_ = CanvasRect{};
    postStrokeDirty_ = CanvasRect{};
    strokePresentedAnyFrame_ = false;
    strokePendingWetDabs_.clear();
    strokeWetDabs_.clear();
    strokeProvisionalDabs_.clear();
    strokeBrushSamples_.clear();

    try {
        snapshotWorker_.reset();   // termine les tuiles confiées puis arrête le fil
    } catch (...) {
    }
    scratchWorkerResults_.clear();
    gpuDirtyKeys_.clear();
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

int Engine::startProvenance(const std::string& journalPath) {
    // Un journal réduit à une genèse vient d'une création interrompue avant state.bin : rien n'y est dessiné, on
    // recommence. Tout autre contenu (state.bin perdu) est laissé tel quel, sans chaîne.
    bool onlyGenesis = true;
    const JournalReadResult existing = JournalReader::forEach(journalPath, [&](const JournalRecord& rec) {
        onlyGenesis = onlyGenesis && rec.type == RecordType::PROVENANCE_GENESIS && rec.seq == 1u;
    });
    if (existing.status != DocStatus::Ok && existing.status != DocStatus::NotFound) {
        return docStatusToEs(existing.status);
    }
    const DocStatus opened = journal_.openAt(journalPath, onlyGenesis ? 0u : existing.valid_end_offset);
    if (opened != DocStatus::Ok) {
        return docStatusToEs(opened);
    }
    if (!provenanceEnabled_ || !onlyGenesis) {
        return ES_OK;
    }

    ProvenanceGenesisPayload genesis;
    genesis.documentId = generateDocumentId();
    genesis.canvasW = cfg_.canvas_w;
    genesis.canvasH = cfg_.canvas_h;
    genesis.mode = genesisMode_;
    genesis.initialStateHash = genesisStateHash_;
    genesis.createdUtcEpochS = static_cast<std::int64_t>(std::time(nullptr));
    journal_.setProvenanceChain(ProvenanceChain{});
    DocStatus st = journal_.append(RecordType::PROVENANCE_GENESIS, 1u, encodeProvenanceGenesis(genesis));
    if (st == DocStatus::Ok) {
        st = journal_.sync();
    }
    return docStatusToEs(st);
}

ProvenanceChain Engine::resumeProvenance(const std::vector<JournalRecord>& pending) const {
    ProvenanceChain chain = committedState_.provenance;
    const auto advance = [&chain](const JournalRecord& rec) {
        (void)chain.advance(rec.type, rec.seq, rec.payload.data(), rec.payload.size());
    };
    if (chain.active && chain.lastSeq() < committedState_.seq) {
        // Ne se produit pas avec un state.bin écrit par ce moteur : les enregistrements manquants ne sont plus que dans
        // le journal.
        chain = ProvenanceChain{};
        (void)JournalReader::forEach(detail::joinPath(docDir_, kJournalFileName), advance);
        return chain;
    }
    // Sans chaîne dans state.bin, seule une genèse en tête du journal en ouvre une (archive restaurée avec un state.bin
    // vierge) : `advance` ignore tout le reste.
    for (const JournalRecord& rec : pending) {
        advance(rec);
    }
    return chain;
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
    // Les tampons de groupes (un emplacement de 256 Ko par niveau) sont pris sur le pool décompressé, jamais ajoutés
    // au budget ; au plus le quart du pool sur les très petits budgets.
    std::size_t poolSlots = std::min<std::size_t>(rawPoolSlots, 256u);
    poolSlots -= std::min<std::size_t>(limits_.max_group_depth, poolSlots / 4u);
    const std::size_t rawArenaBytes = std::max<std::size_t>(256u * 1024u, (budget * 32u) / 100u);
    const std::size_t arenaBytes = std::min<std::size_t>(rawArenaBytes, 32u * 1024u * 1024u);

    const std::string statePath = detail::joinPath(docDir_, kStateFileName);
    const std::string journalPath = detail::joinPath(docDir_, kJournalFileName);
    const bool hasExistingState = fileExists(statePath);

    std::vector<JournalRecord> pendingJournal;
    std::uint64_t journalValidEnd = 0;
    if (!hasExistingState) {
        const int genesisRc = startProvenance(journalPath);
        if (genesisRc != ES_OK) {
            resetDocumentState();
            return genesisRc;
        }
        DocState initial;
        initial.canvas_width = cfg_.canvas_w;
        initial.canvas_height = cfg_.canvas_h;
        initial.layers = {LayerState{1u, 0, 1.0f, ES_BLEND_NORMAL, true, false, false, ""}};
        initial.provenance = journal_.provenanceChain();
        initial.seq = initial.provenance.lastSeq();   // 1 avec la genèse, 0 sans chaîne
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
        lastCompletedSeq_ = committedState_.seq;
        nextSeq_ = lastCompletedSeq_ + 1u;
    } else {
        OpenDocumentResult res = ::esquisse::openDocument(docDir_);
        if (res.status != DocStatus::Ok) {
            resetDocumentState();
            return docStatusToEs(res.status);
        }
        if (res.state.canvas_width == 0 ||
            res.state.canvas_height == 0 ||
            res.state.layers.empty()) {
            resetDocumentState();
            return ES_ERR_CORRUPTED;
        }
        if (res.state.canvas_width != cfg_.canvas_w || res.state.canvas_height != cfg_.canvas_h) {
            cfg_.canvas_w = res.state.canvas_width;
            cfg_.canvas_h = res.state.canvas_height;
            tilesX_ = static_cast<std::uint16_t>((cfg_.canvas_w + kTileWidth - 1u) / kTileWidth);
            tilesY_ = static_cast<std::uint16_t>((cfg_.canvas_h + kTileHeight - 1u) / kTileHeight);
            if (backendReady()) {
                backend_->init(static_cast<int>(cfg_.canvas_w), static_cast<int>(cfg_.canvas_h));
            }
        }
        treeRepairs_ = res.state.tree_repairs;
        committedState_ = std::move(res.state);
        pendingJournal = std::move(res.pending_journal);
        journalValidEnd = res.journal_valid_end_offset;

        layers_ = committedState_.layers;
        std::sort(layers_.begin(), layers_.end(), [](const LayerState& a, const LayerState& b) {
            return a.order < b.order;
        });
        renumberLayers();

        std::uint32_t maxLayerId = 0;
        for (const auto& l : layers_) {
            if (l.id == 0 || l.id > 0xFFFFu || !isValidNodeBlendMode(l, l.blend_mode)) {
                resetDocumentState();
                return ES_ERR_CORRUPTED;
            }
            maxLayerId = std::max(maxLayerId, l.id);
        }
        nextLayerId_ = std::max(maxLayerId + 1u, committedState_.next_layer_id);
        if (pixelLayerCount() == 0) {
            // Arbre réparé ou abîmé ne laissant que des groupes : il faut un calque où dessiner.
            if (nextLayerId_ > 0xFFFFu) {
                resetDocumentState();
                return ES_ERR_CORRUPTED;
            }
            LayerState fresh;
            fresh.id = nextLayerId_++;
            layers_.push_back(fresh);
            renumberLayers();
        }
        activeLayerId_ = layers_[static_cast<std::size_t>(
            findPixelLayerFrom(static_cast<int>(layers_.size()) - 1))].id;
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
    if (hasExistingState) {
        // Fin du préfixe sain déjà établie ci-dessus : l'écrivain ne relit pas le journal.
        const DocStatus jStatus = journal_.openAt(journalPath, journalValidEnd);
        if (jStatus != DocStatus::Ok) {
            resetDocumentState();
            return docStatusToEs(jStatus);
        }
        const ProvenanceChain chain = resumeProvenance(pendingJournal);
        if (chain.active) {
            nextSeq_ = std::max(nextSeq_, chain.lastSeq() + 1u);
            provenanceSessionIndex_ = chain.lastSessionIndex();
            journal_.setProvenanceChain(chain);
        }
    }

    tileStore_ = std::make_unique<TileStore>(poolSlots, arenaBytes, &tilesPack_);
    atomicTileStore_.store(tileStore_.get(), std::memory_order_release);

    // Recharge les tuiles indexées par state.bin dans le magasin.
    std::vector<std::uint8_t> block;
    for (const auto& [key, handle] : committedState_.tile_index) {
        if (!tilesPack_.get(handle, block) ||
            !CompressedArena::decompressPayload(block, scratchTileA_.data(), tileBytes(key))) {
            resetDocumentState();
            return ES_ERR_CORRUPTED;
        }
        if (!isLayerMaskKey(key)) {
            storeTile(key, scratchTileA_.data());
            continue;
        }
        // Plan de masque hérité : converti en 8 bits, jamais réécrit (évolution 19, §4.2).
        dirtyKeys_.insert(key);   // tuile absente du magasin : le prochain checkpoint la retire de state.bin
        const int idx = findLayerIndex(keyLayerId(key));
        if (idx < 0) {
            continue;
        }
        LayerState& node = layers_[static_cast<std::size_t>(idx)];
        node.group_flags |= kNodeFlagHasMask | kNodeFlagMaskEnabled;
        node.mask_default = 255;
        maskScratch_.resize(kMaskTileBytes);
        convertLegacyMaskTile(scratchTileA_.data(), maskScratch_.data());
        writeMaskTile((key & ~kLayerMaskPlane) | kLayerMask8Plane, maskScratch_.data(), 255);
    }

    // Recharge l'index d'historique antérieur au checkpoint (déjà dans undo.pack).
    for (const auto& idxEntry : committedState_.undo_history) {
        UndoEntry entry;
        entry.spilled = true;
        entry.ramBytes = 0;
        entry.tiles.reserve(idxEntry.tiles.size());
        entry.hasCanvasResize = idxEntry.has_canvas_resize;
        entry.prevCanvasW = idxEntry.prev_canvas_w;
        entry.prevCanvasH = idxEntry.prev_canvas_h;
        entry.nextCanvasW = idxEntry.next_canvas_w;
        entry.nextCanvasH = idxEntry.next_canvas_h;
        entry.canvasTextMetas = idxEntry.canvas_text_metas;
        if (idxEntry.has_props) {
            entry.layerChange = LayerChange::Props;
            entry.layerState.id = idxEntry.props.layerId;
            entry.props = idxEntry.props;
        }
        for (const auto& ref : idxEntry.tiles) {
            if ((ref.key & kMaskPropsPlane) != 0) {
                const std::uint32_t id = keyLayerId(ref.key);
                entry.maskProps.push_back(MaskProps{
                    id, static_cast<std::uint8_t>(ref.handle & (kNodeFlagHasMask | kNodeFlagMaskEnabled)),
                    static_cast<std::uint8_t>((ref.handle >> 8) & 0xFFu)});
                entry.layerChange = LayerChange::Mask;
                entry.layerState.id = id;
                continue;
            }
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
    syncGridSnapToInput();
    {
        const std::string paperPath = detail::joinPath(docDir_, "paper.meta");
        FILE* pf = std::fopen(paperPath.c_str(), "rb");
        if (pf != nullptr) {
            char line[320]{};
            std::uint32_t argb = 0xFFF7F4EEu;
            float strength = 0.0f;
            std::string grainId;
            bool ok = false;
            while (std::fgets(line, static_cast<int>(sizeof(line)), pf) != nullptr) {
                std::string s(line);
                while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) s.pop_back();
                if (s.rfind("argb=", 0) == 0) {
                    argb = static_cast<std::uint32_t>(std::strtoul(s.c_str() + 5, nullptr, 16));
                    ok = true;
                } else if (s.rfind("strength=", 0) == 0) {
                    strength = static_cast<float>(std::strtod(s.c_str() + 9, nullptr));
                    ok = true;
                } else if (s.rfind("grain=", 0) == 0) {
                    grainId = s.substr(6, 256);
                    ok = true;
                }
            }
            std::fclose(pf);
            if (ok) {
                setImportedPaper(argb, strength, grainId);
            }
        }
    }

    if (!committedState_.wet_tiles.empty()) {
        importWetTileEntries(committedState_.wet_tiles);
    } else {
        // Repli de compatibilité : ne charger wet_tiles.bin que s'il n'est pas plus récent que state.bin.
        const std::string wetPath = detail::joinPath(docDir_, kWetTilesFileName);
        struct stat wetSt {};
        struct stat stateSt {};
        if (::stat(wetPath.c_str(), &wetSt) == 0 && ::stat(statePath.c_str(), &stateSt) == 0) {
#if defined(__APPLE__)
            const auto& wetMtime = wetSt.st_mtimespec;
            const auto& stateMtime = stateSt.st_mtimespec;
#else
            const auto& wetMtime = wetSt.st_mtim;
            const auto& stateMtime = stateSt.st_mtim;
#endif
            if (wetMtime.tv_sec < stateMtime.tv_sec ||
                (wetMtime.tv_sec == stateMtime.tv_sec && wetMtime.tv_nsec <= stateMtime.tv_nsec)) {
                std::vector<WetTileEntry> loadedWet;
                if (loadWetTiles(docDir_, loadedWet) == DocStatus::Ok && !loadedWet.empty()) {
                    importWetTileEntries(loadedWet);
                }
            }
        }
    }

    if (committedState_.has_clone_source) {
        cloneSource_.active = true;
        cloneSource_.srcX = committedState_.clone_src_x;
        cloneSource_.srcY = committedState_.clone_src_y;
        cloneSource_.layerId = committedState_.clone_layer_id;
        cloneSource_.aligned = committedState_.clone_aligned;
        if (committedState_.clone_offset_set) {
            cloneOffsetSet_ = true;
            cloneOffsetX_ = committedState_.clone_offset_x;
            cloneOffsetY_ = committedState_.clone_offset_y;
        }
    }

    if (backendReady()) {
        if (cloneSource_.active) {
            backend_->setCloneSource(cloneSource_.srcX, cloneSource_.srcY, cloneSource_.layerId, cloneSource_.aligned);
            if (cloneOffsetSet_) {
                backend_->setCloneOffset(cloneOffsetX_, cloneOffsetY_);
            }
        }
        uploadActiveLayerToBackend(true);
        if (pendingJournal.empty()) {
            syncBackendLayersAndComposites();
        } else {
            syncActiveClipBase();  // les composites ne servent qu'après le rejeu
        }
        if (!pendingJournal.empty()) {
            const int replayRc = replayJournal(pendingJournal);
            if (replayRc != ES_OK) {
                resetDocumentState();
                return replayRc;
            }
            finishReplay();
            uploadActiveLayerToBackend(true);
            syncBackendLayersAndComposites();
        }
    } else if (!pendingJournal.empty()) {
        deferredReplay_ = std::move(pendingJournal);
    }

    return ES_OK;
}

int Engine::appendJournal(RecordType type, const std::vector<std::uint8_t>& payload, std::uint64_t* outSeq) {
    historyPreview_.reset();  // le journal change : le moteur d'aperçu est périmé
    if (maskSurfaceLive_ && type != RecordType::STROKE_BEGIN && type != RecordType::STROKE_SAMPLES &&
        type != RecordType::STROKE_END && type != RecordType::STROKE_CANCEL &&
        type != RecordType::PROVENANCE_SESSION) {
        leaveMaskSurface();   // toute autre opération travaille avec les pixels dans la texture active
    }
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

std::uint64_t Engine::makeWetTileKey(int layerId, int tx, int ty) noexcept {
    return (static_cast<std::uint64_t>(static_cast<std::uint32_t>(layerId)) << 32) |
           (static_cast<std::uint64_t>(static_cast<std::uint16_t>(ty)) << 16) |
           static_cast<std::uint64_t>(static_cast<std::uint16_t>(tx));
}

void Engine::evictOldestWetTileIfNeeded() {
    while (wetTiles_.size() >= kMaxWetTiles) {
        auto oldest = wetTiles_.begin();
        for (auto it = wetTiles_.begin(); it != wetTiles_.end(); ++it) {
            if (it->second.lastTouchSeq < oldest->second.lastTouchSeq ||
                (it->second.lastTouchSeq == oldest->second.lastTouchSeq && it->first < oldest->first)) {
                oldest = it;
            }
        }
        if (oldest == wetTiles_.end()) {
            break;
        }
        wetTiles_.erase(oldest);
    }
}

void Engine::importWetTileEntries(const std::vector<WetTileEntry>& tiles) {
    wetTiles_.clear();
    for (const auto& e : tiles) {
        if (wetTiles_.size() >= kMaxWetTiles) {
            evictOldestWetTileIfNeeded();
        }
        WetTileState st;
        st.tileKey = e.tile_key;
        st.wetness = std::clamp(e.wetness, 0.0f, 1.0f);
        st.pigmentArgb = e.pigment_argb;
        st.lastTouchSeq = e.last_touch_seq;
        st.depositedMs = e.deposited_ms;
        st.hasTimestamp = e.has_timestamp;
        wetTiles_[st.tileKey] = st;
        wetTouchSeq_ = std::max(wetTouchSeq_, st.lastTouchSeq);
    }
}

void Engine::touchWetTile(int layerId, int tx, int ty, float wetness, std::uint32_t pigmentArgb,
                          double timestampMs, bool hasTimestamp) {
    const std::uint64_t key = makeWetTileKey(layerId, tx, ty);
    auto it = wetTiles_.find(key);
    if (it == wetTiles_.end()) {
        evictOldestWetTileIfNeeded();
        WetTileState st;
        st.tileKey = key;
        st.wetness = std::clamp(wetness, 0.0f, 1.0f);
        st.pigmentArgb = pigmentArgb;
        st.lastTouchSeq = ++wetTouchSeq_;
        st.depositedMs = timestampMs;
        st.hasTimestamp = hasTimestamp;
        wetTiles_.emplace(key, st);
    } else {
        it->second.wetness = std::clamp(std::max(it->second.wetness, wetness), 0.0f, 1.0f);
        it->second.pigmentArgb = pigmentArgb;
        it->second.lastTouchSeq = ++wetTouchSeq_;
        if (hasTimestamp) {
            it->second.depositedMs = timestampMs;
            it->second.hasTimestamp = true;
        }
    }
}

float Engine::sampleWetPickup(int layerId, float x, float y, float radius, std::uint32_t* outPickedArgb) {
    return sampleWetPickupAt(layerId, x, y, radius, 0.0, outPickedArgb);
}

float Engine::sampleWetPickupAt(int layerId, float x, float y, float radius, double timestampMs,
                                std::uint32_t* outPickedArgb) {
    const int cw = static_cast<int>(cfg_.canvas_w);
    const int ch = static_cast<int>(cfg_.canvas_h);
    if (cw <= 0 || ch <= 0 || radius <= 0.0f || !std::isfinite(x) || !std::isfinite(y)) {
        return 0.0f;
    }
    const int cx = static_cast<int>(std::floor(x));
    const int cy = static_cast<int>(std::floor(y));
    const bool wrapX = (tileableMode_ == 1 || tileableMode_ == 2);
    const bool wrapY = (tileableMode_ == 1 || tileableMode_ == 3);
    const int wx = wrapX ? (((cx % cw) + cw) % cw) : std::clamp(cx, 0, cw - 1);
    const int wy = wrapY ? (((cy % ch) + ch) % ch) : std::clamp(cy, 0, ch - 1);
    const int tx = wx / static_cast<int>(kTileWidth);
    const int ty = wy / static_cast<int>(kTileHeight);
    const std::uint64_t key = makeWetTileKey(layerId, tx, ty);
    auto it = wetTiles_.find(key);
    if (it == wetTiles_.end()) {
        if (outPickedArgb != nullptr) {
            *outPickedArgb = 0xFF000000u;
        }
        return 0.0f;
    }
    float effectiveWet = it->second.wetness;
    if (it->second.hasTimestamp && x >= 0.0f && y >= 0.0f && x < static_cast<float>(cw) && y < static_cast<float>(ch)) {
        const double elapsed = timestampMs - it->second.depositedMs;
        if (elapsed >= 0.0 && elapsed < kWetDryTimeMs) {
            const float remaining = static_cast<float>(1.0 - elapsed / kWetDryTimeMs);
            effectiveWet = std::max(effectiveWet, remaining);
        }
    }
    if (outPickedArgb != nullptr) {
        *outPickedArgb = it->second.pigmentArgb;
    }
    it->second.lastTouchSeq = ++wetTouchSeq_;
    return effectiveWet;
}

std::vector<WetSpot> Engine::wetSpotsOf(int layerId, double timestampMs) const {
    std::vector<WetSpot> spots;
    for (int ty = 0; ty < static_cast<int>(tilesY_); ++ty) {
        for (int tx = 0; tx < static_cast<int>(tilesX_); ++tx) {
            const auto it = wetTiles_.find(makeWetTileKey(layerId, tx, ty));
            if (it == wetTiles_.end()) continue;
            float wet = it->second.wetness;
            const double elapsed = timestampMs - it->second.depositedMs;
            if (it->second.hasTimestamp && elapsed >= 0.0 && elapsed < kWetDryTimeMs) {
                wet = std::max(wet, static_cast<float>(1.0 - elapsed / kWetDryTimeMs));   // comme sampleWetPickupAt
            }
            const long level = std::lround(std::clamp(wet, 0.0f, 1.0f) * 255.0f);
            if (level > 0 && spots.size() < kMaxWetSpots) {
                spots.push_back(WetSpot{static_cast<std::uint16_t>(tx), static_cast<std::uint16_t>(ty),
                                        static_cast<std::uint8_t>(level)});
            }
        }
    }
    return spots;
}

std::vector<Dab> Engine::evolvingMixDabs(const std::vector<Dab>& dabs, const std::vector<WetSpot>& map, int branches,
                                         const BrushParams& params, float pickup, int tileableMode) const {
    const int cw = static_cast<int>(cfg_.canvas_w);
    const int ch = static_cast<int>(cfg_.canvas_h);
    const bool wrapX = (tileableMode == 1 || tileableMode == 2);
    const bool wrapY = (tileableMode == 1 || tileableMode == 3);
    const auto pixel = [](float v, int size, bool wraps) {
        const int i = static_cast<int>(std::floor(v));
        return wraps ? ((i % size) + size) % size : std::clamp(i, 0, size - 1);
    };
    struct Branch {
        float x = 0.0f, y = 0.0f, load = 0.0f;
        bool started = false;
    };
    std::vector<Branch> state(static_cast<std::size_t>(std::max(1, branches)));
    const float half = 6.0f * std::max(1.0f, params.baseRadius);
    std::vector<Dab> out = dabs;
    for (std::size_t i = 0; i < out.size(); ++i) {
        Dab& d = out[i];
        Branch& b = state[i % state.size()];
        if (b.started) b.load *= std::exp2(-std::hypot(d.x - b.x, d.y - b.y) / half);
        b.x = d.x;
        b.y = d.y;
        b.started = true;
        const int tx = pixel(d.x, cw, wrapX) / static_cast<int>(kTileWidth);
        const int ty = pixel(d.y, ch, wrapY) / static_cast<int>(kTileHeight);
        for (const WetSpot& s : map) {
            if (s.tx == tx && s.ty == ty) {
                b.load = std::max(b.load, static_cast<float>(s.wetness) / 255.0f);
                break;
            }
        }
        d.flow *= std::clamp(std::max(params.mixRatio, pickup * b.load), 0.0f, 1.0f);
    }
    return out;
}

// En symétrie les tampons sont entrelacés (A0, B0, A1, B1) : l'estompe tire depuis le tampon précédent, donc chaque
// branche passe à part, comme pour l'estompe symétrique, sinon elle prélèverait la peinture de l'autre côté.
void Engine::stampEvolvingMix(const std::vector<Dab>& mixed, int branches, const StrokeStyle& style) {
    if (branches <= 1) {
        backend_->stampDirect(mixed.data(), static_cast<int>(mixed.size()), DirectParams{1.0f});
        return;
    }
    std::vector<Dab> one;
    one.reserve(mixed.size() / static_cast<std::size_t>(branches));
    for (int b = 0; b < branches; ++b) {
        one.clear();
        for (std::size_t i = static_cast<std::size_t>(b); i < mixed.size(); i += static_cast<std::size_t>(branches)) {
            one.push_back(mixed[i]);
        }
        backend_->beginStroke(style);   // oublie le tampon précédent
        backend_->stampDirect(one.data(), static_cast<int>(one.size()), DirectParams{1.0f});
    }
}

void Engine::dryWetTiles(float decayFactor) {
    const float f = std::clamp(decayFactor, 0.0f, 1.0f);
    for (auto it = wetTiles_.begin(); it != wetTiles_.end();) {
        it->second.wetness *= f;
        if (it->second.wetness < 1e-3f) {
            it = wetTiles_.erase(it);
        } else {
            ++it;
        }
    }
}

void Engine::clearWetTiles() {
    wetTiles_.clear();
}

CanvasRect Engine::computeDabBounds(const Dab* dabs, int n) const noexcept {
    return computeDabBoundsForMode(dabs, n, tileableMode_);
}

CanvasRect Engine::computeDabBoundsForMode(const Dab* dabs, int n, int tileableMode) const noexcept {
    if (dabs == nullptr || n <= 0) {
        return CanvasRect{};
    }
    const int cw = static_cast<int>(cfg_.canvas_w);
    const int ch = static_cast<int>(cfg_.canvas_h);
    if (cw <= 0 || ch <= 0) {
        return CanvasRect{};
    }
    const bool wrapX = (tileableMode == 1 || tileableMode == 2);
    const bool wrapY = (tileableMode == 1 || tileableMode == 3);
    int x0 = cw;
    int y0 = ch;
    int x1 = 0;
    int y1 = 0;
    auto wrapSpan = [](int raw0, int raw1, int size, int& out0, int& out1) {
        if (raw1 <= raw0) {
            out0 = 0;
            out1 = 0;
            return;
        }
        if (raw1 - raw0 >= size) {
            out0 = 0;
            out1 = size;
            return;
        }
        const int w0 = ((raw0 % size) + size) % size;
        const int w1 = (((raw1 - 1) % size) + size) % size + 1;
        if (w0 < w1) {
            out0 = w0;
            out1 = w1;
        } else {
            out0 = 0;
            out1 = size;
        }
    };
    for (int i = 0; i < n; ++i) {
        const float r = std::max(1.0f, dabBoundsRadius(dabs[i])) + 2.0f;
        const int rawX0 = static_cast<int>(std::floor(dabs[i].x - r));
        const int rawY0 = static_cast<int>(std::floor(dabs[i].y - r));
        const int rawX1 = static_cast<int>(std::ceil(dabs[i].x + r));
        const int rawY1 = static_cast<int>(std::ceil(dabs[i].y + r));
        int ax0 = 0, ax1 = 0, ay0 = 0, ay1 = 0;
        if (wrapX) {
            wrapSpan(rawX0, rawX1, cw, ax0, ax1);
        } else {
            ax0 = std::clamp(rawX0, 0, cw);
            ax1 = std::clamp(rawX1, 0, cw);
        }
        if (wrapY) {
            wrapSpan(rawY0, rawY1, ch, ay0, ay1);
        } else {
            ay0 = std::clamp(rawY0, 0, ch);
            ay1 = std::clamp(rawY1, 0, ch);
        }
        if (ax1 <= ax0 || ay1 <= ay0) {
            continue;
        }
        x0 = std::min(x0, ax0);
        y0 = std::min(y0, ay0);
        x1 = std::max(x1, ax1);
        y1 = std::max(y1, ay1);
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
    if (!isLayerMask8Key(key)) {
        tileStore_->markGpuPending(key);
    }
    ++pendingCountPerKey_[key];
    readbackQueue_.push_back(ReadbackItem{ticket, key, undoEntryId});
    readbackPendingAtomic_.store(static_cast<std::uint32_t>(readbackQueue_.size()), std::memory_order_relaxed);
}

Engine::UndoTileSnapshot Engine::captureSnapshotFromStore(TileKey key, std::uint8_t** asyncBuffer) {
    UndoTileSnapshot snap;
    snap.key = key;

    // Sans travail en double : une tuile déjà compressée (WARM, COLD) donne son bloc tel quel au lieu d'être
    // décompressée puis recompressée ; seule une tuile HOT (en clair) est compressée, directement depuis le pool.
    std::uint32_t uniformColor = 0;
    const std::uint8_t* hotPixels = nullptr;
    switch (tileStore_->snapshotSource(key, uniformColor, hotPixels, snap.data)) {
    case TileStore::SnapshotSource::Empty:
        snap.kind = UndoTileSnapshot::Kind::Empty;
        return snap;
    case TileStore::SnapshotSource::Uniform:
        snap.kind = UndoTileSnapshot::Kind::Uniform;
        snap.uniformColor = uniformColor;
        return snap;
    case TileStore::SnapshotSource::Payload:
        snap.kind = (snap.data.size() == tileBytes(key)) ? UndoTileSnapshot::Kind::Raw
                                                     : UndoTileSnapshot::Kind::Compressed;
        return snap;
    case TileStore::SnapshotSource::HotPixels:
        if (asyncBuffer != nullptr && !isLayerMask8Key(key)) {   // le travailleur ne traite que le RGBA
            SnapshotWorker* worker = snapshotWorker();
            std::uint8_t* buffer = (worker != nullptr) ? worker->acquireBuffer() : nullptr;
            if (buffer != nullptr) {
                // Copie avant que la nouvelle version n'écrase l'emplacement ; classement et LZ4 sur le travailleur.
                std::memcpy(buffer, hotPixels, kTileBytes);
                *asyncBuffer = buffer;
                snap.kind = UndoTileSnapshot::Kind::Empty;   // place réservée, remplie par drainSnapshotWorker
                return snap;
            }
        }
        snapshotFromPixels(hotPixels, snap);
        return snap;
    case TileStore::SnapshotSource::Failed:
        break;
    }

    // Repli : lecture complète, comme avant.
    snap.data.clear();
    tileStore_->read(key, scratchTileA_.data());
    snapshotFromPixels(scratchTileA_.data(), snap);
    return snap;
}

void Engine::snapshotFromPixels(const std::uint8_t* pixels, UndoTileSnapshot& snap) {
    const std::size_t bytes = tileBytes(snap.key);
    if (isLayerMask8Key(snap.key)) {
        // Masque : 0 est une valeur (caché), jamais une absence.
        if (isUniformBytes(pixels, bytes)) {
            snap.kind = UndoTileSnapshot::Kind::Uniform;
            snap.uniformColor = pixels[0];
            return;
        }
    } else {
        if (isAllZero(pixels)) {
            snap.kind = UndoTileSnapshot::Kind::Empty;
            return;
        }
        std::uint32_t uniformColor = 0;
        if (isUniform(pixels, uniformColor)) {
            snap.kind = UndoTileSnapshot::Kind::Uniform;
            snap.uniformColor = uniformColor;
            return;
        }
    }

    const int maxCompressed = static_cast<int>(CompressedArena::kClassSizes[4]);
    const int compressedSize = LZ4_compress_default(
        reinterpret_cast<const char*>(pixels),
        reinterpret_cast<char*>(scratchCompress_.data()),
        static_cast<int>(bytes),
        maxCompressed);

    if (compressedSize > 0) {
        snap.kind = UndoTileSnapshot::Kind::Compressed;
        snap.data.assign(scratchCompress_.data(), scratchCompress_.data() + compressedSize);
    } else {
        snap.kind = UndoTileSnapshot::Kind::Raw;
        snap.data.assign(pixels, pixels + bytes);
    }
}

bool Engine::decodeSnapshotToPixels(const UndoTileSnapshot& snap,
                                    std::vector<std::uint8_t>& outPixels,
                                    bool& outIsEmpty) {
    const std::size_t bytes = tileBytes(snap.key);
    const bool mask8 = isLayerMask8Key(snap.key);
    outPixels.resize(bytes);
    outIsEmpty = false;
    auto uniform = [&](std::uint32_t value) {
        if (mask8) {
            std::memset(outPixels.data(), static_cast<int>(value & 0xFFu), bytes);
        } else {
            fillUniform(outPixels.data(), value);
        }
    };

    switch (snap.kind) {
    case UndoTileSnapshot::Kind::Empty:
        std::memset(outPixels.data(), 0, bytes);
        outIsEmpty = true;
        return true;
    case UndoTileSnapshot::Kind::Uniform:
        uniform(snap.uniformColor);
        return true;
    case UndoTileSnapshot::Kind::Compressed: {
        const int decoded = LZ4_decompress_safe(
            reinterpret_cast<const char*>(snap.data.data()),
            reinterpret_cast<char*>(outPixels.data()),
            static_cast<int>(snap.data.size()),
            static_cast<int>(bytes));
        return decoded == static_cast<int>(bytes);
    }
    case UndoTileSnapshot::Kind::Gpu:
        return false;   // matérialisé avant tout décodage (materializeGpuEntry)
    case UndoTileSnapshot::Kind::Raw:
        if (snap.data.size() != bytes) {
            return false;
        }
        std::memcpy(outPixels.data(), snap.data.data(), bytes);
        return true;
    case UndoTileSnapshot::Kind::Spilled: {
        std::vector<std::uint8_t> block;
        if (!undoPack_.get(snap.coldHandle, block) || block.empty()) {
            return false;
        }
        const std::uint8_t tag = block[0];
        if (tag == kUndoTagEmpty && block.size() == 1) {
            std::memset(outPixels.data(), 0, bytes);
            outIsEmpty = true;
            return true;
        }
        if (tag == kUndoTagUniform && block.size() == 5) {
            const std::uint32_t c = detail::decodeU32Le(block.data() + 1);
            uniform(c);
            return true;
        }
        if (tag == kUndoTagCompressed && block.size() > 1) {
            const int decoded = LZ4_decompress_safe(
                reinterpret_cast<const char*>(block.data() + 1),
                reinterpret_cast<char*>(outPixels.data()),
                static_cast<int>(block.size() - 1),
                static_cast<int>(bytes));
            return decoded == static_cast<int>(bytes);
        }
        if (tag == kUndoTagRaw && block.size() == 1 + bytes) {
            std::memcpy(outPixels.data(), block.data() + 1, bytes);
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
    if (!materializeGpuEntry(entry)) {
        return false;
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
        case UndoTileSnapshot::Kind::Gpu:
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

// Au rejeu, ce que l'historique en direct évince est marqué et non jeté : une ancienne appli ignore les réglages, et
// son UNDO peut viser un trait que 200 réglages avaient évincé. finishReplay() retire ensuite ces entrées.
void Engine::enforceStepLimit(std::deque<UndoEntry>& stack) const {
    if (!replaying_) {
        while (stack.size() > kMaxUndoSteps) {
            stack.pop_front();
        }
        return;
    }
    const auto live = [](const UndoEntry& e) { return !e.evicted && !e.replayOnlyRedo; };
    auto liveCount = static_cast<std::size_t>(std::count_if(stack.begin(), stack.end(), live));
    for (auto it = stack.begin(); liveCount > kMaxUndoSteps && it != stack.end();) {
        if (!live(*it)) {
            ++it;
            continue;
        }
        --liveCount;
        if (it->layerChange == LayerChange::Props) {
            it = stack.erase(it);   // une ancienne appli n'a pas cette étape
        } else {
            it->evicted = true;
            ++it;
        }
    }
    // Borne propre à l'ancienne appli : 200 étapes, réglages non comptés.
    const auto isStroke = [](const UndoEntry& e) { return e.layerChange != LayerChange::Props; };
    auto strokes = static_cast<std::size_t>(std::count_if(stack.begin(), stack.end(), isStroke));
    for (auto it = stack.begin(); strokes > kMaxUndoSteps && it != stack.end();) {
        if (isStroke(*it)) {
            --strokes;
            it = stack.erase(it);
        } else {
            ++it;
        }
    }
}

void Engine::enforceUndoLimits() {
    enforceStepLimit(undoStack_);
    enforceStepLimit(redoStack_);

    const auto layerBytes = [](const VectorLayerData& data) {
        std::size_t bytes = data.paths.size() * sizeof(VectorPath);
        for (const VectorPath& p : data.paths) bytes += p.nodes.size() * sizeof(VectorNode);
        return bytes;
    };
    const auto entryBytes = [&layerBytes](const UndoEntry& e) {
        std::size_t bytes = layerBytes(e.layerState.vector_data);
        for (const auto& vb : e.canvasVectorMetas) bytes += layerBytes(vb.data);
        for (const LayerState& node : e.tree.nodes) bytes += layerBytes(node.vector_data);
        return bytes;
    };
    std::size_t vectorBytes = 0;
    for (const auto& e : undoStack_) vectorBytes += entryBytes(e);
    for (const auto& e : redoStack_) vectorBytes += entryBytes(e);
    for (auto* stack : {&undoStack_, &redoStack_}) {
        while (vectorBytes > kMaxUndoVectorBytes && stack->size() > 1u) {
            vectorBytes -= entryBytes(stack->front());
            stack->pop_front();
        }
    }
    recomputeUndoRamBytes();

    if (undoRamBytesCur_ > undoRamBytesMax_) {
        for (auto& entry : undoStack_) {
            if (undoRamBytesCur_ <= undoRamBytesMax_) {
                break;
            }
            if (!entry.spilled && !entryHasGpu(entry)) {
                spillUndoEntry(entry);
            }
        }
        for (auto& entry : redoStack_) {
            if (undoRamBytesCur_ <= undoRamBytesMax_) {
                break;
            }
            if (!entry.spilled && !entryHasGpu(entry)) {
                spillUndoEntry(entry);
            }
        }
        recomputeUndoRamBytes();
    }
}

void Engine::purgeLayerHistory(std::uint32_t layerId) {
    std::vector<std::uint32_t> dependents;
    const auto collect = [&](const LayerState& node) {
        if (node.linked_raster_id == layerId && findLayerIndex(node.id) < 0) dependents.push_back(node.id);
    };
    for (const auto* stack : {&undoStack_, &redoStack_}) {
        for (const auto& entry : *stack) {
            for (const auto& node : entry.tree.nodes) collect(node);
            if (entry.layerChange == LayerChange::Insert) collect(entry.layerState);
        }
    }
    std::sort(dependents.begin(), dependents.end());
    dependents.erase(std::unique(dependents.begin(), dependents.end()), dependents.end());
    for (const std::uint32_t dependent : dependents) purgeLayerHistory(dependent);
    scrubLayerFromStructureHistory(undoStack_, layerId);
    scrubLayerFromStructureHistory(redoStack_, layerId);
    auto touchesLayer = [layerId](const UndoEntry& e) {
        if (e.layerChange == LayerChange::Structure) {
            return false;   // nettoyée ci-dessus : elle porte aussi d'autres nœuds
        }
        if (e.layerChange != LayerChange::None && e.layerState.id == layerId) {
            return true;
        }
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

void Engine::collectFrameReadbacks() {
    const std::size_t size = readbackQueue_.size();
    std::size_t cap = 0;
    if (strokeActive_) {
        // Trait en cours : le thread GL reste au trait. On ne range rien (décompression, LZ4), sauf si la file
        // déborde, et alors au plus readbackPerFrame_ tuiles par image, jamais une rafale.
        cap = (size > readbackHighWater_) ? readbackPerFrame_ : 0u;
    } else {
        cap = std::max(readbackPerFrame_,
                       size > readbackHighWater_ ? size - readbackHighWater_ : std::size_t{0});
    }
    if (cap == 0) {
        // Émettre les relectures différées ne coûte presque rien au CPU : on continue pendant le trait.
        if (backendReady()) {
            backend_->pumpReadbacks();
        }
        return;
    }
    collectReadyReadbacks(cap);
}

SnapshotWorker* Engine::snapshotWorker() {
    if (!snapshotWorker_ && workerBuffers_ > 0u) {
        try {
            snapshotWorker_ = std::make_unique<SnapshotWorker>(workerBuffers_, &encodeSnapshotPixels);
        } catch (...) {
            workerBuffers_ = 0;   // pas de fil possible : compression sur place, comme avant
            snapshotWorker_.reset();
        }
    }
    return snapshotWorker_.get();
}

void Engine::promoteCompletedUndoEntries() {
    // Dans l'ordre : une entrée ne passe dans l'historique que relue et compressée en entier.
    while (!pendingUndoEntries_.empty() && pendingUndoEntries_.front().remainingTiles == 0u &&
           pendingUndoEntries_.front().pendingJobs == 0u) {
        UndoEntry completed = std::move(pendingUndoEntries_.front().entry);
        pendingUndoEntries_.pop_front();
        undoStack_.push_back(std::move(completed));
        enforceUndoLimits();
    }
}

void Engine::drainSnapshotWorker() {
    if (!snapshotWorker_) {
        return;
    }
    scratchWorkerResults_.clear();
    if (!snapshotWorker_->takeResults(scratchWorkerResults_)) {
        return;
    }
    for (SnapshotWorker::Result& r : scratchWorkerResults_) {
        for (auto& pe : pendingUndoEntries_) {
            if (pe.id != r.entryId) {
                continue;
            }
            if (r.index < pe.entry.tiles.size()) {
                UndoTileSnapshot& snap = pe.entry.tiles[r.index];
                switch (r.kind) {
                case SnapshotWorker::Kind::Empty:
                    snap.kind = UndoTileSnapshot::Kind::Empty;
                    break;
                case SnapshotWorker::Kind::Uniform:
                    snap.kind = UndoTileSnapshot::Kind::Uniform;
                    snap.uniformColor = r.uniformColor;
                    break;
                case SnapshotWorker::Kind::Compressed:
                    snap.kind = UndoTileSnapshot::Kind::Compressed;
                    break;
                case SnapshotWorker::Kind::Raw:
                    snap.kind = UndoTileSnapshot::Kind::Raw;
                    break;
                }
                snap.data = std::move(r.data);
                pe.entry.ramBytes += (snap.kind == UndoTileSnapshot::Kind::Uniform) ? 4u : snap.data.size();
            }
            if (pe.pendingJobs > 0u) {
                --pe.pendingJobs;
            }
            break;
        }
    }
    scratchWorkerResults_.clear();
    promoteCompletedUndoEntries();
    recomputeUndoRamBytes();
}

void Engine::finishSnapshotWorker() {
    if (!snapshotWorker_) {
        return;
    }
    snapshotWorker_->waitIdle();
    drainSnapshotWorker();
}

// --- Historique récent sur le GPU (évolution 17, phase 4) ---------------------------------------------------
//
// À la fin d'un trait (non direct, calque actif), l'ancien contenu des tuiles touchées est copié dans un atlas du
// rendu (copie GPU) au lieu d'être relu vers le CPU : l'entrée d'historique porte des instantanés Kind::Gpu et le
// magasin CPU prend du retard sur ces tuiles (gpuDirtyKeys_). Annuler / rétablir une telle entrée échange l'atlas et
// le calque actif sur le GPU, sans rien relire. Toute opération qui a besoin du magasin passe par
// flushAndCollectReadbacks, qui le resynchronise d'abord. Les instantanés GPU sont matérialisés vers le CPU quand
// il le faut (historique appliqué par le chemin de référence, passage au disque, perte du contexte GL), ou évincés
// en tâche de fond pour garder des emplacements libres et avant un checkpoint.

bool Engine::gpuHistoryUsable() const {
    return gpuUndoTiles_ > 0u && backendReady() && backend_->gpuSnapshotCapacity() > 0 && !finalMode_ && !activeReliefShown() &&
           deferredReplay_.empty() && !maskSurfaceLive_;
}

bool Engine::entryHasGpu(const UndoEntry& entry) noexcept {
    for (const auto& snap : entry.tiles) {
        if (snap.kind == UndoTileSnapshot::Kind::Gpu) {
            return true;
        }
    }
    return false;
}

bool Engine::undoStackHasGpu() const noexcept {
    for (const auto& e : undoStack_) {
        if (entryHasGpu(e)) {
            return true;
        }
    }
    return false;
}

bool Engine::gpuFreeSlots(std::size_t want, std::vector<int>& out) {
    out.clear();
    const int capacity = backendReady() ? backend_->gpuSnapshotCapacity() : 0;
    if (capacity <= 0 || want > static_cast<std::size_t>(capacity)) {
        return false;
    }
    // Les emplacements libres se déduisent de l'historique : aucune libération à suivre quand une entrée disparaît.
    scratchGpuSlotUsed_.assign(static_cast<std::size_t>(capacity), 0);
    auto mark = [&](const UndoEntry& e) {
        for (const auto& snap : e.tiles) {
            if (snap.kind == UndoTileSnapshot::Kind::Gpu && snap.gpuSlot >= 0 && snap.gpuSlot < capacity) {
                scratchGpuSlotUsed_[static_cast<std::size_t>(snap.gpuSlot)] = 1;
            }
        }
    };
    for (const auto& e : undoStack_) mark(e);
    for (const auto& e : redoStack_) mark(e);
    for (const auto& pe : pendingUndoEntries_) mark(pe.entry);
    for (int i = 0; i < capacity && out.size() < want; ++i) {
        if (scratchGpuSlotUsed_[static_cast<std::size_t>(i)] == 0) {
            out.push_back(i);
        }
    }
    if (out.size() < want) {
        out.clear();
        return false;
    }
    return true;
}

void Engine::syncGpuDirtyToStore(std::size_t maxTiles) {
    if (gpuDirtyKeys_.empty()) {
        return;
    }
    if (!backendReady()) {
        gpuDirtyKeys_.clear();   // plus de GPU : rien à rattraper (le contexte a été rendu après matérialisation)
        return;
    }
    // Relectures non bloquantes ; l'historique, lui, reste sur le GPU (annuler reste instantané).
    std::size_t n = 0;
    for (auto it = gpuDirtyKeys_.begin(); it != gpuDirtyKeys_.end() && n < maxTiles; ++n) {
        const TileKey key = *it;
        it = gpuDirtyKeys_.erase(it);
        enqueueTileReadback(key, 0, backend_->requestReadback(keyTx(key), keyTy(key)));
    }
}

bool Engine::materializeGpuEntry(UndoEntry& entry) {
    bool ok = true;
    for (auto& snap : entry.tiles) {
        if (snap.kind != UndoTileSnapshot::Kind::Gpu) {
            continue;
        }
        // Une éviction en cours sur cet instantané sera ignorée à son arrivée (jeton remis à zéro).
        snap.gpuToken = 0;
        if (!backendReady() ||
            !backend_->readGpuSnapshotNow(snap.gpuSlot, keyTx(snap.key), keyTy(snap.key), scratchTileA_.data())) {
            ok = false;
            snap.kind = UndoTileSnapshot::Kind::Empty;
            snap.gpuSlot = -1;
            continue;
        }
        snap.gpuSlot = -1;
        snap.data.clear();
        snapshotFromPixels(scratchTileA_.data(), snap);
        entry.ramBytes += (snap.kind == UndoTileSnapshot::Kind::Uniform) ? 4u : snap.data.size();
    }
    return ok;
}

bool Engine::materializeAllGpuHistory() {
    // Une étape dont un instantané n'a pas pu être relu ne doit jamais être appliquée (le résultat serait faux) :
    // elle est retirée de l'historique avec toutes les étapes plus anciennes, l'historique restant cohérent.
    bool ok = true;
    std::size_t dropUndo = 0;
    for (std::size_t i = 0; i < undoStack_.size(); ++i) {
        if (!materializeGpuEntry(undoStack_[i])) {
            ok = false;
            dropUndo = i + 1;
        }
    }
    bool pendingFailed = false;
    for (auto it = pendingUndoEntries_.begin(); it != pendingUndoEntries_.end();) {
        if (!materializeGpuEntry(it->entry)) {
            ok = false;
            pendingFailed = true;
            it = pendingUndoEntries_.erase(it);   // ses relectures éventuelles seront ignorées (entrée introuvable)
        } else {
            ++it;
        }
    }
    if (pendingFailed) {
        dropUndo = undoStack_.size();
    }
    undoStack_.erase(undoStack_.begin(), undoStack_.begin() + static_cast<std::ptrdiff_t>(dropUndo));
    bool redoFailed = false;
    for (auto& e : redoStack_) {
        redoFailed = !materializeGpuEntry(e) || redoFailed;
    }
    if (redoFailed) {
        ok = false;
        redoStack_.clear();
    }
    recomputeUndoRamBytes();
    return ok;
}

Engine::UndoTileSnapshot* Engine::findGpuSnapshotByToken(std::uint64_t token, UndoEntry** owner) {
    auto scan = [&](UndoEntry& e) -> UndoTileSnapshot* {
        for (auto& snap : e.tiles) {
            if (snap.kind == UndoTileSnapshot::Kind::Gpu && snap.gpuToken == token) {
                *owner = &e;
                return &snap;
            }
        }
        return nullptr;
    };
    for (auto& e : undoStack_) {
        if (UndoTileSnapshot* s = scan(e)) return s;
    }
    for (auto& e : redoStack_) {
        if (UndoTileSnapshot* s = scan(e)) return s;
    }
    for (auto& pe : pendingUndoEntries_) {
        if (UndoTileSnapshot* s = scan(pe.entry)) return s;
    }
    *owner = nullptr;
    return nullptr;
}

std::size_t Engine::evictGpuHistory(bool all, std::size_t maxTiles) {
    if (!backendReady() || backend_->gpuSnapshotCapacity() <= 0) {
        return 0;
    }
    const int capacity = backend_->gpuSnapshotCapacity();
    if (!all) {
        // Objectif : la moitié de l'atlas libre (ou en cours de libération) pour les prochains traits.
        int busy = 0;
        auto count = [&](const UndoEntry& e) {
            for (const auto& snap : e.tiles) {
                if (snap.kind == UndoTileSnapshot::Kind::Gpu && snap.gpuToken == 0u) {
                    ++busy;
                }
            }
        };
        for (const auto& e : undoStack_) count(e);
        for (const auto& e : redoStack_) count(e);
        if (busy <= capacity / 2) {
            return 0;
        }
    }
    // Les plus anciennes d'abord : bas de la pile d'annulation (les plus récentes restent instantanées).
    std::size_t requested = 0;
    for (auto& e : undoStack_) {
        for (auto& snap : e.tiles) {
            if (requested >= maxTiles) {
                return requested;
            }
            if (snap.kind != UndoTileSnapshot::Kind::Gpu || snap.gpuToken != 0u) {
                continue;
            }
            snap.gpuToken = nextGpuToken_++;
            ReadbackItem item;
            item.ticket = backend_->requestGpuSnapshotReadback(snap.gpuSlot, keyTx(snap.key), keyTy(snap.key));
            item.key = snap.key;
            item.gpuToken = snap.gpuToken;
            readbackQueue_.push_back(item);
            ++requested;
        }
    }
    readbackPendingAtomic_.store(static_cast<std::uint32_t>(readbackQueue_.size()), std::memory_order_relaxed);
    return requested;
}

bool Engine::isUndoEntryPersistableInState(const UndoEntry& e) noexcept {
    // state.bin ne sait pas porter les changements structurels de calques, le texte, les réglages ni le vectoriel.
    return e.canvasVectorMetas.empty() && (e.layerChange == LayerChange::None || e.layerChange == LayerChange::Mask) &&
           !(e.layerChange == LayerChange::None && e.layerState.id != 0);
}

int Engine::tryGpuUndoRedo(bool isUndo) {
    if (!gpuHistoryUsable() || !pendingUndoEntries_.empty()) {
        return -1;
    }
    auto& srcStack = isUndo ? undoStack_ : redoStack_;
    auto& dstStack = isUndo ? redoStack_ : undoStack_;
    if (srcStack.empty()) {
        return -1;
    }
    const UndoEntry& top = srcStack.back();
    if (!isUndo && top.persistedBeforeCheckpoint && isUndoEntryPersistableInState(top)) {
        return -1;
    }
    if (top.layerChange != LayerChange::None || top.layerState.id != 0 || top.tiles.empty()) {
        return -1;
    }
    for (const auto& snap : top.tiles) {
        if (snap.kind != UndoTileSnapshot::Kind::Gpu || snap.gpuToken != 0u ||
            keyLayerId(snap.key) != activeLayerId_) {
            return -1;
        }
    }

    std::uint64_t seq = 0;
    const int jrc = appendJournal(isUndo ? RecordType::UNDO : RecordType::REDO, encodeEmptyRecordPayload(), &seq);
    if (jrc != ES_OK) {
        return jrc;
    }
    UndoEntry entry = std::move(srcStack.back());
    srcStack.pop_back();
    // Échange sur le GPU : après l'échange, l'emplacement garde l'état quitté, qui sert à l'opération inverse.
    for (const auto& snap : entry.tiles) {
        backend_->gpuSwapTile(snap.gpuSlot, keyTx(snap.key), keyTy(snap.key));
        noteSourceEdit(keyLayerId(snap.key));
        gpuDirtyKeys_.insert(snap.key);
    }
    dstStack.push_back(std::move(entry));
    enforceUndoLimits();
    lastCompletedSeq_ = seq;
    return 1;
}

std::size_t Engine::collectReadyReadbacks(std::size_t maxTiles) {
    if (!backendReady()) {
        return 0;
    }
    drainSnapshotWorker();

    std::size_t collected = 0;
    std::vector<std::uint32_t> activeUpdatedTiles;
    while (!readbackQueue_.empty() && collected < maxTiles) {
        const ReadbackItem& front = readbackQueue_.front();
        if (!backend_->pollReadback(front.ticket, scratchTileB_.data())) {
            break; // Ordre FIFO strict
        }

        if (front.gpuToken != 0u) {
            // Éviction d'un emplacement de l'atlas : l'instantané passe sur le CPU (s'il existe encore).
            UndoEntry* holder = nullptr;
            UndoTileSnapshot* gsnap = findGpuSnapshotByToken(front.gpuToken, &holder);
            if (gsnap != nullptr && holder != nullptr) {
                gsnap->gpuToken = 0;
                gsnap->gpuSlot = -1;
                gsnap->data.clear();
                snapshotFromPixels(scratchTileB_.data(), *gsnap);
                holder->ramBytes += (gsnap->kind == UndoTileSnapshot::Kind::Uniform) ? 4u : gsnap->data.size();
            }
            readbackQueue_.pop_front();
            ++collected;
            promoteCompletedUndoEntries();
            continue;
        }

        PendingUndoEntry* owner = nullptr;
        for (auto& pe : pendingUndoEntries_) {
            if (pe.id == front.undoEntryId) {
                owner = &pe;
                break;
            }
        }
        std::uint8_t* asyncBuffer = nullptr;
        UndoTileSnapshot oldSnap;
        if (owner != nullptr) {   // relecture de resynchronisation (sans entrée) : pas d'instantané à prendre
            oldSnap = captureSnapshotFromStore(front.key, &asyncBuffer);
        }
        if (isLayerMask8Key(front.key)) {
            // La texture active porte le masque en niveaux de gris : seul le canal R est gardé ; hors toile, la
            // relecture vaut zéro et doit rester à la valeur par défaut.
            const LayerState* node = findNode(keyLayerId(front.key));
            const std::uint8_t def = node != nullptr ? node->mask_default : 255;
            maskScratch_.assign(kMaskTileBytes, def);
            const int x0 = keyTx(front.key) * static_cast<int>(kTileWidth);
            const int y0 = keyTy(front.key) * static_cast<int>(kTileHeight);
            const int w = std::min(static_cast<int>(kTileWidth), static_cast<int>(cfg_.canvas_w) - x0);
            const int h = std::min(static_cast<int>(kTileHeight), static_cast<int>(cfg_.canvas_h) - y0);
            for (int y = 0; y < h; ++y) {
                for (int x = 0; x < w; ++x) {
                    const std::size_t p = static_cast<std::size_t>(y) * kTileWidth + static_cast<std::size_t>(x);
                    maskScratch_[p] = scratchTileB_[p * 4u];
                }
            }
            writeMaskTile(front.key, maskScratch_.data(), def);
        } else {
            tileStore_->write(front.key, scratchTileB_.data());
            dirtyKeys_.insert(front.key);
        }
        if (finalMode_ && keyLayerId(front.key) == activeLayerId_) {
            activeUpdatedTiles.push_back(
                (static_cast<std::uint32_t>(keyTy(front.key)) << 16) |
                static_cast<std::uint32_t>(keyTx(front.key)));
        }

        auto cntIt = pendingCountPerKey_.find(front.key);
        if (cntIt != pendingCountPerKey_.end()) {
            if (cntIt->second <= 1u) {
                pendingCountPerKey_.erase(cntIt);
                tileStore_->clearGpuPending(front.key);
            } else {
                --cntIt->second;
            }
        }

        if (owner != nullptr) {
            const std::size_t index = owner->entry.tiles.size();
            if (asyncBuffer != nullptr) {
                snapshotWorker_->submit(asyncBuffer, owner->id, index);
                ++owner->pendingJobs;
            } else {
                owner->entry.ramBytes +=
                    (oldSnap.kind == UndoTileSnapshot::Kind::Uniform) ? 4u : oldSnap.data.size();
            }
            owner->entry.tiles.push_back(std::move(oldSnap));
            if (owner->remainingTiles > 0u) {
                --owner->remainingTiles;
            }
        }

        readbackQueue_.pop_front();
        ++collected;
        promoteCompletedUndoEntries();
    }

    backend_->pumpReadbacks();

    if (finalMode_ && !activeUpdatedTiles.empty()) {
        const int activeIdx = findLayerIndex(activeLayerId_);
        // Le voile de relief suit l'alpha du calque : il se recalcule quand les pixels arrivent au magasin.
        bool refresh = !replaying_ && (finalComposedFromStore() || (activeReliefShown() && !reliefLift_));
        if (!refresh && activeIdx >= 0) {
            for (int i = activeIdx + 1; i < static_cast<int>(layers_.size()); ++i) {
                // Avec des groupes, la base d'un calque écrêté peut être un groupe qui contient le calque actif.
                if (layers_[static_cast<std::size_t>(i)].clip && (hasGroups() || findClipBaseIndex(i) == activeIdx)) {
                    refresh = true;
                    break;
                }
            }
        }
        if (refresh) {
            std::sort(activeUpdatedTiles.begin(), activeUpdatedTiles.end());
            activeUpdatedTiles.erase(
                std::unique(activeUpdatedTiles.begin(), activeUpdatedTiles.end()),
                activeUpdatedTiles.end());
            for (const std::uint32_t packed : activeUpdatedTiles) {
                updateFinalTile(static_cast<int>(packed & 0xFFFFu), static_cast<int>(packed >> 16));
            }
        }
    }

    readbackPendingAtomic_.store(static_cast<std::uint32_t>(readbackQueue_.size()), std::memory_order_relaxed);
    recomputeUndoRamBytes();
    return collected;
}

int Engine::idle(int budgetUs) {
    if (!docOpen_ || !backendReady()) {
        return 0;
    }
    const auto t0 = std::chrono::steady_clock::now();
    auto overBudget = [&]() {
        return std::chrono::duration_cast<std::chrono::microseconds>(
                   std::chrono::steady_clock::now() - t0).count() >= budgetUs;
    };
    bool flushed = false;
    // Au moins une tuile par appel, pour toujours avancer même avec un budget minuscule.
    while (!readbackQueue_.empty()) {
        if (collectReadyReadbacks(1) == 0) {
            if (flushed) {
                break;
            }
            // Relecture pas encore prête : au calme, on attend une fois la plus ancienne. Jamais flushReadbacks ici :
            // il forcerait aussi toutes les relectures différées du dernier trait, une attente par tuile, juste au
            // moment où l'on repose souvent le doigt.
            backend_->waitOldestReadback();
            flushed = true;
        } else if (overBudget()) {
            break;
        }
    }
    drainSnapshotWorker();
    // Historique GPU : garder des emplacements libres, et tout passer sur le CPU avant un checkpoint (sans bloquer :
    // relectures asynchrones, rangées par les tranches suivantes).
    const bool checkpointWanted = checkpointDue_ && !strokeActive_ && deferredReplay_.empty();
    if (!strokeActive_ && readbackQueue_.size() < readbackHighWater_) {
        (void)evictGpuHistory(checkpointWanted, 2u * readbackPerFrame_);
        // Le magasin rattrape aussi le GPU au calme, par petits lots : la pipette, les miniatures ou un changement
        // de calque ne trouvent alors presque plus rien à relire d'un coup.
        syncGpuDirtyToStore(2u * readbackPerFrame_);
    }
    const bool workerBusy = snapshotWorker_ && snapshotWorker_->outstanding() > 0u;
    if (readbackQueue_.empty() && !workerBusy && checkpointWanted && !undoStackHasGpu() && !overBudget()) {
        (void)runCheckpointInternal();
    }
    const bool checkpointPending = checkpointDue_ && !strokeActive_ && deferredReplay_.empty();
    const bool syncPending = !gpuDirtyKeys_.empty() && !strokeActive_;
    const bool compressionPending = compressInactiveLayers(t0 + std::chrono::microseconds(budgetUs));
    return (!readbackQueue_.empty() || workerBusy || checkpointPending || syncPending || compressionPending) ? 1 : 0;
}

void Engine::flushAndCollectReadbacks() {
    // Le magasin rattrape d'abord le GPU (tuiles modifiées par l'historique GPU), puis tout est rangé.
    syncGpuDirtyToStore();
    if (backendReady() && !readbackQueue_.empty()) {
        backend_->flushReadbacks();
        collectReadyReadbacks();
    }
    // L'historique complet est exigé par tous les appelants : on attend aussi les compressions en cours.
    finishSnapshotWorker();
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

void Engine::syncActiveClipBase(const std::vector<std::uint32_t>* only) {
    if (!backendReady() || !tileStore_) {
        return;
    }
    const int activeIdx = findLayerIndex(activeLayerId_);
    if (activeIdx < 0) {
        backend_->setActiveClipped(false);
        return;
    }
    const int baseIdx = findClipBaseIndex(activeIdx);
    // En affichage direct d'un masque, le rendu applique lui-même le masque du calque actif.
    const bool ownMask = !maskSurfaceLive_ && hasActiveMask(layers_[static_cast<std::size_t>(activeIdx)]);
    const bool ancestorMasked = !groupedFinal_ && hasAncestorMask(activeIdx);
    const bool masked = ownMask || ancestorMasked;
    const auto* base = baseIdx < 0 ? nullptr : &layers_[static_cast<std::size_t>(baseIdx)];
    backend_->setActiveClipped(base != nullptr || masked);
    if (base == nullptr && !masked) return;

    const auto lid = static_cast<std::uint16_t>(activeLayerId_);
    const bool baseVisible = base == nullptr || layerVisible(*base);
    const auto wanted = [only](int tx, int ty) {
        return only == nullptr || std::find(only->begin(), only->end(),
                                            (static_cast<std::uint32_t>(ty) << 16) | static_cast<std::uint32_t>(tx)) !=
                                      only->end();
    };
    if (base != nullptr && base->isGroup()) {
        std::vector<std::uint8_t> layerTile(kTileBytes), clipTile(kTileBytes), content(kTileBytes);
        for (std::uint16_t ty = 0; ty < tilesY_; ++ty) {
            for (std::uint16_t tx = 0; tx < tilesX_; ++tx) {
                if (!wanted(tx, ty)) continue;
                ComposeJob job{tx, ty, 0, kTileBytes, 0, static_cast<int>(layers_.size()), true,
                               layerTile.data(), clipTile.data(), false};
                if (!baseVisible || !subtreeHasPixels(job, baseIdx)) {
                    backend_->uploadClipBaseTile(tx, ty, nullptr);
                    continue;
                }
                composeGroupContent(job, baseIdx, content.data());
                if (ownMask) applyLayerMask(makeTileKey(lid, tx, ty), content.data());
                if (ancestorMasked) applyAncestorMasks(makeTileKey(lid, tx, ty), content.data());
                backend_->uploadClipBaseTile(tx, ty, content.data());
            }
        }
        return;
    }
    for (std::uint16_t ty = 0; ty < tilesY_; ++ty) {
        for (std::uint16_t tx = 0; tx < tilesX_; ++tx) {
            if (!wanted(tx, ty)) continue;
            if (base == nullptr) {
                std::memset(scratchTileA_.data(), 255, kTileBytes);
            } else if (baseVisible && base->requiresRasterProjection()) {
                // Base liée ou transformée : ses tuiles brutes sont vides ou mal placées.
                projectRasterLayerTile(*base, tx, ty, scratchTileA_.data());
            } else {
                const TileKey baseKey = makeTileKey(static_cast<std::uint16_t>(base->id), tx, ty);
                if (!baseVisible || tileStore_->state(baseKey) == TileState::Empty) {
                    backend_->uploadClipBaseTile(tx, ty, nullptr);
                    continue;
                }
                tileStore_->read(baseKey, scratchTileA_.data());
                applyLayerMask(baseKey, scratchTileA_.data());
            }
            if (ownMask) applyLayerMask(makeTileKey(lid, tx, ty), scratchTileA_.data());
            if (ancestorMasked) applyAncestorMasks(makeTileKey(lid, tx, ty), scratchTileA_.data());
            backend_->uploadClipBaseTile(tx, ty, scratchTileA_.data());
        }
    }
}

bool Engine::shouldComposeLayer(std::uint32_t layerId, std::uint32_t& outTintRgb, float& outOpacityMul) const noexcept {
    outTintRgb = 0u;
    outOpacityMul = 1.0f;
    if (!animationOptions_.animationMode) {
        return true;
    }
    const std::int32_t lid = static_cast<std::int32_t>(layerId);
    if (lid == animationOptions_.bgLayerId || lid == animationOptions_.activeFrameLayer) {
        return true;
    }
    if (lid == animationOptions_.prevFrameLayer && animationOptions_.onionPrevAlpha > 0.0f) {
        outTintRgb = 0xD94444u;
        outOpacityMul = animationOptions_.onionPrevAlpha;
        return true;
    }
    if (lid == animationOptions_.nextFrameLayer && animationOptions_.onionNextAlpha > 0.0f) {
        outTintRgb = 0x3BA55Du;
        outOpacityMul = animationOptions_.onionNextAlpha;
        return true;
    }
    for (int i = findLayerIndex(layerId); i >= 0;) {
        const auto parentId = static_cast<std::int32_t>(layers_[static_cast<std::size_t>(i)].parent_id);
        if (parentId == 0) break;
        if (parentId == animationOptions_.bgLayerId || parentId == animationOptions_.activeFrameLayer ||
            (parentId == animationOptions_.prevFrameLayer && animationOptions_.onionPrevAlpha > 0.0f) ||
            (parentId == animationOptions_.nextFrameLayer && animationOptions_.onionNextAlpha > 0.0f)) {
            return true;
        }
        i = findLayerIndex(static_cast<std::uint32_t>(parentId));
    }
    return false;
}

static void applyPremulTint(std::uint8_t* px, std::size_t bytes, std::uint32_t rgb) noexcept {
    const std::uint32_t tr = (rgb >> 16u) & 0xFFu;
    const std::uint32_t tg = (rgb >> 8u) & 0xFFu;
    const std::uint32_t tb = rgb & 0xFFu;
    for (std::size_t i = 0; i < bytes; i += 4u) {
        const std::uint32_t a = px[i + 3u];
        if (a == 0u) continue;
        px[i + 0u] = static_cast<std::uint8_t>((tr * a + 127u) / 255u);
        px[i + 1u] = static_cast<std::uint8_t>((tg * a + 127u) / 255u);
        px[i + 2u] = static_cast<std::uint8_t>((tb * a + 127u) / 255u);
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
    if (hasGroups()) {
        rebuildGroupedComposite(which, activeIdx);
        return;
    }

    if (which == RenderBackend::Composite::Below) {
        bool hasAdjustBelow = false;
        for (int i = 0; i < activeIdx; ++i) {
            const LayerState& l = layers_[static_cast<std::size_t>(i)];
            if (l.kind == ES_NODE_ADJUSTMENT && layerVisible(l) && effectiveLayerOpacity(l, true) > 0.0f) {
                hasAdjustBelow = true;
                break;
            }
        }
        if (hasAdjustBelow) {
            backend_->beginComposite(which);
            groupLayerScratch_.resize(kTileBytes);
            groupClipScratch_.resize(kTileBytes);
            for (std::uint16_t ty = 0; ty < tilesY_; ++ty) {
                for (std::uint16_t tx = 0; tx < tilesX_; ++tx) {
                    composeTileRowsWithScratch(tx, ty, 0, static_cast<int>(kTileHeight),
                                               scratchTileA_.data(), false,
                                               groupLayerScratch_, groupClipScratch_, 0, activeIdx,
                                               -1, nullptr, true);
                    bool nonEmpty = false;
                    for (std::size_t p = 3; p < kTileBytes; p += 4) {
                        if (scratchTileA_[p] != 0) {
                            nonEmpty = true;
                            break;
                        }
                    }
                    if (nonEmpty) {
                        backend_->compositeTile(which, tx, ty, scratchTileA_.data(), 1.0f, BlendMode::Normal, nullptr);
                    }
                }
            }
            backend_->endComposite(which);
            return;
        }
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
        const float layerOp = effectiveLayerOpacity(layer, true);
        if (layer.kind == ES_NODE_ADJUSTMENT || !layerVisible(layer) || layerOp <= 0.0f) {
            continue;
        }
        std::uint32_t tintRgb = 0u;
        float opacityMul = 1.0f;
        if (!shouldComposeLayer(layer.id, tintRgb, opacityMul)) {
            continue;
        }
        const float effOpacity = std::clamp(layerOp * opacityMul, 0.0f, 1.0f);
        if (effOpacity <= 0.0f) {
            continue;
        }
        const int baseIdx = findClipBaseIndex(i);
        const bool isClipped = (baseIdx >= 0);
        if (isClipped && !layerVisible(layers_[static_cast<std::size_t>(baseIdx)])) {
            continue;
        }
        const std::uint16_t baseLid = isClipped
            ? static_cast<std::uint16_t>(layers_[static_cast<std::size_t>(baseIdx)].id)
            : 0u;
        const BlendMode mode = toBlendMode(layer.blend_mode);
        const std::uint16_t lid = static_cast<std::uint16_t>(layer.id);
        for (std::uint16_t ty = 0; ty < tilesY_; ++ty) {
            for (std::uint16_t tx = 0; tx < tilesX_; ++tx) {
                const TileKey k = makeTileKey(lid, tx, ty);
                if (!layer.requiresRasterProjection() && tileStore_->state(k) == TileState::Empty) {
                    continue;
                }
                const std::uint8_t* clipBasePtr = nullptr;
                if (isClipped) {
                    const TileKey bk = makeTileKey(baseLid, tx, ty);
                    const auto& base = layers_[static_cast<std::size_t>(baseIdx)];
                    if (!base.requiresRasterProjection() && tileStore_->state(bk) == TileState::Empty) {
                        continue;
                    }
                    if (base.requiresRasterProjection()) {
                        projectRasterLayerTile(base, tx, ty, scratchTileB_.data());
                    } else {
                        tileStore_->read(bk, scratchTileB_.data());
                        applyLayerMask(bk, scratchTileB_.data());
                    }
                    clipBasePtr = scratchTileB_.data();
                }
                if (layer.requiresRasterProjection()) {
                    projectRasterLayerTile(layer, tx, ty, scratchTileA_.data());
                } else {
                    tileStore_->read(k, scratchTileA_.data());
                    applyLayerMask(k, scratchTileA_.data());
                    applyRelief(layer, tx, ty, scratchTileA_.data());
                }
                if (tintRgb != 0u) {
                    applyPremulTint(scratchTileA_.data(), kTileBytes, tintRgb);
                }
                backend_->compositeTile(which, tx, ty, scratchTileA_.data(), effOpacity, mode, clipBasePtr);
            }
        }
    }
    backend_->endComposite(which);
}

void Engine::composeActiveTileWithWet(int tx, int ty, const std::uint8_t* activePreviewTile,
                                      std::uint8_t* outTile) const {
    const std::uint16_t lid = static_cast<std::uint16_t>(activeLayerId_);
    const TileKey activeKey = makeTileKey(lid, static_cast<std::uint16_t>(tx), static_cast<std::uint16_t>(ty));
    if (activePreviewTile != nullptr) {
        std::memcpy(outTile, activePreviewTile, kTileBytes);
    } else if (tileStore_->state(activeKey) == TileState::Empty) {
        std::memset(outTile, 0, kTileBytes);
    } else {
        tileStore_->read(activeKey, outTile);
    }

    if (strokeWetDabs_.empty() || strokeLayerId_ != activeLayerId_ || strokeTargetMask_ ||
        strokeIsDirect_ || activePreviewTile != nullptr) {
        return;
    }

    const int cw = static_cast<int>(cfg_.canvas_w);
    const int ch = static_cast<int>(cfg_.canvas_h);
    const int ox = tx * static_cast<int>(kTileWidth);
    const int oy = ty * static_cast<int>(kTileHeight);
    const int tileW = std::min(static_cast<int>(kTileWidth), cw - ox);
    const int tileH = std::min(static_cast<int>(kTileHeight), ch - oy);
    if (tileW <= 0 || tileH <= 0) {
        return;
    }

    const int activeIdx = findLayerIndex(activeLayerId_);
    const bool alphaLock = activeIdx >= 0 && layers_[static_cast<std::size_t>(activeIdx)].alpha_lock;
    const StrokeStyle style = makeStrokeStyle(strokeBrush_, strokeParams_, strokeColor_, strokeOpacity_, alphaLock);
    const BrushParams colour = colourAmplitudes(strokeParams_);
    const bool jitterColour = (colour.hueJitter > 0.0f || colour.satJitter > 0.0f || colour.lightJitter > 0.0f) &&
                              !style.erase;
    const bool wrapX = (tileableMode_ == 1 || tileableMode_ == 2);
    const bool wrapY = (tileableMode_ == 1 || tileableMode_ == 3);

    std::vector<std::uint16_t> wet(kTilePixels, 0u);
    std::vector<std::uint8_t> wetRgb;
    if (jitterColour) {
        wetRgb.assign(kTilePixels * 3u, 0u);
    }
    bool anyWet = false;

    for (const Dab& dab : strokeWetDabs_) {
        if (dab.radius <= 0.0f || dab.flow <= 0.0f) {
            continue;
        }
        const float reach = dabBoundsRadius(dab);
        const int rawX0 = static_cast<int>(std::floor(dab.x - reach));
        const int rawY0 = static_cast<int>(std::floor(dab.y - reach));
        const int rawX1 = static_cast<int>(std::ceil(dab.x + reach));
        const int rawY1 = static_cast<int>(std::ceil(dab.y + reach));
        const int x0 = wrapX ? rawX0 : std::max(ox, rawX0);
        const int y0 = wrapY ? rawY0 : std::max(oy, rawY0);
        const int x1 = wrapX ? rawX1 : std::min(ox + tileW, rawX1);
        const int y1 = wrapY ? rawY1 : std::min(oy + tileH, rawY1);
        if (x0 >= x1 || y0 >= y1) {
            continue;
        }

        std::uint8_t dabR = 0, dabG = 0, dabB = 0;
        if (jitterColour) {
            const auto q = [](std::uint8_t b) noexcept {
                return static_cast<float>(static_cast<std::int8_t>(b)) / 127.0f;
            };
            const std::uint32_t shifted = StrokeBuilder::shiftColour(
                style.rgba, colour, q(dab.colourJitter[0]), q(dab.colourJitter[1]), q(dab.colourJitter[2]));
            dabR = static_cast<std::uint8_t>((shifted >> 16) & 0xFFu);
            dabG = static_cast<std::uint8_t>((shifted >> 8) & 0xFFu);
            dabB = static_cast<std::uint8_t>(shifted & 0xFFu);
        }

        const float clampedFlow = std::clamp(dab.flow, 0.0f, 1.0f);
        const pixel_math::DabFrame frame = pixel_math::makeDabFrame(dab);
        for (int y = y0; y < y1; ++y) {
            const int wy = wrapY ? (((y % ch) + ch) % ch) : y;
            if (wy < oy || wy >= oy + tileH) {
                continue;
            }
            const int ly = wy - oy;
            const float dy = static_cast<float>(y) + 0.5f - dab.y;
            for (int x = x0; x < x1; ++x) {
                const int wx = wrapX ? (((x % cw) + cw) % cw) : x;
                if (wx < ox || wx >= ox + tileW) {
                    continue;
                }
                const float dx = static_cast<float>(x) + 0.5f - dab.x;
                const float dist = pixel_math::dabDistance(frame, dx, dy);
                const float cov = pixel_math::dabCoverage(dist, frame.radius, style.hardness);
                if (cov <= 0.0f) {
                    continue;
                }
                const std::uint16_t cFlow = pixel_math::floatToU16(cov * clampedFlow);
                if (cFlow == 0u) {
                    continue;
                }
                const std::size_t pIdx = static_cast<std::size_t>(ly) * kTileWidth + static_cast<std::size_t>(wx - ox);
                std::uint16_t& w = wet[pIdx];
                const std::uint16_t invW = static_cast<std::uint16_t>(65535u - w);
                const std::uint16_t delta = pixel_math::mul65535(invW, cFlow);
                const std::uint16_t before = w;
                w = static_cast<std::uint16_t>(std::min<std::uint32_t>(65535u, static_cast<std::uint32_t>(w) + delta));
                if (w != 0u) {
                    anyWet = true;
                }
                if (jitterColour && w != before) {
                    std::uint8_t* rgb = wetRgb.data() + pIdx * 3u;
                    if (before == 0u) {
                        rgb[0] = dabR;
                        rgb[1] = dabG;
                        rgb[2] = dabB;
                    } else {
                        const float share = static_cast<float>(w - before) / static_cast<float>(w);
                        rgb[0] = static_cast<std::uint8_t>(std::lround(rgb[0] + (static_cast<float>(dabR) - rgb[0]) * share));
                        rgb[1] = static_cast<std::uint8_t>(std::lround(rgb[1] + (static_cast<float>(dabG) - rgb[1]) * share));
                        rgb[2] = static_cast<std::uint8_t>(std::lround(rgb[2] + (static_cast<float>(dabB) - rgb[2]) * share));
                    }
                }
            }
        }
    }

    if (!anyWet) {
        return;
    }

    const std::uint8_t* selMask = nullptr;
    SelectionTileKind selKind = SelectionTileKind::Full;
    if (strokeSelActive_ && strokeSelCache_) {
        selKind = strokeSelCache_->get(tx, ty, selMask);
        if (selKind == SelectionTileKind::Empty) {
            return;
        }
    }

    const std::uint8_t baseR = static_cast<std::uint8_t>((style.rgba >> 16) & 0xFFu);
    const std::uint8_t baseG = static_cast<std::uint8_t>((style.rgba >> 8) & 0xFFu);
    const std::uint8_t baseB = static_cast<std::uint8_t>(style.rgba & 0xFFu);
    const std::uint8_t opByte = pixel_math::floatToByte(style.opacity);

    for (int ly = 0; ly < tileH; ++ly) {
        for (int lx = 0; lx < tileW; ++lx) {
            const std::size_t pIdx = static_cast<std::size_t>(ly) * kTileWidth + static_cast<std::size_t>(lx);
            std::uint16_t w = wet[pIdx];
            if (w == 0u) {
                continue;
            }
            if (selKind == SelectionTileKind::Partial && selMask != nullptr) {
                const std::uint8_t cov = selMask[pIdx];
                if (cov == 0u) {
                    continue;
                }
                if (cov < 255u) {
                    w = static_cast<std::uint16_t>((static_cast<std::uint32_t>(w) * cov + 127u) / 255u);
                    if (w == 0u) {
                        continue;
                    }
                }
            }
            std::uint8_t* dst = outTile + pIdx * 4u;
            const std::uint8_t sr0 = jitterColour ? wetRgb[pIdx * 3u + 0u] : baseR;
            const std::uint8_t sg0 = jitterColour ? wetRgb[pIdx * 3u + 1u] : baseG;
            const std::uint8_t sb0 = jitterColour ? wetRgb[pIdx * 3u + 2u] : baseB;
            if (!style.erase && (style.pigment || style.spectral)) {
                const float t = (static_cast<float>(w) / 65535.0f) * std::clamp(style.opacity, 0.0f, 1.0f);
                if (t > 0.0f) {
                    (style.spectral ? pixel_math::blendSpectral : pixel_math::blendPigment)(dst, sr0, sg0, sb0, t,
                                                                                           style.alphaLock);
                }
                continue;
            }
            const std::uint8_t wetByte = pixel_math::wetToByte(w);
            const std::uint8_t a = pixel_math::mul255(wetByte, opByte);
            if (a == 0u) {
                continue;
            }
            if (style.erase) {
                if (!style.alphaLock) {
                    std::uint8_t removed = a;
                    if (style.grainLift) {
                        static const auto paper = pixel_math::buildPaperGrainTexture();
                        const auto g = paper[static_cast<std::size_t>((oy + ly) & 255) * 256u +
                                             static_cast<std::size_t>((ox + lx) & 255)];
                        removed = pixel_math::floatToByte(pixel_math::grainLift(
                            static_cast<float>(g) / 255.0f, static_cast<float>(a) / 255.0f));
                    }
                    pixel_math::blendErase(dst, removed);
                }
                continue;
            }
            const std::uint8_t sr = pixel_math::mul255(sr0, a);
            const std::uint8_t sg = pixel_math::mul255(sg0, a);
            const std::uint8_t sb = pixel_math::mul255(sb0, a);
            if (style.alphaLock) {
                pixel_math::blendSourceOverAlphaLock(dst, sr, sg, sb, a);
            } else {
                pixel_math::blendSourceOver(dst, sr, sg, sb, a);
            }
        }
    }
}

bool Engine::strokePreviewIsApproximate() const noexcept {
    const BrushParams& p = strokeParams_;
    return strokeBrush_ == ES_BRUSH_CLONE || p.mixRatio > 0.0f || !strokeWetMap_.empty() || p.grainStrength > 0.0f || p.bitmapTipId >= 0 ||
           p.contourNoise > 0.0f || (p.dualTipShape >= 0 && p.dualTipStrength > 0.0f);
}

bool Engine::readStrokeTileNow(int tx, int ty, std::uint8_t* out) {
    // Une relecture encore en file rendrait le magasin (et l'ordre des tickets) incertain : beginStroke l'a vidée.
    if (!strokeActive_ || (!strokeIsDirect_ && !strokeReadsTexture_) || strokeLayerId_ != activeLayerId_ ||
        strokeTargetMask_ || maskSurfaceLive_ || !readbackQueue_.empty()) {
        return false;
    }
    const ReadbackTicket ticket = backend_->requestReadback(tx, ty);
    backend_->flushReadbacks();
    return backend_->pollReadback(ticket, out);
}

// Compose toute la tuile affichée, papier opaque compris, avec le calque actif du magasin et le trait en cours.
void Engine::composeFinalTileFromStore(int tx, int ty, int activeIdx, const std::uint8_t* activePreviewTile) {
    groupLayerScratch_.resize(kTileBytes);
    groupClipScratch_.resize(kTileBytes);
    const bool projected = activeIdx >= 0 && layers_[static_cast<std::size_t>(activeIdx)].requiresRasterProjection();
    std::vector<std::uint8_t> active(projected ? 0u : kTileBytes);
    if (!projected && (activePreviewTile != nullptr || !readStrokeTileNow(tx, ty, active.data()))) {
        composeActiveTileWithWet(tx, ty, activePreviewTile, active.data());
    }
    composeTileRowsWithScratch(tx, ty, 0, static_cast<int>(kTileHeight), groupLayerScratch_.data(), true,
                               scratchTileA_, scratchTileB_, 0, -1, activeIdx, projected ? nullptr : active.data(), true);
    backend_->finalTileBegin(tx, ty);
    backend_->finalTileApply(groupLayerScratch_.data(), 1.0f, BlendMode::Normal, nullptr);
    backend_->finalTileEnd();
}

void Engine::updateFinalTile(int tx, int ty, const std::uint8_t* activePreviewTile) {
    if (!backendReady() || !tileStore_ || !finalMode_) {
        return;
    }
    if (tx < 0 || ty < 0 || tx >= static_cast<int>(tilesX_) || ty >= static_cast<int>(tilesY_)) {
        return;
    }
    const int activeIdx = findLayerIndex(activeLayerId_);
    if (activeIdx < 0) {
        return;
    }
    if (layers_[static_cast<std::size_t>(activeIdx)].requiresRasterProjection() || hasVisibleAdjustAbove(activeIdx)) {
        composeFinalTileFromStore(tx, ty, activeIdx, activePreviewTile);
        return;
    }
    if (hasGroups()) {
        groupLayerScratch_.resize(kTileBytes);
        groupClipScratch_.resize(kTileBytes);
        const bool exact = groupedFinal_ && backend_->finalTileBeginGrouped(tx, ty, true);
        groupedFinalFallback_ = groupedFinal_ && !exact;
        if (groupedFinalFallback_) {
            // Le rendu final historique ne conserve pas tous les masques imbriqués.
            composeFinalTileFromStore(tx, ty, activeIdx, activePreviewTile);
            return;
        }
        if (!exact) {
            backend_->finalTileBegin(tx, ty);
            applyActiveReliefOverlay(tx, ty, activeIdx);
        }
        ComposeJob job{tx, ty, 0, kTileBytes, exact ? 0 : activeIdx + 1, static_cast<int>(layers_.size()), true,
                       groupLayerScratch_.data(), groupClipScratch_.data(), false, true, -1, nullptr};
        applyGroupedFinalTile(job, 0, job.hi, activeIdx, 1.0f, activePreviewTile, exact);
        backend_->finalTileEnd();
        return;
    }
    backend_->finalTileBegin(tx, ty);
    applyActiveReliefOverlay(tx, ty, activeIdx);
    for (int i = activeIdx + 1; i < static_cast<int>(layers_.size()); ++i) {
        const LayerState& layer = layers_[static_cast<std::size_t>(i)];
        const float layerOp = effectiveLayerOpacity(layer, true);
        if (!layerVisible(layer) || layerOp <= 0.0f) {
            continue;
        }
        std::uint32_t tintRgb = 0u;
        float animationOpacity = 1.0f;
        if (!shouldComposeLayer(layer.id, tintRgb, animationOpacity)) continue;
        const std::uint16_t lid = static_cast<std::uint16_t>(layer.id);
        const TileKey k = makeTileKey(lid, static_cast<std::uint16_t>(tx), static_cast<std::uint16_t>(ty));
        if (!layer.requiresRasterProjection() && tileStore_->state(k) == TileState::Empty) {
            continue;
        }
        const std::uint8_t* clipBasePtr = nullptr;
        const int baseIdx = findClipBaseIndex(i);
        if (baseIdx >= 0) {
            const LayerState& baseLayer = layers_[static_cast<std::size_t>(baseIdx)];
            if (!layerVisible(baseLayer)) {
                continue;
            }
            const TileKey baseKey = makeTileKey(static_cast<std::uint16_t>(baseLayer.id),
                                                static_cast<std::uint16_t>(tx), static_cast<std::uint16_t>(ty));
            if (baseIdx == activeIdx && activePreviewTile != nullptr) {
                if (!hasActiveMask(baseLayer)) {
                    clipBasePtr = activePreviewTile;
                } else {
                    std::memcpy(scratchTileB_.data(), activePreviewTile, kTileBytes);
                    applyLayerMask(baseKey, scratchTileB_.data());
                    clipBasePtr = scratchTileB_.data();
                }
            } else {
                if (!baseLayer.requiresRasterProjection() && tileStore_->state(baseKey) == TileState::Empty) {
                    continue;
                }
                if (baseLayer.requiresRasterProjection()) {
                    projectRasterLayerTile(baseLayer, tx, ty, scratchTileB_.data());
                } else {
                    tileStore_->read(baseKey, scratchTileB_.data());
                    applyLayerMask(baseKey, scratchTileB_.data());
                }
                clipBasePtr = scratchTileB_.data();
            }
        }
        if (layer.requiresRasterProjection()) {
            projectRasterLayerTile(layer, tx, ty, scratchTileA_.data());
        } else {
            tileStore_->read(k, scratchTileA_.data());
            applyLayerMask(k, scratchTileA_.data());
            applyRelief(layer, tx, ty, scratchTileA_.data());
        }
        if (tintRgb != 0u) applyPremulTint(scratchTileA_.data(), kTileBytes, tintRgb);
        backend_->finalTileApply(scratchTileA_.data(), layerOp * animationOpacity,
                                 toBlendMode(layer.blend_mode), clipBasePtr);
    }
    backend_->finalTileEnd();
}

void Engine::updateFinalTilesForRect(const CanvasRect& r) {
    if (!finalMode_ || !backendReady()) {
        return;
    }
    const CanvasRect clipped = clipToCanvas(r);
    if (clipped.empty()) {
        return;
    }
    const int tx0 = clipped.x0 / static_cast<int>(kTileWidth);
    const int ty0 = clipped.y0 / static_cast<int>(kTileHeight);
    const int tx1 = (clipped.x1 - 1) / static_cast<int>(kTileWidth);
    const int ty1 = (clipped.y1 - 1) / static_cast<int>(kTileHeight);
    for (int ty = ty0; ty <= ty1; ++ty) {
        for (int tx = tx0; tx <= tx1; ++tx) {
            updateFinalTile(tx, ty);
        }
    }
}

void Engine::syncBackendLayersAndComposites() {
    if (!backendReady() || !tileStore_) {
        return;
    }
    if (!gpuDirtyKeys_.empty()) {
        flushAndCollectReadbacks();   // le rendu final et les composites se reconstruisent depuis le magasin
    }
    const int activeIdx = findLayerIndex(activeLayerId_);
    groupedFinal_ = needsGroupedFinal(activeIdx, true);
    groupedFinalFallback_ = false;
    finalMode_ = groupedFinal_ || needsFinalMode(activeIdx, true);
    if (groupedFinal_) backend_->setMaxGroupDepth(static_cast<int>(limits_.max_group_depth));
    const auto* active = activeIdx >= 0 ? &layers_[static_cast<std::size_t>(activeIdx)] : nullptr;
    backend_->setActiveOpacity(
        active != nullptr && layerVisible(*active) ? effectiveLayerOpacity(*active, true) * ancestorOpacity(activeIdx, true) : 0.0f);
    backend_->setActiveBlendMode(active != nullptr ? toBlendMode(active->blend_mode) : BlendMode::Normal);
    syncActiveClipBase();
    rebuildComposite(RenderBackend::Composite::Below);
    backend_->setFinalMode(finalMode_);
    if (finalMode_) {
        updateFinalTilesForRect(CanvasRect{0, 0, static_cast<int>(cfg_.canvas_w), static_cast<int>(cfg_.canvas_h)});
    } else {
        rebuildComposite(RenderBackend::Composite::Above);
    }
    finalDirtyRect_ = CanvasRect{};
}

void Engine::restoreActiveTilesInRect(const CanvasRect& r) {
    if (!backendReady() || !tileStore_) {
        return;
    }
    const CanvasRect clipped = clipToCanvas(r);
    if (clipped.empty()) {
        return;
    }
    const int tx0 = clipped.x0 / static_cast<int>(kTileWidth);
    const int ty0 = clipped.y0 / static_cast<int>(kTileHeight);
    const int tx1 = (clipped.x1 - 1) / static_cast<int>(kTileWidth);
    const int ty1 = (clipped.y1 - 1) / static_cast<int>(kTileHeight);
    const std::uint16_t lid = static_cast<std::uint16_t>(strokeLayerId_);
    for (int ty = ty0; ty <= ty1; ++ty) {
        for (int tx = tx0; tx <= tx1; ++tx) {
            const TileKey k = makeTileKey(lid, static_cast<std::uint16_t>(tx), static_cast<std::uint16_t>(ty));
            if (tileStore_->state(k) == TileState::Empty) {
                backend_->uploadActiveTile(tx, ty, nullptr);
            } else {
                tileStore_->read(k, scratchTileA_.data());
                backend_->uploadActiveTile(tx, ty, scratchTileA_.data());
            }
        }
    }
}

int Engine::symmetryBranchCount(const SymmetryOptions& sym) noexcept {
    switch (sym.mode) {
    case ES_SYM_VERTICAL:
    case ES_SYM_HORIZONTAL:
        return 2;
    case ES_SYM_BOTH:
        return 4;
    case ES_SYM_RADIAL:
        return std::clamp(sym.radialCount, 2, 16);
    default:
        return 1;
    }
}

Dab Engine::transformDabForBranch(const Dab& d, const SymmetryOptions& sym, int branch) noexcept {
    if (branch == 0 || sym.mode == ES_SYM_NONE) {
        return d;
    }
    constexpr float kPi = 3.14159265358979323846f;
    constexpr float kTwoPi = 6.28318530717958647692f;
    Dab out = d;
    switch (sym.mode) {
    case ES_SYM_VERTICAL:
        out.x = 2.0f * sym.cx - d.x;
        out.angle = kPi - d.angle;
        break;
    case ES_SYM_HORIZONTAL:
        out.y = 2.0f * sym.cy - d.y;
        out.angle = -d.angle;
        break;
    case ES_SYM_BOTH:
        if (branch == 1) {
            out.x = 2.0f * sym.cx - d.x;
            out.angle = kPi - d.angle;
        } else if (branch == 2) {
            out.y = 2.0f * sym.cy - d.y;
            out.angle = -d.angle;
        } else {
            out.x = 2.0f * sym.cx - d.x;
            out.y = 2.0f * sym.cy - d.y;
            out.angle = d.angle + kPi;
        }
        break;
    case ES_SYM_RADIAL: {
        const int n = std::clamp(sym.radialCount, 2, 16);
        const float theta = kTwoPi * static_cast<float>(branch) / static_cast<float>(n);
        const float c = std::cos(theta);
        const float s = std::sin(theta);
        const float dx = d.x - sym.cx;
        const float dy = d.y - sym.cy;
        out.x = sym.cx + dx * c - dy * s;
        out.y = sym.cy + dx * s + dy * c;
        out.angle = d.angle + theta;
        break;
    }
    default:
        break;
    }
    if (sym.organic > 0.0f) {
        const float jitter = 0.35f * sym.organic;
        const BranchVariation v = OrganicSymmetry::branchVariation(branch, sym.seed, jitter, jitter, 0.0f);
        out.radius = std::max(std::min(out.radius, 0.75f), out.radius * v.widthMult);
        out.flow = std::clamp(out.flow * v.pressureMult, 0.0f, 1.0f);
    }
    return out;
}

Engine::SymmetryOptions Engine::symmetryOf(const StrokeBeginPayload& stroke) noexcept {
    SymmetryOptions sym;
    sym.mode = static_cast<int>(stroke.symmetryMode);
    sym.cx = stroke.symmetryCx;
    sym.cy = stroke.symmetryCy;
    sym.radialCount = stroke.symmetryRadialCount;
    sym.organic = stroke.symmetryOrganic;
    sym.seed = stroke.seed;
    return sym;
}

void Engine::expandSymmetryDabs(const std::vector<Dab>& in, const SymmetryOptions& sym,
                                std::vector<Dab>& out) {
    out.clear();
    if (in.empty()) {
        return;
    }
    const int branches = symmetryBranchCount(sym);
    if (branches <= 1) {
        out = in;
        return;
    }
    out.reserve(in.size() * static_cast<std::size_t>(branches));
    for (const Dab& d : in) {
        for (int b = 0; b < branches; ++b) {
            out.push_back(transformDabForBranch(d, sym, b));
        }
    }
}

void Engine::collectTouchedTiles(const std::vector<Dab>& dabs,
                                 std::uint32_t canvasW,
                                 std::uint32_t canvasH,
                                 std::vector<std::uint32_t>& touched,
                                 int tileableMode) {
    touched.clear();
    if (dabs.empty() || canvasW == 0 || canvasH == 0) {
        return;
    }
    touched.reserve(64);
    const int cw = static_cast<int>(canvasW);
    const int ch = static_cast<int>(canvasH);
    const int tilesX = (cw + static_cast<int>(kTileWidth) - 1) / static_cast<int>(kTileWidth);
    const int tilesY = (ch + static_cast<int>(kTileHeight) - 1) / static_cast<int>(kTileHeight);
    const bool wrapX = (tileableMode == 1 || tileableMode == 2);
    const bool wrapY = (tileableMode == 1 || tileableMode == 3);
    auto axisTileRanges = [](int raw0, int raw1, int size, int tileSize, int tileCount, bool wrap,
                             int outRanges[2][2], int& numRanges) {
        numRanges = 0;
        if (raw1 <= raw0) {
            return;
        }
        if (wrap) {
            if (raw1 - raw0 >= size) {
                outRanges[0][0] = 0;
                outRanges[0][1] = tileCount - 1;
                numRanges = 1;
                return;
            }
            const int w0 = ((raw0 % size) + size) % size;
            const int w1 = ((raw1 - 1) % size + size) % size;
            const int t0 = w0 / tileSize;
            const int t1 = w1 / tileSize;
            if (w0 <= w1) {
                outRanges[0][0] = t0;
                outRanges[0][1] = t1;
                numRanges = 1;
            } else {
                outRanges[0][0] = 0;
                outRanges[0][1] = t1;
                outRanges[1][0] = t0;
                outRanges[1][1] = tileCount - 1;
                numRanges = 2;
            }
            return;
        }
        const int x0 = std::clamp(raw0, 0, size);
        const int x1 = std::clamp(raw1, 0, size);
        if (x1 <= x0) {
            return;
        }
        outRanges[0][0] = x0 / tileSize;
        outRanges[0][1] = (x1 - 1) / tileSize;
        numRanges = 1;
    };
    for (const Dab& d : dabs) {
        const float r = std::max(1.0f, dabBoundsRadius(d)) + 2.0f;
        const int rawX0 = static_cast<int>(std::floor(d.x - r));
        const int rawY0 = static_cast<int>(std::floor(d.y - r));
        const int rawX1 = static_cast<int>(std::ceil(d.x + r));
        const int rawY1 = static_cast<int>(std::ceil(d.y + r));
        int xRanges[2][2]{};
        int yRanges[2][2]{};
        int nx = 0, ny = 0;
        axisTileRanges(rawX0, rawX1, cw, static_cast<int>(kTileWidth), tilesX, wrapX, xRanges, nx);
        axisTileRanges(rawY0, rawY1, ch, static_cast<int>(kTileHeight), tilesY, wrapY, yRanges, ny);
        for (int ry = 0; ry < ny; ++ry) {
            for (int ty = yRanges[ry][0]; ty <= yRanges[ry][1]; ++ty) {
                for (int rx = 0; rx < nx; ++rx) {
                    for (int tx = xRanges[rx][0]; tx <= xRanges[rx][1]; ++tx) {
                        touched.push_back((static_cast<std::uint32_t>(ty) << 16) | static_cast<std::uint32_t>(tx));
                    }
                }
            }
        }
    }
    std::sort(touched.begin(), touched.end());
    touched.erase(std::unique(touched.begin(), touched.end()), touched.end());
}

std::vector<std::uint32_t> Engine::collectTouchedTiles(const std::vector<Dab>& dabs,
                                                        std::uint32_t canvasW,
                                                        std::uint32_t canvasH,
                                                        int tileableMode) {
    std::vector<std::uint32_t> touched;
    collectTouchedTiles(dabs, canvasW, canvasH, touched, tileableMode);
    return touched;
}

int Engine::applyLayerOp(const LayerOpPayload& op, bool updateBackend) {
    // Calque actif changé, supprimé ou masque retiré : la cible d'édition revient aux pixels.
    struct Refresh {
        Engine* e;
        ~Refresh() { e->refreshEditTarget(); }
    } refresh{this};
    switch (op.op) {
    case LayerOpKind::Add:
    case LayerOpKind::AddRasterLink:
    case LayerOpKind::AddSheetRasterLink: {
        const bool linked = op.op == LayerOpKind::AddRasterLink;
        if (linked) {
            const int sourceIndex = findLayerIndex(op.parentId);
            if (sourceIndex < 0) return ES_ERR_ARGUMENT;
            const auto& source = layers_[static_cast<std::size_t>(sourceIndex)];
            if (source.kind != kNodeLayer || source.linked_raster_id != 0 || source.linked_sheet_layer != 0 ||
                source.has_text || source.has_adjust || source.has_vector) return ES_ERR_ARGUMENT;
        }
        const int rootCount = static_cast<int>(childIndices(0).size());
        if (op.index < 0 || op.index > rootCount) {
            return ES_ERR_ARGUMENT;
        }
        if (op.layerId == 0 || op.layerId > 0xFFFFu || findLayerIndex(op.layerId) >= 0) {
            return ES_ERR_ARGUMENT;
        }
        LayerState ls;
        ls.id = op.layerId;
        ls.linked_raster_id = linked ? op.parentId : 0u;
        if (op.op == LayerOpKind::AddSheetRasterLink) {
            if (!validLinkedSheetId(op.name) || op.parentId == 0 || op.parentId > 0xFFFFu) return ES_ERR_ARGUMENT;
            ls.linked_sheet_id = op.name;
            ls.linked_sheet_layer = op.parentId;
        }
        ls.order = op.index;
        ls.opacity = 1.0f;
        ls.blend_mode = ES_BLEND_NORMAL;
        ls.visible = true;
        ls.alpha_lock = false;
        ls.clip = false;
        layers_.insert(layers_.begin() + flatPositionForChild(0, op.index), ls);
        renumberLayers();
        nextLayerId_ = std::max(nextLayerId_, op.layerId + 1u);
        if (op.op != LayerOpKind::Add) {
            // Annulable : sinon annuler la création de la source laisserait un lien sans calque.
            UndoEntry entry;
            entry.layerChange = LayerChange::Remove;
            entry.layerState.id = op.layerId;
            undoStack_.push_back(std::move(entry));
            redoStack_.clear();
            enforceUndoLimits();
        }
        if (updateBackend && backendReady()) {
            syncBackendLayersAndComposites();
        }
        return ES_OK;
    }
    case LayerOpKind::Remove: {
        if (pixelLayerCount() <= 1) {
            return ES_ERR_STATE;
        }
        const int idx = findLayerIndex(op.layerId);
        if (idx < 0 || layers_[static_cast<std::size_t>(idx)].isGroup()) {
            return ES_ERR_ARGUMENT;
        }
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
        eraseNodeMaskTiles(op.layerId, nullptr);
        for (std::uint16_t ty = 0; ty < tilesY_; ++ty) {
            for (std::uint16_t tx = 0; tx < tilesX_; ++tx) {
                const TileKey k = makeTileKey(lid, tx, ty) | kLayerHeightPlane;
                if (tileStore_->state(k) != TileState::Empty) {
                    storeTile(k, nullptr);
                    dirtyKeys_.insert(k);
                }
            }
        }
        purgeLayerHistory(op.layerId);

        layers_.erase(layers_.begin() + idx);
        renumberLayers();

        if (removingActive) {
            clearLiquifySession();
            const int newActiveIdx = findPixelLayerFrom(std::min(idx, static_cast<int>(layers_.size()) - 1));
            activeLayerId_ = layers_[static_cast<std::size_t>(newActiveIdx)].id;
            if (updateBackend && backendReady()) {
                uploadActiveLayerToBackend(true);
                syncBackendLayersAndComposites();
            }
        } else if (updateBackend && backendReady()) {
            syncBackendLayersAndComposites();
        }
        return ES_OK;
    }
    case LayerOpKind::SetActive: {
        const int idx = findLayerIndex(op.layerId);
        if (idx < 0 || layers_[static_cast<std::size_t>(idx)].isGroup()) {
            return ES_ERR_ARGUMENT;
        }
        if (activeLayerId_ != op.layerId) {
            clearLiquifySession();
            activeLayerId_ = op.layerId;
            if (updateBackend && backendReady()) {
                uploadActiveLayerToBackend(true);
                syncBackendLayersAndComposites();
            }
        }
        return ES_OK;
    }
    case LayerOpKind::RecolorFlat:
        return applyFlatRecolor(op, updateBackend);
    case LayerOpKind::SetRelief: {
        const int idx = findLayerIndex(op.layerId);
        if (idx < 0) return ES_ERR_ARGUMENT;
        LayerState& layer = layers_[static_cast<std::size_t>(idx)];
        if (op.maskFlag && layer.kind != kNodeLayer) return ES_ERR_ARGUMENT;
        layer.relief = op.maskFlag;
        if (updateBackend && backendReady()) syncBackendLayersAndComposites();
        return ES_OK;
    }
    case LayerOpKind::DetachSheetRasterLink:
        return applySheetRasterDetach(op, updateBackend);
    case LayerOpKind::DetachRasterLink: {
        const int index = findLayerIndex(op.layerId);
        if (index < 0 || !tileStore_) return ES_ERR_ARGUMENT;
        auto& layer = layers_[static_cast<std::size_t>(index)];
        if (layer.linked_raster_id == 0) return ES_ERR_ARGUMENT;
        const auto sourceId = static_cast<std::uint16_t>(layer.linked_raster_id);
        const int sourceIndex = findLayerIndex(sourceId);
        if (sourceIndex < 0) return ES_ERR_ARGUMENT;
        const auto& original = layers_[static_cast<std::size_t>(sourceIndex)];
        const bool bakeSource = original.has_raster_affine || hasActiveMask(original);
        for (std::uint16_t ty = 0; ty < tilesY_; ++ty) {
            for (std::uint16_t tx = 0; tx < tilesX_; ++tx) {
                const auto source = makeTileKey(sourceId, tx, ty);
                const auto destination = makeTileKey(static_cast<std::uint16_t>(layer.id), tx, ty);
                if (bakeSource) {
                    if (original.has_raster_affine) {
                        projectRasterLayerTile(original, tx, ty, scratchTileA_.data());
                    } else {
                        if (!tileStore_->read(source, scratchTileA_.data())) return ES_ERR_IO;
                        applyLayerMask(source, scratchTileA_.data());
                    }
                    tileStore_->write(destination, scratchTileA_.data());
                } else {
                    if (tileStore_->state(source) == TileState::Empty &&
                        tileStore_->state(destination) == TileState::Empty) continue;
                    if (!tileStore_->shareSnapshot(source, destination)) return ES_ERR_IO;
                }
                dirtyKeys_.insert(destination);
            }
        }
        layer.linked_raster_id = 0;
        if (updateBackend && backendReady()) {
            if (layer.id == activeLayerId_) uploadActiveLayerToBackend(true);
            syncBackendLayersAndComposites();
        }
        return ES_OK;
    }
    case LayerOpKind::SetRasterAffine: {
        const int index = findLayerIndex(op.layerId);
        if (index < 0) return ES_ERR_ARGUMENT;
        auto& layer = layers_[static_cast<std::size_t>(index)];
        if (layer.kind != kNodeLayer || layer.has_text || layer.has_adjust || layer.has_vector ||
            !isUsableAffine(affineFromFloats(op.rasterAffine.data()))) {
            return ES_ERR_ARGUMENT;
        }
        layer.raster_affine = op.rasterAffine;
        layer.has_raster_affine = !affineFromFloats(op.rasterAffine.data()).isIdentity();
        if (updateBackend && backendReady()) syncBackendLayersAndComposites();
        return ES_OK;
    }
    case LayerOpKind::SetVisibility:
        for (auto& layer : layers_) {
            const auto saved = op.visibility.find(layer.id);
            if (saved != op.visibility.end()) {
                layer.visible = saved->second;
            }
        }
        if (updateBackend && backendReady()) {
            syncBackendLayersAndComposites();
        }
        return ES_OK;
    case LayerOpKind::SetProps: {
        const int idx = findLayerIndex(op.layerId);
        if (idx < 0) {
            return ES_ERR_ARGUMENT;
        }
        if (!std::isfinite(op.opacity) || op.opacity < 0.0f || op.opacity > 1.0f) {
            return ES_ERR_ARGUMENT;
        }
        LayerState& ls = layers_[static_cast<std::size_t>(idx)];
        if (!isValidNodeBlendMode(ls, op.blendMode)) {
            return ES_ERR_ARGUMENT;
        }
        ls.opacity = op.opacity;
        ls.blend_mode = op.blendMode;
        ls.visible = op.visible;
        ls.alpha_lock = !ls.isGroup() && op.alphaLock;
        ls.clip = !ls.isGroup() && op.clip;

        if (updateBackend && backendReady()) {
            syncBackendLayersAndComposites();
        }
        return ES_OK;
    }
    case LayerOpKind::Move: {
        // index = rang parmi les frères (sans groupe : l'indice plat, comme avant).
        const int oldIdx = findLayerIndex(op.layerId);
        if (oldIdx < 0 || op.index < 0) {
            return ES_ERR_ARGUMENT;
        }
        const std::uint32_t parent = layers_[static_cast<std::size_t>(oldIdx)].parent_id;
        if (op.index >= static_cast<std::int32_t>(childIndices(parent).size())) {
            return ES_ERR_ARGUMENT;
        }
        moveSubtree(oldIdx, parent, op.index);
        if (updateBackend && backendReady()) {
            syncBackendLayersAndComposites();
        }
        return ES_OK;
    }
    case LayerOpKind::SetMask:
        return executeLayerMask(op.layerId, op.mask, updateBackend);
    case LayerOpKind::SetName: {
        const int idx = findLayerIndex(op.layerId);
        if (idx < 0) {
            return ES_ERR_ARGUMENT;
        }
        layers_[static_cast<std::size_t>(idx)].name = op.name;
        return ES_OK;
    }
    case LayerOpKind::GroupAdd:
    case LayerOpKind::Reparent:
    case LayerOpKind::Ungroup:
    case LayerOpKind::GroupRemove:
    case LayerOpKind::GroupFlatten:
    case LayerOpKind::GroupWrap:
        return applyGroupOp(op, updateBackend);
    case LayerOpKind::MaskAdd:
    case LayerOpKind::MaskRemove:
    case LayerOpKind::MaskInvert:
    case LayerOpKind::MaskEnable:
        return applyMaskOp(op, updateBackend);
    case LayerOpKind::Duplicate:
        return executeDuplicate(op, updateBackend);
    case LayerOpKind::ShadePass:
        return applyShadePass(op, updateBackend);
    }
    return ES_ERR_ARGUMENT;
}

int Engine::addLayer(int index) {
    if (!docOpen_) {
        return ES_ERR_STATE;
    }
    if (strokeActive_ || transform_.active || !deferredReplay_.empty()) {
        return ES_ERR_STATE;
    }
    if (index < 0 || index > static_cast<int>(childIndices(0).size())) {
        return ES_ERR_ARGUMENT;
    }
    if (pixelLayerCount() >= static_cast<int>(limits_.max_layers)) {
        return ES_ERR_LIMIT;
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

int Engine::linkedRasterSource(int id) const {
    if (!docOpen_) return ES_ERR_STATE;
    const int index = id > 0 ? findLayerIndex(static_cast<std::uint32_t>(id)) : -1;
    return index < 0 ? ES_ERR_ARGUMENT :
        static_cast<int>(layers_[static_cast<std::size_t>(index)].linked_raster_id);
}

int Engine::addLinkedRasterLayer(int sourceId, int index) {
    if (!docOpen_ || strokeActive_ || transform_.active || !deferredReplay_.empty()) return ES_ERR_STATE;
    const int sourceIndex = sourceId > 0 ? findLayerIndex(static_cast<std::uint32_t>(sourceId)) : -1;
    if (sourceIndex < 0 || index < 0 || index > static_cast<int>(childIndices(0).size())) {
        return ES_ERR_ARGUMENT;
    }
    const auto& source = layers_[static_cast<std::size_t>(sourceIndex)];
    if (source.kind != kNodeLayer || source.has_text || source.has_adjust || source.has_vector || source.linked_sheet_layer != 0) {
        return ES_ERR_ARGUMENT;
    }
    if (pixelLayerCount() >= static_cast<int>(limits_.max_layers)) return ES_ERR_LIMIT;
    if (nextLayerId_ > 0xFFFFu) return ES_ERR_MEMORY;
    flushAndCollectReadbacks();

    LayerOpPayload op{};
    op.op = LayerOpKind::AddRasterLink;
    op.layerId = nextLayerId_;
    op.parentId = source.linked_raster_id != 0 ? source.linked_raster_id : source.id;
    op.index = index;
    std::uint64_t seq = 0;
    const int journalResult = appendJournal(RecordType::LAYER_OP, encodeLayerOp(op), &seq);
    if (journalResult != ES_OK) return journalResult;
    const int rc = applyLayerOp(op, true);
    if (rc != ES_OK) return rc;
    lastCompletedSeq_ = seq;
    return static_cast<int>(op.layerId);
}

int Engine::detachLinkedRasterLayer(int id) {
    if (!docOpen_ || strokeActive_ || transform_.active || !deferredReplay_.empty()) return ES_ERR_STATE;
    const int index = id > 0 ? findLayerIndex(static_cast<std::uint32_t>(id)) : -1;
    if (index >= 0 && layers_[index].linked_sheet_layer != 0) {
        return detachSheetRasterLink(static_cast<std::uint32_t>(id));
    }
    const int source = linkedRasterSource(id);
    if (source <= 0) return ES_ERR_ARGUMENT;
    const int sourceIndex = findLayerIndex(static_cast<std::uint32_t>(source));
    if (sourceIndex < 0) return ES_ERR_ARGUMENT;

    flushAndCollectReadbacks();
    LayerOpPayload op{};
    op.op = LayerOpKind::DetachRasterLink;
    op.layerId = static_cast<std::uint32_t>(id);
    std::uint64_t seq = 0;
    const int journalResult = appendJournal(RecordType::LAYER_OP, encodeLayerOp(op), &seq);
    if (journalResult != ES_OK) return journalResult;
    const int rc = applyLayerOp(op, true);
    if (rc == ES_OK) lastCompletedSeq_ = seq;
    return rc;
}

int Engine::removeLayer(int id) {
    if (!docOpen_) {
        return ES_ERR_STATE;
    }
    if (strokeActive_ || transform_.active || !deferredReplay_.empty()) {
        return ES_ERR_STATE;
    }
    if (id <= 0) {
        return ES_ERR_ARGUMENT;
    }
    if (findLayerIndex(static_cast<std::uint32_t>(id)) < 0 || isGroupNode(id)) {
        return ES_ERR_ARGUMENT;
    }
    if (pixelLayerCount() <= 1) {
        return ES_ERR_STATE;
    }

    if (std::any_of(layers_.begin(), layers_.end(), [id](const LayerState& layer) {
            return layer.linked_raster_id == static_cast<std::uint32_t>(id);
        })) {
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

int Engine::setLayerOpacityPreview(std::uint32_t layerId, float opacity) {
    if (!docOpen_ || strokeActive_ || !deferredReplay_.empty()) {
        return ES_ERR_STATE;
    }
    if (!std::isfinite(opacity) || opacity > 1.0f) {
        return ES_ERR_ARGUMENT;
    }
    if (opacity < 0.0f) {
        if (opacityPreviewLayerId_ == 0u) {
            return ES_OK;
        }
        opacityPreviewLayerId_ = 0u;
        opacityPreviewValue_ = -1.0f;
        if (backendReady()) {
            syncBackendLayersAndComposites();
        }
        return ES_OK;
    }
    if (layerId == 0u) {
        return ES_ERR_ARGUMENT;
    }
    const int idx = findLayerIndex(layerId);
    if (idx < 0) {
        return ES_ERR_ARGUMENT;
    }
    opacityPreviewLayerId_ = layerId;
    opacityPreviewValue_ = opacity;
    if (backendReady()) {
        if (layerId == activeLayerId_ && !finalMode_ && !hasGroups()) {
            const LayerState& active = layers_[static_cast<std::size_t>(idx)];
            backend_->setActiveOpacity(layerVisible(active) ? opacity * ancestorOpacity(idx, true) : 0.0f);
        } else {
            syncBackendLayersAndComposites();
        }
    }
    return ES_OK;
}

int Engine::setActiveLayer(int id) {
    if (!docOpen_) {
        return ES_ERR_STATE;
    }
    if (strokeActive_ || transform_.active || !deferredReplay_.empty()) {
        return ES_ERR_STATE;
    }
    if (id <= 0) {
        return ES_ERR_ARGUMENT;
    }
    const int idx = findLayerIndex(static_cast<std::uint32_t>(id));
    if (idx < 0 || layers_[static_cast<std::size_t>(idx)].isGroup()) {
        return ES_ERR_ARGUMENT;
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

int Engine::layerRasterAffine(int id, std::array<float, 6>& matrix) const {
    if (!docOpen_) return ES_ERR_STATE;
    const int index = id > 0 ? findLayerIndex(static_cast<std::uint32_t>(id)) : -1;
    if (index < 0) return ES_ERR_ARGUMENT;
    const auto& layer = layers_[static_cast<std::size_t>(index)];
    if (layer.kind != kNodeLayer || layer.has_text || layer.has_adjust || layer.has_vector) {
        return ES_ERR_ARGUMENT;
    }
    matrix = layer.raster_affine;
    return ES_OK;
}

int Engine::setLayerRasterAffine(int id, const std::array<float, 6>& matrix) {
    if (!docOpen_ || strokeActive_ || transform_.active || !deferredReplay_.empty()) return ES_ERR_STATE;
    std::array<float, 6> current{};
    const int rc = layerRasterAffine(id, current);
    if (rc != ES_OK) return rc;
    if (!isUsableAffine(affineFromFloats(matrix.data()))) return ES_ERR_ARGUMENT;
    if (current == matrix) return ES_OK;

    flushAndCollectReadbacks();
    LayerOpPayload op{};
    op.op = LayerOpKind::SetRasterAffine;
    op.layerId = static_cast<std::uint32_t>(id);
    op.rasterAffine = matrix;
    std::uint64_t seq = 0;
    const int journalResult = appendJournal(RecordType::LAYER_OP, encodeLayerOp(op), &seq);
    if (journalResult != ES_OK) return journalResult;
    const int applied = applyLayerOp(op, true);
    if (applied == ES_OK) lastCompletedSeq_ = seq;
    return applied;
}

int Engine::setLayerVisibility(const std::map<std::uint32_t, bool>& visibility) {
    if (!docOpen_ || strokeActive_ || !deferredReplay_.empty()) {
        return ES_ERR_STATE;
    }
    LayerOpPayload op{};
    op.op = LayerOpKind::SetVisibility;
    for (const auto& layer : layers_) {
        const auto saved = visibility.find(layer.id);
        if (saved != visibility.end() && layer.visible != saved->second) {
            op.visibility.emplace(layer.id, saved->second);
        }
    }
    if (op.visibility.empty()) {
        return ES_OK;
    }
    flushAndCollectReadbacks();
    std::uint64_t seq = 0;
    const int journalResult = appendJournal(RecordType::LAYER_OP, encodeLayerOp(op), &seq);
    if (journalResult != ES_OK) {
        return journalResult;
    }
    const int result = applyLayerOp(op, true);
    if (result == ES_OK) {
        lastCompletedSeq_ = seq;
    }
    return result;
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
    const int idx = findLayerIndex(static_cast<std::uint32_t>(id));
    if (idx < 0 || !isValidNodeBlendMode(layers_[static_cast<std::size_t>(idx)], blendMode)) {
        return ES_ERR_ARGUMENT;
    }

    flushAndCollectReadbacks();
    if (opacityPreviewLayerId_ == static_cast<std::uint32_t>(id)) {
        opacityPreviewLayerId_ = 0;
        opacityPreviewValue_ = -1.0f;
    }

    const LayerSettings before = layerSettings(layers_[static_cast<std::size_t>(idx)]);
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

    const LayerSettings after = layerSettings(layers_[static_cast<std::size_t>(findLayerIndex(op.layerId))]);
    if (after == before) {
        return ES_OK;
    }
    const PropsMarkRecord mark{PropsMarkRecord::Kind::Step, op.layerId, before, {}};
    const int mrc = appendJournal(RecordType::STROKE_SAMPLES, encodePropsMark(mark), &seq);
    if (mrc != ES_OK) {
        return mrc;
    }
    pushPropsStep(LayerPropsStep{op.layerId, before, after});
    lastCompletedSeq_ = seq;
    return ES_OK;
}

LayerSettings Engine::layerSettings(const LayerState& node) noexcept {
    return LayerSettings{node.opacity, node.blend_mode, node.visible, node.alpha_lock, node.clip};
}

void Engine::pushPropsStep(const LayerPropsStep& step) {
    redoStack_.clear();
    appendPropsEntry(step);
}

void Engine::appendPropsEntry(const LayerPropsStep& step) {
    UndoEntry entry;
    entry.layerChange = LayerChange::Props;
    entry.layerState.id = step.layerId;
    entry.props = step;
    undoStack_.push_back(std::move(entry));
    enforceUndoLimits();
}

// Fin du rejeu à l'ouverture : en direct, un réglage a bien désactivé « Rétablir », et l'historique est borné.
void Engine::finishReplay() {
    const auto hidden = [](const UndoEntry& e) { return e.evicted || e.replayOnlyRedo; };
    for (auto* stack : {&undoStack_, &redoStack_}) {
        stack->erase(std::remove_if(stack->begin(), stack->end(), hidden), stack->end());
    }
    // Un REDO d'ancienne appli peut avoir rendu un trait abandonné : la limite commune vaut pour les deux piles.
    while (undoStack_.size() + redoStack_.size() > kMaxUndoSteps) {
        (undoStack_.empty() ? redoStack_ : undoStack_).pop_front();
    }
    recomputeUndoRamBytes();
}

bool Engine::movePropsStep(bool isUndo, std::uint32_t layerId) {
    auto& src = isUndo ? undoStack_ : redoStack_;
    auto& dst = isUndo ? redoStack_ : undoStack_;
    for (auto it = src.rbegin(); it != src.rend(); ++it) {
        if (it->layerChange == LayerChange::Props && it->props.layerId == layerId) {
            UndoEntry entry = std::move(*it);
            src.erase(std::next(it).base());
            dst.push_back(std::move(entry));
            enforceUndoLimits();
            return true;
        }
    }
    return false;
}

// Réglages d'un calque disparu sans retour possible : rien à restaurer, l'étape suivante prend sa place.
void Engine::dropStalePropsSteps(bool isUndo) {
    auto& src = isUndo ? undoStack_ : redoStack_;
    while (!src.empty() && src.back().layerChange == LayerChange::Props &&
           findLayerIndex(src.back().props.layerId) < 0) {
        src.pop_back();
    }
}

int Engine::undoRedoProps(bool isUndo) {
    const LayerPropsStep step = (isUndo ? undoStack_ : redoStack_).back().props;
    const LayerSettings& from = isUndo ? step.after : step.before;
    const LayerSettings& to = isUndo ? step.before : step.after;
    // Seuls les champs que l'étape avait changés reviennent : un autre réglage fait depuis reste.
    LayerSettings s = layerSettings(layers_[static_cast<std::size_t>(findLayerIndex(step.layerId))]);
    if (from.opacity != to.opacity) s.opacity = to.opacity;
    if (from.blendMode != to.blendMode) s.blendMode = to.blendMode;
    if (from.visible != to.visible) s.visible = to.visible;
    if (from.alphaLock != to.alphaLock) s.alphaLock = to.alphaLock;
    if (from.clip != to.clip) s.clip = to.clip;

    LayerOpPayload op{};
    op.op = LayerOpKind::SetProps;
    op.layerId = step.layerId;
    op.opacity = s.opacity;
    op.blendMode = s.blendMode;
    op.visible = s.visible;
    op.alphaLock = s.alphaLock;
    op.clip = s.clip;
    std::uint64_t seq = 0;
    int rc = appendJournal(RecordType::LAYER_OP, encodeLayerOp(op), &seq);
    if (rc != ES_OK) return rc;
    rc = applyLayerOp(op, true);
    if (rc != ES_OK) return rc;
    lastCompletedSeq_ = seq;
    PropsMarkRecord mark{PropsMarkRecord::Kind::Undo, step.layerId, {}, {}};
    if (!isUndo) {
        mark = PropsMarkRecord{PropsMarkRecord::Kind::Redo, step.layerId, step.before, step.after};
    }
    rc = appendJournal(RecordType::STROKE_SAMPLES, encodePropsMark(mark), &seq);
    if (rc != ES_OK) return rc;
    movePropsStep(isUndo, step.layerId);
    lastCompletedSeq_ = seq;
    return 1;
}

void Engine::applyPropsMark(const PropsMarkRecord& mark) {
    if (mark.kind == PropsMarkRecord::Kind::Undo) {
        movePropsStep(true, mark.layerId);
        return;
    }
    if (mark.kind == PropsMarkRecord::Kind::Redo) {
        // Étape annulée avant le point de reprise : absente de la pile, la marque la reconstruit.
        if (!movePropsStep(false, mark.layerId) && findLayerIndex(mark.layerId) >= 0) {
            appendPropsEntry(LayerPropsStep{mark.layerId, mark.before, mark.after});
        }
        return;
    }
    const int idx = findLayerIndex(mark.layerId);
    if (idx < 0) {
        return;
    }
    // Une ancienne appli ignore la marque et peut encore rétablir un trait : son REDO doit le retrouver au rejeu.
    redoStack_.erase(std::remove_if(redoStack_.begin(), redoStack_.end(),
                                    [](const UndoEntry& e) { return e.layerChange == LayerChange::Props; }),
                     redoStack_.end());
    for (UndoEntry& entry : redoStack_) {
        entry.replayOnlyRedo = true;
    }
    appendPropsEntry(LayerPropsStep{mark.layerId, mark.before, layerSettings(layers_[static_cast<std::size_t>(idx)])});
}

int Engine::layerCount() const noexcept {
    if (!docOpen_) {
        return ES_ERR_STATE;
    }
    return pixelLayerCount();
}

int Engine::getLayerInfo(int index, es_layer_info* out) const noexcept {
    if (!docOpen_) {
        return ES_ERR_STATE;
    }
    if (out == nullptr || index < 0) {
        return ES_ERR_ARGUMENT;
    }
    const LayerState* found = nullptr;
    int rank = 0;
    for (const LayerState& node : layers_) {
        if (!node.isGroup() && rank++ == index) {
            found = &node;
            break;
        }
    }
    if (found == nullptr) {
        return ES_ERR_ARGUMENT;
    }
    const LayerState& l = *found;
    std::memset(out, 0, sizeof(*out));
    out->id = static_cast<int>(l.id);
    out->opacity = l.opacity;
    out->blend_mode = l.blend_mode;
    out->visible = l.visible ? 1 : 0;
    out->alpha_lock = l.alpha_lock ? 1 : 0;
    out->clip = l.clip ? 1 : 0;

    const std::size_t maxCopy = sizeof(out->name) - 1u;
    std::size_t copyLen = std::min(l.name.size(), maxCopy);
    if (copyLen < l.name.size()) {
        while (copyLen > 0 && (static_cast<std::uint8_t>(l.name[copyLen]) & 0xC0u) == 0x80u) {
            --copyLen;
        }
    }
    if (copyLen > 0) {
        std::memcpy(out->name, l.name.data(), copyLen);
    }
    out->name[copyLen] = '\0';
    return ES_OK;
}

int Engine::moveLayer(int id, int newIndex) {
    if (!docOpen_) {
        return ES_ERR_STATE;
    }
    if (strokeActive_ || transform_.active || !deferredReplay_.empty()) {
        return ES_ERR_STATE;
    }
    if (id <= 0 || newIndex < 0) {
        return ES_ERR_ARGUMENT;
    }
    const int movedIdx = findLayerIndex(static_cast<std::uint32_t>(id));
    if (movedIdx < 0 ||
        newIndex >= static_cast<int>(childIndices(layers_[static_cast<std::size_t>(movedIdx)].parent_id).size())) {
        return ES_ERR_ARGUMENT;
    }

    flushAndCollectReadbacks();

    LayerOpPayload op{};
    op.op = LayerOpKind::Move;
    op.layerId = static_cast<std::uint32_t>(id);
    op.index = newIndex;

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

int Engine::setLayerName(int id, const char* utf8) {
    if (!docOpen_) {
        return ES_ERR_STATE;
    }
    if (strokeActive_ || !deferredReplay_.empty()) {
        return ES_ERR_STATE;
    }
    if (id <= 0 || utf8 == nullptr) {
        return ES_ERR_ARGUMENT;
    }
    if (findLayerIndex(static_cast<std::uint32_t>(id)) < 0) {
        return ES_ERR_ARGUMENT;
    }

    flushAndCollectReadbacks();

    LayerOpPayload op{};
    op.op = LayerOpKind::SetName;
    op.layerId = static_cast<std::uint32_t>(id);
    op.name = utf8;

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

int Engine::layerThumbnail(int id, int maxSide, std::uint8_t* out, int* outW, int* outH) {
    if (!docOpen_ || !tileStore_) {
        return ES_ERR_STATE;
    }
    if (id <= 0 || maxSide <= 0 || out == nullptr || outW == nullptr || outH == nullptr) {
        return ES_ERR_ARGUMENT;
    }
    const int nodeIdx = findLayerIndex(static_cast<std::uint32_t>(id));
    if (nodeIdx < 0) {
        return ES_ERR_ARGUMENT;
    }
    const auto& node = layers_[static_cast<std::size_t>(nodeIdx)];
    const bool isGroup = node.isGroup();

    if (backendReady() && !readbackQueue_.empty()) {
        flushAndCollectReadbacks();
    }

    const int cw = static_cast<int>(cfg_.canvas_w);
    const int ch = static_cast<int>(cfg_.canvas_h);
    int thumbW = cw;
    int thumbH = ch;
    if (std::max(cw, ch) > maxSide) {
        if (cw >= ch) {
            thumbW = maxSide;
            thumbH = std::max(1, static_cast<int>(std::lround(
                static_cast<double>(ch) * static_cast<double>(maxSide) / static_cast<double>(cw))));
        } else {
            thumbH = maxSide;
            thumbW = std::max(1, static_cast<int>(std::lround(
                static_cast<double>(cw) * static_cast<double>(maxSide) / static_cast<double>(ch))));
        }
    }
    *outW = thumbW;
    *outH = thumbH;

    std::vector<std::uint64_t> acc(
        static_cast<std::size_t>(thumbW) * static_cast<std::size_t>(thumbH) * 5u, 0u);
    const std::uint16_t lid = static_cast<std::uint16_t>(id);
    std::vector<std::uint8_t> groupLayer, groupClip;
    if (isGroup) {
        groupLayer.resize(kTileBytes);
        groupClip.resize(kTileBytes);
    }

    for (std::uint16_t ty = 0; ty < tilesY_; ++ty) {
        const int cy0 = static_cast<int>(ty) * static_cast<int>(kTileHeight);
        const int cy1 = std::min(ch, cy0 + static_cast<int>(kTileHeight));
        for (std::uint16_t tx = 0; tx < tilesX_; ++tx) {
            const int cx0 = static_cast<int>(tx) * static_cast<int>(kTileWidth);
            const int cx1 = std::min(cw, cx0 + static_cast<int>(kTileWidth));
            const TileKey k = makeTileKey(lid, tx, ty);
            bool isEmpty = (tileStore_->state(k) == TileState::Empty);
            if (isGroup) {
                // Vignette d'un groupe : son contenu isolé, même composition que le rendu.
                ComposeJob job{tx, ty, 0, kTileBytes, 0, static_cast<int>(layers_.size()), false,
                               groupLayer.data(), groupClip.data(), false};
                isEmpty = !subtreeHasPixels(job, nodeIdx);
                if (!isEmpty) {
                    composeGroupContent(job, nodeIdx, scratchTileA_.data());
                }
            } else if (node.requiresRasterProjection()) {
                projectRasterLayerTile(node, tx, ty, scratchTileA_.data());
                isEmpty = false;
            } else if (!isEmpty) {
                tileStore_->read(k, scratchTileA_.data());
                applyLayerMask(k, scratchTileA_.data());
                applyRelief(node, tx, ty, scratchTileA_.data());
            }
            for (int cy = cy0; cy < cy1; ++cy) {
                const int thumbY = static_cast<int>(
                    (static_cast<std::uint64_t>(cy) * static_cast<std::uint64_t>(thumbH)) /
                    static_cast<std::uint64_t>(ch));
                const int ly = cy - cy0;
                for (int cx = cx0; cx < cx1; ++cx) {
                    const int thumbX = static_cast<int>(
                        (static_cast<std::uint64_t>(cx) * static_cast<std::uint64_t>(thumbW)) /
                        static_cast<std::uint64_t>(cw));
                    const std::size_t accIdx =
                        (static_cast<std::size_t>(thumbY) * static_cast<std::size_t>(thumbW) +
                         static_cast<std::size_t>(thumbX)) * 5u;
                    if (!isEmpty) {
                        const int lx = cx - cx0;
                        const std::size_t pxIdx =
                            (static_cast<std::size_t>(ly) * kTileWidth + static_cast<std::size_t>(lx)) * 4u;
                        acc[accIdx + 0] += scratchTileA_[pxIdx + 0];
                        acc[accIdx + 1] += scratchTileA_[pxIdx + 1];
                        acc[accIdx + 2] += scratchTileA_[pxIdx + 2];
                        acc[accIdx + 3] += scratchTileA_[pxIdx + 3];
                    }
                    acc[accIdx + 4] += 1u;
                }
            }
        }
    }

    for (int y = 0; y < thumbH; ++y) {
        for (int x = 0; x < thumbW; ++x) {
            const std::size_t idx =
                static_cast<std::size_t>(y) * static_cast<std::size_t>(thumbW) +
                static_cast<std::size_t>(x);
            const std::size_t accIdx = idx * 5u;
            const std::uint64_t cnt = acc[accIdx + 4];
            std::uint8_t* dst = out + idx * 4u;
            if (cnt == 0u) {
                std::memset(dst, 0, 4u);
            } else {
                const std::uint8_t premul[4] = {
                    static_cast<std::uint8_t>(std::min<std::uint64_t>(255u, (acc[accIdx + 0] + cnt / 2u) / cnt)),
                    static_cast<std::uint8_t>(std::min<std::uint64_t>(255u, (acc[accIdx + 1] + cnt / 2u) / cnt)),
                    static_cast<std::uint8_t>(std::min<std::uint64_t>(255u, (acc[accIdx + 2] + cnt / 2u) / cnt)),
                    static_cast<std::uint8_t>(std::min<std::uint64_t>(255u, (acc[accIdx + 3] + cnt / 2u) / cnt))
                };
                formats::premulToStraight(premul, dst);
            }
        }
    }
    return ES_OK;
}

int Engine::setSymmetry(int mode, float cx, float cy, int radialCount) {
    if (mode < ES_SYM_NONE || mode > ES_SYM_RADIAL) {
        return ES_ERR_ARGUMENT;
    }
    if (!std::isfinite(cx) || !std::isfinite(cy)) {
        return ES_ERR_ARGUMENT;
    }
    if (mode == ES_SYM_RADIAL && (radialCount < 2 || radialCount > 16)) {
        return ES_ERR_ARGUMENT;
    }
    symmetry_.mode = mode;
    symmetry_.cx = cx;
    symmetry_.cy = cy;
    symmetry_.radialCount = (mode == ES_SYM_RADIAL) ? radialCount : 0;
    return ES_OK;
}

int Engine::setSymmetryOrganic(float amount) {
    if (!std::isfinite(amount) || amount < 0.0f || amount > 1.0f) {
        return ES_ERR_ARGUMENT;
    }
    symmetry_.organic = amount;
    return ES_OK;
}

int Engine::setFillUnder(int px) noexcept {
    if (px < 0 || px > 8) {
        return ES_ERR_ARGUMENT;
    }
    fillUnderPx_ = px;
    return ES_OK;
}

int Engine::setInputOptions(float stringPullDp, bool quickshape) {
    if (!std::isfinite(stringPullDp) || stringPullDp < 0.0f) {
        return ES_ERR_ARGUMENT;
    }
    inputStringPullDp_ = stringPullDp;
    quickShapeEnabled_ = quickshape;
    return ES_OK;
}

int Engine::setShading(bool on, float tiltRad) {
    if (!std::isfinite(tiltRad) || tiltRad <= 0.0f || tiltRad > 1.5707964f) {
        return ES_ERR_ARGUMENT;
    }
    shading_.setOptions(on, tiltRad);
    return ES_OK;
}

int Engine::setPerfProfile(const es_perf_profile& p) {
    if (glInitDone_) {
        return ES_ERR_STATE;   // l'anneau de relecture est alloué à l'init du rendu
    }
    pboRing_ = std::clamp<std::uint32_t>(p.pbo_ring, 4u, 32u);
    readbackPerFrame_ = std::clamp<std::uint32_t>(p.readback_per_frame, 1u, 8u);
    readbackHighWater_ = std::clamp<std::uint32_t>(p.readback_high_water, 16u, 512u);
    undoRamBytesMax_ = std::clamp<std::uint32_t>(p.undo_ram_bytes, 4u * 1024u * 1024u, 128u * 1024u * 1024u);
    workerBuffers_ = std::min<std::uint32_t>(p.worker_buffers, 32u);   // 0 = compression sur place
    gpuUndoTiles_ = std::min<std::uint32_t>(p.gpu_undo_tiles, 1024u);   // 0 = historique sur le CPU
    return ES_OK;
}

int Engine::setStabilization(float amount) {
    if (!std::isfinite(amount) || amount < 0.0f || amount > 1.0f) {
        return ES_ERR_ARGUMENT;
    }
    stabilization_ = amount;
    return ES_OK;
}

int Engine::setSimSpeed(float minDpPerMs, float rangeDpPerMs) {
    if (!std::isfinite(minDpPerMs) || !std::isfinite(rangeDpPerMs) || minDpPerMs < 0.0f || rangeDpPerMs < 0.0f) {
        return ES_ERR_ARGUMENT;
    }
    simSpeedMin_ = minDpPerMs;
    simSpeedRange_ = rangeDpPerMs;
    return ES_OK;
}

int Engine::setPresentOptions(std::uint32_t paperColor, float paperGrain, bool grayscale,
                              int grid, float gridSpacing, std::uint32_t gridColor, bool negative) {
    if (!std::isfinite(paperGrain) || paperGrain < 0.0f || paperGrain > 1.0f) {
        return ES_ERR_ARGUMENT;
    }
    if (grid < ES_GRID_NONE || grid > ES_GRID_THIRDS) {
        return ES_ERR_ARGUMENT;
    }
    if (!std::isfinite(gridSpacing) || (grid != ES_GRID_NONE && gridSpacing <= 0.0f)) {
        return ES_ERR_ARGUMENT;
    }
    presentOptions_.paperColor = paperColor;
    presentOptions_.paperGrain = paperGrain;
    presentOptions_.grayscale = grayscale;
    presentOptions_.grid = static_cast<GridType>(grid);
    if (gridSpacing > 0.0f) {
        presentOptions_.gridSpacing = gridSpacing;
    }
    presentOptions_.gridColor = gridColor;
    presentOptions_.negative = negative;
    syncGridSnapToInput();
    if (backendReady()) {
        backend_->setPresentOptions(presentOptions_);
    }
    return ES_OK;
}

void Engine::flushPendingWetDabs() {
    if (strokeDeferred_) {
        strokePendingWetDabs_.clear();   // tous les tampons sont refaits au lever
    }
    if (!strokePendingWetDabs_.empty() && backendReady()) {
        ensureSelectionTilesForDabs(strokePendingWetDabs_.data(), static_cast<int>(strokePendingWetDabs_.size()));
        backend_->stampWet(strokePendingWetDabs_.data(), static_cast<int>(strokePendingWetDabs_.size()));
        strokeWetDabs_.insert(strokeWetDabs_.end(), strokePendingWetDabs_.begin(), strokePendingWetDabs_.end());
        strokePendingWetDabs_.clear();
    }
}

int Engine::beginStroke(int brush, float baseRadius, std::uint32_t color, float opacity,
                        std::uint64_t seed, const float viewScreenToCanvas[9],
                        const es_raw_sample* first, const es_brush_overrides* overrides,
                        float wetPickup, const es_brush_dynamics* dynamics) {
    reliefOverlayCache_.clear();
    if (!docOpen_ || !backendReady() || strokeActive_ || transform_.active || !deferredReplay_.empty()) {
        return ES_ERR_STATE;
    }
    if (adjustPreviewActive_) {
        adjustPreview(nullptr);
    }
    if (brush < ES_BRUSH_PENCIL || brush >= ES_BRUSH_COUNT ||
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

    const int projectedLayer = findLayerIndex(activeLayerId_);
    if (projectedLayer >= 0 && layers_[static_cast<std::size_t>(projectedLayer)].requiresRasterProjection()) {
        return ES_ERR_UNSUPPORTED;
    }

    const bool isDirect = (brush == ES_BRUSH_SMUDGE);
    const bool maskStroke = editingMask();
    if (maskStroke && isDirect) {
        return ES_ERR_UNSUPPORTED;   // aucune brosse à mélange sur un masque
    }
    const std::uint32_t carrier = maskStroke ? editCarrier() : activeLayerId_;
    // Estompe et tampon ne produisent pas de chemin : refusés sur un calque vectoriel.
    if (!maskStroke && (isDirect || brush == ES_BRUSH_CLONE) && isVectorLayer(carrier)) {
        return ES_ERR_UNSUPPORTED;
    }
    if (maskSurfaceLive_ && (!maskStroke || carrier != activeLayerId_)) {
        leaveMaskSurface();
    }
    if (isDirect || maskStroke || brush == ES_BRUSH_CLONE || finalComposedFromStore()) {
        // Garantit que tileStore_ contient l'état exact d'avant le trait (annulation provisoire) ; en cible Masque,
        // la texture active recevra le masque : plus rien ne doit rester à y relire. Sous un calque de réglage,
        // l'aperçu part du magasin : sans cette attente, le trait précédent disparaîtrait de l'écran.
        flushAndCollectReadbacks();
    } else {
        collectFrameReadbacks();
    }

    BrushParams bp = presetParams(static_cast<BrushPreset>(brush));
    bp.baseRadius = baseRadius;
    if (overrides != nullptr) {
        if (std::isfinite(overrides->grain_strength) && overrides->grain_strength >= 0.0f) {
            bp.grainStrength = std::clamp(overrides->grain_strength, 0.0f, 1.0f);
        }
        if (std::isfinite(overrides->hardness) && overrides->hardness >= 0.0f) {
            bp.hardness = std::clamp(overrides->hardness, 0.0f, 1.0f);
        }
        if (std::isfinite(overrides->speed_sensitivity) && overrides->speed_sensitivity > 0.0f) {
            bp.speedSensitivity = std::clamp(overrides->speed_sensitivity, 0.05f, 3.0f);
        }
        if (overrides->start_style >= static_cast<int>(EdgeStyle::Round) &&
            overrides->start_style <= static_cast<int>(EdgeStyle::Tapered)) {
            bp.startStyle = static_cast<EdgeStyle>(overrides->start_style);
        }
        if (overrides->end_style >= static_cast<int>(EdgeStyle::Round) &&
            overrides->end_style <= static_cast<int>(EdgeStyle::Tapered)) {
            bp.endStyle = static_cast<EdgeStyle>(overrides->end_style);
        }
        if (std::isfinite(overrides->scatter) && overrides->scatter >= 0.0f) {
            bp.scatter = std::clamp(overrides->scatter, 0.0f, 4.0f);
        }
        if (std::isfinite(overrides->tilt_response) && overrides->tilt_response >= 0.0f) {
            bp.tiltResponse = std::clamp(overrides->tilt_response, 0.0f, 1.0f);
        }
        if (std::isfinite(overrides->fixed_aspect) && overrides->fixed_aspect > 0.0f) {
            bp.fixedAspect = std::clamp(overrides->fixed_aspect, 0.05f, 1.0f);
        }
        if (overrides->tip_shape >= 0 && overrides->tip_shape <= static_cast<int>(TipShape::DryBrush)) {
            bp.tipShape = static_cast<TipShape>(overrides->tip_shape);
        }
        if (std::isfinite(overrides->wetness) && overrides->wetness >= 0.0f) {
            bp.mixRatio = std::clamp(overrides->wetness, 0.0f, 1.0f);
        }
    }
    if (dynamics != nullptr) {
        if (dynamics->struct_size < offsetof(es_brush_dynamics, stroke_color)) {
            return ES_ERR_ARGUMENT;
        }
        if (std::isfinite(dynamics->spacing_ratio) && dynamics->spacing_ratio >= 0.0f) {
            bp.spacingRatio = std::clamp(dynamics->spacing_ratio, 0.05f, 4.0f);
        }
        if (std::isfinite(dynamics->angle_jitter) && dynamics->angle_jitter >= 0.0f) {
            bp.angleJitter = std::clamp(dynamics->angle_jitter, 0.0f, 6.2831853f);
        }
        if (std::isfinite(dynamics->dwell_boost) && dynamics->dwell_boost >= 0.0f) {
            bp.dwellBoost = std::clamp(dynamics->dwell_boost, 0.0f, 2.0f);
        }
        if (dynamics->grain_anchor == 0 || dynamics->grain_anchor == 1) {
            bp.grainAnchor = (dynamics->grain_anchor == 1) ? GrainAnchor::Canvas : GrainAnchor::Stroke;
        }
        if (std::isfinite(dynamics->hue_jitter) && dynamics->hue_jitter >= 0.0f) {
            bp.hueJitter = std::clamp(dynamics->hue_jitter, 0.0f, 1.0f);
        }
        if (std::isfinite(dynamics->sat_jitter) && dynamics->sat_jitter >= 0.0f) {
            bp.satJitter = std::clamp(dynamics->sat_jitter, 0.0f, 1.0f);
        }
        if (std::isfinite(dynamics->light_jitter) && dynamics->light_jitter >= 0.0f) {
            bp.lightJitter = std::clamp(dynamics->light_jitter, 0.0f, 1.0f);
        }
        if (std::isfinite(dynamics->opacity_jitter) && dynamics->opacity_jitter >= 0.0f) {
            bp.opacityJitter = std::clamp(dynamics->opacity_jitter, 0.0f, 1.0f);
        }
        if (std::isfinite(dynamics->contour_noise) && dynamics->contour_noise >= 0.0f) {
            bp.contourNoise = std::clamp(dynamics->contour_noise, 0.0f, 1.0f);
        }
        bp.dualTipShape = (dynamics->dual_tip_shape >= 0 && dynamics->dual_tip_shape <= static_cast<int>(TipShape::DryBrush))
            ? dynamics->dual_tip_shape : -1;
        if (std::isfinite(dynamics->dual_tip_scale) && dynamics->dual_tip_scale > 0.0f) {
            bp.dualTipScale = std::clamp(dynamics->dual_tip_scale, 0.1f, 4.0f);
        }
        if (std::isfinite(dynamics->dual_tip_strength) && dynamics->dual_tip_strength >= 0.0f) {
            bp.dualTipStrength = std::clamp(dynamics->dual_tip_strength, 0.0f, 1.0f);
        }
        if (std::isfinite(dynamics->pressure_gamma) && dynamics->pressure_gamma > 0.0f) {
            bp.pressureGamma = std::clamp(dynamics->pressure_gamma, 0.1f, 5.0f);
        }
        bp.bitmapTipId = (dynamics->bitmap_tip_id >= 0) ? dynamics->bitmap_tip_id : -1;
        if (dynamics->struct_size >= sizeof(es_brush_dynamics)) {
            bp.spectralMix = dynamics->spectral_mix > 0 && !bp.erase;
            bp.dryAccumulation = dynamics->dry_accumulation > 0;
            if (std::isfinite(dynamics->lift_taper) && dynamics->lift_taper > 0.0f) {
                bp.liftTaper = std::min(dynamics->lift_taper, 1.0f);
            }
        }
        if (dynamics->struct_size >= offsetof(es_brush_dynamics, lift_taper)) {
            const auto read = [](float v, float lo, float fallback) {
                return std::isfinite(v) ? std::clamp(v, lo, 1.0f) : fallback;
            };
            for (std::size_t c = 0; c < 3; ++c) {
                bp.strokeColour[c] = read(dynamics->stroke_color[c], 0.0f, 0.0f);
                bp.pressureColour[c] = read(dynamics->pressure_color[c], -1.0f, 0.0f);
                bp.tiltColour[c] = read(dynamics->tilt_color[c], -1.0f, 0.0f);
                bp.speedColour[c] = read(dynamics->speed_color[c], -1.0f, 0.0f);
            }
            bp.dualGrain = read(dynamics->dual_grain, 0.0f, 0.0f);
            if (std::isfinite(dynamics->dual_grain_scale) && dynamics->dual_grain_scale > 0.0f) {
                bp.dualGrainScale = std::clamp(dynamics->dual_grain_scale, 0.25f, 8.0f);
            }
        }
    }

    // Un calque vectoriel ne conserve pas ces réglages dans ses chemins ; l'estompe dépose au fil du geste.
    if (isDirect || (!maskStroke && isVectorLayer(carrier))) {
        bp.liftTaper = 0.0f;
        bp.spectralMix = false;
        bp.dryAccumulation = false;
        bp.grainLift = false;
    }
    if (bp.dryAccumulation) {
        // Le même grain de feuille que les autres brosses, ancré à la toile.
        bp.grainAnchor = GrainAnchor::Canvas;
        bp.grainStrength = std::max(bp.grainStrength, 0.6f);
    }
    if (maskStroke) {
        bp.spectralMix = false;
    }

    backend_->setActiveLayerId(static_cast<int>(carrier));
    backend_->setExtendedBrushDynamics(bp, seed);
    backend_->setTileableMode(tileableMode_);

    const bool isCloneBrush = (brush == ES_BRUSH_CLONE) && !maskStroke;
    backend_->setCloneActiveBrush(isCloneBrush);
    if (isCloneBrush && cloneSource_.active) {
        backend_->setCloneSource(cloneSource_.srcX, cloneSource_.srcY, cloneSource_.layerId, cloneSource_.aligned);
        if (cloneSource_.aligned && cloneOffsetSet_) {
            backend_->setCloneOffset(cloneOffsetX_, cloneOffsetY_);
        }
        populateCloneSourceTiles();
    } else {
        backend_->clearCloneSource();
        backend_->clearCloneSourceTiles();
    }

    // La prise de pigment est déterminée au départ du trait. Sa valeur effective est journalisée
    // dans mixRatio pour conserver les mêmes pixels en reprise, timelapse et rejeu.
    if (maskStroke) {
        color = maskLevelColor(color, bp.erase);   // la gomme révèle : elle peint le niveau 255
        bp.erase = false;
        bp.mixRatio = 0.0f;
    }
    float wetSampleX = 0.0f;
    float wetSampleY = 0.0f;
    transformPoint(viewScreenToCanvas, first->sx, first->sy, wetSampleX, wetSampleY);
    const bool wetStroke = std::isfinite(wetPickup) && wetPickup > 0.f && !bp.erase && !isDirect && !maskStroke;
    std::vector<WetSpot> wetMap;
    if (wetStroke && dynamics != nullptr && dynamics->struct_size >= sizeof(es_brush_dynamics) &&
        dynamics->wet_evolve > 0 && !isVectorLayer(carrier)) {
        wetMap = wetSpotsOf(static_cast<int>(activeLayerId_), first->t_ms);
    }
    if (wetStroke) {
        const float sampledWet = sampleWetPickupAt(
            static_cast<int>(activeLayerId_), wetSampleX, wetSampleY, bp.baseRadius, first->t_ms, nullptr);
        if (sampledWet > 0.0f && wetMap.empty()) {   // évolutif : la charge remplace la prise au départ
            bp.mixRatio = std::max(bp.mixRatio, std::min(wetPickup, 1.0f) * sampledWet);
        }
    }

    StrokeBeginPayload payload{};
    payload.layerId = carrier;
    payload.targetMask = maskStroke;
    payload.preset = static_cast<std::uint8_t>(brush);
    payload.color = color;
    payload.opacity = opacity;
    payload.seed = seed;
    payload.params = bp;
    payload.symmetryMode = static_cast<std::uint8_t>(symmetry_.mode);
    payload.symmetryCx = symmetry_.cx;
    payload.symmetryCy = symmetry_.cy;
    payload.symmetryRadialCount = symmetry_.radialCount;
    SymmetryOptions strokeSym = symmetry_;
    strokeSym.seed = seed;
    if (strokeSym.mode == ES_SYM_NONE || (!maskStroke && isVectorLayer(carrier))) {
        strokeSym.organic = 0.0f;
    }
    payload.symmetryOrganic = strokeSym.organic;
    payload.stabilization = stabilization_;
    payload.selection = selection_;   // peindre dans la sélection : v6 du STROKE_BEGIN si une sélection existe
    payload.tileableMode = static_cast<std::uint8_t>(tileableMode_);
    payload.wetPickup = std::isfinite(wetPickup) ? std::max(0.0f, wetPickup) : 0.0f;
    payload.timestampMs = first->t_ms;
    payload.wetSampleX = wetSampleX;
    payload.wetSampleY = wetSampleY;
    payload.hasWetSamplePos = true;
    payload.wetMap = wetMap;
    strokeMeta_ = nextStrokeMeta_;
    nextStrokeMeta_ = StrokeInputMeta{};
    if (!journal_.hasProvenanceChain()) {
        strokeMeta_ = StrokeInputMeta{};   // sans chaîne : STROKE_BEGIN d'avant l'évolution 20
    }
    payload.inputSourceFlags = strokeMeta_.flags;
    payload.vectorCut = cutsVectorPaths(carrier, brush, maskStroke);
    vectorEraserSkipped_ = 0;
    if (isDirect && std::isfinite(wetPickup) && wetPickup > 0.f) {
        payload.smudgeStrength = std::min(wetPickup, 1.f);
    }

    const int jrc = appendJournal(RecordType::STROKE_BEGIN, encodeStrokeBegin(payload));
    if (jrc != ES_OK) {
        return jrc;
    }
    strokeBeganAt_ = std::chrono::steady_clock::now();

    const int activeIdx = findLayerIndex(activeLayerId_);
    const bool alphaLock =
        !maskStroke && activeIdx >= 0 && layers_[static_cast<std::size_t>(activeIdx)].alpha_lock;
    strokeTargetMask_ = maskStroke;
    if (maskStroke && carrier == activeLayerId_) {
        enterMaskSurface(carrier);
    }
    strokeDeferred_ = maskStroke && !maskSurfaceLive_;

    const RawSample rawFirst = toInternalRaw(*first);
    // Un seul curseur règle filtre 1€, suppression des tremblements et corde tirée ; la corde des réglages d'entrée
    // reste un plancher (la plus grande des deux s'applique).
    InputProfile profile = InputProfile::fromStabilization(stabilization_);
    profile.stringPullDp = std::max(profile.stringPullDp, inputStringPullDp_);
    if (simSpeedRange_ > 0.0f) {
        profile.simSpeedMinDpPerMs = simSpeedMin_;
        profile.simSpeedRangeDpPerMs = simSpeedRange_;
    }
    strokeStabilization_ = stabilization_;
    input_.begin(rawFirst, profile, viewScreenToCanvas, cfg_.dp_per_px);
    strokeBuilder_.begin(bp, seed);
    shading_.beginStroke();
    const StrokeStyle style = makeStrokeStyle(brush, bp, color, opacity, alphaLock);
    backend_->beginStroke(maskStroke ? makeMaskStrokeStyle(style) : style);
    endSelectionPaint();
    beginSelectionPaint(selection_);

    strokeActive_ = true;
    strokeLayerId_ = carrier;
    strokeBrush_ = brush;
    strokeIsDirect_ = isDirect;
    strokeReadsTexture_ = false;
    strokeDepositsMoisture_ = wetStroke;
    strokeWetPickup_ = payload.wetPickup;
    strokeWetMap_ = std::move(wetMap);
    strokeParams_ = bp;
    strokeSmudgeStrength_ = payload.smudgeStrength;
    strokeColor_ = color;
    strokeOpacity_ = opacity;
    strokeSeed_ = seed;
    strokeSymmetry_ = strokeSym;
    strokeQuickShapeEnabled_ = quickShapeEnabled_;
    strokeQuickShapeApplied_ = false;
    strokeQuickShapeTriedCount_ = 0;
    strokeEditedShapeSamples_.clear();
    strokeShapeMoved_ = false;
    strokeConstrained_ = false;
    directStampedCount_ = 0;
    std::memcpy(strokeView_, viewScreenToCanvas, sizeof(strokeView_));
    strokeFirstRaw_ = rawFirst;
    strokeWetSampleX_ = wetSampleX;
    strokeWetSampleY_ = wetSampleY;
    strokeHadAdd_ = false;
    strokeLastPressure_ = (first->pressure >= 0.0f) ? std::clamp(first->pressure, 0.0f, 1.0f) : 0.78f;
    strokeBounds_ = CanvasRect{};
    strokeFrameDirty_ = CanvasRect{};
    strokePrevScreenOnlyBounds_ = CanvasRect{};
    postStrokeDirty_ = CanvasRect{};
    strokePresentedAnyFrame_ = false;
    strokePendingWetDabs_.clear();
    strokeWetDabs_.clear();
    strokeProvisionalDabs_.clear();
    strokeBrushSamples_.clear();

    return ES_OK;
}

bool Engine::tryApplyQuickShape() {
    if (!strokeQuickShapeEnabled_ || strokeQuickShapeApplied_) {
        return false;
    }
    strokeQuickShapeTriedCount_ = strokeBrushSamples_.size();
    const QuickShapeResult qs = detectQuickShape(
        strokeBrushSamples_.data(), static_cast<int>(strokeBrushSamples_.size()));
    if (qs.type == QuickShapeType::None) {
        return false;
    }

    const std::vector<BrushSample> gen = generateQuickShape(
        qs, strokeBrushSamples_.data(), static_cast<int>(strokeBrushSamples_.size()));
    if (gen.empty()) {
        return false;
    }

    strokeQuickShapeApplied_ = true;
    strokeParams_.liftTaper = 0.0f;   // une forme redressée n'a pas de levée

    std::vector<StrokeSample> genSamples;
    genSamples.reserve(gen.size());
    for (const BrushSample& b : gen) {
        genSamples.push_back(StrokeSample{b.x, b.y, b.t, b.pressure, b.tilt, b.orientation});
    }

    if (appendJournal(RecordType::STROKE_CANCEL, encodeEmptyRecordPayload()) != ES_OK) {
        return false;
    }

    StrokeBeginPayload payload{};
    payload.layerId = strokeLayerId_;
    payload.preset = static_cast<std::uint8_t>(strokeBrush_);
    payload.color = strokeColor_;
    payload.opacity = strokeOpacity_;
    payload.seed = strokeSeed_;
    payload.params = strokeParams_;
    payload.symmetryMode = static_cast<std::uint8_t>(strokeSymmetry_.mode);
    payload.symmetryCx = strokeSymmetry_.cx;
    payload.symmetryCy = strokeSymmetry_.cy;
    payload.symmetryRadialCount = strokeSymmetry_.radialCount;
    payload.symmetryOrganic = strokeSymmetry_.organic;
    payload.wetMap = strokeWetMap_;
    payload.stabilization = strokeStabilization_;
    payload.selection = strokeSelection_;
    payload.targetMask = strokeTargetMask_;
    payload.tileableMode = static_cast<std::uint8_t>(tileableMode_);
    payload.wetPickup = strokeDepositsMoisture_ ? strokeWetPickup_ : 0.0f;
    payload.smudgeStrength = strokeSmudgeStrength_;
    payload.timestampMs = strokeFirstRaw_.tMs;
    payload.wetSampleX = strokeWetSampleX_;
    payload.wetSampleY = strokeWetSampleY_;
    payload.hasWetSamplePos = true;
    payload.inputSourceFlags = strokeMeta_.flags;
    payload.vectorCut = cutsVectorPaths(strokeLayerId_, strokeBrush_, strokeTargetMask_);

    if (appendJournal(RecordType::STROKE_BEGIN, encodeStrokeBegin(payload)) != ES_OK) {
        return false;
    }
    if (appendJournal(RecordType::STROKE_SAMPLES, encodeStrokeSamples(genSamples)) != ES_OK) {
        return false;
    }

    strokeShape_ = qs;
    strokeShapeMoved_ = false;
    strokeConstrained_ = false;
    input_.lastRawCanvas(strokeShapeAnchorX_, strokeShapeAnchorY_);
    {
        float tilt = 0.0f;
        float ori = 0.0f;
        input_.lastRawScreen(strokeShapeAnchorSx_, strokeShapeAnchorSy_, tilt, ori);
    }
    strokeFingerX_ = strokeShapeAnchorX_;
    strokeFingerY_ = strokeShapeAnchorY_;
    renderQuickShapeSamples(gen);
    return true;
}

// Remplace le tracé provisoire par `gen` (sans toucher au journal) : toute la forme finie est tamponnée dans la
// zone de travail, et l'ancienne zone (tracé + queue vive d'écran) est salie pour que le front buffer la redessine.
void Engine::renderQuickShapeSamples(const std::vector<BrushSample>& gen) {
    const CanvasRect oldBounds = unionRect(strokeBounds_, strokePrevScreenOnlyBounds_);
    const int activeIdx = findLayerIndex(strokeLayerId_);
    const bool alphaLock = (activeIdx >= 0) ? layers_[static_cast<std::size_t>(activeIdx)].alpha_lock : false;

    if (strokeIsDirect_) {
        restoreActiveTilesInRect(oldBounds);
        backend_->beginStroke(makeStrokeStyle(strokeBrush_, strokeParams_, strokeColor_, strokeOpacity_, alphaLock));
        directStampedCount_ = 0;
    } else if (!oldBounds.empty()) {
        backend_->clearWet(oldBounds);
    }
    strokeWetDabs_.clear();

    strokeBuilder_.begin(strokeParams_, strokeSeed_);
    std::vector<Dab> committed;
    strokeBuilder_.add(gen.data(), static_cast<int>(gen.size()), committed, strokeProvisionalDabs_);
    // Forme finie : la fin est tamponnée tout de suite (aucune queue provisoire à afficher).
    StrokeBuilder preview = strokeBuilder_;
    std::vector<Dab> fullDabs;
    preview.finish(fullDabs);
    strokeProvisionalDabs_.clear();
    strokePrevScreenOnlyBounds_ = CanvasRect{};

    strokeBounds_ = CanvasRect{};
    strokeFrameDirty_ = unionRect(strokeFrameDirty_, oldBounds);
    finalDirtyRect_ = unionRect(finalDirtyRect_, oldBounds);

    if (!fullDabs.empty()) {
        if (strokeIsDirect_) {
            ensureSelectionTilesForDabs(fullDabs.data(), static_cast<int>(fullDabs.size()));
            backend_->stampDirect(fullDabs.data(), static_cast<int>(fullDabs.size()), DirectParams{strokeSmudgeStrength_});
            directStampedCount_ = fullDabs.size();
            const CanvasRect addedRect = computeDabBounds(fullDabs.data(), static_cast<int>(fullDabs.size()));
            strokeBounds_ = addedRect;
            strokeFrameDirty_ = unionRect(strokeFrameDirty_, addedRect);
            finalDirtyRect_ = unionRect(finalDirtyRect_, addedRect);
        } else {
            std::vector<Dab> symDabs;
            expandSymmetryDabs(fullDabs, strokeSymmetry_, symDabs);
            ensureSelectionTilesForDabs(symDabs.data(), static_cast<int>(symDabs.size()));
            if (!strokeDeferred_) {
                backend_->restartStrokeDabCounter();
                backend_->stampWet(symDabs.data(), static_cast<int>(symDabs.size()));
                strokeWetDabs_ = symDabs;
            }
            const CanvasRect addedRect = computeDabBounds(symDabs.data(), static_cast<int>(symDabs.size()));
            strokeBounds_ = addedRect;
            strokeFrameDirty_ = unionRect(strokeFrameDirty_, addedRect);
            finalDirtyRect_ = unionRect(finalDirtyRect_, addedRect);
        }
    }

    strokeLastPressure_ = gen.back().pressure;
}

// Applique l'édition en cours (doigt qui suit, second doigt) à la forme redressée.
void Engine::refreshQuickShape() {
    if (!strokeQuickShapeApplied_ || (!strokeShapeMoved_ && !strokeConstrained_)) {
        return;
    }
    const float tx = strokeShapeMoved_ ? strokeFingerX_ : strokeShapeAnchorX_;
    const float ty = strokeShapeMoved_ ? strokeFingerY_ : strokeShapeAnchorY_;
    const QuickShapeResult cur = editQuickShape(strokeShape_, tx, ty, strokeConstrained_);
    std::vector<BrushSample> gen = generateQuickShape(
        cur, strokeBrushSamples_.data(), static_cast<int>(strokeBrushSamples_.size()));
    if (gen.empty()) {
        return;
    }
    renderQuickShapeSamples(gen);
    strokeEditedShapeSamples_ = std::move(gen);
}

int Engine::strokeConstrain(bool constrained) {
    if (!docOpen_ || !strokeActive_) {
        return ES_ERR_STATE;
    }
    if (strokeConstrained_ != constrained) {
        strokeConstrained_ = constrained;
        refreshQuickShape();
    }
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

    collectFrameReadbacks();

    scratchBatchFiltered_.clear();
    scratchBatchFiltered_.reserve(static_cast<std::size_t>(n) + 2u);
    scratchStepFiltered_.clear();
    strokeHadAdd_ = true;

    for (int i = 0; i < n; ++i) {
        // Arrêt long suivi d'un nouveau mouvement : reconnaître la forme avant que le mouvement ne relance le trait.
        if (strokeQuickShapeEnabled_ && !strokeQuickShapeApplied_ &&
            (samples[i].t_ms - input_.lastSampleTimeMs()) >= 50.0 &&
            input_.holdDurationAt(samples[i].t_ms) >= static_cast<double>(ES_QUICKSHAPE_HOLD_MS)) {
            input_.flushPending(scratchStepFiltered_);
            shading_.apply(scratchStepFiltered_);
            for (const StrokeSample& s : scratchStepFiltered_) {
                strokeBrushSamples_.push_back(toBrushSample(s));
            }
            scratchBatchFiltered_.insert(scratchBatchFiltered_.end(), scratchStepFiltered_.begin(), scratchStepFiltered_.end());
            scratchStepFiltered_.clear();
            if (tryApplyQuickShape()) {
                scratchBatchFiltered_.clear();
            }
        }
        if (strokeQuickShapeApplied_) {
            // Forme redressée : le doigt édite la forme au lieu de tracer (coordonnées de toile via la vue du trait).
            const float w = strokeView_[6] * samples[i].sx + strokeView_[7] * samples[i].sy + strokeView_[8];
            const float invW = (std::abs(w) > 1e-6f) ? 1.0f / w : 1.0f;
            strokeFingerX_ = (strokeView_[0] * samples[i].sx + strokeView_[1] * samples[i].sy + strokeView_[2]) * invW;
            strokeFingerY_ = (strokeView_[3] * samples[i].sx + strokeView_[4] * samples[i].sy + strokeView_[5]) * invW;
            // Zone morte testée en pixels d'écran (indépendante du zoom).
            if (!strokeShapeMoved_ && std::hypot(samples[i].sx - strokeShapeAnchorSx_,
                                                 samples[i].sy - strokeShapeAnchorSy_) > 4.0f * cfg_.dp_per_px) {
                strokeShapeMoved_ = true; // au-delà du tremblement : la forme suit désormais le doigt
            }
            continue;
        }
        scratchStepFiltered_.clear();
        input_.add(toInternalRaw(samples[i]), scratchStepFiltered_);
        shading_.apply(scratchStepFiltered_);
        if (!scratchStepFiltered_.empty()) {
            strokeLastPressure_ = scratchStepFiltered_.back().pressure;
            scratchBatchFiltered_.insert(scratchBatchFiltered_.end(), scratchStepFiltered_.begin(), scratchStepFiltered_.end());
            for (const StrokeSample& s : scratchStepFiltered_) {
                strokeBrushSamples_.push_back(toBrushSample(s));
            }
        }
        if (strokeQuickShapeEnabled_ && !strokeQuickShapeApplied_ &&
            input_.holdDurationMs() >= static_cast<double>(ES_QUICKSHAPE_HOLD_MS) &&
            strokeBrushSamples_.size() != strokeQuickShapeTriedCount_) {
            flushPendingWetDabs();
            if (tryApplyQuickShape()) {
                scratchBatchFiltered_.clear();
            }
        }
    }

    if (strokeQuickShapeApplied_ && strokeShapeMoved_) {
        refreshQuickShape();
    }

    if (!scratchBatchFiltered_.empty()) {
        const int jrc = appendJournal(RecordType::STROKE_SAMPLES, encodeStrokeSamples(scratchBatchFiltered_));
        if (jrc != ES_OK) {
            return jrc;
        }

        scratchBrushSamples_.clear();
        scratchBrushSamples_.reserve(scratchBatchFiltered_.size());
        for (const StrokeSample& s : scratchBatchFiltered_) {
            scratchBrushSamples_.push_back(toBrushSample(s));
        }

        scratchCommitted_.clear();
        strokeBuilder_.add(scratchBrushSamples_.data(), static_cast<int>(scratchBrushSamples_.size()),
                           scratchCommitted_, strokeProvisionalDabs_);

        if (!scratchCommitted_.empty()) {
            if (strokeIsDirect_) {
                ensureSelectionTilesForDabs(scratchCommitted_.data(), static_cast<int>(scratchCommitted_.size()));
                backend_->stampDirect(scratchCommitted_.data(), static_cast<int>(scratchCommitted_.size()), DirectParams{strokeSmudgeStrength_});
                directStampedCount_ += scratchCommitted_.size();
                const CanvasRect addedRect = computeDabBounds(scratchCommitted_.data(), static_cast<int>(scratchCommitted_.size()));
                strokeBounds_ = unionRect(strokeBounds_, addedRect);
                strokeFrameDirty_ = unionRect(strokeFrameDirty_, addedRect);
                finalDirtyRect_ = unionRect(finalDirtyRect_, addedRect);
            } else {
                scratchSymDabs_.clear();
                expandSymmetryDabs(scratchCommitted_, strokeSymmetry_, scratchSymDabs_);
                strokePendingWetDabs_.insert(strokePendingWetDabs_.end(), scratchSymDabs_.begin(), scratchSymDabs_.end());
                const CanvasRect addedRect = computeDabBounds(scratchSymDabs_.data(), static_cast<int>(scratchSymDabs_.size()));
                strokeBounds_ = unionRect(strokeBounds_, addedRect);
                strokeFrameDirty_ = unionRect(strokeFrameDirty_, addedRect);
                finalDirtyRect_ = unionRect(finalDirtyRect_, addedRect);
            }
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
    const CanvasRect dirtyBounds = strokeBounds_;
    if (backendReady() && !dirtyBounds.empty()) {
        if (strokeIsDirect_) {
            restoreActiveTilesInRect(dirtyBounds);
        } else {
            backend_->clearWet(dirtyBounds);
        }
        if (finalMode_) {
            updateFinalTilesForRect(dirtyBounds);
        }
    }
    input_.end();
    endSelectionPaint();
    strokeActive_ = false;
    strokeTargetMask_ = false;
    strokeDeferred_ = false;
    strokeIsDirect_ = false;
    strokeQuickShapeApplied_ = false;
    directStampedCount_ = 0;
    strokePresentedAnyFrame_ = false;
    strokePendingWetDabs_.clear();
    strokeWetDabs_.clear();
    postStrokeDirty_ = CanvasRect{};
    strokeProvisionalDabs_.clear();
    strokeBrushSamples_.clear();
    strokeBounds_ = CanvasRect{};
    strokeFrameDirty_ = CanvasRect{};
    strokePrevScreenOnlyBounds_ = CanvasRect{};
    finalDirtyRect_ = CanvasRect{};
}

int Engine::cancelStroke() {
    if (!docOpen_ || !backendReady() || !strokeActive_) {
        return ES_ERR_STATE;
    }

    collectFrameReadbacks();

    std::uint64_t seq = 0;
    const int jrc = appendJournal(RecordType::STROKE_CANCEL, encodeEmptyRecordPayload(), &seq);
    if (jrc != ES_OK) {
        return jrc;
    }
    lastCompletedSeq_ = seq;

    const CanvasRect dirtyBounds = strokeBounds_;
    if (!dirtyBounds.empty()) {
        if (strokeIsDirect_) {
            restoreActiveTilesInRect(dirtyBounds);
        } else {
            backend_->clearWet(dirtyBounds);
        }
        if (finalMode_) {
            updateFinalTilesForRect(dirtyBounds);
        }
    }
    input_.end();
    endSelectionPaint();
    strokeActive_ = false;
    strokeTargetMask_ = false;
    strokeDeferred_ = false;
    strokeIsDirect_ = false;
    strokeQuickShapeApplied_ = false;
    directStampedCount_ = 0;
    strokePresentedAnyFrame_ = false;
    strokePendingWetDabs_.clear();
    strokeWetDabs_.clear();
    postStrokeDirty_ = CanvasRect{};
    strokeProvisionalDabs_.clear();
    strokeBrushSamples_.clear();
    strokeBounds_ = CanvasRect{};
    strokeFrameDirty_ = CanvasRect{};
    strokePrevScreenOnlyBounds_ = CanvasRect{};
    finalDirtyRect_ = CanvasRect{};
    return ES_OK;
}

// Agrégats du trait terminé, en entiers : pression en millièmes, positions au seizième de pixel, temps en microsecondes.
StrokeEndPayload Engine::finishStrokeMeta() {
    StrokeEndPayload out;
    if (!journal_.hasProvenanceChain()) {
        return out;
    }
    const auto now = std::chrono::steady_clock::now();
    const auto elapsedMs = [](std::chrono::steady_clock::time_point from, std::chrono::steady_clock::time_point to) {
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(to - from).count();
        return static_cast<std::uint32_t>(std::clamp<std::int64_t>(ms, 0, std::numeric_limits<std::uint32_t>::max()));
    };
    out.monoDurationMs = strokeMeta_.monoDurationMs != 0 ? strokeMeta_.monoDurationMs : elapsedMs(strokeBeganAt_, now);
    out.interStrokePauseMs = strokeMeta_.interStrokePauseMs;
    if (out.interStrokePauseMs == 0 && hasLastStrokeEnd_) {
        out.interStrokePauseMs = elapsedMs(lastStrokeEndedAt_, strokeBeganAt_);
    }
    lastStrokeEndedAt_ = now;
    hasLastStrokeEnd_ = true;

    const std::size_t n = strokeBrushSamples_.size();
    if (n == 0) {
        return out;
    }
    const auto fixed = [](float v) {
        return static_cast<std::int64_t>(std::llround(std::clamp(v, -1.0e6f, 1.0e6f) * 16.0f));
    };
    std::uint64_t sum = 0;
    std::uint64_t sq = 0;
    std::uint64_t length16 = 0;
    std::int64_t px = 0;
    std::int64_t py = 0;
    for (std::size_t i = 0; i < n; ++i) {
        const BrushSample& s = strokeBrushSamples_[i];
        const auto p = static_cast<std::uint64_t>(std::lround(std::clamp(s.pressure, 0.0f, 1.0f) * 1000.0f));
        sum += p;
        sq += p * p;
        const std::int64_t x = fixed(s.x);
        const std::int64_t y = fixed(s.y);
        if (i != 0) {
            length16 += integerSqrt(static_cast<std::uint64_t>((x - px) * (x - px) + (y - py) * (y - py)));
        }
        px = x;
        py = y;
    }
    out.pressureMeanMilli = static_cast<std::uint16_t>((sum + n / 2u) / n);
    out.pressureM2Scaled = static_cast<std::uint32_t>((sq * n - sum * sum) / (static_cast<std::uint64_t>(n) * n));
    const double spanMs = static_cast<double>(strokeBrushSamples_.back().t) - strokeBrushSamples_.front().t;
    const auto spanUs = static_cast<std::uint64_t>(std::llround(std::clamp(spanMs, 0.0, 1.0e9) * 1000.0));
    if (spanUs != 0) {
        out.speedMeanPxS = static_cast<std::uint32_t>(std::min<std::uint64_t>(
            length16 * 62'500u / spanUs, ProvenanceKinematics::kMaxSpeedPxS));   // 1 000 000 µs / 16
    }
    return out;
}

int Engine::endStroke() {
    if (!docOpen_ || !backendReady() || !strokeActive_) {
        return ES_ERR_STATE;
    }

    collectFrameReadbacks();

    // Point de départ encore en attente (appui bref, ou doigt resté dans la zone morte) : l'émettre avant finish().
    if (!strokeQuickShapeApplied_) {
        scratchStepFiltered_.clear();
        input_.flushPending(scratchStepFiltered_);
        shading_.apply(scratchStepFiltered_);
        if (!scratchStepFiltered_.empty()) {
            const int jrc = appendJournal(RecordType::STROKE_SAMPLES, encodeStrokeSamples(scratchStepFiltered_));
            if (jrc != ES_OK) {
                return jrc;
            }
            scratchBrushSamples_.clear();
            scratchBrushSamples_.reserve(scratchStepFiltered_.size());
            for (const StrokeSample& s : scratchStepFiltered_) {
                const BrushSample bs = toBrushSample(s);
                scratchBrushSamples_.push_back(bs);
                strokeBrushSamples_.push_back(bs);
            }
            scratchCommitted_.clear();
            strokeBuilder_.add(scratchBrushSamples_.data(), static_cast<int>(scratchBrushSamples_.size()),
                               scratchCommitted_, strokeProvisionalDabs_);
        }
    }

    input_.end();
    noteSourceEdit(strokeLayerId_);

    // Forme éditée : la forme finale (après édition et contrainte) est ce qui est journalisé, pour un rejeu exact.
    if (strokeQuickShapeApplied_ && !strokeEditedShapeSamples_.empty()) {
        std::vector<StrokeSample> finalSamples;
        finalSamples.reserve(strokeEditedShapeSamples_.size());
        for (const BrushSample& b : strokeEditedShapeSamples_) {
            finalSamples.push_back(StrokeSample{b.x, b.y, b.t, b.pressure, b.tilt, b.orientation});
        }
        StrokeBeginPayload payload{};
        payload.layerId = strokeLayerId_;
        payload.preset = static_cast<std::uint8_t>(strokeBrush_);
        payload.color = strokeColor_;
        payload.opacity = strokeOpacity_;
        payload.seed = strokeSeed_;
        payload.params = strokeParams_;
        payload.symmetryMode = static_cast<std::uint8_t>(strokeSymmetry_.mode);
        payload.symmetryCx = strokeSymmetry_.cx;
        payload.symmetryCy = strokeSymmetry_.cy;
        payload.symmetryRadialCount = strokeSymmetry_.radialCount;
        payload.symmetryOrganic = strokeSymmetry_.organic;
        payload.wetMap = strokeWetMap_;
        payload.stabilization = strokeStabilization_;
        payload.selection = strokeSelection_;
        payload.targetMask = strokeTargetMask_;
        payload.tileableMode = static_cast<std::uint8_t>(tileableMode_);
        payload.wetPickup = strokeDepositsMoisture_ ? strokeWetPickup_ : 0.0f;
        payload.smudgeStrength = strokeSmudgeStrength_;
        payload.timestampMs = strokeFirstRaw_.tMs;
        payload.wetSampleX = strokeWetSampleX_;
        payload.wetSampleY = strokeWetSampleY_;
        payload.hasWetSamplePos = true;
        payload.inputSourceFlags = strokeMeta_.flags;
        payload.vectorCut = cutsVectorPaths(strokeLayerId_, strokeBrush_, strokeTargetMask_);
        strokeBrushSamples_ = strokeEditedShapeSamples_;
        int rc = appendJournal(RecordType::STROKE_CANCEL, encodeEmptyRecordPayload());
        if (rc == ES_OK) rc = appendJournal(RecordType::STROKE_BEGIN, encodeStrokeBegin(payload));
        if (rc == ES_OK) rc = appendJournal(RecordType::STROKE_SAMPLES, encodeStrokeSamples(finalSamples));
        if (rc != ES_OK) {
            return rc;
        }
    }

    scratchEndAllDabs_.clear();
    strokeBuilder_.finish(scratchEndAllDabs_);

    std::uint64_t seq = 0;
    const int jrc = appendJournal(RecordType::STROKE_END, encodeStrokeEnd(finishStrokeMeta()), &seq);
    if (jrc != ES_OK) {
        return jrc;
    }
    lastCompletedSeq_ = seq;

    scratchSymDabs_.clear();
    expandSymmetryDabs(scratchEndAllDabs_, strokeSymmetry_, scratchSymDabs_);
    const CanvasRect allBounds = computeDabBounds(scratchSymDabs_.data(), static_cast<int>(scratchSymDabs_.size()));
    // Raccordable : les tampons ont aussi débordé de l'autre côté de la toile, hors de ces rectangles recadrés.
    const CanvasRect clearRect = (tileableMode_ != 0)
        ? CanvasRect{0, 0, static_cast<int>(cfg_.canvas_w), static_cast<int>(cfg_.canvas_h)}
        : unionRect(strokeBounds_, allBounds);
    postStrokeDirty_ = strokePresentedAnyFrame_
        ? unionRect(strokeFrameDirty_, unionRect(allBounds, strokePrevScreenOnlyBounds_))
        : allBounds;
    // Toutes les tuiles du trait (symétries comprises) ont leur couverture avant la fusion finale.
    ensureSelectionTiles(allBounds);

    // Tuiles touchées, connues avant la fusion : en historique GPU, leur ancien contenu est copié dans l'atlas
    // (copie GPU, sans synchronisation) avant que commitWet ne l'écrase ; aucune relecture après le trait.
    const int strokeLayerIdxVec = findLayerIndex(strokeLayerId_);
    const bool isVectorStroke = !strokeTargetMask_ && strokeLayerIdxVec >= 0 &&
                                layers_[static_cast<std::size_t>(strokeLayerIdxVec)].isVector();
    if (isVectorStroke) {
        commitVectorStroke(clearRect);
        if (finalMode_ && !clearRect.empty()) {
            updateFinalTilesForRect(clearRect);
        }
        recomputeUndoRamBytes();
        endSelectionPaint();
        strokeActive_ = false;
        strokeTargetMask_ = false;
        strokeDeferred_ = false;
        strokeIsDirect_ = false;
        strokeQuickShapeApplied_ = false;
        directStampedCount_ = 0;
        strokePresentedAnyFrame_ = false;
        strokePendingWetDabs_.clear();
        strokeWetDabs_.clear();
        strokeProvisionalDabs_.clear();
        strokeBrushSamples_.clear();
        strokeBounds_ = CanvasRect{};
        strokeFrameDirty_ = CanvasRect{};
        strokePrevScreenOnlyBounds_ = CanvasRect{};
        finalDirtyRect_ = CanvasRect{};
        ++strokesSinceCheckpoint_;
        return ES_OK;
    }

    scratchTouchedTiles_.clear();
    if (!scratchSymDabs_.empty() && !allBounds.empty()) {
        collectTouchedTiles(scratchSymDabs_, cfg_.canvas_w, cfg_.canvas_h, scratchTouchedTiles_, tileableMode_);
    }
    const std::uint16_t touchedLid = static_cast<std::uint16_t>(strokeLayerId_);
    const bool relief = strokeUsesRelief(strokeLayerId_, strokeBrush_, strokeTargetMask_) && !scratchTouchedTiles_.empty();
    if (relief) {
        flushAndCollectReadbacks();   // le dépôt d'épaisseur lit les pixels d'avant ce trait
    }
    bool gpuHistory = false;
    if (!strokeIsDirect_ && !strokeTargetMask_ && !scratchTouchedTiles_.empty()) {
        gpuHistory = gpuHistoryUsable() && strokeLayerId_ == activeLayerId_ &&
                     gpuFreeSlots(scratchTouchedTiles_.size(), scratchGpuSlots_);
        for (std::size_t i = 0; i < scratchTouchedTiles_.size(); ++i) {
            const std::uint32_t packed = scratchTouchedTiles_[i];
            const int tx = static_cast<int>(packed & 0xFFFFu);
            const int ty = static_cast<int>(packed >> 16);
            if (gpuHistory) {
                backend_->gpuSnapshotTile(scratchGpuSlots_[i], tx, ty);
            } else {
                // Chemin de référence sur une tuile en retard dans le magasin : la relire d'abord (état d'avant ce
                // trait), avant les relectures du trait (ordre FIFO), pour que l'instantané d'historique soit juste.
                const TileKey key =
                    makeTileKey(touchedLid, static_cast<std::uint16_t>(tx), static_cast<std::uint16_t>(ty));
                if (gpuDirtyKeys_.erase(key) > 0u) {
                    enqueueTileReadback(key, 0, backend_->requestReadback(tx, ty));
                }
            }
        }
    }

    if (strokeTargetMask_) {
        if (!clearRect.empty()) {
            backend_->clearWet(clearRect);
        }
        commitMaskStroke(strokeLayerId_, scratchSymDabs_, allBounds);
    } else if (strokeIsDirect_) {
        if (strokeSymmetry_.mode == ES_SYM_NONE) {
            if (scratchEndAllDabs_.size() > directStampedCount_) {
                backend_->stampDirect(scratchEndAllDabs_.data() + directStampedCount_,
                                      static_cast<int>(scratchEndAllDabs_.size() - directStampedCount_),
                                      DirectParams{strokeSmudgeStrength_});
            }
        } else {
            restoreActiveTilesInRect(strokeBounds_);
            const int activeIdx = findLayerIndex(strokeLayerId_);
            const bool alphaLock = (activeIdx >= 0) ? layers_[static_cast<std::size_t>(activeIdx)].alpha_lock : false;
            const StrokeStyle style = makeStrokeStyle(strokeBrush_, strokeParams_, strokeColor_, strokeOpacity_, alphaLock);
            const int branches = symmetryBranchCount(strokeSymmetry_);
            std::vector<Dab> branchDabs;
            branchDabs.reserve(scratchEndAllDabs_.size());
            for (int b = 0; b < branches; ++b) {
                branchDabs.clear();
                for (const Dab& d : scratchEndAllDabs_) {
                    branchDabs.push_back(transformDabForBranch(d, strokeSymmetry_, b));
                }
                backend_->beginStroke(style);
                backend_->stampDirect(branchDabs.data(), static_cast<int>(branchDabs.size()), DirectParams{strokeSmudgeStrength_});
            }
        }
    } else {
        if (!clearRect.empty()) {
            backend_->clearWet(clearRect);
        }
        backend_->restartStrokeDabCounter();   // le rejeu numérote les tampons depuis le premier du trait
        if (!scratchSymDabs_.empty() && !allBounds.empty()) {
            backend_->stampWet(scratchSymDabs_.data(), static_cast<int>(scratchSymDabs_.size()));
            if (finalMode_) {
                strokeWetDabs_ = scratchSymDabs_;
            }
            backend_->commitWet(allBounds);
            if (!strokeWetMap_.empty()) {
                const int activeIdx = findLayerIndex(strokeLayerId_);
                const bool alphaLock = activeIdx >= 0 && layers_[static_cast<std::size_t>(activeIdx)].alpha_lock;
                stampEvolvingMix(evolvingMixDabs(scratchSymDabs_, strokeWetMap_, symmetryBranchCount(strokeSymmetry_),
                                                 strokeParams_, strokeWetPickup_, tileableMode_),
                                 symmetryBranchCount(strokeSymmetry_),
                                 makeStrokeStyle(strokeBrush_, strokeParams_, strokeColor_, strokeOpacity_, alphaLock));
            } else if (strokeParams_.mixRatio > 0.0f) {
                backend_->stampDirect(scratchSymDabs_.data(), static_cast<int>(scratchSymDabs_.size()),
                                      DirectParams{strokeParams_.mixRatio});
            }
        }
    }

    if (finalMode_ && !clearRect.empty() && !activeReliefShown()) {   // relief : une seule passe, plus bas
        // La fusion est faite : ce que l'aperçu du moteur ne reproduit pas se lit dans la texture active, avant que les
        // relectures de l'historique n'entrent en file. Rien ne redessine l'écran quand celles-ci arrivent au repos.
        strokeReadsTexture_ = strokePreviewIsApproximate();
        updateFinalTilesForRect(clearRect);
        strokeReadsTexture_ = false;
    }
    if (strokeBrush_ == ES_BRUSH_CLONE && cloneSource_.active && cloneSource_.aligned) {
        if (backend_->cloneOffset(cloneOffsetX_, cloneOffsetY_)) {
            cloneOffsetSet_ = true;
        } else if (!cloneOffsetSet_ && !scratchSymDabs_.empty()) {
            cloneOffsetX_ = cloneSource_.srcX - scratchSymDabs_.front().x;
            cloneOffsetY_ = cloneSource_.srcY - scratchSymDabs_.front().y;
            cloneOffsetSet_ = true;
        }
    }

    if (!strokeTargetMask_ && !scratchSymDabs_.empty() && !allBounds.empty()) {
        // Seules les tuiles réellement touchées par un tampon sont relues et entrent dans l'historique
        // (le rectangle englobant d'une diagonale couvrirait beaucoup de tuiles intactes).
        if (gpuHistory) {
            PendingUndoEntry pending;
            pending.id = nextUndoEntryId_++;
            pending.remainingTiles = 0;
            pending.entry.tiles.reserve(scratchTouchedTiles_.size());
            for (std::size_t i = 0; i < scratchTouchedTiles_.size(); ++i) {
                const std::uint32_t packed = scratchTouchedTiles_[i];
                UndoTileSnapshot snap;
                snap.key = makeTileKey(touchedLid, static_cast<std::uint16_t>(packed & 0xFFFFu),
                                       static_cast<std::uint16_t>(packed >> 16));
                snap.kind = UndoTileSnapshot::Kind::Gpu;
                snap.gpuSlot = scratchGpuSlots_[i];
                gpuDirtyKeys_.insert(snap.key);
                pending.entry.tiles.push_back(std::move(snap));
            }
            pendingUndoEntries_.push_back(std::move(pending));
            promoteCompletedUndoEntries();   // dans l'ordre, derrière d'éventuelles entrées encore relues
        } else if (!scratchTouchedTiles_.empty()) {
            const std::uint64_t entryId = nextUndoEntryId_++;

            PendingUndoEntry pending;
            pending.id = entryId;
            pending.remainingTiles = scratchTouchedTiles_.size();
            pending.entry.tiles.reserve(scratchTouchedTiles_.size());
            if (relief) {
                const int reliefIdx = findLayerIndex(strokeLayerId_);
                depositRelief(strokeLayerId_, scratchSymDabs_,
                              makeStrokeStyle(strokeBrush_, strokeParams_, strokeColor_, strokeOpacity_,
                                              layers_[static_cast<std::size_t>(reliefIdx)].alpha_lock),
                              tileableMode_, scratchTouchedTiles_, pending.entry);
            }
            pendingUndoEntries_.push_back(std::move(pending));

            const std::uint16_t lid = static_cast<std::uint16_t>(strokeLayerId_);
            for (const std::uint32_t packed : scratchTouchedTiles_) {
                const int tx = static_cast<int>(packed & 0xFFFFu);
                const int ty = static_cast<int>(packed >> 16);
                const TileKey key = makeTileKey(lid, static_cast<std::uint16_t>(tx), static_cast<std::uint16_t>(ty));
                const ReadbackTicket ticket = backend_->requestReadback(tx, ty);
                enqueueTileReadback(key, entryId, ticket);
            }
        }
    }

    if (strokeDepositsMoisture_ && !strokeTargetMask_ && strokeOpacity_ > 0.f) {
        const double elapsed = strokeBrushSamples_.empty() ? 0.0 : strokeBrushSamples_.back().t;
        const double time = strokeFirstRaw_.tMs + elapsed;
        const float depositWet = std::clamp(std::max(strokeParams_.mixRatio, 0.5f), 0.0f, 1.0f);
        for (const std::uint32_t tile : scratchTouchedTiles_) {
            const int tx = static_cast<int>(tile & 0xFFFFu);
            const int ty = static_cast<int>(tile >> 16);
            touchWetTile(static_cast<int>(touchedLid), tx, ty, depositWet, strokeColor_, time, true);
        }
    } else if (!strokeParams_.erase && !strokeTargetMask_) {
        dryWetTiles(0.92f);
    }
    if (strokeParams_.erase) {
        clearWetTiles();
    }

    redoStack_.clear();
    recomputeUndoRamBytes();

    endSelectionPaint();
    strokeActive_ = false;
    strokeTargetMask_ = false;
    strokeDeferred_ = false;
    strokeIsDirect_ = false;
    strokeQuickShapeApplied_ = false;
    directStampedCount_ = 0;
    strokePresentedAnyFrame_ = false;
    strokePendingWetDabs_.clear();
    strokeWetDabs_.clear();
    strokeProvisionalDabs_.clear();
    strokeBrushSamples_.clear();
    strokeBounds_ = CanvasRect{};
    strokeFrameDirty_ = CanvasRect{};
    strokePrevScreenOnlyBounds_ = CanvasRect{};
    finalDirtyRect_ = CanvasRect{};
    reliefOverlayCache_.clear();
    if (finalMode_ && activeReliefShown()) {
        // L'éclairage change avec les nouvelles hauteurs, et déborde d'un pixel.
        reliefLift_ = true;
        flushAndCollectReadbacks();
        reliefLift_ = false;
        refreshReliefTiles(scratchSymDabs_);
        const CanvasRect lit{clearRect.x0 - 2, clearRect.y0 - 2, clearRect.x1 + 2, clearRect.y1 + 2};
        postStrokeDirty_ = unionRect(postStrokeDirty_, clipToCanvas(lit));
    }

    ++strokesSinceCheckpoint_;
    if (strokesSinceCheckpoint_ >= kCheckpointStrokeInterval) {
        checkpointDue_ = true;  // fait par es_idle, au calme
    }
    if (strokesSinceCheckpoint_ >= 2u * kCheckpointStrokeInterval) {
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
    // UNDO / REDO ne visent jamais un réglage de calque : une appli qui les ignore peut les avoir écrits.
    const auto top = std::find_if(srcStack.rbegin(), srcStack.rend(), [](const UndoEntry& e) {
        return e.layerChange != LayerChange::Props;
    });
    if (top == srcStack.rend()) {
        return 0;
    }
    if (top != srcStack.rbegin()) {
        std::rotate(std::prev(top.base()), top.base(), srcStack.end());
    }

    UndoEntry entry = std::move(srcStack.back());
    srcStack.pop_back();
    if (!materializeGpuEntry(entry)) {
        recomputeUndoRamBytes();
        return ES_ERR_CORRUPTED;
    }

    clearLiquifySession();
    UndoEntry inverse;
    inverse.spilled = false;
    inverse.ramBytes = 0;
    inverse.evicted = entry.evicted;
    inverse.tiles.reserve(entry.tiles.size());

    if (entry.hasCanvasResize) {
        inverse.hasCanvasResize = true;
        inverse.prevCanvasW = entry.nextCanvasW;
        inverse.prevCanvasH = entry.nextCanvasH;
        inverse.nextCanvasW = entry.prevCanvasW;
        inverse.nextCanvasH = entry.prevCanvasH;
        // Annuler rend leurs métadonnées aux calques de texte rastérisés ; rétablir les efface de nouveau.
        for (const auto& [id, meta] : entry.canvasTextMetas) {
            const int ti = findLayerIndex(id);
            if (ti >= 0) {
                LayerState& node = layers_[static_cast<std::size_t>(ti)];
                node.has_text = isUndo;
                node.text = isUndo ? meta : TextLayerMeta{};
            }
        }
        inverse.canvasTextMetas = entry.canvasTextMetas;
        cfg_.canvas_w = entry.prevCanvasW;
        cfg_.canvas_h = entry.prevCanvasH;
        tilesX_ = static_cast<std::uint16_t>((cfg_.canvas_w + kTileWidth - 1u) / kTileWidth);
        tilesY_ = static_cast<std::uint16_t>((cfg_.canvas_h + kTileHeight - 1u) / kTileHeight);
        if (backendReady()) {
            backend_->init(static_cast<int>(cfg_.canvas_w), static_cast<int>(cfg_.canvas_h));
        }
    }

    // Calques vectoriels modifiés par une opération de toile ou fusion vers le bas : restaurés hors hasCanvasResize.
    for (const auto& vb : entry.canvasVectorMetas) {
        const int vi = findLayerIndex(vb.id);
        if (vi >= 0) {
            LayerState& node = layers_[static_cast<std::size_t>(vi)];
            UndoEntry::VectorLayerBackup prev;
            prev.id = node.id;
            prev.kind = node.kind;
            prev.hasVector = node.has_vector;
            prev.data = node.vector_data;
            inverse.canvasVectorMetas.push_back(std::move(prev));
            node.kind = vb.kind;
            node.has_vector = vb.hasVector;
            node.vector_data = vb.data;
        }
    }

    // v3 : une étape « vers un nouveau calque » change la structure. Réinsertion avant les tuiles (rétablir) ;
    // retrait après les tuiles de la source (annuler).
    const bool layerStructureChanged = (entry.layerChange != LayerChange::None);
    const bool isTreeChange = (entry.layerChange == LayerChange::Structure);
    if (isTreeChange) {
        inverse.layerChange = LayerChange::Structure;
        applyTreeChange(entry.tree, inverse.tree);
    }
    const std::uint32_t changedLayerId = entry.layerState.id;
    if (entry.layerChange == LayerChange::Mask) {
        inverse.layerChange = LayerChange::Mask;
        inverse.layerState.id = changedLayerId;
    }
    if (entry.layerChange == LayerChange::Insert) {
        if (findLayerIndex(changedLayerId) >= 0) {
            recomputeUndoRamBytes();
            return ES_ERR_CORRUPTED;
        }
        const int at = std::clamp(static_cast<int>(entry.layerIndex), 0, static_cast<int>(layers_.size()));
        layers_.insert(layers_.begin() + at, entry.layerState);
        normalizeLayerTree(layers_);
        nextLayerId_ = std::max(nextLayerId_, changedLayerId + 1u);
        inverse.layerChange = LayerChange::Remove;
        inverse.layerState.id = changedLayerId;
    }

    // Mise à jour de texte ou de réglage : les tuiles reviennent plus bas, les paramètres du calque s'échangent ici.
    bool propertiesSwapped = false;
    if (changedLayerId != 0 && entry.layerChange == LayerChange::None) {
        const int pIdx = findLayerIndex(changedLayerId);
        if (pIdx >= 0) {
            LayerState& node = layers_[static_cast<std::size_t>(pIdx)];
            inverse.layerState.id = changedLayerId;
            inverse.layerState.kind = node.kind;
            inverse.layerState.has_text = node.has_text;
            inverse.layerState.text = node.text;
            inverse.layerState.has_adjust = node.has_adjust;
            inverse.layerState.adjust = node.adjust;
            inverse.layerState.has_vector = node.has_vector;
            inverse.layerState.vector_data = node.vector_data;
            if (entry.layerState.has_vector || node.has_vector || entry.layerState.kind == kNodeVector ||
                node.kind == kNodeVector) {
                node.kind = entry.layerState.kind;
                node.has_vector = entry.layerState.has_vector;
                node.vector_data = entry.layerState.vector_data;
            }
            node.has_text = entry.layerState.has_text;
            node.text = entry.layerState.text;
            node.has_adjust = entry.layerState.has_adjust;
            node.adjust = entry.layerState.adjust;
            propertiesSwapped = true;
        }
    }

    // Drapeaux des masques d'avant l'étape.
    for (const MaskProps& props : entry.maskProps) {
        const int idx = findLayerIndex(props.id);
        if (idx < 0) {
            continue;
        }
        LayerState& node = layers_[static_cast<std::size_t>(idx)];
        constexpr std::uint8_t kBits = kNodeFlagHasMask | kNodeFlagMaskEnabled;
        inverse.maskProps.push_back(
            MaskProps{node.id, static_cast<std::uint8_t>(node.group_flags & kBits), node.mask_default});
        node.group_flags = static_cast<std::uint8_t>((node.group_flags & ~kBits) | props.flags);
        node.mask_default = props.maskDefault;
    }
    std::vector<std::uint32_t> legacyMaskNodes;

    const int activeIdx = findLayerIndex(activeLayerId_);
    const int activeBaseIdx = findClipBaseIndex(activeIdx);
    const std::uint32_t activeBaseId =
        (activeBaseIdx >= 0) ? layers_[static_cast<std::size_t>(activeBaseIdx)].id : 0u;
    bool maskChanged = false;
    bool activeClipNeedsRefresh = false;
    bool rebuildBelow = false;
    bool rebuildAbove = false;
    std::vector<std::uint32_t> finalTiles;

    std::vector<std::uint8_t> restoredPixels;
    for (const auto& snap : entry.tiles) {
        const std::uint16_t lid = keyLayerId(snap.key);
        noteSourceEdit(lid);
        const std::uint16_t tx = keyTx(snap.key);
        const std::uint16_t ty = keyTy(snap.key);
        const int layerIdx = findLayerIndex(lid);
        if (layerIdx < 0 && !isTreeChange) {
            continue;
        }

        // Sauvegarde l'état courant avant de restaurer l'ancien (pour redo / undo). Les tuiles d'un calque réinséré
        // n'ont pas d'inverse : l'étape inverse retire le calque entier.
        const bool legacyMask = isLayerMaskKey(snap.key);
        // Le plan hérité n'est jamais écrit : ses instantanés sont restaurés dans le masque 8 bits.
        const TileKey target = legacyMask ? (snap.key & ~kLayerMaskPlane) | kLayerMask8Plane : snap.key;
        if (!(entry.layerChange == LayerChange::Insert && lid == changedLayerId)) {
            UndoTileSnapshot currentSnap = captureSnapshotFromStore(target);
            inverse.ramBytes +=
                (currentSnap.kind == UndoTileSnapshot::Kind::Uniform) ? 4u : currentSnap.data.size();
            inverse.tiles.push_back(std::move(currentSnap));
        }

        bool isEmpty = false;
        if (!decodeSnapshotToPixels(snap, restoredPixels, isEmpty)) {
            recomputeUndoRamBytes();
            return ES_ERR_CORRUPTED;
        }

        if (legacyMask) {
            maskScratch_.assign(kMaskTileBytes, 255);
            if (!isEmpty) {
                convertLegacyMaskTile(restoredPixels.data(), maskScratch_.data());
            }
            writeMaskTile(target, maskScratch_.data(), 255);
            legacyMaskNodes.push_back(lid);
            maskChanged = true;
            continue;
        }
        storeTile(snap.key, isEmpty ? nullptr : restoredPixels.data());
        dirtyKeys_.insert(snap.key);

        if (isLayerMask8Key(snap.key)) {
            maskChanged = true;
            continue;
        }
        if (isTreeChange) {
            continue;   // calque actif et composites renvoyés en entier après la boucle
        }
        if (lid == activeLayerId_) {
            if (backendReady()) {
                backend_->uploadActiveTile(tx, ty, isEmpty ? nullptr : restoredPixels.data());
                finalTiles.push_back((static_cast<std::uint32_t>(ty) << 16) | static_cast<std::uint32_t>(tx));
            }
        } else if (layerIdx < activeIdx) {
            rebuildBelow = true;
            if (lid == activeBaseId) activeClipNeedsRefresh = true;
        } else {
            rebuildAbove = true;
            finalTiles.push_back((static_cast<std::uint32_t>(ty) << 16) | static_cast<std::uint32_t>(tx));
        }
    }

    // Les autres calques ont pu être supprimés depuis : le dernier calque de pixels reste.
    if (entry.layerChange == LayerChange::Remove && pixelLayerCount() > 1) {
        const int rIdx = findLayerIndex(changedLayerId);
        if (rIdx < 0) {
            recomputeUndoRamBytes();
            return ES_ERR_CORRUPTED;
        }
        inverse.layerChange = LayerChange::Insert;
        inverse.layerState = layers_[static_cast<std::size_t>(rIdx)];
        inverse.layerIndex = rIdx;
        // Contenu du calque retiré, gardé pour rétablir.
        for (std::uint16_t ty = 0; ty < tilesY_; ++ty) {
            for (std::uint16_t tx = 0; tx < tilesX_; ++tx) {
                const TileKey color = makeTileKey(static_cast<std::uint16_t>(changedLayerId), tx, ty);
                for (const TileKey k : {color, color | kLayerMask8Plane, color | kLayerHeightPlane}) {
                    if (tileStore_->state(k) == TileState::Empty) {
                        continue;
                    }
                    captureInto(inverse, k);
                    storeTile(k, nullptr);
                    dirtyKeys_.insert(k);
                }
            }
        }
        layers_.erase(layers_.begin() + rIdx);
        normalizeLayerTree(layers_);
        if (changedLayerId == activeLayerId_) {
            const int newActive = findPixelLayerFrom(std::max(0, std::min(rIdx - 1, static_cast<int>(layers_.size()) - 1)));
            activeLayerId_ = layers_[static_cast<std::size_t>(newActive)].id;
            if (backendReady()) {
                uploadActiveLayerToBackend(true);
            }
        }
    }

    // Instantanés hérités : l'ancien moteur ne connaissait le masque que par ses tuiles ; le drapeau suit.
    std::sort(legacyMaskNodes.begin(), legacyMaskNodes.end());
    legacyMaskNodes.erase(std::unique(legacyMaskNodes.begin(), legacyMaskNodes.end()), legacyMaskNodes.end());
    for (const std::uint32_t id : legacyMaskNodes) {
        const int idx = findLayerIndex(id);
        if (idx < 0) {
            continue;
        }
        LayerState& node = layers_[static_cast<std::size_t>(idx)];
        bool any = false;
        for (std::uint16_t ty = 0; ty < tilesY_ && !any; ++ty) {
            for (std::uint16_t tx = 0; tx < tilesX_ && !any; ++tx) {
                any = tileStore_->state(makeTileKey(static_cast<std::uint16_t>(id), tx, ty) | kLayerMask8Plane) !=
                      TileState::Empty;
            }
        }
        if (any == hasMask(node)) {
            continue;
        }
        constexpr std::uint8_t kBits = kNodeFlagHasMask | kNodeFlagMaskEnabled;
        inverse.maskProps.push_back(
            MaskProps{node.id, static_cast<std::uint8_t>(node.group_flags & kBits), node.mask_default});
        node.group_flags = static_cast<std::uint8_t>(any ? (node.group_flags | kBits) : (node.group_flags & ~kBits));
        node.mask_default = 255;
        if (inverse.layerChange == LayerChange::None && inverse.layerState.id == 0) {
            inverse.layerChange = LayerChange::Mask;
            inverse.layerState.id = node.id;
        }
    }
    refreshEditTarget();
    const bool reliefClamped = clampReliefBudget();

    if (isTreeChange && backendReady()) {
        uploadActiveLayerToBackend(true);
    }
    if (backendReady() && (entry.hasCanvasResize || layerStructureChanged || propertiesSwapped || maskChanged || !entry.maskProps.empty() || reliefClamped || hasGroups())) {
        if (entry.hasCanvasResize) {
            uploadActiveLayerToBackend(true);
        }
        syncBackendLayersAndComposites();
    } else if (backendReady()) {
        if (activeClipNeedsRefresh) syncActiveClipBase();
        if (rebuildBelow) {
            rebuildComposite(RenderBackend::Composite::Below);
        }
        if (finalMode_) {
            if (rebuildBelow) {
                updateFinalTilesForRect(
                    CanvasRect{0, 0, static_cast<int>(cfg_.canvas_w), static_cast<int>(cfg_.canvas_h)});
            } else if (!finalTiles.empty()) {
                std::sort(finalTiles.begin(), finalTiles.end());
                finalTiles.erase(std::unique(finalTiles.begin(), finalTiles.end()), finalTiles.end());
                for (const std::uint32_t packed : finalTiles) {
                    updateFinalTile(static_cast<int>(packed & 0xFFFFu), static_cast<int>(packed >> 16));
                }
            }
        } else if (rebuildAbove) {
            rebuildComposite(RenderBackend::Composite::Above);
        }
    }

    // Retrait d'un calque devenu le dernier : rien n'a changé, il n'y a rien à rétablir.
    const bool keptLastLayer = entry.layerChange == LayerChange::Remove && inverse.layerChange == LayerChange::None &&
                               inverse.tiles.empty() && inverse.maskProps.empty();
    if (!keptLastLayer) {
        dstStack.push_back(std::move(inverse));
    }
    enforceUndoLimits();
    return 1;
}

int Engine::undo() {
    if (!docOpen_ || strokeActive_ || transform_.active || !deferredReplay_.empty()) {
        return ES_ERR_STATE;
    }
    const int fast = tryGpuUndoRedo(true);
    if (fast >= 0) {
        return fast;
    }
    flushAndCollectReadbacks();
    dropStalePropsSteps(true);
    if (undoStack_.empty()) {
        return 0;
    }
    if (undoStack_.back().layerChange == LayerChange::Props) {
        return undoRedoProps(true);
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
    if (!docOpen_ || strokeActive_ || transform_.active || !deferredReplay_.empty()) {
        return ES_ERR_STATE;
    }
    const int fast = tryGpuUndoRedo(false);
    if (fast >= 0) {
        return fast;
    }
    flushAndCollectReadbacks();
    dropStalePropsSteps(false);
    if (redoStack_.empty()) {
        return 0;
    }
    if (redoStack_.back().layerChange == LayerChange::Props) {
        return undoRedoProps(false);
    }
    const bool needsCheckpoint =
        redoStack_.back().persistedBeforeCheckpoint && isUndoEntryPersistableInState(redoStack_.back());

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
    if (rc == 1 && !undoStack_.empty()) {
        undoStack_.back().persistedBeforeCheckpoint = false;
    }
    // Pour les étapes de pixels/masque représentables dans state.bin, un point de reprise immédiat évite qu'un arrêt
    // brutal ne rejoue REDO à vide. Les étapes structurelles (calques, texte, réglage, vectoriel) ne le déclenchent
    // pas : sinon runCheckpointInternal() tronquerait l'historique d'annulation (suivi à part).
    if (rc == 1 && needsCheckpoint) {
        if (runCheckpointInternal() != ES_OK) {
            checkpointDue_ = true;
        }
    }
    return rc;
}

int Engine::historyState() const noexcept {
    if (!docOpen_) {
        return ES_ERR_STATE;
    }
    // Une entrée dont les relectures ne sont pas encore arrivées est déjà annulable (undo() les attend).
    int state = 0;
    if (!undoStack_.empty() || !pendingUndoEntries_.empty()) {
        state |= ES_HISTORY_CAN_UNDO;
    }
    if (!redoStack_.empty()) {
        state |= ES_HISTORY_CAN_REDO;
    }
    return state;
}

std::uint64_t Engine::historyTopId() const noexcept {
    if (!docOpen_) {
        return 0;
    }
    // Une entrée encore en relecture passera au sommet de la pile : c'est déjà elle que undo() retirerait.
    if (!pendingUndoEntries_.empty()) {
        return pendingUndoEntries_.back().entry.stepId;
    }
    return undoStack_.empty() ? 0 : undoStack_.back().stepId;
}

int Engine::replaySingleStroke(const StrokeBeginPayload& beginData, const std::vector<StrokeSample>& samples) {
    const ReplayScope replayScope(replaying_);
    const int layerIdx = findLayerIndex(beginData.layerId);
    if (layerIdx < 0 || (beginData.targetMask && !hasMask(layers_[static_cast<std::size_t>(layerIdx)]))) {
        return ES_ERR_CORRUPTED;
    }
    if (beginData.targetMask) {
        flushAndCollectReadbacks();   // la texture active va recevoir le masque : plus rien à y relire
    } else if (activeLayerId_ != beginData.layerId) {
        activeLayerId_ = beginData.layerId;
        uploadActiveLayerToBackend(true);
    }

    const int prevTileableMode = backend_->tileableMode();
    backend_->setActiveLayerId(static_cast<int>(beginData.layerId));
    backend_->setExtendedBrushDynamics(beginData.params, beginData.seed);
    backend_->setTileableMode(static_cast<int>(beginData.tileableMode));

    const bool isCloneBrush = (beginData.preset == ES_BRUSH_CLONE) && !beginData.targetMask;
    backend_->setCloneActiveBrush(isCloneBrush);
    if (isCloneBrush && cloneSource_.active) {
        backend_->setCloneSource(cloneSource_.srcX, cloneSource_.srcY, cloneSource_.layerId, cloneSource_.aligned);
        if (cloneSource_.aligned && cloneOffsetSet_) {
            backend_->setCloneOffset(cloneOffsetX_, cloneOffsetY_);
        }
        populateCloneSourceTiles();
    } else {
        backend_->clearCloneSource();
        backend_->clearCloneSourceTiles();
    }

    std::vector<BrushSample> brushSamples;
    brushSamples.reserve(samples.size());
    for (const StrokeSample& s : samples) {
        brushSamples.push_back(toBrushSample(s));
    }

    // Mêmes conditions qu'en direct (beginStroke) : l'état humide unifié du moteur doit être identique après le rejeu.
    const bool depositsMoisture = std::isfinite(beginData.wetPickup) && beginData.wetPickup > 0.0f &&
                                  !beginData.params.erase && beginData.preset != ES_BRUSH_SMUDGE &&
                                  !beginData.targetMask;
    if (depositsMoisture && (beginData.hasWetSamplePos || !brushSamples.empty())) {
        const float sx = beginData.hasWetSamplePos ? beginData.wetSampleX : brushSamples.front().x;
        const float sy = beginData.hasWetSamplePos ? beginData.wetSampleY : brushSamples.front().y;
        sampleWetPickupAt(static_cast<int>(beginData.layerId), sx, sy,
                          beginData.params.baseRadius, beginData.timestampMs, nullptr);
    }

    const SymmetryOptions sym = symmetryOf(beginData);

    if (!beginData.targetMask && layers_[static_cast<std::size_t>(layerIdx)].isVector()) {
        applyVectorStroke(beginData.layerId, brushSamples, beginData.preset, beginData.params,
                          beginData.color, beginData.opacity, sym, beginData.vectorCut, true, backendReady());
        backend_->setTileableMode(prevTileableMode);
        recomputeUndoRamBytes();
        ++strokesSinceCheckpoint_;
        return ES_OK;
    }

    const std::vector<Dab> allDabs = buildStroke(
        beginData.params, beginData.seed, brushSamples.data(), static_cast<int>(brushSamples.size()));

    std::vector<Dab> symDabs;
    expandSymmetryDabs(allDabs, sym, symDabs);

    const CanvasRect allBounds =
        computeDabBoundsForMode(symDabs.data(), static_cast<int>(symDabs.size()), beginData.tileableMode);
    std::vector<std::uint32_t> touched;
    UndoEntry reliefEntry;
    if (!symDabs.empty() && !allBounds.empty()) {
        const bool alphaLock = !beginData.targetMask && layers_[static_cast<std::size_t>(layerIdx)].alpha_lock;
        StrokeStyle style = makeStrokeStyle(
            beginData.preset, beginData.params, beginData.color, beginData.opacity, alphaLock);

        const bool relief = strokeUsesRelief(beginData.layerId, beginData.preset, beginData.targetMask);
        if (relief) {
            flushAndCollectReadbacks();   // le dépôt d'épaisseur lit les pixels d'avant ce trait
        }

        // Peindre dans la sélection : la description vient du STROKE_BEGIN lui-même (v6), le rejeu est autonome.
        endSelectionPaint();
        if (!beginData.selection.whole) {
            beginSelectionPaint(beginData.selection);
            ensureSelectionTiles(allBounds);
        }

        if (beginData.targetMask) {
            backend_->beginStroke(makeMaskStrokeStyle(style));
            commitMaskStroke(beginData.layerId, symDabs, allBounds);
        } else if (beginData.preset == ES_BRUSH_SMUDGE) {
            if (sym.mode == ES_SYM_NONE) {
                backend_->beginStroke(style);
                backend_->stampDirect(allDabs.data(), static_cast<int>(allDabs.size()), DirectParams{beginData.smudgeStrength});
            } else {
                const int branches = symmetryBranchCount(sym);
                std::vector<Dab> branchDabs;
                branchDabs.reserve(allDabs.size());
                for (int b = 0; b < branches; ++b) {
                    branchDabs.clear();
                    for (const Dab& d : allDabs) {
                        branchDabs.push_back(transformDabForBranch(d, sym, b));
                    }
                    backend_->beginStroke(style);
                    backend_->stampDirect(branchDabs.data(), static_cast<int>(branchDabs.size()), DirectParams{beginData.smudgeStrength});
                }
            }
        } else {
            backend_->beginStroke(style);
            backend_->stampWet(symDabs.data(), static_cast<int>(symDabs.size()));
            backend_->commitWet(allBounds);
            if (!beginData.wetMap.empty()) {
                stampEvolvingMix(evolvingMixDabs(symDabs, beginData.wetMap, symmetryBranchCount(sym), beginData.params,
                                                 beginData.wetPickup, beginData.tileableMode),
                                 symmetryBranchCount(sym), style);
            } else if (beginData.params.mixRatio > 0.0f) {
                backend_->stampDirect(symDabs.data(), static_cast<int>(symDabs.size()),
                                      DirectParams{beginData.params.mixRatio});
            }
        }
        // La sélection du trait borne aussi l'épaisseur : elle reste active jusqu'après le dépôt.
        std::vector<std::uint32_t> reliefTiles;
        if (relief) {
            collectTouchedTiles(symDabs, cfg_.canvas_w, cfg_.canvas_h, reliefTiles, beginData.tileableMode);
        }
        if (!reliefTiles.empty()) {
            // Aucune relecture de ce trait n'est encore demandée : le magasin porte l'état d'avant.
            depositRelief(beginData.layerId, symDabs, style, static_cast<int>(beginData.tileableMode), reliefTiles,
                          reliefEntry);
        }
        endSelectionPaint();

        if (beginData.preset == ES_BRUSH_CLONE && cloneSource_.active && cloneSource_.aligned) {
            if (backend_->cloneOffset(cloneOffsetX_, cloneOffsetY_)) {
                cloneOffsetSet_ = true;
            } else if (!cloneOffsetSet_) {
                cloneOffsetX_ = cloneSource_.srcX - symDabs.front().x;
                cloneOffsetY_ = cloneSource_.srcY - symDabs.front().y;
                cloneOffsetSet_ = true;
            }
        }

        collectTouchedTiles(symDabs, cfg_.canvas_w, cfg_.canvas_h, touched, beginData.tileableMode);
        if (!beginData.targetMask && !touched.empty()) {
            const std::uint64_t entryId = nextUndoEntryId_++;
            PendingUndoEntry pending;
            pending.id = entryId;
            pending.remainingTiles = touched.size();
            pending.entry.tiles.reserve(touched.size() + reliefEntry.tiles.size());
            for (UndoTileSnapshot& snap : reliefEntry.tiles) pending.entry.tiles.push_back(std::move(snap));
            pending.entry.ramBytes += reliefEntry.ramBytes;
            pendingUndoEntries_.push_back(std::move(pending));

            const std::uint16_t lid = static_cast<std::uint16_t>(beginData.layerId);
            for (const std::uint32_t packed : touched) {
                const int tx = static_cast<int>(packed & 0xFFFFu);
                const int ty = static_cast<int>(packed >> 16);
                const TileKey key = makeTileKey(lid, static_cast<std::uint16_t>(tx), static_cast<std::uint16_t>(ty));
                const ReadbackTicket ticket = backend_->requestReadback(tx, ty);
                enqueueTileReadback(key, entryId, ticket);
            }
            collectReadyReadbacks();
            finishSnapshotWorker();
        }
    }

    if (!beginData.targetMask) {
        if (depositsMoisture && beginData.opacity > 0.0f) {
            const double elapsed = brushSamples.empty() ? 0.0 : static_cast<double>(brushSamples.back().t);
            const double time = beginData.timestampMs + elapsed;
            const float depositWet = std::clamp(std::max(beginData.params.mixRatio, 0.5f), 0.0f, 1.0f);
            for (const std::uint32_t packed : touched) {
                const int tx = static_cast<int>(packed & 0xFFFFu);
                const int ty = static_cast<int>(packed >> 16);
                touchWetTile(static_cast<int>(beginData.layerId), tx, ty, depositWet, beginData.color, time, true);
            }
        } else if (!beginData.params.erase) {
            dryWetTiles(0.92f);
        }
        if (beginData.params.erase) {
            clearWetTiles();
        }
    }

    backend_->setTileableMode(prevTileableMode);
    redoStack_.clear();
    recomputeUndoRamBytes();
    ++strokesSinceCheckpoint_;
    return ES_OK;
}

int Engine::replaySingleRecord(const JournalRecord& rec, bool& inStroke,
                               StrokeBeginPayload& strokeBegin,
                               std::vector<StrokeSample>& strokeSamples,
                               bool& outStepCompleted) {
    outStepCompleted = false;
    auto discardOpenStroke = [&]() {
        inStroke = false;
        strokeSamples.clear();
    };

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
            PropsMarkRecord mark;
            if (decodePropsMark(rec.payload, mark)) {
                flushAndCollectReadbacks();
                applyPropsMark(mark);
                lastCompletedSeq_ = rec.seq;
            }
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
        StrokeEndPayload end;
        if (!decodeStrokeEnd(rec.payload, end)) {
            return ES_ERR_CORRUPTED;
        }
        if (inStroke) {
            const int rc = replaySingleStroke(strokeBegin, strokeSamples);
            if (rc != ES_OK) {
                return rc;
            }
            discardOpenStroke();
            outStepCompleted = true;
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
        outStepCompleted = true;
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
        outStepCompleted = true;
        break;
    }
    case RecordType::LAYER_OP: {
        LayerOpPayload op{};
        if (!decodeLayerOp(rec.payload, op)) {
            return ES_ERR_CORRUPTED;
        }
        discardOpenStroke();
        flushAndCollectReadbacks();
        const std::uint32_t previousActive = activeLayerId_;
        const int rc = applyLayerOp(op, false);
        if (rc != ES_OK) {
            return rc;
        }
        if ((op.op == LayerOpKind::Remove || op.op == LayerOpKind::SetActive || activeLayerId_ != previousActive) &&
            backendReady()) {
            uploadActiveLayerToBackend(true);
        }
        lastCompletedSeq_ = rec.seq;
        outStepCompleted = true;
        break;
    }
    case RecordType::FILL: {
        FillPayload fp{};
        if (!decodeFill(rec.payload, fp)) {
            return ES_ERR_CORRUPTED;
        }
        discardOpenStroke();
        flushAndCollectReadbacks();
        const int rc = executeFill(fp.layerId, fp.cx, fp.cy, fp.argb, fp.tolerance,
                                   fp.gapPx, fp.referenceAll, true, backendReady(), fp.selection, fp.targetMask,
                                   fp.underPx);
        if (rc != ES_OK) {
            return rc;
        }
        lastCompletedSeq_ = rec.seq;
        outStepCompleted = true;
        break;
    }
    case RecordType::SELECTION_ERASE: {
        SelectionEraseRecord sr{};
        if (!decodeSelectionErase(rec.payload, sr)) {
            return ES_ERR_CORRUPTED;
        }
        discardOpenStroke();
        flushAndCollectReadbacks();
        const int rc = executeSelectionErase(sr.layerId, sr.selection, backendReady(), sr.targetMask);
        if (rc != ES_OK) {
            return rc;
        }
        lastCompletedSeq_ = rec.seq;
        outStepCompleted = true;
        break;
    }
    case RecordType::SELECTION_TO_LAYER: {
        SelectionToLayerRecord sr{};
        if (!decodeSelectionToLayer(rec.payload, sr)) {
            return ES_ERR_CORRUPTED;
        }
        discardOpenStroke();
        flushAndCollectReadbacks();
        const int rc = executeSelectionToLayer(sr.layerId, sr.newLayerId, sr.cut, sr.selection, backendReady());
        if (rc != ES_OK) {
            return rc;
        }
        if (hasGroups()) {
            placeBesideSource(sr.newLayerId, sr.layerId);
        }
        lastCompletedSeq_ = rec.seq;
        outStepCompleted = true;
        break;
    }
    case RecordType::TRANSFORM: {
        TransformRecord tr{};
        if (!decodeTransform(rec.payload, tr)) {
            return ES_ERR_CORRUPTED;
        }
        discardOpenStroke();
        flushAndCollectReadbacks();
        const int rc = executeTransform(tr.layerId, affineFromFloats(tr.m), tr.selection, backendReady(), nullptr,
                                        tr.withMask);
        if (rc != ES_OK) {
            return rc;
        }
        lastCompletedSeq_ = rec.seq;
        outStepCompleted = true;
        break;
    }
    case RecordType::SELECTIVE_UNDO: {
        SelectiveUndoRecord sur{};
        if (!decodeSelectiveUndo(rec.payload, sur)) {
            return ES_ERR_CORRUPTED;
        }
        discardOpenStroke();
        flushAndCollectReadbacks();
        const int rc = executeSelectiveUndo(sur, backendReady());
        if (rc != ES_OK) {
            return rc;
        }
        lastCompletedSeq_ = rec.seq;
        outStepCompleted = true;
        break;
    }
    case RecordType::FORK_LAYER: {
        ForkLayerRecord flr{};
        if (!decodeForkLayer(rec.payload, flr)) {
            return ES_ERR_CORRUPTED;
        }
        discardOpenStroke();
        flushAndCollectReadbacks();
        const int rc = executeForkLayer(flr, backendReady());
        if (rc != ES_OK) {
            return rc;
        }
        lastCompletedSeq_ = rec.seq;
        outStepCompleted = true;
        break;
    }
    case RecordType::LAYER_EXTRA: {
        LayerExtraRecord ler{};
        if (!decodeLayerExtra(rec.payload, ler)) {
            return ES_ERR_CORRUPTED;
        }
        discardOpenStroke();
        flushAndCollectReadbacks();
        const int rc = executeLayerExtra(ler, backendReady());
        if (rc != ES_OK) {
            return rc;
        }
        lastCompletedSeq_ = rec.seq;
        outStepCompleted = true;
        break;
    }
    case RecordType::ADJUST_COLOR: {
        AdjustColorRecord acr{};
        if (!decodeAdjustColor(rec.payload, acr)) {
            return ES_ERR_CORRUPTED;
        }
        discardOpenStroke();
        flushAndCollectReadbacks();
        const int rc = executeAdjustColor(acr, backendReady());
        if (rc != ES_OK) {
            return rc;
        }
        lastCompletedSeq_ = rec.seq;
        outStepCompleted = true;
        break;
    }
    case RecordType::GRADIENT: {
        GradientRecord gr{};
        if (!decodeGradient(rec.payload, gr)) {
            return ES_ERR_CORRUPTED;
        }
        discardOpenStroke();
        flushAndCollectReadbacks();
        const int rc = executeGradient(gr, backendReady());
        if (rc != ES_OK) {
            return rc;
        }
        lastCompletedSeq_ = rec.seq;
        outStepCompleted = true;
        break;
    }
    case RecordType::PATTERN: {
        PatternRecord pr{};
        if (!decodePattern(rec.payload, pr)) {
            return ES_ERR_CORRUPTED;
        }
        discardOpenStroke();
        flushAndCollectReadbacks();
        const int rc = executePattern(pr, backendReady());
        if (rc != ES_OK) {
            return rc;
        }
        lastCompletedSeq_ = rec.seq;
        outStepCompleted = true;
        break;
    }
    case RecordType::TEXT: {
        TextRecord tr{};
        if (!decodeText(rec.payload, tr)) {
            return ES_ERR_CORRUPTED;
        }
        discardOpenStroke();
        flushAndCollectReadbacks();
        const int rc = executeText(tr, backendReady());
        if (rc != ES_OK) {
            return rc;
        }
        lastCompletedSeq_ = rec.seq;
        outStepCompleted = true;
        break;
    }
    case RecordType::LIQUIFY: {
        LiquifyRecord lr{};
        if (!decodeLiquify(rec.payload, lr)) {
            return ES_ERR_CORRUPTED;
        }
        discardOpenStroke();
        flushAndCollectReadbacks();
        const int rc = executeLiquify(lr, true, backendReady());
        if (rc != ES_OK) {
            return rc;
        }
        lastCompletedSeq_ = rec.seq;
        outStepCompleted = true;
        break;
    }
    case RecordType::ADJUST_V2: {
        AdjustV2Record ar{};
        if (!decodeAdjustV2(rec.payload, ar)) {
            return ES_ERR_CORRUPTED;
        }
        discardOpenStroke();
        flushAndCollectReadbacks();
        const int rc = executeAdjustV2(ar, true, backendReady());
        if (rc != ES_OK) {
            return rc;
        }
        lastCompletedSeq_ = rec.seq;
        outStepCompleted = true;
        break;
    }
    case RecordType::TEXT_LAYER: {
        TextLayerRecord tlr{};
        if (!decodeTextLayer(rec.payload, tlr)) {
            return ES_ERR_CORRUPTED;
        }
        discardOpenStroke();
        flushAndCollectReadbacks();
        const int rc = executeTextLayer(tlr, true, backendReady());
        if (rc != ES_OK) {
            return rc;
        }
        lastCompletedSeq_ = rec.seq;
        outStepCompleted = true;
        break;
    }
    case RecordType::CANVAS_OP: {
        CanvasOpRecord cor{};
        if (!decodeCanvasOp(rec.payload, cor)) {
            return ES_ERR_CORRUPTED;
        }
        discardOpenStroke();
        flushAndCollectReadbacks();
        const int rc = executeCanvasOp(cor, true, backendReady());
        if (rc != ES_OK) {
            return rc;
        }
        lastCompletedSeq_ = rec.seq;
        outStepCompleted = true;
        break;
    }
    case RecordType::CLONE_SOURCE: {
        CloneSourceRecord csr{};
        if (!decodeCloneSource(rec.payload, csr)) {
            return ES_ERR_CORRUPTED;
        }
        cloneSource_ = csr;
        cloneOffsetSet_ = false;
        cloneOffsetX_ = 0.0f;
        cloneOffsetY_ = 0.0f;
        if (backendReady()) {
            if (csr.active) {
                backend_->setCloneSource(csr.srcX, csr.srcY, csr.layerId, csr.aligned);
            } else {
                backend_->clearCloneSource();
            }
        }
        lastCompletedSeq_ = rec.seq;
        outStepCompleted = false;
        break;
    }
    case RecordType::ADJUST_LAYER: {
        AdjustLayerRecord alr{};
        if (!decodeAdjustLayer(rec.payload, alr)) {
            return ES_ERR_CORRUPTED;
        }
        discardOpenStroke();
        flushAndCollectReadbacks();
        const int rc = executeAdjustLayer(alr, true, backendReady());
        if (rc != ES_OK) {
            return rc;
        }
        lastCompletedSeq_ = rec.seq;
        outStepCompleted = true;
        break;
    }
    case RecordType::VECTOR_OP: {
        VectorOpRecord vor{};
        if (!decodeVectorOp(rec.payload, vor)) {
            return ES_ERR_CORRUPTED;
        }
        discardOpenStroke();
        flushAndCollectReadbacks();
        const int rc = executeVectorOp(vor, true, backendReady());
        if (rc != ES_OK) {
            return rc;
        }
        lastCompletedSeq_ = rec.seq;
        outStepCompleted = true;
        break;
    }
    case RecordType::TRANSFORM_MESH: {
        TransformMeshRecord tmr{};
        if (!decodeTransformMesh(rec.payload, tmr)) {
            return ES_ERR_CORRUPTED;
        }
        discardOpenStroke();
        flushAndCollectReadbacks();
        MeshGrid3x3 mesh{};
        for (int i = 0; i < 9; ++i) {
            mesh.x[i] = tmr.xy[i * 2 + 0];
            mesh.y[i] = tmr.xy[i * 2 + 1];
        }
        const int rc = executeTransformMesh(tmr.layerId, mesh, tmr.selection, backendReady(), nullptr, false,
                                            tmr.withMask);
        if (rc != ES_OK) {
            return rc;
        }
        lastCompletedSeq_ = rec.seq;
        outStepCompleted = true;
        break;
    }
    case RecordType::IMPORT: {
        ImportPayload imp{};
        if (!decodeImport(rec.payload, imp)) {
            return ES_ERR_CORRUPTED;
        }
        discardOpenStroke();
        flushAndCollectReadbacks();
        const int rc = replayImportRecord(imp, rec.seq);
        if (rc != ES_OK) {
            return rc;
        }
        lastCompletedSeq_ = rec.seq;
        outStepCompleted = true;
        break;
    }
    case RecordType::PROVENANCE_GENESIS:
    case RecordType::PROVENANCE_SESSION:
        // Aucun effet sur les pixels ni sur les étapes. Jamais écrits pendant un trait : celui qui serait encore ouvert
        // a été abandonné par un arrêt brutal.
        discardOpenStroke();
        lastCompletedSeq_ = rec.seq;
        break;
    default:
        break;
    }
    return ES_OK;
}

int Engine::replayJournal(const std::vector<JournalRecord>& records) {
    const ReplayScope replayScope(replaying_);
    bool inStroke = false;
    StrokeBeginPayload strokeBegin{};
    std::vector<StrokeSample> strokeSamples;

    for (const JournalRecord& rec : records) {
        bool stepCompleted = false;
        const int rc = replaySingleRecord(rec, inStroke, strokeBegin, strokeSamples, stepCompleted);
        if (rc != ES_OK) {
            return rc;
        }
    }

    // Un STROKE_BEGIN sans STROKE_END final est ignoré.
    inStroke = false;
    strokeSamples.clear();
    flushAndCollectReadbacks();
    return ES_OK;
}

int Engine::replayRecords(const std::vector<JournalRecord>& records, std::size_t begin, std::size_t end) {
    end = std::min(end, records.size());
    if (begin >= end) {
        return ES_OK;
    }
    const std::vector<JournalRecord> slice(records.begin() + static_cast<std::ptrdiff_t>(begin),
                                           records.begin() + static_cast<std::ptrdiff_t>(end));
    return replayJournal(slice);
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
    finishSnapshotWorker();

    // Assure que tout l'historique antérieur au checkpoint survit dans undo.pack.
    spillAllUndoToDisk();
    const DocStatus undoFlush = undoPack_.flush();
    if (undoFlush != DocStatus::Ok) {
        return docStatusToEs(undoFlush);
    }

    // state.bin ne sait pas porter un changement de calque : l'historique jusqu'à la dernière étape « vers un nouveau
    // calque » est abandonné (en mémoire aussi, pour que le direct et la reprise annulent la même chose).
    for (std::size_t i = undoStack_.size(); i > 0; --i) {
        const UndoEntry& entry = undoStack_[i - 1];
        if (entry.layerChange != LayerChange::Props && !isUndoEntryPersistableInState(entry)) {
            undoStack_.erase(undoStack_.begin(), undoStack_.begin() + static_cast<std::ptrdiff_t>(i));
            break;
        }
    }

    DocState nextBase = committedState_;
    nextBase.canvas_width = cfg_.canvas_w;
    nextBase.canvas_height = cfg_.canvas_h;
    nextBase.layers = layers_;
    nextBase.wet_tiles = collectWetTilesForSave();
    nextBase.has_clone_source = cloneSource_.active;
    nextBase.clone_src_x = cloneSource_.srcX;
    nextBase.clone_src_y = cloneSource_.srcY;
    nextBase.clone_layer_id = cloneSource_.layerId;
    nextBase.clone_aligned = cloneSource_.aligned;
    nextBase.clone_offset_set = cloneSource_.active && cloneOffsetSet_;
    if (nextBase.clone_offset_set) {
        nextBase.clone_offset_x = cloneOffsetX_;
        nextBase.clone_offset_y = cloneOffsetY_;
    }
    {
        std::uint32_t maxId = 0;
        for (const auto& l : layers_) {
            maxId = std::max(maxId, l.id);
        }
        // Persisté seulement s'il dépasse ce que les calques présents déduisent (calque annulé ou supprimé).
        nextBase.next_layer_id = nextLayerId_ > maxId + 1u ? nextLayerId_ : 0u;
    }
    nextBase.undo_history.clear();
    nextBase.undo_history.reserve(undoStack_.size());
    for (const auto& entry : undoStack_) {
        if (entry.evicted) continue;   // moteur d'aperçu : une variante ne reprend pas ce que le direct a évincé
        UndoEntryIndex idx;
        idx.tiles.reserve(entry.tiles.size());
        for (const auto& t : entry.tiles) {
            idx.tiles.push_back(UndoTileRef{t.key, t.coldHandle});
        }
        for (const MaskProps& props : entry.maskProps) {
            idx.tiles.push_back(UndoTileRef{
                (static_cast<TileKey>(props.id) << 32) | kMaskPropsPlane,
                static_cast<ColdHandle>(props.flags) | (static_cast<ColdHandle>(props.maskDefault) << 8)});
        }
        idx.has_canvas_resize = entry.hasCanvasResize;
        idx.prev_canvas_w = entry.prevCanvasW;
        idx.prev_canvas_h = entry.prevCanvasH;
        idx.next_canvas_w = entry.nextCanvasW;
        idx.next_canvas_h = entry.nextCanvasH;
        idx.canvas_text_metas = entry.canvasTextMetas;
        idx.has_props = entry.layerChange == LayerChange::Props;
        idx.props = entry.props;
        nextBase.undo_history.push_back(std::move(idx));
    }

    if (journal_.hasProvenanceChain()) {
        // La chaîne de state.bin ne doit pas devancer le journal sur le disque. Un échec de fdatasync n'empêche pas de
        // sauver le dessin.
        (void)journal_.sync();
        nextBase.provenance = journal_.provenanceChain();
    }

    std::vector<DirtyTile> dirtyTiles;
    dirtyTiles.reserve(dirtyKeys_.size());
    for (const TileKey key : dirtyKeys_) {
        if (tileStore_->state(key) == TileState::Empty) {
            nextBase.tile_index.erase(key);
            continue;
        }
        tileStore_->read(key, scratchTileA_.data());
        const std::size_t rawBytes = tileBytes(key);
        const int maxCompressed = static_cast<int>(std::min(CompressedArena::kClassSizes[4], rawBytes - 1u));
        const int compressedSize = LZ4_compress_default(
            reinterpret_cast<const char*>(scratchTileA_.data()),
            reinterpret_cast<char*>(scratchCompress_.data()),
            static_cast<int>(rawBytes),
            maxCompressed);

        DirtyTile dt;
        dt.key = key;
        if (compressedSize > 0) {
            dt.block.assign(scratchCompress_.data(), scratchCompress_.data() + compressedSize);
        } else {
            dt.block.assign(scratchTileA_.data(), scratchTileA_.data() + rawBytes);
        }
        dirtyTiles.push_back(std::move(dt));
    }

    // Même instance d'écriture que le magasin de tuiles : un seul écrivain sur tiles.pack.
    DocState newCommitted;
    const DocStatus ckStatus = Checkpointer::run(
        tilesPack_, docDir_, nextBase, lastCompletedSeq_, dirtyTiles, newCommitted);

    if (ckStatus != DocStatus::Ok) {
        return docStatusToEs(ckStatus);
    }

    committedState_ = std::move(newCommitted);
    for (auto& entry : redoStack_) {
        entry.persistedBeforeCheckpoint = true;
    }
    ::unlink(detail::joinPath(docDir_, kWetTilesFileName).c_str());
    checkpointDue_ = false;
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
    historyPreview_.reset();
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
    backend_->setReadbackRingSize(static_cast<int>(pboRing_));
    backend_->setGpuSnapshotCapacity(static_cast<int>(gpuUndoTiles_));
    if (!backend_->init(static_cast<int>(cfg_.canvas_w), static_cast<int>(cfg_.canvas_h))) {
        return ES_ERR_STATE;
    }
    glInitDone_ = true;
    maskSurfaceLive_ = false;   // contexte neuf : la texture active repart en pixels
    for (const auto& [id, tip] : brushTips_) {
        (void)backend_->registerBitmapTip(id, tip->alpha.data(), tip->w, tip->h);   // avant tout rejeu du journal
    }
    backend_->setPresentOptions(presentOptions_);
    backend_->setTileableMode(tileableMode_);
    if (cloneSource_.active) {
        backend_->setCloneSource(cloneSource_.srcX, cloneSource_.srcY,
                                 cloneSource_.layerId, cloneSource_.aligned);
        if (cloneOffsetSet_) {
            backend_->setCloneOffset(cloneOffsetX_, cloneOffsetY_);
        }
    } else {
        backend_->clearCloneSource();
    }
    if (docOpen_) {
        uploadActiveLayerToBackend(false);
        if (deferredReplay_.empty()) {
            syncBackendLayersAndComposites();
        } else {
            syncActiveClipBase();  // les composites ne servent qu'après le rejeu
        }
        if (!deferredReplay_.empty()) {
            const std::vector<JournalRecord> toReplay = std::move(deferredReplay_);
            deferredReplay_.clear();
            const int rc = replayJournal(toReplay);
            if (rc != ES_OK) {
                return rc;
            }
            finishReplay();
            uploadActiveLayerToBackend(true);
            syncBackendLayersAndComposites();
        }
        if (transform_.active) {
            transformSetupPreview();   // contexte recréé : aperçu et tuiles vidées sont à renvoyer
        }
        // Contexte recréé : la texture du voile hors sélection est à renvoyer.
        veilBackendOn_ = false;
        veilHasDesc_ = false;
        refreshSelectionVeil(true);
        if (transform_.active) {
            veilFollowTransform();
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
        discardLiquifyPreview();
        if (backendReady()) {
            flushAndCollectReadbacks();
            leaveMaskSurface();
            (void)materializeAllGpuHistory();   // l'atlas d'historique est perdu avec le contexte GL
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

bool Engine::renderFront(const float viewCanvasToScreen[9], const es_raw_sample* predicted, int n,
                         float* outTip) {
    if (!docOpen_ || viewCanvasToScreen == nullptr || !backendReady()) {
        return false;
    }
    for (int i = 0; i < 9; ++i) {
        if (!std::isfinite(viewCanvasToScreen[i])) {
            return false;
        }
    }

    collectFrameReadbacks();
    flushPendingWetDabs();

    scratchRawScreen_.clear();
    scratchScreenOnly_.clear();
    if (strokeActive_ && !strokeIsDirect_ && !strokeDeferred_) {
        scratchRawScreen_ = strokeProvisionalDabs_;
        // Prédiction ignorée quand la pointe ne doit pas suivre le doigt : forme reconnue, corde tirée.
        const bool usePrediction =
            predicted != nullptr && n > 0 && !strokeQuickShapeApplied_ && input_.stringPullDp() <= 0.0f;
        bool previewProduced = false;
        if (usePrediction) {
            scratchRawPredicted_.clear();
            scratchRawPredicted_.reserve(static_cast<std::size_t>(n));
            for (int i = 0; i < n; ++i) {
                if (isFiniteRawSample(predicted[i])) {
                    scratchRawPredicted_.push_back(toInternalRaw(predicted[i]));
                }
            }
            input_.preview(scratchRawPredicted_.data(),
                           static_cast<int>(scratchRawPredicted_.size()),
                           scratchPreviewFiltered_);
            if (!scratchPreviewFiltered_.empty()) {
                if (shading_.enabled()) {
                    ShadingStage shadingPreview = shading_;
                    shadingPreview.apply(scratchPreviewFiltered_);
                }
                scratchBrushSamples_.clear();
                scratchBrushSamples_.reserve(scratchPreviewFiltered_.size());
                for (const StrokeSample& s : scratchPreviewFiltered_) {
                    scratchBrushSamples_.push_back(toBrushSample(s));
                }
                // Aperçu constant (aucune copie du constructeur) : tampons identiques à add() sur une copie.
                strokeBuilder_.preview(scratchBrushSamples_.data(),
                                       static_cast<int>(scratchBrushSamples_.size()),
                                       scratchPreviewCommitted_, scratchPreviewProvisional_);
                // Comme pour la queue vive : l'aperçu réévalue le dernier segment ouvert, il remplace le provisoire.
                if (!scratchPreviewCommitted_.empty() || !scratchPreviewProvisional_.empty()) {
                    scratchRawScreen_.assign(scratchPreviewCommitted_.begin(), scratchPreviewCommitted_.end());
                    scratchRawScreen_.insert(scratchRawScreen_.end(),
                                             scratchPreviewProvisional_.begin(),
                                             scratchPreviewProvisional_.end());
                    previewProduced = true;
                }
            }
        }
        // Sans prédiction (ou si la prédiction ne produit rien) : la queue vive relie le dernier
        // point émis au doigt (au rayon de zone morte près), pour que le trait affiché aille jusqu'au doigt.
        if ((!usePrediction || !previewProduced) && !strokeQuickShapeApplied_ &&
            input_.stringPullDp() <= 0.0f && (tailFromPendingStart_ || !input_.hasPendingFirst())) {
            float rsx = 0.0f, rsy = 0.0f, rtilt = 0.0f, rori = 0.0f, esx = 0.0f, esy = 0.0f;
            input_.lastRawScreen(rsx, rsy, rtilt, rori);
            input_.lastEmittedScreen(esx, esy);
            const float d = std::hypot(rsx - esx, rsy - esy);
            const float dead = input_.stillRadiusPx();
            if (d > dead && d > 1e-4f) {
                const float r = (d - dead) / d;
                float cx = 0.0f;
                float cy = 0.0f;
                transformPoint(strokeView_, esx + (rsx - esx) * r, esy + (rsy - esy) * r, cx, cy);
                input_.snapForDisplay(cx, cy);
                const BrushSample tail{cx, cy,
                                       static_cast<float>(std::max(0.0, input_.lastSampleTimeMs() - strokeFirstRaw_.tMs)),
                                       (tailFromPendingStart_ && input_.hasPendingFirst()) ? input_.pendingFirstForDisplay().pressure : strokeLastPressure_,
                                       (shading_.enabled() && rtilt == 0.0f) ? shading_.tiltRad() : rtilt,
                                       (shading_.enabled() && rtilt == 0.0f) ? shading_.azimuth() : rori};
                if (tailFromPendingStart_ && input_.hasPendingFirst()) {
                    // Début de trait : le point de départ n'est pas encore émis (doigt dans la zone morte ou filtre en
                    // retard). Affichage seul : départ + queue, sans rien changer au trait enregistré.
                    const BrushSample pair[2] = {toBrushSample(input_.pendingFirstForDisplay()), tail};
                    strokeBuilder_.preview(pair, 2, scratchPreviewCommitted_, scratchPreviewProvisional_);
                } else {
                    strokeBuilder_.preview(&tail, 1, scratchPreviewCommitted_, scratchPreviewProvisional_);
                }
                if (!scratchPreviewCommitted_.empty() || !scratchPreviewProvisional_.empty()) {
                    // Le committed de l'aperçu réévalue le dernier segment ouvert : remplace (et non complète) le provisoire.
                    scratchRawScreen_.assign(scratchPreviewCommitted_.begin(), scratchPreviewCommitted_.end());
                    scratchRawScreen_.insert(scratchRawScreen_.end(), scratchPreviewProvisional_.begin(),
                                             scratchPreviewProvisional_.end());
                }
            }
        }
        expandSymmetryDabs(scratchRawScreen_, strokeSymmetry_, scratchScreenOnly_);
    }

    const CanvasRect curScreenOnlyBounds =
        computeDabBounds(scratchScreenOnly_.data(), static_cast<int>(scratchScreenOnly_.size()));
    CanvasRect dirty = clipToCanvas(
        unionRect(postStrokeDirty_,
                  unionRect(strokeFrameDirty_,
                            unionRect(strokePrevScreenOnlyBounds_, curScreenOnlyBounds))));
    postStrokeDirty_ = CanvasRect{};

    // Lever après un aperçu allégé : la zone est redessinée en pleine qualité.
    if (!strokeActive_ && !lodDirty_.empty()) {
        dirty = clipToCanvas(unionRect(dirty, lodDirty_));
        lodDirty_ = CanvasRect{};
    }

    if (dirty.empty()) {
        return false; // CRUCIAL : empêche present(dirty={}) = recomposition plein écran !
    }

    if (finalMode_ && !finalDirtyRect_.empty()) {
        updateFinalTilesForRect(finalDirtyRect_);
        finalDirtyRect_ = CanvasRect{};
    }

    // Trait en cours et rien de changé depuis la dernière image : inutile de représenter (dirty vide = image complète).
    if (strokeActive_ && dirty.empty() && scratchScreenOnly_.empty()) {
        return false;
    }

    ensureSelectionTiles(curScreenOnlyBounds);
    presentFront(viewCanvasToScreen, dirty,
                 scratchScreenOnly_.empty() ? nullptr : scratchScreenOnly_.data(),
                 static_cast<int>(scratchScreenOnly_.size()));
    strokePresentedAnyFrame_ = true;

    if (strokeActive_) {
        strokeFrameDirty_ = CanvasRect{};
        strokePrevScreenOnlyBounds_ = curScreenOnlyBounds;
    }

    if (outTip == nullptr || !strokeActive_ || strokeQuickShapeApplied_) {
        return false;
    }
    const Dab* tip = scratchRawScreen_.empty() ? strokeBuilder_.lastCommittedDab() : &scratchRawScreen_.back();
    if (tip == nullptr) {
        return false;
    }
    transformPoint(viewCanvasToScreen, tip->x, tip->y, outTip[0], outTip[1]);
    return true;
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

    collectFrameReadbacks();
    flushPendingWetDabs();
    if (linkedDisplayStale_ && !strokeActive_ && !transform_.active) {
        flushAndCollectReadbacks();
        syncBackendLayersAndComposites();
        linkedDisplayStale_ = false;
    }
    if (finalMode_ && !finalDirtyRect_.empty()) {
        updateFinalTilesForRect(finalDirtyRect_);
        finalDirtyRect_ = CanvasRect{};
    }
    backend_->present(viewCanvasToScreen, CanvasRect{}, nullptr, 0);
}

void Engine::trim(int level) {
    if (!docOpen_ || !tileStore_) {
        return;
    }
    tileStore_->trim(level);
    if (level >= 1) {
        historyPreview_.reset();
    }
    if (level >= 2) {
        clearLiquifySession();
        releaseGroupBuffers();
        if (backendReady()) backend_->releaseGroupBuffers();
        finishSnapshotWorker();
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
    out->group_buffer_bytes = groupBufferBytes_.load(std::memory_order_relaxed);
    out->mask_tiles = maskTiles_.load(std::memory_order_relaxed);
}

} // namespace esquisse
