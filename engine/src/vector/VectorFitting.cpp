#include "vector/VectorFitting.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace esquisse {

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kCornerAngleCos = 0.6427876f; // cos(50°)
constexpr float kCloseEpsilonPx = 1.5f;

struct RawPt {
    float x = 0.0f;
    float y = 0.0f;
    float w = 1.0f;
    bool corner = false;
};

float distSq(float ax, float ay, float bx, float by) noexcept {
    const float dx = bx - ax;
    const float dy = by - ay;
    return dx * dx + dy * dy;
}

float pointToSegDist(const RawPt& p, const RawPt& a, const RawPt& b, float& outT) noexcept {
    const float dx = b.x - a.x;
    const float dy = b.y - a.y;
    const float lenSq = dx * dx + dy * dy;
    if (lenSq <= 1e-8f) {
        outT = 0.0f;
        return std::sqrt(distSq(p.x, p.y, a.x, a.y));
    }
    const float t = std::clamp(((p.x - a.x) * dx + (p.y - a.y) * dy) / lenSq, 0.0f, 1.0f);
    outT = t;
    const float projX = a.x + t * dx;
    const float projY = a.y + t * dy;
    return std::sqrt(distSq(p.x, p.y, projX, projY));
}

void rdpMark(const std::vector<RawPt>& pts, int start, int end, float epsPos, float epsWidth,
             std::vector<bool>& keep) {
    if (end - start <= 1) return;
    float bestScore = -1.0f;
    int bestIdx = -1;
    for (int i = start + 1; i < end; ++i) {
        float t = 0.0f;
        const float dPos = pointToSegDist(pts[static_cast<std::size_t>(i)],
                                          pts[static_cast<std::size_t>(start)],
                                          pts[static_cast<std::size_t>(end)], t);
        const float wInterp = pts[static_cast<std::size_t>(start)].w * (1.0f - t) +
                              pts[static_cast<std::size_t>(end)].w * t;
        const float dW = std::fabs(pts[static_cast<std::size_t>(i)].w - wInterp);
        const float sPos = epsPos > 0.0f ? dPos / epsPos : 0.0f;
        const float sW = epsWidth > 0.0f ? dW / epsWidth : 0.0f;
        const float score = std::max(sPos, sW);
        if (pts[static_cast<std::size_t>(i)].corner) {
            keep[static_cast<std::size_t>(i)] = true;
            rdpMark(pts, start, i, epsPos, epsWidth, keep);
            rdpMark(pts, i, end, epsPos, epsWidth, keep);
            return;
        }
        if (score > bestScore) {
            bestScore = score;
            bestIdx = i;
        }
    }
    if (bestScore > 1.0f && bestIdx >= 0) {
        keep[static_cast<std::size_t>(bestIdx)] = true;
        rdpMark(pts, start, bestIdx, epsPos, epsWidth, keep);
        rdpMark(pts, bestIdx, end, epsPos, epsWidth, keep);
    }
}

void markCorners(std::vector<RawPt>& pts) {
    if (pts.size() < 3u) return;
    for (std::size_t i = 1; i + 1 < pts.size(); ++i) {
        const float ax = pts[i].x - pts[i - 1].x;
        const float ay = pts[i].y - pts[i - 1].y;
        const float bx = pts[i + 1].x - pts[i].x;
        const float by = pts[i + 1].y - pts[i].y;
        const float la = std::sqrt(ax * ax + ay * ay);
        const float lb = std::sqrt(bx * bx + by * by);
        if (la < 1.5f || lb < 1.5f) continue;
        const float cosA = (ax * bx + ay * by) / (la * lb);
        if (cosA < kCornerAngleCos) {
            pts[i].corner = true;
        }
    }
}

} // namespace

