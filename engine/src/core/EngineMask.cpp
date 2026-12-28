// Masques de fusion 8 bits et cible d'édition Masque (évolution 19, §4).
// Convention : 255 = révélé, 0 = caché ; une tuile absente vaut mask_default.
#include "core/Engine.hpp"

#include <algorithm>
#include <cstring>

#include "render_cpu/PixelMath.hpp"
#include "tiles/TileConstants.hpp"

namespace esquisse {

namespace {

constexpr int kTile = static_cast<int>(kTileWidth);
constexpr std::uint8_t kMaskBits = kNodeFlagHasMask | kNodeFlagMaskEnabled;

std::uint32_t nodeIdOf(TileKey key) noexcept {
    return static_cast<std::uint32_t>((key >> 32) & 0xFFFFu);
}

TileKey maskKey(std::uint32_t nodeId, int tx, int ty) noexcept {
    return makeTileKey(static_cast<std::uint16_t>(nodeId), static_cast<std::uint16_t>(tx),
                       static_cast<std::uint16_t>(ty)) |
           kLayerMask8Plane;
}

// Coordonnées de tuile empaquetées (ty << 16) | tx.
int packedX(std::uint32_t packed) noexcept { return static_cast<int>(packed & 0xFFFFu); }
int packedY(std::uint32_t packed) noexcept { return static_cast<int>(packed >> 16); }

} // namespace

// --- Tuiles de masque --------------------------------------------------------------------------------

bool Engine::hasMask(const LayerState& node) noexcept {
    return (node.group_flags & kNodeFlagHasMask) != 0;
}

const LayerState* Engine::findNode(std::uint32_t id) const noexcept {
    const int idx = findLayerIndex(id);
    return idx < 0 ? nullptr : &layers_[static_cast<std::size_t>(idx)];
}

void Engine::readMaskTile(const LayerState& node, int tx, int ty, std::uint8_t* out) const {
    const TileKey key = maskKey(node.id, tx, ty);
    if (tileStore_->state(key) == TileState::Empty) {
        std::memset(out, node.mask_default, kMaskTileBytes);
    } else {
        tileStore_->read(key, out);
    }
}

void Engine::storeTile(TileKey key, const std::uint8_t* pixels) {
    const bool mask = isLayerMask8Key(key);
    const bool had = mask && tileStore_->state(key) != TileState::Empty;
    if (pixels != nullptr) {
        tileStore_->write(key, pixels);
    } else {
        tileStore_->erase(key);
    }
    if (!mask) {
        return;
    }
    const bool has = tileStore_->state(key) != TileState::Empty;
    if (has && !had) {
        maskTiles_.fetch_add(1, std::memory_order_relaxed);
    } else if (had && !has) {
        maskTiles_.fetch_sub(1, std::memory_order_relaxed);
    }
}

void Engine::writeMaskTile(TileKey key, const std::uint8_t* values, std::uint8_t maskDefault) {
    const bool isDefault = std::all_of(values, values + kMaskTileBytes,
                                       [maskDefault](std::uint8_t v) { return v == maskDefault; });
    storeTile(key, isDefault ? nullptr : values);
    dirtyKeys_.insert(key);
}

void Engine::captureInto(UndoEntry& entry, TileKey key) {
    UndoTileSnapshot snap = captureSnapshotFromStore(key);
    entry.ramBytes += (snap.kind == UndoTileSnapshot::Kind::Uniform) ? 4u : snap.data.size();
    entry.tiles.push_back(std::move(snap));
}

void Engine::eraseNodeMaskTiles(std::uint32_t nodeId, UndoEntry* entry) {
    for (int ty = 0; ty < static_cast<int>(tilesY_); ++ty) {
        for (int tx = 0; tx < static_cast<int>(tilesX_); ++tx) {
            const TileKey key = maskKey(nodeId, tx, ty);
            if (tileStore_->state(key) == TileState::Empty) {
                continue;
            }
            if (entry != nullptr) {
                captureInto(*entry, key);
                spillGrowingEntry(*entry);
            }
            storeTile(key, nullptr);
            dirtyKeys_.insert(key);
        }
    }
}

void Engine::convertLegacyMaskTile(const std::uint8_t* legacy, std::uint8_t* out) const noexcept {
    for (std::size_t p = 0; p < kTilePixels; ++p) {
        out[p] = static_cast<std::uint8_t>(255u - legacy[p * 4u + 3u]);
    }
}

// --- Application à la composition ----------------------------------------------------------------------

void Engine::applyLayerMask(TileKey colorKey, std::uint8_t* pixels) const {
    const LayerState* node = findNode(nodeIdOf(colorKey));
    if (node == nullptr || !hasActiveMask(*node)) {
        return;
    }
    const TileKey key = colorKey | kLayerMask8Plane;
    if (tileStore_->state(key) == TileState::Empty) {
        if (node->mask_default != 255) {
            for (std::size_t p = 0; p < kTileBytes; ++p) {
                pixels[p] = pixel_math::mul255(pixels[p], node->mask_default);
            }
        }
        return;
    }
    layerMaskTile_.resize(kMaskTileBytes);
    tileStore_->read(key, layerMaskTile_.data());
    for (std::size_t p = 0; p < kTileBytes; p += 4u) {
        const std::uint8_t m = layerMaskTile_[p / 4u];
        for (std::size_t c = p; c < p + 4u; ++c) {
            pixels[c] = pixel_math::mul255(pixels[c], m);
        }
    }
}

bool Engine::hasAncestorMask(int index) const noexcept {
    std::uint32_t parent = layers_[static_cast<std::size_t>(index)].parent_id;
    for (int guard = 0; parent != 0 && guard <= kGroupDepthHardMax; ++guard) {
        const LayerState* group = findNode(parent);
        if (group == nullptr) {
            break;
        }
        if (hasActiveMask(*group)) {
            return true;
        }
        parent = group->parent_id;
    }
    return false;
}

void Engine::applyAncestorMasks(TileKey colorKey, std::uint8_t* pixels) const {
    const LayerState* node = findNode(nodeIdOf(colorKey));
    std::uint32_t parent = node == nullptr ? 0u : node->parent_id;
    for (int guard = 0; parent != 0 && guard <= kGroupDepthHardMax; ++guard) {
        const LayerState* group = findNode(parent);
        if (group == nullptr) {
            break;
        }
        applyLayerMask((colorKey & 0xFFFFFFFFu) | (static_cast<TileKey>(group->id) << 32), pixels);
        parent = group->parent_id;
    }
}

// --- Cible d'édition ---------------------------------------------------------------------------------

std::uint32_t Engine::maskLevelColor(std::uint32_t argb, bool erase) noexcept {
    const std::uint32_t r = (argb >> 16) & 0xFFu;
    const std::uint32_t g = (argb >> 8) & 0xFFu;
    const std::uint32_t b = argb & 0xFFu;
    // Luminance Rec. 709 sur les valeurs sRGB ; la gomme révèle.
    const std::uint32_t level = erase ? 255u : (2126u * r + 7152u * g + 722u * b + 5000u) / 10000u;
    return 0xFF000000u | (level * 0x010101u);
}

StrokeStyle Engine::makeMaskStrokeStyle(StrokeStyle style) noexcept {
    style.erase = false;
    style.pigment = false;
    style.mixRatio = 0.0f;
    style.alphaLock = false;
    return style;
}

void Engine::refreshEditTarget() noexcept {
    if (activeLayerId_ != targetActiveId_) {
        editTarget_ = ES_TARGET_PIXELS;
        maskNodeId_ = 0;
        targetActiveId_ = activeLayerId_;
    }
    if (maskNodeId_ != 0 && findLayerIndex(maskNodeId_) < 0) {
        maskNodeId_ = 0;
        editTarget_ = ES_TARGET_PIXELS;
    }
    if (editTarget_ == ES_TARGET_MASK) {
        const LayerState* node = findNode(editCarrier());
        if (node == nullptr || !hasMask(*node)) {
            editTarget_ = ES_TARGET_PIXELS;
        }
    }
}

bool Engine::editingMask() {
    refreshEditTarget();
    return editTarget_ == ES_TARGET_MASK;
}

int Engine::setEditTarget(int target) {
    if (const int state = checkGroupOpState(); state != ES_OK) {
        return state;
    }
    if (target != ES_TARGET_PIXELS && target != ES_TARGET_MASK) {
        return ES_ERR_ARGUMENT;
    }
    refreshEditTarget();
    if (target == ES_TARGET_MASK) {
        const LayerState* node = findNode(editCarrier());
        if (node == nullptr || !hasMask(*node)) {
            return ES_ERR_STATE;
        }
    }
    editTarget_ = target;
    if (target == ES_TARGET_MASK) {
        enterMaskSurface(editCarrier());
    } else {
        leaveMaskSurface();
    }
    return ES_OK;
}

int Engine::editTarget() {
    if (!docOpen_) {
        return ES_ERR_STATE;
    }
    refreshEditTarget();
    return editTarget_;
}

int Engine::setEditTargetNode(int nodeId) {
    if (const int state = checkGroupOpState(); state != ES_OK) {
        return state;
    }
    const LayerState* node = nodeId > 0 ? findNode(static_cast<std::uint32_t>(nodeId)) : nullptr;
    if (node == nullptr) {
        return ES_ERR_ARGUMENT;
    }
    refreshEditTarget();
    if (static_cast<std::uint32_t>(nodeId) != activeLayerId_) {
        leaveMaskSurface();
    }
    maskNodeId_ = static_cast<std::uint32_t>(nodeId);
    refreshEditTarget();
    if (editTarget_ != ES_TARGET_MASK) {
        leaveMaskSurface();
    }
    return ES_OK;
}

// --- Affichage de la cible Masque ----------------------------------------------------------------------

void Engine::uploadMaskSurfaceTile(const LayerState& node, int tx, int ty) {
    maskScratch_.resize(kMaskTileBytes);
    readMaskTile(node, tx, ty, maskScratch_.data());
    for (std::size_t p = 0; p < kTilePixels; ++p) {
        std::uint8_t* px = scratchTileA_.data() + p * 4u;
        px[0] = px[1] = px[2] = maskScratch_[p];
        px[3] = 255;
    }
    backend_->uploadActiveTile(tx, ty, scratchTileA_.data());
}

void Engine::enterMaskSurface(std::uint32_t nodeId) {
    if (maskSurfaceLive_ || !backendReady() || nodeId != activeLayerId_) {
        return;
    }
    const LayerState* node = findNode(nodeId);
    // L'aperçu direct garde une seconde copie RGBA de la toile côté GPU.
    const std::uint64_t surfaceBytes = static_cast<std::uint64_t>(cfg_.canvas_w) * cfg_.canvas_h * 4u;
    if (node == nullptr || !hasActiveMask(*node) || surfaceBytes > cfg_.budget_bytes / 4u ||
        !backend_->setActiveTarget(ActiveTarget::Mask)) {
        return;
    }
    flushAndCollectReadbacks();
    maskSurfaceLive_ = true;
    syncActiveClipBase();
    for (int ty = 0; ty < static_cast<int>(tilesY_); ++ty) {
        for (int tx = 0; tx < static_cast<int>(tilesX_); ++tx) {
            uploadMaskSurfaceTile(*node, tx, ty);
            const TileKey key = makeTileKey(static_cast<std::uint16_t>(nodeId), static_cast<std::uint16_t>(tx),
                                            static_cast<std::uint16_t>(ty));
            if (tileStore_->state(key) == TileState::Empty) {
                backend_->uploadMaskedLayerTile(tx, ty, nullptr);
            } else {
                tileStore_->read(key, scratchTileA_.data());
                backend_->uploadMaskedLayerTile(tx, ty, scratchTileA_.data());
            }
        }
    }
}

void Engine::leaveMaskSurface() {
    if (!maskSurfaceLive_) {
        return;
    }
    if (backendReady()) {
        flushAndCollectReadbacks();   // relectures de masque encore en route
    }
    maskSurfaceLive_ = false;
    if (backendReady()) {
        backend_->setActiveTarget(ActiveTarget::Pixels);
        uploadActiveLayerToBackend(true);
        syncBackendLayersAndComposites();
    }
}

void Engine::refreshAfterMaskEdit(std::uint32_t nodeId, const std::vector<std::uint32_t>& touched,
                                  const CanvasRect& bounds) {
    if (!backendReady()) {
        return;
    }
    if (nodeId == activeLayerId_ && !hasGroups()) {
        // Cas courant : seule la découpe des tuiles touchées change, rien n'est recomposé ailleurs.
        syncActiveClipBase(&touched);
        if (finalMode_) {
            updateFinalTilesForRect(bounds);
        }
    } else {
        syncBackendLayersAndComposites();
    }
}

// Le style est déjà donné au rendu (beginStroke) et le masque humide est vide : fusion des tampons dans la texture
// active, qui contient le masque en niveaux de gris, puis relecture du canal R. Sans affichage direct, la texture
// active n'est prêtée au masque que le temps de la fusion.
void Engine::commitMaskStroke(std::uint32_t nodeId, const std::vector<Dab>& dabs, const CanvasRect& bounds) {
    const LayerState* node = findNode(nodeId);
    if (node == nullptr || dabs.empty() || bounds.empty()) {
        return;
    }
    const std::vector<std::uint32_t> touched = collectTouchedTiles(dabs, cfg_.canvas_w, cfg_.canvas_h);
    if (touched.empty()) {
        return;
    }
    const bool live = maskSurfaceLive_ && nodeId == activeLayerId_;
    if (!live) {
        for (const std::uint32_t packed : touched) {
            uploadMaskSurfaceTile(*node, packedX(packed), packedY(packed));
        }
    }
    backend_->stampWet(dabs.data(), static_cast<int>(dabs.size()));
    backend_->commitWet(bounds);

    PendingUndoEntry pending;
    pending.id = nextUndoEntryId_++;
    pending.remainingTiles = touched.size();
    pending.entry.tiles.reserve(touched.size());
    const std::uint64_t entryId = pending.id;
    pendingUndoEntries_.push_back(std::move(pending));
    for (const std::uint32_t packed : touched) {
        const ReadbackTicket ticket = backend_->requestReadback(packedX(packed), packedY(packed));
        enqueueTileReadback(maskKey(nodeId, packedX(packed), packedY(packed)), entryId, ticket);
    }

    if (!live) {
        flushAndCollectReadbacks();
        uploadTilesFromStore(activeLayerId_, touched);   // la texture active reprend les pixels
        refreshAfterMaskEdit(nodeId, touched, bounds);
    }
}

bool Engine::blendMaskTile(const LayerState& node, int tx, int ty, const std::uint8_t* coverage, std::uint8_t level,
                           std::uint8_t alpha, UndoEntry& entry) {
    maskScratch_.resize(kMaskTileBytes);
    readMaskTile(node, tx, ty, maskScratch_.data());
    const int w = std::min(kTile, static_cast<int>(cfg_.canvas_w) - tx * kTile);
    const int h = std::min(kTile, static_cast<int>(cfg_.canvas_h) - ty * kTile);
    bool changed = false;
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const std::size_t p = static_cast<std::size_t>(y) * kTileWidth + static_cast<std::size_t>(x);
            const std::uint8_t a = pixel_math::mul255(alpha, coverage[p]);
            if (a == 0) {
                continue;
            }
            const unsigned v = static_cast<unsigned>(pixel_math::mul255(level, a)) +
                               pixel_math::mul255(maskScratch_[p], static_cast<std::uint8_t>(255u - a));
            const auto next = static_cast<std::uint8_t>(std::min(v, 255u));
            changed = changed || next != maskScratch_[p];
            maskScratch_[p] = next;
        }
    }
    if (changed) {
        const TileKey key = maskKey(node.id, tx, ty);
        captureInto(entry, key);
        writeMaskTile(key, maskScratch_.data(), node.mask_default);
        spillGrowingEntry(entry);
    }
    return changed;
}

