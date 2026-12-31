#include "innovations/PcStudioTools.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace esquisse {

namespace {

float distSqPointSegment(float px, float py, float ax, float ay, float bx, float by, float& outT) {
    float dx = bx - ax;
    float dy = by - ay;
    float lenSq = dx * dx + dy * dy;
    if (lenSq <= 1e-6f) {
        outT = 0.0f;
        return (px - ax) * (px - ax) + (py - ay) * (py - ay);
    }
    float t = ((px - ax) * dx + (py - ay) * dy) / lenSq;
    t = std::max(0.0f, std::min(1.0f, t));
    outT = t;
    float qx = ax + t * dx;
    float qy = ay + t * dy;
    return (px - qx) * (px - qx) + (py - qy) * (py - qy);
}

bool segmentIntersect(float ax, float ay, float bx, float by,
                      float cx, float cy, float dx, float dy,
                      float& outT, float& outX, float& outY) {
    float rX = bx - ax;
    float rY = by - ay;
    float sX = dx - cx;
    float sY = dy - cy;
    float denom = rX * sY - rY * sX;
    if (std::abs(denom) < 1e-6f) return false;
    float qpx = cx - ax;
    float qpy = cy - ay;
    float t = (qpx * sY - qpy * sX) / denom;
    float u = (qpx * rY - qpy * rX) / denom;
    if (t >= 0.0f && t <= 1.0f && u >= 0.0f && u <= 1.0f) {
        outT = t;
        outX = ax + t * rX;
        outY = ay + t * rY;
        return true;
    }
    return false;
}

} // namespace

bool InkIntersectionEraser::eraseTailToNearestIntersection(std::vector<InkPolyline>& strokes,
                                                         float tapX, float tapY, float hitTolerance) {
    if (strokes.empty() || hitTolerance <= 0.0f) return false;
    float bestDistSq = hitTolerance * hitTolerance;
    int hitStroke = -1;
    int hitSeg = -1;
    float hitSegT = 0.0f;

    for (int s = 0; s < static_cast<int>(strokes.size()); ++s) {
        const auto& poly = strokes[s];
        for (int i = 0; i + 1 < static_cast<int>(poly.size()); ++i) {
            float t = 0.0f;
            float d2 = distSqPointSegment(tapX, tapY, poly[i].x, poly[i].y, poly[i + 1].x, poly[i + 1].y, t);
            if (d2 <= bestDistSq) {
                bestDistSq = d2;
                hitStroke = s;
                hitSeg = i;
                hitSegT = t;
            }
        }
    }
    if (hitStroke < 0) return false;

    auto& target = strokes[hitStroke];
    float tapPos = static_cast<float>(hitSeg) + hitSegT;

    struct Hit {
        float pos;
        float x;
        float y;
        float pressure;
    };
    std::vector<Hit> hits;
    for (int s = 0; s < static_cast<int>(strokes.size()); ++s) {
        if (s == hitStroke) continue;
        const auto& other = strokes[s];
        for (int i = 0; i + 1 < static_cast<int>(target.size()); ++i) {
            for (int j = 0; j + 1 < static_cast<int>(other.size()); ++j) {
                float t = 0.0f, ix = 0.0f, iy = 0.0f;
                if (segmentIntersect(target[i].x, target[i].y, target[i + 1].x, target[i + 1].y,
                                     other[j].x, other[j].y, other[j + 1].x, other[j + 1].y,
                                     t, ix, iy)) {
                    float pr = target[i].pressure + t * (target[i + 1].pressure - target[i].pressure);
                    hits.push_back({static_cast<float>(i) + t, ix, iy, pr});
                }
            }
        }
    }

    if (hits.empty()) return false;
    // Trouver l'intersection la plus proche de l'endroit touché.
    auto bestIt = std::min_element(hits.begin(), hits.end(), [&](const Hit& a, const Hit& b) {
        return std::abs(a.pos - tapPos) < std::abs(b.pos - tapPos);
    });

    int cutSeg = static_cast<int>(std::floor(bestIt->pos));
    InkPoint cutPt{bestIt->x, bestIt->y, bestIt->pressure};
    if (tapPos >= bestIt->pos) {
        // Effacer la queue après l'intersection
        target.resize(static_cast<std::size_t>(cutSeg + 1));
        target.push_back(cutPt);
    } else {
        // Effacer la tête avant l'intersection
        InkPolyline kept;
        kept.push_back(cutPt);
        for (int i = cutSeg + 1; i < static_cast<int>(target.size()); ++i) {
            kept.push_back(target[i]);
        }
        target = std::move(kept);
    }
    return true;
}

InkPoint RulerConstraints::snapParallel(const InkPoint& p, float anchorX, float anchorY, float angleRad) {
    return snapAlong(p, anchorX, anchorY, std::cos(angleRad), std::sin(angleRad));
}

InkPoint RulerConstraints::snapAlong(const InkPoint& p, float anchorX, float anchorY, float ux, float uy) {
    float proj = (p.x - anchorX) * ux + (p.y - anchorY) * uy;
    return {anchorX + proj * ux, anchorY + proj * uy, p.pressure};
}

InkPoint RulerConstraints::snapRadial(const InkPoint& p, float focusX, float focusY, float startX, float startY) {
    float dx = startX - focusX;
    float dy = startY - focusY;
    if (dx * dx + dy * dy < 1e-8f) return p;
    return snapParallel(p, focusX, focusY, std::atan2(dy, dx));
}

