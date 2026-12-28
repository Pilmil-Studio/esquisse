#include "formats/PngRegion.hpp"

#include <algorithm>
#include <cstring>

#include "formats/PngCodec.hpp"
#include "tiles/TileConstants.hpp"

namespace esquisse::formats {
namespace {

constexpr int tileSide = static_cast<int>(kTileWidth);
constexpr int rowBytes = tileSide * 4;

class CroppedSource final : public TileSource {
public:
    CroppedSource(TileSource& source, ExportRegion region)
        : source_(source), region_(region), scratch_(kTileBytes) {}

    int width() const override { return region_.width; }
    int height() const override { return region_.height; }

    bool readTile(int tx, int ty, std::uint8_t* output) override {
        const int offsetX = tx * tileSide;
        const int offsetY = ty * tileSide;
        const int left = region_.left + offsetX;
        const int top = region_.top + offsetY;
        const int right = left + std::min(tileSide, width() - offsetX);
        const int bottom = top + std::min(tileSide, height() - offsetY);
        std::memset(output, 0, kTileBytes);

        for (int sy = top; sy < bottom;) {
            const int localY = sy % tileSide;
            const int rows = std::min(tileSide - localY, bottom - sy);
            for (int sx = left; sx < right;) {
                const int localX = sx % tileSide;
                const int columns = std::min(tileSide - localX, right - sx);
                if (!source_.readTile(sx / tileSide, sy / tileSide, scratch_.data())) {
                    return false;
                }
                for (int row = 0; row < rows; ++row) {
                    const auto* input = scratch_.data() + (localY + row) * rowBytes + localX * 4;
                    auto* dest = output + (sy - top + row) * rowBytes + (sx - left) * 4;
                    std::memcpy(dest, input, static_cast<std::size_t>(columns) * 4);
                }
                sx += columns;
            }
            sy += rows;
        }
        return true;
    }

private:
    TileSource& source_;
    ExportRegion region_;
    std::vector<std::uint8_t> scratch_;
};

} // namespace

FormatStatus exportPngRegion(TileSource& source, ByteSink& sink, ExportRegion region) {
    if (region.left < 0 || region.top < 0 || region.width <= 0 || region.height <= 0 ||
        region.width > source.width() || region.height > source.height() ||
        region.left > source.width() - region.width || region.top > source.height() - region.height) {
        return FormatStatus::fail(FormatError::InvalidArgument, "Zone hors de la toile");
    }
    CroppedSource cropped(source, region);
    return exportPng(cropped, sink);
}

} // namespace esquisse::formats
