#pragma once

namespace esquisse {

/**
 * Échantillon d'entrée normalisé en pixels de toile (cf. docs/architecture.md §9.1).
 */
struct BrushSample {
    float x = 0.0f;
    float y = 0.0f;
    float t = 0.0f;           // ms depuis le début du trait
    float pressure = 1.0f;    // 0..1
    float tilt = 0.0f;        // radians, 0 = vertical
    float orientation = 0.0f; // radians
};

/**
 * Tampon de brosse produit pour le rendu.
 * `flow` correspond à la couverture 0..1 du tampon ; l'opacité globale du trait est appliquée à part.
 */
struct Dab {
    float x = 0.0f;
    float y = 0.0f;
    float radius = 1.0f;
    float flow = 1.0f;
    float angle = 0.0f;
};

/**
 * Paramètres d'une brosse (champs du prototype BrushProfile + rayon de base et aléa).
 */
struct BrushParams {
    float baseRadius = 8.0f;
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
    float scatter = 0.0f;           // dispersion en multiple du rayon (0 dans les profils de base)
    float angleJitter = 0.0f;       // amplitude de rotation aléatoire en radians (0 dans les profils de base)
};

enum class BrushPreset {
    Pencil = 0,
    Pen = 1,
    Brush = 2,
    Eraser = 3,
    Marker = 4,
    Soft = 5,
    Watercolor = 6,
    Smudge = 7,
};

BrushParams presetParams(BrushPreset p) noexcept;

} // namespace esquisse
