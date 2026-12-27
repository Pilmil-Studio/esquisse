#include "vector/VectorRasterizer.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "render_cpu/PixelMath.hpp"
#include "tiles/TileConstants.hpp"

namespace esquisse {

namespace {

constexpr int kTile = static_cast<int>(kTileWidth);
constexpr float kPi = 3.14159265358979323846f;
constexpr int kMaxFlattenDepth = 9;

inline float smoothstepCoverage(float dist) noexcept {
    // dist < -0.5 => 1.0, dist > +0.5 => 0.0
    const float t = std::clamp(0.5f - dist, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

void flattenCubic(float x0, float y0, float w0,
                  float x1, float y1,
                  float x2, float y2,
                  float x3, float y3, float w3,
                  float flatSq, int depth,
                  std::vector<FlatPoint>& out) {
    if (depth >= kMaxFlattenDepth) {
        out.push_back(FlatPoint{x3, y3, w3});
        return;
    }
    const float dx = x3 - x0;
    const float dy = y3 - y0;
    const float d1 = std::fabs((x1 - x3) * dy - (y1 - y3) * dx);
    const float d2 = std::fabs((x2 - x3) * dy - (y2 - y3) * dx);
    const float sumD = d1 + d2;
    const float lenSq = dx * dx + dy * dy;
    if (sumD * sumD <= flatSq * std::max(lenSq, 1.0f)) {
        out.push_back(FlatPoint{x3, y3, w3});
        return;
    }
    const float x01 = 0.5f * (x0 + x1), y01 = 0.5f * (y0 + y1);
    const float x12 = 0.5f * (x1 + x2), y12 = 0.5f * (y1 + y2);
    const float x23 = 0.5f * (x2 + x3), y23 = 0.5f * (y2 + y3);
    const float x012 = 0.5f * (x01 + x12), y012 = 0.5f * (y01 + y12);
    const float x123 = 0.5f * (x12 + x23), y123 = 0.5f * (y12 + y23);
    const float x0123 = 0.5f * (x012 + x123), y0123 = 0.5f * (y012 + y123);
    const float wm = 0.5f * (w0 + w3);
    flattenCubic(x0, y0, w0, x01, y01, x012, y012, x0123, y0123, wm, flatSq, depth + 1, out);
    flattenCubic(x0123, y0123, wm, x123, y123, x23, y23, x3, y3, w3, flatSq, depth + 1, out);
}

// Distance signée à une capsule conique (p0, r0) -> (p1, r1).
float sdTaperedCapsule(float px, float py,
                       float ax, float ay, float ra,
                       float bx, float by, float rb,
                       bool flatStartCap, bool flatEndCap) noexcept {
    const float pax = px - ax;
    const float pay = py - ay;
    const float bax = bx - ax;
    const float bay = by - ay;
    const float lenSq = bax * bax + bay * bay;
    if (lenSq <= 1e-6f) {
        return std::sqrt(pax * pax + pay * pay) - std::max(ra, rb);
    }
    const float rawT = (pax * bax + pay * bay) / lenSq;
    const float len = std::sqrt(lenSq);
    if (flatStartCap && rawT < 0.0f) {
        const float axial = -rawT * len;
        const float perp = std::fabs((pax * (-bay) + pay * bax) / len);
        return std::max(axial, perp - ra);
    }
    if (flatEndCap && rawT > 1.0f) {
        const float axial = (rawT - 1.0f) * len;
        const float perp = std::fabs((pax * (-bay) + pay * bax) / len);
        return std::max(axial, perp - rb);
    }
    const float t = std::clamp(rawT, 0.0f, 1.0f);
    const float cx = ax + bax * t;
    const float cy = ay + bay * t;
    const float dx = px - cx;
    const float dy = py - cy;
    const float r = ra + (rb - ra) * t;
    return std::sqrt(dx * dx + dy * dy) - r;
}

bool pointInPolygonNonZero(const std::vector<FlatPoint>& pts, float px, float py) noexcept {
    if (pts.size() < 3u) return false;
    int winding = 0;
    const std::size_t n = pts.size();
    for (std::size_t i = 0; i < n; ++i) {
        const FlatPoint& a = pts[i];
        const FlatPoint& b = pts[(i + 1u) % n];
        if (a.y <= py) {
            if (b.y > py) {
                const float cross = (b.x - a.x) * (py - a.y) - (px - a.x) * (b.y - a.y);
                if (cross > 0.0f) ++winding;
            }
        } else {
            if (b.y <= py) {
                const float cross = (b.x - a.x) * (py - a.y) - (px - a.x) * (b.y - a.y);
                if (cross < 0.0f) --winding;
            }
        }
    }
    return winding != 0;
}

float pointToSegmentDistSq(float px, float py, float ax, float ay, float bx, float by) noexcept {
    const float bax = bx - ax;
    const float bay = by - ay;
    const float lenSq = bax * bax + bay * bay;
    if (lenSq <= 1e-8f) {
        const float dx = px - ax;
        const float dy = py - ay;
        return dx * dx + dy * dy;
    }
    const float t = std::clamp(((px - ax) * bax + (py - ay) * bay) / lenSq, 0.0f, 1.0f);
    const float dx = px - (ax + t * bax);
    const float dy = py - (ay + t * bay);
    return dx * dx + dy * dy;
}

float orient2d(float ax, float ay, float bx, float by, float cx, float cy) noexcept {
    return (bx - ax) * (cy - ay) - (by - ay) * (cx - ax);
}

bool segmentsIntersect(float ax, float ay, float bx, float by,
                       float cx, float cy, float dx, float dy) noexcept {
    const float o1 = orient2d(ax, ay, bx, by, cx, cy);
    const float o2 = orient2d(ax, ay, bx, by, dx, dy);
    const float o3 = orient2d(cx, cy, dx, dy, ax, ay);
    const float o4 = orient2d(cx, cy, dx, dy, bx, by);
    if ((o1 > 0.0f) != (o2 > 0.0f) && (o3 > 0.0f) != (o4 > 0.0f)) return true;
    return false;
}

float segToSegDistSq(float ax, float ay, float bx, float by,
                     float cx, float cy, float dx, float dy) noexcept {
    if (segmentsIntersect(ax, ay, bx, by, cx, cy, dx, dy)) return 0.0f;
    float d = pointToSegmentDistSq(ax, ay, cx, cy, dx, dy);
    d = std::min(d, pointToSegmentDistSq(bx, by, cx, cy, dx, dy));
    d = std::min(d, pointToSegmentDistSq(cx, cy, ax, ay, bx, by));
    d = std::min(d, pointToSegmentDistSq(dx, dy, ax, ay, bx, by));
    return d;
}

void compositeCoverageBuffer(std::uint8_t* tileRgba,
                             const std::uint8_t* cov,
                             std::uint32_t argb,
                             float opacity,
                             int x0, int y0, int x1, int y1) noexcept {
    const float baseA = static_cast<float>((argb >> 24) & 0xFFu) / 255.0f * std::clamp(opacity, 0.0f, 1.0f);
    if (baseA <= 0.0f) return;
    const std::uint8_t r = static_cast<std::uint8_t>((argb >> 16) & 0xFFu);
    const std::uint8_t g = static_cast<std::uint8_t>((argb >> 8) & 0xFFu);
    const std::uint8_t b = static_cast<std::uint8_t>(argb & 0xFFu);
    const int baseA255 = static_cast<int>(baseA * 255.0f + 0.5f);
    for (int y = y0; y < y1; ++y) {
        const std::size_t rowOff = static_cast<std::size_t>(y) * static_cast<std::size_t>(kTile);
        for (int x = x0; x < x1; ++x) {
            const std::uint8_t c = cov[rowOff + static_cast<std::size_t>(x)];
            if (c == 0u) continue;
            const std::uint8_t sa = pixel_math::mul255(c, static_cast<std::uint8_t>(baseA255));
            if (sa == 0u) continue;
            std::uint8_t* dst = tileRgba + (rowOff + static_cast<std::size_t>(x)) * 4u;
            pixel_math::blendSourceOver(dst,
                                        pixel_math::mul255(r, sa),
                                        pixel_math::mul255(g, sa),
                                        pixel_math::mul255(b, sa),
                                        sa);
        }
    }
}

void rasterizeFill(const std::vector<FlatPoint>& pts,
                   int tileOx, int tileOy, int x0, int y0, int x1, int y1,
                   std::uint8_t* cov) {
    if (pts.size() < 3u) return;
    const std::size_t n = pts.size();
    std::vector<float> xs;
    xs.reserve(16u);
    constexpr int kSubY = 4;
    for (int ly = y0; ly < y1; ++ly) {
        std::uint8_t* row = cov + static_cast<std::size_t>(ly) * static_cast<std::size_t>(kTile);
        for (int sy = 0; sy < kSubY; ++sy) {
            const float sampleY = static_cast<float>(tileOy + ly) + (static_cast<float>(sy) + 0.5f) / static_cast<float>(kSubY);
            struct EdgeHit { float x; int dir; };
            thread_local std::vector<EdgeHit> hits;
            hits.clear();
            for (std::size_t i = 0; i < n; ++i) {
                const FlatPoint& a = pts[i];
                const FlatPoint& b = pts[(i + 1u) % n];
                if (a.y <= sampleY && b.y > sampleY) {
                    const float t = (sampleY - a.y) / (b.y - a.y);
                    hits.push_back(EdgeHit{a.x + t * (b.x - a.x), +1});
                } else if (b.y <= sampleY && a.y > sampleY) {
                    const float t = (sampleY - a.y) / (b.y - a.y);
                    hits.push_back(EdgeHit{a.x + t * (b.x - a.x), -1});
                }
            }
            if (hits.empty()) continue;
            std::sort(hits.begin(), hits.end(), [](const EdgeHit& l, const EdgeHit& r) { return l.x < r.x; });
            int winding = 0;
            float spanStart = 0.0f;
            for (const EdgeHit& h : hits) {
                const int prev = winding;
                winding += h.dir;
                if (prev == 0 && winding != 0) {
                    spanStart = h.x;
                } else if (prev != 0 && winding == 0) {
                    const float lx0 = spanStart - static_cast<float>(tileOx);
                    const float lx1 = h.x - static_cast<float>(tileOx);
                    const int px0 = std::max(x0, static_cast<int>(std::floor(lx0)));
                    const int px1 = std::min(x1, static_cast<int>(std::ceil(lx1)));
                    for (int lx = px0; lx < px1; ++lx) {
                        const float left = std::max(lx0, static_cast<float>(lx));
                        const float right = std::min(lx1, static_cast<float>(lx + 1));
                        const float covFrac = std::clamp(right - left, 0.0f, 1.0f);
                        const int add = static_cast<int>(covFrac * (255.0f / static_cast<float>(kSubY)) + 0.5f);
                        const int next = std::min(255, static_cast<int>(row[lx]) + add);
                        row[lx] = static_cast<std::uint8_t>(next);
                    }
                }
            }
        }
    }
}

void rasterizeStroke(const VectorPath& path,
                     const std::vector<FlatPoint>& pts,
                     int tileOx, int tileOy, int x0, int y0, int x1, int y1,
                     std::uint8_t* cov) {
    if (pts.empty()) return;
    if (pts.size() == 1u) {
        const FlatPoint& p = pts[0];
        const float r = std::max(0.2f, p.width * 0.5f);
        const int bx0 = std::max(x0, static_cast<int>(std::floor(p.x - r - 1.0f)) - tileOx);
        const int by0 = std::max(y0, static_cast<int>(std::floor(p.y - r - 1.0f)) - tileOy);
        const int bx1 = std::min(x1, static_cast<int>(std::ceil(p.x + r + 1.0f)) - tileOx);
        const int by1 = std::min(y1, static_cast<int>(std::ceil(p.y + r + 1.0f)) - tileOy);
        for (int ly = by0; ly < by1; ++ly) {
            const float cy = static_cast<float>(tileOy + ly) + 0.5f;
            for (int lx = bx0; lx < bx1; ++lx) {
                const float cx = static_cast<float>(tileOx + lx) + 0.5f;
                const float d = std::sqrt((cx - p.x) * (cx - p.x) + (cy - p.y) * (cy - p.y)) - r;
                const std::uint8_t c = pixel_math::floatToByte(smoothstepCoverage(d));
                const std::size_t idx = static_cast<std::size_t>(ly) * static_cast<std::size_t>(kTile) + static_cast<std::size_t>(lx);
                if (c > cov[idx]) cov[idx] = c;
            }
        }
        return;
    }

    const std::size_t segCount = path.closed ? pts.size() : pts.size() - 1u;
    const bool buttCap = !path.closed && path.cap == 1u;
    const bool squareCap = !path.closed && path.cap == 2u;
    for (std::size_t i = 0; i < segCount; ++i) {
        FlatPoint a = pts[i];
        FlatPoint b = pts[(i + 1u) % pts.size()];
        const float ra = std::max(0.2f, a.width * 0.5f);
        const float rb = std::max(0.2f, b.width * 0.5f);
        const bool isStart = !path.closed && i == 0u;
        const bool isEnd = !path.closed && i + 1u == segCount;
        if (squareCap && (isStart || isEnd)) {
            const float dx = b.x - a.x;
            const float dy = b.y - a.y;
            const float len = std::sqrt(dx * dx + dy * dy);
            if (len > 1e-4f) {
                const float ux = dx / len;
                const float uy = dy / len;
                if (isStart) { a.x -= ux * ra; a.y -= uy * ra; }
                if (isEnd) { b.x += ux * rb; b.y += uy * rb; }
            }
        }
        const float maxR = std::max(ra, rb) + 1.0f;
        const int bx0 = std::max(x0, static_cast<int>(std::floor(std::min(a.x, b.x) - maxR)) - tileOx);
        const int by0 = std::max(y0, static_cast<int>(std::floor(std::min(a.y, b.y) - maxR)) - tileOy);
        const int bx1 = std::min(x1, static_cast<int>(std::ceil(std::max(a.x, b.x) + maxR)) - tileOx);
        const int by1 = std::min(y1, static_cast<int>(std::ceil(std::max(a.y, b.y) + maxR)) - tileOy);
        if (bx1 <= bx0 || by1 <= by0) continue;
        const bool flatStart = isStart && (buttCap || squareCap);
        const bool flatEnd = isEnd && (buttCap || squareCap);
        for (int ly = by0; ly < by1; ++ly) {
            const float cy = static_cast<float>(tileOy + ly) + 0.5f;
            std::uint8_t* row = cov + static_cast<std::size_t>(ly) * static_cast<std::size_t>(kTile);
            for (int lx = bx0; lx < bx1; ++lx) {
                const float cx = static_cast<float>(tileOx + lx) + 0.5f;
                const float d = sdTaperedCapsule(cx, cy, a.x, a.y, ra, b.x, b.y, rb, flatStart, flatEnd);
                const std::uint8_t c = pixel_math::floatToByte(smoothstepCoverage(d));
                if (c > row[lx]) row[lx] = c;
            }
        }
    }
}

} // namespace

void flattenVectorPath(const VectorPath& path, std::vector<FlatPoint>& outPts, float flatnessPx) {
    outPts.clear();
    if (path.nodes.empty()) return;
    const float flatSq = flatnessPx * flatnessPx;
    const auto wOf = [&](const VectorNode& n) { return path.variable_width ? n.width : path.stroke_width; };
    const std::size_t n = path.nodes.size();
    outPts.reserve(n * 4u);
    outPts.push_back(FlatPoint{path.nodes[0].x, path.nodes[0].y, wOf(path.nodes[0])});
    const std::size_t segCount = path.closed ? n : (n - 1u);
    for (std::size_t i = 0; i < segCount; ++i) {
        const VectorNode& a = path.nodes[i];
        const VectorNode& b = path.nodes[(i + 1u) % n];
        const float wa = wOf(a);
        const float wb = wOf(b);
        const bool straight = (std::fabs(a.out_x - a.x) < 1e-3f && std::fabs(a.out_y - a.y) < 1e-3f &&
                               std::fabs(b.in_x - b.x) < 1e-3f && std::fabs(b.in_y - b.y) < 1e-3f);
        if (straight) {
            outPts.push_back(FlatPoint{b.x, b.y, wb});
        } else {
            flattenCubic(a.x, a.y, wa, a.out_x, a.out_y, b.in_x, b.in_y, b.x, b.y, wb, flatSq, 0, outPts);
        }
    }
    if (path.closed && outPts.size() > 1u) {
        outPts.pop_back();
    }
}

VectorBounds vectorPathBounds(const VectorPath& path) {
    if (path.nodes.empty()) return VectorBounds{};
    float minX = path.nodes[0].x;
    float minY = path.nodes[0].y;
    float maxX = path.nodes[0].x;
    float maxY = path.nodes[0].y;
    float maxW = path.variable_width ? path.nodes[0].width : path.stroke_width;
    for (const VectorNode& n : path.nodes) {
        minX = std::min({minX, n.x, n.in_x, n.out_x});
        minY = std::min({minY, n.y, n.in_y, n.out_y});
        maxX = std::max({maxX, n.x, n.in_x, n.out_x});
        maxY = std::max({maxY, n.y, n.in_y, n.out_y});
        if (path.variable_width) maxW = std::max(maxW, n.width);
    }
    const float pad = (path.hasStroke() ? maxW * (path.cap == 2u ? 0.75f : 0.5f) : 0.0f) + 2.0f;
    return VectorBounds{minX - pad, minY - pad, maxX + pad, maxY + pad};
}

int hitTestVectorLayer(const VectorLayerData& layer, float cx, float cy, float tolerancePx) {
    std::vector<FlatPoint> pts;
    const float tol = std::max(0.0f, tolerancePx);
    for (int idx = static_cast<int>(layer.paths.size()) - 1; idx >= 0; --idx) {
        const VectorPath& path = layer.paths[static_cast<std::size_t>(idx)];
        const VectorBounds b = vectorPathBounds(path);
        if (cx < b.x0 - tol || cx > b.x1 + tol || cy < b.y0 - tol || cy > b.y1 + tol) continue;
        flattenVectorPath(path, pts, 0.5f);
        if (pts.empty()) continue;
        if (path.hasFill() && pointInPolygonNonZero(pts, cx, cy)) {
            return idx;
        }
        if (pts.size() == 1u) {
            const float r = std::max(tol, path.variable_width ? pts[0].width * 0.5f : path.stroke_width * 0.5f) + tol;
            const float dx = cx - pts[0].x;
            const float dy = cy - pts[0].y;
            if (dx * dx + dy * dy <= r * r) return idx;
            continue;
        }
        const std::size_t segCount = path.closed ? pts.size() : pts.size() - 1u;
        for (std::size_t i = 0; i < segCount; ++i) {
            const FlatPoint& a = pts[i];
            const FlatPoint& b = pts[(i + 1u) % pts.size()];
            const float hitR = 0.5f * std::max(a.width, b.width) + tol;
            if (pointToSegmentDistSq(cx, cy, a.x, a.y, b.x, b.y) <= hitR * hitR) {
                return idx;
            }
        }
    }
    return -1;
}

bool doesPolylineIntersectPath(const std::vector<std::pair<float, float>>& eraserPts,
                               float eraserRadiusPx,
                               const VectorPath& path) {
    if (eraserPts.empty() || path.nodes.empty()) return false;
    float eMinX = eraserPts[0].first, eMaxX = eMinX;
    float eMinY = eraserPts[0].second, eMaxY = eMinY;
    for (const auto& pt : eraserPts) {
        eMinX = std::min(eMinX, pt.first);
        eMaxX = std::max(eMaxX, pt.first);
        eMinY = std::min(eMinY, pt.second);
        eMaxY = std::max(eMaxY, pt.second);
    }
    const VectorBounds b = vectorPathBounds(path);
    const float r = std::max(1.0f, eraserRadiusPx);
    if (eMaxX + r < b.x0 || eMinX - r > b.x1 || eMaxY + r < b.y0 || eMinY - r > b.y1) return false;

    std::vector<FlatPoint> pts;
    flattenVectorPath(path, pts, 0.5f);
    if (pts.empty()) return false;

    if (path.hasFill()) {
        for (const auto& ep : eraserPts) {
            if (pointInPolygonNonZero(pts, ep.first, ep.second)) return true;
        }
    }

    const std::size_t eSegs = eraserPts.size() == 1u ? 1u : eraserPts.size() - 1u;
    const std::size_t pSegs = pts.size() == 1u ? 1u : (path.closed ? pts.size() : pts.size() - 1u);
    for (std::size_t ei = 0; ei < eSegs; ++ei) {
        const auto& ea = eraserPts[ei];
        const auto& eb = eraserPts.size() == 1u ? eraserPts[0] : eraserPts[ei + 1u];
        for (std::size_t pi = 0; pi < pSegs; ++pi) {
            const FlatPoint& pa = pts[pi];
            const FlatPoint& pb = pts.size() == 1u ? pts[0] : pts[(pi + 1u) % pts.size()];
            const float thresh = r + 0.5f * std::max(pa.width, pb.width);
            if (segToSegDistSq(ea.first, ea.second, eb.first, eb.second, pa.x, pa.y, pb.x, pb.y) <= thresh * thresh) {
                return true;
            }
        }
    }
    return false;
}

void computeVariableWidthOutline(const VectorPath& path, std::vector<std::pair<float, float>>& outPolygon) {
    outPolygon.clear();
    std::vector<FlatPoint> pts;
    flattenVectorPath(path, pts, 0.35f);
    if (pts.empty()) return;
    if (pts.size() == 1u) {
        const float r = std::max(0.25f, pts[0].width * 0.5f);
        constexpr int kSteps = 16;
        for (int i = 0; i < kSteps; ++i) {
            const float a = (2.0f * kPi * static_cast<float>(i)) / static_cast<float>(kSteps);
            outPolygon.emplace_back(pts[0].x + std::cos(a) * r, pts[0].y + std::sin(a) * r);
        }
        return;
    }

    const std::size_t n = pts.size();
    std::vector<std::pair<float, float>> left;
    std::vector<std::pair<float, float>> right;
    left.reserve(n);
    right.reserve(n);

    float lastNx = 0.0f, lastNy = -1.0f;
    for (std::size_t i = 0; i < n; ++i) {
        float tx = 0.0f, ty = 0.0f;
        if (path.closed) {
            const FlatPoint& prev = pts[(i + n - 1u) % n];
            const FlatPoint& next = pts[(i + 1u) % n];
            tx = next.x - prev.x;
            ty = next.y - prev.y;
        } else if (i == 0u) {
            tx = pts[1].x - pts[0].x;
            ty = pts[1].y - pts[0].y;
        } else if (i + 1u == n) {
            tx = pts[n - 1u].x - pts[n - 2u].x;
            ty = pts[n - 1u].y - pts[n - 2u].y;
        } else {
            tx = pts[i + 1u].x - pts[i - 1u].x;
            ty = pts[i + 1u].y - pts[i - 1u].y;
        }
        const float len = std::sqrt(tx * tx + ty * ty);
        float nx = lastNx, ny = lastNy;
        if (len > 1e-4f) {
            nx = -ty / len;
            ny = tx / len;
            lastNx = nx;
            lastNy = ny;
        }
        const float r = std::max(0.25f, pts[i].width * 0.5f);
        left.emplace_back(pts[i].x + nx * r, pts[i].y + ny * r);
        right.emplace_back(pts[i].x - nx * r, pts[i].y - ny * r);
    }

    outPolygon.reserve(left.size() + right.size() + 16u);
    for (const auto& p : left) outPolygon.push_back(p);

    if (!path.closed) {
        // Embout rond de fin.
        const FlatPoint& end = pts.back();
        const float rEnd = std::max(0.25f, end.width * 0.5f);
        const float a0 = std::atan2(left.back().second - end.y, left.back().first - end.x);
        constexpr int kCapSteps = 6;
        for (int s = 1; s < kCapSteps; ++s) {
            const float a = a0 - (kPi * static_cast<float>(s)) / static_cast<float>(kCapSteps);
            outPolygon.emplace_back(end.x + std::cos(a) * rEnd, end.y + std::sin(a) * rEnd);
        }
    }

    for (auto it = right.rbegin(); it != right.rend(); ++it) outPolygon.push_back(*it);

    if (!path.closed) {
        // Embout rond de départ.
        const FlatPoint& start = pts.front();
        const float rStart = std::max(0.25f, start.width * 0.5f);
        const float a0 = std::atan2(right.front().second - start.y, right.front().first - start.x);
        constexpr int kCapSteps = 6;
        for (int s = 1; s < kCapSteps; ++s) {
            const float a = a0 - (kPi * static_cast<float>(s)) / static_cast<float>(kCapSteps);
            outPolygon.emplace_back(start.x + std::cos(a) * rStart, start.y + std::sin(a) * rStart);
        }
    }
}

bool rasterizeVectorTile(const VectorLayerData& layer,
                         int tx, int ty,
                         int canvasW, int canvasH,
                         std::uint8_t* outTileRgba) {
    if (outTileRgba == nullptr || canvasW <= 0 || canvasH <= 0) return false;
    std::memset(outTileRgba, 0, kTileBytes);
    if (layer.paths.empty()) return false;

    const int tileOx = tx * kTile;
    const int tileOy = ty * kTile;
    const int validW = std::min(kTile, canvasW - tileOx);
    const int validH = std::min(kTile, canvasH - tileOy);
    if (validW <= 0 || validH <= 0) return false;

    std::vector<FlatPoint> pts;
    std::vector<std::uint8_t> cov(kTilePixels, 0u);
    bool anyWritten = false;

    for (const VectorPath& path : layer.paths) {
        if (path.nodes.empty() || path.opacity <= 0.0f) continue;
        const VectorBounds b = vectorPathBounds(path);
        const int bx0 = std::max(0, static_cast<int>(std::floor(b.x0)) - tileOx);
        const int by0 = std::max(0, static_cast<int>(std::floor(b.y0)) - tileOy);
        const int bx1 = std::min(validW, static_cast<int>(std::ceil(b.x1)) - tileOx);
        const int by1 = std::min(validH, static_cast<int>(std::ceil(b.y1)) - tileOy);
        if (bx1 <= bx0 || by1 <= by0) continue;

        flattenVectorPath(path, pts, 0.25f);
        if (pts.empty()) continue;

        if (path.hasFill()) {
            for (int y = by0; y < by1; ++y) {
                std::memset(cov.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(kTile) + bx0,
                            0, static_cast<std::size_t>(bx1 - bx0));
            }
            rasterizeFill(pts, tileOx, tileOy, bx0, by0, bx1, by1, cov.data());
            compositeCoverageBuffer(outTileRgba, cov.data(), path.fill_argb, path.opacity, bx0, by0, bx1, by1);
            anyWritten = true;
        }
        if (path.hasStroke()) {
            for (int y = by0; y < by1; ++y) {
                std::memset(cov.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(kTile) + bx0,
                            0, static_cast<std::size_t>(bx1 - bx0));
            }
            rasterizeStroke(path, pts, tileOx, tileOy, bx0, by0, bx1, by1, cov.data());
            compositeCoverageBuffer(outTileRgba, cov.data(), path.stroke_argb, path.opacity, bx0, by0, bx1, by1);
            anyWritten = true;
        }
    }
    return anyWritten;
}

} // namespace esquisse
