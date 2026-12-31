// Aide à l'ombrage (piste 20) : ombre portée de l'encrage selon la direction de la lumière, calculée tuile par tuile
// sur un nouveau calque en mode « produit ». Seuls les paramètres vont au journal ; le rejeu refait le calcul.
#include "core/Engine.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

#include "innovations/PcStudioTools.hpp"
#include "tiles/TileConstants.hpp"

namespace esquisse {

namespace {
constexpr int kSide = static_cast<int>(kTileWidth);
}

int Engine::shadingPass(int sourceId, float lightDirX, float lightDirY, int distancePx, std::uint32_t argb) {
    if (!docOpen_ || !tileStore_ || strokeActive_ || transform_.active || !deferredReplay_.empty()) {
        return ES_ERR_STATE;
    }
    const float length = std::hypot(lightDirX, lightDirY);
    const int source = sourceId > 0 ? findLayerIndex(static_cast<std::uint32_t>(sourceId)) : -1;
    if (source < 0 || layers_[static_cast<std::size_t>(source)].isGroup() || !(length > 1e-4f) ||
        !std::isfinite(length) || distancePx < 1 || distancePx > ShadingAssist::kMaxDistancePx || (argb >> 24) == 0u) {
        return ES_ERR_ARGUMENT;
    }
    if (pixelLayerCount() >= static_cast<int>(limits_.max_layers)) return ES_ERR_LIMIT;
    if (nextLayerId_ > 0xFFFFu) return ES_ERR_MEMORY;

    LayerOpPayload op{};
    op.op = LayerOpKind::ShadePass;
    op.layerId = static_cast<std::uint32_t>(sourceId);
    op.newLayerId = nextLayerId_;
    op.shadeStepX = static_cast<std::int32_t>(std::lround(lightDirX / length * 65536.0f));
    op.shadeStepY = static_cast<std::int32_t>(std::lround(lightDirY / length * 65536.0f));
    op.shadeDistance = static_cast<std::uint32_t>(distancePx);
    op.shadeArgb = argb;

    flushAndCollectReadbacks();
    // Les tuiles sont calculées d'abord : si une lecture échoue, ni journal, ni calque, ni identifiant consommé.
    std::vector<TileKey> written;
    if (const int rc = renderShadow(op, written); rc != ES_OK) return rc;
    std::uint64_t seq = 0;
    const int jrc = appendJournal(RecordType::LAYER_OP, encodeLayerOp(op), &seq);
    if (jrc != ES_OK) {
        for (const TileKey key : written) storeTile(key, nullptr);
        return jrc;
    }
    commitShadow(op, written, backendReady());
    lastCompletedSeq_ = seq;
    return static_cast<int>(op.newLayerId);
}

int Engine::applyShadePass(const LayerOpPayload& op, bool updateBackend) {
    std::vector<TileKey> written;
    if (const int rc = renderShadow(op, written); rc != ES_OK) return rc;
    commitShadow(op, written, updateBackend);
    return ES_OK;
}

// Écrit les tuiles du futur calque d'ombre ; en cas d'échec, les retire toutes.
int Engine::renderShadow(const LayerOpPayload& op, std::vector<TileKey>& written) {
    const int source = findLayerIndex(op.layerId);
    if (source < 0 || findLayerIndex(op.newLayerId) >= 0 || op.shadeDistance < 1u ||
        op.shadeDistance > static_cast<std::uint32_t>(ShadingAssist::kMaxDistancePx)) {
        return ES_ERR_CORRUPTED;
    }
    const LayerState ink = layers_[static_cast<std::size_t>(source)];
    const auto inkId = static_cast<std::uint16_t>(ink.id);
    const auto shadowId = static_cast<std::uint16_t>(op.newLayerId);
    std::vector<std::uint8_t> tile(kTileBytes), out(kTileBytes);
    // Alpha de l'encrage sur la tuile et ses huit voisines (la portée reste inférieure à une tuile).
    std::vector<std::uint8_t> alpha(static_cast<std::size_t>(9 * kSide * kSide));
    const ShadingAssist::Params params{op.shadeStepX, op.shadeStepY, static_cast<int>(op.shadeDistance), op.shadeArgb};
    for (int ty = 0; ty < static_cast<int>(tilesY_); ++ty) {
        for (int tx = 0; tx < static_cast<int>(tilesX_); ++tx) {
            std::fill(alpha.begin(), alpha.end(), 0u);
            bool inked = false;
            for (int n = 0; n < 9; ++n) {
                const int nx = tx + n % 3 - 1;
                const int ny = ty + n / 3 - 1;
                if (nx < 0 || ny < 0 || nx >= static_cast<int>(tilesX_) || ny >= static_cast<int>(tilesY_)) continue;
                const TileKey key = makeTileKey(inkId, static_cast<std::uint16_t>(nx), static_cast<std::uint16_t>(ny));
                if (ink.requiresRasterProjection()) {
                    projectRasterLayerTile(ink, nx, ny, tile.data());
                } else {
                    if (tileStore_->state(key) == TileState::Empty) continue;
                    if (!tileStore_->read(key, tile.data())) {
                        for (const TileKey done : written) storeTile(done, nullptr);
                        return ES_ERR_IO;
                    }
                    applyLayerMask(key, tile.data());
                }
                std::uint8_t* plane = alpha.data() + static_cast<std::size_t>(n) * kSide * kSide;
                for (std::size_t i = 0; i < static_cast<std::size_t>(kSide) * kSide; ++i) {
                    plane[i] = tile[i * 4u + 3u];
                    inked = inked || plane[i] >= ShadingAssist::kInkAlpha;
                }
            }
            if (!inked) continue;
            const int width = std::min(kSide, static_cast<int>(cfg_.canvas_w) - tx * kSide);
            const int height = std::min(kSide, static_cast<int>(cfg_.canvas_h) - ty * kSide);
            if (!ShadingAssist::shadeTile(alpha.data(), width, height, params, out.data())) continue;
            const TileKey key = makeTileKey(shadowId, static_cast<std::uint16_t>(tx), static_cast<std::uint16_t>(ty));
            storeTile(key, out.data());
            written.push_back(key);
        }
    }
    return ES_OK;
}

void Engine::commitShadow(const LayerOpPayload& op, const std::vector<TileKey>& written, bool updateBackend) {
    const int source = findLayerIndex(op.layerId);
    LayerState shadow;
    shadow.id = op.newLayerId;
    shadow.parent_id = layers_[static_cast<std::size_t>(source)].parent_id;
    shadow.opacity = 1.0f;
    shadow.blend_mode = ES_BLEND_MULTIPLY;
    shadow.visible = true;
    shadow.name = "Ombre " + std::to_string(op.newLayerId);
    layers_.insert(layers_.begin() + source + 1, shadow);
    normalizeLayerTree(layers_);
    nextLayerId_ = std::max(nextLayerId_, op.newLayerId + 1u);
    dirtyKeys_.insert(written.begin(), written.end());

    UndoEntry entry;
    entry.layerChange = LayerChange::Remove;
    entry.layerState.id = op.newLayerId;
    undoStack_.push_back(std::move(entry));
    redoStack_.clear();
    enforceUndoLimits();
    if (updateBackend && backendReady()) syncBackendLayersAndComposites();
}

} // namespace esquisse
