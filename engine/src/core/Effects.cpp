#include "core/Effects.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

#include "core/RecordCodec.hpp"
#include "formats/Premul.hpp"
#include "render_cpu/PixelMath.hpp"

namespace esquisse {

namespace {

constexpr float kPi = 3.14159265358979323846f;

bool isIdentityLut(const std::uint8_t lut[256]) noexcept {
    for (int i = 0; i < 256; ++i) {
        if (lut[i] != static_cast<std::uint8_t>(i)) {
            return false;
        }
    }
    return true;
}

inline std::uint8_t roundClampU8(float v) noexcept {
    return static_cast<std::uint8_t>(std::clamp(std::lround(v), 0L, 255L));
}

inline void unpackRgbaBytes(std::uint32_t px, std::uint8_t out[4]) noexcept {
    std::memcpy(out, &px, 4);
}

inline std::uint32_t packRgbaBytes(const std::uint8_t in[4]) noexcept {
    std::uint32_t px = 0;
    std::memcpy(&px, in, 4);
    return px;
}

void rgbToHsl(float r, float g, float b, float& h, float& s, float& l) noexcept {
    const float maxC = std::max({r, g, b});
    const float minC = std::min({r, g, b});
    l = 0.5f * (maxC + minC);
    if (maxC == minC) {
        h = 0.0f;
        s = 0.0f;
        return;
    }
    const float d = maxC - minC;
    s = (l > 0.5f) ? (d / (2.0f - maxC - minC)) : (d / (maxC + minC));
    if (maxC == r) {
        h = (g - b) / d + (g < b ? 6.0f : 0.0f);
    } else if (maxC == g) {
        h = (b - r) / d + 2.0f;
    } else {
        h = (r - g) / d + 4.0f;
    }
    h /= 6.0f;
}

float hueToRgb(float p, float q, float t) noexcept {
    if (t < 0.0f) t += 1.0f;
    if (t > 1.0f) t -= 1.0f;
    if (t < 1.0f / 6.0f) return p + (q - p) * 6.0f * t;
    if (t < 0.5f) return q;
    if (t < 2.0f / 3.0f) return p + (q - p) * (2.0f / 3.0f - t) * 6.0f;
    return p;
}

void hslToRgb(float h, float s, float l, float& r, float& g, float& b) noexcept {
    if (s <= 0.0f) {
        r = g = b = l;
        return;
    }
    const float q = (l < 0.5f) ? (l * (1.0f + s)) : (l + s - l * s);
    const float p = 2.0f * l - q;
    r = hueToRgb(p, q, h + 1.0f / 3.0f);
    g = hueToRgb(p, q, h);
    b = hueToRgb(p, q, h - 1.0f / 3.0f);
}

// Échantillonnage bilinéaire sur tampon RGBA8 prémultiplié avec serrage aux bords.
void sampleBilinearPremul(const std::uint32_t* src, int w, int h, int stride,
                          float fx, float fy, float out[4]) noexcept {
    const float cx = std::clamp(fx, 0.0f, static_cast<float>(w - 1));
    const float cy = std::clamp(fy, 0.0f, static_cast<float>(h - 1));
    const int x0 = static_cast<int>(std::floor(cx));
    const int y0 = static_cast<int>(std::floor(cy));
    const int x1 = std::min(x0 + 1, w - 1);
    const int y1 = std::min(y0 + 1, h - 1);
    const float tx = cx - static_cast<float>(x0);
    const float ty = cy - static_cast<float>(y0);

    std::uint8_t p00[4], p10[4], p01[4], p11[4];
    unpackRgbaBytes(src[y0 * stride + x0], p00);
    unpackRgbaBytes(src[y0 * stride + x1], p10);
    unpackRgbaBytes(src[y1 * stride + x0], p01);
    unpackRgbaBytes(src[y1 * stride + x1], p11);

    const float w00 = (1.0f - tx) * (1.0f - ty);
    const float w10 = tx * (1.0f - ty);
    const float w01 = (1.0f - tx) * ty;
    const float w11 = tx * ty;
    for (int c = 0; c < 4; ++c) {
        out[c] = p00[c] * w00 + p10[c] * w10 + p01[c] * w01 + p11[c] * w11;
    }
}

// Hachage déterministe 2D -> [-1, +1] pour le grain reproductible au rejeu.
float hashNoise2D(int x, int y) noexcept {
    std::uint32_t h = static_cast<std::uint32_t>(x) * 374761393u +
                      static_cast<std::uint32_t>(y) * 668265263u + 0x9E3779B9u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= (h >> 16);
    // [0, 1] -> [-1, +1]
    return static_cast<float>(h & 0xFFFFu) * (2.0f / 65535.0f) - 1.0f;
}

void copyRegion(const std::uint32_t* src, int srcStride, std::uint32_t* dst, int dstStride, int w, int h) noexcept {
    for (int y = 0; y < h; ++y) {
        std::memcpy(dst + y * dstStride, src + y * srcStride, static_cast<std::size_t>(w) * 4u);
    }
}

} // namespace

es_adjust_v2 makeDefaultAdjustV2() noexcept {
    es_adjust_v2 a{};
    a.struct_size = sizeof(es_adjust_v2);
    for (int i = 0; i < 256; ++i) {
        const auto v = static_cast<std::uint8_t>(i);
        a.curves_luma[i] = v;
        a.curves_r[i] = v;
        a.curves_g[i] = v;
        a.curves_b[i] = v;
    }
    return a;
}

bool isAdjustV2Identity(const es_adjust_v2& a) noexcept {
    if (a.hue_deg != 0.0f || a.saturation != 0.0f || a.lightness != 0.0f ||
        a.contrast != 0.0f || a.blur_px > 0.05f ||
        a.motion_blur_px > 0.5f || a.radial_blur_px > 0.5f ||
        a.sharpen_amount > 0.001f || a.grain_amount > 0.0001f ||
        a.halftone_px > 0.5f || a.gradient_map_enabled != 0) {
        return false;
    }
    for (int i = 0; i < 3; ++i) {
        if (a.bal_shadows[i] != 0.0f || a.bal_midtones[i] != 0.0f || a.bal_highlights[i] != 0.0f) {
            return false;
        }
    }
    return isIdentityLut(a.curves_luma) && isIdentityLut(a.curves_r) &&
           isIdentityLut(a.curves_g) && isIdentityLut(a.curves_b);
}

AdjustV2Record adjustV2FromC(const es_adjust_v2& c, std::uint32_t layerId) noexcept {
    AdjustV2Record r;
    r.layerId = layerId;
    r.hueDeg = std::clamp(c.hue_deg, -180.0f, 180.0f);
    r.saturation = std::clamp(c.saturation, -100.0f, 100.0f);
    r.lightness = std::clamp(c.lightness, -100.0f, 100.0f);
    r.contrast = std::clamp(c.contrast, -100.0f, 100.0f);
    r.blurPx = std::clamp(c.blur_px, 0.0f, 50.0f);
    std::memcpy(r.curvesLuma.data(), c.curves_luma, 256);
    std::memcpy(r.curvesR.data(), c.curves_r, 256);
    std::memcpy(r.curvesG.data(), c.curves_g, 256);
    std::memcpy(r.curvesB.data(), c.curves_b, 256);
    for (int i = 0; i < 3; ++i) {
        r.balShadows[i] = std::clamp(c.bal_shadows[i], -1.0f, 1.0f);
        r.balMidtones[i] = std::clamp(c.bal_midtones[i], -1.0f, 1.0f);
        r.balHighlights[i] = std::clamp(c.bal_highlights[i], -1.0f, 1.0f);
    }
    r.gradientMapEnabled = (c.gradient_map_enabled != 0);
    r.gradColor0 = c.grad_color0;
    r.gradColor1 = c.grad_color1;
    r.motionBlurPx = std::max(0.0f, c.motion_blur_px);
    r.motionAngleDeg = c.motion_angle_deg;
    r.radialBlurPx = std::max(0.0f, c.radial_blur_px);
    r.radialCx = c.radial_cx;
    r.radialCy = c.radial_cy;
    r.sharpenAmount = std::max(0.0f, c.sharpen_amount);
    r.grainAmount = std::clamp(c.grain_amount, 0.0f, 1.0f);
    r.halftonePx = std::max(0.0f, c.halftone_px);
    return r;
}

es_adjust_v2 adjustV2ToC(const AdjustV2Record& rec) noexcept {
    es_adjust_v2 c{};
    c.struct_size = sizeof(es_adjust_v2);
    c.hue_deg = rec.hueDeg;
    c.saturation = rec.saturation;
    c.lightness = rec.lightness;
    c.contrast = rec.contrast;
    c.blur_px = rec.blurPx;
    std::memcpy(c.curves_luma, rec.curvesLuma.data(), 256);
    std::memcpy(c.curves_r, rec.curvesR.data(), 256);
    std::memcpy(c.curves_g, rec.curvesG.data(), 256);
    std::memcpy(c.curves_b, rec.curvesB.data(), 256);
    for (int i = 0; i < 3; ++i) {
        c.bal_shadows[i] = rec.balShadows[i];
        c.bal_midtones[i] = rec.balMidtones[i];
        c.bal_highlights[i] = rec.balHighlights[i];
    }
    c.gradient_map_enabled = rec.gradientMapEnabled ? 1 : 0;
    c.grad_color0 = rec.gradColor0;
    c.grad_color1 = rec.gradColor1;
    c.motion_blur_px = rec.motionBlurPx;
    c.motion_angle_deg = rec.motionAngleDeg;
    c.radial_blur_px = rec.radialBlurPx;
    c.radial_cx = rec.radialCx;
    c.radial_cy = rec.radialCy;
    c.sharpen_amount = rec.sharpenAmount;
    c.grain_amount = rec.grainAmount;
    c.halftone_px = rec.halftonePx;
    return c;
}

void applyGaussianBlurRgba(const std::uint32_t* src, std::uint32_t* dst, int w, int h,
                           int srcStride, int dstStride, float blurPx, bool alphaLock) {
    if (!src || !dst || w <= 0 || h <= 0) {
        return;
    }
    const float sigma = std::clamp(blurPx, 0.0f, 50.0f) * 0.5f;
    if (sigma <= 0.05f) {
        if (src != dst || srcStride != dstStride) {
            copyRegion(src, srcStride, dst, dstStride, w, h);
        }
        return;
    }
    const int radius = std::clamp(static_cast<int>(std::ceil(3.0f * sigma)), 1, 75);
    std::vector<float> kernel(static_cast<std::size_t>(2 * radius + 1));
    float kSum = 0.0f;
    const float inv2s2 = 1.0f / (2.0f * sigma * sigma);
    for (int i = -radius; i <= radius; ++i) {
        const float wt = std::exp(-static_cast<float>(i * i) * inv2s2);
        kernel[static_cast<std::size_t>(i + radius)] = wt;
        kSum += wt;
    }
    for (float& wt : kernel) {
        wt /= kSum;
    }

    const std::size_t nPix = static_cast<std::size_t>(w) * static_cast<std::size_t>(h);
    std::vector<float> tmp(nPix * 4u);

    // Passe horizontale
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            float sr = 0.0f, sg = 0.0f, sb = 0.0f, sa = 0.0f;
            for (int k = -radius; k <= radius; ++k) {
                const int sx = std::clamp(x + k, 0, w - 1);
                std::uint8_t p[4];
                unpackRgbaBytes(src[y * srcStride + sx], p);
                const float wt = kernel[static_cast<std::size_t>(k + radius)];
                sr += p[0] * wt;
                sg += p[1] * wt;
                sb += p[2] * wt;
                sa += p[3] * wt;
            }
            const std::size_t di = (static_cast<std::size_t>(y) * w + x) * 4u;
            tmp[di + 0] = sr;
            tmp[di + 1] = sg;
            tmp[di + 2] = sb;
            tmp[di + 3] = sa;
        }
    }

    // Passe verticale
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            float sr = 0.0f, sg = 0.0f, sb = 0.0f, sa = 0.0f;
            for (int k = -radius; k <= radius; ++k) {
                const int sy = std::clamp(y + k, 0, h - 1);
                const std::size_t si = (static_cast<std::size_t>(sy) * w + x) * 4u;
                const float wt = kernel[static_cast<std::size_t>(k + radius)];
                sr += tmp[si + 0] * wt;
                sg += tmp[si + 1] * wt;
                sb += tmp[si + 2] * wt;
                sa += tmp[si + 3] * wt;
            }
            std::uint8_t orig[4];
            unpackRgbaBytes(src[y * srcStride + x], orig);
            std::uint8_t out[4];
            out[0] = roundClampU8(sr);
            out[1] = roundClampU8(sg);
            out[2] = roundClampU8(sb);
            out[3] = alphaLock ? orig[3] : roundClampU8(sa);
            dst[y * dstStride + x] = packRgbaBytes(out);
        }
    }
}

