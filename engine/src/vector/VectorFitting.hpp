#pragma once

#include <cstdint>
#include <vector>

#include "brush/BrushParams.hpp"
#include "vector/VectorTypes.hpp"

namespace esquisse {

/// Transforme une suite d'échantillons de tracé en chemin vectoriel Bézier cubique (simplification
/// Ramer-Douglas-Peucker avec préservation des angles vifs et des variations marquées de pression).
VectorPath fitSamplesToVectorPath(const std::vector<BrushSample>& samples,
                                  std::uint32_t strokeArgb,
                                  float baseWidthPx,
                                  float opacity,
                                  bool forceClosed = false);

} // namespace esquisse
