#pragma once

#include "brush/BrushParams.hpp"

#include <array>
#include <vector>

namespace esquisse {

enum class QuickShapeType {
    None,
    Line,
    Arc,
    Ellipse,   // cercle si rx == ry
    Rectangle, // 4 sommets dans `pts`, orientation dans `rotation`
    Triangle,  // 3 sommets dans `pts`
    Polyline,  // suite de segments (fermée si `closed`)
};

struct QuickShapeParams {
    // Longueur totale minimale du tracé (pixels de toile) pour tenter une reconnaissance.
    float minLengthPx = 20.0f;

    // Écart perpendiculaire maximal relatif à la longueur de la droite (ex. 0,032 = 3,2 %).
    // Réglé pour accepter les lignes bruitées (±1,5 px) tout en rejetant un trait volontairement courbe.
    float maxLineRelError = 0.045f;
    // Retour en arrière maximal toléré le long de l'axe de la droite (en fraction de la longueur).
    float maxLineBacktrackRatio = 0.12f;

    // Fermeture : distance début–fin maximale en fraction de la diagonale englobante,
    // ou en pixels absolus pour les petites formes.
    float closureRatio = 0.38f;
    float closureMinPx = 24.0f;

    // Retour au départ d'un tracé qui repasse sur son début (coupe du dépassement) : tolérance restée serrée,
    // sinon un gribouillis qui frôle son départ serait coupé puis reconnu comme une forme.
    float overlapReturnRatio = 0.25f;
    float overlapReturnMinPx = 15.0f;

    // Rayon minimal/maximal (pixels de toile) et balayage angulaire minimal d'un arc (radians).
    float minRadiusPx = 10.0f;
    float maxArcRadiusPx = 10000.0f;
    float minArcAngleRad = 0.35f; // ~20°

    // Écart radial maximal relatif au rayon (arc), à la corde et à la flèche (rejette les courbes en S).
    float maxCircleRelError = 0.09f;
    float maxArcChordRelError = 0.055f;
    float maxArcSagittaErrorRatio = 0.38f;

    // Écart géométrique maximal relatif au rayon moyen pour une ellipse fermée, et rapport d'axes max.
    float maxEllipseRelError = 0.10f;
    float maxEllipseAspectRatio = 8.0f;
    // Seuil d'aspect en dessous duquel une ellipse fermée est ramenée à un cercle exact.
    float circleSnapAspectRatio = 1.08f;

    // Inversion angulaire maximale tolérée (radians) le long d'un arc ou d'une ellipse.
    float maxAngleReversalRad = 0.55f;

    // Polygones et polylignes : angle de déviation minimal d'un sommet (rad), nombre maximal de sommets,
    // écart maximal du tracé au polygone (relatif à la diagonale, plancher en px) et part minimale d'un côté.
    float minCornerDeflectionRad = 0.61f; // ~35°
    int maxOpenPolylineVertices = 5;
    int maxClosedPolylineVertices = 6;
    float polyFitRelError = 0.045f;
    float polyFitMinPx = 7.0f;
    float polyMinSegmentRatio = 0.09f;
    // Rectangle : écart maximal des angles à 90° (rad) et rapport maximal des côtés opposés.
    float rectAngleTolRad = 0.42f; // ~24°
    float rectOppositeRatio = 1.5f;
    // Orientation d'un rectangle proche de l'horizontale ramenée à 0 sous cet écart (rad).
    float rectSnapRad = 0.105f; // ~6°
};

struct QuickShapeResult {
    QuickShapeType type = QuickShapeType::None;
    float score = 0.0f; // 0..1, plus élevé = meilleur ajustement

    // Extrémités projetées (Line)
    float x0 = 0.0f;
    float y0 = 0.0f;
    float x1 = 0.0f;
    float y1 = 0.0f;

    // Paramètres géométriques (Arc, Ellipse)
    float cx = 0.0f;
    float cy = 0.0f;
    float rx = 0.0f;       // rayon pour Arc / cercle, grand demi-axe pour Ellipse
    float ry = 0.0f;       // égal à rx pour Arc / cercle, petit demi-axe pour Ellipse
    float rotation = 0.0f; // orientation du demi-axe rx (radians)
    float startAngle = 0.0f;
    float sweepAngle = 0.0f;
    bool closed = false;

    // Rectangle, Triangle, Polyline : sommets dans l'ordre du tracé ; `drag` = sommet que suit le doigt (-1 = aucun).
    std::vector<std::array<float, 2>> pts;
    int drag = -1;
};

/// Détecte si une liste d'échantillons correspond à une droite, un arc de cercle ou une ellipse.
QuickShapeResult detectQuickShape(const BrushSample* samples, int n,
                                  const QuickShapeParams& params = QuickShapeParams{});

/// Modifie la forme `base` (telle que détectée) pour que son point de saisie suive le doigt en (fx, fy), en coordonnées de
/// toile. `constrained` : ligne par pas de 15°, ellipse -> cercle, rectangle -> carré, triangle -> équilatéral.
QuickShapeResult editQuickShape(const QuickShapeResult& base, float fx, float fy, bool constrained);

/// Génère des échantillons régulièrement espacés (~1 dp = 1,5 px par défaut) le long de la forme.
std::vector<BrushSample> generateQuickShape(const QuickShapeResult& shape,
                                            const BrushSample* original, int n,
                                            float spacingPx = 1.5f);

} // namespace esquisse
