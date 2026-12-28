#pragma once

#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

#include "vector/VectorTypes.hpp"

namespace esquisse {

/// Coupe d'un chemin par la gomme : [pieces] reçoit les morceaux conservés (ouverts, sans remplissage). Un morceau
/// trop long pour un chemin est scindé en morceaux jointifs.
/// Faux si la gomme ne touche pas le contour, ou si la coupe dépasserait [maxPieces] morceaux (chemin laissé tel
/// quel) ; [pieces] vide et vrai : tout le chemin est effacé.
bool cutPathByEraser(const VectorPath& path, const std::vector<std::pair<float, float>>& eraser, float radiusPx,
                     std::vector<VectorPath>& pieces, std::size_t maxPieces = kMaxVectorPathsPerLayer);

struct VectorPathCut {
    int pathIndex = -1;
    std::vector<VectorPath> pieces;
};

/// Gomme d'intersection : efface, sur le chemin touché en (x, y), la portion comprise entre les deux intersections
/// voisines (avec les autres chemins ou lui-même). Sans intersection, le chemin entier est effacé.
/// TooComplex : plus de [maxComparisons] tests de segments, rien n'est changé.
enum class IntersectionErase : std::uint8_t { Miss, Cut, TooComplex };
constexpr std::size_t kMaxIntersectionComparisons = 4'000'000;
IntersectionErase eraseBetweenIntersections(const VectorLayerData& layer, float x, float y, float tolerancePx,
                                            VectorPathCut& out,
                                            std::size_t maxComparisons = kMaxIntersectionComparisons);

} // namespace esquisse
