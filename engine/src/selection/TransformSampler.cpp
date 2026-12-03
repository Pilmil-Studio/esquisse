#include "selection/TransformSampler.hpp"
#include "tiles/TileConstants.hpp"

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

CanvasRect meshBounds(const MeshGrid3x3& mesh) noexcept {
    float minX = mesh.x[0], maxX = mesh.x[0];
    float minY = mesh.y[0], maxY = mesh.y[0];
    for (int i = 1; i < 9; ++i) {
        if (!std::isfinite(mesh.x[i]) || !std::isfinite(mesh.y[i])) {
            return CanvasRect{};
        }
        minX = std::min(minX, mesh.x[i]);
        maxX = std::max(maxX, mesh.x[i]);
        minY = std::min(minY, mesh.y[i]);
        maxY = std::max(maxY, mesh.y[i]);
    }
    return CanvasRect{
        static_cast<int>(std::floor(minX)),
        static_cast<int>(std::floor(minY)),
        static_cast<int>(std::ceil(maxX)),
        static_cast<int>(std::ceil(maxY)),
    };
}

MeshRenderer::MeshRenderer(const MeshGrid3x3& mesh, const CanvasRect& srcBox, LiftedSource& src)
    : mesh_(mesh), srcBox_(srcBox), src_(src) {
    if (srcBox_.empty()) {
        valid_ = false;
        return;
    }
    for (int i = 0; i < 9; ++i) {
        if (!std::isfinite(mesh_.x[i]) || !std::isfinite(mesh_.y[i])) {
            valid_ = false;
            return;
        }
    }
    valid_ = true;
}

namespace {

// Inversion bilinéaire P(u, v) = (x, y) sur un quadrilatère (p00, p10, p01, p11) par Newton-Raphson.
bool invertQuadBilinear(double px, double py,
                        double x00, double y00, double x10, double y10,
                        double x01, double y01, double x11, double y11,
                        double& outU, double& outV) noexcept {
    double u = 0.5;
    double v = 0.5;
    for (int iter = 0; iter < 6; ++iter) {
        const double omU = 1.0 - u;
        const double omV = 1.0 - v;
        const double fx = omU * omV * x00 + u * omV * x10 + omU * v * x01 + u * v * x11 - px;
        const double fy = omU * omV * y00 + u * omV * y10 + omU * v * y01 + u * v * y11 - py;
        if (std::abs(fx) < 1e-4 && std::abs(fy) < 1e-4) {
            break;
        }
        const double j11 = omV * (x10 - x00) + v * (x11 - x01);
        const double j12 = omU * (x01 - x00) + u * (x11 - x10);
        const double j21 = omV * (y10 - y00) + v * (y11 - y01);
        const double j22 = omU * (y01 - y00) + u * (y11 - y10);
        const double det = j11 * j22 - j12 * j21;
        if (std::abs(det) < 1e-9) {
            return false;
        }
        const double du = (fx * j22 - fy * j12) / det;
        const double dv = (j11 * fy - j21 * fx) / det;
        u -= du;
        v -= dv;
        if (u < -0.5 || u > 1.5 || v < -0.5 || v > 1.5) {
            return false;
        }
    }
    if (u < -1e-3 || u > 1.0 + 1e-3 || v < -1e-3 || v > 1.0 + 1e-3) {
        return false;
    }
    outU = std::clamp(u, 0.0, 1.0);
    outV = std::clamp(v, 0.0, 1.0);
    return true;
}

} // namespace

const std::uint8_t* MeshRenderer::sourcePixel(int x, int y) {
    constexpr int side = static_cast<int>(kTileWidth);
    const int tileX = x / side;
    const int tileY = y / side;
    auto* oldest = &sourceTiles_.front();
    for (auto& tile : sourceTiles_) {
        if (tile.x == tileX && tile.y == tileY) {
            tile.lastUse = ++useCount_;
            return tile.pixels.data() + ((y % side) * side + x % side) * 4;
        }
        if (tile.lastUse < oldest->lastUse) oldest = &tile;
    }
    oldest->pixels.resize(side * side * 4);
    src_.readRegion(tileX * side, tileY * side, side, side, oldest->pixels.data());
    oldest->x = tileX;
    oldest->y = tileY;
    oldest->lastUse = ++useCount_;
    return oldest->pixels.data() + ((y % side) * side + x % side) * 4;
}