// --- Contrat C des masques -------------------------------------------------------------------------------

int Engine::hasLayerMask(int id) const noexcept {
    if (!docOpen_ || !tileStore_ || id <= 0) {
        return ES_ERR_ARGUMENT;
    }
    const LayerState* node = findNode(static_cast<std::uint32_t>(id));
    if (node == nullptr) {
        return ES_ERR_ARGUMENT;
    }
    return hasMask(*node) ? 1 : 0;
}

int Engine::setLayerMask(int id, bool fromSelection) {
    if (const int state = checkGroupOpState(); state != ES_OK) {
        return state;
    }
    const LayerState* node = id > 0 ? findNode(static_cast<std::uint32_t>(id)) : nullptr;
    if (node == nullptr) {
        return ES_ERR_ARGUMENT;
    }
    if (fromSelection && selection_.whole) {
        return ES_ERR_STATE;
    }
    if (!fromSelection) {
        return hasMask(*node) ? maskRemove(id, false) : static_cast<int>(ES_OK);
    }
    // Un masque existant est remplacé, comme avant.
    LayerOpPayload op{};
    op.op = LayerOpKind::MaskAdd;
    op.layerId = static_cast<std::uint32_t>(id);
    op.maskMode = ES_MASK_FROM_SELECTION;
    op.mask = selection_;
    return commitGroupOp(op);
}

