#include "selection/TransformSampler.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace esquisse {

namespace {

long floorDiv(long a, long b) noexcept {
    long q = a / b;
    if ((a % b != 0) && ((a < 0) != (b < 0))) {
        --q;
    }
    return q;
}

long ceilDiv(long a, long b) noexcept {
    return -floorDiv(-a, b);
}

// Moyenne 2×2 prémultipliée, arrondie au plus proche ; w et h pairs.
void downsample2x(const std::uint8_t* src, int w, int h, std::uint8_t* dst) noexcept {
    const int ow = w / 2;
    const int oh = h / 2;
    for (int y = 0; y < oh; ++y) {
        const std::uint8_t* r0 = src + static_cast<std::size_t>(2 * y) * static_cast<std::size_t>(w) * 4u;
        const std::uint8_t* r1 = r0 + static_cast<std::size_t>(w) * 4u;
        std::uint8_t* o = dst + static_cast<std::size_t>(y) * static_cast<std::size_t>(ow) * 4u;
        for (int x = 0; x < ow; ++x) {
            for (int c = 0; c < 4; ++c) {
                const unsigned s = static_cast<unsigned>(r0[8 * x + c]) + r0[8 * x + 4 + c] +
                                   r1[8 * x + c] + r1[8 * x + 4 + c];
                o[4 * x + c] = static_cast<std::uint8_t>((s + 2u) >> 2);
            }
        }
    }
}

} // namespace

Affine affineFromFloats(const float m[6]) noexcept {
    return Affine{m[0], m[1], m[2], m[3], m[4], m[5]};
}

bool invertAffine(const Affine& m, Affine& out) noexcept {
    const double det = m.a * m.d - m.b * m.c;
    if (!std::isfinite(det) || std::abs(det) < 1e-12) {
        return false;
    }
    out.a = m.d / det;
    out.b = -m.b / det;
    out.c = -m.c / det;
    out.d = m.a / det;
    out.tx = -(out.a * m.tx + out.c * m.ty);
    out.ty = -(out.b * m.tx + out.d * m.ty);
    return true;
}

bool affineScales(const Affine& m, double& sMin, double& sMax) noexcept {
    if (!std::isfinite(m.a) || !std::isfinite(m.b) || !std::isfinite(m.c) || !std::isfinite(m.d) ||
        !std::isfinite(m.tx) || !std::isfinite(m.ty)) {
        return false;
    }
    const double e = 0.5 * (m.a * m.a + m.b * m.b + m.c * m.c + m.d * m.d);
    const double det = std::abs(m.a * m.d - m.b * m.c);
    const double disc = std::sqrt(std::max(0.0, e * e - det * det));
    sMax = std::sqrt(e + disc);
    sMin = sMax > 0.0 ? det / sMax : 0.0;
    return true;
}

bool isUsableAffine(const Affine& m) noexcept {
    double sMin = 0.0;
    double sMax = 0.0;
    if (!affineScales(m, sMin, sMax)) {
        return false;
    }
    if (sMin < kTransformMinScale || sMax > kTransformMaxScale) {
        return false;
    }
    Affine inv;
    return invertAffine(m, inv);
}

int transformMipLevel(const Affine& m) noexcept {
    double sMin = 0.0;
    double sMax = 0.0;
    if (!affineScales(m, sMin, sMax) || sMin >= 0.5 || sMin <= 0.0) {
        return 0;
    }
    int level = 0;
    while (level < kTransformMaxMipLevel && sMin * static_cast<double>(1 << (level + 1)) <= 1.0 + 1e-9) {
        ++level;
    }
    return level;
}

CanvasRect transformedBounds(const Affine& m, const CanvasRect& r) noexcept {
    const double xs[2] = {static_cast<double>(r.x0), static_cast<double>(r.x1)};
    const double ys[2] = {static_cast<double>(r.y0), static_cast<double>(r.y1)};
    double minX = 0.0, maxX = 0.0, minY = 0.0, maxY = 0.0;
    bool first = true;
    for (double y : ys) {
        for (double x : xs) {
            const double px = m.a * x + m.c * y + m.tx;
            const double py = m.b * x + m.d * y + m.ty;
            if (first) {
                minX = maxX = px;
                minY = maxY = py;
                first = false;
            } else {
                minX = std::min(minX, px);
                maxX = std::max(maxX, px);
                minY = std::min(minY, py);
                maxY = std::max(maxY, py);
            }
        }
    }
    // Bornes très larges : on rogne en double avant la conversion (la toile est au plus 65 535 px).
    constexpr double kLim = 1.0e7;
    return CanvasRect{
        static_cast<int>(std::floor(std::clamp(minX, -kLim, kLim))),
        static_cast<int>(std::floor(std::clamp(minY, -kLim, kLim))),
        static_cast<int>(std::ceil(std::clamp(maxX, -kLim, kLim))),
        static_cast<int>(std::ceil(std::clamp(maxY, -kLim, kLim))),
    };
}

