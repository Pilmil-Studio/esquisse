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

void unpackColorRgb(std::uint32_t rgba, std::uint8_t& r, std::uint8_t& g, std::uint8_t& b) noexcept {
    // 0xAARRGGBB avec A ignoré.
    r = static_cast<std::uint8_t>((rgba >> 16) & 0xFFu);
    g = static_cast<std::uint8_t>((rgba >> 8) & 0xFFu);
    b = static_cast<std::uint8_t>(rgba & 0xFFu);
}

void unpackColorArgb(std::uint32_t argb, std::uint8_t& r, std::uint8_t& g,
                     std::uint8_t& b, std::uint8_t& a) noexcept {
    a = static_cast<std::uint8_t>((argb >> 24) & 0xFFu);
    r = static_cast<std::uint8_t>((argb >> 16) & 0xFFu);
    g = static_cast<std::uint8_t>((argb >> 8) & 0xFFu);
    b = static_cast<std::uint8_t>(argb & 0xFFu);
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
    paperGrain_ = pixel_math::buildPaperGrainTexture();

    activeOpacity_ = 255;
    activeClipped_ = false;
    clipBaseAlpha_.clear();
    finalMode_ = false;
    finalTx_ = 0;
    finalTy_ = 0;
    finalTileBuf_.clear();
    hasPrevDirectDab_ = false;
    selActive_ = false;
    selTilesX_ = (canvasW_ + kTileSize - 1) / kTileSize;
    selTiles_.clear();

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
    liftActive_ = false;
    liftDrawn_ = false;
    lift_.clear();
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
    paperGrain_.clear();
    paperGrain_.shrink_to_fit();
    clipBaseAlpha_.clear();
    clipBaseAlpha_.shrink_to_fit();
    finalTileBuf_.clear();
    finalTileBuf_.shrink_to_fit();
    activeOpacity_ = 255;
    activeClipped_ = false;
    finalMode_ = false;
    finalTx_ = 0;
    finalTy_ = 0;
    hasPrevDirectDab_ = false;
    selActive_ = false;
    selTiles_.clear();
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
    hasPrevDirectDab_ = false;
    if (ready_) {
        std::fill(wet_.begin(), wet_.end(), 0);
    }
}

