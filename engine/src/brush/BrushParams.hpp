#pragma once

#include <cstdint>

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
    // Rapport petit axe / grand axe (0 < aspect <= 1, 1 = rond). Demi-grand axe = radius, orienté selon `angle` ;
    // demi-petit axe = radius * aspect. Les couches GPU lisent angle et aspect à la suite de flow (offsets 16 et 20).
    float aspect = 1.0f;
};

/**
 * Style du début ou de la fin d'un trait.
 * `Legacy` : comportement d'avant le style par brosse (valeur des anciens journaux), sans borne ni neutralisation.
 * `Round`  : aucun effilement, le tampon d'extrémité est au rayon nominal (feutre posé sur le papier).
 * `Soft`   : rampe courte de 0,7 à 1,0 du rayon nominal sur un rayon de long, sans pointe.
 * `Tapered`: effilement piloté par la vitesse (comportement d'avant), mais borné au rayon nominal.
 * Sauf `Legacy`, la dynamique de vitesse est neutralisée sur les premiers/derniers max(longueur, 2 × rayon) px.
 */
enum class EdgeStyle : std::uint8_t {
    Legacy = 0,
    Round = 1,
    Soft = 2,
    Tapered = 3,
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
    EdgeStyle startStyle = EdgeStyle::Legacy; // Legacy par défaut : les anciens journaux se rejouent à l'identique
    EdgeStyle endStyle = EdgeStyle::Legacy;
    // Réponse à l'inclinaison 0..1 : la mine couchée s'étale (tampon elliptique, grand axe sur l'azimut) et dépose moins.
    // 0 par défaut : l'inclinaison n'a aucun effet (anciens journaux, brosses sans réponse).
    float tiltResponse = 0.0f;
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
