#include "core/Engine.hpp"

#include <algorithm>
#include <cstring>
#include <functional>

#include "selection/AffineLayerProjection.hpp"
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

void Engine::projectRasterLayerTile(const LayerState& layer, int tx, int ty, std::uint8_t* output) const {
    const CanvasRect sourceBounds{0, 0, static_cast<int>(cfg_.canvas_w), static_cast<int>(cfg_.canvas_h)};
    const auto readSourceTile = [&](int sx, int sy, std::uint8_t* pixels) {
        const auto key = makeTileKey(static_cast<std::uint16_t>(layer.id), sx, sy);
        if (layer.linked_raster_id != 0) {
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