void CpuRenderBackend::stampWet(const Dab* dabs, int n) {
    if (!ready_ || dabs == nullptr || n <= 0) {
        return;
    }
    // grainStrength est ignoré en ancrage Stroke dans le rendu CPU de référence, mais appliqué en ancrage Canvas.
    const bool useCanvasGrain = (style_.grainAnchor == GrainAnchor::Canvas &&
                                 style_.grainStrength > 0.0f &&
                                 !paperGrain_.empty());
    const float gs = std::clamp(style_.grainStrength, 0.0f, 1.0f);
    for (int i = 0; i < n; ++i) {
        const Dab& dab = dabs[i];
        if (dab.radius <= 0.0f || dab.flow <= 0.0f) {
            continue;
        }
        const float clampedFlow = std::clamp(dab.flow, 0.0f, 1.0f);
        const float reach = dabBoundsRadius(dab);
        const int x0 = std::max(0, static_cast<int>(std::floor(dab.x - reach)));
        const int y0 = std::max(0, static_cast<int>(std::floor(dab.y - reach)));
        const int x1 = std::min(canvasW_, static_cast<int>(std::ceil(dab.x + reach)));
        const int y1 = std::min(canvasH_, static_cast<int>(std::ceil(dab.y + reach)));
        if (x0 >= x1 || y0 >= y1) {
            continue;
        }

        const pixel_math::DabFrame frame = pixel_math::makeDabFrame(dab);
        for (int y = y0; y < y1; ++y) {
            const float dy = static_cast<float>(y) + 0.5f - dab.y;
            const std::size_t rowOffset = static_cast<std::size_t>(y) * static_cast<std::size_t>(canvasW_);
            const std::size_t grainRow = static_cast<std::size_t>(y & 255) * 256u;
            for (int x = x0; x < x1; ++x) {
                const float dx = static_cast<float>(x) + 0.5f - dab.x;
                const float dist = pixel_math::dabDistance(frame, dx, dy);
                float cov = pixel_math::dabCoverage(dist, dab.radius, style_.hardness);
                if (cov <= 0.0f) {
                    continue;
                }
                if (useCanvasGrain) {
                    const float g = static_cast<float>(paperGrain_[grainRow + static_cast<std::size_t>(x & 255)]) / 255.0f;
                    cov *= (1.0f - gs) + gs * g;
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

void CpuRenderBackend::applyWetToPixel(std::uint8_t* rgba, std::uint16_t wetU16) const noexcept {
    if (wetU16 == 0) {
        return;
    }
    if (!style_.erase && style_.pigment) {
        const float wetNorm = static_cast<float>(wetU16) / 65535.0f;
        const float t = wetNorm * std::clamp(style_.opacity, 0.0f, 1.0f);
        if (t <= 0.0f) {
            return;
        }
        std::uint8_t sr = 0;
        std::uint8_t sg = 0;
        std::uint8_t sb = 0;
        unpackColorRgb(style_.rgba, sr, sg, sb);
        pixel_math::blendPigment(rgba, sr, sg, sb, t, style_.alphaLock);
        return;
    }
    const std::uint8_t wetValue = pixel_math::wetToByte(wetU16);
    if (wetValue == 0) {
        return;
    }
    const std::uint8_t opByte = pixel_math::floatToByte(style_.opacity);
    const std::uint8_t a = pixel_math::mul255(wetValue, opByte);
    if (a == 0) {
        return;
    }
    if (style_.erase) {
        // Gomme verrouillée en alpha : sans effet sur l'alpha (ni sur le RVB prémultiplié).
        if (!style_.alphaLock) {
            pixel_math::blendErase(rgba, a);
        }
        return;
    }
    std::uint8_t sr = 0;
    std::uint8_t sg = 0;
    std::uint8_t sb = 0;
    unpackColorRgb(style_.rgba, sr, sg, sb);
    sr = pixel_math::mul255(sr, a);
    sg = pixel_math::mul255(sg, a);
    sb = pixel_math::mul255(sb, a);
    if (style_.alphaLock) {
        pixel_math::blendSourceOverAlphaLock(rgba, sr, sg, sb, a);
    } else {
        pixel_math::blendSourceOver(rgba, sr, sg, sb, a);
    }
}

void CpuRenderBackend::setSelectionActive(bool active) {
    selActive_ = active;
    if (!active) {
        selTiles_.clear();
    }
}

void CpuRenderBackend::setSelectionTile(int tx, int ty, const std::uint8_t* cov) {
    if (!ready_ || tx < 0 || ty < 0 || tx >= selTilesX_) {
        return;
    }
    const int key = ty * selTilesX_ + tx;
    if (cov == nullptr) {
        selTiles_.erase(key);
        return;
    }
    selTiles_[key].assign(cov, cov + kTileSize * kTileSize);
}

std::uint8_t CpuRenderBackend::selectionCoverage(int x, int y) const noexcept {
    if (!selActive_) {
        return 255;
    }
    const auto it = selTiles_.find((y / kTileSize) * selTilesX_ + (x / kTileSize));
    if (it == selTiles_.end()) {
        return 0;
    }
    return it->second[static_cast<std::size_t>(y % kTileSize) * kTileSize +
                      static_cast<std::size_t>(x % kTileSize)];
}

// wet × couverture / 255, arrondi au plus proche ; identique au bit près quand la sélection n'est pas active.
std::uint16_t CpuRenderBackend::maskWet(std::uint16_t w, int x, int y) const noexcept {
    if (!selActive_ || w == 0) {
        return w;
    }
    const std::uint8_t c = selectionCoverage(x, y);
    if (c == 255) {
        return w;
    }
    return static_cast<std::uint16_t>((static_cast<std::uint32_t>(w) * c + 127u) / 255u);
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
                const std::uint16_t eff = maskWet(w, x, y);
                if (eff != 0) {
                    applyWetToPixel(active_.data() + pixelIdx * kTileChannels, eff);
                }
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

namespace {

void blendTileIntoRect(std::uint8_t* dstBuf, int dstStride, int dstOriginX, int dstOriginY,
                       const CanvasRect& clipped, int tileBaseX, int tileBaseY,
                       const std::uint8_t* pixels, float opacity, BlendMode mode,
                       const std::uint8_t* clipBase) noexcept {
    const std::uint8_t opByte = pixel_math::floatToByte(opacity);
    if (opByte == 0 || pixels == nullptr || clipped.empty()) {
        return;
    }
    for (int y = clipped.y0; y < clipped.y1; ++y) {
        const int localY = y - tileBaseY;
        const std::size_t dstRow = static_cast<std::size_t>(y - dstOriginY) * static_cast<std::size_t>(dstStride);
        const std::size_t srcRow = static_cast<std::size_t>(localY) * static_cast<std::size_t>(kTileSize);
        for (int x = clipped.x0; x < clipped.x1; ++x) {
            const int localX = x - tileBaseX;
            const std::size_t srcIdx = (srcRow + static_cast<std::size_t>(localX)) * kTileChannels;
            std::uint8_t sr = pixels[srcIdx + 0];
            std::uint8_t sg = pixels[srcIdx + 1];
            std::uint8_t sb = pixels[srcIdx + 2];
            std::uint8_t sa = pixels[srcIdx + 3];
            if (clipBase != nullptr) {
                const std::uint8_t baseA = clipBase[srcIdx + 3];
                if (baseA == 0) {
                    continue;
                }
                if (baseA < 255u) {
                    sr = pixel_math::mul255(sr, baseA);
                    sg = pixel_math::mul255(sg, baseA);
                    sb = pixel_math::mul255(sb, baseA);
                    sa = pixel_math::mul255(sa, baseA);
                }
            }
            if (opByte < 255u) {
                sr = pixel_math::mul255(sr, opByte);
                sg = pixel_math::mul255(sg, opByte);
                sb = pixel_math::mul255(sb, opByte);
                sa = pixel_math::mul255(sa, opByte);
            }
            if (sr == 0 && sg == 0 && sb == 0 && sa == 0) {
                continue;
            }
            std::uint8_t* dst =
                dstBuf + (dstRow + static_cast<std::size_t>(x - dstOriginX)) * kTileChannels;
            pixel_math::blendMode(mode, dst, sr, sg, sb, sa);
        }
    }
}

double lineScreenDist(double dCanvas, double nx, double ny, const double invView[9]) noexcept {
    // J^{-T} * n = (inv[0]*nx + inv[3]*ny, inv[1]*nx + inv[4]*ny)
    const double jtx = invView[0] * nx + invView[3] * ny;
    const double jty = invView[1] * nx + invView[4] * ny;
    const double scale = std::hypot(jtx, jty);
    if (scale < 1e-9) {
        return 1e9;
    }
    return std::abs(dCanvas) / scale;
}

} // namespace

void CpuRenderBackend::compositeTile(Composite which, int tx, int ty, const std::uint8_t* pixels,
                                     float opacity, BlendMode mode, const std::uint8_t* clipBase) {
    if (!ready_ || pixels == nullptr) {
        return;
    }
    const int baseX = tx * kTileSize;
    const int baseY = ty * kTileSize;
    const CanvasRect clipped = clipToCanvas(CanvasRect{baseX, baseY, baseX + kTileSize, baseY + kTileSize});
    if (clipped.empty()) {
        return;
    }
    auto& dstBuf = compositeBuffer(which);
    blendTileIntoRect(dstBuf.data(), canvasW_, 0, 0, clipped, baseX, baseY, pixels, opacity, mode, clipBase);
}

void CpuRenderBackend::endComposite(Composite which) {
    (void)which;
}

void CpuRenderBackend::setActiveOpacity(float opacity) {
    activeOpacity_ = pixel_math::floatToByte(opacity);
}

void CpuRenderBackend::setActiveClipped(bool clipped) {
    activeClipped_ = clipped;
}

void CpuRenderBackend::uploadClipBaseTile(int tx, int ty, const std::uint8_t* pixels) {
    if (!ready_) {
        return;
    }
    const int baseX = tx * kTileSize;
    const int baseY = ty * kTileSize;
    const CanvasRect clipped = clipToCanvas(CanvasRect{baseX, baseY, baseX + kTileSize, baseY + kTileSize});
    if (clipped.empty()) {
        return;
    }
    if (pixels == nullptr) {
        if (clipBaseAlpha_.empty()) {
            return;
        }
        const std::size_t rowBytes = static_cast<std::size_t>(clipped.x1 - clipped.x0);
        for (int y = clipped.y0; y < clipped.y1; ++y) {
            const std::size_t dstOffset =
                static_cast<std::size_t>(y) * static_cast<std::size_t>(canvasW_) +
                static_cast<std::size_t>(clipped.x0);
            std::memset(clipBaseAlpha_.data() + dstOffset, 0, rowBytes);
        }
        return;
    }
    if (clipBaseAlpha_.empty()) {
        clipBaseAlpha_.assign(static_cast<std::size_t>(canvasW_) * static_cast<std::size_t>(canvasH_), 0);
    }
    for (int y = clipped.y0; y < clipped.y1; ++y) {
        const int localY = y - baseY;
        const std::size_t dstRow = static_cast<std::size_t>(y) * static_cast<std::size_t>(canvasW_);
        const std::size_t srcRow = static_cast<std::size_t>(localY) * static_cast<std::size_t>(kTileSize);
        for (int x = clipped.x0; x < clipped.x1; ++x) {
            const int localX = x - baseX;
            const std::size_t srcIdx = (srcRow + static_cast<std::size_t>(localX)) * kTileChannels;
            clipBaseAlpha_[dstRow + static_cast<std::size_t>(x)] = pixels[srcIdx + 3];
        }
    }
}

void CpuRenderBackend::setFinalMode(bool enabled) {
    finalMode_ = enabled;
}

void CpuRenderBackend::finalTileBegin(int tx, int ty) {
    if (!ready_) {
        return;
    }
    finalTx_ = tx;
    finalTy_ = ty;
    finalTileBuf_.assign(kTileBytes, 0);

    const int baseX = tx * kTileSize;
    const int baseY = ty * kTileSize;
    const CanvasRect clipped = clipToCanvas(CanvasRect{baseX, baseY, baseX + kTileSize, baseY + kTileSize});
    if (clipped.empty()) {
        return;
    }
    for (int y = clipped.y0; y < clipped.y1; ++y) {
        const int localY = y - baseY;
        for (int x = clipped.x0; x < clipped.x1; ++x) {
            const int localX = x - baseX;
            const std::size_t canvasIdx =
                static_cast<std::size_t>(y) * static_cast<std::size_t>(canvasW_) +
                static_cast<std::size_t>(x);
            const std::size_t rgbaIdx = canvasIdx * kTileChannels;
            const std::size_t dstIdx =
                (static_cast<std::size_t>(localY) * static_cast<std::size_t>(kTileSize) +
                 static_cast<std::size_t>(localX)) *
                kTileChannels;

            std::uint8_t px[4] = {
                below_[rgbaIdx + 0],
                below_[rgbaIdx + 1],
                below_[rgbaIdx + 2],
                below_[rgbaIdx + 3],
            };
            std::uint8_t act[4] = {
                active_[rgbaIdx + 0],
                active_[rgbaIdx + 1],
                active_[rgbaIdx + 2],
                active_[rgbaIdx + 3],
            };
            std::uint16_t w = wet_[canvasIdx];
            if (w != 0 && selActive_) {
                w = maskWet(w, static_cast<int>(canvasIdx % static_cast<std::size_t>(canvasW_)),
                            static_cast<int>(canvasIdx / static_cast<std::size_t>(canvasW_)));
            }
            if (w != 0) {
                applyWetToPixel(act, w);
            }
            if (activeClipped_) {
                const std::uint8_t baseA =
                    clipBaseAlpha_.empty() ? 0 : clipBaseAlpha_[canvasIdx];
                for (int c = 0; c < 4; ++c) {
                    act[c] = pixel_math::mul255(act[c], baseA);
                }
            }
            for (auto& channel : act) channel = pixel_math::mul255(channel, activeOpacity_);
            if (act[0] || act[1] || act[2] || act[3]) {
                pixel_math::blendSourceOver(px, act[0], act[1], act[2], act[3]);
            }
            std::memcpy(finalTileBuf_.data() + dstIdx, px, kTileChannels);
        }
    }
}

void CpuRenderBackend::finalTileApply(const std::uint8_t* pixels, float opacity, BlendMode mode,
                                      const std::uint8_t* clipBase) {
    if (!ready_ || pixels == nullptr || finalTileBuf_.size() != kTileBytes) {
        return;
    }
    const int baseX = finalTx_ * kTileSize;
    const int baseY = finalTy_ * kTileSize;
    const CanvasRect clipped = clipToCanvas(CanvasRect{baseX, baseY, baseX + kTileSize, baseY + kTileSize});
    if (clipped.empty()) {
        return;
    }
    blendTileIntoRect(finalTileBuf_.data(), kTileSize, baseX, baseY, clipped, baseX, baseY, pixels,
                      opacity, mode, clipBase);
}

void CpuRenderBackend::finalTileEnd() {
    if (!ready_ || finalTileBuf_.size() != kTileBytes) {
        return;
    }
    const int baseX = finalTx_ * kTileSize;
    const int baseY = finalTy_ * kTileSize;
    const CanvasRect clipped = clipToCanvas(CanvasRect{baseX, baseY, baseX + kTileSize, baseY + kTileSize});
    if (clipped.empty()) {
        return;
    }
    const std::size_t rowBytes = static_cast<std::size_t>(clipped.x1 - clipped.x0) * kTileChannels;
    for (int y = clipped.y0; y < clipped.y1; ++y) {
        const int localY = y - baseY;
        const int localX = clipped.x0 - baseX;
        const std::size_t srcOffset =
            (static_cast<std::size_t>(localY) * static_cast<std::size_t>(kTileSize) +
             static_cast<std::size_t>(localX)) *
            kTileChannels;
        const std::size_t dstOffset =
            (static_cast<std::size_t>(y) * static_cast<std::size_t>(canvasW_) +
             static_cast<std::size_t>(clipped.x0)) *
            kTileChannels;
        std::memcpy(above_.data() + dstOffset, finalTileBuf_.data() + srcOffset, rowBytes);
    }
}

void CpuRenderBackend::stampDirect(const Dab* dabs, int n, const DirectParams& params) {
    if (!ready_ || dabs == nullptr || n <= 0) {
        return;
    }
    const float strength = std::clamp(params.strength, 0.0f, 1.0f);
    std::vector<std::uint8_t> srcSnap;

    for (int i = 0; i < n; ++i) {
        const Dab& dab = dabs[i];
        if (!hasPrevDirectDab_) {
            prevDirectDab_ = dab;
            hasPrevDirectDab_ = true;
            continue;
        }
        const float dx = dab.x - prevDirectDab_.x;
        const float dy = dab.y - prevDirectDab_.y;
        prevDirectDab_ = dab;

        if (dab.radius <= 0.0f || dab.flow <= 0.0f || strength <= 0.0f) {
            continue;
        }
        const float clampedFlow = std::clamp(dab.flow, 0.0f, 1.0f);
        const float reach = dabBoundsRadius(dab);
        const int x0 = std::max(0, static_cast<int>(std::floor(dab.x - reach)));
        const int y0 = std::max(0, static_cast<int>(std::floor(dab.y - reach)));
        const int x1 = std::min(canvasW_, static_cast<int>(std::ceil(dab.x + reach)));
        const int y1 = std::min(canvasH_, static_cast<int>(std::ceil(dab.y + reach)));
        if (x0 >= x1 || y0 >= y1) {
            continue;
        }

        // Copier active_avant sur la zone source nécessaire pour ce tampon.
        const int minSrcX = static_cast<int>(std::floor(static_cast<float>(x0) - dx));
        const int maxSrcX = static_cast<int>(std::floor(static_cast<float>(x1 - 1) - dx)) + 2;
        const int minSrcY = static_cast<int>(std::floor(static_cast<float>(y0) - dy));
        const int maxSrcY = static_cast<int>(std::floor(static_cast<float>(y1 - 1) - dy)) + 2;
        const int sx0 = std::max(0, minSrcX);
        const int sy0 = std::max(0, minSrcY);
        const int sx1 = std::min(canvasW_, maxSrcX);
        const int sy1 = std::min(canvasH_, maxSrcY);
        const int srcW = std::max(0, sx1 - sx0);
        const int srcH = std::max(0, sy1 - sy0);
        if (srcW > 0 && srcH > 0) {
            srcSnap.resize(static_cast<std::size_t>(srcW) * static_cast<std::size_t>(srcH) * kTileChannels);
            const std::size_t rowBytes = static_cast<std::size_t>(srcW) * kTileChannels;
            for (int sy = sy0; sy < sy1; ++sy) {
                const std::size_t activeOff =
                    (static_cast<std::size_t>(sy) * static_cast<std::size_t>(canvasW_) +
                     static_cast<std::size_t>(sx0)) *
                    kTileChannels;
                const std::size_t snapOff =
                    static_cast<std::size_t>(sy - sy0) * rowBytes;
                std::memcpy(srcSnap.data() + snapOff, active_.data() + activeOff, rowBytes);
            }
        }

        auto sampleSnap = [&](int ix, int iy, float out[4]) noexcept {
            if (ix < sx0 || ix >= sx1 || iy < sy0 || iy >= sy1) {
                out[0] = out[1] = out[2] = out[3] = 0.0f;
                return;
            }
            const std::size_t off =
                (static_cast<std::size_t>(iy - sy0) * static_cast<std::size_t>(srcW) +
                 static_cast<std::size_t>(ix - sx0)) *
                kTileChannels;
            for (int c = 0; c < 4; ++c) {
                out[c] = static_cast<float>(srcSnap[off + static_cast<std::size_t>(c)]) / 255.0f;
            }
        };

        const pixel_math::DabFrame frame = pixel_math::makeDabFrame(dab);
        for (int y = y0; y < y1; ++y) {
            const float py = static_cast<float>(y) + 0.5f - dab.y;
            const std::size_t rowOff = static_cast<std::size_t>(y) * static_cast<std::size_t>(canvasW_);
            for (int x = x0; x < x1; ++x) {
                const float px = static_cast<float>(x) + 0.5f - dab.x;
                const float dist = pixel_math::dabDistance(frame, px, py);
                const float cov = pixel_math::dabCoverage(dist, dab.radius, style_.hardness);
                if (cov <= 0.0f) {
                    continue;
                }
                float k = std::clamp(cov * clampedFlow * strength, 0.0f, 1.0f);
                if (selActive_) {
                    k *= static_cast<float>(selectionCoverage(x, y)) / 255.0f;
                }
                if (k <= 0.0f) {
                    continue;
                }

                const float fx = static_cast<float>(x) - dx;
                const float fy = static_cast<float>(y) - dy;
                const int ix0 = static_cast<int>(std::floor(fx));
                const int iy0 = static_cast<int>(std::floor(fy));
                const float tx = fx - static_cast<float>(ix0);
                const float ty = fy - static_cast<float>(iy0);

                float s00[4], s10[4], s01[4], s11[4];
                sampleSnap(ix0, iy0, s00);
                sampleSnap(ix0 + 1, iy0, s10);
                sampleSnap(ix0, iy0 + 1, s01);
                sampleSnap(ix0 + 1, iy0 + 1, s11);

                std::uint8_t* dst = active_.data() + (rowOff + static_cast<std::size_t>(x)) * kTileChannels;
                for (int c = 0; c < 4; ++c) {
                    const float top = s00[c] + (s10[c] - s00[c]) * tx;
                    const float bot = s01[c] + (s11[c] - s01[c]) * tx;
                    const float srcVal = top + (bot - top) * ty;
                    const float dstVal = static_cast<float>(dst[c]) / 255.0f;
                    dst[c] = pixel_math::floatToByte(dstVal * (1.0f - k) + srcVal * k);
                }
            }
        }
    }
}

void CpuRenderBackend::setPresentOptions(const PresentOptions& options) {
    options_ = options;
}

float CpuRenderBackend::samplePaperGrain(double cx, double cy) const noexcept {
    if (paperGrain_.size() != kTilePixels) {
        return 0.5f;
    }
    const double fx = cx - 0.5;
    const double fy = cy - 0.5;
    const int ix0 = static_cast<int>(std::floor(fx));
    const int iy0 = static_cast<int>(std::floor(fy));
    const float tx = static_cast<float>(fx - static_cast<double>(ix0));
    const float ty = static_cast<float>(fy - static_cast<double>(iy0));
    auto wrap = [](int v) noexcept -> int {
        const int m = v % kTileSize;
        return m < 0 ? m + kTileSize : m;
    };
    const int x0 = wrap(ix0);
    const int x1 = wrap(ix0 + 1);
    const int y0 = wrap(iy0);
    const int y1 = wrap(iy0 + 1);
    const float v00 = static_cast<float>(paperGrain_[static_cast<std::size_t>(y0) * kTileSize + x0]) / 255.0f;
    const float v10 = static_cast<float>(paperGrain_[static_cast<std::size_t>(y0) * kTileSize + x1]) / 255.0f;
    const float v01 = static_cast<float>(paperGrain_[static_cast<std::size_t>(y1) * kTileSize + x0]) / 255.0f;
    const float v11 = static_cast<float>(paperGrain_[static_cast<std::size_t>(y1) * kTileSize + x1]) / 255.0f;
    const float top = v00 + (v10 - v00) * tx;
    const float bot = v01 + (v11 - v01) * tx;
    return top + (bot - top) * ty;
}

float CpuRenderBackend::computeGridCoverage(double cx, double cy, const double view[9],
                                            const double invView[9]) const noexcept {
    if (options_.grid == GridType::None) {
        return 0.0f;
    }
    const double spacing = std::max(1.0, static_cast<double>(options_.gridSpacing));
    switch (options_.grid) {
    case GridType::None:
        return 0.0f;
    case GridType::Dots: {
        const double gx = std::round(cx / spacing) * spacing;
        const double gy = std::round(cy / spacing) * spacing;
        const double dcx = cx - gx;
        const double dcy = cy - gy;
        const double dsx = view[0] * dcx + view[1] * dcy;
        const double dsy = view[3] * dcx + view[4] * dcy;
        const double dScreen = std::hypot(dsx, dsy);
        return std::clamp(static_cast<float>(1.25 - dScreen), 0.0f, 1.0f);
    }
    case GridType::Squares: {
        const double dx = std::abs(cx - std::round(cx / spacing) * spacing);
        const double dy = std::abs(cy - std::round(cy / spacing) * spacing);
        const double sx = lineScreenDist(dx, 1.0, 0.0, invView);
        const double sy = lineScreenDist(dy, 0.0, 1.0, invView);
        const double dScreen = std::min(sx, sy);
        return std::clamp(static_cast<float>(1.0 - dScreen), 0.0f, 1.0f);
    }
    case GridType::Isometric: {
        constexpr double kCos30 = 0.86602540378443864676; // sqrt(3)/2
        const double p1 = cx;
        const double p2 = 0.5 * cx + kCos30 * cy;
        const double p3 = 0.5 * cx - kCos30 * cy;
        const double d1 = lineScreenDist(p1 - std::round(p1 / spacing) * spacing, 1.0, 0.0, invView);
        const double d2 = lineScreenDist(p2 - std::round(p2 / spacing) * spacing, 0.5, kCos30, invView);
        const double d3 = lineScreenDist(p3 - std::round(p3 / spacing) * spacing, 0.5, -kCos30, invView);
        const double dScreen = std::min(d1, std::min(d2, d3));
        return std::clamp(static_cast<float>(1.0 - dScreen), 0.0f, 1.0f);
    }
    case GridType::Thirds: {
        const double w = static_cast<double>(canvasW_);
        const double h = static_cast<double>(canvasH_);
        const double dx = std::min(std::abs(cx - w / 3.0), std::abs(cx - (2.0 * w) / 3.0));
        const double dy = std::min(std::abs(cy - h / 3.0), std::abs(cy - (2.0 * h) / 3.0));
        const double sx = lineScreenDist(dx, 1.0, 0.0, invView);
        const double sy = lineScreenDist(dy, 0.0, 1.0, invView);
        const double dScreen = std::min(sx, sy);
        return std::clamp(static_cast<float>(1.0 - dScreen), 0.0f, 1.0f);
    }
    }
    return 0.0f;
}

void CpuRenderBackend::drawScreenOnlyDab(const Dab& dab, const double invView[9], const double view[9],
                                         int sx0, int sy0, int sx1, int sy1) {
    if (dab.radius <= 0.0f || dab.flow <= 0.0f) {
        return;
    }
    const float reach = dabBoundsRadius(dab);
    if (style_.erase && style_.alphaLock) {
        return;
    }
    int dabSx0 = 0;
    int dabSy0 = 0;
    int dabSx1 = 0;
    int dabSy1 = 0;
    computeScreenBounds(view,
                        static_cast<double>(dab.x - reach),
                        static_cast<double>(dab.y - reach),
                        static_cast<double>(dab.x + reach),
                        static_cast<double>(dab.y + reach),
                        screenW_, screenH_, dabSx0, dabSy0, dabSx1, dabSy1);
    const int bx0 = std::max(sx0, dabSx0);
    const int by0 = std::max(sy0, dabSy0);
    const int bx1 = std::min(sx1, dabSx1);
    const int by1 = std::min(sy1, dabSy1);
    if (bx0 >= bx1 || by0 >= by1) {
        return;
    }

    const float clampedFlow = std::clamp(dab.flow, 0.0f, 1.0f);
    const std::uint8_t opByte = pixel_math::mul255(pixel_math::floatToByte(style_.opacity), activeOpacity_);
    if (opByte == 0) {
        return;
    }

    std::uint8_t colR = 0;
    std::uint8_t colG = 0;
    std::uint8_t colB = 0;
    if (style_.erase) {
        unpackColorRgb(options_.paperColor, colR, colG, colB);
    } else {
        unpackColorRgb(style_.rgba, colR, colG, colB);
    }

    const pixel_math::DabFrame frame = pixel_math::makeDabFrame(dab);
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
            const float dist = pixel_math::dabDistance(frame, dx, dy);
            const float cov = pixel_math::dabCoverage(dist, dab.radius, style_.hardness);
            if (cov <= 0.0f) {
                continue;
            }
            std::uint8_t cFlow = pixel_math::floatToByte(cov * clampedFlow);
            if (selActive_ || activeClipped_) {
                // Le tampon provisoire est limité à la sélection comme le sera le trait fusionné.
                const int ix = static_cast<int>(std::floor(cx));
                const int iy = static_cast<int>(std::floor(cy));
                if (ix < 0 || iy < 0 || ix >= canvasW_ || iy >= canvasH_) {
                    continue;
                }
                if (selActive_) cFlow = pixel_math::mul255(cFlow, selectionCoverage(ix, iy));
                if (activeClipped_) {
                    const auto idx = static_cast<std::size_t>(iy) * canvasW_ + ix;
                    cFlow = pixel_math::mul255(cFlow, clipBaseAlpha_.empty() ? 0u : clipBaseAlpha_[idx]);
                }
            }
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

bool CpuRenderBackend::liftedBegin(int originX, int originY, int texW, int texH, int texel) {
    if (!ready_ || texW <= 0 || texH <= 0 || texel <= 0) {
        return false;
    }
    liftOriginX_ = originX;
    liftOriginY_ = originY;
    liftW_ = texW;
    liftH_ = texH;
    liftTexel_ = texel;
    lift_.assign(static_cast<std::size_t>(texW) * static_cast<std::size_t>(texH) * 4u, 0u);
    liftActive_ = true;
    liftDrawn_ = false;
    return true;
}

void CpuRenderBackend::liftedUploadRect(int x, int y, int w, int h, const std::uint8_t* rgba) {
    if (!liftActive_ || rgba == nullptr) {
        return;
    }
    for (int row = 0; row < h; ++row) {
        const int dy = y + row;
        if (dy < 0 || dy >= liftH_) {
            continue;
        }
        for (int col = 0; col < w; ++col) {
            const int dx = x + col;
            if (dx < 0 || dx >= liftW_) {
                continue;
            }
            std::memcpy(lift_.data() + (static_cast<std::size_t>(dy) * liftW_ + dx) * 4u,
                        rgba + (static_cast<std::size_t>(row) * w + col) * 4u, 4u);
        }
    }
}

void CpuRenderBackend::liftedSetTransform(const float m[6]) {
    if (!liftActive_ || m == nullptr) {
        return;
    }
    const double a = m[0], b = m[1], c = m[2], d = m[3], tx = m[4], ty = m[5];
    const double det = a * d - b * c;
    if (!std::isfinite(det) || std::abs(det) < 1e-12) {
        liftDrawn_ = false;
        return;
    }
    liftInv_[0] = d / det;
    liftInv_[1] = -b / det;
    liftInv_[2] = -c / det;
    liftInv_[3] = a / det;
    liftInv_[4] = -(liftInv_[0] * tx + liftInv_[2] * ty);
    liftInv_[5] = -(liftInv_[1] * tx + liftInv_[3] * ty);
    liftDrawn_ = true;
}

void CpuRenderBackend::liftedEnd() {
    liftActive_ = false;
    liftDrawn_ = false;
    lift_.clear();
    lift_.shrink_to_fit();
}

bool CpuRenderBackend::sampleLifted(double cx, double cy, std::uint8_t out[4]) const noexcept {
    if (!liftActive_ || !liftDrawn_) {
        return false;
    }
    const double ox = liftInv_[0] * cx + liftInv_[2] * cy + liftInv_[4];
    const double oy = liftInv_[1] * cx + liftInv_[3] * cy + liftInv_[5];
    const double u = (ox - liftOriginX_) / liftTexel_ - 0.5;
    const double v = (oy - liftOriginY_) / liftTexel_ - 0.5;
    const double fu = std::floor(u);
    const double fv = std::floor(v);
    const long i0 = static_cast<long>(fu);
    const long j0 = static_cast<long>(fv);
    const float fx = static_cast<float>(u - fu);
    const float fy = static_cast<float>(v - fv);
    const float wgt[4] = {(1.0f - fx) * (1.0f - fy), fx * (1.0f - fy), (1.0f - fx) * fy, fx * fy};
    const long ii[4] = {i0, i0 + 1, i0, i0 + 1};
    const long jj[4] = {j0, j0, j0 + 1, j0 + 1};
    float acc[4] = {0, 0, 0, 0};
    for (int k = 0; k < 4; ++k) {
        if (wgt[k] <= 0.0f || ii[k] < 0 || jj[k] < 0 || ii[k] >= liftW_ || jj[k] >= liftH_) {
            continue;
        }
        const std::uint8_t* p = lift_.data() + (static_cast<std::size_t>(jj[k]) * liftW_ + ii[k]) * 4u;
        for (int c = 0; c < 4; ++c) {
            acc[c] += wgt[k] * static_cast<float>(p[c]);
        }
    }
    bool any = false;
    for (int c = 0; c < 4; ++c) {
        const float val = acc[c] + 0.5f;
        out[c] = static_cast<std::uint8_t>(val >= 255.0f ? 255 : (val <= 0.0f ? 0 : static_cast<int>(val)));
        any = any || out[c] != 0;
    }
    return any;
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

    std::uint8_t paperR = 0, paperG = 0, paperB = 0;
    unpackColorRgb(options_.paperColor, paperR, paperG, paperB);
    std::uint8_t wsR = 0, wsG = 0, wsB = 0;
    unpackColorRgb(options_.workspaceColor, wsR, wsG, wsB);
    std::uint8_t gridR = 0, gridG = 0, gridB = 0, gridA = 0;
    unpackColorArgb(options_.gridColor, gridR, gridG, gridB, gridA);
    const float grainAmp = std::max(0.0f, options_.paperGrain);
    const float paperRf = static_cast<float>(paperR) / 255.0f;
    const float paperGf = static_cast<float>(paperG) / 255.0f;
    const float paperBf = static_cast<float>(paperB) / 255.0f;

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

            std::uint8_t pixel[4] = {wsR, wsG, wsB, 0xFFu};
            if (ix >= 0 && ix < canvasW_ && iy >= 0 && iy < canvasH_) {
                if (grainAmp > 0.0f) {
                    const float g = samplePaperGrain(cx, cy);
                    const float delta = (g - 0.5f) * grainAmp;
                    pixel[0] = pixel_math::floatToByte(paperRf + delta);
                    pixel[1] = pixel_math::floatToByte(paperGf + delta);
                    pixel[2] = pixel_math::floatToByte(paperBf + delta);
                } else {
                    pixel[0] = paperR;
                    pixel[1] = paperG;
                    pixel[2] = paperB;
                }
                pixel[3] = 0xFFu;

                const std::size_t canvasIdx =
                    static_cast<std::size_t>(iy) * static_cast<std::size_t>(canvasW_) +
                    static_cast<std::size_t>(ix);
                const std::size_t rgbaIdx = canvasIdx * kTileChannels;

                if (finalMode_) {
                    const std::uint8_t* aPx = above_.data() + rgbaIdx;
                    if (aPx[0] || aPx[1] || aPx[2] || aPx[3]) {
                        pixel_math::blendSourceOver(pixel, aPx[0], aPx[1], aPx[2], aPx[3]);
                    }
                    std::uint8_t lp[4];
                    if (sampleLifted(cx, cy, lp)) {
                        for (auto& channel : lp) channel = pixel_math::mul255(channel, activeOpacity_);
                        pixel_math::blendSourceOver(pixel, lp[0], lp[1], lp[2], lp[3]);
                    }
                } else {
                    // below
                    const std::uint8_t* bPx = below_.data() + rgbaIdx;
                    if (bPx[0] || bPx[1] || bPx[2] || bPx[3]) {
                        pixel_math::blendSourceOver(pixel, bPx[0], bPx[1], bPx[2], bPx[3]);
                    }

                    // active combiné à wet selon le style du trait en cours (et écrêtage)
                    std::uint8_t act[4] = {
                        active_[rgbaIdx + 0],
                        active_[rgbaIdx + 1],
                        active_[rgbaIdx + 2],
                        active_[rgbaIdx + 3],
                    };
                    std::uint16_t w = wet_[canvasIdx];
                    if (w != 0 && selActive_) {
                        w = maskWet(w, static_cast<int>(canvasIdx % static_cast<std::size_t>(canvasW_)),
                                    static_cast<int>(canvasIdx / static_cast<std::size_t>(canvasW_)));
                    }
                    if (w != 0) {
                        applyWetToPixel(act, w);
                    }
                    std::uint8_t lp[4];
                    if (sampleLifted(cx, cy, lp)) {
                        pixel_math::blendSourceOver(act, lp[0], lp[1], lp[2], lp[3]);
                    }
                    if (activeClipped_) {
                        const std::uint8_t baseA =
                            clipBaseAlpha_.empty() ? 0 : clipBaseAlpha_[canvasIdx];
                        for (int c = 0; c < 4; ++c) {
                            act[c] = pixel_math::mul255(act[c], baseA);
                        }
                    }
                    for (auto& channel : act) channel = pixel_math::mul255(channel, activeOpacity_);
                    if (act[0] || act[1] || act[2] || act[3]) {
                        pixel_math::blendSourceOver(pixel, act[0], act[1], act[2], act[3]);
                    }

                    // above
                    const std::uint8_t* aPx = above_.data() + rgbaIdx;
                    if (aPx[0] || aPx[1] || aPx[2] || aPx[3]) {
                        pixel_math::blendSourceOver(pixel, aPx[0], aPx[1], aPx[2], aPx[3]);
                    }
                }

                if (options_.grid != GridType::None && gridA > 0) {
                    const float gCov = computeGridCoverage(cx, cy, viewMat, invView);
                    if (gCov > 0.0f) {
                        const float ga = (static_cast<float>(gridA) / 255.0f) * gCov;
                        const float invGa = 1.0f - ga;
                        pixel[0] = pixel_math::floatToByte(
                            (static_cast<float>(pixel[0]) / 255.0f) * invGa +
                            (static_cast<float>(gridR) / 255.0f) * ga);
                        pixel[1] = pixel_math::floatToByte(
                            (static_cast<float>(pixel[1]) / 255.0f) * invGa +
                            (static_cast<float>(gridG) / 255.0f) * ga);
                        pixel[2] = pixel_math::floatToByte(
                            (static_cast<float>(pixel[2]) / 255.0f) * invGa +
                            (static_cast<float>(gridB) / 255.0f) * ga);
                    }
                }
            }

            std::uint8_t* out = screen_.data() + (dstRow + static_cast<std::size_t>(sx)) * kTileChannels;
            std::memcpy(out, pixel, kTileChannels);
        }
    }

    if (activeOpacity_ != 0 && screenOnlyDabs != nullptr && nScreenOnly > 0) {
        for (int i = 0; i < nScreenOnly; ++i) {
            drawScreenOnlyDab(screenOnlyDabs[i], invView, viewMat, sx0, sy0, sx1, sy1);
        }
    }

    if (options_.grayscale) {
        for (int sy = sy0; sy < sy1; ++sy) {
            const std::size_t dstRow = static_cast<std::size_t>(sy) * static_cast<std::size_t>(screenW_);
            for (int sx = sx0; sx < sx1; ++sx) {
                pixel_math::toGrayscaleRec709(
                    screen_.data() + (dstRow + static_cast<std::size_t>(sx)) * kTileChannels);
            }
        }
    }
}

} // namespace esquisse