void applyMotionBlurRgba(const std::uint32_t* src, std::uint32_t* dst, int w, int h,
                         int srcStride, int dstStride, float lengthPx, float angleDeg,
                         bool alphaLock) {
    if (!src || !dst || w <= 0 || h <= 0) {
        return;
    }
    const float len = std::clamp(lengthPx, 0.0f, 100.0f);
    if (len <= 0.5f) {
        if (src != dst || srcStride != dstStride) {
            copyRegion(src, srcStride, dst, dstStride, w, h);
        }
        return;
    }
    const std::vector<std::uint32_t> ownedSrc = [&]() {
        std::vector<std::uint32_t> v;
        if (src == dst) {
            v.resize(static_cast<std::size_t>(w) * h);
            copyRegion(src, srcStride, v.data(), w, w, h);
        }
        return v;
    }();
    const std::uint32_t* sPtr = ownedSrc.empty() ? src : ownedSrc.data();
    const int sStride = ownedSrc.empty() ? srcStride : w;

    const float rad = angleDeg * (kPi / 180.0f);
    const float dx = std::cos(rad);
    const float dy = std::sin(rad);
    const int halfSteps = std::clamp(static_cast<int>(std::ceil(len * 0.5f)), 1, 64);
    const float invCount = 1.0f / static_cast<float>(2 * halfSteps + 1);
    const float stepLen = (len * 0.5f) / static_cast<float>(halfSteps);

    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            float acc[4] = {0.0f, 0.0f, 0.0f, 0.0f};
            for (int k = -halfSteps; k <= halfSteps; ++k) {
                const float sx = static_cast<float>(x) + dx * (static_cast<float>(k) * stepLen);
                const float sy = static_cast<float>(y) + dy * (static_cast<float>(k) * stepLen);
                float sample[4];
                sampleBilinearPremul(sPtr, w, h, sStride, sx, sy, sample);
                for (int c = 0; c < 4; ++c) {
                    acc[c] += sample[c];
                }
            }
            std::uint8_t orig[4];
            unpackRgbaBytes(sPtr[y * sStride + x], orig);
            std::uint8_t out[4];
            out[0] = roundClampU8(acc[0] * invCount);
            out[1] = roundClampU8(acc[1] * invCount);
            out[2] = roundClampU8(acc[2] * invCount);
            out[3] = alphaLock ? orig[3] : roundClampU8(acc[3] * invCount);
            dst[y * dstStride + x] = packRgbaBytes(out);
        }
    }
}