int Engine::maskAdd(int nodeId, int mode) {
    if (const int state = checkGroupOpState(); state != ES_OK) {
        return state;
    }
    const LayerState* node = nodeId > 0 ? findNode(static_cast<std::uint32_t>(nodeId)) : nullptr;
    if (node == nullptr || mode < ES_MASK_REVEAL_ALL || mode > ES_MASK_FROM_SELECTION) {
        return ES_ERR_ARGUMENT;
    }
    if (hasMask(*node) || (mode == ES_MASK_FROM_SELECTION && selection_.whole)) {
        return ES_ERR_STATE;
    }
    LayerOpPayload op{};
    op.op = LayerOpKind::MaskAdd;
    op.layerId = static_cast<std::uint32_t>(nodeId);
    op.maskMode = static_cast<std::uint8_t>(mode);
    if (mode == ES_MASK_FROM_SELECTION) {
        op.mask = selection_;
    }
    return commitGroupOp(op);
}

int Engine::maskRemove(int nodeId, bool apply) {
    if (const int state = checkGroupOpState(); state != ES_OK) {
        return state;
    }
    const LayerState* node = nodeId > 0 ? findNode(static_cast<std::uint32_t>(nodeId)) : nullptr;
    if (node == nullptr) {
        return ES_ERR_ARGUMENT;
    }
    if (!hasMask(*node)) {
        return ES_ERR_STATE;
    }
    if (apply && node->isGroup()) {
        return ES_ERR_UNSUPPORTED;   // appliquer un masque de groupe : aplatir d'abord
    }
    if (apply && node->isVector()) {
        return ES_ERR_UNSUPPORTED;   // le masque cuit dans les pixels reviendrait à la re-rastérisation
    }
    if (apply && node->requiresRasterProjection()) return ES_ERR_UNSUPPORTED;
    LayerOpPayload op{};
    op.op = LayerOpKind::MaskRemove;
    op.layerId = static_cast<std::uint32_t>(nodeId);
    op.maskFlag = apply;
    return commitGroupOp(op);
}

