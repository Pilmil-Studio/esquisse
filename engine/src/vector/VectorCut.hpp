#pragma once

#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <utility>
#include <vector>

#include "vector/VectorTypes.hpp"

namespace esquisse {

/// Budget d'une coupe (candidats examinés), pour les seuls cas dégénérés : il ne dépend pas de la densité des points
/// de la gomme sur un geste ordinaire.
constexpr std::size_t kMaxEraserTests = 40'000'000;

/// TooComplex : le budget ou [maxPieces] serait dépassé ; le chemin doit rester tel quel et l'utilisateur prévenu.
enum class EraserCut : std::uint8_t { Untouched, Cut, TooComplex };

/// Trait de gomme : l'union des capsules de ses segments, indexés en grille. La coupe est calculée exactement sur le
/// chemin aplati ; elle ne dépend ni du sens du geste, ni de son découpage en points.
class EraserStroke {
public:
    explicit EraserStroke(const std::vector<std::pair<float, float>>& points);

    /// [pieces] reçoit les morceaux conservés (ouverts, sans remplissage), un morceau trop long pour un chemin étant
    /// scindé en morceaux jointifs. Cut avec [pieces] vide : tout le chemin est effacé.
    EraserCut cut(const VectorPath& path, float radiusPx, std::vector<VectorPath>& pieces,
                  std::size_t maxPieces = kMaxVectorPathsPerLayer, std::size_t maxTests = kMaxEraserTests) const;

    /// Portions gommées du chemin, en « indice de segment + paramètre », triées et disjointes. Faux si [maxTests] ou
    /// [maxIntervals] est dépassé.
    bool erasedIntervals(const VectorPath& path, float radiusPx, std::vector<std::pair<double, double>>& out,
                         std::size_t maxIntervals = kMaxVectorPathsPerLayer,
                         std::size_t maxTests = kMaxEraserTests) const;

private:
    struct Segment {
        float ax, ay, bx, by;
    };
    /// Met dans [found_] les segments proches de la boîte, chacun une fois.
    void collect(float x0, float y0, float x1, float y1, std::size_t& tests) const;

    std::vector<Segment> segments_;
    std::unordered_map<std::uint64_t, std::vector<std::uint32_t>> cells_;
    mutable std::vector<std::uint32_t> found_;
    mutable std::vector<std::uint32_t> seen_;
    mutable std::uint32_t query_ = 0;
    float cell_ = 16.0f;
    float minX_ = 0.0f, minY_ = 0.0f, maxX_ = 0.0f, maxY_ = 0.0f;
};

/// Raccourci d'une coupe isolée : vrai si le chemin a été coupé.
bool cutPathByEraser(const VectorPath& path, const std::vector<std::pair<float, float>>& eraser, float radiusPx,
                     std::vector<VectorPath>& pieces);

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