void applyRadialBlurRgba(const std::uint32_t* src, std::uint32_t* dst, int w, int h,
                         int srcStride, int dstStride, int originX, int originY,
                         float amountPx, float cx, float cy, bool alphaLock) {
    if (!src || !dst || w <= 0 || h <= 0) {
        return;
    }
    const float amount = std::clamp(amountPx, 0.0f, 100.0f);
    if (amount <= 0.5f) {
        if (src != dst || srcStride != dstStride) {
            copyRegion(src, srcStride, dst, dstStride, w, h);
        }
        return;
    }
    const std::vector<std::uint32_t> ownedSrc = [&]() {
        std::vector<std::uint32_t> v;
        if (src == dst) {
            v.resize(static_cast<std::size_t>(w) * h);
            copyRegion(src, srcStride, v.data(), w, w, h);
        }
        return v;
    }();
    const std::uint32_t* sPtr = ownedSrc.empty() ? src : ownedSrc.data();
    const int sStride = ownedSrc.empty() ? srcStride : w;

    constexpr int kHalfSteps = 7; // 15 échantillons
    constexpr float kInvCount = 1.0f / static_cast<float>(2 * kHalfSteps + 1);

    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const float px = static_cast<float>(originX + x) + 0.5f;
            const float py = static_cast<float>(originY + y) + 0.5f;
            const float vx = px - cx;
            const float vy = py - cy;
            const float dist = std::hypot(vx, vy);
            if (dist < 1e-4f) {
                dst[y * dstStride + x] = sPtr[y * sStride + x];
                continue;
            }
            const float dirX = vx / dist;
            const float dirY = vy / dist;
            const float halfLen = amount * 0.5f * std::min(1.0f, dist / 256.0f);
            const float step = halfLen / static_cast<float>(kHalfSteps);

            float acc[4] = {0.0f, 0.0f, 0.0f, 0.0f};
            for (int k = -kHalfSteps; k <= kHalfSteps; ++k) {
                const float sx = static_cast<float>(x) + dirX * (static_cast<float>(k) * step);
                const float sy = static_cast<float>(y) + dirY * (static_cast<float>(k) * step);
                float sample[4];
                sampleBilinearPremul(sPtr, w, h, sStride, sx, sy, sample);
                for (int c = 0; c < 4; ++c) {
                    acc[c] += sample[c];
                }
            }
            std::uint8_t orig[4];
            unpackRgbaBytes(sPtr[y * sStride + x], orig);
            std::uint8_t out[4];
            out[0] = roundClampU8(acc[0] * kInvCount);
            out[1] = roundClampU8(acc[1] * kInvCount);
            out[2] = roundClampU8(acc[2] * kInvCount);
            out[3] = alphaLock ? orig[3] : roundClampU8(acc[3] * kInvCount);
            dst[y * dstStride + x] = packRgbaBytes(out);
        }
    }
}

