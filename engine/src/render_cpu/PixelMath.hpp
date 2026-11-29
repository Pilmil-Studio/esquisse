#pragma once

#include <algorithm>
#include <cstdint>

namespace esquisse::pixel_math {

/// Produit entier 8 bits avec arrondi au plus proche : (a * b + 127) / 255.
inline constexpr std::uint8_t mul255(std::uint8_t a, std::uint8_t b) noexcept {
    return static_cast<std::uint8_t>(
        (static_cast<std::uint32_t>(a) * static_cast<std::uint32_t>(b) + 127u) / 255u);
}

/// Convertit un flottant [0, 1] en octet [0, 255] avec arrondi au plus proche.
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

inline std::uint8_t floatToByte(float v) noexcept {
    const float clamped = std::clamp(v, 0.0f, 1.0f);
    return static_cast<std::uint8_t>(clamped * 255.0f + 0.5f);
}

/// Écrête une somme entière sur [0, 255].
inline constexpr std::uint8_t clampByte(std::uint32_t v) noexcept {
    return static_cast<std::uint8_t>(v > 255u ? 255u : v);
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

} // namespace esquisse::pixel_math
