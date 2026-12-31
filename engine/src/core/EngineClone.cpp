#include "core/Engine.hpp"

#include <algorithm>
#include <cmath>
#include <memory>
#include <utility>
#include <vector>

#include "core/HistoryPreview.hpp"
#include "core/RecordCodec.hpp"
#include "core/RenderBackend.hpp"
#include "tiles/TileConstants.hpp"

namespace esquisse {

int Engine::setCloneSource(float srcX, float srcY, int layerId, bool aligned) {
    if (!docOpen_ || strokeActive_ || !deferredReplay_.empty()) {
        return ES_ERR_STATE;
    }
    if (!std::isfinite(srcX) || !std::isfinite(srcY)) {
        return ES_ERR_ARGUMENT;
    }
    if (layerId < -1) {
        return ES_ERR_ARGUMENT;
    }
    if (layerId > 0 && findLayerIndex(static_cast<std::uint32_t>(layerId)) < 0) {
        return ES_ERR_ARGUMENT;
    }
    CloneSourceRecord rec;
    rec.active = true;
    rec.srcX = srcX;
    rec.srcY = srcY;
    rec.layerId = layerId;
    rec.aligned = aligned;
    std::uint64_t seq = 0;
    const int jrc = appendJournal(RecordType::CLONE_SOURCE, encodeCloneSource(rec), &seq);
    if (jrc != ES_OK) {
        return jrc;
    }
    cloneSource_ = rec;
    cloneOffsetSet_ = false;
    cloneOffsetX_ = 0.0f;
    cloneOffsetY_ = 0.0f;
    if (backendReady()) {
        backend_->setCloneSource(srcX, srcY, layerId, aligned);
    }
    lastCompletedSeq_ = seq;
    return ES_OK;
}

int Engine::clearCloneSource() {
    if (!docOpen_ || strokeActive_ || !deferredReplay_.empty()) {
        return ES_ERR_STATE;
    }
    if (!cloneSource_.active) {
        return ES_OK;
    }
    CloneSourceRecord rec;
    std::uint64_t seq = 0;
    const int jrc = appendJournal(RecordType::CLONE_SOURCE, encodeCloneSource(rec), &seq);
    if (jrc != ES_OK) {
        return jrc;
    }
    cloneSource_ = rec;
    cloneOffsetSet_ = false;
    cloneOffsetX_ = 0.0f;
    cloneOffsetY_ = 0.0f;
    if (backendReady()) {
        backend_->clearCloneSource();
        backend_->clearCloneSourceTiles();
    }
    lastCompletedSeq_ = seq;
    return ES_OK;
}

void Engine::populateCloneSourceTiles() {
    if (!backendReady() || !tileStore_ || !cloneSource_.active) {
        return;
    }
    backend_->clearCloneSourceTiles();
    const int targetId = cloneSource_.layerId;
    if (targetId == 0) {
        // Composite visible (sans papier pour ne pas cloner du fond opaque sur un autre calque).
        std::vector<std::uint8_t> comp(kTileBytes), layerTile(kTileBytes), clipTile(kTileBytes);
        for (int ty = 0; ty < static_cast<int>(tilesY_); ++ty) {
            for (int tx = 0; tx < static_cast<int>(tilesX_); ++tx) {
                composeTileRowsWithScratch(tx, ty, 0, static_cast<int>(kTileHeight),
                                           comp.data(), false, layerTile, clipTile);
                backend_->setCloneSourceTile(tx, ty, comp.data());
            }
        }
        return;
    }
    const std::uint32_t lid = (targetId < 0) ? activeLayerId_ : static_cast<std::uint32_t>(targetId);
    const int idx = findLayerIndex(lid);
    if (idx < 0) {
        return;
    }
    const LayerState& node = layers_[static_cast<std::size_t>(idx)];
    if (node.isGroup()) {
        std::vector<std::uint8_t> content(kTileBytes), layerTile(kTileBytes), clipTile(kTileBytes);
        for (int ty = 0; ty < static_cast<int>(tilesY_); ++ty) {
            for (int tx = 0; tx < static_cast<int>(tilesX_); ++tx) {
                ComposeJob job{tx, ty, 0, kTileBytes, 0, static_cast<int>(layers_.size()), true,
                               layerTile.data(), clipTile.data(), false};
                if (!subtreeHasPixels(job, idx)) {
                    backend_->setCloneSourceTile(tx, ty, nullptr);
                    continue;
                }
                composeGroupContent(job, idx, content.data());
                backend_->setCloneSourceTile(tx, ty, content.data());
            }
        }
        return;
    }
    std::vector<std::uint8_t> tile(kTileBytes);
    for (int ty = 0; ty < static_cast<int>(tilesY_); ++ty) {
        for (int tx = 0; tx < static_cast<int>(tilesX_); ++tx) {
            const TileKey k = makeTileKey(static_cast<std::uint16_t>(lid),
                                          static_cast<std::uint16_t>(tx),
                                          static_cast<std::uint16_t>(ty));
            if (tileStore_->state(k) == TileState::Empty) {
                backend_->setCloneSourceTile(tx, ty, nullptr);
                continue;
            }
            tileStore_->read(k, tile.data());
            applyLayerMask(k, tile.data());
            backend_->setCloneSourceTile(tx, ty, tile.data());
        }
    }
}

int Engine::setTileablePreview(int mode) {
    if (mode < 0 || mode > 3) {
        return ES_ERR_ARGUMENT;
    }
    tileableMode_ = mode;
    if (backendReady()) {
        backend_->setTileableMode(mode);
    }
    return ES_OK;
}

int Engine::registerBrushTip(int tipId, const std::uint8_t* alpha, int w, int h) {
    if (tipId < 0 || alpha == nullptr || w < 1 || h < 1 || w > 256 || h > 256) {
        return ES_ERR_ARGUMENT;
    }
    if (backend_ == nullptr) {
        return ES_ERR_STATE;
    }
    const std::size_t size = static_cast<std::size_t>(w) * static_cast<std::size_t>(h);
    const auto it = brushTips_.find(tipId);
    if (it != brushTips_.end() && it->second->w == w && it->second->h == h &&
        std::equal(it->second->alpha.begin(), it->second->alpha.end(), alpha)) {
        return ES_OK;
    }
    auto tip = std::make_shared<BrushTip>();
    tip->w = w;
    tip->h = h;
    tip->alpha.assign(alpha, alpha + size);
    if (!backend_->registerBitmapTip(tipId, alpha, w, h)) {
        return ES_ERR_ARGUMENT;
    }
    brushTips_[tipId] = std::move(tip);
    historyPreview_.reset();   // son moteur a été construit avec l'ancien registre
    return ES_OK;
}

bool Engine::findBrushTip(int tipId, const std::uint8_t*& outAlpha, int& outW, int& outH) const noexcept {
    if (tipId < 0) {
        return false;
    }
    const auto it = brushTips_.find(tipId);
    if (it == brushTips_.end() || !it->second || it->second->alpha.empty() || it->second->w <= 0 || it->second->h <= 0) {
        return false;
    }
    outAlpha = it->second->alpha.data();
    outW = it->second->w;
    outH = it->second->h;
    return true;
}

std::vector<WetTileEntry> Engine::collectWetTilesForSave() const {
    std::vector<WetTileEntry> out;
    out.reserve(wetTiles_.size());
    for (const auto& [key, st] : wetTiles_) {
        (void)key;
        WetTileEntry e;
        e.tile_key = st.tileKey;
        e.wetness = st.wetness;
        e.pigment_argb = st.pigmentArgb;
        e.last_touch_seq = st.lastTouchSeq;
        e.deposited_ms = st.depositedMs;
        e.has_timestamp = st.hasTimestamp;
        out.push_back(e);
    }
    std::sort(out.begin(), out.end(), [](const WetTileEntry& a, const WetTileEntry& b) {
        if (a.last_touch_seq != b.last_touch_seq) {
            return a.last_touch_seq < b.last_touch_seq;
        }
        return a.tile_key < b.tile_key;
    });
    if (out.size() > kMaxWetTiles) {
        out.erase(out.begin(), out.begin() + static_cast<std::ptrdiff_t>(out.size() - kMaxWetTiles));
    }
    return out;
}

}  // namespace esquisse
