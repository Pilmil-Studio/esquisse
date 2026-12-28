#pragma once

#include <cstdint>
#include <utility>
#include <vector>

#include "vector/VectorTypes.hpp"

namespace esquisse {

struct VectorBounds {
    float x0 = 0.0f;
    float y0 = 0.0f;
    float x1 = 0.0f;
    float y1 = 0.0f;
    bool empty() const noexcept { return x1 <= x0 || y1 <= y0; }
};

/// Boîte englobante du chemin (margée de la demi-épaisseur maximale + 2 px pour l'anti-aliasing).
VectorBounds vectorPathBounds(const VectorPath& path);

/// Aplatit un chemin Bézier cubique en polyligne `(x, y, width)` selon un critère de planéité < 0,25 px.
struct FlatPoint {
    float x = 0.0f;
    float y = 0.0f;
    float width = 1.0f;
};
void flattenVectorPath(const VectorPath& path, std::vector<FlatPoint>& outPts, float flatnessPx = 0.25f);

/// Test de sélection d'un chemin vectoriel (du haut vers le bas). Retourne son indice ou `-1`.
int hitTestVectorLayer(const VectorLayerData& layer, float cx, float cy, float tolerancePx);

/// Vrai si une polyligne de gomme (avec rayon `eraserRadiusPx`) touche le chemin.
bool doesPolylineIntersectPath(const std::vector<std::pair<float, float>>& eraserPts,
                               float eraserRadiusPx,
                               const VectorPath& path);

/// Construit le contour fermé (ruban gauche/droite + embouts ronds) pour un chemin à largeur variable.
void computeVariableWidthOutline(const VectorPath& path, std::vector<std::pair<float, float>>& outPolygon);

/// Rastérise le calque vectoriel sur une seule tuile `256×256` RGBA8 prémultipliée (`outTileRgba`, 262 144 o).
/// Aucune allocation pleine toile : seule la boîte englobante des chemins touchant la tuile est évaluée.
/// Renvoie vrai si au moins un pixel est non nul.
bool rasterizeVectorTile(const VectorLayerData& layer,
                         int tx, int ty,
                         int canvasW, int canvasH,
                         std::uint8_t* outTileRgba);

} // namespace esquisse
