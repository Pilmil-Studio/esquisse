// Réglages v2 (destructifs, aperçu) et calques de réglage non destructifs (Jalon 4/5).
#include "core/Engine.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

#include "core/Effects.hpp"
#include "core/RecordCodec.hpp"
#include "render_cpu/PixelMath.hpp"
#include "tiles/TileConstants.hpp"

namespace esquisse {

namespace {

constexpr int kTile = static_cast<int>(kTileWidth);
constexpr int kMarginCap = 128;
// Clé temporaire (les identifiants de calque s'arrêtent à 0xFFFE) : évite de lire des voisins déjà modifiés.
constexpr std::uint16_t kTmpLid = 0xFFFFu;

bool inRange(float v, float lo, float hi) noexcept { return std::isfinite(v) && v >= lo && v <= hi; }
bool nonNegative(float v) noexcept { return std::isfinite(v) && v >= 0.0f; }

bool validAdjust(const es_adjust_v2& a) noexcept {
    if (!inRange(a.hue_deg, -180.0f, 180.0f) || !inRange(a.saturation, -100.0f, 100.0f) ||
        !inRange(a.lightness, -100.0f, 100.0f) || !inRange(a.contrast, -100.0f, 100.0f) ||
        !inRange(a.blur_px, 0.0f, 50.0f) || !inRange(a.grain_amount, 0.0f, 1.0f) ||
        !nonNegative(a.motion_blur_px) || !nonNegative(a.radial_blur_px) || !nonNegative(a.sharpen_amount) ||
        !nonNegative(a.halftone_px) || !std::isfinite(a.motion_angle_deg) || !std::isfinite(a.radial_cx) ||
        !std::isfinite(a.radial_cy)) {
        return false;
    }
    for (int i = 0; i < 3; ++i) {
        if (!inRange(a.bal_shadows[i], -1.0f, 1.0f) || !inRange(a.bal_midtones[i], -1.0f, 1.0f) ||
            !inRange(a.bal_highlights[i], -1.0f, 1.0f)) {
            return false;
        }
    }
    return true;
}

// Pixels voisins nécessaires aux filtres spatiaux (les marges s'additionnent : les filtres s'enchaînent).
int marginFor(const es_adjust_v2& a) noexcept {
    int m = 0;
    if (a.blur_px > 0.05f) {
        m += std::clamp(static_cast<int>(std::ceil(1.5f * a.blur_px)), 1, 75);
    }
    if (a.motion_blur_px > 0.5f) {
        m += std::clamp(static_cast<int>(std::ceil(std::min(a.motion_blur_px, 100.0f) * 0.5f)), 1, 64) + 1;
    }
    if (a.radial_blur_px > 0.5f) {
        m += static_cast<int>(std::ceil(std::min(a.radial_blur_px, 100.0f)));
    }
    if (a.sharpen_amount > 0.001f) {
        m += 2;
    }
    return std::min(m, kMarginCap);
}

AdjustLayerParams paramsFromRecord(const AdjustV2Record& r) noexcept {
    AdjustLayerParams p;
    p.hue_deg = r.hueDeg;
    p.saturation = r.saturation;
    p.lightness = r.lightness;
    p.contrast = r.contrast;
    p.blur_px = r.blurPx;
    p.sharpen_amount = r.sharpenAmount;
    p.grain_amount = r.grainAmount;
    p.halftone_px = r.halftonePx;
    p.gradient_map_enabled = r.gradientMapEnabled;
    p.grad_color0 = r.gradColor0;
    p.grad_color1 = r.gradColor1;
    p.curves_luma = r.curvesLuma;
    p.curves_r = r.curvesR;
    p.curves_g = r.curvesG;
    p.curves_b = r.curvesB;
    for (int i = 0; i < 3; ++i) {
        p.bal_shadows[static_cast<std::size_t>(i)] = r.balShadows[i];
        p.bal_midtones[static_cast<std::size_t>(i)] = r.balMidtones[i];
        p.bal_highlights[static_cast<std::size_t>(i)] = r.balHighlights[i];
    }
    p.motion_blur_px = r.motionBlurPx;
    p.motion_angle_deg = r.motionAngleDeg;
    p.radial_blur_px = r.radialBlurPx;
    p.radial_cx = r.radialCx;
    p.radial_cy = r.radialCy;
    return p;
}

es_adjust_v2 paramsToC(const AdjustLayerParams& p) noexcept {
    es_adjust_v2 a = makeDefaultAdjustV2();
    a.hue_deg = p.hue_deg;
    a.saturation = p.saturation;
    a.lightness = p.lightness;
    a.contrast = p.contrast;
    a.blur_px = p.blur_px;
    a.sharpen_amount = p.sharpen_amount;
    a.grain_amount = p.grain_amount;
    a.halftone_px = p.halftone_px;
    a.gradient_map_enabled = p.gradient_map_enabled ? 1 : 0;
    a.grad_color0 = p.grad_color0;
    a.grad_color1 = p.grad_color1;
    std::memcpy(a.curves_luma, p.curves_luma.data(), 256);
    std::memcpy(a.curves_r, p.curves_r.data(), 256);
    std::memcpy(a.curves_g, p.curves_g.data(), 256);
    std::memcpy(a.curves_b, p.curves_b.data(), 256);
    for (int i = 0; i < 3; ++i) {
        a.bal_shadows[i] = p.bal_shadows[static_cast<std::size_t>(i)];
        a.bal_midtones[i] = p.bal_midtones[static_cast<std::size_t>(i)];
        a.bal_highlights[i] = p.bal_highlights[static_cast<std::size_t>(i)];
    }
    a.motion_blur_px = p.motion_blur_px;
    a.motion_angle_deg = p.motion_angle_deg;
    a.radial_blur_px = p.radial_blur_px;
    a.radial_cx = p.radial_cx;
    a.radial_cy = p.radial_cy;
    return a;
}

struct AdjustScratch {
    std::vector<std::uint32_t> region;
    std::vector<std::uint8_t> cur;
    std::vector<std::uint8_t> neigh;
};

// Calcule la tuile (tx, ty) réglée dans `out` (kTileBytes). `readTile(x, y, dst)` renvoie faux si la tuile est vide.
// Renvoie vrai si `out` diffère de la tuile d'origine ; `out` vaut alors le résultat, fondu par la sélection.
template <class ReadTile>
bool adjustTile(ReadTile&& readTile, const es_adjust_v2& adj, int margin, int tx, int ty, int tilesX, int tilesY,
                bool alphaLock, AdjustScratch& s, bool selFull, const std::uint8_t* selMask, std::uint8_t* out) {
    const int pw = kTile + 2 * margin;
    const int gx0 = tx * kTile - margin;
    const int gy0 = ty * kTile - margin;
    s.region.assign(static_cast<std::size_t>(pw) * static_cast<std::size_t>(pw), 0u);
    s.cur.assign(kTileBytes, 0u);
    s.neigh.resize(kTileBytes);

    const int nx0 = margin > 0 ? std::max(0, tx - 1) : tx;
    const int nx1 = margin > 0 ? std::min(tilesX - 1, tx + 1) : tx;
    const int ny0 = margin > 0 ? std::max(0, ty - 1) : ty;
    const int ny1 = margin > 0 ? std::min(tilesY - 1, ty + 1) : ty;
    bool any = false;
    for (int ny = ny0; ny <= ny1; ++ny) {
        for (int nx = nx0; nx <= nx1; ++nx) {
            if (!readTile(nx, ny, s.neigh.data())) {
                continue;
            }
            any = true;
            if (nx == tx && ny == ty) {
                std::memcpy(s.cur.data(), s.neigh.data(), kTileBytes);
            }
            const int ox0 = std::max(gx0, nx * kTile);
            const int ox1 = std::min(gx0 + pw, (nx + 1) * kTile);
            const int oy0 = std::max(gy0, ny * kTile);
            const int oy1 = std::min(gy0 + pw, (ny + 1) * kTile);
            for (int cy = oy0; cy < oy1; ++cy) {
                std::memcpy(&s.region[static_cast<std::size_t>(cy - gy0) * pw + (ox0 - gx0)],
                            s.neigh.data() + (static_cast<std::size_t>(cy - ny * kTile) * kTile + (ox0 - nx * kTile)) * 4u,
                            static_cast<std::size_t>(ox1 - ox0) * 4u);
            }
        }
    }
    if (!any) {
        return false;
    }
    applyAdjustV2Region(s.region.data(), pw, pw, pw, gx0, gy0, adj, nullptr, 0, alphaLock);
    for (int y = 0; y < kTile; ++y) {
        std::memcpy(out + static_cast<std::size_t>(y) * kTile * 4u,
                    &s.region[static_cast<std::size_t>(y + margin) * pw + margin],
                    static_cast<std::size_t>(kTile) * 4u);
    }
    if (!selFull && selMask != nullptr) {
        for (int p = 0; p < kTile * kTile; ++p) {
            const std::uint8_t cov = selMask[p];
            if (cov == 255u) {
                continue;
            }
            const std::size_t pi = static_cast<std::size_t>(p) * 4u;
            for (int c = 0; c < 4; ++c) {
                const int v0 = s.cur[pi + c];
                const int v1 = out[pi + c];
                out[pi + c] = static_cast<std::uint8_t>(v0 + ((v1 - v0) * cov + 127) / 255);
            }
        }
    }
    return std::memcmp(out, s.cur.data(), kTileBytes) != 0;
}

} // namespace

// --- Aperçu et application destructive ------------------------------------------------------------

int Engine::adjustPreview(const es_adjust_v2* adj) {
    if (adj == nullptr) {
        if (!adjustPreviewActive_) {
            return ES_OK;
        }
        adjustPreviewActive_ = false;
        adjustPreview_ = makeDefaultAdjustV2();
        if (backendReady() && tileStore_) {
            uploadActiveLayerToBackend(true);
            if (finalMode_) {
                updateFinalTilesForRect(CanvasRect{0, 0, static_cast<int>(cfg_.canvas_w), static_cast<int>(cfg_.canvas_h)});
            }
        }
        return ES_OK;
    }
    if (!docOpen_ || !tileStore_ || strokeActive_ || transform_.active || !deferredReplay_.empty()) {
        return ES_ERR_STATE;
    }
    if (adj->struct_size < sizeof(es_adjust_v2) || !validAdjust(*adj)) {
        return ES_ERR_ARGUMENT;
    }
    if (isProjectedLayer(activeLayerId_)) return ES_ERR_UNSUPPORTED;
    const int idx = findLayerIndex(activeLayerId_);
    if (idx < 0 || layers_[static_cast<std::size_t>(idx)].isGroup() ||
        layers_[static_cast<std::size_t>(idx)].kind == ES_NODE_ADJUSTMENT) {
        return ES_ERR_STATE;
    }
    if (isVectorLayer(activeLayerId_)) {
        return ES_ERR_UNSUPPORTED;
    }
    flushAndCollectReadbacks();
    adjustPreview_ = *adj;
    adjustPreviewActive_ = true;
    if (!backendReady()) {
        return ES_OK;
    }

    const bool alphaLock = layers_[static_cast<std::size_t>(idx)].alpha_lock;
    const int cw = static_cast<int>(cfg_.canvas_w);
    const int ch = static_cast<int>(cfg_.canvas_h);
    const std::uint16_t lid = static_cast<std::uint16_t>(activeLayerId_);
    const bool identity = isAdjustV2Identity(adjustPreview_);
    const int margin = marginFor(adjustPreview_);
    SelectionMaskCache selCache(selection_);
    const CanvasRect bounds = selection_.whole ? CanvasRect{0, 0, cw, ch} : esquisse::selectionCoverageBounds(selection_, cw, ch);
    AdjustScratch scratch;
    std::vector<std::uint8_t> out(kTileBytes);
    auto read = [&](int x, int y, std::uint8_t* dst) {
        const TileKey k = makeTileKey(lid, static_cast<std::uint16_t>(x), static_cast<std::uint16_t>(y));
        if (tileStore_->state(k) == TileState::Empty) {
            return false;
        }
        tileStore_->read(k, dst);
        return true;
    };
    for (int ty = 0; ty < static_cast<int>(tilesY_); ++ty) {
        for (int tx = 0; tx < static_cast<int>(tilesX_); ++tx) {
            const std::uint8_t* selMask = nullptr;
            bool changed = false;
            const bool inBounds = !bounds.empty() && tx >= bounds.x0 / kTile && tx <= (bounds.x1 - 1) / kTile &&
                                  ty >= bounds.y0 / kTile && ty <= (bounds.y1 - 1) / kTile;
            if (!identity && inBounds) {
                const SelectionTileKind sk = selCache.get(tx, ty, selMask);
                if (sk != SelectionTileKind::Empty) {
                    changed = adjustTile(read, adjustPreview_, margin, tx, ty, static_cast<int>(tilesX_),
                                         static_cast<int>(tilesY_), alphaLock, scratch,
                                         sk == SelectionTileKind::Full, selMask, out.data());
                }
            }
            if (changed) {
                backend_->uploadActiveTile(tx, ty, out.data());
            } else if (read(tx, ty, out.data())) {
                backend_->uploadActiveTile(tx, ty, out.data());
            } else {
                backend_->uploadActiveTile(tx, ty, nullptr);
            }
            if (finalMode_) {
                updateFinalTile(tx, ty);
            }
        }
    }
    return ES_OK;
}

int Engine::adjustV2Commit(const es_adjust_v2* adj) {
    if (!docOpen_ || !tileStore_ || strokeActive_ || transform_.active || !deferredReplay_.empty()) {
        return ES_ERR_STATE;
    }
    if (adj == nullptr || adj->struct_size < sizeof(es_adjust_v2) || !validAdjust(*adj)) {
        return ES_ERR_ARGUMENT;
    }
    if (adjustPreviewActive_) {
        adjustPreview(nullptr);
    }
    flushAndCollectReadbacks();
    if (isProjectedLayer(activeLayerId_)) return ES_ERR_UNSUPPORTED;
    const int idx = findLayerIndex(activeLayerId_);
    if (idx < 0 || layers_[static_cast<std::size_t>(idx)].isGroup() ||
        layers_[static_cast<std::size_t>(idx)].kind == ES_NODE_ADJUSTMENT) {
        return ES_ERR_STATE;
    }
    if (isVectorLayer(activeLayerId_)) {
        return ES_ERR_UNSUPPORTED;
    }
    if (isAdjustV2Identity(*adj)) {
        return ES_OK;
    }
    AdjustV2Record rec = adjustV2FromC(*adj, activeLayerId_);
    rec.selection = selection_;

    std::uint64_t seq = 0;
    const int jrc = appendJournal(RecordType::ADJUST_V2, encodeAdjustV2(rec), &seq);
    if (jrc != ES_OK) {
        return jrc;
    }
    const int rc = executeAdjustV2(rec, true, backendReady());
    if (rc == ES_OK) {
        lastCompletedSeq_ = seq;
    }
    return rc;
}

int Engine::executeAdjustV2(const AdjustV2Record& rec, bool recordUndo, bool updateBackend) {
    noteSourceEdit(rec.layerId);
    const int idx = findLayerIndex(rec.layerId);
    if (idx < 0) {
        return ES_ERR_CORRUPTED;
    }
    const LayerState& layer = layers_[static_cast<std::size_t>(idx)];
    if (layer.isGroup() || layer.kind == ES_NODE_ADJUSTMENT) {
        return ES_ERR_CORRUPTED;
    }
    const es_adjust_v2 adj = adjustV2ToC(rec);
    if (isAdjustV2Identity(adj)) {
        return ES_OK;
    }
    const bool alphaLock = layer.alpha_lock;
    const std::uint16_t lid = static_cast<std::uint16_t>(rec.layerId);
    const int cw = static_cast<int>(cfg_.canvas_w);
    const int ch = static_cast<int>(cfg_.canvas_h);
    const int margin = marginFor(adj);

    SelectionMaskCache selCache(rec.selection);
    const CanvasRect selBounds = rec.selection.whole
        ? CanvasRect{0, 0, cw, ch}
        : esquisse::selectionCoverageBounds(rec.selection, cw, ch);
    if (selBounds.empty()) {
        return ES_OK;
    }
    const int txMin = std::max(0, selBounds.x0 / kTile);
    const int tyMin = std::max(0, selBounds.y0 / kTile);
    const int txMax = std::min(static_cast<int>(tilesX_) - 1, (selBounds.x1 - 1) / kTile);
    const int tyMax = std::min(static_cast<int>(tilesY_) - 1, (selBounds.y1 - 1) / kTile);

    auto read = [&](int x, int y, std::uint8_t* dst) {
        const TileKey k = makeTileKey(lid, static_cast<std::uint16_t>(x), static_cast<std::uint16_t>(y));
        if (tileStore_->state(k) == TileState::Empty) {
            return false;
        }
        tileStore_->read(k, dst);
        return true;
    };

    AdjustScratch scratch;
    std::vector<std::uint8_t> outTile(kTileBytes);
    std::vector<std::pair<int, int>> touched;
    for (int ty = tyMin; ty <= tyMax; ++ty) {
        for (int tx = txMin; tx <= txMax; ++tx) {
            const std::uint8_t* selMask = nullptr;
            const SelectionTileKind sk = selCache.get(tx, ty, selMask);
            if (sk == SelectionTileKind::Empty) {
                continue;
            }
            if (!adjustTile(read, adj, margin, tx, ty, static_cast<int>(tilesX_), static_cast<int>(tilesY_),
                            alphaLock, scratch, sk == SelectionTileKind::Full, selMask, outTile.data())) {
                continue;
            }
            tileStore_->write(makeTileKey(kTmpLid, static_cast<std::uint16_t>(tx), static_cast<std::uint16_t>(ty)),
                              outTile.data());
            touched.emplace_back(tx, ty);
        }
    }

    if (!touched.empty()) {
        UndoEntry entry;
        entry.layerIndex = idx;
        for (const auto& [tx, ty] : touched) {
            const TileKey dk = makeTileKey(lid, static_cast<std::uint16_t>(tx), static_cast<std::uint16_t>(ty));
            const TileKey tk = makeTileKey(kTmpLid, static_cast<std::uint16_t>(tx), static_cast<std::uint16_t>(ty));
            if (recordUndo) {
                UndoTileSnapshot snap = captureSnapshotFromStore(dk);
                entry.ramBytes += (snap.kind == UndoTileSnapshot::Kind::Uniform) ? 4u : snap.data.size();
                entry.tiles.push_back(std::move(snap));
            }
            tileStore_->read(tk, outTile.data());
            tileStore_->write(dk, outTile.data());
            tileStore_->erase(tk);
            dirtyKeys_.insert(dk);
            if (recordUndo) {
                spillGrowingEntry(entry);
            }
        }
        if (recordUndo) {
            entry.spilled = false;
            undoStack_.push_back(std::move(entry));
            redoStack_.clear();
            enforceUndoLimits();
        }
    }

    if (updateBackend && backendReady() && !touched.empty()) {
        if (rec.layerId == activeLayerId_) {
            uploadActiveLayerToBackend(true);
            if (finalMode_) {
                updateFinalTilesForRect(CanvasRect{0, 0, cw, ch});
            }
        } else {
            syncBackendLayersAndComposites();
        }
    }
    return ES_OK;
}

// --- Calques de réglage -----------------------------------------------------------------------------

int Engine::adjustLayerAdd(int parentId, int indexInParent, const es_adjust_v2* adj) {
    if (!docOpen_ || !tileStore_ || strokeActive_ || transform_.active || !deferredReplay_.empty()) {
        return ES_ERR_STATE;
    }
    if (adj == nullptr || adj->struct_size < sizeof(es_adjust_v2) || !validAdjust(*adj) || parentId < 0 ||
        (parentId > 0 && !isGroupNode(parentId))) {
        return ES_ERR_ARGUMENT;
    }
    const auto parent = static_cast<std::uint32_t>(parentId);
    if (indexInParent < -1 || indexInParent > static_cast<int>(childIndices(parent).size())) {
        return ES_ERR_ARGUMENT;
    }
    if (pixelLayerCount() >= static_cast<int>(limits_.max_layers)) {
        return ES_ERR_LIMIT;
    }
    if (nextLayerId_ > 0xFFFEu) {
        return ES_ERR_MEMORY;
    }
    flushAndCollectReadbacks();

    AdjustLayerRecord rec{};
    rec.op = 1;
    rec.layerId = nextLayerId_;
    rec.parentId = parent;
    rec.indexInParent = indexInParent;
    rec.adjust = adjustV2FromC(*adj, rec.layerId);

    std::uint64_t seq = 0;
    const int jrc = appendJournal(RecordType::ADJUST_LAYER, encodeAdjustLayer(rec), &seq);
    if (jrc != ES_OK) {
        return jrc;
    }
    const int rc = executeAdjustLayer(rec, true, backendReady());
    if (rc != ES_OK) {
        return rc;
    }
    lastCompletedSeq_ = seq;
    return static_cast<int>(rec.layerId);
}

int Engine::adjustLayerSet(int id, const es_adjust_v2* adj) {
    if (!docOpen_ || !tileStore_ || strokeActive_ || transform_.active || !deferredReplay_.empty()) {
        return ES_ERR_STATE;
    }
    if (adj == nullptr || adj->struct_size < sizeof(es_adjust_v2) || !validAdjust(*adj) || id <= 0) {
        return ES_ERR_ARGUMENT;
    }
    const LayerState* node = findNode(static_cast<std::uint32_t>(id));
    if (node == nullptr || node->kind != ES_NODE_ADJUSTMENT) {
        return ES_ERR_ARGUMENT;
    }
    flushAndCollectReadbacks();

    AdjustLayerRecord rec{};
    rec.op = 2;
    rec.layerId = static_cast<std::uint32_t>(id);
    rec.parentId = node->parent_id;
    rec.adjust = adjustV2FromC(*adj, rec.layerId);

    std::uint64_t seq = 0;
    const int jrc = appendJournal(RecordType::ADJUST_LAYER, encodeAdjustLayer(rec), &seq);
    if (jrc != ES_OK) {
        return jrc;
    }
    const int rc = executeAdjustLayer(rec, true, backendReady());
    if (rc == ES_OK) {
        lastCompletedSeq_ = seq;
    }
    return rc;
}

int Engine::adjustLayerGet(int id, es_adjust_v2* out) const {
    if (out == nullptr || out->struct_size < sizeof(es_adjust_v2) || id <= 0) {
        return ES_ERR_ARGUMENT;
    }
    const LayerState* node = findNode(static_cast<std::uint32_t>(id));
    if (node == nullptr || node->kind != ES_NODE_ADJUSTMENT || !node->has_adjust) {
        return ES_ERR_ARGUMENT;
    }
    es_adjust_v2 v = paramsToC(node->adjust);
    v.struct_size = out->struct_size;
    *out = v;
    return ES_OK;
}

int Engine::executeAdjustLayer(const AdjustLayerRecord& rec, bool recordUndo, bool updateBackend) {
    if (rec.op == 1) {
        if (rec.layerId == 0 || rec.layerId > 0xFFFFu || findLayerIndex(rec.layerId) >= 0 ||
            (rec.parentId != 0 && !isGroupNode(static_cast<int>(rec.parentId))) || rec.indexInParent < -1 ||
            rec.indexInParent > static_cast<int>(childIndices(rec.parentId).size())) {
            return ES_ERR_ARGUMENT;
        }
        LayerState node;
        node.id = rec.layerId;
        node.kind = ES_NODE_ADJUSTMENT;
        node.parent_id = rec.parentId;
        node.opacity = 1.0f;
        node.blend_mode = ES_BLEND_NORMAL;
        node.visible = true;
        node.has_adjust = true;
        node.adjust = paramsFromRecord(rec.adjust);
        layers_.insert(layers_.begin() + flatPositionForChild(rec.parentId, rec.indexInParent), std::move(node));
        renumberLayers();
        nextLayerId_ = std::max(nextLayerId_, rec.layerId + 1u);
        if (recordUndo) {
            UndoEntry entry;
            entry.layerChange = LayerChange::Structure;
            entry.tree.activeLayerId = activeLayerId_;
            entry.tree.activeAfterId = activeLayerId_;
            entry.tree.takeOut.push_back(rec.layerId);
            entry.spilled = false;
            undoStack_.push_back(std::move(entry));
            redoStack_.clear();
            enforceUndoLimits();
        }
    } else if (rec.op == 2) {
        const int idx = findLayerIndex(rec.layerId);
        if (idx < 0 || layers_[static_cast<std::size_t>(idx)].kind != ES_NODE_ADJUSTMENT) {
            return ES_ERR_ARGUMENT;
        }
        // Étape annulable : layerState garde le calque d'avant, applyUndoRedo échange ses paramètres (layerChange
        // reste None, aucune tuile).
        LayerState& node = layers_[static_cast<std::size_t>(idx)];
        if (recordUndo) {
            UndoEntry entry;
            entry.layerState = node;
            entry.spilled = false;
            undoStack_.push_back(std::move(entry));
            redoStack_.clear();
            enforceUndoLimits();
        }
        node.has_adjust = true;
        node.adjust = paramsFromRecord(rec.adjust);
    } else {
        return ES_ERR_ARGUMENT;
    }
    if (updateBackend && backendReady()) {
        syncBackendLayersAndComposites();
    }
    return ES_OK;
}

// --- Composition ------------------------------------------------------------------------------------

void Engine::applyAdjustLayerToTileRange(const LayerState& adjLayer, int tx, int ty, std::size_t pStart,
                                         std::size_t pEnd, std::uint8_t* acc, std::uint8_t* tmpTile,
                                         std::uint8_t* maskTile, bool previewOpacity) const {
    if (!adjLayer.has_adjust || acc == nullptr || tmpTile == nullptr || pEnd <= pStart || pEnd > kTileBytes) {
        return;
    }
    const es_adjust_v2 adj = paramsToC(adjLayer.adjust);
    if (isAdjustV2Identity(adj)) {
        return;
    }
    const float op = effectiveLayerOpacity(adjLayer, previewOpacity);
    const std::uint8_t opByte = pixel_math::floatToByte(std::clamp(op, 0.0f, 1.0f));
    if (opByte == 0u) {
        return;
    }
    constexpr std::size_t kRowBytes = kTileWidth * 4u;
    const int row0 = static_cast<int>(pStart / kRowBytes);
    const int rows = static_cast<int>((pEnd - pStart) / kRowBytes);
    if (rows <= 0) {
        return;
    }
    // Les filtres spatiaux ne voient que la tuile (et les lignes demandées) : pas de voisinage ici.
    std::memcpy(tmpTile, acc + pStart, pEnd - pStart);
    applyAdjustV2Region(reinterpret_cast<std::uint32_t*>(tmpTile), kTile, rows, kTile, tx * kTile, ty * kTile + row0,
                        adj, nullptr, 0);

    const std::uint8_t* mask = nullptr;
    std::vector<std::uint8_t> ownMask;
    if (hasActiveMask(adjLayer)) {
        if (maskTile == nullptr) {
            ownMask.resize(kMaskTileBytes);
            maskTile = ownMask.data();
        }
        readMaskTile(adjLayer, tx, ty, maskTile);
        mask = maskTile;
    }
    if (mask == nullptr && opByte == 255u) {
        std::memcpy(acc + pStart, tmpTile, pEnd - pStart);
        return;
    }
    for (std::size_t p = pStart; p < pEnd; p += 4u) {
        const std::uint8_t k = mask != nullptr ? pixel_math::mul255(opByte, mask[p / 4u]) : opByte;
        const std::uint8_t inv = static_cast<std::uint8_t>(255u - k);
        for (std::size_t c = 0; c < 4u; ++c) {
            const unsigned v = static_cast<unsigned>(pixel_math::mul255(tmpTile[p - pStart + c], k)) +
                               pixel_math::mul255(acc[p + c], inv);
            acc[p + c] = static_cast<std::uint8_t>(std::min(v, 255u));
        }
    }
}

} // namespace esquisse
