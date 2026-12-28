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

/// Gomme « mie de pain » (ActivePaper::kneadedErase, rendue continue) : part retirée pour un grain g et une opacité de
/// gommage p. Les sommets du grain partent d'abord ; les creux ne partent qu'en appuyant.
inline float grainLift(float g, float p) noexcept {
    const float press = std::clamp(p, 0.0f, 1.0f);
    const float grain = std::clamp(g, 0.0f, 1.0f);
    const float over = std::max(0.0f, grain - std::clamp(1.0f - press * 1.15f, 0.0f, 1.0f) + 0.15f);
    const float peaks = over * (0.5f + press) * std::clamp(over / 0.15f, 0.0f, 1.0f);
    return std::clamp(std::max(0.2f * press * grain, peaks) * std::min(1.0f, press * 10.0f), 0.0f, 1.0f);
}

/// Mélange pigmentaire spectral : Kubelka-Munk sur 4 bandes [bleu, cyan-vert, jaune, rouge], entrées et sortie sRGB
/// 0..1. La base s'inverse exactement (et laisse les gris plats) ; le plancher de réflectance est compensé par un résidu,
/// si bien qu'une couleur mélangée à elle-même ne change pas. 30 % de moyenne linéaire gardent la teinte de deux
/// primaires que le seul modèle soustractif noircirait.
inline void spectralMix(const float a[3], const float b[3], float t, float out[3]) noexcept {
    const auto lin = [](float x) { return x <= 0.04045f ? x / 12.92f : std::pow((x + 0.055f) / 1.055f, 2.4f); };
    const auto up = [](const float* c, float* s) {
        s[0] = c[2];
        s[1] = 0.6f * c[1] + 0.4f * c[2];
        s[2] = 0.6f * c[1] + 0.4f * c[0];
        s[3] = c[0];
    };
    const auto down = [](const float* s, float* c) {
        c[0] = s[3];
        c[1] = 0.5f * (s[1] - 0.4f * s[0]) / 0.6f + 0.5f * (s[2] - 0.4f * s[3]) / 0.6f;
        c[2] = s[0];
    };
    float la[3], lb[3], sa[4], sb[4], sm[4], ca[3], cb[3], cm[3];
    for (int i = 0; i < 3; ++i) {
        la[i] = lin(std::clamp(a[i], 0.0f, 1.0f));
        lb[i] = lin(std::clamp(b[i], 0.0f, 1.0f));
    }
    up(la, sa);
    up(lb, sb);
    for (int i = 0; i < 4; ++i) {
        sa[i] = std::clamp(sa[i], 0.02f, 1.0f);
        sb[i] = std::clamp(sb[i], 0.02f, 1.0f);
        const float ks = (1.0f - t) * (1.0f - sa[i]) * (1.0f - sa[i]) / (2.0f * sa[i]) +
                         t * (1.0f - sb[i]) * (1.0f - sb[i]) / (2.0f * sb[i]);
        sm[i] = 1.0f / (1.0f + ks + std::sqrt(ks * ks + 2.0f * ks));
    }
    down(sa, ca);
    down(sb, cb);
    down(sm, cm);
    for (int i = 0; i < 3; ++i) {
        const float km = cm[i] + (1.0f - t) * (la[i] - ca[i]) + t * (lb[i] - cb[i]);
        const float v = std::clamp(0.3f * ((1.0f - t) * la[i] + t * lb[i]) + 0.7f * km, 0.0f, 1.0f);
        out[i] = v <= 0.0031308f ? v * 12.92f : 1.055f * std::pow(v, 1.0f / 2.4f) - 0.055f;
    }
}