std::vector<std::uint8_t> ShadingAssist::computeShadowPass(const std::uint8_t* lineartRgba, int w, int h,
                                                           float lightDirX, float lightDirY,
                                                           std::uint32_t shadowArgb, int maxDistPx) {
    if (!lineartRgba || w <= 0 || h <= 0 || maxDistPx <= 0) return {};
    std::vector<std::uint8_t> out(static_cast<std::size_t>(w) * h * 4u, 0);
    float lLen = std::sqrt(lightDirX * lightDirX + lightDirY * lightDirY);
    if (lLen < 1e-4f) return out;
    float sx = -lightDirX / lLen;
    float sy = -lightDirY / lLen;

    std::uint8_t sr = static_cast<std::uint8_t>((shadowArgb >> 16) & 0xFFu);
    std::uint8_t sg = static_cast<std::uint8_t>((shadowArgb >> 8) & 0xFFu);
    std::uint8_t sb = static_cast<std::uint8_t>(shadowArgb & 0xFFu);
    float sa = static_cast<float>((shadowArgb >> 24) & 0xFFu) / 255.0f;

    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            std::size_t idx = (static_cast<std::size_t>(y) * w + static_cast<std::size_t>(x)) * 4u;
            if (lineartRgba[idx + 3] >= 128) continue;
            // Marche vers la lumière : si un trait d'encrage bloque, ce pixel reçoit de l'ombre.
            float occ = 0.0f;
            for (int step = 1; step <= maxDistPx; ++step) {
                int lx = static_cast<int>(std::lround(static_cast<float>(x) - sx * static_cast<float>(step)));
                int ly = static_cast<int>(std::lround(static_cast<float>(y) - sy * static_cast<float>(step)));
                if (lx < 0 || lx >= w || ly < 0 || ly >= h) break;
                std::size_t lIdx = (static_cast<std::size_t>(ly) * w + static_cast<std::size_t>(lx)) * 4u;
                if (lineartRgba[lIdx + 3] >= 128) {
                    occ = 1.0f - static_cast<float>(step - 1) / static_cast<float>(maxDistPx);
                    break;
                }
            }
            if (occ > 0.0f) {
                std::uint8_t a = static_cast<std::uint8_t>(std::lround(occ * sa * 255.0f));
                out[idx] = sr;
                out[idx + 1] = sg;
                out[idx + 2] = sb;
                out[idx + 3] = a;
            }
        }
    }
    return out;
}

bool ShadingAssist::shadeTile(const std::uint8_t* alpha, int width, int height, const Params& params,
                              std::uint8_t* outRgba) {
    constexpr int kSide = 256;
    std::fill(outRgba, outRgba + kSide * kSide * 4, std::uint8_t{0});
    const auto inkAt = [alpha](int x, int y) {
        const int plane = (y + kSide) / kSide * 3 + (x + kSide) / kSide;
        return alpha[static_cast<std::size_t>(plane) * kSide * kSide +
                     static_cast<std::size_t>((y + kSide) % kSide) * kSide + (x + kSide) % kSide] >= kInkAlpha;
    };
    const int distance = std::clamp(params.distancePx, 1, kMaxDistancePx);
    int offsetX[kMaxDistancePx];
    int offsetY[kMaxDistancePx];
    for (int step = 1; step <= distance; ++step) {
        offsetX[step - 1] = static_cast<int>((static_cast<std::int64_t>(step) * params.stepX + 32768) >> 16);
        offsetY[step - 1] = static_cast<int>((static_cast<std::int64_t>(step) * params.stepY + 32768) >> 16);
    }
    const std::uint32_t colorA = params.argb >> 24;
    const std::uint32_t channels[3] = {(params.argb >> 16) & 255u, (params.argb >> 8) & 255u, params.argb & 255u};
    bool any = false;
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            if (inkAt(x, y)) continue;
            for (int step = 1; step <= distance; ++step) {
                if (!inkAt(x + offsetX[step - 1], y + offsetY[step - 1])) continue;
                // Pleine au contact du trait, puis décroissante jusqu'à la portée.
                const std::uint32_t a =
                    (colorA * static_cast<std::uint32_t>(distance - step + 1) + distance / 2) / distance;
                std::uint8_t* px = outRgba + (y * kSide + x) * 4;
                for (int c = 0; c < 3; ++c) px[c] = static_cast<std::uint8_t>((channels[c] * a + 127u) / 255u);
                px[3] = static_cast<std::uint8_t>(a);
                any = any || a != 0u;
                break;
            }
        }
    }
    return any;
}

void LiftOffTaper::applyTailTaper(std::vector<InkPoint>& samples, int tailCount, float minFactor) {
    if (samples.empty() || tailCount <= 0) return;
    int n = static_cast<int>(samples.size());
    int count = std::min(n, tailCount);
    float floorFactor = std::max(0.02f, std::min(1.0f, minFactor));
    for (int i = 0; i < count; ++i) {
        int idx = n - count + i;
        float t = static_cast<float>(i + 1) / static_cast<float>(count);
        float mult = 1.0f - (1.0f - floorFactor) * t;
        samples[idx].pressure = std::max(0.01f, std::min(1.0f, samples[idx].pressure * mult));
    }
}

} // namespace esquisse
