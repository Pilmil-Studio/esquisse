#include "render_cpu/CpuRenderBackend.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>

#include "render_cpu/PixelMath.hpp"
#include "tiles/TileConstants.hpp"

namespace esquisse {

namespace {

constexpr int kTileSize = static_cast<int>(kTileWidth);
static_assert(kTileWidth == kTileHeight, "Les tuiles doivent être carrées");

// Couleur papier unie #F7F4EE (RGBA8 prémultiplié).
constexpr std::uint8_t kPaperR = 0xF7u;
constexpr std::uint8_t kPaperG = 0xF4u;
constexpr std::uint8_t kPaperB = 0xEEu;
constexpr std::uint8_t kPaperA = 0xFFu;

bool invertMat3(const double m[9], double inv[9]) noexcept {
    const double c00 = m[4] * m[8] - m[5] * m[7];
    const double c01 = m[5] * m[6] - m[3] * m[8];
    const double c02 = m[3] * m[7] - m[4] * m[6];
    const double det = m[0] * c00 + m[1] * c01 + m[2] * c02;
    if (std::abs(det) < 1e-12) {
        return false;
    }
    const double invDet = 1.0 / det;
    inv[0] = c00 * invDet;
    inv[1] = (m[2] * m[7] - m[1] * m[8]) * invDet;
    inv[2] = (m[1] * m[5] - m[2] * m[4]) * invDet;
    inv[3] = c01 * invDet;
    inv[4] = (m[0] * m[8] - m[2] * m[6]) * invDet;
    inv[5] = (m[2] * m[3] - m[0] * m[5]) * invDet;
    inv[6] = c02 * invDet;
    inv[7] = (m[1] * m[6] - m[0] * m[7]) * invDet;
    inv[8] = (m[0] * m[4] - m[1] * m[3]) * invDet;
    return true;
}

void transformPoint(const double m[9], double x, double y, double& ox, double& oy) noexcept {
    const double w = m[6] * x + m[7] * y + m[8];
    if (std::abs(w) < 1e-12) {
        ox = 0.0;
        oy = 0.0;
        return;
    }
    ox = (m[0] * x + m[1] * y + m[2]) / w;
    oy = (m[3] * x + m[4] * y + m[5]) / w;
}

void computeScreenBounds(const double view[9], double x0, double y0, double x1, double y1,
                         int screenW, int screenH, int& sx0, int& sy0, int& sx1, int& sy1) noexcept {
    const double xs[2] = {x0, x1};
    const double ys[2] = {y0, y1};
    double minX = 0.0;
    double maxX = 0.0;
    double minY = 0.0;
    double maxY = 0.0;
    for (int iy = 0; iy < 2; ++iy) {
        for (int ix = 0; ix < 2; ++ix) {
            double px = 0.0;
            double py = 0.0;
            transformPoint(view, xs[ix], ys[iy], px, py);
            if (ix == 0 && iy == 0) {
                minX = maxX = px;
                minY = maxY = py;
            } else {
                minX = std::min(minX, px);
                maxX = std::max(maxX, px);
                minY = std::min(minY, py);
                maxY = std::max(maxY, py);
            }
        }
    }
    sx0 = std::max(0, static_cast<int>(std::floor(minX)));
    sy0 = std::max(0, static_cast<int>(std::floor(minY)));
    sx1 = std::min(screenW, static_cast<int>(std::ceil(maxX)));
    sy1 = std::min(screenH, static_cast<int>(std::ceil(maxY)));
}

void unpackStyleColor(std::uint32_t rgba, std::uint8_t& r, std::uint8_t& g, std::uint8_t& b) noexcept {
    // 0xAARRGGBB avec A ignoré par contrat.
    r = static_cast<std::uint8_t>((rgba >> 16) & 0xFFu);
    g = static_cast<std::uint8_t>((rgba >> 8) & 0xFFu);
    b = static_cast<std::uint8_t>(rgba & 0xFFu);
}

} // namespace

bool CpuRenderBackend::init(int canvasW, int canvasH) {
    if (canvasW <= 0 || canvasH <= 0) {
        release();
        return false;
    }

    canvasW_ = canvasW;
    canvasH_ = canvasH;

    const std::size_t pixelCount = static_cast<std::size_t>(canvasW_) * static_cast<std::size_t>(canvasH_);
    const std::size_t rgbaBytes = pixelCount * kTileChannels;
    below_.assign(rgbaBytes, 0);
    active_.assign(rgbaBytes, 0);
    above_.assign(rgbaBytes, 0);
    wet_.assign(pixelCount, 0);

    if (!customScreenSize_ || screenW_ <= 0 || screenH_ <= 0) {
        screenW_ = canvasW_;
        screenH_ = canvasH_;
        screen_.assign(static_cast<std::size_t>(screenW_) * static_cast<std::size_t>(screenH_) * kTileChannels, 0);
    }

    pendingReadbacks_.clear();
    style_ = StrokeStyle{};
    ready_ = true;
    return true;
}

void CpuRenderBackend::release() {
    ready_ = false;
    canvasW_ = 0;
    canvasH_ = 0;
    screenW_ = 0;
    screenH_ = 0;
    customScreenSize_ = false;
    below_.clear();
    below_.shrink_to_fit();
    active_.clear();
    active_.shrink_to_fit();
    above_.clear();
    above_.shrink_to_fit();
    wet_.clear();
    wet_.shrink_to_fit();
    screen_.clear();
    screen_.shrink_to_fit();
    pendingReadbacks_.clear();
    style_ = StrokeStyle{};
}

bool CpuRenderBackend::ready() const {
    return ready_;
}

void CpuRenderBackend::setScreenSize(int w, int h) {
    if (w <= 0 || h <= 0) {
        return;
    }
    screenW_ = w;
    screenH_ = h;
    customScreenSize_ = true;
    screen_.assign(static_cast<std::size_t>(screenW_) * static_cast<std::size_t>(screenH_) * kTileChannels, 0);
}

void CpuRenderBackend::setReadbackLatency(int n) {
    readbackLatency_ = std::max(0, n);
}

CanvasRect CpuRenderBackend::clipToCanvas(const CanvasRect& r) const noexcept {
    return CanvasRect{
        std::max(0, r.x0),
        std::max(0, r.y0),
        std::min(canvasW_, r.x1),
        std::min(canvasH_, r.y1),
    };
}

std::vector<std::uint8_t>& CpuRenderBackend::compositeBuffer(Composite which) noexcept {
    return (which == Composite::Below) ? below_ : above_;
}

void CpuRenderBackend::uploadActiveTile(int tx, int ty, const std::uint8_t* pixels) {
    if (!ready_) {
        return;
    }
    const int baseX = tx * kTileSize;
    const int baseY = ty * kTileSize;
    const CanvasRect clipped = clipToCanvas(CanvasRect{baseX, baseY, baseX + kTileSize, baseY + kTileSize});
    if (clipped.empty()) {
        return;
    }

    const int copyW = clipped.x1 - clipped.x0;
    const std::size_t rowBytes = static_cast<std::size_t>(copyW) * kTileChannels;
    for (int y = clipped.y0; y < clipped.y1; ++y) {
        const std::size_t dstOffset =
            (static_cast<std::size_t>(y) * static_cast<std::size_t>(canvasW_) +
             static_cast<std::size_t>(clipped.x0)) *
            kTileChannels;
        if (pixels == nullptr) {
            std::memset(active_.data() + dstOffset, 0, rowBytes);
        } else {
            const int localY = y - baseY;
            const int localX = clipped.x0 - baseX;
            const std::size_t srcOffset =
                (static_cast<std::size_t>(localY) * static_cast<std::size_t>(kTileSize) +
                 static_cast<std::size_t>(localX)) *
                kTileChannels;
            std::memcpy(active_.data() + dstOffset, pixels + srcOffset, rowBytes);
        }
    }
}

void CpuRenderBackend::beginStroke(const StrokeStyle& style) {
    style_ = style;
    if (ready_) {
        std::fill(wet_.begin(), wet_.end(), 0);
    }
}

void CpuRenderBackend::stampWet(const Dab* dabs, int n) {
    if (!ready_ || dabs == nullptr || n <= 0) {
        return;
    }
    // grainStrength est volontairement ignoré dans le rendu CPU de référence.
    for (int i = 0; i < n; ++i) {
        const Dab& dab = dabs[i];
        if (dab.radius <= 0.0f || dab.flow <= 0.0f) {
            continue;
        }
        const float clampedFlow = std::clamp(dab.flow, 0.0f, 1.0f);
        const int x0 = std::max(0, static_cast<int>(std::floor(dab.x - dab.radius)));
        const int y0 = std::max(0, static_cast<int>(std::floor(dab.y - dab.radius)));
        const int x1 = std::min(canvasW_, static_cast<int>(std::ceil(dab.x + dab.radius)));
        const int y1 = std::min(canvasH_, static_cast<int>(std::ceil(dab.y + dab.radius)));
        if (x0 >= x1 || y0 >= y1) {
            continue;
        }

        for (int y = y0; y < y1; ++y) {
            const float dy = static_cast<float>(y) + 0.5f - dab.y;
            const std::size_t rowOffset = static_cast<std::size_t>(y) * static_cast<std::size_t>(canvasW_);
            for (int x = x0; x < x1; ++x) {
                const float dx = static_cast<float>(x) + 0.5f - dab.x;
                const float dist = std::sqrt(dx * dx + dy * dy);
                const float cov = pixel_math::dabCoverage(dist, dab.radius, style_.hardness);
                if (cov <= 0.0f) {
                    continue;
                }
                const std::uint16_t cFlow = pixel_math::floatToU16(cov * clampedFlow);
                if (cFlow == 0) {
                    continue;
                }
                std::uint16_t& w = wet_[rowOffset + static_cast<std::size_t>(x)];
                const std::uint16_t invW = static_cast<std::uint16_t>(65535u - w);
                const std::uint16_t delta = pixel_math::mul65535(invW, cFlow);
                w = static_cast<std::uint16_t>(std::min<std::uint32_t>(65535u, static_cast<std::uint32_t>(w) + delta));
            }
        }
    }
}

void CpuRenderBackend::clearWet(const CanvasRect& r) {
    if (!ready_) {
        return;
    }
    const CanvasRect clipped = clipToCanvas(r);
    if (clipped.empty()) {
        return;
    }
    const std::size_t count = static_cast<std::size_t>(clipped.x1 - clipped.x0);
    for (int y = clipped.y0; y < clipped.y1; ++y) {
        const std::size_t offset =
            static_cast<std::size_t>(y) * static_cast<std::size_t>(canvasW_) +
            static_cast<std::size_t>(clipped.x0);
        std::fill_n(wet_.data() + offset, count, static_cast<std::uint16_t>(0));
    }
}

void CpuRenderBackend::applyWetToPixel(std::uint8_t* rgba, std::uint8_t wetValue) const noexcept {
    if (wetValue == 0) {
        return;
    }
    const std::uint8_t opByte = pixel_math::floatToByte(style_.opacity);
    const std::uint8_t a = pixel_math::mul255(wetValue, opByte);
    if (a == 0) {
        return;
    }
    if (style_.erase) {
        pixel_math::blendErase(rgba, a);
        return;
    }
    std::uint8_t sr = 0;
    std::uint8_t sg = 0;
    std::uint8_t sb = 0;
    unpackStyleColor(style_.rgba, sr, sg, sb);
    sr = pixel_math::mul255(sr, a);
    sg = pixel_math::mul255(sg, a);
    sb = pixel_math::mul255(sb, a);
    pixel_math::blendSourceOver(rgba, sr, sg, sb, a);
}

void CpuRenderBackend::commitWet(const CanvasRect& r) {
    if (!ready_) {
        return;
    }
    const CanvasRect clipped = clipToCanvas(r);
    if (clipped.empty()) {
        return;
    }
    for (int y = clipped.y0; y < clipped.y1; ++y) {
        const std::size_t rowIdx = static_cast<std::size_t>(y) * static_cast<std::size_t>(canvasW_);
        for (int x = clipped.x0; x < clipped.x1; ++x) {
            const std::size_t pixelIdx = rowIdx + static_cast<std::size_t>(x);
            std::uint16_t& w = wet_[pixelIdx];
            if (w != 0) {
                applyWetToPixel(active_.data() + pixelIdx * kTileChannels, pixel_math::wetToByte(w));
                w = 0;
            }
        }
    }
}

ReadbackTicket CpuRenderBackend::requestReadback(int tx, int ty) {
    if (!ready_) {
        return 0;
    }
    PendingReadback entry;
    entry.pixels.assign(kTileBytes, 0);
    entry.remainingPolls = readbackLatency_;

    const int baseX = tx * kTileSize;
    const int baseY = ty * kTileSize;
    const CanvasRect clipped = clipToCanvas(CanvasRect{baseX, baseY, baseX + kTileSize, baseY + kTileSize});
    if (!clipped.empty()) {
        const int copyW = clipped.x1 - clipped.x0;
        const std::size_t rowBytes = static_cast<std::size_t>(copyW) * kTileChannels;
        for (int y = clipped.y0; y < clipped.y1; ++y) {
            const std::size_t srcOffset =
                (static_cast<std::size_t>(y) * static_cast<std::size_t>(canvasW_) +
                 static_cast<std::size_t>(clipped.x0)) *
                kTileChannels;
            const int localY = y - baseY;
            const int localX = clipped.x0 - baseX;
            const std::size_t dstOffset =
                (static_cast<std::size_t>(localY) * static_cast<std::size_t>(kTileSize) +
                 static_cast<std::size_t>(localX)) *
                kTileChannels;
            std::memcpy(entry.pixels.data() + dstOffset, active_.data() + srcOffset, rowBytes);
        }
    }

    const ReadbackTicket ticket = nextTicket_++;
    pendingReadbacks_.emplace(ticket, std::move(entry));
    return ticket;
}

bool CpuRenderBackend::pollReadback(ReadbackTicket t, std::uint8_t* out) {
    if (out == nullptr) {
        return false;
    }
    auto it = pendingReadbacks_.find(t);
    if (it == pendingReadbacks_.end()) {
        return false;
    }
    if (it->second.remainingPolls > 0) {
        --it->second.remainingPolls;
        return false;
    }
    std::memcpy(out, it->second.pixels.data(), kTileBytes);
    pendingReadbacks_.erase(it);
    return true;
}

void CpuRenderBackend::flushReadbacks() {
    for (auto& [ticket, entry] : pendingReadbacks_) {
        (void)ticket;
        entry.remainingPolls = 0;
    }
}

void CpuRenderBackend::beginComposite(Composite which) {
    if (!ready_) {
        return;
    }
    auto& buf = compositeBuffer(which);
    std::fill(buf.begin(), buf.end(), 0);
}

void CpuRenderBackend::compositeTile(Composite which, int tx, int ty, const std::uint8_t* pixels,
                                     float opacity, BlendMode mode) {
    if (!ready_ || pixels == nullptr) {
        return;
    }
    const std::uint8_t opByte = pixel_math::floatToByte(opacity);
    if (opByte == 0) {
        return;
    }

    const int baseX = tx * kTileSize;
    const int baseY = ty * kTileSize;
    const CanvasRect clipped = clipToCanvas(CanvasRect{baseX, baseY, baseX + kTileSize, baseY + kTileSize});
    if (clipped.empty()) {
        return;
    }

    auto& dstBuf = compositeBuffer(which);
    for (int y = clipped.y0; y < clipped.y1; ++y) {
        const int localY = y - baseY;
        const std::size_t dstRow = static_cast<std::size_t>(y) * static_cast<std::size_t>(canvasW_);
        const std::size_t srcRow = static_cast<std::size_t>(localY) * static_cast<std::size_t>(kTileSize);
        for (int x = clipped.x0; x < clipped.x1; ++x) {
            const int localX = x - baseX;
            const std::size_t srcIdx = (srcRow + static_cast<std::size_t>(localX)) * kTileChannels;
            std::uint8_t sr = pixels[srcIdx + 0];
            std::uint8_t sg = pixels[srcIdx + 1];
            std::uint8_t sb = pixels[srcIdx + 2];
            std::uint8_t sa = pixels[srcIdx + 3];
            if (opByte < 255u) {
                sr = pixel_math::mul255(sr, opByte);
                sg = pixel_math::mul255(sg, opByte);
                sb = pixel_math::mul255(sb, opByte);
                sa = pixel_math::mul255(sa, opByte);
            }
            if (sr == 0 && sg == 0 && sb == 0 && sa == 0) {
                continue;
            }
            std::uint8_t* dst = dstBuf.data() + (dstRow + static_cast<std::size_t>(x)) * kTileChannels;
            if (mode == BlendMode::Multiply) {
                pixel_math::blendMultiply(dst, sr, sg, sb, sa);
            } else {
                pixel_math::blendSourceOver(dst, sr, sg, sb, sa);
            }
        }
    }
}

void CpuRenderBackend::endComposite(Composite which) {
    (void)which;
}

void CpuRenderBackend::drawScreenOnlyDab(const Dab& dab, const double invView[9], const double view[9],
                                         int sx0, int sy0, int sx1, int sy1) {
    if (dab.radius <= 0.0f || dab.flow <= 0.0f) {
        return;
    }
    int dabSx0 = 0;
    int dabSy0 = 0;
    int dabSx1 = 0;
    int dabSy1 = 0;
    computeScreenBounds(view,
                        static_cast<double>(dab.x - dab.radius),
                        static_cast<double>(dab.y - dab.radius),
                        static_cast<double>(dab.x + dab.radius),
                        static_cast<double>(dab.y + dab.radius),
                        screenW_, screenH_, dabSx0, dabSy0, dabSx1, dabSy1);
    const int bx0 = std::max(sx0, dabSx0);
    const int by0 = std::max(sy0, dabSy0);
    const int bx1 = std::min(sx1, dabSx1);
    const int by1 = std::min(sy1, dabSy1);
    if (bx0 >= bx1 || by0 >= by1) {
        return;
    }

    const float clampedFlow = std::clamp(dab.flow, 0.0f, 1.0f);
    const std::uint8_t opByte = pixel_math::floatToByte(style_.opacity);
    if (opByte == 0) {
        return;
    }

    std::uint8_t colR = kPaperR;
    std::uint8_t colG = kPaperG;
    std::uint8_t colB = kPaperB;
    if (!style_.erase) {
        unpackStyleColor(style_.rgba, colR, colG, colB);
    }

    for (int sy = by0; sy < by1; ++sy) {
        const double syCenter = static_cast<double>(sy) + 0.5;
        const std::size_t rowIdx = static_cast<std::size_t>(sy) * static_cast<std::size_t>(screenW_);
        for (int sx = bx0; sx < bx1; ++sx) {
            const double sxCenter = static_cast<double>(sx) + 0.5;
            double cx = 0.0;
            double cy = 0.0;
            transformPoint(invView, sxCenter, syCenter, cx, cy);
            const float dx = static_cast<float>(cx) - dab.x;
            const float dy = static_cast<float>(cy) - dab.y;
            const float dist = std::sqrt(dx * dx + dy * dy);
            const float cov = pixel_math::dabCoverage(dist, dab.radius, style_.hardness);
            if (cov <= 0.0f) {
                continue;
            }
            const std::uint8_t cFlow = pixel_math::floatToByte(cov * clampedFlow);
            const std::uint8_t a = pixel_math::mul255(cFlow, opByte);
            if (a == 0) {
                continue;
            }
            const std::uint8_t sr = pixel_math::mul255(colR, a);
            const std::uint8_t sg = pixel_math::mul255(colG, a);
            const std::uint8_t sb = pixel_math::mul255(colB, a);
            std::uint8_t* dst = screen_.data() + (rowIdx + static_cast<std::size_t>(sx)) * kTileChannels;
            pixel_math::blendSourceOver(dst, sr, sg, sb, a);
        }
    }
}

void CpuRenderBackend::present(const float view[9], const CanvasRect& dirty,
                               const Dab* screenOnlyDabs, int nScreenOnly) {
    if (!ready_ || screenW_ <= 0 || screenH_ <= 0) {
        return;
    }

    double viewMat[9] = {1.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 1.0};
    if (view != nullptr) {
        for (int i = 0; i < 9; ++i) {
            viewMat[i] = static_cast<double>(view[i]);
        }
    }
    double invView[9]{};
    if (!invertMat3(viewMat, invView)) {
        return;
    }

    int sx0 = 0;
    int sy0 = 0;
    int sx1 = screenW_;
    int sy1 = screenH_;
    if (!dirty.empty()) {
        computeScreenBounds(viewMat,
                            static_cast<double>(dirty.x0),
                            static_cast<double>(dirty.y0),
                            static_cast<double>(dirty.x1),
                            static_cast<double>(dirty.y1),
                            screenW_, screenH_, sx0, sy0, sx1, sy1);
    }
    if (sx0 >= sx1 || sy0 >= sy1) {
        return;
    }

    for (int sy = sy0; sy < sy1; ++sy) {
        const double syCenter = static_cast<double>(sy) + 0.5;
        const std::size_t dstRow = static_cast<std::size_t>(sy) * static_cast<std::size_t>(screenW_);
        for (int sx = sx0; sx < sx1; ++sx) {
            const double sxCenter = static_cast<double>(sx) + 0.5;
            double cx = 0.0;
            double cy = 0.0;
            transformPoint(invView, sxCenter, syCenter, cx, cy);
            const int ix = static_cast<int>(std::floor(cx));
            const int iy = static_cast<int>(std::floor(cy));

            std::uint8_t pixel[4] = {kPaperR, kPaperG, kPaperB, kPaperA};
            if (ix >= 0 && ix < canvasW_ && iy >= 0 && iy < canvasH_) {
                const std::size_t canvasIdx =
                    static_cast<std::size_t>(iy) * static_cast<std::size_t>(canvasW_) +
                    static_cast<std::size_t>(ix);
                const std::size_t rgbaIdx = canvasIdx * kTileChannels;

                // below
                const std::uint8_t* bPx = below_.data() + rgbaIdx;
                if (bPx[0] || bPx[1] || bPx[2] || bPx[3]) {
                    pixel_math::blendSourceOver(pixel, bPx[0], bPx[1], bPx[2], bPx[3]);
                }

                // active combiné à wet selon le style du trait en cours
                std::uint8_t act[4] = {
                    active_[rgbaIdx + 0],
                    active_[rgbaIdx + 1],
                    active_[rgbaIdx + 2],
                    active_[rgbaIdx + 3],
                };
                const std::uint8_t w = pixel_math::wetToByte(wet_[canvasIdx]);
                if (w != 0) {
                    applyWetToPixel(act, w);
                }
                if (act[0] || act[1] || act[2] || act[3]) {
                    pixel_math::blendSourceOver(pixel, act[0], act[1], act[2], act[3]);
                }

                // above
                const std::uint8_t* aPx = above_.data() + rgbaIdx;
                if (aPx[0] || aPx[1] || aPx[2] || aPx[3]) {
                    pixel_math::blendSourceOver(pixel, aPx[0], aPx[1], aPx[2], aPx[3]);
                }
            }

            std::uint8_t* out = screen_.data() + (dstRow + static_cast<std::size_t>(sx)) * kTileChannels;
            std::memcpy(out, pixel, kTileChannels);
        }
    }

    if (screenOnlyDabs != nullptr && nScreenOnly > 0) {
        for (int i = 0; i < nScreenOnly; ++i) {
            drawScreenOnlyDab(screenOnlyDabs[i], invView, viewMat, sx0, sy0, sx1, sy1);
        }
    }
}

} // namespace esquisse
