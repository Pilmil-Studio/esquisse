#pragma once

#include "brush/BrushParams.hpp"

#include <cstdint>

namespace esquisse {

struct BrushPreviewBitmapTip {
    const std::uint8_t* alpha = nullptr;
    int w = 0;
    int h = 0;
};

/**
 * Paramètres de rendu hors-écran d'un aperçu de trait de brosse.
 */
struct BrushPreviewRequest {
    BrushPreset preset = BrushPreset::Pencil;
    BrushParams params{};
    float opacity = 1.0f;
    std::uint32_t colorArgb = 0xFF141413u;
    std::uint64_t seed = 0x4553515052455631ull;
    int outWidth = 240;
    int outHeight = 64;
    /** Rayon de base en pixels de sortie (<= 0 : choisi automatiquement selon le preset). */
    float baseRadiusPx = 0.0f;
    BrushPreviewBitmapTip bitmapTip{};
};

/**
 * Rend un aperçu de trait suréchantillonné (2x) avec le vrai moteur de brosse CPU
 * (StrokeBuilder + pixel_math + grain papier + double pointe + tampon bitmap + gigue H/S/L).
 * Écrit `outWidth * outHeight * 4` octets en RGBA prémultiplié (ordre mémoire R, G, B, A).
 */
bool renderBrushPreview(const BrushPreviewRequest& req, std::uint8_t* outRgba) noexcept;

/**
 * Construit les BrushParams effectifs à partir du preset et d'éventuelles surcharges/dynamiques C.
 */
BrushParams effectivePreviewBrushParams(BrushPreset preset,
                                        float baseRadiusPx,
                                        int outHeight,
                                        const float* grainStrength,
                                        const float* hardness,
                                        const float* speedSensitivity,
                                        const int* startStyle,
                                        const int* endStyle,
                                        const float* scatter,
                                        const float* tiltResponse,
                                        const float* fixedAspect,
                                        const int* tipShape,
                                        const float* wetness,
                                        const float* spacingRatio,
                                        const float* angleJitter,
                                        const float* dwellBoost,
                                        const int* grainAnchor,
                                        const float* hueJitter,
                                        const float* satJitter,
                                        const float* lightJitter,
                                        const float* opacityJitter,
                                        const float* contourNoise,
                                        const int* dualTipShape,
                                        const float* dualTipScale,
                                        const float* dualTipStrength,
                                        const float* pressureGamma,
                                        const int* bitmapTipId) noexcept;

} // namespace esquisse
