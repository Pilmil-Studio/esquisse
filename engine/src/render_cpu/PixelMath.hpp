#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

#include "core/RenderBackend.hpp"
#include "tiles/TileConstants.hpp"

namespace esquisse::pixel_math {

/// Produit entier 8 bits avec arrondi au plus proche : (a * b + 127) / 255.
inline constexpr std::uint8_t mul255(std::uint8_t a, std::uint8_t b) noexcept {
    return static_cast<std::uint8_t>(
        (static_cast<std::uint32_t>(a) * static_cast<std::uint32_t>(b) + 127u) / 255u);
}

// --- Masque humide 16 bits (0..65535) ---
inline constexpr std::uint16_t mul65535(std::uint16_t a, std::uint16_t b) noexcept {
    return static_cast<std::uint16_t>((static_cast<std::uint32_t>(a) * b + 32767u) / 65535u);
}

inline std::uint16_t floatToU16(float v) noexcept {
    const float c = v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
    return static_cast<std::uint16_t>(c * 65535.0f + 0.5f);
}

// 0..65535 → 0..255 avec arrondi au plus proche.
inline constexpr std::uint8_t wetToByte(std::uint16_t w) noexcept {
    return static_cast<std::uint8_t>((static_cast<std::uint32_t>(w) + 128u) / 257u);
}

/// Convertit un flottant [0, 1] en octet [0, 255] avec arrondi au plus proche.
inline std::uint8_t floatToByte(float v) noexcept {
    const float clamped = std::clamp(v, 0.0f, 1.0f);
    return static_cast<std::uint8_t>(clamped * 255.0f + 0.5f);
}

/// Écrête une somme entière sur [0, 255].
inline constexpr std::uint8_t clampByte(std::uint32_t v) noexcept {
    return static_cast<std::uint8_t>(v > 255u ? 255u : v);
}

inline constexpr std::uint8_t div255Rounded(std::int32_t num) noexcept {
    if (num <= 0) {
        return 0;
    }
    const std::uint32_t q = static_cast<std::uint32_t>((num + 127) / 255);
    return clampByte(q);
}

/// Fusion source-over en RGBA8 prémultiplié : dst = src + dst * (1 - src.a).
inline void blendSourceOver(std::uint8_t* dst, std::uint8_t sr, std::uint8_t sg,
                            std::uint8_t sb, std::uint8_t sa) noexcept {
    const std::uint8_t invA = static_cast<std::uint8_t>(255u - sa);
    dst[0] = clampByte(static_cast<std::uint32_t>(sr) + mul255(dst[0], invA));
    dst[1] = clampByte(static_cast<std::uint32_t>(sg) + mul255(dst[1], invA));
    dst[2] = clampByte(static_cast<std::uint32_t>(sb) + mul255(dst[2], invA));
    dst[3] = clampByte(static_cast<std::uint32_t>(sa) + mul255(dst[3], invA));
}

/// Fusion source-over avec verrou alpha : RGB = src.rgb * dst.a + dst.rgb * (1 - src.a), alpha inchangé.
inline void blendSourceOverAlphaLock(std::uint8_t* dst, std::uint8_t sr, std::uint8_t sg,
                                     std::uint8_t sb, std::uint8_t sa) noexcept {
    const std::uint8_t da = dst[3];
    if (da == 0) {
        return;
    }
    const std::uint8_t invA = static_cast<std::uint8_t>(255u - sa);
    dst[0] = clampByte(static_cast<std::uint32_t>(mul255(sr, da)) + mul255(dst[0], invA));
    dst[1] = clampByte(static_cast<std::uint32_t>(mul255(sg, da)) + mul255(dst[1], invA));
    dst[2] = clampByte(static_cast<std::uint32_t>(mul255(sb, da)) + mul255(dst[2], invA));
}

/// Gomme (destination-out) en RGBA8 prémultiplié : dst = dst * (1 - eraserAlpha).
inline void blendErase(std::uint8_t* dst, std::uint8_t eraserAlpha) noexcept {
    const std::uint8_t invA = static_cast<std::uint8_t>(255u - eraserAlpha);
    dst[0] = mul255(dst[0], invA);
    dst[1] = mul255(dst[1], invA);
    dst[2] = mul255(dst[2], invA);
    dst[3] = mul255(dst[3], invA);
}

/// Fusion Multiply en RGBA8 prémultiplié :
/// Cr = Cs*Cb + Cs*(1 - ab) + Cb*(1 - as), ar = as + ab - as*ab.
inline void blendMultiply(std::uint8_t* dst, std::uint8_t sr, std::uint8_t sg,
                          std::uint8_t sb, std::uint8_t sa) noexcept {
    const std::uint8_t da = dst[3];
    const std::uint8_t invSa = static_cast<std::uint8_t>(255u - sa);
    const std::uint8_t invDa = static_cast<std::uint8_t>(255u - da);
    const std::uint8_t src[3] = {sr, sg, sb};
    for (int c = 0; c < 3; ++c) {
        const std::uint32_t sum = static_cast<std::uint32_t>(mul255(src[c], dst[c])) +
                                  static_cast<std::uint32_t>(mul255(src[c], invDa)) +
                                  static_cast<std::uint32_t>(mul255(dst[c], invSa));
        dst[c] = clampByte(sum);
    }
    const std::uint32_t alphaSum =
        static_cast<std::uint32_t>(sa) + static_cast<std::uint32_t>(da) - mul255(sa, da);
    dst[3] = clampByte(alphaSum);
}

/// Fusion Screen (Superposition) en RGBA8 prémultiplié :
/// Cr = Cs + Cb - Cs*Cb, ar = as + ab - as*ab.
inline void blendScreen(std::uint8_t* dst, std::uint8_t sr, std::uint8_t sg,
                        std::uint8_t sb, std::uint8_t sa) noexcept {
    const std::uint8_t da = dst[3];
    const std::uint8_t src[3] = {sr, sg, sb};
    for (int c = 0; c < 3; ++c) {
        const std::int32_t sc = src[c];
        const std::int32_t dc = dst[c];
        const std::int32_t num = 255 * (sc + dc) - sc * dc;
        dst[c] = div255Rounded(num);
    }
    const std::uint32_t alphaSum =
        static_cast<std::uint32_t>(sa) + static_cast<std::uint32_t>(da) - mul255(sa, da);
    dst[3] = clampByte(alphaSum);
}

/// Fusion Overlay (Incrustation) en RGBA8 prémultiplié (W3C Compositing Level 1).
inline void blendOverlay(std::uint8_t* dst, std::uint8_t sr, std::uint8_t sg,
                         std::uint8_t sb, std::uint8_t sa) noexcept {
    const std::int32_t da = dst[3];
    const std::int32_t sAlpha = sa;
    const std::int32_t invSa = 255 - sAlpha;
    const std::int32_t invDa = 255 - da;
    const std::uint8_t src[3] = {sr, sg, sb};
    for (int c = 0; c < 3; ++c) {
        const std::int32_t sc = src[c];
        const std::int32_t dc = dst[c];
        const std::int32_t blendTerm = (2 * dc <= da)
                                           ? (2 * sc * dc)
                                           : (sAlpha * da - 2 * (da - dc) * (sAlpha - sc));
        const std::int32_t num = blendTerm + sc * invDa + dc * invSa;
        dst[c] = div255Rounded(num);
    }
    const std::uint32_t alphaSum =
        static_cast<std::uint32_t>(sa) + static_cast<std::uint32_t>(dst[3]) - mul255(sa, dst[3]);
    dst[3] = clampByte(alphaSum);
}

/// Fusion Darken (Assombrir) en RGBA8 prémultiplié :
/// Cr = min(Cb*as, Cs*ab) + Cs*(1 - ab) + Cb*(1 - as).
inline void blendDarken(std::uint8_t* dst, std::uint8_t sr, std::uint8_t sg,
                        std::uint8_t sb, std::uint8_t sa) noexcept {
    const std::int32_t da = dst[3];
    const std::int32_t sAlpha = sa;
    const std::int32_t invSa = 255 - sAlpha;
    const std::int32_t invDa = 255 - da;
    const std::uint8_t src[3] = {sr, sg, sb};
    for (int c = 0; c < 3; ++c) {
        const std::int32_t sc = src[c];
        const std::int32_t dc = dst[c];
        const std::int32_t num = std::min(dc * sAlpha, sc * da) + sc * invDa + dc * invSa;
        dst[c] = div255Rounded(num);
    }
    const std::uint32_t alphaSum =
        static_cast<std::uint32_t>(sa) + static_cast<std::uint32_t>(dst[3]) - mul255(sa, dst[3]);
    dst[3] = clampByte(alphaSum);
}

/// Fusion Lighten (Éclaircir) en RGBA8 prémultiplié :
/// Cr = max(Cb*as, Cs*ab) + Cs*(1 - ab) + Cb*(1 - as).
inline void blendLighten(std::uint8_t* dst, std::uint8_t sr, std::uint8_t sg,
                         std::uint8_t sb, std::uint8_t sa) noexcept {
    const std::int32_t da = dst[3];
    const std::int32_t sAlpha = sa;
    const std::int32_t invSa = 255 - sAlpha;
    const std::int32_t invDa = 255 - da;
    const std::uint8_t src[3] = {sr, sg, sb};
    for (int c = 0; c < 3; ++c) {
        const std::int32_t sc = src[c];
        const std::int32_t dc = dst[c];
        const std::int32_t num = std::max(dc * sAlpha, sc * da) + sc * invDa + dc * invSa;
        dst[c] = div255Rounded(num);
    }
    const std::uint32_t alphaSum =
        static_cast<std::uint32_t>(sa) + static_cast<std::uint32_t>(dst[3]) - mul255(sa, dst[3]);
    dst[3] = clampByte(alphaSum);
}

/// Mélange pigmentaire Kubelka-Munk approché par canal en linéaire (sRGB ^ 2,2).
/// srcR/G/B sont non prémultipliés (0..255), t in [0, 1] = wet * opacité.
inline void blendPigment(std::uint8_t* dst, std::uint8_t srcR, std::uint8_t srcG,
                         std::uint8_t srcB, float t, bool alphaLock) noexcept {
    const float clampedT = std::clamp(t, 0.0f, 1.0f);
    if (clampedT <= 0.0f) {
        return;
    }
    const std::uint8_t daByte = dst[3];
    if (daByte == 0) {
        if (alphaLock) {
            return;
        }
        const std::uint8_t a = floatToByte(clampedT);
        if (a == 0) {
            return;
        }
        blendSourceOver(dst, mul255(srcR, a), mul255(srcG, a), mul255(srcB, a), a);
        return;
    }

    const float da = static_cast<float>(daByte) / 255.0f;
    const float outA = alphaLock ? da : (da + clampedT * (1.0f - da));
    const float srcSrgb[3] = {
        static_cast<float>(srcR) / 255.0f,
        static_cast<float>(srcG) / 255.0f,
        static_cast<float>(srcB) / 255.0f,
    };
    for (int c = 0; c < 3; ++c) {
        // Le dessous est quantifié en 8 bits prémultipliés : sa couleur dé-prémultipliée n'est connue qu'à
        // 0,75 / (255 * alpha) près. Si elle est dans ce bruit de la couleur du trait, c'est la même couleur : on la
        // recale dessus. Sinon le bruit des bords à faible alpha se fige en liseré quand le trait repasse.
        const float dstRaw = std::clamp((static_cast<float>(dst[c]) / 255.0f) / da, 0.0f, 1.0f);
        const float snapE = 0.75f / (255.0f * da);
        const float dstSrgb = (std::fabs(dstRaw - srcSrgb[c]) <= snapE) ? srcSrgb[c] : dstRaw;
        const float rd = std::clamp(std::pow(dstSrgb, 2.2f), 0.001f, 1.0f);
        const float rs = std::clamp(std::pow(srcSrgb[c], 2.2f), 0.001f, 1.0f);
        const float ksd = (1.0f - rd) * (1.0f - rd) / (2.0f * rd);
        const float kss = (1.0f - rs) * (1.0f - rs) / (2.0f * rs);
        const float ks = (1.0f - clampedT) * ksd + clampedT * kss;
        // Forme rationalisée de 1 + ks - sqrt(ks^2 + 2*ks) sans perte de précision.
        const float rLin = std::clamp(1.0f / (1.0f + ks + std::sqrt(ks * ks + 2.0f * ks)), 0.0f, 1.0f);
        const float rSrgb = std::pow(rLin, 1.0f / 2.2f);
        dst[c] = floatToByte(rSrgb * outA);
    }
    dst[3] = alphaLock ? daByte : floatToByte(outA);
}

/// Luminance Rec. 709 sur un pixel RGBA8 prémultiplié (alpha inchangé).
inline void toGrayscaleRec709(std::uint8_t* rgba) noexcept {
    const float y = 0.2126f * static_cast<float>(rgba[0]) +
                    0.7152f * static_cast<float>(rgba[1]) +
                    0.0722f * static_cast<float>(rgba[2]);
    const std::uint8_t yb = clampByte(static_cast<std::uint32_t>(std::max(0.0f, y + 0.5f)));
    rgba[0] = yb;
    rgba[1] = yb;
    rgba[2] = yb;
}

/// Fusion selon BlendMode sur pixels RGBA8 prémultipliés.
inline void blendMode(BlendMode mode, std::uint8_t* dst, std::uint8_t sr, std::uint8_t sg,
                      std::uint8_t sb, std::uint8_t sa) noexcept {
    switch (mode) {
    case BlendMode::Normal:
        blendSourceOver(dst, sr, sg, sb, sa);
        break;
    case BlendMode::Multiply:
        blendMultiply(dst, sr, sg, sb, sa);
        break;
    case BlendMode::Screen:
        blendScreen(dst, sr, sg, sb, sa);
        break;
    case BlendMode::Overlay:
        blendOverlay(dst, sr, sg, sb, sa);
        break;
    case BlendMode::Darken:
        blendDarken(dst, sr, sg, sb, sa);
        break;
    case BlendMode::Lighten:
        blendLighten(dst, sr, sg, sb, sa);
        break;
    }
}

/// Hachage déterministe 2D pour le grain de papier périodique 256×256.
inline float paperHash2D(int ix, int iy, int period, std::uint32_t seed) noexcept {
    const int wx = ((ix % period) + period) % period;
    const int wy = ((iy % period) + period) % period;
    std::uint32_t h = static_cast<std::uint32_t>(wx) * 374761393u +
                      static_cast<std::uint32_t>(wy) * 668265263u +
                      seed * 1442695041u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= (h >> 16);
    return static_cast<float>(h & 0xFFFFu) / 65535.0f;
}

inline float paperPeriodicValueNoise(int x, int y, int cellSize, std::uint32_t seed) noexcept {
    const int period = static_cast<int>(kTileWidth) / cellSize;
    const int gx0 = x / cellSize;
    const int gy0 = y / cellSize;
    const int gx1 = gx0 + 1;
    const int gy1 = gy0 + 1;
    const float fx = static_cast<float>(x - gx0 * cellSize) / static_cast<float>(cellSize);
    const float fy = static_cast<float>(y - gy0 * cellSize) / static_cast<float>(cellSize);
    const float sx = fx * fx * (3.0f - 2.0f * fx);
    const float sy = fy * fy * (3.0f - 2.0f * fy);

    const float v00 = paperHash2D(gx0, gy0, period, seed);
    const float v10 = paperHash2D(gx1, gy0, period, seed);
    const float v01 = paperHash2D(gx0, gy1, period, seed);
    const float v11 = paperHash2D(gx1, gy1, period, seed);
    const float ix0 = v00 + (v10 - v00) * sx;
    const float ix1 = v01 + (v11 - v01) * sx;
    return ix0 + (ix1 - ix0) * sy;
}

/// Construit la texture tuilable 256×256 R8 du grain papier.
inline std::vector<std::uint8_t> buildPaperGrainTexture() {
    std::vector<std::uint8_t> data(kTilePixels, 128);
    constexpr int kSize = static_cast<int>(kTileWidth);
    for (int y = 0; y < kSize; ++y) {
        for (int x = 0; x < kSize; ++x) {
            const float n16 = paperPeriodicValueNoise(x, y, 16, 1u);
            const float n8 = paperPeriodicValueNoise(x, y, 8, 2u);
            const float n4 = paperPeriodicValueNoise(x, y, 4, 3u);
            const float n1 = paperHash2D(x, y, kSize, 4u);
            const float v = 0.20f * n16 + 0.25f * n8 + 0.30f * n4 + 0.25f * n1;
            data[static_cast<std::size_t>(y) * kTileWidth + static_cast<std::size_t>(x)] =
                floatToByte(v);
        }
    }
    return data;
}

/// Couverture radiale de la pointe : 1 dans [0, rayon * dureté], puis smoothstep jusqu'au rayon.
inline float dabCoverage(float dist, float radius, float hardness) noexcept {
    if (radius <= 0.0f || dist >= radius) {
        return 0.0f;
    }
    const float clampedHardness = std::clamp(hardness, 0.0f, 1.0f);
    const float innerR = radius * clampedHardness;
    if (dist <= innerR) {
        return 1.0f;
    }
    const float span = radius - innerR;
    if (span <= 0.0f) {
        return 1.0f;
    }
    const float t = std::clamp((dist - innerR) / span, 0.0f, 1.0f);
    return 1.0f - (t * t * (3.0f - 2.0f * t));
}

/// Repère d'un tampon elliptique (grand axe `radius` orienté selon `angle`, petit axe `radius * aspect`).
/// Un tampon rond (aspect >= 1) garde le calcul de distance d'origine, au bit près.
struct DabFrame {
    bool round = true;
    float c = 1.0f;
    float s = 0.0f;
    float invAspect = 1.0f;
};

inline DabFrame makeDabFrame(const Dab& dab) noexcept {
    DabFrame f;
    if (dab.aspect < 1.0f) {
        f.round = false;
        f.c = std::cos(dab.angle);
        f.s = std::sin(dab.angle);
        f.invAspect = 1.0f / std::max(dab.aspect, 0.05f);
    }
    return f;
}

/// Distance au centre dans le repère du tampon, ramenée au grand axe (comparable à `radius`).
inline float dabDistance(const DabFrame& f, float dx, float dy) noexcept {
    if (f.round) {
        return std::sqrt(dx * dx + dy * dy);
    }
    const float u = dx * f.c + dy * f.s;
    const float v = (-dx * f.s + dy * f.c) * f.invAspect;
    return std::sqrt(u * u + v * v);
}

} // namespace esquisse::pixel_math
