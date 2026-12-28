#pragma once

#include <utility>
#include <vector>

#include "vector/VectorTypes.hpp"

namespace esquisse {

/// Coupe d'un chemin par la gomme : [pieces] reçoit les morceaux conservés (ouverts, sans remplissage).
/// Faux si la gomme ne touche pas le contour ; [pieces] vide et vrai : tout le chemin est effacé.
bool cutPathByEraser(const VectorPath& path, const std::vector<std::pair<float, float>>& eraser, float radiusPx,
                     std::vector<VectorPath>& pieces);

struct VectorPathCut {
    int pathIndex = -1;
    std::vector<VectorPath> pieces;
};

/// Gomme d'intersection : efface, sur le chemin touché en (x, y), la portion comprise entre les deux intersections
/// voisines (avec les autres chemins ou lui-même). Sans intersection, le chemin entier est effacé.
bool eraseBetweenIntersections(const VectorLayerData& layer, float x, float y, float tolerancePx, VectorPathCut& out);

} // namespace esquisse