/// Comme blendPigment, avec le mélange spectral.
inline void blendSpectral(std::uint8_t* dst, std::uint8_t srcR, std::uint8_t srcG, std::uint8_t srcB, float t,
                          bool alphaLock) noexcept {
    const float wa = std::clamp(t, 0.0f, 1.0f);
    const std::uint8_t daByte = dst[3];
    if (wa <= 0.0f || daByte == 0) {
        blendPigment(dst, srcR, srcG, srcB, wa, alphaLock);   // rien dessous : même dépôt que le pigment simple
        return;
    }
    const float da = static_cast<float>(daByte) / 255.0f;
    const float outA = alphaLock ? da : (da + wa * (1.0f - da));
    const float src[3] = {srcR / 255.0f, srcG / 255.0f, srcB / 255.0f};
    float under[3], mixed[3];
    for (int c = 0; c < 3; ++c) {
        const float raw = std::clamp((static_cast<float>(dst[c]) / 255.0f) / da, 0.0f, 1.0f);
        under[c] = std::fabs(raw - src[c]) <= 0.75f / (255.0f * da) ? src[c] : raw;   // voir blendPigment
    }
    spectralMix(under, src, wa, mixed);
    for (int c = 0; c < 3; ++c) dst[c] = floatToByte(mixed[c] * outA);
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

inline float blendLum(float r, float g, float b) noexcept {
    return 0.299f * r + 0.587f * g + 0.114f * b;
}

inline void blendClipColor(float& r, float& g, float& b) noexcept {
    const float l = blendLum(r, g, b);
    const float n = std::min({r, g, b});
    const float x = std::max({r, g, b});
    if (n < 0.0f && l > n) {
        const float k = l / (l - n);
        r = l + (r - l) * k;
        g = l + (g - l) * k;
        b = l + (b - l) * k;
    }
    if (x > 1.0f && x > l) {
        const float k = (1.0f - l) / (x - l);
        r = l + (r - l) * k;
        g = l + (g - l) * k;
        b = l + (b - l) * k;
    }
}

inline void blendSetLum(float& r, float& g, float& b, float l) noexcept {
    const float d = l - blendLum(r, g, b);
    r += d;
    g += d;
    b += d;
    blendClipColor(r, g, b);
}

inline float blendSat(float r, float g, float b) noexcept {
    return std::max({r, g, b}) - std::min({r, g, b});
}

inline void blendSetSat(float& r, float& g, float& b, float s) noexcept {
    float* c[3] = {&r, &g, &b};
    if (*c[0] > *c[1]) std::swap(c[0], c[1]);
    if (*c[1] > *c[2]) std::swap(c[1], c[2]);
    if (*c[0] > *c[1]) std::swap(c[0], c[1]);
    if (*c[2] > *c[0]) {
        *c[1] = ((*c[1] - *c[0]) * s) / (*c[2] - *c[0]);
        *c[2] = s;
    } else {
        *c[1] = 0.0f;
        *c[2] = 0.0f;
    }
    *c[0] = 0.0f;
}

/// Composition W3C générique sur pixels RGBA8 prémultipliés à partir d'une fonction de mélange B(cb, cs).
template <typename Fn>
inline void blendNonSep(std::uint8_t* dst, std::uint8_t sr, std::uint8_t sg,
                        std::uint8_t sb, std::uint8_t sa, Fn&& fn) noexcept {
    if (sa == 0) return;
    const float da = static_cast<float>(dst[3]) / 255.0f;
    const float as = static_cast<float>(sa) / 255.0f;
    if (dst[3] == 0) {
        blendSourceOver(dst, sr, sg, sb, sa);
        return;
    }
    const float cb[3] = {
        std::clamp((static_cast<float>(dst[0]) / 255.0f) / da, 0.0f, 1.0f),
        std::clamp((static_cast<float>(dst[1]) / 255.0f) / da, 0.0f, 1.0f),
        std::clamp((static_cast<float>(dst[2]) / 255.0f) / da, 0.0f, 1.0f),
    };
    const float cs[3] = {
        std::clamp((static_cast<float>(sr) / 255.0f) / as, 0.0f, 1.0f),
        std::clamp((static_cast<float>(sg) / 255.0f) / as, 0.0f, 1.0f),
        std::clamp((static_cast<float>(sb) / 255.0f) / as, 0.0f, 1.0f),
    };
    float b[3];
    fn(cb, cs, b);
    const float outA = as + da - as * da;
    for (int i = 0; i < 3; ++i) {
        const float cr = as * da * b[i] + cs[i] * as * (1.0f - da) + cb[i] * da * (1.0f - as);
        dst[i] = floatToByte(std::clamp(cr, 0.0f, 1.0f));
    }
    dst[3] = floatToByte(std::clamp(outA, 0.0f, 1.0f));
}

inline void blendColorDodge(std::uint8_t* dst, std::uint8_t sr, std::uint8_t sg,
                            std::uint8_t sb, std::uint8_t sa) noexcept {
    blendNonSep(dst, sr, sg, sb, sa, [](const float cb[3], const float cs[3], float b[3]) {
        for (int i = 0; i < 3; ++i) {
            if (cb[i] <= 0.0f) b[i] = 0.0f;
            else if (cs[i] >= 1.0f) b[i] = 1.0f;
            else b[i] = std::min(1.0f, cb[i] / (1.0f - cs[i]));
        }
    });
}

inline void blendAdd(std::uint8_t* dst, std::uint8_t sr, std::uint8_t sg,
                     std::uint8_t sb, std::uint8_t sa) noexcept {
    dst[0] = clampByte(static_cast<std::uint32_t>(dst[0]) + sr);
    dst[1] = clampByte(static_cast<std::uint32_t>(dst[1]) + sg);
    dst[2] = clampByte(static_cast<std::uint32_t>(dst[2]) + sb);
    const std::uint32_t alphaSum =
        static_cast<std::uint32_t>(sa) + static_cast<std::uint32_t>(dst[3]) - mul255(sa, dst[3]);
    dst[3] = clampByte(alphaSum);
}

inline void blendSoftLight(std::uint8_t* dst, std::uint8_t sr, std::uint8_t sg,
                           std::uint8_t sb, std::uint8_t sa) noexcept {
    blendNonSep(dst, sr, sg, sb, sa, [](const float cb[3], const float cs[3], float b[3]) {
        for (int i = 0; i < 3; ++i) {
            if (cs[i] <= 0.5f) {
                b[i] = cb[i] - (1.0f - 2.0f * cs[i]) * cb[i] * (1.0f - cb[i]);
            } else {
                const float d = (cb[i] <= 0.25f)
                    ? (((16.0f * cb[i] - 12.0f) * cb[i] + 4.0f) * cb[i])
                    : std::sqrt(cb[i]);
                b[i] = cb[i] + (2.0f * cs[i] - 1.0f) * (d - cb[i]);
            }
        }
    });
}

inline void blendHue(std::uint8_t* dst, std::uint8_t sr, std::uint8_t sg,
                     std::uint8_t sb, std::uint8_t sa) noexcept {
    blendNonSep(dst, sr, sg, sb, sa, [](const float cb[3], const float cs[3], float b[3]) {
        b[0] = cs[0];
        b[1] = cs[1];
        b[2] = cs[2];
        blendSetSat(b[0], b[1], b[2], blendSat(cb[0], cb[1], cb[2]));
        blendSetLum(b[0], b[1], b[2], blendLum(cb[0], cb[1], cb[2]));
    });
}

inline void blendColor(std::uint8_t* dst, std::uint8_t sr, std::uint8_t sg,
                       std::uint8_t sb, std::uint8_t sa) noexcept {
    blendNonSep(dst, sr, sg, sb, sa, [](const float cb[3], const float cs[3], float b[3]) {
        b[0] = cs[0];
        b[1] = cs[1];
        b[2] = cs[2];
        blendSetLum(b[0], b[1], b[2], blendLum(cb[0], cb[1], cb[2]));
    });
}

/// Densité couleur + (ColorBurn, W3C) : 1 si Cb = 1, sinon 0 si Cs = 0, sinon 1 - min(1, (1 - Cb) / Cs).
/// Cb vaut exactement 1 quand le prémultiplié égale l'alpha (rapport d'entiers) ; le seuil 0,9999 tient lieu
/// d'égalité (le plus proche voisin de 1 en 8 bits est 1 - 1/255) et reste identique côté GLSL.
inline void blendColorBurn(std::uint8_t* dst, std::uint8_t sr, std::uint8_t sg,
                           std::uint8_t sb, std::uint8_t sa) noexcept {
    blendNonSep(dst, sr, sg, sb, sa, [](const float cb[3], const float cs[3], float b[3]) {
        for (int i = 0; i < 3; ++i) {
            if (cb[i] >= 0.9999f) b[i] = 1.0f;
            else if (cs[i] <= 0.0f) b[i] = 0.0f;
            else b[i] = 1.0f - std::min(1.0f, (1.0f - cb[i]) / cs[i]);
        }
    });
}

/// Lumière crue (HardLight, W3C) : Cs <= 0,5 -> Produit(Cb, 2 Cs) ; sinon Superposition(Cb, 2 Cs - 1).
inline void blendHardLight(std::uint8_t* dst, std::uint8_t sr, std::uint8_t sg,
                           std::uint8_t sb, std::uint8_t sa) noexcept {
    blendNonSep(dst, sr, sg, sb, sa, [](const float cb[3], const float cs[3], float b[3]) {
        for (int i = 0; i < 3; ++i) {
            if (cs[i] <= 0.5f) {
                b[i] = cb[i] * 2.0f * cs[i];
            } else {
                const float s2 = 2.0f * cs[i] - 1.0f;
                b[i] = cb[i] + s2 - cb[i] * s2;
            }
        }
    });
}

/// Différence (W3C) : |Cb - Cs|.
inline void blendDifference(std::uint8_t* dst, std::uint8_t sr, std::uint8_t sg,
                            std::uint8_t sb, std::uint8_t sa) noexcept {
    blendNonSep(dst, sr, sg, sb, sa, [](const float cb[3], const float cs[3], float b[3]) {
        for (int i = 0; i < 3; ++i) {
            b[i] = std::abs(cb[i] - cs[i]);
        }
    });
}

/// Exclusion (W3C) : Cb + Cs - 2 Cb Cs.
inline void blendExclusion(std::uint8_t* dst, std::uint8_t sr, std::uint8_t sg,
                           std::uint8_t sb, std::uint8_t sa) noexcept {
    blendNonSep(dst, sr, sg, sb, sa, [](const float cb[3], const float cs[3], float b[3]) {
        for (int i = 0; i < 3; ++i) {
            b[i] = cb[i] + cs[i] - 2.0f * cb[i] * cs[i];
        }
    });
}

/// Saturation (W3C) : SetLum(SetSat(Cb, Sat(Cs)), Lum(Cb)).
inline void blendSaturation(std::uint8_t* dst, std::uint8_t sr, std::uint8_t sg,
                            std::uint8_t sb, std::uint8_t sa) noexcept {
    blendNonSep(dst, sr, sg, sb, sa, [](const float cb[3], const float cs[3], float b[3]) {
        b[0] = cb[0];
        b[1] = cb[1];
        b[2] = cb[2];
        blendSetSat(b[0], b[1], b[2], blendSat(cs[0], cs[1], cs[2]));
        blendSetLum(b[0], b[1], b[2], blendLum(cb[0], cb[1], cb[2]));
    });
}

/// Luminosité (W3C) : SetLum(Cb, Lum(Cs)).
inline void blendLuminosity(std::uint8_t* dst, std::uint8_t sr, std::uint8_t sg,
                            std::uint8_t sb, std::uint8_t sa) noexcept {
    blendNonSep(dst, sr, sg, sb, sa, [](const float cb[3], const float cs[3], float b[3]) {
        b[0] = cb[0];
        b[1] = cb[1];
        b[2] = cb[2];
        blendSetLum(b[0], b[1], b[2], blendLum(cs[0], cs[1], cs[2]));
    });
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
    case BlendMode::ColorDodge:
        blendColorDodge(dst, sr, sg, sb, sa);
        break;
    case BlendMode::Add:
        blendAdd(dst, sr, sg, sb, sa);
        break;
    case BlendMode::SoftLight:
        blendSoftLight(dst, sr, sg, sb, sa);
        break;
    case BlendMode::Hue:
        blendHue(dst, sr, sg, sb, sa);
        break;
    case BlendMode::Color:
        blendColor(dst, sr, sg, sb, sa);
        break;
    case BlendMode::ColorBurn:
        blendColorBurn(dst, sr, sg, sb, sa);
        break;
    case BlendMode::HardLight:
        blendHardLight(dst, sr, sg, sb, sa);
        break;
    case BlendMode::Difference:
        blendDifference(dst, sr, sg, sb, sa);
        break;
    case BlendMode::Exclusion:
        blendExclusion(dst, sr, sg, sb, sa);
        break;
    case BlendMode::Saturation:
        blendSaturation(dst, sr, sg, sb, sa);
        break;
    case BlendMode::Luminosity:
        blendLuminosity(dst, sr, sg, sb, sa);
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
    std::uint8_t tipShape = 0;
    float radius = 1.0f;
    float c = 1.0f;
    float s = 0.0f;
    float invAspect = 1.0f;
};

inline DabFrame makeDabFrame(const Dab& dab) noexcept {
    DabFrame f;
    f.tipShape = dab.tipShape;
    f.radius = std::max(dab.radius, 0.5f);
    if (dab.aspect < 1.0f || dab.tipShape != 0u) {
        f.round = (dab.aspect >= 1.0f && dab.tipShape == 0u);
        f.c = std::cos(dab.angle);
        f.s = std::sin(dab.angle);
        f.invAspect = (dab.aspect < 1.0f) ? (1.0f / std::max(dab.aspect, 0.05f)) : 1.0f;
    }
    return f;
}

/// Distance au centre dans le repère du tampon, ramenée au grand axe (comparable à `radius`).
inline float dabDistance(const DabFrame& f, float dx, float dy) noexcept {
    if (f.round && f.tipShape == 0u) {
        return std::sqrt(dx * dx + dy * dy);
    }
    const float u = dx * f.c + dy * f.s;
    const float v = (-dx * f.s + dy * f.c) * f.invAspect;
    if (f.tipShape == 2u) { // SquarePastel
        const float box = std::max(std::fabs(u), std::fabs(v));
        const float euclid = std::sqrt(u * u + v * v);
        return box * 0.85f + euclid * 0.15f;
    }
    if (f.tipShape == 1u) { // FlatBristles : stries de poils le long de v
        const float box = std::max(std::fabs(u), std::fabs(v));
        const float stripe = 0.5f + 0.5f * std::sin((v / f.radius) * 20.0f);
        return box + stripe * f.radius * 0.25f;
    }
    if (f.tipShape == 3u) { // DryBrush : grain haute fréquence
        const float euclid = std::sqrt(u * u + v * v);
        const float n = 0.5f + 0.5f * std::sin(u * 1.7f) * std::cos(v * 2.3f);
        return euclid + n * f.radius * 0.30f;
    }
    return std::sqrt(u * u + v * v);
}

// --- Motif raccordable (0 = non, 1 = X et Y, 2 = X seul, 3 = Y seul) ------------------------------

inline constexpr bool tileWrapsX(int mode) noexcept { return mode == 1 || mode == 2; }
inline constexpr bool tileWrapsY(int mode) noexcept { return mode == 1 || mode == 3; }
inline constexpr int sanitizeTileMode(int mode) noexcept { return (mode >= 1 && mode <= 3) ? mode : 0; }

/// Indice ramené dans [0, size), y compris pour les valeurs négatives.
inline constexpr int wrapIndex(int v, int size) noexcept {
    const int m = v % size;
    return m < 0 ? m + size : m;
}

/// Ajoute à `out` les copies d'un tampon décalées d'un nombre entier de toiles qui touchent la toile, sur les axes
/// raccordés seulement (une copie, inchangée, sans raccord). `outIndex` reçoit l'indice du tampon d'origine.
inline void appendWrappedDabs(const Dab& dab, std::uint32_t index, int canvasW, int canvasH, int mode,
                              std::vector<Dab>& out, std::vector<std::uint32_t>& outIndex) {
    if (!std::isfinite(dab.x) || !std::isfinite(dab.y) || !std::isfinite(dab.radius) || dab.radius <= 0.0f ||
        canvasW <= 0 || canvasH <= 0) {
        return;
    }
    const float reach = dabBoundsRadius(dab);
    const auto span = [reach](float centre, int size, bool wraps, int& k0, int& k1) {
        k0 = 0;
        k1 = 0;
        if (wraps) {
            k0 = static_cast<int>(std::floor((centre - reach) / static_cast<float>(size)));
            k1 = static_cast<int>(std::ceil((centre + reach) / static_cast<float>(size))) - 1;
        }
    };
    int kx0 = 0, kx1 = 0, ky0 = 0, ky1 = 0;
    span(dab.x, canvasW, tileWrapsX(mode), kx0, kx1);
    span(dab.y, canvasH, tileWrapsY(mode), ky0, ky1);
    for (int ky = ky0; ky <= ky1; ++ky) {
        for (int kx = kx0; kx <= kx1; ++kx) {
            Dab copy = dab;
            copy.x -= static_cast<float>(kx) * static_cast<float>(canvasW);
            copy.y -= static_cast<float>(ky) * static_cast<float>(canvasH);
            out.push_back(copy);
            outIndex.push_back(index);
        }
    }
}

// --- Pointes image --------------------------------------------------------------------------------

inline constexpr int kMaxTipSide = 256;         // côté conservé en mémoire (64 Kio au plus par pointe)
inline constexpr int kMaxTipInputSide = 1024;   // côté accepté à l'enregistrement

struct BitmapTip {
    int w = 0;
    int h = 0;
    std::vector<std::uint8_t> alpha;
};

/// Pointe prête à l'emploi, réduite par moyenne de blocs quand un côté dépasse kMaxTipSide. La pointe couvre toujours
/// le carré du tampon : réduire un seul côté ne la déforme pas. Vide si les arguments sont invalides.
inline BitmapTip makeBitmapTip(const std::uint8_t* alpha, int w, int h) {
    BitmapTip tip;
    if (alpha == nullptr || w <= 0 || h <= 0 || w > kMaxTipInputSide || h > kMaxTipInputSide) {
        return tip;
    }
    tip.w = std::min(w, kMaxTipSide);
    tip.h = std::min(h, kMaxTipSide);
    if (tip.w == w && tip.h == h) {
        tip.alpha.assign(alpha, alpha + static_cast<std::size_t>(w) * static_cast<std::size_t>(h));
        return tip;
    }
    tip.alpha.resize(static_cast<std::size_t>(tip.w) * static_cast<std::size_t>(tip.h));
    for (int y = 0; y < tip.h; ++y) {
        const int sy0 = y * h / tip.h;
        const int sy1 = std::max(sy0 + 1, (y + 1) * h / tip.h);
        for (int x = 0; x < tip.w; ++x) {
            const int sx0 = x * w / tip.w;
            const int sx1 = std::max(sx0 + 1, (x + 1) * w / tip.w);
            std::uint32_t sum = 0;
            for (int sy = sy0; sy < sy1; ++sy) {
                for (int sx = sx0; sx < sx1; ++sx) {
                    sum += alpha[static_cast<std::size_t>(sy) * static_cast<std::size_t>(w) + static_cast<std::size_t>(sx)];
                }
            }
            const std::uint32_t n = static_cast<std::uint32_t>((sy1 - sy0) * (sx1 - sx0));
            tip.alpha[static_cast<std::size_t>(y) * static_cast<std::size_t>(tip.w) + static_cast<std::size_t>(x)] =
                static_cast<std::uint8_t>((sum + n / 2u) / n);
        }
    }
    return tip;
}

} // namespace esquisse::pixel_math
