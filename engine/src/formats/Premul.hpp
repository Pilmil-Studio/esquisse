#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <string_view>

#include "formats/FormatTypes.hpp"
#include "render_cpu/PixelMath.hpp"

namespace esquisse::formats {

/// Convertit un pixel RGBA8 prémultiplié en RGBA8 non prémultiplié (droit).
inline void premulToStraight(const std::uint8_t* premul, std::uint8_t* straight) noexcept {
    const std::uint8_t a = premul[3];
    if (a == 0) {
        straight[0] = 0;
        straight[1] = 0;
        straight[2] = 0;
        straight[3] = 0;
        return;
    }
    if (a == 255) {
        straight[0] = premul[0];
        straight[1] = premul[1];
        straight[2] = premul[2];
        straight[3] = 255;
        return;
    }
    const std::uint32_t halfA = static_cast<std::uint32_t>(a) / 2u;
    for (int c = 0; c < 3; ++c) {
        const std::uint32_t v = (static_cast<std::uint32_t>(premul[c]) * 255u + halfA) / a;
        straight[c] = static_cast<std::uint8_t>(v > 255u ? 255u : v);
    }
    straight[3] = a;
}

/// Convertit un pixel RGBA8 non prémultiplié en RGBA8 prémultiplié.
inline void straightToPremul(const std::uint8_t* straight, std::uint8_t* premul) noexcept {
    const std::uint8_t a = straight[3];
    if (a == 0) {
        premul[0] = 0;
        premul[1] = 0;
        premul[2] = 0;
        premul[3] = 0;
        return;
    }
    if (a == 255) {
        premul[0] = straight[0];
        premul[1] = straight[1];
        premul[2] = straight[2];
        premul[3] = 255;
        return;
    }
    premul[0] = pixel_math::mul255(straight[0], a);
    premul[1] = pixel_math::mul255(straight[1], a);
    premul[2] = pixel_math::mul255(straight[2], a);
    premul[3] = a;
}

/// Aplatit un pixel RGBA8 prémultiplié sur un fond opaque RGB (0xRRGGBB).
inline void flattenPremulOnRgb(const std::uint8_t* premul, std::uint32_t bgRgb,
                               std::uint8_t& outR, std::uint8_t& outG, std::uint8_t& outB) noexcept {
    const std::uint8_t bgR = static_cast<std::uint8_t>((bgRgb >> 16) & 0xFFu);
    const std::uint8_t bgG = static_cast<std::uint8_t>((bgRgb >> 8) & 0xFFu);
    const std::uint8_t bgB = static_cast<std::uint8_t>(bgRgb & 0xFFu);
    const std::uint8_t invA = static_cast<std::uint8_t>(255u - premul[3]);
    outR = pixel_math::clampByte(static_cast<std::uint32_t>(premul[0]) + pixel_math::mul255(bgR, invA));
    outG = pixel_math::clampByte(static_cast<std::uint32_t>(premul[1]) + pixel_math::mul255(bgG, invA));
    outB = pixel_math::clampByte(static_cast<std::uint32_t>(premul[2]) + pixel_math::mul255(bgB, invA));
}

/// Nom SVG / OpenRaster d'un FileBlendMode.
inline const char* oraCompositeOpName(FileBlendMode mode) noexcept {
    switch (mode) {
    case FileBlendMode::Normal: return "svg:src-over";
    case FileBlendMode::Multiply: return "svg:multiply";
    case FileBlendMode::Screen: return "svg:screen";
    case FileBlendMode::Overlay: return "svg:overlay";
    case FileBlendMode::Darken: return "svg:darken";
    case FileBlendMode::Lighten: return "svg:lighten";
    case FileBlendMode::ColorDodge: return "svg:color-dodge";
    case FileBlendMode::ColorBurn: return "svg:color-burn";
    case FileBlendMode::HardLight: return "svg:hard-light";
    case FileBlendMode::SoftLight: return "svg:soft-light";
    case FileBlendMode::Difference: return "svg:difference";
    case FileBlendMode::Exclusion: return "svg:exclusion";
    case FileBlendMode::Hue: return "svg:hue";
    case FileBlendMode::Saturation: return "svg:saturation";
    case FileBlendMode::Color: return "svg:color";
    case FileBlendMode::Luminosity: return "svg:luminosity";
    case FileBlendMode::Add: return "svg:plus";
    case FileBlendMode::PassThrough: return "svg:src-over";  // porté par `isolation`
    }
    return "svg:src-over";
}

/// Convertit un attribut `composite-op` OpenRaster en FileBlendMode (retourne false si inconnu).
inline bool fileBlendModeFromOra(std::string_view op, FileBlendMode& outMode) noexcept {
    if (op.empty() || op == "svg:src-over") {
        outMode = FileBlendMode::Normal;
        return true;
    }
    if (op == "svg:multiply") { outMode = FileBlendMode::Multiply; return true; }
    if (op == "svg:screen") { outMode = FileBlendMode::Screen; return true; }
    if (op == "svg:overlay") { outMode = FileBlendMode::Overlay; return true; }
    if (op == "svg:darken") { outMode = FileBlendMode::Darken; return true; }
    if (op == "svg:lighten") { outMode = FileBlendMode::Lighten; return true; }
    if (op == "svg:color-dodge") { outMode = FileBlendMode::ColorDodge; return true; }
    if (op == "svg:color-burn") { outMode = FileBlendMode::ColorBurn; return true; }
    if (op == "svg:hard-light") { outMode = FileBlendMode::HardLight; return true; }
    if (op == "svg:soft-light") { outMode = FileBlendMode::SoftLight; return true; }
    if (op == "svg:difference") { outMode = FileBlendMode::Difference; return true; }
    if (op == "svg:exclusion") { outMode = FileBlendMode::Exclusion; return true; }
    if (op == "svg:hue") { outMode = FileBlendMode::Hue; return true; }
    if (op == "svg:saturation") { outMode = FileBlendMode::Saturation; return true; }
    if (op == "svg:color") { outMode = FileBlendMode::Color; return true; }
    if (op == "svg:luminosity") { outMode = FileBlendMode::Luminosity; return true; }
    if (op == "svg:plus") { outMode = FileBlendMode::Add; return true; }
    outMode = FileBlendMode::Normal;
    return false;
}

/// Convertit une clé de mode PSD à 4 caractères en FileBlendMode (retourne false si inconnue).
inline bool fileBlendModeFromPsdKey(std::string_view key, FileBlendMode& outMode) noexcept {
    if (key == "norm") { outMode = FileBlendMode::Normal; return true; }
    if (key == "mul ") { outMode = FileBlendMode::Multiply; return true; }
    if (key == "scrn") { outMode = FileBlendMode::Screen; return true; }
    if (key == "over") { outMode = FileBlendMode::Overlay; return true; }
    if (key == "dark") { outMode = FileBlendMode::Darken; return true; }
    if (key == "lite") { outMode = FileBlendMode::Lighten; return true; }
    if (key == "div ") { outMode = FileBlendMode::ColorDodge; return true; }
    if (key == "idiv") { outMode = FileBlendMode::ColorBurn; return true; }
    if (key == "hLit") { outMode = FileBlendMode::HardLight; return true; }
    if (key == "sLit") { outMode = FileBlendMode::SoftLight; return true; }
    if (key == "diff") { outMode = FileBlendMode::Difference; return true; }
    if (key == "smud") { outMode = FileBlendMode::Exclusion; return true; }
    if (key == "hue ") { outMode = FileBlendMode::Hue; return true; }
    if (key == "sat ") { outMode = FileBlendMode::Saturation; return true; }
    if (key == "colr") { outMode = FileBlendMode::Color; return true; }
    if (key == "lum ") { outMode = FileBlendMode::Luminosity; return true; }
    if (key == "lddg") { outMode = FileBlendMode::Add; return true; }
    if (key == "pass") { outMode = FileBlendMode::PassThrough; return true; }
    outMode = FileBlendMode::Normal;
    return false;
}

/// Clé de mode PSD à 4 caractères d'un FileBlendMode.
inline const char* psdBlendKey(FileBlendMode mode) noexcept {
    switch (mode) {
    case FileBlendMode::Normal: return "norm";
    case FileBlendMode::Multiply: return "mul ";
    case FileBlendMode::Screen: return "scrn";
    case FileBlendMode::Overlay: return "over";
    case FileBlendMode::Darken: return "dark";
    case FileBlendMode::Lighten: return "lite";
    case FileBlendMode::ColorDodge: return "div ";
    case FileBlendMode::Add: return "lddg";
    case FileBlendMode::SoftLight: return "sLit";
    case FileBlendMode::Hue: return "hue ";
    case FileBlendMode::Color: return "colr";
    case FileBlendMode::ColorBurn: return "idiv";
    case FileBlendMode::HardLight: return "hLit";
    case FileBlendMode::Difference: return "diff";
    case FileBlendMode::Exclusion: return "smud";
    case FileBlendMode::Saturation: return "sat ";
    case FileBlendMode::Luminosity: return "lum ";
    case FileBlendMode::PassThrough: return "pass";
    }
    return "norm";
}

namespace detail {

inline float blendSeparable(float cb, float cs, FileBlendMode mode) noexcept {
    switch (mode) {
    case FileBlendMode::Normal:
        return cs;
    case FileBlendMode::Multiply:
        return cb * cs;
    case FileBlendMode::Screen:
        return cb + cs - cb * cs;
    case FileBlendMode::Overlay:
        return (cb <= 0.5f) ? (2.0f * cb * cs) : (1.0f - 2.0f * (1.0f - cb) * (1.0f - cs));
    case FileBlendMode::Darken:
        return std::min(cb, cs);
    case FileBlendMode::Lighten:
        return std::max(cb, cs);
    case FileBlendMode::ColorDodge:
        if (cb <= 0.0f) return 0.0f;
        if (cs >= 1.0f) return 1.0f;
        return std::min(1.0f, cb / (1.0f - cs));
    case FileBlendMode::ColorBurn:
        if (cb >= 1.0f) return 1.0f;
        if (cs <= 0.0f) return 0.0f;
        return 1.0f - std::min(1.0f, (1.0f - cb) / cs);
    case FileBlendMode::HardLight:
        return (cs <= 0.5f) ? (2.0f * cb * cs) : (1.0f - 2.0f * (1.0f - cb) * (1.0f - cs));
    case FileBlendMode::SoftLight: {
        if (cs <= 0.5f) {
            return cb - (1.0f - 2.0f * cs) * cb * (1.0f - cb);
        }
        const float d = (cb <= 0.25f) ? (((16.0f * cb - 12.0f) * cb + 4.0f) * cb) : std::sqrt(cb);
        return cb + (2.0f * cs - 1.0f) * (d - cb);
    }
    case FileBlendMode::Difference:
        return std::abs(cb - cs);
    case FileBlendMode::Exclusion:
        return cb + cs - 2.0f * cb * cs;
    default:
        return cs;
    }
}

inline float lum(float r, float g, float b) noexcept {
    return 0.299f * r + 0.587f * g + 0.114f * b;   // mêmes coefficients que pixel_math::blendLum et les shaders
}

inline void clipColor(float& r, float& g, float& b) noexcept {
    const float l = lum(r, g, b);
    const float n = std::min({r, g, b});
    const float x = std::max({r, g, b});
    if (n < 0.0f && (l - n) > 1e-6f) {
        r = l + ((r - l) * l) / (l - n);
        g = l + ((g - l) * l) / (l - n);
        b = l + ((b - l) * l) / (l - n);
    }
    if (x > 1.0f && (x - l) > 1e-6f) {
        r = l + ((r - l) * (1.0f - l)) / (x - l);
        g = l + ((g - l) * (1.0f - l)) / (x - l);
        b = l + ((b - l) * (1.0f - l)) / (x - l);
    }
}

inline void setLum(float& r, float& g, float& b, float l) noexcept {
    const float d = l - lum(r, g, b);
    r += d;
    g += d;
    b += d;
    clipColor(r, g, b);
}

inline float sat(float r, float g, float b) noexcept {
    return std::max({r, g, b}) - std::min({r, g, b});
}

inline void setSat(float& r, float& g, float& b, float s) noexcept {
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

inline void blendNonSeparable(float cbR, float cbG, float cbB,
                              float csR, float csG, float csB,
                              FileBlendMode mode,
                              float& outR, float& outG, float& outB) noexcept {
    outR = cbR;
    outG = cbG;
    outB = cbB;
    switch (mode) {
    case FileBlendMode::Hue: {
        outR = csR; outG = csG; outB = csB;
        setSat(outR, outG, outB, sat(cbR, cbG, cbB));
        setLum(outR, outG, outB, lum(cbR, cbG, cbB));
        break;
    }
    case FileBlendMode::Saturation: {
        outR = cbR; outG = cbG; outB = cbB;
        setSat(outR, outG, outB, sat(csR, csG, csB));
        setLum(outR, outG, outB, lum(cbR, cbG, cbB));
        break;
    }
    case FileBlendMode::Color: {
        outR = csR; outG = csG; outB = csB;
        setLum(outR, outG, outB, lum(cbR, cbG, cbB));
        break;
    }
    case FileBlendMode::Luminosity: {
        outR = cbR; outG = cbG; outB = cbB;
        setLum(outR, outG, outB, lum(csR, csG, csB));
        break;
    }
    default:
        outR = csR; outG = csG; outB = csB;
        break;
    }
}

} // namespace detail

/// Fusionne un pixel source prémultiplié sur un pixel destination prémultiplié
/// selon les formules standard W3C Compositing (opacité appliquée à la source).
inline void blendPremulPixel(std::uint8_t* dst, const std::uint8_t* src,
                             float opacity, FileBlendMode mode) noexcept {
    const float op = std::clamp(opacity, 0.0f, 1.0f);
    if (src[3] == 0 || op <= 0.0f) {
        return;
    }

    if (mode == FileBlendMode::Normal && op >= 1.0f) {
        pixel_math::blendSourceOver(dst, src[0], src[1], src[2], src[3]);
        return;
    }

    // Addition : même calcul que l'affichage (somme des couleurs prémultipliées), pas la forme W3C.
    if (mode == FileBlendMode::Add) {
        const std::uint8_t k = pixel_math::floatToByte(op);
        pixel_math::blendAdd(dst, pixel_math::mul255(src[0], k), pixel_math::mul255(src[1], k),
                             pixel_math::mul255(src[2], k), pixel_math::mul255(src[3], k));
        return;
    }

    const float as = (static_cast<float>(src[3]) / 255.0f) * op;
    const float csPremul[3] = {
        (static_cast<float>(src[0]) / 255.0f) * op,
        (static_cast<float>(src[1]) / 255.0f) * op,
        (static_cast<float>(src[2]) / 255.0f) * op
    };

    const float ab = static_cast<float>(dst[3]) / 255.0f;
    if (ab <= 0.0f) {
        dst[0] = pixel_math::floatToByte(csPremul[0]);
        dst[1] = pixel_math::floatToByte(csPremul[1]);
        dst[2] = pixel_math::floatToByte(csPremul[2]);
        dst[3] = pixel_math::floatToByte(as);
        return;
    }

    const float cbPremul[3] = {
        static_cast<float>(dst[0]) / 255.0f,
        static_cast<float>(dst[1]) / 255.0f,
        static_cast<float>(dst[2]) / 255.0f
    };

    float blended[3]{};
    if (mode == FileBlendMode::Hue || mode == FileBlendMode::Saturation ||
        mode == FileBlendMode::Color || mode == FileBlendMode::Luminosity) {
        const float cbS[3] = {
            std::clamp(cbPremul[0] / ab, 0.0f, 1.0f),
            std::clamp(cbPremul[1] / ab, 0.0f, 1.0f),
            std::clamp(cbPremul[2] / ab, 0.0f, 1.0f)
        };
        const float csS[3] = {
            std::clamp(csPremul[0] / as, 0.0f, 1.0f),
            std::clamp(csPremul[1] / as, 0.0f, 1.0f),
            std::clamp(csPremul[2] / as, 0.0f, 1.0f)
        };
        detail::blendNonSeparable(cbS[0], cbS[1], cbS[2],
                                  csS[0], csS[1], csS[2], mode,
                                  blended[0], blended[1], blended[2]);
    } else {
        for (int c = 0; c < 3; ++c) {
            const float cbS = std::clamp(cbPremul[c] / ab, 0.0f, 1.0f);
            const float csS = std::clamp(csPremul[c] / as, 0.0f, 1.0f);
            blended[c] = detail::blendSeparable(cbS, csS, mode);
        }
    }

    const float ar = std::clamp(as + ab - as * ab, 0.0f, 1.0f);
    for (int c = 0; c < 3; ++c) {
        const float cr = (1.0f - as) * cbPremul[c] + (1.0f - ab) * csPremul[c] + as * ab * blended[c];
        dst[c] = pixel_math::floatToByte(std::clamp(cr, 0.0f, ar));
    }
    dst[3] = pixel_math::floatToByte(ar);
}

} // namespace esquisse::formats
