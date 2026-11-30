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
            params.startStyle = EdgeStyle::Soft;
            params.endStyle = EdgeStyle::Soft;
            params.tiltResponse = 0.8f;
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
            params.startStyle = EdgeStyle::Tapered;
            params.endStyle = EdgeStyle::Tapered;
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
            params.startStyle = EdgeStyle::Soft;
            params.endStyle = EdgeStyle::Tapered;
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
            params.startStyle = EdgeStyle::Round;
            params.endStyle = EdgeStyle::Round;
            break;
        case BrushPreset::Marker:
            params.minRadiusFactor = 0.75f;
            params.maxRadiusFactor = 1.0f;
            params.minOpacityFactor = 1.0f;
            params.maxOpacityFactor = 1.0f;
            params.hardness = 0.90f;
            params.grainStrength = 0.0f;
            params.spacingRatio = 0.15f;
            params.taperLengthPx = 8.0f;
            params.speedSensitivity = 0.50f;
            params.dwellBoost = 0.0f;
            params.erase = false;
            params.startStyle = EdgeStyle::Round;
            params.endStyle = EdgeStyle::Round;
            break;
        case BrushPreset::Soft:
            params.minRadiusFactor = 0.45f;
            params.maxRadiusFactor = 1.05f;
            params.minOpacityFactor = 0.25f;
            params.maxOpacityFactor = 0.35f;
            params.hardness = 0.15f;
            params.grainStrength = 0.0f;
            params.spacingRatio = 0.12f;
            params.taperLengthPx = 18.0f;
            params.speedSensitivity = 0.60f;
            params.dwellBoost = 0.15f;
            params.erase = false;
            params.startStyle = EdgeStyle::Round;
            params.endStyle = EdgeStyle::Round;
            params.tiltResponse = 0.6f;
            break;
        case BrushPreset::Watercolor:
            params.minRadiusFactor = 0.40f;
            params.maxRadiusFactor = 1.15f;
            params.minOpacityFactor = 0.15f;
            params.maxOpacityFactor = 0.25f;
            params.hardness = 0.20f;
            params.grainStrength = 0.20f;
            params.spacingRatio = 0.15f;
            params.taperLengthPx = 16.0f;
            params.speedSensitivity = 0.65f;
            params.dwellBoost = 0.20f;
            params.erase = false;
            params.startStyle = EdgeStyle::Round;
            params.endStyle = EdgeStyle::Round;
            break;
        case BrushPreset::Smudge:
            params.minRadiusFactor = 0.50f;
            params.maxRadiusFactor = 1.0f;
            params.minOpacityFactor = 0.60f;
            params.maxOpacityFactor = 1.0f;
            params.hardness = 0.35f;
            params.grainStrength = 0.0f;
            params.spacingRatio = 0.15f;
            params.taperLengthPx = 0.0f;
            params.speedSensitivity = 0.50f;
            params.dwellBoost = 0.0f;
            params.erase = false;
            params.startStyle = EdgeStyle::Round;
            params.endStyle = EdgeStyle::Round;
            params.tiltResponse = 0.5f;
            break;
    }
    return params;
}

} // namespace esquisse
