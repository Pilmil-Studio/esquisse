#pragma once

#include <cstdint>
#include <vector>

namespace esquisse {

struct InkPoint {
    float x = 0.0f;
    float y = 0.0f;
    float pressure = 1.0f;
};

using InkPolyline = std::vector<InkPoint>;

/// Piste 17 : Gomme d'intersection d'encrage (façon Clip Studio Paint).
struct InkIntersectionEraser {
    /// Supprime le segment qui dépasse d'une intersection lorsqu'on touche près de (tapX, tapY).
    static bool eraseTailToNearestIntersection(std::vector<InkPolyline>& strokes,
                                             float tapX, float tapY, float hitTolerance);
};

/// Piste 19 : Règles parallèles et lignes de vitesse radiales (façon SAI / CSP).
struct RulerConstraints {
    /// Projection sur la droite de vecteur unitaire (ux, uy), sans trigonométrie : pour le chemin du trait.
    static InkPoint snapAlong(const InkPoint& p, float anchorX, float anchorY, float ux, float uy);
    static InkPoint snapParallel(const InkPoint& p, float anchorX, float anchorY, float angleRad);
    /// Ramène [p] sur la droite qui relie le foyer au début du trait.
    static InkPoint snapRadial(const InkPoint& p, float focusX, float focusY, float startX, float startY);
};

/// Piste 20 : Aide à l'ombrage par direction de lumière (façon CSP Shading Assist).
struct ShadingAssist {
    static constexpr int kMaxDistancePx = 96;
    static constexpr std::uint8_t kInkAlpha = 128;
    struct Params {
        std::int32_t stepX;   // pas unitaire vers la lumière, en Q16 (entiers : rejeu identique)
        std::int32_t stepY;
        int distancePx;
        std::uint32_t argb;
    };
    /// Ombre d'une tuile 256×256 (RGBA prémultiplié). [alpha] : neuf plans 256×256 de l'alpha de l'encrage, la tuile
    /// au centre. Faux si la tuile reste vide.
    static bool shadeTile(const std::uint8_t* alpha, int width, int height, const Params& params,
                          std::uint8_t* outRgba);

    /// Génère un calque d'ombre douce RGBA8 à partir d'un calque de contour/encrage.
    static std::vector<std::uint8_t> computeShadowPass(const std::uint8_t* lineartRgba, int w, int h,
                                                       float lightDirX, float lightDirY,
                                                       std::uint32_t shadowArgb, int maxDistPx = 12);
};

/// Piste 21 : Finition de pointe à la levée (façon SAI / Lazy Nezumi).
struct LiftOffTaper {
    static void applyTailTaper(std::vector<InkPoint>& samples, int tailCount, float minFactor);
};

} // namespace esquisse
