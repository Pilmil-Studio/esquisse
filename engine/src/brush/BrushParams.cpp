#include "brush/BrushParams.hpp"

namespace esquisse {

BrushParams presetParams(BrushPreset p) noexcept {
    BrushParams params;
    switch (p) {
        case BrushPreset::Pencil:
            params.minRadiusFactor = 0.22f;
            params.maxRadiusFactor = 1.02f;
            params.minOpacityFactor = 0.20f;
            params.maxOpacityFactor = 0.90f;
            params.hardness = 0.62f;
            params.grainStrength = 0.80f;
            params.spacingRatio = 0.20f;
            params.taperLengthPx = 14.0f;
            params.speedSensitivity = 0.90f;
            params.dwellBoost = 0.20f;
            params.erase = false;
            break;
        case BrushPreset::Pen:
            params.minRadiusFactor = 0.12f;
            params.maxRadiusFactor = 1.0f;
            params.minOpacityFactor = 0.85f;
            params.maxOpacityFactor = 1.0f;
            params.hardness = 0.88f;
            params.grainStrength = 0.04f;
            params.spacingRatio = 0.18f;
            params.taperLengthPx = 24.0f;
            params.speedSensitivity = 0.65f;
            params.dwellBoost = 0.12f;
            params.erase = false;
            break;
        case BrushPreset::Brush:
            params.minRadiusFactor = 0.30f;
            params.maxRadiusFactor = 1.10f;
            params.minOpacityFactor = 0.22f;
            params.maxOpacityFactor = 0.88f;
            params.hardness = 0.22f;
            params.grainStrength = 0.28f;
            params.spacingRatio = 0.20f;
            params.taperLengthPx = 22.0f;
            params.speedSensitivity = 0.68f;
            params.dwellBoost = 0.25f;
            params.erase = false;
            break;
        case BrushPreset::Eraser:
            params.minRadiusFactor = 0.75f;
            params.maxRadiusFactor = 1.0f;
            params.minOpacityFactor = 0.85f;
            params.maxOpacityFactor = 1.0f;
            params.hardness = 0.75f;
            params.grainStrength = 0.0f;
            params.spacingRatio = 0.22f;
            params.taperLengthPx = 10.0f;
            params.speedSensitivity = 0.40f;
            params.dwellBoost = 0.0f;
            params.erase = true;
            break;
    }
    return params;
}

} // namespace esquisse