TransformRenderer::TransformRenderer(const Affine& m, const CanvasRect& srcBox, LiftedSource& src)
    : m_(m), srcBox_(srcBox), src_(src) {
    valid_ = isUsableAffine(m_) && invertAffine(m_, inv_) && !srcBox_.empty();
    level_ = valid_ ? transformMipLevel(m_) : 0;
}

void TransformRenderer::render(const CanvasRect& dst, std::uint8_t* out) {
    const std::size_t bytes = static_cast<std::size_t>(std::max(0, dst.x1 - dst.x0)) *
                              static_cast<std::size_t>(std::max(0, dst.y1 - dst.y0)) * 4u;
    std::memset(out, 0, bytes);
    if (!valid_ || dst.empty()) {
        return;
    }
    renderBlock(dst, dst, out);
}

void TransformRenderer::renderBlock(const CanvasRect& dst, const CanvasRect& blk, std::uint8_t* out) {
    const long cell = 1L << level_;

    // Image réciproque des quatre coins du bloc : encadre les positions sources de tous ses centres de pixel.
    double minX = 0.0, maxX = 0.0, minY = 0.0, maxY = 0.0;
    bool first = true;
    for (int cy = 0; cy < 2; ++cy) {
        for (int cx = 0; cx < 2; ++cx) {
            const double px = static_cast<double>(cx == 0 ? blk.x0 : blk.x1);
            const double py = static_cast<double>(cy == 0 ? blk.y0 : blk.y1);
            const double sx = inv_.a * px + inv_.c * py + inv_.tx;
            const double sy = inv_.b * px + inv_.d * py + inv_.ty;
            if (first) {
                minX = maxX = sx;
                minY = maxY = sy;
                first = false;
            } else {
                minX = std::min(minX, sx);
                maxX = std::max(maxX, sx);
                minY = std::min(minY, sy);
                maxY = std::max(maxY, sy);
            }
        }
    }
    constexpr double kLim = 1.0e7;
    minX = std::clamp(minX, -kLim, kLim);
    maxX = std::clamp(maxX, -kLim, kLim);
    minY = std::clamp(minY, -kLim, kLim);
    maxY = std::clamp(maxY, -kLim, kLim);

    // Fenêtre en texels du niveau L (cellules de `cell` px alignées sur la grille absolue), rognée à la boîte source.
    long wx0 = static_cast<long>(std::floor(minX / static_cast<double>(cell))) - 1;
    long wx1 = static_cast<long>(std::ceil(maxX / static_cast<double>(cell))) + 1;
    long wy0 = static_cast<long>(std::floor(minY / static_cast<double>(cell))) - 1;
    long wy1 = static_cast<long>(std::ceil(maxY / static_cast<double>(cell))) + 1;
    wx0 = std::max(wx0, floorDiv(srcBox_.x0, cell));
    wy0 = std::max(wy0, floorDiv(srcBox_.y0, cell));
    wx1 = std::min(wx1, ceilDiv(srcBox_.x1, cell));
    wy1 = std::min(wy1, ceilDiv(srcBox_.y1, cell));
    if (wx1 <= wx0 || wy1 <= wy0) {
        return;   // rien de source : le bloc reste transparent
    }

    const long winPixels = (wx1 - wx0) * (wy1 - wy0) * cell * cell;
    const int bw = blk.x1 - blk.x0;
    const int bh = blk.y1 - blk.y0;
    if (winPixels > kTransformMaxWindowPixels && (bw > 1 || bh > 1)) {
        // Fenêtre trop grande (forte réduction) : on découpe le bloc de destination.
        if (bw >= bh) {
            const int mid = blk.x0 + bw / 2;
            renderBlock(dst, CanvasRect{blk.x0, blk.y0, mid, blk.y1}, out);
            renderBlock(dst, CanvasRect{mid, blk.y0, blk.x1, blk.y1}, out);
        } else {
            const int mid = blk.y0 + bh / 2;
            renderBlock(dst, CanvasRect{blk.x0, blk.y0, blk.x1, mid}, out);
            renderBlock(dst, CanvasRect{blk.x0, mid, blk.x1, blk.y1}, out);
        }
        return;
    }

    const int ww = static_cast<int>(wx1 - wx0);   // en texels du niveau L
    const int wh = static_cast<int>(wy1 - wy0);
    const int w0 = ww * static_cast<int>(cell);   // en pixels (niveau 0)
    const int h0 = wh * static_cast<int>(cell);
    const std::size_t level0Bytes = static_cast<std::size_t>(w0) * static_cast<std::size_t>(h0) * 4u;
    if (win_.size() < level0Bytes) {
        win_.resize(level0Bytes);
    }
    if (mip_.size() < level0Bytes / 4u + 4u) {
        mip_.resize(level0Bytes / 4u + 4u);
    }
    src_.readRegion(static_cast<int>(wx0 * cell), static_cast<int>(wy0 * cell), w0, h0, win_.data());

    // Pyramide : niveau 0 dans win_, puis chaque niveau écrase le précédent en passant par mip_.
    const std::uint8_t* level = win_.data();
    int lw = w0;
    int lh = h0;
    std::vector<std::uint8_t>* bufs[2] = {&mip_, nullptr};
    std::vector<std::uint8_t> extra;
    if (level_ > 1) {
        extra.resize(level0Bytes / 16u + 4u);
        bufs[1] = &extra;
    }
    for (int l = 0; l < level_; ++l) {
        std::vector<std::uint8_t>* target = bufs[l & 1];
        downsample2x(level, lw, lh, target->data());
        level = target->data();
        lw /= 2;
        lh /= 2;
    }

    const double invCell = 1.0 / static_cast<double>(cell);
    for (int y = blk.y0; y < blk.y1; ++y) {
        std::uint8_t* orow = out + (static_cast<std::size_t>(y - dst.y0) * static_cast<std::size_t>(dst.x1 - dst.x0) +
                                    static_cast<std::size_t>(blk.x0 - dst.x0)) * 4u;
        const double py = static_cast<double>(y) + 0.5;
        for (int x = blk.x0; x < blk.x1; ++x, orow += 4) {
            const double px = static_cast<double>(x) + 0.5;
            const double sx = inv_.a * px + inv_.c * py + inv_.tx;
            const double sy = inv_.b * px + inv_.d * py + inv_.ty;
            const double u = sx * invCell - 0.5 - static_cast<double>(wx0);
            const double v = sy * invCell - 0.5 - static_cast<double>(wy0);
            const double fu = std::floor(u);
            const double fv = std::floor(v);
            const long i0 = static_cast<long>(fu);
            const long j0 = static_cast<long>(fv);
            const float fx = static_cast<float>(u - fu);
            const float fy = static_cast<float>(v - fv);
            const float w00 = (1.0f - fx) * (1.0f - fy);
            const float w10 = fx * (1.0f - fy);
            const float w01 = (1.0f - fx) * fy;
            const float w11 = fx * fy;
            float acc[4] = {0.0f, 0.0f, 0.0f, 0.0f};
            const long idx[4][2] = {{i0, j0}, {i0 + 1, j0}, {i0, j0 + 1}, {i0 + 1, j0 + 1}};
            const float wgt[4] = {w00, w10, w01, w11};
            for (int k = 0; k < 4; ++k) {
                const long ii = idx[k][0];
                const long jj = idx[k][1];
                if (wgt[k] <= 0.0f || ii < 0 || jj < 0 || ii >= lw || jj >= lh) {
                    continue;
                }
                const std::uint8_t* p = level + (static_cast<std::size_t>(jj) * static_cast<std::size_t>(lw) +
                                                  static_cast<std::size_t>(ii)) * 4u;
                for (int c = 0; c < 4; ++c) {
                    acc[c] += wgt[k] * static_cast<float>(p[c]);
                }
            }
            for (int c = 0; c < 4; ++c) {
                const float val = acc[c] + 0.5f;
                orow[c] = static_cast<std::uint8_t>(val >= 255.0f ? 255 : (val <= 0.0f ? 0 : static_cast<int>(val)));
            }
        }
    }
}

} // namespace esquisse
