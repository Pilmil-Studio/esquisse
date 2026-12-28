#include "vector/VectorCut.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <unordered_map>

#include "vector/VectorRasterizer.hpp"

namespace esquisse {

namespace {

struct Pt {
    float x;
    float y;
};

struct Sample {
    float x;
    float y;
    double u; // indice de segment + paramètre de Bézier
};

constexpr float kSamplesPerPathTarget = 65536.0f;
constexpr int kMaxSubdivisionDepth = 24;
constexpr float kMinPieceLengthPx = 1.0f;

std::size_t segmentCount(const VectorPath& p) noexcept {
    if (p.nodes.size() < 2u) return 0u;
    return p.closed ? p.nodes.size() : p.nodes.size() - 1u;
}

Pt lerp(const Pt& a, const Pt& b, float t) noexcept { return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t}; }

struct Cubic {
    Pt p0, p1, p2, p3;
    float w0, w1;
};

Cubic segment(const VectorPath& path, std::size_t i) noexcept {
    const VectorNode& a = path.nodes[i];
    const VectorNode& b = path.nodes[(i + 1u) % path.nodes.size()];
    return Cubic{{a.x, a.y}, {a.out_x, a.out_y}, {b.in_x, b.in_y}, {b.x, b.y},
                 path.variable_width ? a.width : path.stroke_width,
                 path.variable_width ? b.width : path.stroke_width};
}

Pt evaluate(const Cubic& c, float t) noexcept {
    const Pt a = lerp(c.p0, c.p1, t), b = lerp(c.p1, c.p2, t), d = lerp(c.p2, c.p3, t);
    return lerp(lerp(a, b, t), lerp(b, d, t), t);
}

/// Point de floraison de de Casteljau : donne directement les contrôles d'une portion [t0, t1].
Pt blossom(const Cubic& c, float r, float s, float t) noexcept {
    const Pt a = lerp(c.p0, c.p1, r), b = lerp(c.p1, c.p2, r), d = lerp(c.p2, c.p3, r);
    return lerp(lerp(a, b, s), lerp(b, d, s), t);
}

float controlLength(const Cubic& c) noexcept {
    return std::hypot(c.p1.x - c.p0.x, c.p1.y - c.p0.y) + std::hypot(c.p2.x - c.p1.x, c.p2.y - c.p1.y) +
           std::hypot(c.p3.x - c.p2.x, c.p3.y - c.p2.y);
}

/// Échantillons répartis selon la longueur : sur un très long chemin le pas s'élargit, au même titre pour tous les
/// segments, quel que soit leur nombre.
std::vector<Sample> samplePath(const VectorPath& path, float spacingPx) {
    std::vector<Sample> out;
    const std::size_t count = segmentCount(path);
    double total = 0.0;
    for (std::size_t i = 0; i < count; ++i) total += controlLength(segment(path, i));
    const float spacing = std::max(spacingPx, static_cast<float>(total) / kSamplesPerPathTarget);
    for (std::size_t i = 0; i < count; ++i) {
        const Cubic c = segment(path, i);
        const float wanted = std::min(controlLength(c) / spacing, kSamplesPerPathTarget);
        const int steps = std::max(1, static_cast<int>(std::ceil(wanted)));
        for (int k = (i == 0 ? 0 : 1); k <= steps; ++k) {
            const float t = static_cast<float>(k) / static_cast<float>(steps);
            const Pt p = evaluate(c, t);
            out.push_back({p.x, p.y, static_cast<double>(i) + t});
        }
    }
    return out;
}

float distanceSqToSegment(float px, float py, float ax, float ay, float bx, float by, float* outT = nullptr) noexcept {
    const float dx = bx - ax, dy = by - ay;
    const float lengthSq = dx * dx + dy * dy;
    const float t = lengthSq > 1e-8f ? std::clamp(((px - ax) * dx + (py - ay) * dy) / lengthSq, 0.0f, 1.0f) : 0.0f;
    if (outT != nullptr) *outT = t;
    const float qx = ax + dx * t - px, qy = ay + dy * t - py;
    return qx * qx + qy * qy;
}

/// Ajoute à [out] la portion [u0, u1] du chemin, en chemins ouverts jointifs de taille admise. u1 peut dépasser le
/// nombre de segments (chemin fermé). Seul le style du chemin est recopié, pas ses points.
void extractPieces(const VectorPath& path, double u0, double u1, std::vector<VectorPath>& out) {
    const std::size_t count = segmentCount(path);
    VectorPath style;
    style.stroke_argb = path.stroke_argb;
    style.fill_argb = path.hasStroke() ? 0u : path.fill_argb;
    style.stroke_width = path.stroke_width;
    style.opacity = path.opacity;
    style.cap = path.cap;
    style.join = path.join;
    style.variable_width = path.variable_width;

    std::vector<VectorPath> chunks;
    float length = 0.0f;
    for (auto k = static_cast<long>(std::floor(u0)); static_cast<double>(k) < u1; ++k) {
        const auto t0 = static_cast<float>(std::max(u0 - static_cast<double>(k), 0.0));
        const auto t1 = static_cast<float>(std::min(u1 - static_cast<double>(k), 1.0));
        if (t1 - t0 < 1e-5f) continue;
        const Cubic c = segment(path, static_cast<std::size_t>(k) % count);
        const Pt a = blossom(c, t0, t0, t0), c1 = blossom(c, t0, t0, t1);
        const Pt c2 = blossom(c, t0, t1, t1), b = blossom(c, t1, t1, t1);
        const float wa = c.w0 + (c.w1 - c.w0) * t0, wb = c.w0 + (c.w1 - c.w0) * t1;
        length += std::hypot(c1.x - a.x, c1.y - a.y) + std::hypot(c2.x - c1.x, c2.y - c1.y) +
                  std::hypot(b.x - c2.x, b.y - c2.y);
        if (chunks.empty() || chunks.back().nodes.size() >= kMaxVectorNodesPerPath) {
            chunks.push_back(style);
            chunks.back().nodes.push_back(VectorNode{a.x, a.y, a.x, a.y, a.x, a.y, wa});
        }
        auto& nodes = chunks.back().nodes;
        nodes.back().out_x = c1.x;
        nodes.back().out_y = c1.y;
        nodes.push_back(VectorNode{b.x, b.y, c2.x, c2.y, b.x, b.y, wb});
    }
    if (length < kMinPieceLengthPx) return;
    for (VectorPath& chunk : chunks) out.push_back(std::move(chunk));
}

bool crossing(const Sample& a, const Sample& b, const Sample& c, const Sample& d, double& u) noexcept {
    const float rx = b.x - a.x, ry = b.y - a.y, sx = d.x - c.x, sy = d.y - c.y;
    const float denom = rx * sy - ry * sx;
    if (std::fabs(denom) < 1e-8f) return false;
    const float qx = c.x - a.x, qy = c.y - a.y;
    const float t = (qx * sy - qy * sx) / denom;
    const float v = (qx * ry - qy * rx) / denom;
    if (t < 0.0f || t > 1.0f || v < 0.0f || v > 1.0f) return false;
    u = a.u + (b.u - a.u) * static_cast<double>(t);
    return true;
}

bool boxesOverlap(const Sample& a, const Sample& b, float x0, float y0, float x1, float y1) noexcept {
    return std::max(a.x, b.x) >= x0 && std::min(a.x, b.x) <= x1 && std::max(a.y, b.y) >= y0 &&
           std::min(a.y, b.y) <= y1;
}

/// Index en grille des segments du chemin touché. Une case fait au moins la longueur du plus grand segment :
/// chacun n'en occupe que quatre.
class SegmentGrid {
public:
    explicit SegmentGrid(const std::vector<Sample>& samples) {
        for (std::size_t k = 0; k + 1u < samples.size(); ++k) {
            cell_ = std::max({cell_, std::fabs(samples[k + 1u].x - samples[k].x),
                              std::fabs(samples[k + 1u].y - samples[k].y)});
        }
        for (std::size_t k = 0; k + 1u < samples.size(); ++k) {
            forCells(samples[k], samples[k + 1u], [&](std::uint64_t key) { cells_[key].push_back(k); return true; });
        }
    }