void MeshRenderer::render(const CanvasRect& dst, std::uint8_t* out) {
    if (!valid_ || dst.empty() || out == nullptr) {
        return;
    }
    const int dw = dst.x1 - dst.x0;
    const int dh = dst.y1 - dst.y0;
    std::memset(out, 0, static_cast<std::size_t>(dw) * static_cast<std::size_t>(dh) * 4u);

    const double srcW = static_cast<double>(srcBox_.x1 - srcBox_.x0);
    const double srcH = static_cast<double>(srcBox_.y1 - srcBox_.y0);

    // 4 quadrilatères (2×2) de la grille 3×3
    for (int qy = 0; qy < 2; ++qy) {
        for (int qx = 0; qx < 2; ++qx) {
            const int i00 = qy * 3 + qx;
            const int i10 = qy * 3 + (qx + 1);
            const int i01 = (qy + 1) * 3 + qx;
            const int i11 = (qy + 1) * 3 + (qx + 1);

            const double qMinX = std::min({mesh_.x[i00], mesh_.x[i10], mesh_.x[i01], mesh_.x[i11]});
            const double qMaxX = std::max({mesh_.x[i00], mesh_.x[i10], mesh_.x[i01], mesh_.x[i11]});
            const double qMinY = std::min({mesh_.y[i00], mesh_.y[i10], mesh_.y[i01], mesh_.y[i11]});
            const double qMaxY = std::max({mesh_.y[i00], mesh_.y[i10], mesh_.y[i01], mesh_.y[i11]});

            const int rx0 = std::max(dst.x0, static_cast<int>(std::floor(qMinX)));
            const int ry0 = std::max(dst.y0, static_cast<int>(std::floor(qMinY)));
            const int rx1 = std::min(dst.x1, static_cast<int>(std::ceil(qMaxX)));
            const int ry1 = std::min(dst.y1, static_cast<int>(std::ceil(qMaxY)));
            if (rx0 >= rx1 || ry0 >= ry1) {
                continue;
            }

            // Lire le quadrant source correspondant (+ 1 px marge bilinéaire)
            const int sx0 = std::max(srcBox_.x0, srcBox_.x0 + static_cast<int>(std::floor(qx * 0.5 * srcW)) - 1);
            const int sy0 = std::max(srcBox_.y0, srcBox_.y0 + static_cast<int>(std::floor(qy * 0.5 * srcH)) - 1);
            const int sx1 = std::min(srcBox_.x1, srcBox_.x0 + static_cast<int>(std::ceil((qx + 1) * 0.5 * srcW)) + 1);
            const int sy1 = std::min(srcBox_.y1, srcBox_.y0 + static_cast<int>(std::ceil((qy + 1) * 0.5 * srcH)) + 1);
            for (int dy = ry0; dy < ry1; ++dy) {
                for (int dx = rx0; dx < rx1; ++dx) {
                    double u = 0.0, v = 0.0;
                    if (!invertQuadBilinear(dx + 0.5, dy + 0.5,
                                            mesh_.x[i00], mesh_.y[i00], mesh_.x[i10], mesh_.y[i10],
                                            mesh_.x[i01], mesh_.y[i01], mesh_.x[i11], mesh_.y[i11],
                                            u, v)) {
                        continue;
                    }
                    const double gx = srcBox_.x0 + (qx * 0.5 + u * 0.5) * srcW - 0.5 - sx0;
                    const double gy = srcBox_.y0 + (qy * 0.5 + v * 0.5) * srcH - 0.5 - sy0;
                    const double fx0 = std::floor(gx);
                    const double fy0 = std::floor(gy);
                    const int ix0 = static_cast<int>(fx0);
                    const int iy0 = static_cast<int>(fy0);
                    const float wx = static_cast<float>(gx - fx0);
                    const float wy = static_cast<float>(gy - fy0);
                    const float wgt[4] = {(1.f - wx) * (1.f - wy), wx * (1.f - wy), (1.f - wx) * wy, wx * wy};
                    const int idx[4][2] = {{ix0, iy0}, {ix0 + 1, iy0}, {ix0, iy0 + 1}, {ix0 + 1, iy0 + 1}};
                    float acc[4] = {0.f, 0.f, 0.f, 0.f};
                    for (int k = 0; k < 4; ++k) {
                        const int ii = idx[k][0], jj = idx[k][1];
                        if (wgt[k] <= 0.f || ii < 0 || jj < 0 || sx0 + ii >= sx1 || sy0 + jj >= sy1) continue;
                        const std::uint8_t* p = sourcePixel(sx0 + ii, sy0 + jj);
                        for (int c = 0; c < 4; ++c) acc[c] += wgt[k] * static_cast<float>(p[c]);
                    }
                    std::uint8_t* dstPx = out + (static_cast<std::size_t>(dy - dst.y0) * dw + (dx - dst.x0)) * 4u;
                    for (int c = 0; c < 4; ++c) {
                        const float val = acc[c] + 0.5f;
                        dstPx[c] = static_cast<std::uint8_t>(val >= 255.f ? 255 : (val <= 0.f ? 0 : static_cast<int>(val)));
                    }
                }
            }
        }
    }
}

} // namespace esquisse
