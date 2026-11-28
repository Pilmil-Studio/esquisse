#pragma once

#include <algorithm>

namespace esquisse {

enum class BrushType : int {
    PENCIL = 0,
    PEN = 1,
    BRUSH = 2,
    ERASER = 3,
};

struct BrushProfile {
    float minRadiusFactor = 0.35f;
    float maxRadiusFactor = 1.0f;
    float minOpacityFactor = 0.35f;
    float maxOpacityFactor = 1.0f;
    float hardness = 0.70f;
    float grainStrength = 0.0f;
    float spacingRatio = 0.22f;
    float taperLengthPx = 20.0f;
    float speedSensitivity = 0.65f; // px/ms de référence pour la plage de vitesse
    float dwellBoost = 0.25f;       // gain d'opacité quand on ralentit / insiste
    bool erase = false;
};

inline BrushProfile profileForType(BrushType type) noexcept {
    switch (type) {
        case BrushType::PENCIL:
            return BrushProfile{
                .minRadiusFactor = 0.22f,
                .maxRadiusFactor = 1.02f,
                .minOpacityFactor = 0.20f,
                .maxOpacityFactor = 0.90f,
                .hardness = 0.62f,
                .grainStrength = 0.80f,
                .spacingRatio = 0.20f,
                .taperLengthPx = 14.0f,
                .speedSensitivity = 0.90f,
                .dwellBoost = 0.20f,
                .erase = false,
            };
        case BrushType::PEN:
            return BrushProfile{
                .minRadiusFactor = 0.12f,
                .maxRadiusFactor = 1.0f,
                .minOpacityFactor = 0.85f,
                .maxOpacityFactor = 1.0f,
                .hardness = 0.88f,
                .grainStrength = 0.04f,
                .spacingRatio = 0.18f,
                .taperLengthPx = 24.0f,
                .speedSensitivity = 0.65f,
                .dwellBoost = 0.12f,
                .erase = false,
            };
        case BrushType::BRUSH:
            return BrushProfile{
                .minRadiusFactor = 0.30f,
                .maxRadiusFactor = 1.10f,
                .minOpacityFactor = 0.22f,
                .maxOpacityFactor = 0.88f,
                .hardness = 0.22f,
                .grainStrength = 0.28f,
                .spacingRatio = 0.20f,
                .taperLengthPx = 22.0f,
                .speedSensitivity = 0.68f,
                .dwellBoost = 0.25f,
                .erase = false,
            };
        case BrushType::ERASER:
            return BrushProfile{
                .minRadiusFactor = 0.75f,
                .maxRadiusFactor = 1.0f,
                .minOpacityFactor = 0.85f,
                .maxOpacityFactor = 1.0f,
                .hardness = 0.75f,
                .grainStrength = 0.0f,
                .spacingRatio = 0.22f,
                .taperLengthPx = 10.0f,
                .speedSensitivity = 0.40f,
                .dwellBoost = 0.0f,
                .erase = true,
            };
    }
    return BrushProfile{};
}

} // namespace esquisse