void applySharpenRgba(const std::uint32_t* src, std::uint32_t* dst, int w, int h,
                      int srcStride, int dstStride, float amount, bool alphaLock) {
    if (!src || !dst || w <= 0 || h <= 0) {
        return;
    }
    if (amount <= 0.001f) {
        if (src != dst || srcStride != dstStride) {
            copyRegion(src, srcStride, dst, dstStride, w, h);
        }
        return;
    }
    const std::vector<std::uint32_t> ownedSrc = [&]() {
        std::vector<std::uint32_t> v;
        if (src == dst) {
            v.resize(static_cast<std::size_t>(w) * h);
            copyRegion(src, srcStride, v.data(), w, w, h);
        }
        return v;
    }();
    const std::uint32_t* sPtr = ownedSrc.empty() ? src : ownedSrc.data();
    const int sStride = ownedSrc.empty() ? srcStride : w;
    const float k = std::clamp(amount, 0.0f, 5.0f);

    static constexpr int kWeights[3][3] = {
        {1, 2, 1},
        {2, 4, 2},
        {1, 2, 1},
    };

    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            float blur[3] = {0.0f, 0.0f, 0.0f};
            for (int dy = -1; dy <= 1; ++dy) {
                const int sy = std::clamp(y + dy, 0, h - 1);
                for (int dx = -1; dx <= 1; ++dx) {
                    const int sx = std::clamp(x + dx, 0, w - 1);
                    std::uint8_t p[4];
                    unpackRgbaBytes(sPtr[sy * sStride + sx], p);
                    const float wt = static_cast<float>(kWeights[dy + 1][dx + 1]) / 16.0f;
                    blur[0] += p[0] * wt;
                    blur[1] += p[1] * wt;
                    blur[2] += p[2] * wt;
                }
            }
            std::uint8_t orig[4];
            unpackRgbaBytes(sPtr[y * sStride + x], orig);
            const float maxRgb = alphaLock ? static_cast<float>(orig[3]) : 255.0f;
            std::uint8_t out[4];
            for (int c = 0; c < 3; ++c) {
                const float v = static_cast<float>(orig[c]) + k * (static_cast<float>(orig[c]) - blur[c]);
                out[c] = static_cast<std::uint8_t>(std::clamp(std::lround(v), 0L, static_cast<long>(maxRgb)));
            }
            out[3] = orig[3];
            dst[y * dstStride + x] = packRgbaBytes(out);
        }
    }
}