int Engine::maskInvert(int nodeId) {
    if (const int state = checkGroupOpState(); state != ES_OK) {
        return state;
    }
    const LayerState* node = nodeId > 0 ? findNode(static_cast<std::uint32_t>(nodeId)) : nullptr;
    if (node == nullptr) {
        return ES_ERR_ARGUMENT;
    }
    if (!hasMask(*node)) {
        return ES_ERR_STATE;
    }
    LayerOpPayload op{};
    op.op = LayerOpKind::MaskInvert;
    op.layerId = static_cast<std::uint32_t>(nodeId);
    return commitGroupOp(op);
}

int Engine::maskSetEnabled(int nodeId, bool enabled) {
    if (const int state = checkGroupOpState(); state != ES_OK) {
        return state;
    }
    const LayerState* node = nodeId > 0 ? findNode(static_cast<std::uint32_t>(nodeId)) : nullptr;
    if (node == nullptr) {
        return ES_ERR_ARGUMENT;
    }
    if (!hasMask(*node)) {
        return ES_ERR_STATE;
    }
    if (hasActiveMask(*node) == enabled) {
        return ES_OK;
    }
    LayerOpPayload op{};
    op.op = LayerOpKind::MaskEnable;
    op.layerId = static_cast<std::uint32_t>(nodeId);
    op.maskFlag = enabled;
    return commitGroupOp(op);
}

