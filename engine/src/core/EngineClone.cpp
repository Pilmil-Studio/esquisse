#include "core/Engine.hpp"

#include <algorithm>
#include <vector>

#include "core/RecordCodec.hpp"
#include "core/RenderBackend.hpp"

namespace esquisse {

int Engine::setCloneSource(float srcX, float srcY, int layerId, bool aligned) {
    if (!docOpen_ || strokeActive_ || !deferredReplay_.empty()) {
        return ES_ERR_STATE;
    }
    if (layerId < 0 || findLayerIndex(static_cast<std::uint32_t>(layerId)) < 0) {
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
    if (backendReady()) {
        backend_->clearCloneSource();
    }
    lastCompletedSeq_ = seq;
    return ES_OK;
}

int Engine::setTileablePreview(bool enabled) {
    tileablePreview_ = enabled;
    if (backendReady()) {
        backend_->setTileablePreview(enabled);
    }
    return ES_OK;
}

// Le registre des pointes vit dans le backend ; le rendu de trait y lit bitmapTipId.
int Engine::registerBrushTip(int tipId, const std::uint8_t* alpha, int w, int h) {
    if (tipId < 0 || alpha == nullptr || w < 1 || h < 1 || w > 256 || h > 256) {
        return ES_ERR_ARGUMENT;
    }
    if (backend_ == nullptr) {
        return ES_ERR_STATE;
    }
    return backend_->registerBitmapTip(tipId, alpha, w, h) ? ES_OK : ES_ERR_ARGUMENT;
}

void Engine::syncWetTilesToBackend() {
    if (backend_ != nullptr && !pendingWetTiles_.empty()) {
        std::vector<WetTileEntry> tiles = std::move(pendingWetTiles_);
        std::sort(tiles.begin(), tiles.end(), [](const WetTileEntry& a, const WetTileEntry& b) {
            return a.last_touch_seq < b.last_touch_seq;
        });
        backend_->clearWetTiles();
        for (const WetTileEntry& t : tiles) {
            const int layerId = static_cast<int>(t.tile_key >> 32);
            const int ty = static_cast<int>((t.tile_key >> 16) & 0xFFFFu);
            const int tx = static_cast<int>(t.tile_key & 0xFFFFu);
            backend_->touchWetTile(layerId, tx, ty, t.wetness, t.pigment_argb);
        }
    }
    pendingWetTiles_.clear();
}

std::vector<WetTileEntry> Engine::collectWetTilesForSave() const {
    if (backend_ != nullptr) {
        std::vector<WetTileEntry> tiles = backend_->exportWetTileEntries();
        if (!tiles.empty()) {
            return tiles;
        }
    }
    return pendingWetTiles_;
}

}  // namespace esquisse