void applyHalftoneRgba(const std::uint32_t* src, std::uint32_t* dst, int w, int h,
                       int srcStride, int dstStride, int originX, int originY, float cellPx) {
    if (!src || !dst || w <= 0 || h <= 0) {
        return;
    }
    if (cellPx <= 0.5f) {
        if (src != dst || srcStride != dstStride) {
            copyRegion(src, srcStride, dst, dstStride, w, h);
        }
        return;
    }
    const float cell = std::clamp(cellPx, 1.0f, 64.0f);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            std::uint8_t premul[4];
            unpackRgbaBytes(src[y * srcStride + x], premul);
            const std::uint8_t a = premul[3];
            if (a == 0u) {
                dst[y * dstStride + x] = 0u;
                continue;
            }
            std::uint8_t straight[4];
            formats::premulToStraight(premul, straight);
            const float luma = (0.2126f * straight[0] + 0.7152f * straight[1] + 0.0722f * straight[2]) / 255.0f;

            const float px = static_cast<float>(originX + x) + 0.5f;
            const float py = static_cast<float>(originY + y) + 0.5f;
            const float u = (px - std::floor(px / cell) * cell) / cell - 0.5f;
            const float v = (py - std::floor(py / cell) * cell) / cell - 0.5f;
            const float dist = std::hypot(u, v) * 1.41421356f; // normalisé sur [0, 1]
            const float dot = std::clamp((luma - dist) * cell * 0.5f + 0.5f, 0.0f, 1.0f);
            const std::uint8_t val = roundClampU8(dot * 255.0f);

            straight[0] = val;
            straight[1] = val;
            straight[2] = val;
            std::uint8_t out[4];
            formats::straightToPremul(straight, out);
            dst[y * dstStride + x] = packRgbaBytes(out);
        }
    }
}

