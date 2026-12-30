#pragma once

#include "input/InputStage.hpp"

#include <vector>

namespace esquisse {

// Choix de conception (pas des mesures) ; les autres bornes reprennent les réglages de InputProfile.
constexpr int kCalibMaxStabilizationPct = 60;       // au-delà, fromStabilization ajoute la corde tirée
constexpr int kCalibStabilizationStepPct = 5;
constexpr float kCalibWindowMs = 250.0f;            // une période du tremblement le plus lent filtré (4 Hz)
constexpr double kCalibMinDurationMs = 2000.0;
constexpr float kCalibLowPercentile = 0.05f;
constexpr float kCalibHighPercentile = 0.95f;

struct CalibrationResult {
    bool hasStabilization = false;   // un niveau ramène le tremblement sous la zone morte
    int stabilizationPct = 0;
    float residualRawDp = -1.0f;     // écart à la droite locale sans lissage (95e centile) ; < 0 : non mesuré
    float residualChosenDp = -1.0f;   // le même au lissage retenu
    bool hasPressure = false;
    float pressureMin = 0.0f, pressureMax = 1.0f;
    bool hasSpeed = false;
    float speedMinDpPerMs = 0.0f, speedRangeDpPerMs = 0.0f;
};

/**
 * Réglages proposés à partir de deux gestes d'un seul contact. `steady` (trait lent) donne le lissage le plus faible
 * qui ramène le tremblement sous la zone morte (InputProfile::stillRadiusDp), ou rien si aucun n'y parvient ;
 * `varied` (gribouillis, appui et vitesse qui changent) donne les bornes de pression au stylet, la plage de vitesse de
 * la pression simulée au doigt. Fonction pure, hors du chemin de tracé.
 */
CalibrationResult calibrateInput(const std::vector<RawSample>& steady, const std::vector<RawSample>& varied,
                                 float dpPerPx);

}  // namespace esquisse
