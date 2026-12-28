#pragma once

#include "selection/TransformSampler.hpp"

namespace esquisse {

// Projection d'un calque à partir de ses pixels d'origine et de sa matrice.
class AffineLayerProjection {
public:
    AffineLayerProjection(const Affine& matrix, const CanvasRect& sourceBounds, LiftedSource& source);

    bool valid() const noexcept { return renderer_.valid(); }
    const CanvasRect& bounds() const noexcept { return bounds_; }

    /// Écrit les pixels prémultipliés du bloc, limité à la taille d'une tuile.
    bool renderTileRegion(const CanvasRect& destination, std::uint8_t* output);

private:
    TransformRenderer renderer_;
    CanvasRect bounds_;
};

} // namespace esquisse