VectorPath fitSamplesToVectorPath(const std::vector<BrushSample>& samples,
                                  std::uint32_t strokeArgb,
                                  float baseWidthPx,
                                  float opacity,
                                  bool forceClosed) {
    VectorPath out;
    out.stroke_argb = strokeArgb;
    out.fill_argb = 0u;
    out.stroke_width = std::clamp(std::isfinite(baseWidthPx) ? baseWidthPx : 4.0f, 0.5f, 4096.0f);
    out.opacity = std::clamp(std::isfinite(opacity) ? opacity : 1.0f, 0.0f, 1.0f);
    out.cap = 0;
    out.join = 0;

    if (samples.empty()) return out;

    // 1. Dédoublonnage des points quasi confondus.
    std::vector<RawPt> raw;
    raw.reserve(samples.size());
    for (const BrushSample& s : samples) {
        if (!std::isfinite(s.x) || !std::isfinite(s.y)) continue;
        const float p = std::clamp(std::isfinite(s.pressure) ? s.pressure : 1.0f, 0.08f, 1.0f);
        const float w = std::max(0.4f, out.stroke_width * p);
        if (raw.empty() || distSq(raw.back().x, raw.back().y, s.x, s.y) >= 0.09f) {
            raw.push_back(RawPt{s.x, s.y, w, false});
        } else {
            raw.back().w = std::max(raw.back().w, w);
        }
    }
    if (raw.empty()) {
        const BrushSample& s = samples.front();
        if (std::isfinite(s.x) && std::isfinite(s.y)) {
            const float w = std::max(0.4f, out.stroke_width * std::clamp(s.pressure, 0.08f, 1.0f));
            VectorNode n{s.x, s.y, s.x, s.y, s.x, s.y, w};
            out.nodes.push_back(n);
            out.stroke_width = w;
        }
        return out;
    }

    if (raw.size() == 1u) {
        const RawPt& r = raw[0];
        out.nodes.push_back(VectorNode{r.x, r.y, r.x, r.y, r.x, r.y, r.w});
        out.stroke_width = r.w;
        return out;
    }

    // 2. Détection de fermeture si la boucle se referme sur elle-même.
    const bool closed = forceClosed ||
        (raw.size() >= 4u && distSq(raw.front().x, raw.front().y, raw.back().x, raw.back().y) <= kCloseEpsilonPx * kCloseEpsilonPx);
    if (closed && raw.size() >= 4u &&
        distSq(raw.front().x, raw.front().y, raw.back().x, raw.back().y) <= kCloseEpsilonPx * kCloseEpsilonPx) {
        raw.pop_back();
    }
    out.closed = closed && raw.size() >= 3u;

    // 3. Préservation des sommets vifs + simplification Ramer-Douglas-Peucker.
    markCorners(raw);
    const float epsPos = std::clamp(out.stroke_width * 0.12f, 0.45f, 1.5f);
    const float epsWidth = std::max(0.35f, out.stroke_width * 0.08f);
    std::vector<bool> keep(raw.size(), false);
    keep.front() = true;
    keep.back() = true;
    rdpMark(raw, 0, static_cast<int>(raw.size()) - 1, epsPos, epsWidth, keep);

    std::vector<RawPt> simplified;
    simplified.reserve(raw.size());
    for (std::size_t i = 0; i < raw.size(); ++i) {
        if (keep[i]) simplified.push_back(raw[i]);
    }
    // Borner le nombre de nœuds si un trait exceptionnellement long dépasse la limite.
    while (simplified.size() > kMaxVectorNodesPerPath) {
        std::vector<RawPt> down;
        down.reserve((simplified.size() + 1u) / 2u + 1u);
        down.push_back(simplified.front());
        for (std::size_t i = 2; i + 1 < simplified.size(); i += 2) {
            down.push_back(simplified[i]);
        }
        down.push_back(simplified.back());
        simplified = std::move(down);
    }

    // 4. Vérifier si la largeur varie réellement le long du tracé.
    float minW = simplified.front().w;
    float maxW = simplified.front().w;
    float sumW = 0.0f;
    for (const RawPt& p : simplified) {
        minW = std::min(minW, p.w);
        maxW = std::max(maxW, p.w);
        sumW += p.w;
    }
    out.variable_width = (maxW - minW) > std::max(0.45f, maxW * 0.08f);
    if (!out.variable_width) {
        out.stroke_width = sumW / static_cast<float>(simplified.size());
    }

    // 5. Poignées de Bézier cubiques centripètes (tension 1/6, nulles aux coins vifs).
    const std::size_t n = simplified.size();
    out.nodes.resize(n);
    for (std::size_t i = 0; i < n; ++i) {
        const RawPt& cur = simplified[i];
        VectorNode node{cur.x, cur.y, cur.x, cur.y, cur.x, cur.y, out.variable_width ? cur.w : out.stroke_width};

        const bool hasPrev = (i > 0u) || out.closed;
        const bool hasNext = (i + 1u < n) || out.closed;
        if (hasPrev && hasNext && !cur.corner && n >= 3u) {
            const RawPt& prev = simplified[(i + n - 1u) % n];
            const RawPt& next = simplified[(i + 1u) % n];
            const float lenPrev = std::sqrt(distSq(prev.x, prev.y, cur.x, cur.y));
            const float lenNext = std::sqrt(distSq(cur.x, cur.y, next.x, next.y));
            const float tx = (next.x - prev.x) / 6.0f;
            const float ty = (next.y - prev.y) / 6.0f;
            const float tLen = std::sqrt(tx * tx + ty * ty);
            if (tLen > 1e-4f) {
                const float maxIn = lenPrev * 0.45f;
                const float maxOut = lenNext * 0.45f;
                const float sIn = (tLen > maxIn) ? (maxIn / tLen) : 1.0f;
                const float sOut = (tLen > maxOut) ? (maxOut / tLen) : 1.0f;
                node.in_x = cur.x - tx * sIn;
                node.in_y = cur.y - ty * sIn;
                node.out_x = cur.x + tx * sOut;
                node.out_y = cur.y + ty * sOut;
            }
        }
        out.nodes[i] = node;
    }
    return out;
}

} // namespace esquisse