    /// Appelle [visit] pour les segments proches de [a, b] (un segment peut revenir plusieurs fois). Faux dès que
    /// [budget] est épuisé.
    template <typename Visit>
    bool near(const Sample& a, const Sample& b, std::size_t& budget, Visit visit) const {
        return forCells(a, b, [&](std::uint64_t key) {
            if (budget == 0u) return false;
            --budget;
            const auto found = cells_.find(key);
            if (found == cells_.end()) return true;
            for (const std::size_t k : found->second) {
                if (budget == 0u) return false;
                --budget;
                visit(k);
            }
            return true;
        });
    }

private:
    template <typename Visit>
    bool forCells(const Sample& a, const Sample& b, Visit visit) const {
        const auto cell = [this](float v) { return static_cast<std::int32_t>(std::floor(v / cell_)); };
        const std::int32_t x1 = cell(std::max(a.x, b.x)), y1 = cell(std::max(a.y, b.y));
        for (std::int32_t y = cell(std::min(a.y, b.y)); y <= y1; ++y) {
            for (std::int32_t x = cell(std::min(a.x, b.x)); x <= x1; ++x) {
                const auto key = (static_cast<std::uint64_t>(static_cast<std::uint32_t>(y)) << 32) |
                                 static_cast<std::uint32_t>(x);
                if (!visit(key)) return false;
            }
        }
        return true;
    }

