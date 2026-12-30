#include "core/Engine.hpp"

#include <algorithm>
#include <cstring>
#include <functional>
#include <cerrno>
#include <cstdio>
#include <sys/stat.h>
#include <unistd.h>

#include "selection/AffineLayerProjection.hpp"
#include "doc/posix_io.hpp"
#include "tiles/TileConstants.hpp"

namespace esquisse {
namespace {

constexpr int tileSide = static_cast<int>(kTileWidth);

class RasterSource final : public LiftedSource {
public:
    using ReadTile = std::function<void(int, int, std::uint8_t*)>;

    RasterSource(CanvasRect bounds, ReadTile read) : bounds_(bounds), read_(std::move(read)), tile_(kTileBytes) {}

    void readRegion(int x, int y, int width, int height, std::uint8_t* output) override {
        const int right = std::min(x + width, bounds_.x1);
        const int bottom = std::min(y + height, bounds_.y1);
        std::memset(output, 0, static_cast<std::size_t>(width) * height * 4u);
        for (int sy = std::max(y, bounds_.y0); sy < bottom;) {
            const int rows = std::min(tileSide - sy % tileSide, bottom - sy);
            for (int sx = std::max(x, bounds_.x0); sx < right;) {
                const int columns = std::min(tileSide - sx % tileSide, right - sx);
                read_(sx / tileSide, sy / tileSide, tile_.data());
                for (int row = 0; row < rows; ++row) {
                    const auto srcIndex = static_cast<std::size_t>(sy % tileSide + row) * tileSide + sx % tileSide;
                    const auto dstIndex = static_cast<std::size_t>(sy - y + row) * width + sx - x;
                    std::memcpy(output + dstIndex * 4u, tile_.data() + srcIndex * 4u,
                                static_cast<std::size_t>(columns) * 4u);
                }
                sx += columns;
            }
            sy += rows;
        }
    }

private:
    CanvasRect bounds_;
    ReadTile read_;
    std::vector<std::uint8_t> tile_;
};

} // namespace

SheetRasterSource* Engine::sheetRasterSource(const std::string& sheet, std::uint32_t id) const {
    if (!validLinkedSheetId(sheet) || id == 0 || id > 0xFFFFu) return nullptr;
    const auto key = std::make_pair(sheet, id);
    const auto found = sheetRasterSources_.find(key);
    if (found != sheetRasterSources_.end()) return found->second.get();

    const auto& base = assetSourceDir_.empty() ? docDir_ : assetSourceDir_;
    const auto end = base.find_last_not_of('/');
    if (end == std::string::npos) return nullptr;
    const auto split = base.rfind('/', end);
    if (split == std::string::npos || base.substr(split + 1, end - split) == sheet) return nullptr;
    auto source = std::make_unique<SheetRasterSource>();
    if (source->open(detail::joinPath(base.substr(0, split + 1), sheet), static_cast<std::uint16_t>(id)) != DocStatus::Ok) {
        source.reset();
    }
    if (sheetRasterSources_.size() >= 4) sheetRasterSources_.erase(sheetRasterSources_.begin());
    return sheetRasterSources_.emplace(key, std::move(source)).first->second.get();
}

int Engine::addSheetRasterLink(const std::string& sheet, int sourceId, int index) {
    if (!docOpen_ || strokeActive_ || transform_.active || !deferredReplay_.empty()) return ES_ERR_STATE;
    if (sourceId <= 0 || index < 0 || index > static_cast<int>(childIndices(0).size()) ||
        sheetRasterSource(sheet, static_cast<std::uint32_t>(sourceId)) == nullptr) return ES_ERR_ARGUMENT;
    if (pixelLayerCount() >= static_cast<int>(limits_.max_layers)) return ES_ERR_LIMIT;
    if (nextLayerId_ > 0xFFFFu) return ES_ERR_MEMORY;
    flushAndCollectReadbacks();

    LayerOpPayload op{};
    op.op = LayerOpKind::AddSheetRasterLink;
    op.layerId = nextLayerId_;
    op.parentId = static_cast<std::uint32_t>(sourceId);
    op.index = index;
    op.name = sheet;
    std::uint64_t seq = 0;
    const int written = appendJournal(RecordType::LAYER_OP, encodeLayerOp(op), &seq);
    if (written != ES_OK) return written;
    const int result = applyLayerOp(op, true);
    if (result != ES_OK) return result;
    lastCompletedSeq_ = seq;
    return static_cast<int>(op.layerId);
}

int Engine::sheetRasterLink(int id, std::string& sheet, bool& readable) const {
    if (!docOpen_) return ES_ERR_STATE;
    const int index = id > 0 ? findLayerIndex(static_cast<std::uint32_t>(id)) : -1;
    if (index < 0) return ES_ERR_ARGUMENT;
    const auto& layer = layers_[static_cast<std::size_t>(index)];
    sheet = layer.linked_sheet_id;
    readable = layer.linked_sheet_layer != 0 && sheetRasterSource(sheet, layer.linked_sheet_layer) != nullptr;
    return static_cast<int>(layer.linked_sheet_layer);
}

int Engine::detachSheetRasterLink(std::uint32_t id) {
    const auto& layer = layers_[findLayerIndex(id)];
    auto* source = sheetRasterSource(layer.linked_sheet_id, layer.linked_sheet_layer);
    if (source == nullptr) return ES_ERR_IO;
    flushAndCollectReadbacks();
    const auto assets = detail::joinPath(docDir_, "assets");
    if (::mkdir(assets.c_str(), 0755) != 0 && errno != EEXIST) return ES_ERR_IO;
    const auto assetId = std::to_string(nextSeq_);
    const auto snapshot = detail::joinPath(assets, "detach_" + assetId + ".tiles");
    const auto temporary = snapshot + ".tmp";
    ::unlink(temporary.c_str());

    TilePack pack;
    if (pack.open(temporary) != DocStatus::Ok) return ES_ERR_IO;
    std::vector<std::uint8_t> tile(kTileBytes);
    try {
        for (std::uint16_t ty = 0; ty < tilesY_; ++ty) {
            for (std::uint16_t tx = 0; tx < tilesX_; ++tx) {
                if (!source->readTile(tx, ty, tile.data())) {
                    ::unlink(temporary.c_str());
                    return ES_ERR_IO;
                }
                if (std::any_of(tile.begin(), tile.end(), [](std::uint8_t b) { return b != 0; })) {
                    pack.put(makeTileKey(static_cast<std::uint16_t>(id), tx, ty), tile);
                }
            }
        }
        if (pack.flush() != DocStatus::Ok || ::rename(temporary.c_str(), snapshot.c_str()) != 0 ||
            !detail::fsyncDir(assets)) {
            ::unlink(temporary.c_str());
            return ES_ERR_IO;
        }
    } catch (...) {
        ::unlink(temporary.c_str());
        return ES_ERR_IO;
    }
    pack.close();

    LayerOpPayload op{};
    op.op = LayerOpKind::DetachSheetRasterLink;
    op.layerId = id;
    op.name = assetId;
    std::uint64_t seq = 0;
    const int journal = appendJournal(RecordType::LAYER_OP, encodeLayerOp(op), &seq);
    if (journal != ES_OK) return journal;
    const int result = applyLayerOp(op, true);
    if (result == ES_OK) lastCompletedSeq_ = seq;
    return result;
}

int Engine::applySheetRasterDetach(const LayerOpPayload& op, bool updateBackend) {
    const int index = findLayerIndex(op.layerId);
    if (index < 0 || layers_[index].linked_sheet_layer == 0) return ES_ERR_ARGUMENT;
    const auto& base = assetSourceDir_.empty() ? docDir_ : assetSourceDir_;
    const auto path = detail::joinPath(base, "assets/detach_" + op.name + ".tiles");
    TilePack pack;
    if (pack.openReadOnly(path) != DocStatus::Ok) return ES_ERR_IO;

    std::vector<std::uint8_t> tile;
    for (ColdHandle offset = 0; offset < pack.fileSize();) {
        TileKey key = 0;
        std::uint32_t bytes = 0;
        if (!pack.readEntrySize(offset, bytes) || bytes != kTileBytes ||
            !pack.getWithKey(offset, key, tile) ||
            key >> 32 != op.layerId || (key >> 16 & 0xFFFFu) >= tilesX_ ||
            (key & 0xFFFFu) >= tilesY_) return ES_ERR_CORRUPTED;
        tileStore_->write(key, tile.data());
        dirtyKeys_.insert(key);
        offset += TilePack::kHeaderSize + bytes;
    }

    auto& layer = layers_[index];
    layer.linked_sheet_id.clear();
    layer.linked_sheet_layer = 0;
    if (updateBackend && backendReady()) {
        if (layer.id == activeLayerId_) uploadActiveLayerToBackend(true);
        syncBackendLayersAndComposites();
    }
    return ES_OK;
}

bool Engine::isProjectedLayer(std::uint32_t id) const noexcept {
    const int index = findLayerIndex(id);
    return index >= 0 && layers_[static_cast<std::size_t>(index)].requiresRasterProjection();
}

void Engine::noteSourceEdit(std::uint32_t layerId) noexcept {
    for (const auto& layer : layers_) {
        if (layer.linked_raster_id != 0 && layer.linked_raster_id == layerId) {
            linkedDisplayStale_ = true;
            return;
        }
    }
}

void Engine::projectRasterLayerTile(const LayerState& layer, int tx, int ty, std::uint8_t* output) const {
    ++rasterProjectionCount_;
    const CanvasRect sourceBounds{0, 0, static_cast<int>(cfg_.canvas_w), static_cast<int>(cfg_.canvas_h)};
    const auto readSourceTile = [&](int sx, int sy, std::uint8_t* pixels) {
        const auto key = makeTileKey(static_cast<std::uint16_t>(layer.id), sx, sy);
        if (layer.linked_sheet_layer != 0) {
            auto* external = sheetRasterSource(layer.linked_sheet_id, layer.linked_sheet_layer);
            if (external == nullptr || !external->readTile(sx, sy, pixels)) std::memset(pixels, 0, kTileBytes);
        } else if (layer.linked_raster_id != 0) {
            const int index = findLayerIndex(layer.linked_raster_id);
            if (index < 0 || layers_[static_cast<std::size_t>(index)].linked_raster_id != 0) {
                std::memset(pixels, 0, kTileBytes);
                return;
            }
            const auto& original = layers_[static_cast<std::size_t>(index)];
            if (original.has_raster_affine) {
                projectRasterLayerTile(original, sx, sy, pixels);
            } else {
                const auto sourceKey = makeTileKey(static_cast<std::uint16_t>(original.id), sx, sy);
                if (!tileStore_->read(sourceKey, pixels)) std::memset(pixels, 0, kTileBytes);
                applyLayerMask(sourceKey, pixels);
            }
        } else if (!tileStore_->read(key, pixels)) {
            std::memset(pixels, 0, kTileBytes);
        }
        applyLayerMask(key, pixels);
    };
    if (!layer.has_raster_affine) {
        readSourceTile(tx, ty, output);
        return;
    }
    RasterSource source(sourceBounds, readSourceTile);
    AffineLayerProjection projection(affineFromFloats(layer.raster_affine.data()), sourceBounds, source);
    if (!projection.renderTileRegion(
            {tx * tileSide, ty * tileSide, (tx + 1) * tileSide, (ty + 1) * tileSide}, output)) {
        std::memset(output, 0, kTileBytes);
    }
}

} // namespace esquisse
