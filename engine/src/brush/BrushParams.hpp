#pragma once

#include <array>
#include <cmath>
#include <cstddef>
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
    std::uint8_t tipShape = 0; // 0=Circle, 1=FlatBristles, 2=SquarePastel, 3=DryBrush (après aspect)
    // Gigue de couleur H/S/L tirée par tampon (int8 signé en octet, valeur/127 dans [-1, 1]) ; 0 = pas de gigue.
    std::uint8_t colourJitter[3]{};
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

enum class GrainAnchor : std::uint8_t {
    Stroke = 0,
    Canvas = 1,
};

enum class TipShape : std::uint8_t {
    Circle = 0,
    FlatBristles = 1,
    SquarePastel = 2,
    DryBrush = 3,
};

// Les deux profils à coins sont contenus dans un carré orienté de demi-côté radius.
inline float dabBoundsRadius(const Dab& dab) noexcept {
    const auto tip = static_cast<TipShape>(dab.tipShape);
    return (tip == TipShape::FlatBristles || tip == TipShape::SquarePastel)
        ? dab.radius * 1.414214f : dab.radius;
}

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
    GrainAnchor grainAnchor = GrainAnchor::Stroke;
    float fixedAspect = 1.0f;       // rapport petit/grand axe fixe (ex. plume biseautée)
    float fixedAngle = 0.0f;        // angle fixe en radians quand fixedAspect < 1
    float mixRatio = 0.0f;          // part de mélange sous-jacent après dépôt (gouache : ~0.15)
    TipShape tipShape = TipShape::Circle;
    // Dynamique étendue (Jalon 4/5) : valeurs par défaut rétrocompatibles avec les journaux v1..v7.
    float hueJitter = 0.0f;
    float satJitter = 0.0f;
    float lightJitter = 0.0f;
    float opacityJitter = 0.0f;
    float contourNoise = 0.0f;
    std::int32_t dualTipShape = -1; // < 0 = aucun
    float dualTipScale = 1.0f;
    float dualTipStrength = 0.0f;
    float pressureGamma = 1.0f;
    std::int32_t bitmapTipId = -1;  // < 0 = aucun
    // Décalages {teinte, saturation, luminosité}, neutres par défaut. strokeColour : tirage commun à tout le trait
    // (0..1) ; les trois autres : -1..1, à pleine pression, stylet couché ou geste rapide.
    std::array<float, 3> strokeColour{};
    std::array<float, 3> pressureColour{};
    std::array<float, 3> tiltColour{};
    std::array<float, 3> speedColour{};
    float dualGrain = 0.0f;         // grain du papier dans la seconde pointe (0..1)
    float dualGrainScale = 1.0f;    // taille de ce grain (1 = celui de la feuille)
    float liftTaper = 0.0f;         // finition de pointe à la levée (0..1, 0 = aucune)
    bool spectralMix = false;       // mélange pigmentaire spectral à la fusion (pixel_math::spectralMix)
    bool dryAccumulation = false;   // dépôt selon le temps passé sur place, sur le grain de la feuille
    bool grainLift = false;         // gomme : à la fusion, les sommets du grain de la feuille partent d'abord
};

// Vrai si la couleur dépend d'autre chose que du tirage par tampon.
inline bool hasColourDynamics(const BrushParams& p) noexcept {
    constexpr std::array<float, 3> none{};
    return p.strokeColour != none || p.pressureColour != none || p.tiltColour != none || p.speedColour != none;
}

// Amplitude totale par canal, dans hue/sat/lightJitter : c'est à elle que les octets des tampons sont rapportés.
inline BrushParams colourAmplitudes(const BrushParams& p) noexcept {
    BrushParams out = p;
    if (!hasColourDynamics(p)) return out;
    float* amp[3] = {&out.hueJitter, &out.satJitter, &out.lightJitter};
    for (std::size_t c = 0; c < 3; ++c) {
        const float sum = *amp[c] + p.strokeColour[c] + std::abs(p.pressureColour[c]) + std::abs(p.tiltColour[c]) +
                          std::abs(p.speedColour[c]);
        *amp[c] = sum < 1.0f ? sum : 1.0f;
    }
    return out;
}

enum class BrushPreset {
    Pencil = 0,
    Pen = 1,
    Brush = 2,
    Eraser = 3,
    Marker = 4,
    Soft = 5,
    Watercolor = 6,
    Smudge = 7,
    Charcoal = 8,
    BrushPen = 9,
    Gouache = 10,
    Airbrush = 11,
    GPen = 12,
    MechanicalPencil = 13,
    Calligraphy = 14,
    KneadedEraser = 15,
    Splatter = 16,
    Clone = 17,
};

BrushParams presetParams(BrushPreset p) noexcept;

} // namespace esquisse
