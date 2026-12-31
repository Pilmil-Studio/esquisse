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
        case BrushPreset::Charcoal:
            params.minRadiusFactor = 0.45f;
            params.maxRadiusFactor = 1.15f;
            params.minOpacityFactor = 0.22f;
            params.maxOpacityFactor = 0.85f;
            params.hardness = 0.35f;
            params.grainStrength = 0.90f;
            params.grainAnchor = GrainAnchor::Canvas;
            params.spacingRatio = 0.18f;
            params.taperLengthPx = 14.0f;
            params.speedSensitivity = 0.85f;
            params.dwellBoost = 0.45f;
            params.erase = false;
            params.startStyle = EdgeStyle::Soft;
            params.endStyle = EdgeStyle::Soft;
            params.tiltResponse = 0.90f;
            break;
        case BrushPreset::BrushPen:
            params.minRadiusFactor = 0.15f;
            params.maxRadiusFactor = 1.0f;
            params.minOpacityFactor = 0.80f;
            params.maxOpacityFactor = 1.0f;
            params.hardness = 0.95f;
            params.grainStrength = 0.0f;
            params.spacingRatio = 0.14f;
            params.taperLengthPx = 28.0f;
            params.speedSensitivity = 0.85f;
            params.dwellBoost = 0.15f;
            params.erase = false;
            params.startStyle = EdgeStyle::Tapered;
            params.endStyle = EdgeStyle::Tapered;
            break;
        case BrushPreset::Gouache:
            params.minRadiusFactor = 0.40f;
            params.maxRadiusFactor = 1.05f;
            params.minOpacityFactor = 0.78f;
            params.maxOpacityFactor = 1.0f;
            params.hardness = 0.68f;
            params.grainStrength = 0.22f;
            params.grainAnchor = GrainAnchor::Canvas;
            params.spacingRatio = 0.16f;
            params.taperLengthPx = 14.0f;
            params.speedSensitivity = 0.55f;
            params.dwellBoost = 0.15f;
            params.erase = false;
            params.startStyle = EdgeStyle::Soft;
            params.endStyle = EdgeStyle::Soft;
            params.mixRatio = 0.16f;
            break;
        case BrushPreset::Airbrush:
            params.minRadiusFactor = 0.55f;
            params.maxRadiusFactor = 1.10f;
            params.minOpacityFactor = 0.05f;
            params.maxOpacityFactor = 0.15f;
            params.hardness = 0.0f;
            params.grainStrength = 0.0f;
            params.spacingRatio = 0.10f;
            params.taperLengthPx = 0.0f;
            params.speedSensitivity = 0.40f;
            params.dwellBoost = 0.30f;
            params.erase = false;
            params.startStyle = EdgeStyle::Round;
            params.endStyle = EdgeStyle::Round;
            break;
        case BrushPreset::GPen:
            params.minRadiusFactor = 0.06f;
            params.maxRadiusFactor = 1.0f;
            params.minOpacityFactor = 0.92f;
            params.maxOpacityFactor = 1.0f;
            params.hardness = 0.98f;
            params.grainStrength = 0.0f;
            params.spacingRatio = 0.12f;
            params.taperLengthPx = 30.0f;
            params.speedSensitivity = 0.90f;
            params.dwellBoost = 0.08f;
            params.erase = false;
            params.startStyle = EdgeStyle::Tapered;
            params.endStyle = EdgeStyle::Tapered;
            break;
        case BrushPreset::MechanicalPencil:
            params.minRadiusFactor = 0.65f;
            params.maxRadiusFactor = 1.0f;
            params.minOpacityFactor = 0.55f;
            params.maxOpacityFactor = 0.95f;
            params.hardness = 0.78f;
            params.grainStrength = 0.25f;
            params.grainAnchor = GrainAnchor::Canvas;
            params.spacingRatio = 0.18f;
            params.taperLengthPx = 10.0f;
            params.speedSensitivity = 0.45f;
            params.dwellBoost = 0.10f;
            params.erase = false;
            params.startStyle = EdgeStyle::Soft;
            params.endStyle = EdgeStyle::Soft;
            params.tiltResponse = 0.15f;
            break;
        case BrushPreset::Calligraphy:
            params.minRadiusFactor = 0.55f;
            params.maxRadiusFactor = 1.0f;
            params.minOpacityFactor = 0.90f;
            params.maxOpacityFactor = 1.0f;
            params.hardness = 0.94f;
            params.grainStrength = 0.0f;
            params.spacingRatio = 0.12f;
            params.taperLengthPx = 8.0f;
            params.speedSensitivity = 0.40f;
            params.dwellBoost = 0.0f;
            params.erase = false;
            params.startStyle = EdgeStyle::Round;
            params.endStyle = EdgeStyle::Round;
            params.fixedAspect = 0.28f;
            params.fixedAngle = 0.785398f; // 45 deg
            break;
        case BrushPreset::KneadedEraser:
            params.minRadiusFactor = 0.50f;
            params.maxRadiusFactor = 1.05f;
            params.minOpacityFactor = 0.10f;
            params.maxOpacityFactor = 0.45f;
            params.hardness = 0.15f;
            params.grainStrength = 0.35f;
            params.grainAnchor = GrainAnchor::Canvas;
            params.grainLift = true;
            params.spacingRatio = 0.18f;
            params.taperLengthPx = 10.0f;
            params.speedSensitivity = 0.40f;
            params.dwellBoost = 0.15f;
            params.erase = true;
            params.startStyle = EdgeStyle::Round;
            params.endStyle = EdgeStyle::Round;
            break;
        case BrushPreset::Splatter:
            params.minRadiusFactor = 0.20f;
            params.maxRadiusFactor = 1.15f;
            params.minOpacityFactor = 0.35f;
            params.maxOpacityFactor = 0.95f;
            params.hardness = 0.80f;
            params.grainStrength = 0.10f;
            params.spacingRatio = 0.85f;
            params.taperLengthPx = 0.0f;
            params.speedSensitivity = 0.50f;
            params.dwellBoost = 0.0f;
            params.erase = false;
            params.scatter = 1.60f;
            params.angleJitter = 3.14159f;
            params.startStyle = EdgeStyle::Round;
            params.endStyle = EdgeStyle::Round;
            params.fixedAspect = 0.75f;
            break;
        case BrushPreset::Clone:
            params.minRadiusFactor = 0.65f;
            params.maxRadiusFactor = 1.0f;
            params.minOpacityFactor = 0.70f;
            params.maxOpacityFactor = 1.0f;
            params.hardness = 0.70f;
            params.grainStrength = 0.0f;
            params.spacingRatio = 0.15f;
            params.taperLengthPx = 10.0f;
            params.speedSensitivity = 0.30f;
            params.dwellBoost = 0.0f;
            params.erase = false;
            params.startStyle = EdgeStyle::Round;
            params.endStyle = EdgeStyle::Round;
            break;
    }
    return params;
}

} // namespace esquisse
