#include "selection/AffineLayerProjection.hpp"

#include "tiles/TileConstants.hpp"

namespace esquisse {

AffineLayerProjection::AffineLayerProjection(
    const Affine& matrix, const CanvasRect& sourceBounds, LiftedSource& source)
    : renderer_(matrix, sourceBounds, source),
      bounds_(renderer_.valid() ? transformedBounds(matrix, sourceBounds) : CanvasRect{}) {}

bool AffineLayerProjection::renderTileRegion(
    const CanvasRect& destination, std::uint8_t* output) {
    const auto width = static_cast<std::int64_t>(destination.x1) - destination.x0;
    const auto height = static_cast<std::int64_t>(destination.y1) - destination.y0;
    if (!valid() || output == nullptr || width <= 0 || height <= 0 ||
        width > static_cast<int>(kTileWidth) || height > static_cast<int>(kTileHeight)) {
        return false;
    }
    renderer_.render(destination, output);
    return true;
}

} // namespace esquisse