int Engine::applyMaskOp(const LayerOpPayload& op, bool updateBackend) {
    const int idx = findLayerIndex(op.layerId);
    if (idx < 0) {
        return ES_ERR_ARGUMENT;
    }
    LayerState& node = layers_[static_cast<std::size_t>(idx)];
    if (op.op != LayerOpKind::MaskAdd && !hasMask(node)) {
        return ES_ERR_STATE;
    }
    if (op.op == LayerOpKind::MaskRemove && op.maskFlag && node.isGroup()) {
        return ES_ERR_UNSUPPORTED;
    }
    UndoEntry entry;
    entry.layerChange = LayerChange::Mask;
    entry.layerState.id = node.id;
    entry.maskProps.push_back(
        MaskProps{node.id, static_cast<std::uint8_t>(node.group_flags & kMaskBits), node.mask_default});
    std::vector<std::uint32_t> colorTouched;
    std::vector<std::uint8_t> values(kMaskTileBytes);

    switch (op.op) {
    case LayerOpKind::MaskAdd: {
        const std::uint8_t def = op.maskMode == ES_MASK_HIDE_ALL ? 0 : 255;
        const bool fromSelection = op.maskMode == ES_MASK_FROM_SELECTION;
        SelectionMaskCache cache(op.mask, 1);
        for (int ty = 0; ty < static_cast<int>(tilesY_); ++ty) {
            for (int tx = 0; tx < static_cast<int>(tilesX_); ++tx) {
                std::fill(values.begin(), values.end(), def);
                if (fromSelection) {
                    // valeur = couverture ; hors toile : la valeur par défaut.
                    const std::uint8_t* coverage = nullptr;
                    const SelectionTileKind kind = cache.get(tx, ty, coverage);
                    const int w = std::min(kTile, static_cast<int>(cfg_.canvas_w) - tx * kTile);
                    const int h = std::min(kTile, static_cast<int>(cfg_.canvas_h) - ty * kTile);
                    for (int y = 0; y < h && kind != SelectionTileKind::Full; ++y) {
                        const std::size_t row = static_cast<std::size_t>(y) * kTileWidth;
                        if (kind == SelectionTileKind::Empty) {
                            std::memset(values.data() + row, 0, static_cast<std::size_t>(w));
                        } else {
                            std::memcpy(values.data() + row, coverage + row, static_cast<std::size_t>(w));
                        }
                    }
                }
                const TileKey key = maskKey(node.id, tx, ty);
                const bool isDefault = std::all_of(values.begin(), values.end(),
                                                   [def](std::uint8_t v) { return v == def; });
                if (isDefault && tileStore_->state(key) == TileState::Empty) {
                    continue;   // allocation paresseuse
                }
                captureInto(entry, key);
                writeMaskTile(key, values.data(), def);
                spillGrowingEntry(entry);
            }
        }
        node.group_flags |= kMaskBits;
        node.mask_default = def;
        break;
    }
    case LayerOpKind::MaskRemove: {
        if (op.maskFlag) {
            // Appliqué même s'il est désactivé.
            node.group_flags |= kNodeFlagMaskEnabled;
            std::vector<std::uint8_t> px(kTileBytes);
            std::vector<std::uint8_t> before(kTileBytes);
            for (int ty = 0; ty < static_cast<int>(tilesY_); ++ty) {
                for (int tx = 0; tx < static_cast<int>(tilesX_); ++tx) {
                    const TileKey color = makeTileKey(static_cast<std::uint16_t>(node.id),
                                                      static_cast<std::uint16_t>(tx), static_cast<std::uint16_t>(ty));
                    if (tileStore_->state(color) == TileState::Empty) {
                        continue;
                    }
                    tileStore_->read(color, px.data());
                    before = px;
                    applyLayerMask(color, px.data());
                    if (px == before) {
                        continue;
                    }
                    captureInto(entry, color);
                    tileStore_->write(color, px.data());
                    dirtyKeys_.insert(color);
                    colorTouched.push_back((static_cast<std::uint32_t>(ty) << 16) | static_cast<std::uint32_t>(tx));
                    spillGrowingEntry(entry);
                }
            }
        }
        eraseNodeMaskTiles(node.id, &entry);
        node.group_flags = static_cast<std::uint8_t>(node.group_flags & ~kMaskBits);
        node.mask_default = 255;
        break;
    }
    case LayerOpKind::MaskInvert: {
        const auto def = static_cast<std::uint8_t>(255u - node.mask_default);
        for (int ty = 0; ty < static_cast<int>(tilesY_); ++ty) {
            for (int tx = 0; tx < static_cast<int>(tilesX_); ++tx) {
                const TileKey key = maskKey(node.id, tx, ty);
                if (tileStore_->state(key) == TileState::Empty) {
                    continue;   // tuile absente : seul mask_default change
                }
                captureInto(entry, key);
                tileStore_->read(key, values.data());
                for (std::uint8_t& v : values) {
                    v = static_cast<std::uint8_t>(255u - v);
                }
                writeMaskTile(key, values.data(), def);
                spillGrowingEntry(entry);
            }
        }
        node.mask_default = def;
        break;
    }
    case LayerOpKind::MaskEnable: {
        if (((node.group_flags & kNodeFlagMaskEnabled) != 0) == op.maskFlag) {
            return ES_OK;
        }
        node.group_flags = static_cast<std::uint8_t>(node.group_flags ^ kNodeFlagMaskEnabled);
        break;
    }
    default:
        return ES_ERR_ARGUMENT;
    }

    entry.spilled = false;
    undoStack_.push_back(std::move(entry));
    redoStack_.clear();
    enforceUndoLimits();

    if (!colorTouched.empty() && backendReady()) {
        uploadTilesFromStore(op.layerId, colorTouched);   // aussi pendant un rejeu : un trait peut suivre
    }
    if (updateBackend && backendReady()) {
        syncBackendLayersAndComposites();
    }
    return ES_OK;
}

