#include "vector/VectorCut.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <string>
#include <unordered_map>
#include <unordered_set>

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
/// Écart admis entre une corde et la courbe, à paramètre égal.
constexpr float kFlatTolerancePx = 0.05f;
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
    std::vector<std::pair<float, float>> kept;
    double length = 0.0;
    for (const auto& p : points) {
        if (!std::isfinite(p.first) || !std::isfinite(p.second)) continue;
        if (!kept.empty()) {
            if (p == kept.back()) continue;   // seul un déplacement nul ne change rien à la surface gommée
            length += std::hypot(p.first - kept.back().first, p.second - kept.back().second);
        }
        kept.push_back(p);
    }
    if (kept.empty()) return;
    cell_ = std::max(cell_, static_cast<float>(length / 200'000.0));
    minX_ = maxX_ = kept[0].first;
    minY_ = maxY_ = kept[0].second;
    // Un segment déjà vu (dans un sens ou l'autre, stylet qui tremble) couvre la même capsule.
    std::unordered_set<std::string> known;
    const auto add = [&](std::pair<float, float> a, std::pair<float, float> b) {
        if (b < a) std::swap(a, b);
        const Segment segment{a.first, a.second, b.first, b.second};
        if (!known.emplace(reinterpret_cast<const char*>(&segment), sizeof(segment)).second) return;
        const auto index = static_cast<std::uint32_t>(segments_.size());
        segments_.push_back(segment);
        // Le segment est rangé dans les cases de ses portions, sans que sa géométrie soit découpée.
        const float dx = segment.bx - segment.ax, dy = segment.by - segment.ay;
        const int parts = std::max(1, static_cast<int>(std::ceil(std::hypot(dx, dy) / cell_)));
        for (int k = 0; k < parts; ++k) {
            const float t0 = static_cast<float>(k) / static_cast<float>(parts);
            const float t1 = static_cast<float>(k + 1) / static_cast<float>(parts);
            const float x0 = segment.ax + dx * t0, x1 = segment.ax + dx * t1;
            const float y0 = segment.ay + dy * t0, y1 = segment.ay + dy * t1;
            for (auto y = cellIndex(std::min(y0, y1), cell_); y <= cellIndex(std::max(y0, y1), cell_); ++y) {
                for (auto x = cellIndex(std::min(x0, x1), cell_); x <= cellIndex(std::max(x0, x1), cell_); ++x) {
                    auto& list = cells_[cellKey(x, y)];
                    if (list.empty() || list.back() != index) list.push_back(index);
                }
            }
        }
    };
    if (kept.size() == 1u) add(kept[0], kept[0]);
    for (std::size_t i = 0; i < kept.size(); ++i) {
        minX_ = std::min(minX_, kept[i].first);
        maxX_ = std::max(maxX_, kept[i].first);
        minY_ = std::min(minY_, kept[i].second);
        maxY_ = std::max(maxY_, kept[i].second);
        if (i > 0u) add(kept[i - 1u], kept[i]);
    }
    seen_.assign(segments_.size(), 0u);
}

void EraserStroke::collect(float x0, float y0, float x1, float y1, std::size_t& tests) const {
    found_.clear();
    ++tests;
    if (x1 < minX_ || x0 > maxX_ || y1 < minY_ || y0 > maxY_) return;
    ++query_;
    const auto take = [&](std::uint32_t index) {
        ++tests;
        if (seen_[index] == query_) return;
        seen_[index] = query_;
        const Segment& e = segments_[index];
        if (std::max(e.ax, e.bx) >= x0 && std::min(e.ax, e.bx) <= x1 && std::max(e.ay, e.by) >= y0 &&
            std::min(e.ay, e.by) <= y1) {
            found_.push_back(index);
        }
    };
    const std::int32_t cx0 = cellIndex(std::max(x0, minX_), cell_), cx1 = cellIndex(std::min(x1, maxX_), cell_);
    const std::int32_t cy0 = cellIndex(std::max(y0, minY_), cell_), cy1 = cellIndex(std::min(y1, maxY_), cell_);
    const auto wanted = static_cast<std::uint64_t>(cx1 - cx0 + 1) * static_cast<std::uint64_t>(cy1 - cy0 + 1);
    if (wanted > cells_.size()) {
        for (std::uint32_t index = 0; index < segments_.size(); ++index) take(index);
        return;
    }
    for (std::int32_t y = cy0; y <= cy1; ++y) {
        for (std::int32_t x = cx0; x <= cx1; ++x) {
            ++tests;
            const auto cell = cells_.find(cellKey(x, y));
            if (cell == cells_.end()) continue;
            for (const std::uint32_t index : cell->second) take(index);
        }
    }
}

namespace {

/// Intervalle de s dans [0, 1] où `value0 + s * slope <= 0`, intersecté avec [lo, hi].
void clip(double value0, double slope, double& lo, double& hi) noexcept {
    if (std::fabs(slope) < 1e-12) {
        if (value0 > 0.0) hi = lo - 1.0;
    } else if (slope > 0.0) {
        hi = std::min(hi, -value0 / slope);
    } else {
        lo = std::max(lo, -value0 / slope);
    }
}

/// Portion de la corde P(s) = a + s (b - a) à moins de reach(s) = r0 + s dr du segment [c, d]. La distance à un
/// segment est convexe et la portée linéaire : c'est un seul intervalle, enveloppe de ceux des deux disques et de la
/// bande. Faux s'il est vide.
bool capsuleInterval(double ax, double ay, double bx, double by, double r0, double dr, double cx, double cy,
                     double dx, double dy, double& outLo, double& outHi) noexcept {
    outLo = 2.0;
    outHi = -1.0;
    const double vx = bx - ax, vy = by - ay;
    const auto merge = [&](double lo, double hi) {
        lo = std::max(lo, 0.0);
        hi = std::min(hi, 1.0);
        if (lo > hi) return;
        outLo = std::min(outLo, lo);
        outHi = std::max(outHi, hi);
    };
    const auto disc = [&](double px, double py) {
        const double wx = ax - px, wy = ay - py;
        const double a = vx * vx + vy * vy - dr * dr;
        const double b = 2.0 * (wx * vx + wy * vy - r0 * dr);
        const double c = wx * wx + wy * wy - r0 * r0;
        const double end = a + b + c;
        if (std::fabs(a) < 1e-12) {
            double lo = 0.0, hi = 1.0;
            clip(c, b, lo, hi);
            merge(lo, hi);
            return;
        }
        const double delta = b * b - 4.0 * a * c;
        if (a > 0.0) {
            if (delta < 0.0) return;
            const double root = std::sqrt(delta);
            merge((-b - root) / (2.0 * a), (-b + root) / (2.0 * a));
        } else {   // la portée croît plus vite que la distance : couvert aux extrémités
            if (c <= 0.0) merge(0.0, delta < 0.0 ? 1.0 : (-b + std::sqrt(delta)) / (2.0 * a));
            if (end <= 0.0) merge(delta < 0.0 ? 0.0 : (-b - std::sqrt(delta)) / (2.0 * a), 1.0);
        }
    };
    disc(cx, cy);
    const double ex = dx - cx, ey = dy - cy;
    const double squared = ex * ex + ey * ey;
    if (squared > 1e-12) {
        disc(dx, dy);
        const double norm = std::sqrt(squared);
        const double along0 = (ax - cx) * ex + (ay - cy) * ey, along = vx * ex + vy * ey;
        const double across0 = ((ax - cx) * ey - (ay - cy) * ex) / norm, across = (vx * ey - vy * ex) / norm;
        double lo = 0.0, hi = 1.0;
        clip(-along0, -along, lo, hi);                 // projection après c
        clip(along0 - squared, along, lo, hi);         // et avant d
        clip(across0 - r0, across - dr, lo, hi);       // écart <= portée
        clip(-across0 - r0, -across - dr, lo, hi);     // des deux côtés
        merge(lo, hi);
    }
    return outLo <= outHi;
}

} // namespace

bool EraserStroke::erasedIntervals(const VectorPath& path, float radiusPx,
                                   std::vector<std::pair<double, double>>& out, std::size_t maxIntervals,
                                   std::size_t maxTests) const {
    out.clear();
    const std::size_t count = segmentCount(path);
    if (count == 0u || segments_.empty()) return true;
    const VectorBounds bounds = vectorPathBounds(path);
    const float radius = std::max(1.0f, radiusPx);
    if (maxX_ + radius < bounds.x0 || minX_ - radius > bounds.x1 || maxY_ + radius < bounds.y0 ||
        minY_ - radius > bounds.y1) {
        return true;
    }

    std::size_t tests = 0;
    bool aborted = false;
    std::vector<std::pair<double, double>> here;
    const auto append = [&](double lo, double hi) {
        if (!out.empty() && lo <= out.back().second + 1e-7) {
            out.back().second = std::max(out.back().second, hi);
        } else {
            out.emplace_back(lo, hi);
            aborted = aborted || out.size() > maxIntervals;
        }
    };
    // La courbe est partagée en deux jusqu'à se confondre avec sa corde, seulement là où la gomme peut l'atteindre.
    const auto walk = [&](const auto& self, const Cubic& c, double u0, double u1, int depth) -> void {
        aborted = aborted || tests > maxTests;
        if (aborted) return;
        const float reach = radius + 0.5f * std::max(c.w0, c.w1);
        collect(std::min({c.p0.x, c.p1.x, c.p2.x, c.p3.x}) - reach,
                std::min({c.p0.y, c.p1.y, c.p2.y, c.p3.y}) - reach,
                std::max({c.p0.x, c.p1.x, c.p2.x, c.p3.x}) + reach,
                std::max({c.p0.y, c.p1.y, c.p2.y, c.p3.y}) + reach, tests);
        if (found_.empty()) return;
        const Pt third = lerp(c.p0, c.p3, 1.0f / 3.0f), twoThirds = lerp(c.p0, c.p3, 2.0f / 3.0f);
        const bool flat = std::hypot(c.p1.x - third.x, c.p1.y - third.y) <= kFlatTolerancePx &&
                          std::hypot(c.p2.x - twoThirds.x, c.p2.y - twoThirds.y) <= kFlatTolerancePx;
        if (!flat && depth < kMaxSubdivisionDepth) {
            const Pt a = lerp(c.p0, c.p1, 0.5f), b = lerp(c.p1, c.p2, 0.5f), d = lerp(c.p2, c.p3, 0.5f);
            const Pt e = lerp(a, b, 0.5f), f = lerp(b, d, 0.5f), m = lerp(e, f, 0.5f);
            const float w = 0.5f * (c.w0 + c.w1);
            const double middle = 0.5 * (u0 + u1);
            self(self, Cubic{c.p0, a, e, m, c.w0, w}, u0, middle, depth + 1);
            self(self, Cubic{m, f, d, c.p3, w, c.w1}, middle, u1, depth + 1);
            return;
        }
        here.clear();
        for (const std::uint32_t index : found_) {
            ++tests;
            const Segment& e = segments_[index];
            double lo = 0.0, hi = 0.0;
            if (!capsuleInterval(c.p0.x, c.p0.y, c.p3.x, c.p3.y, radius + 0.5 * c.w0, 0.5 * (c.w1 - c.w0), e.ax, e.ay,
                                 e.bx, e.by, lo, hi)) {
                continue;
            }
            here.emplace_back(lo, hi);
            if (lo <= 0.0 && hi >= 1.0) break;   // corde entièrement gommée
        }
        std::sort(here.begin(), here.end());
        for (const auto& [lo, hi] : here) append(u0 + (u1 - u0) * lo, u0 + (u1 - u0) * hi);
    };
    for (std::size_t i = 0; i < count && !aborted; ++i) {
        walk(walk, segment(path, i), static_cast<double>(i), static_cast<double>(i + 1u), 0);
    }
    // Un simple contact tangent ne gomme rien.
    out.erase(std::remove_if(out.begin(), out.end(), [](const auto& i) { return i.second - i.first < 1e-7; }),
              out.end());
    return !aborted && tests <= maxTests;
}

EraserCut EraserStroke::cut(const VectorPath& path, float radiusPx, std::vector<VectorPath>& pieces,
                            std::size_t maxPieces, std::size_t maxTests) const {
    pieces.clear();
    std::vector<std::pair<double, double>> erased;
    if (!erasedIntervals(path, radiusPx, erased, maxPieces + 1u, maxTests)) return EraserCut::TooComplex;
    if (erased.empty()) return EraserCut::Untouched;

    const auto end = static_cast<double>(segmentCount(path));
    std::vector<std::pair<double, double>> kept;
    double from = 0.0;
    for (const auto& [lo, hi] : erased) {
        if (lo - from > 1e-7) kept.emplace_back(from, lo);
        from = hi;
    }
    if (end - from > 1e-7) kept.emplace_back(from, end);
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