    float cell_ = 32.0f;
    std::unordered_map<std::uint64_t, std::vector<std::size_t>> cells_;
};

} // namespace

namespace {

std::uint64_t cellKey(std::int32_t x, std::int32_t y) noexcept {
    return (static_cast<std::uint64_t>(static_cast<std::uint32_t>(y)) << 32) | static_cast<std::uint32_t>(x);
}

std::int32_t cellIndex(float v, float cell) noexcept { return static_cast<std::int32_t>(std::floor(v / cell)); }

} // namespace

EraserStroke::EraserStroke(const std::vector<std::pair<float, float>>& points) {
    // Les points à moins de 0,25 px du précédent n'ajoutent rien à la surface gommée (stylet immobile).
    std::vector<std::pair<float, float>> kept;
    double length = 0.0;
    for (const auto& p : points) {
        if (!std::isfinite(p.first) || !std::isfinite(p.second)) continue;
        if (!kept.empty()) {
            const float step = std::hypot(p.first - kept.back().first, p.second - kept.back().second);
            if (step < 0.25f) continue;
            length += step;
        }
        kept.push_back(p);
    }
    if (kept.empty()) return;
    cell_ = std::max(cell_, static_cast<float>(length / 200'000.0));
    minX_ = maxX_ = kept[0].first;
    minY_ = maxY_ = kept[0].second;
    const auto add = [this](float ax, float ay, float bx, float by) {
        const auto index = static_cast<std::uint32_t>(segments_.size());
        segments_.push_back({ax, ay, bx, by});
        for (auto y = cellIndex(std::min(ay, by), cell_); y <= cellIndex(std::max(ay, by), cell_); ++y) {
            for (auto x = cellIndex(std::min(ax, bx), cell_); x <= cellIndex(std::max(ax, bx), cell_); ++x) {
                cells_[cellKey(x, y)].push_back(index);
            }
        }
    };
    if (kept.size() == 1u) add(minX_, minY_, minX_, minY_);
    for (std::size_t i = 1; i < kept.size(); ++i) {
        const auto [ax, ay] = kept[i - 1u];
        const auto [bx, by] = kept[i];
        minX_ = std::min(minX_, bx);
        maxX_ = std::max(maxX_, bx);
        minY_ = std::min(minY_, by);
        maxY_ = std::max(maxY_, by);
        // Un long segment est partagé en portions d'une case : chacune n'en occupe que quatre.
        const int parts = std::max(1, static_cast<int>(std::ceil(std::hypot(bx - ax, by - ay) / cell_)));
        for (int k = 0; k < parts; ++k) {
            const float t0 = static_cast<float>(k) / static_cast<float>(parts);
            const float t1 = static_cast<float>(k + 1) / static_cast<float>(parts);
            add(ax + (bx - ax) * t0, ay + (by - ay) * t0, ax + (bx - ax) * t1, ay + (by - ay) * t1);
        }
    }
}

/// Vrai dès qu'un segment proche de la boîte satisfait [visit]. [tests] compte les cases et les segments examinés.
template <typename Visit>
bool EraserStroke::anyNear(float x0, float y0, float x1, float y1, std::size_t& tests, Visit visit) const {
    x0 = std::max(x0, minX_ - cell_);
    y0 = std::max(y0, minY_ - cell_);
    x1 = std::min(x1, maxX_ + cell_);
    y1 = std::min(y1, maxY_ + cell_);
    if (x0 > x1 || y0 > y1) return false;
    const auto all = [&](const std::vector<std::uint32_t>& list) {
        for (const std::uint32_t index : list) {
            ++tests;
            if (visit(segments_[index])) return true;
        }
        return false;
    };
    const std::int32_t cx0 = cellIndex(x0, cell_), cx1 = cellIndex(x1, cell_);
    const std::int32_t cy0 = cellIndex(y0, cell_), cy1 = cellIndex(y1, cell_);
    const auto wanted = static_cast<std::uint64_t>(cx1 - cx0 + 1) * static_cast<std::uint64_t>(cy1 - cy0 + 1);
    if (wanted > cells_.size()) {
        for (const Segment& segment : segments_) {
            ++tests;
            if (visit(segment)) return true;
        }
        return false;
    }
    for (std::int32_t y = cy0; y <= cy1; ++y) {
        for (std::int32_t x = cx0; x <= cx1; ++x) {
            ++tests;
            const auto found = cells_.find(cellKey(x, y));
            if (found != cells_.end() && all(found->second)) return true;
        }
    }
    return false;
}

EraserCut EraserStroke::cut(const VectorPath& path, float radiusPx, std::vector<VectorPath>& pieces,
                            std::size_t maxPieces, std::size_t maxTests) const {
    pieces.clear();
    const std::size_t count = segmentCount(path);
    if (count == 0u || segments_.empty()) return EraserCut::Untouched;
    const VectorBounds bounds = vectorPathBounds(path);
    const float radius = std::max(1.0f, radiusPx);
    if (maxX_ + radius < bounds.x0 || minX_ - radius > bounds.x1 || maxY_ + radius < bounds.y0 ||
        minY_ - radius > bounds.y1) {
        return EraserCut::Untouched;
    }

    std::size_t tests = 0;
    const auto erased = [&](double u) {
        const auto k = std::min(static_cast<std::size_t>(u), count - 1u);
        const Cubic c = segment(path, k);
        const auto t = static_cast<float>(u - static_cast<double>(k));
        const Pt p = evaluate(c, t);
        const float reach = radius + 0.5f * (c.w0 + (c.w1 - c.w0) * t);
        return anyNear(p.x - reach, p.y - reach, p.x + reach, p.y + reach, tests, [&](const Segment& e) {
            return distanceSqToSegment(p.x, p.y, e.ax, e.ay, e.bx, e.by) <= reach * reach;
        });
    };
    const auto boundary = [&](double outside, double inside) {
        for (int i = 0; i < 16; ++i) {
            const double middle = 0.5 * (outside + inside);
            (erased(middle) ? inside : outside) = middle;
        }
        return outside;
    };

    std::vector<std::pair<double, double>> kept;
    bool anyErased = false;
    bool keeping = false;
    bool aborted = false;
    double start = 0.0;
    double previous = 0.0;
    const auto visit = [&](double u, bool inside) {
        anyErased = anyErased || inside;
        if (!inside && !keeping) {
            start = u > 0.0 ? boundary(u, previous) : 0.0;
            keeping = true;
        } else if (inside && keeping) {
            kept.emplace_back(start, boundary(previous, u));
            keeping = false;
            aborted = aborted || kept.size() > maxPieces;
        }
        previous = u;
    };

    // Chaque portion est découpée en deux tant qu'elle peut toucher la gomme et dépasse 1 px : aucune traversée ne
    // passe entre deux points. Une portion entièrement sous la gomme n'est pas subdivisée.
    const auto mayTouch = [&](const Cubic& c) {
        const float reach = radius + 0.5f * std::max(c.w0, c.w1);
        const float x0 = std::min({c.p0.x, c.p1.x, c.p2.x, c.p3.x}) - reach;
        const float x1 = std::max({c.p0.x, c.p1.x, c.p2.x, c.p3.x}) + reach;
        const float y0 = std::min({c.p0.y, c.p1.y, c.p2.y, c.p3.y}) - reach;
        const float y1 = std::max({c.p0.y, c.p1.y, c.p2.y, c.p3.y}) + reach;
        return anyNear(x0, y0, x1, y1, tests, [&](const Segment& e) {
            return std::max(e.ax, e.bx) >= x0 && std::min(e.ax, e.bx) <= x1 && std::max(e.ay, e.by) >= y0 &&
                   std::min(e.ay, e.by) <= y1;
        });
    };
    // La gomme autour d'un segment est convexe : quatre contrôles dedans, toute la courbe dedans.
    const auto covered = [&](const Cubic& c) {
        const float reach = radius + 0.5f * std::min(c.w0, c.w1);
        return anyNear(c.p0.x - reach, c.p0.y - reach, c.p0.x + reach, c.p0.y + reach, tests, [&](const Segment& e) {
            for (const Pt& p : {c.p0, c.p1, c.p2, c.p3}) {
                if (distanceSqToSegment(p.x, p.y, e.ax, e.ay, e.bx, e.by) > reach * reach) return false;
            }
            return true;
        });
    };
    const auto walk = [&](const auto& self, const Cubic& c, double u0, double u1, int depth) -> void {
        aborted = aborted || tests > maxTests;
        if (aborted) return;
        if (!mayTouch(c)) {
            visit(u1, false);
            return;
        }
        if (covered(c)) {
            visit(u1, true);
            return;
        }
        const float width = std::max({c.p0.x, c.p1.x, c.p2.x, c.p3.x}) - std::min({c.p0.x, c.p1.x, c.p2.x, c.p3.x});
        const float height = std::max({c.p0.y, c.p1.y, c.p2.y, c.p3.y}) - std::min({c.p0.y, c.p1.y, c.p2.y, c.p3.y});
        if ((width <= 1.0f && height <= 1.0f) || depth >= kMaxSubdivisionDepth) {
            visit(u1, erased(u1));
            return;
        }
        const Pt a = lerp(c.p0, c.p1, 0.5f), b = lerp(c.p1, c.p2, 0.5f), d = lerp(c.p2, c.p3, 0.5f);
        const Pt e = lerp(a, b, 0.5f), f = lerp(b, d, 0.5f), m = lerp(e, f, 0.5f);
        const float w = 0.5f * (c.w0 + c.w1);
        const double middle = 0.5 * (u0 + u1);
        self(self, Cubic{c.p0, a, e, m, c.w0, w}, u0, middle, depth + 1);
        self(self, Cubic{m, f, d, c.p3, w, c.w1}, middle, u1, depth + 1);
    };
    visit(0.0, erased(0.0));
    for (std::size_t i = 0; i < count && !aborted; ++i) {
        walk(walk, segment(path, i), static_cast<double>(i), static_cast<double>(i + 1u), 0);
    }
    if (aborted || tests > maxTests) return EraserCut::TooComplex;
    if (!anyErased) return EraserCut::Untouched;
    const auto end = static_cast<double>(count);
    if (keeping) kept.emplace_back(start, end);
    // Chemin fermé : le morceau qui finit au point de départ prolonge celui qui en repart.
    if (path.closed && kept.size() > 1u && kept.front().first <= 0.0 && kept.back().second >= end) {
        kept.back().second = end + kept.front().second;
        kept.erase(kept.begin());
    }
    for (const auto& [a, b] : kept) {
        extractPieces(path, a, b, pieces);
        if (pieces.size() > maxPieces) {
            pieces.clear();
            return EraserCut::TooComplex;
        }
    }
    return EraserCut::Cut;
}

bool cutPathByEraser(const VectorPath& path, const std::vector<std::pair<float, float>>& eraser, float radiusPx,
                     std::vector<VectorPath>& pieces) {
    return EraserStroke(eraser).cut(path, radiusPx, pieces) == EraserCut::Cut;
}

IntersectionErase eraseBetweenIntersections(const VectorLayerData& layer, float x, float y, float tolerancePx,
                                            VectorPathCut& out, std::size_t maxComparisons) {
    out = VectorPathCut{};
    if (!std::isfinite(x) || !std::isfinite(y) || !(tolerancePx >= 0.0f)) return IntersectionErase::Miss;
    constexpr float kSpacing = 2.0f;
    double touched = 0.0;
    std::vector<Sample> target;
    for (int i = static_cast<int>(layer.paths.size()) - 1; i >= 0 && out.pathIndex < 0; --i) {
        const VectorPath& path = layer.paths[static_cast<std::size_t>(i)];
        if (!path.hasStroke() || segmentCount(path) == 0u) continue;
        const VectorBounds b = vectorPathBounds(path);
        if (x < b.x0 - tolerancePx || x > b.x1 + tolerancePx || y < b.y0 - tolerancePx || y > b.y1 + tolerancePx) {
            continue;
        }
        std::vector<Sample> samples = samplePath(path, kSpacing);
        float maxWidth = path.stroke_width;
        if (path.variable_width) {
            for (const VectorNode& n : path.nodes) maxWidth = std::max(maxWidth, n.width);
        }
        const float reach = tolerancePx + 0.5f * maxWidth;
        float best = reach * reach;
        for (std::size_t k = 0; k + 1u < samples.size(); ++k) {
            float t = 0.0f;
            const float d = distanceSqToSegment(x, y, samples[k].x, samples[k].y, samples[k + 1u].x,
                                                samples[k + 1u].y, &t);
            if (d <= best) {
                best = d;
                touched = samples[k].u + (samples[k + 1u].u - samples[k].u) * static_cast<double>(t);
                out.pathIndex = i;
            }
        }
        if (out.pathIndex == i) target = std::move(samples);
    }
    if (out.pathIndex < 0) return IntersectionErase::Miss;

    const VectorPath& path = layer.paths[static_cast<std::size_t>(out.pathIndex)];
    const auto count = static_cast<double>(segmentCount(path));
    // Seuls comptent les croisements qui encadrent le point touché (et les extrêmes, pour un chemin fermé) :
    // aucun besoin de tous les garder.
    double lo = -1.0;
    double hi = -1.0;
    double first = std::numeric_limits<double>::max();
    double last = -1.0;
    const auto note = [&](double u) {
        if (u < touched) lo = std::max(lo, u);
        if (u > touched && (hi < 0.0 || u < hi)) hi = u;
        first = std::min(first, u);
        last = std::max(last, u);
    };
    const SegmentGrid grid(target);
    std::size_t budget = maxComparisons;
    const auto tooComplex = [&] {
        out = VectorPathCut{};
        return IntersectionErase::TooComplex;
    };
    const VectorBounds mine = vectorPathBounds(path);
    for (int i = 0; i < static_cast<int>(layer.paths.size()); ++i) {
        const VectorPath& other = layer.paths[static_cast<std::size_t>(i)];
        if (i == out.pathIndex || !other.hasStroke() || segmentCount(other) == 0u) continue;
        const VectorBounds b = vectorPathBounds(other);
        if (b.x1 < mine.x0 || b.x0 > mine.x1 || b.y1 < mine.y0 || b.y0 > mine.y1) continue;
        const std::vector<Sample> samples = samplePath(other, kSpacing);
        for (std::size_t j = 0; j + 1u < samples.size(); ++j) {
            if (!boxesOverlap(samples[j], samples[j + 1u], mine.x0, mine.y0, mine.x1, mine.y1)) continue;
            const bool done = grid.near(samples[j], samples[j + 1u], budget, [&](std::size_t k) {
                double u = 0.0;
                if (crossing(target[k], target[k + 1u], samples[j], samples[j + 1u], u)) note(u);
            });
            if (!done) return tooComplex();
        }
    }
    // Intersections du chemin avec lui-même (segments non voisins).
    for (std::size_t k = 0; k + 1u < target.size(); ++k) {
        const bool done = grid.near(target[k], target[k + 1u], budget, [&](std::size_t j) {
            if (j < k + 2u || (path.closed && k == 0u && j + 2u == target.size())) return;
            double u = 0.0;
            double v = 0.0;
            if (crossing(target[k], target[k + 1u], target[j], target[j + 1u], u) &&
                crossing(target[j], target[j + 1u], target[k], target[k + 1u], v)) {
                note(u);
                note(v);
            }
        });
        if (!done) return tooComplex();
    }

    const auto keep = [&](double a, double b) {
        if (b - a > 1e-4) extractPieces(path, a, b, out.pieces);
    };
    if (path.closed) {
        if (last - first >= 1e-3) {
            if (lo < 0.0) lo = last;
            if (hi < 0.0) hi = first;
            keep(hi, lo > hi ? lo : lo + count);
        }
    } else {
        if (lo >= 0.0) keep(0.0, lo);
        if (hi >= 0.0) keep(hi, count);
    }
    return IntersectionErase::Cut;
}

} // namespace esquisse