// Ancien LayerOpKind::SetMask (journaux d'avant l'évolution 19) : valeur = couverture de la sélection, `whole` retire
// le masque. L'étape d'historique est créée dans les mêmes cas qu'à l'époque, pour que les UNDO rejoués tombent juste.
int Engine::executeLayerMask(std::uint32_t layerId, const SelectionDesc& desc, bool updateBackend) {
    const int idx = findLayerIndex(layerId);
    if (idx < 0) {
        return ES_ERR_ARGUMENT;
    }
    LayerState& node = layers_[static_cast<std::size_t>(idx)];
    SelectionMaskCache cache(desc, 1);
    std::vector<std::uint8_t> values(kMaskTileBytes);
    UndoEntry entry;
    entry.layerChange = LayerChange::Mask;
    entry.layerState.id = node.id;
    entry.maskProps.push_back(
        MaskProps{node.id, static_cast<std::uint8_t>(node.group_flags & kMaskBits), node.mask_default});
    bool any = false;
    for (int ty = 0; ty < static_cast<int>(tilesY_); ++ty) {
        for (int tx = 0; tx < static_cast<int>(tilesX_); ++tx) {
            const TileKey key = maskKey(node.id, tx, ty);
            const std::uint8_t* coverage = nullptr;
            const SelectionTileKind kind = desc.whole ? SelectionTileKind::Full : cache.get(tx, ty, coverage);
            const bool present = tileStore_->state(key) != TileState::Empty;
            if (kind == SelectionTileKind::Full && !present) {
                continue;
            }
            captureInto(entry, key);
            if (kind == SelectionTileKind::Partial) {
                std::memcpy(values.data(), coverage, kMaskTileBytes);
            } else {
                std::fill(values.begin(), values.end(), static_cast<std::uint8_t>(kind == SelectionTileKind::Full ? 255 : 0));
            }
            writeMaskTile(key, values.data(), 255);
            any = any || tileStore_->state(key) != TileState::Empty;
            spillGrowingEntry(entry);
        }
    }
    if (entry.tiles.empty()) {
        return ES_OK;
    }
    node.group_flags = static_cast<std::uint8_t>(any ? (node.group_flags | kMaskBits)
                                                     : (node.group_flags & ~kMaskBits));
    node.mask_default = 255;
    entry.spilled = false;
    undoStack_.push_back(std::move(entry));
    redoStack_.clear();
    enforceUndoLimits();
    if (updateBackend && backendReady()) {
        syncBackendLayersAndComposites();
    }
    return ES_OK;
}

