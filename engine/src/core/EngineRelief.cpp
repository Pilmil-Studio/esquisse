// Évolution 25 : relief d'empâtement 2,5D (specs/evolutions/25-empatement.md).
//
// La hauteur est un plan de tuiles 8 bits du magasin (kLayerHeightPlane) : historique, state.bin et compression sont
// ceux des masques. Elle n'est écrite qu'au lever du trait, à partir des tampons : le résultat ne dépend pas du rendu.
#include "core/Engine.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "innovations/PigmentPhysics.hpp"
#include "render_cpu/PixelMath.hpp"
#include "selection/SelectionMask.hpp"
#include "tiles/TileConstants.hpp"

namespace esquisse {

namespace {

constexpr int kSide = ImpastoLighting::kSide;
constexpr std::size_t kPixels = static_cast<std::size_t>(kSide) * kSide;
// Épaisseur d'un passage à pleine couverture, sur 255.
constexpr float kStrokeThickness = 96.0f;
// Pire cas des hauteurs de tous les calques en relief : deux calques en 4096², huit en 2048².
constexpr std::size_t kReliefBudgetBytes = std::size_t{32} * 1024u * 1024u;
constexpr std::size_t kOverlayCacheTiles = 16;

TileKey heightKey(std::uint32_t layerId, int tx, int ty) noexcept {
    return makeTileKey(static_cast<std::uint16_t>(layerId), static_cast<std::uint16_t>(tx),
                       static_cast<std::uint16_t>(ty)) | kLayerHeightPlane;
}

} // namespace

bool Engine::activeReliefShown() const noexcept {
    const int idx = findLayerIndex(activeLayerId_);
    return idx >= 0 && reliefShown(layers_[static_cast<std::size_t>(idx)]);
}

bool Engine::reliefFits(std::uint32_t ignoredId) const noexcept {
    std::size_t count = 1;
    for (const LayerState& l : layers_) {
        if (l.relief && l.id != ignoredId) ++count;
    }
    return count * tilesX_ * tilesY_ * kMaskTileBytes <= kReliefBudgetBytes;
}

bool Engine::reliefAllowsCanvas(int width, int height) const noexcept {
    const auto tiles = [](int w, int h) {
        return static_cast<std::size_t>((w + kSide - 1) / kSide) * static_cast<std::size_t>((h + kSide - 1) / kSide);
    };
    std::size_t count = 0;
    for (const LayerState& l : layers_) count += l.relief ? 1u : 0u;
    const std::size_t after = tiles(width, height);
    return after <= static_cast<std::size_t>(tilesX_) * tilesY_ || count * after * kMaskTileBytes <= kReliefBudgetBytes;
}

bool Engine::clampReliefBudget() noexcept {
    const std::size_t perLayer = static_cast<std::size_t>(tilesX_) * tilesY_ * kMaskTileBytes;
    std::size_t used = 0;
    bool changed = false;
    for (LayerState& l : layers_) {
        if (!l.relief) continue;
        if (used + perLayer > kReliefBudgetBytes) {
            l.relief = false;   // les hauteurs restent : réactivable quand la place revient
            changed = true;
        } else {
            used += perLayer;
        }
    }
    return changed;
}

bool Engine::layerHasHeights(std::uint32_t layerId) const {
    for (int ty = 0; ty < static_cast<int>(tilesY_); ++ty) {
        for (int tx = 0; tx < static_cast<int>(tilesX_); ++tx) {
            if (tileStore_->state(heightKey(layerId, tx, ty)) != TileState::Empty) return true;
        }
    }
    return false;
}

int Engine::setLayerRelief(int id, bool enabled) {
    if (!docOpen_ || strokeActive_ || transform_.active || !deferredReplay_.empty()) {
        return ES_ERR_STATE;
    }
    const int idx = id > 0 ? findLayerIndex(static_cast<std::uint32_t>(id)) : -1;
    if (idx < 0) {
        return ES_ERR_ARGUMENT;
    }
    const LayerState& layer = layers_[static_cast<std::size_t>(idx)];
    if (layer.relief == enabled) {
        return ES_OK;
    }
    if (enabled) {
        if (layer.kind != kNodeLayer || layer.has_text || layer.requiresRasterProjection()) {
            return ES_ERR_ARGUMENT;
        }
        if (!reliefFits(layer.id)) {
            return ES_ERR_MEMORY;
        }
    }
    flushAndCollectReadbacks();

    LayerOpPayload op{};
    op.op = LayerOpKind::SetRelief;
    op.layerId = static_cast<std::uint32_t>(id);
    op.maskFlag = enabled;
    std::uint64_t seq = 0;
    const int jrc = appendJournal(RecordType::LAYER_OP, encodeLayerOp(op), &seq);
    if (jrc != ES_OK) {
        return jrc;
    }
    const int rc = applyLayerOp(op, true);
    if (rc == ES_OK) {
        lastCompletedSeq_ = seq;
    }
    return rc;
}

int Engine::layerRelief(int id) const noexcept {
    const int idx = docOpen_ && id > 0 ? findLayerIndex(static_cast<std::uint32_t>(id)) : -1;
    if (idx < 0) {
        return ES_ERR_ARGUMENT;
    }
    return layers_[static_cast<std::size_t>(idx)].relief ? 1 : 0;
}

bool Engine::reliefFactors(std::uint32_t layerId, int tx, int ty, std::int16_t* out) const {
    bool present[3][3] = {};
    bool any = false;
    for (int j = 0; j < 3; ++j) {
        for (int i = 0; i < 3; ++i) {
            const int nx = tx + i - 1;
            const int ny = ty + j - 1;
            present[j][i] = nx >= 0 && ny >= 0 && nx < static_cast<int>(tilesX_) && ny < static_cast<int>(tilesY_) &&
                            tileStore_->state(heightKey(layerId, nx, ny)) != TileState::Empty;
            any = any || present[j][i];
        }
    }
    if (!any) {
        return false;
    }

    constexpr int kWindow = ImpastoLighting::kWindow;
    reliefWindow_.assign(static_cast<std::size_t>(kWindow) * kWindow, 0u);
    reliefSource_.resize(kMaskTileBytes);
    const int cw = static_cast<int>(cfg_.canvas_w);
    const int ch = static_cast<int>(cfg_.canvas_h);
    // Hors toile, la bordure répète le dernier pixel : pas de fausse arête au bord de la feuille.
    const int originX = tx * kSide - 1;
    const int originY = ty * kSide - 1;
    const int lastX = std::min(kWindow - 1, cw - 1 - originX);   // dernière colonne de la fenêtre dans la toile
    const int lastY = std::min(kWindow - 1, ch - 1 - originY);
    const int firstX = originX < 0 ? 1 : 0;
    const int firstY = originY < 0 ? 1 : 0;
    for (int j = 0; j < 3; ++j) {
        for (int i = 0; i < 3; ++i) {
            if (!present[j][i]) {
                continue;
            }
            // Part de la fenêtre couverte par cette tuile : une bordure d'un pixel ou les 256 du centre.
            const int x0 = std::max(firstX, i == 0 ? 0 : i == 1 ? 1 : kWindow - 1);
            const int x1 = std::min(lastX + 1, i == 0 ? 1 : i == 1 ? kWindow - 1 : kWindow);
            const int y0 = std::max(firstY, j == 0 ? 0 : j == 1 ? 1 : kWindow - 1);
            const int y1 = std::min(lastY + 1, j == 0 ? 1 : j == 1 ? kWindow - 1 : kWindow);
            if (x0 >= x1 || y0 >= y1) {
                continue;
            }
            tileStore_->read(heightKey(layerId, tx + i - 1, ty + j - 1), reliefSource_.data());
            const int bx = (tx + i - 1) * kSide;
            const int by = (ty + j - 1) * kSide;
            for (int wy = y0; wy < y1; ++wy) {
                std::memcpy(reliefWindow_.data() + static_cast<std::size_t>(wy) * kWindow + x0,
                            reliefSource_.data() + static_cast<std::size_t>(originY + wy - by) * kSide + (originX + x0 - bx),
                            static_cast<std::size_t>(x1 - x0));
            }
        }
    }
    for (int wy = firstY; wy <= lastY; ++wy) {
        std::uint8_t* row = reliefWindow_.data() + static_cast<std::size_t>(wy) * kWindow;
        if (firstX > 0) row[0] = row[1];
        for (int wx = lastX + 1; wx < kWindow; ++wx) row[wx] = row[lastX];
    }
    if (firstY > 0) std::memcpy(reliefWindow_.data(), reliefWindow_.data() + kWindow, kWindow);
    for (int wy = lastY + 1; wy < kWindow; ++wy) {
        std::memcpy(reliefWindow_.data() + static_cast<std::size_t>(wy) * kWindow,
                    reliefWindow_.data() + static_cast<std::size_t>(lastY) * kWindow, kWindow);
    }
    ImpastoLighting::factors(reliefWindow_.data(), out);
    return true;
}

void Engine::applyRelief(const LayerState& layer, int tx, int ty, std::uint8_t* px, std::size_t pStart,
                         std::size_t pEnd) const {
    if (!reliefShown(layer) || !tileStore_) {
        return;
    }
    reliefFactors_.resize(kPixels);
    if (reliefFactors(layer.id, tx, ty, reliefFactors_.data())) {
        ImpastoLighting::shade(px, reliefFactors_.data(), pStart / 4u, pEnd / 4u);
    }
}

void Engine::applyActiveReliefOverlay(int tx, int ty, int activeIdx, float opacity) {
    if (activeIdx < 0 || maskSurfaceLive_) {
        return;
    }
    const LayerState& layer = layers_[static_cast<std::size_t>(activeIdx)];
    std::uint32_t tint = 0u;
    float animationOpacity = 1.0f;
    if (!reliefShown(layer) || !layerVisible(layer) || !shouldComposeLayer(layer.id, tint, animationOpacity)) {
        return;
    }
    if (opacity < 0.0f) {
        opacity = effectiveLayerOpacity(layer, true) * ancestorOpacity(activeIdx, true) * animationOpacity;
    }
    if (opacity <= 0.0f) {
        return;
    }

    const std::uint32_t packed = (static_cast<std::uint32_t>(ty) << 16) | static_cast<std::uint32_t>(tx);
    const std::vector<std::uint8_t>* overlay = nullptr;
    if (strokeActive_) {
        const auto found = reliefOverlayCache_.find(packed);
        if (found != reliefOverlayCache_.end()) overlay = &found->second;
    }
    if (overlay == nullptr) {
        const TileKey color = makeTileKey(static_cast<std::uint16_t>(layer.id), static_cast<std::uint16_t>(tx),
                                          static_cast<std::uint16_t>(ty));
        if (tileStore_->state(color) == TileState::Empty) {
            return;
        }
        reliefFactors_.resize(kPixels);
        if (!reliefFactors(layer.id, tx, ty, reliefFactors_.data())) {
            return;
        }
        reliefOverlay_.resize(kTileBytes);
        std::vector<std::uint8_t> pixels(kTileBytes);
        tileStore_->read(color, pixels.data());
        applyLayerMask(color, pixels.data());
        ImpastoLighting::overlay(pixels.data(), reliefFactors_.data(), reliefOverlay_.data());
        overlay = &reliefOverlay_;
        if (strokeActive_) {
            if (reliefOverlayCache_.size() >= kOverlayCacheTiles) reliefOverlayCache_.clear();
            overlay = &reliefOverlayCache_.emplace(packed, reliefOverlay_).first->second;
        }
    }

    std::vector<std::uint8_t> clip;
    const int baseIdx = findClipBaseIndex(activeIdx);
    if (baseIdx >= 0) {
        const LayerState& base = layers_[static_cast<std::size_t>(baseIdx)];
        const TileKey baseKey = makeTileKey(static_cast<std::uint16_t>(base.id), static_cast<std::uint16_t>(tx),
                                            static_cast<std::uint16_t>(ty));
        if (!layerVisible(base)) {
            return;
        }
        clip.assign(kTileBytes, 0u);
        if (base.requiresRasterProjection()) {
            projectRasterLayerTile(base, tx, ty, clip.data());
        } else if (tileStore_->state(baseKey) != TileState::Empty) {
            tileStore_->read(baseKey, clip.data());
            applyLayerMask(baseKey, clip.data());
        }
    }
    backend_->finalTileApply(overlay->data(), opacity, BlendMode::Normal, clip.empty() ? nullptr : clip.data());
}

bool Engine::strokeUsesRelief(std::uint32_t layerId, int preset, bool targetMask) const noexcept {
    const int idx = findLayerIndex(layerId);
    if (idx < 0 || targetMask || preset == ES_BRUSH_SMUDGE || preset == ES_BRUSH_CLONE) {
        return false;
    }
    const LayerState& layer = layers_[static_cast<std::size_t>(idx)];
    // Verrou alpha : on recolore la matière présente, sans épaisseur ajoutée ni retirée.
    return reliefShown(layer) && !layer.alpha_lock;
}

void Engine::depositRelief(std::uint32_t layerId, const std::vector<Dab>& dabs, const StrokeStyle& style,
                           int tileableMode, const std::vector<std::uint32_t>& touched, UndoEntry& entry) {
    const int cw = static_cast<int>(cfg_.canvas_w);
    const int ch = static_cast<int>(cfg_.canvas_h);
    const bool wrapX = tileableMode == 1 || tileableMode == 2;
    const bool wrapY = tileableMode == 1 || tileableMode == 3;
    const float opacity = std::clamp(style.opacity, 0.0f, 1.0f);

    std::vector<std::uint16_t> cover(kPixels);
    std::vector<std::uint8_t> heights(kMaskTileBytes);
    std::vector<std::uint8_t> pixels(kTileBytes);
    for (const std::uint32_t packed : touched) {
        const int tx = static_cast<int>(packed & 0xFFFFu);
        const int ty = static_cast<int>(packed >> 16);
        const TileKey key = heightKey(layerId, tx, ty);
        const bool had = tileStore_->state(key) != TileState::Empty;
        if (style.erase && !had) {
            continue;
        }
        const int ox = tx * kSide;
        const int oy = ty * kSide;
        const int tileW = std::min(kSide, cw - ox);
        const int tileH = std::min(kSide, ch - oy);

        const std::uint8_t* selection = nullptr;
        if (strokeSelActive_ && strokeSelCache_) {
            const SelectionTileKind kind = strokeSelCache_->get(tx, ty, selection);
            if (kind == SelectionTileKind::Empty) continue;
            if (kind != SelectionTileKind::Partial) selection = nullptr;
        }

        // Couverture du trait : la même accumulation que le masque humide.
        std::fill(cover.begin(), cover.end(), std::uint16_t{0});
        for (const Dab& dab : dabs) {
            if (dab.radius <= 0.0f || dab.flow <= 0.0f) continue;
            const float reach = dabBoundsRadius(dab);
            int x0 = static_cast<int>(std::floor(dab.x - reach));
            int y0 = static_cast<int>(std::floor(dab.y - reach));
            int x1 = static_cast<int>(std::ceil(dab.x + reach));
            int y1 = static_cast<int>(std::ceil(dab.y + reach));
            if (!wrapX) {
                x0 = std::max(ox, x0);
                x1 = std::min(ox + tileW, x1);
            }
            if (!wrapY) {
                y0 = std::max(oy, y0);
                y1 = std::min(oy + tileH, y1);
            }
            const float flow = std::clamp(dab.flow, 0.0f, 1.0f);
            const pixel_math::DabFrame frame = pixel_math::makeDabFrame(dab);
            for (int y = y0; y < y1; ++y) {
                const int ly = (wrapY ? ((y % ch) + ch) % ch : y) - oy;
                if (ly < 0 || ly >= tileH) continue;
                const float dy = static_cast<float>(y) + 0.5f - dab.y;
                for (int x = x0; x < x1; ++x) {
                    const int lx = (wrapX ? ((x % cw) + cw) % cw : x) - ox;
                    if (lx < 0 || lx >= tileW) continue;
                    std::uint16_t& w = cover[static_cast<std::size_t>(ly) * kSide + static_cast<std::size_t>(lx)];
                    if (w == 65535u) continue;   // saturé : inutile de mesurer la distance
                    const float dx = static_cast<float>(x) + 0.5f - dab.x;
                    const float cov = pixel_math::dabCoverage(pixel_math::dabDistance(frame, dx, dy), frame.radius,
                                                              style.hardness);
                    if (cov <= 0.0f) continue;
                    w = static_cast<std::uint16_t>(
                        w + pixel_math::mul65535(static_cast<std::uint16_t>(65535u - w),
                                                 pixel_math::floatToU16(cov * flow)));
                }
            }
        }

        std::fill(heights.begin(), heights.end(), std::uint8_t{0});
        if (had) tileStore_->read(key, heights.data());
        const TileKey color = makeTileKey(static_cast<std::uint16_t>(layerId), static_cast<std::uint16_t>(tx),
                                          static_cast<std::uint16_t>(ty));
        std::fill(pixels.begin(), pixels.end(), std::uint8_t{0});
        if (tileStore_->state(color) != TileState::Empty) tileStore_->read(color, pixels.data());

        bool changed = false;
        for (std::size_t p = 0; p < kPixels; ++p) {
            if (cover[p] == 0u) continue;
            float t = static_cast<float>(cover[p]) / 65535.0f * opacity;
            if (selection != nullptr) t *= static_cast<float>(selection[p]) / 255.0f;
            if (t <= 0.0f) continue;
            const int before = heights[p];
            int after = 0;
            if (style.erase) {
                after = static_cast<int>(std::lround(static_cast<float>(before) * (1.0f - t)));
            } else {
                // Une matière effacée (alpha nul) a perdu son épaisseur : on repart de zéro.
                const int base = pixels[p * 4u + 3u] == 0u ? 0 : before;
                after = std::min(255, base + static_cast<int>(std::lround(t * kStrokeThickness)));
            }
            if (after != before) {
                heights[p] = static_cast<std::uint8_t>(after);
                changed = true;
            }
        }
        if (!changed) continue;
        UndoTileSnapshot snap = captureSnapshotFromStore(key);
        entry.ramBytes += snap.kind == UndoTileSnapshot::Kind::Uniform ? 4u : snap.data.size();
        entry.tiles.push_back(std::move(snap));
        storeTile(key, heights.data());
        dirtyKeys_.insert(key);
    }
    reliefOverlayCache_.clear();
}

void Engine::refreshReliefTiles(const std::vector<Dab>& dabs) {
    // L'éclairage déborde d'un pixel : tuiles des tampons élargis, et elles seules (pas le rectangle englobant).
    std::vector<Dab> wide = dabs;
    for (Dab& d : wide) d.radius += 2.0f;
    std::vector<std::uint32_t> tiles;
    collectTouchedTiles(wide, cfg_.canvas_w, cfg_.canvas_h, tiles, tileableMode_);
    for (const std::uint32_t packed : tiles) {
        updateFinalTile(static_cast<int>(packed & 0xFFFFu), static_cast<int>(packed >> 16));
    }
}

} // namespace esquisse