void applyAdjustV2Tile(std::uint32_t* rgba, int w, int h, const es_adjust_v2& adj,
                       const std::uint8_t* selMask, int stride) {
    applyAdjustV2Region(rgba, w, h, w, 0, 0, adj, selMask, stride > 0 ? stride : w, false);
}

void applyAdjustV2Region(std::uint32_t* rgba, int w, int h, int rgbaStridePixels,
                         int originX, int originY, const es_adjust_v2& adj,
                         const std::uint8_t* selMask, int maskStride, bool alphaLock) {
    if (!rgba || w <= 0 || h <= 0 || rgbaStridePixels < w || isAdjustV2Identity(adj)) {
        return;
    }
    const int effMaskStride = (maskStride > 0) ? maskStride : w;
    const std::size_t nPix = static_cast<std::size_t>(w) * static_cast<std::size_t>(h);

    // Sauvegarde d'origine si sélection partielle (ou pour fondu final par couverture).
    std::vector<std::uint32_t> origBuf;
    if (selMask != nullptr) {
        origBuf.resize(nPix);
        copyRegion(rgba, rgbaStridePixels, origBuf.data(), w, w, h);
    }

    // 1. Filtres spatiaux (sur RGBA8 prémultiplié)
    if (adj.blur_px > 0.05f) {
        applyGaussianBlurRgba(rgba, rgba, w, h, rgbaStridePixels, rgbaStridePixels, adj.blur_px, alphaLock);
    }
    if (adj.motion_blur_px > 0.5f) {
        applyMotionBlurRgba(rgba, rgba, w, h, rgbaStridePixels, rgbaStridePixels,
                            adj.motion_blur_px, adj.motion_angle_deg, alphaLock);
    }
    if (adj.radial_blur_px > 0.5f) {
        applyRadialBlurRgba(rgba, rgba, w, h, rgbaStridePixels, rgbaStridePixels,
                            originX, originY, adj.radial_blur_px, adj.radial_cx, adj.radial_cy, alphaLock);
    }
    if (adj.sharpen_amount > 0.001f) {
        applySharpenRgba(rgba, rgba, w, h, rgbaStridePixels, rgbaStridePixels, adj.sharpen_amount, alphaLock);
    }

    // 2. Réglages chromatiques par pixel
    const bool hasHsl = (adj.hue_deg != 0.0f || adj.saturation != 0.0f);
    const bool hasLightness = (adj.lightness != 0.0f);
    const bool hasContrast = (adj.contrast != 0.0f);
    const bool hasCurvesRgb = !isIdentityLut(adj.curves_r) || !isIdentityLut(adj.curves_g) || !isIdentityLut(adj.curves_b);
    const bool hasCurvesLuma = !isIdentityLut(adj.curves_luma);
    const bool hasBalance = (adj.bal_shadows[0] != 0.0f || adj.bal_shadows[1] != 0.0f || adj.bal_shadows[2] != 0.0f ||
                             adj.bal_midtones[0] != 0.0f || adj.bal_midtones[1] != 0.0f || adj.bal_midtones[2] != 0.0f ||
                             adj.bal_highlights[0] != 0.0f || adj.bal_highlights[1] != 0.0f || adj.bal_highlights[2] != 0.0f);
    const bool hasGradMap = (adj.gradient_map_enabled != 0);
    const bool hasGrain = (adj.grain_amount > 0.0001f);

    const float gradR0 = static_cast<float>((adj.grad_color0 >> 16) & 0xFFu) / 255.0f;
    const float gradG0 = static_cast<float>((adj.grad_color0 >> 8) & 0xFFu) / 255.0f;
    const float gradB0 = static_cast<float>(adj.grad_color0 & 0xFFu) / 255.0f;
    const float gradR1 = static_cast<float>((adj.grad_color1 >> 16) & 0xFFu) / 255.0f;
    const float gradG1 = static_cast<float>((adj.grad_color1 >> 8) & 0xFFu) / 255.0f;
    const float gradB1 = static_cast<float>(adj.grad_color1 & 0xFFu) / 255.0f;

    if (hasHsl || hasLightness || hasContrast || hasCurvesRgb || hasCurvesLuma ||
        hasBalance || hasGradMap || hasGrain) {
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                if (selMask != nullptr && selMask[y * effMaskStride + x] == 0u) {
                    continue;
                }
                std::uint8_t premul[4];
                unpackRgbaBytes(rgba[y * rgbaStridePixels + x], premul);
                const std::uint8_t a = premul[3];
                if (a == 0u) {
                    continue;
                }
                std::uint8_t straight[4];
                formats::premulToStraight(premul, straight);

                float r = static_cast<float>(straight[0]) / 255.0f;
                float g = static_cast<float>(straight[1]) / 255.0f;
                float b = static_cast<float>(straight[2]) / 255.0f;

                if (hasHsl) {
                    float hh = 0.0f, ss = 0.0f, ll = 0.0f;
                    rgbToHsl(r, g, b, hh, ss, ll);
                    hh = std::fmod(hh + adj.hue_deg / 360.0f, 1.0f);
                    if (hh < 0.0f) hh += 1.0f;
                    const float satFactor = adj.saturation / 100.0f;
                    if (satFactor < 0.0f) {
                        ss *= (1.0f + satFactor);
                    } else {
                        ss = ss + (1.0f - ss) * satFactor;
                    }
                    ss = std::clamp(ss, 0.0f, 1.0f);
                    hslToRgb(hh, ss, ll, r, g, b);
                }

                if (hasLightness) {
                    const float lv = adj.lightness / 100.0f;
                    auto softLight = [lv](float c) noexcept -> float {
                        return (lv > 0.0f) ? (c + (1.0f - c) * lv * 0.65f) : (c * (1.0f + lv * 0.85f));
                    };
                    r = softLight(r);
                    g = softLight(g);
                    b = softLight(b);
                }

                if (hasContrast) {
                    const float cf = 1.0f + (adj.contrast / 100.0f);
                    const float factor = (cf <= 0.0f) ? 0.0f : (cf * cf);
                    r = 0.5f + (r - 0.5f) * factor;
                    g = 0.5f + (g - 0.5f) * factor;
                    b = 0.5f + (b - 0.5f) * factor;
                }

                if (hasCurvesRgb) {
                    r = static_cast<float>(adj.curves_r[roundClampU8(r * 255.0f)]) / 255.0f;
                    g = static_cast<float>(adj.curves_g[roundClampU8(g * 255.0f)]) / 255.0f;
                    b = static_cast<float>(adj.curves_b[roundClampU8(b * 255.0f)]) / 255.0f;
                }

                if (hasCurvesLuma) {
                    const int luma = static_cast<int>(
                        roundClampU8((0.2126f * r + 0.7152f * g + 0.0722f * b) * 255.0f));
                    const int target = adj.curves_luma[luma];
                    if (target != luma) {
                        const float delta = static_cast<float>(target - luma) / 255.0f;
                        r = std::clamp(r + delta, 0.0f, 1.0f);
                        g = std::clamp(g + delta, 0.0f, 1.0f);
                        b = std::clamp(b + delta, 0.0f, 1.0f);
                    }
                }

                if (hasBalance) {
                    const float luma = std::clamp(0.2126f * r + 0.7152f * g + 0.0722f * b, 0.0f, 1.0f);
                    const float wS = std::clamp(1.0f - luma * 2.0f, 0.0f, 1.0f);
                    const float wH = std::clamp(luma * 2.0f - 1.0f, 0.0f, 1.0f);
                    const float wM = 1.0f - std::abs(2.0f * luma - 1.0f);
                    r = std::clamp(r + (wS * adj.bal_shadows[0] + wM * adj.bal_midtones[0] + wH * adj.bal_highlights[0]) * 0.5f, 0.0f, 1.0f);
                    g = std::clamp(g + (wS * adj.bal_shadows[1] + wM * adj.bal_midtones[1] + wH * adj.bal_highlights[1]) * 0.5f, 0.0f, 1.0f);
                    b = std::clamp(b + (wS * adj.bal_shadows[2] + wM * adj.bal_midtones[2] + wH * adj.bal_highlights[2]) * 0.5f, 0.0f, 1.0f);
                }

                if (hasGradMap) {
                    const float luma = std::clamp(0.2126f * r + 0.7152f * g + 0.0722f * b, 0.0f, 1.0f);
                    r = gradR0 + (gradR1 - gradR0) * luma;
                    g = gradG0 + (gradG1 - gradG0) * luma;
                    b = gradB0 + (gradB1 - gradB0) * luma;
                }

                if (hasGrain) {
                    const float n = hashNoise2D(originX + x, originY + y) * std::clamp(adj.grain_amount, 0.0f, 1.0f) * 0.35f;
                    r = std::clamp(r + n, 0.0f, 1.0f);
                    g = std::clamp(g + n, 0.0f, 1.0f);
                    b = std::clamp(b + n, 0.0f, 1.0f);
                }

                straight[0] = roundClampU8(r * 255.0f);
                straight[1] = roundClampU8(g * 255.0f);
                straight[2] = roundClampU8(b * 255.0f);
                formats::straightToPremul(straight, premul);
                rgba[y * rgbaStridePixels + x] = packRgbaBytes(premul);
            }
        }
    }

    // 3. Trame demi-teintes
    if (adj.halftone_px > 0.5f) {
        applyHalftoneRgba(rgba, rgba, w, h, rgbaStridePixels, rgbaStridePixels,
                          originX, originY, adj.halftone_px);
    }

    // 4. Pondération par la sélection
    if (selMask != nullptr) {
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                const std::uint8_t cov = selMask[y * effMaskStride + x];
                if (cov == 255u) {
                    continue;
                }
                if (cov == 0u) {
                    rgba[y * rgbaStridePixels + x] = origBuf[static_cast<std::size_t>(y) * w + x];
                    continue;
                }
                std::uint8_t p0[4], p1[4], out[4];
                unpackRgbaBytes(origBuf[static_cast<std::size_t>(y) * w + x], p0);
                unpackRgbaBytes(rgba[y * rgbaStridePixels + x], p1);
                for (int c = 0; c < 4; ++c) {
                    const int v0 = p0[c];
                    const int v1 = p1[c];
                    out[c] = static_cast<std::uint8_t>(v0 + ((v1 - v0) * cov + 127) / 255);
                }
                rgba[y * rgbaStridePixels + x] = packRgbaBytes(out);
            }
        }
    }
}

} // namespace esquisse