int Engine::maskInfo(int nodeId, es_mask_info* out) const noexcept {
    if (!docOpen_ || !tileStore_) {
        return ES_ERR_STATE;
    }
    const LayerState* node = nodeId > 0 ? findNode(static_cast<std::uint32_t>(nodeId)) : nullptr;
    if (node == nullptr || out == nullptr || out->struct_size < sizeof(es_mask_info)) {
        return ES_ERR_ARGUMENT;
    }
    es_mask_info info{};
    info.struct_size = out->struct_size;
    info.present = hasMask(*node) ? 1 : 0;
    info.enabled = hasActiveMask(*node) ? 1 : 0;
    info.default_value = node->mask_default;
    for (int ty = 0; ty < static_cast<int>(tilesY_); ++ty) {
        for (int tx = 0; tx < static_cast<int>(tilesX_); ++tx) {
            info.tiles += tileStore_->state(maskKey(node->id, tx, ty)) != TileState::Empty ? 1u : 0u;
        }
    }
    *out = info;
    return ES_OK;
}

int Engine::maskThumbnail(int nodeId, int maxSide, std::uint8_t* out, int* outW, int* outH) {
    if (!docOpen_ || !tileStore_) {
        return ES_ERR_STATE;
    }
    if (nodeId <= 0 || maxSide <= 0 || out == nullptr || outW == nullptr || outH == nullptr ||
        findNode(static_cast<std::uint32_t>(nodeId)) == nullptr) {
        return ES_ERR_ARGUMENT;
    }
    if (backendReady() && !readbackQueue_.empty()) {
        flushAndCollectReadbacks();
    }
    const LayerState& node = *findNode(static_cast<std::uint32_t>(nodeId));
    if (!hasMask(node)) {
        return ES_ERR_STATE;
    }
    const int cw = static_cast<int>(cfg_.canvas_w);
    const int ch = static_cast<int>(cfg_.canvas_h);
    int w = cw;
    int h = ch;
    if (std::max(cw, ch) > maxSide) {
        if (cw >= ch) {
            w = maxSide;
            h = std::max(1, static_cast<int>((static_cast<long long>(ch) * maxSide + cw / 2) / cw));
        } else {
            h = maxSide;
            w = std::max(1, static_cast<int>((static_cast<long long>(cw) * maxSide + ch / 2) / ch));
        }
    }
    *outW = w;
    *outH = h;
    std::vector<std::uint32_t> sum(static_cast<std::size_t>(w) * static_cast<std::size_t>(h), 0u);
    std::vector<std::uint32_t> count(sum.size(), 0u);
    std::vector<std::uint8_t> values(kMaskTileBytes);
    for (int ty = 0; ty < static_cast<int>(tilesY_); ++ty) {
        for (int tx = 0; tx < static_cast<int>(tilesX_); ++tx) {
            readMaskTile(node, tx, ty, values.data());
            for (int cy = ty * kTile; cy < std::min(ch, (ty + 1) * kTile); ++cy) {
                const auto row = static_cast<std::size_t>(static_cast<long long>(cy) * h / ch) * w;
                for (int cx = tx * kTile; cx < std::min(cw, (tx + 1) * kTile); ++cx) {
                    const std::size_t i = row + static_cast<std::size_t>(static_cast<long long>(cx) * w / cw);
                    sum[i] += values[static_cast<std::size_t>(cy - ty * kTile) * kTileWidth +
                                     static_cast<std::size_t>(cx - tx * kTile)];
                    ++count[i];
                }
            }
        }
    }
    for (std::size_t i = 0; i < sum.size(); ++i) {
        out[i] = count[i] == 0u ? 0 : static_cast<std::uint8_t>((sum[i] + count[i] / 2u) / count[i]);
    }
    return ES_OK;
}

} // namespace esquisse
