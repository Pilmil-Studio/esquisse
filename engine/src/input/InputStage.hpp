#pragma once

#include "input/OneEuroFilter.hpp"

#include <algorithm>
#include <deque>
#include <vector>

namespace esquisse {

struct RawSample {          // un point de MotionEvent, historiques compris
    float sx, sy;           // pixels d'écran
    double tMs;             // horodatage de l'événement, en ms
    float pressure;         // 0..1 normalisée par la plage du périphérique, ou < 0 si pas de stylet à pression
    float touchMajor;       // pixels d'écran, ou < 0 si inconnu
    float tilt, orientation;// radians, 0 si inconnus
};

struct StrokeSample {       // docs/architecture.md §9.1 ; c'est ce qui part au journal
    float x, y;             // pixels de toile
    float t;                // ms depuis le début du trait
    float pressure;         // 0..1, réelle ou simulée
    float tilt, orientation;
};

/**
 * Réglages de l'étage d'entrée (filtre 1€, suppression des tremblements, sommets, pression stylet et simulée).
 * Les valeurs par défaut reprennent le prototype (SM-T510, 240 dpi = 1,5 px/dp),
 * avec vitesses de pression simulée converties en dp d'écran par ms.
 */
struct InputProfile {
    // --- 1€ Filter (coordonnées d'écran, vitesses normalisées en px équivalents à 1,5 px/dp / s) ---
    float minCutoffHz = 1.2f;
    float beta = 0.015f;
    float dCutoffHz = 1.0f;
    // Stylet actif (pression >= 0) : la pointe est précise, le gros lissage du doigt (coupure basse ~1 Hz, soit
    // ~130 ms de traîne sur un trait lent) se ressentait comme un retard au ralenti. Coupure basse propre au stylet,
    // coupe-bande atténué.
    float stylusMinCutoffHz = 10.0f;
    float stylusTremorScale = 0.4f;

    // --- Suppression des tremblements (motion filtering, filtre coupe-bande 4-12 Hz) ---
    float tremorNotchBlend = 0.0f;    // 0..1 (0 = désactivé)
    float tremorNotchFreqHz = 7.2f;   // fréquence centrale (Hz)
    float tremorNotchQMin = 0.95f;    // Q à basse vitesse
    float tremorNotchQMax = 1.75f;    // Q à haute vitesse (>= 1500 px/s)

    // --- Rattrapage d'immobilité (prolongement vers la moyenne du doigt posé) ---
    float stillCatchUpWindowMs = 95.0f;
    float stillCatchUpRadiusDp = 1.35f;
    float stillMaxDriftPxPerSec = 14.0f;

    // --- Lissage spatial par longueur d'arc (dp d'écran, 0 = désactivé) ---
    // Complète le 1€ Filter sur les gestes lents et courbes sans retard temporel croissant à l'arrêt.
    float arcSmoothDp = 0.0f;
    float stylusArcScale = 0.4f; // fenêtre réduite au stylet, pour ne pas rallonger la traîne au ralenti

    // --- Préservation des sommets et micro-arrêts ---
    float cornerAngleDeg = 60.0f;
    float cornerMinPrevSpeedPxPerSec = 100.0f; // évite de déclencher sur du bruit lent
    float cornerMinCurSpeedPxPerSec = 100.0f;  // seuil du prototype (sqrt(10000))
    float microStopSpeedPxPerSec = 15.0f;      // vitesse sous laquelle le filtre se cale sur le brut
    // Le recalage « micro-arrêt » n'a lieu qu'après une vraie pause sans événement : pendant un mouvement lent
    // continu, il laissait passer le tremblement du doigt tel quel (zigzag en fin de rond).
    float microStopMinGapMs = 50.0f;
    // Un sommet n'est reconnu que si les deux segments bruts font au moins cette longueur : un tremblement
    // (~1 px) inverse la direction et passait pour un angle vif, ce qui injectait le bruit dans le trait.
    float cornerMinSegmentDp = 3.0f;

    // --- Filtrage spatial (pixels de toile) ---
    float minCanvasStepPx = 0.6f;
    // Zone morte à l'écran : tant que le doigt reste à moins de ce rayon du dernier point émis,
    // rien n'est émis. Un doigt immobile tremble de ~1 px : sans cela, le trait repasse sur
    // place et dépose un gros point quand on reste appuyé.
    float stillRadiusDp = 1.0f;
    // Corde tirée à l'écran (dp, 0 = désactivée). Tant que la distance doigt–point reste sous
    // cette longueur, le trait n'avance pas ; au-delà, il avance de (distance − longueur).
    float stringPullDp = 0.0f;

    // --- Pression stylet (pressure >= 0) ---
    float stylusMinPressure = 0.08f;
    float stylusMaxPressure = 1.0f;
    float stylusPressureGamma = 1.0f;

    // --- Pression simulée (sans stylet : vitesse en dp d'écran / ms + touchMajor) ---
    // Prototype calibré sur SM-T510 (1,5 px/dp) à zoom 1 : valeurs divisées par 1,5.
    float simInitialPressure = 0.78f;
    float simInitialSpeedDpPerMs = 0.35f / 1.5f;
    float simMinDtMs = 1.5f;
    float simSpeedAlphaUp = 0.15f;
    float simSpeedAlphaDown = 0.15f;
    float simDwellSpeedThresholdDpPerMs = 0.20f / 1.5f;
    float simDwellGainPerMs = 0.0020f;
    float simDwellDecayPerMs = 0.0040f;
    float simDwellBoost = 0.02f;
    float simSpeedMinDpPerMs = 0.08f / 1.5f;
    float simSpeedRangeDpPerMs = (2.2f * 0.65f) / 1.5f;
    float simSpeedExponent = 0.75f;
    float simSpeedAttenuation = 0.92f;
    // Pression « de corps » selon la vitesse : plage large (0,15 → 1,0) pour qu'un geste rapide affine nettement le trait.
    // (0,72 / 0,34 l'avaient réduite à 0,38 → 0,72, soit presque plus d'affinage.) Le tas au ralenti reste évité par
    // simPressureRisePerDp et simStartPressureMax.
    float simBodyBasePressure = 1.0f;
    float simBodySpeedAttenuation = 0.85f;
    float simMinPressure = 0.05f;
    float simMaxPressure = 1.0f;
    // La pression simulée ne peut monter que de cette valeur par dp parcouru à l'écran.
    // Le modèle « lent = appui fort » ferait sinon gonfler le trait quand on ralentit ou
    // qu'on s'arrête (fin de trait, pause). Immobile, la pression ne bouge plus ; la baisse
    // (accélération) reste immédiate.
    float simPressureRisePerDp = 0.012f;
    // Pression maximale du premier point (simulée) : un doigt part toujours lentement, et « lent = appui fort »
    // donnait un tas au début de chaque trait. La pression monte ensuite avec la distance (simPressureRisePerDp).
    float simStartPressureMax = 0.35f;

    // Poids de la surface de contact (touchMajor) dans mix(p_vitesse, p_contact, w).
    float touchMajorWeight = 0.0f;

    /// Construit un profil à partir d'un unique niveau de stabilisation dans [0, 1].
    static InputProfile fromStabilization(float amount) noexcept;
};

/// Grilles d'affichage reconnues par l'aimantation (mêmes valeurs que ES_GRID_* et GridType).
enum class GridSnapType : int { None = 0, Dots = 1, Squares = 2, Isometric = 3, Thirds = 4 };

/// Aimantation passive à la grille : la direction du trait se verrouille au départ sur un axe de la grille (horizontale
/// ou verticale ; ±30° ou 90° en isométrique), et le trait se cale sur la ligne de grille la plus proche.
struct GridSnapConfig {
    bool enabled = false;
    GridSnapType gridType = GridSnapType::None;
    float spacingPx = 64.0f;    // pixels de toile ; ignoré pour les tiers
    // Taille de la toile, utile aux tiers seulement. Nulle : direction verrouillée, sans calage sur une ligne.
    float canvasW = 0.0f;
    float canvasH = 0.0f;
};

class InputStage {
public:
    // Issue du dernier add() : sert au banc de diagnostic (pourquoi un point n'a pas été émis).
    enum class Outcome : unsigned char {
        None, Duplicate, HoldIgnored, HoldCatchUp, Corner, DeadZone, MinStep, Emitted
    };
    Outcome lastOutcome() const noexcept { return outcome_; }
    // view = matrice 3×3 (ligne par ligne) écran → toile ; dpPerPx = densité d'écran (1 dp = dpPerPx px)
    void begin(const RawSample& s, const InputProfile& p, const float view[9], float dpPerPx);
    // Ajoute les échantillons produits (zéro ou plus) à `out`.
    void add(const RawSample& s, std::vector<StrokeSample>& out);
    // Évalue des échantillons provisoires (prédiction d'affichage) sur une copie légère de l'état,
    // sans effet de bord ni allocation pour stillWindow_.
    void preview(const RawSample* samples, int n, std::vector<StrokeSample>& out) const;
    void end();
    // Fin de trait : émet le point de départ s'il n'a pas encore été émis (appui bref, doigt resté dans
    // la zone morte). À appeler avant end().
    void flushPending(std::vector<StrokeSample>& out);

    /// Réinitialise la plage de touchMajor observée sur la session.
    void resetSession() noexcept;

    /// Temps écoulé en ms depuis le dernier point émis, mis à jour à chaque add().
    double holdDurationMs() const noexcept;

    /// Temps écoulé en ms d'immobilité à l'instant tMs.
    double holdDurationAt(double tMs) const noexcept;

    /// Dernière position brute connue en coordonnées de toile.
    void lastRawCanvas(float& outX, float& outY) const noexcept;

    bool hasPendingFirst() const noexcept { return hasPendingFirst_ || heldCount_ > 0; }
    // Point de départ encore en attente, tel qu'il sera émis (pression de départ plafonnée) : sert à l'affichage
    // seul d'un début de trait (queue vive) avant que le doigt ne sorte de la zone morte.
    StrokeSample pendingFirstForDisplay() const noexcept {
        StrokeSample s = heldCount_ > 0 ? held_[0] : pendingFirst_;
        if (firstIsSimulated_) {
            s.pressure = std::min(s.pressure, profile_.simStartPressureMax);
        }
        snapToGuides(s.x, s.y);
        return s;
    }
    // Ramène un point de toile sur le guide ou l'axe suivi par le trait en cours (sans effet sinon) : pour les points
    // d'affichage que l'appelant construit lui-même (queue vive).
    void snapForDisplay(float& cx, float& cy) const noexcept { snapToGuides(cx, cy); }
    float stringPullDp() const noexcept { return profile_.stringPullDp; }
    float stillRadiusPx() const noexcept { return std::max(0.0f, profile_.stillRadiusDp) * dpPerPx_; }
    double lastSampleTimeMs() const noexcept { return lastSampleTimeMs_; }
    void lastRawScreen(float& sx, float& sy, float& tilt, float& ori) const noexcept {
        sx = prevRaw_.sx;
        sy = prevRaw_.sy;
        tilt = prevRaw_.tilt;
        ori = prevRaw_.orientation;
    }
    void lastEmittedScreen(float& sx, float& sy) const noexcept {
        sx = lastEmittedSx_;
        sy = lastEmittedSy_;
    }

private:
    static constexpr float kRefPxPerDp = 1.5f;
    float speedScale() const noexcept { return kRefPxPerDp / dpPerPx_; }
    void pushRawHistory(const RawSample& s, float cx, float cy, float pressure) noexcept;
    void resetRawHistory(const RawSample& s, float cx, float cy, float pressure) noexcept;
    InputStage cloneForPreview() const noexcept;
    void addStep(const RawSample& s, bool allowHoldCatchUp, std::vector<StrokeSample>& out);
    void resetNotch(float sx, float sy) noexcept;
    void filterTremorNotch(float rawSx, float rawSy, double dtSec, float& outSx, float& outSy) noexcept;
    void filterArcLength(float sx, float sy, float& outSx, float& outSy) noexcept;
    void updateStillWindow(const RawSample& s) noexcept;
    void screenToCanvas(float sx, float sy, float& cx, float& cy) const noexcept;
    void updateTouchMajorRange(float touchMajor) noexcept;
    float computeInitialPressure(const RawSample& s) noexcept;
    float computeEffectivePressure(float fx, float fy, float strokeDistDp, bool useStringPull,
                                   double timestampMs, float hwPressure, float touchMajor) noexcept;
    StrokeSample makeSample(float cx, float cy, double timestampMs, float pressure, float tilt, float orientation) const noexcept;
    bool tryEmitSample(const StrokeSample& sample, std::vector<StrokeSample>& out) noexcept;
    // Émet le point de départ juste avant le premier vrai point, avec une pression calculée sur la vitesse
    // du premier segment (sans cela, la vitesse lissée partait d'une valeur lente fixe et tout début de trait
    // était épais, quelle que soit la vitesse du geste).
    // rawSx/rawSy : position BRUTE du point courant (le filtre 1€ sous-estime la vitesse au démarrage).
    void emitPendingFirst(float rawSx, float rawSy, double tMs, std::vector<StrokeSample>& out) noexcept;
    float pressureFromSpeed(float speedDpPerMs) const noexcept;
    Outcome outcome_ = Outcome::None;
    bool firstIsSimulated_ = false;
    bool derivativeSeeded_ = false;
    float prevRawSegLenPx_ = 0.0f;    // longueur du segment brut précédent   // vitesse du filtre initialisée sur le premier segment brut
    float firstTouchMajor_ = -1.0f;
    float firstRawSx_ = 0.0f, firstRawSy_ = 0.0f;
    double firstRawT_ = 0.0;

    InputProfile profile_{};
    float view_[9] = {1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f};
    float dpPerPx_ = 1.5f;

    OneEuroFilter filter_{};
    bool active_ = false;
    double startTimeMs_ = 0.0;

    // Échantillon initial produit par begin(), émis lors du premier add().
    bool hasPendingFirst_ = false;
    StrokeSample pendingFirst_{};

    // Dernier échantillon brut reçu (détection de sommet entre deux segments).
    RawSample prevRaw_{};
    float prevRawPressure_ = 0.0f;
    float prevRawCanvasX_ = 0.0f;
    float prevRawCanvasY_ = 0.0f;

    // Dernier point émis en coordonnées de toile (seuil 0,6 px).
    bool hasLastEmitted_ = false;
    float lastEmittedX_ = 0.0f;
    float lastEmittedY_ = 0.0f;

public:
    struct PerspectiveGuides {
        int vpCount = 0;     // 0 = off, 1..3 = points de fuite
        float vpX[3]{};
        float vpY[3]{};
        bool snap = false;
    };
    void setPerspectiveGuides(const PerspectiveGuides& g) noexcept { persp_ = g; }

    struct ShapeGuide {
        int type = 0;        // 0 = off, 1 = règle, 2 = ellipse, 3 = règles parallèles, 4 = lignes de vitesse (foyer cx, cy)
        float cx = 0.0f;
        float cy = 0.0f;
        float rx = 200.0f;
        float ry = 120.0f;
        float angleDeg = 0.0f;
        bool snap = false;
    };
    void setShapeGuide(const ShapeGuide& g) noexcept { shapeGuide_ = g; }

    // Prise en compte au prochain begin(). Un guide explicite aimanté (règle, ellipse, perspective) l'emporte.
    void setGridSnap(const GridSnapConfig& g) noexcept { gridSnap_ = g; }

private:
    bool perspectiveSnapActive() const noexcept { return persp_.snap && persp_.vpCount > 0; }
    bool shapeSnapActive() const noexcept { return shapeGuide_.snap && shapeGuide_.type != 0; }
    bool gridSnapActive() const noexcept;
    // Direction du trait observée sur ses premiers pixels : verrouille l'axe le plus proche, ou laisse le trait libre.
    void decideAxis(float cx, float cy) noexcept;
    void alignOriginToGrid() noexcept;
    // Règles parallèles et lignes de vitesse : droite du trait, fixée à sa pose.
    void anchorRuled(float startX, float startY) noexcept;
    // Axe verrouillé, puis règle ou ellipse.
    void snapToGuides(float& cx, float& cy) const noexcept;
    // Émet les points retenus pendant l'observation de la direction, ramenés sur l'axe s'il est verrouillé.
    void releaseHeld(std::vector<StrokeSample>& out) noexcept;

    // Axe suivi par le trait, choisi au begin() : perspective, sinon grille.
    enum class AxisSource { None, Perspective, Grid };
    enum class AxisState { Deciding, Locked, Free };
    PerspectiveGuides persp_{};
    ShapeGuide shapeGuide_{};
    GridSnapConfig gridSnap_{};
    bool ruled_ = false;
    float ruledX_ = 0.0f;
    float ruledY_ = 0.0f;
    float ruledDirX_ = 1.0f;
    float ruledDirY_ = 0.0f;
    AxisSource axisSource_ = AxisSource::None;
    AxisState axisState_ = AxisState::Free;
    float axisOriginX_ = 0.0f;
    float axisOriginY_ = 0.0f;
    float axisDirX_ = 1.0f;
    float axisDirY_ = 0.0f;
    // Points retenus tant que la direction n'est pas décidée : émis tels quels, ils dessinaient un crochet entre le
    // départ et l'axe. Tampon fixe (aucune allocation) ; plein, le trait est un gribouillis et reste libre.
    static constexpr int kHeldCap = 32;
    StrokeSample held_[kHeldCap]{};
    int heldCount_ = 0;
    // Même point en coordonnées d'écran filtrées (zone morte stillRadiusDp).
    float lastEmittedSx_ = 0.0f;
    float lastEmittedSy_ = 0.0f;
    // Position courante de la corde tirée en coordonnées d'écran.
    float pullSx_ = 0.0f;
    float pullSy_ = 0.0f;
    // Horodatages pour holdDurationMs().
    double lastEmittedTimeMs_ = 0.0;
    double lastSampleTimeMs_ = 0.0;

    // Filtre coupe-bande 4-12 Hz (State Variable Filter trapézoïdal).
    double notchIc1X_ = 0.0;
    double notchIc2X_ = 0.0;
    double notchIc1Y_ = 0.0;
    double notchIc2Y_ = 0.0;

    // Moyenne mobile spatiale pondérée par longueur d'arc (tampon circulaire fixe, zéro allocation).
    struct ArcSample {
        float sx = 0.0f;
        float sy = 0.0f;
        float arc = 0.0f;
    };
    static constexpr int kArcWindowCap = 64;
    ArcSample arcWindow_[kArcWindowCap]{};
    int arcHead_ = 0;
    int arcCount_ = 0;
    float arcTotal_ = 0.0f;

    // Historique brut récent (tampon circulaire fixe, zéro allocation) : détection de sommets invariante en cadence.
    struct RawHistSample {
        float sx = 0.0f, sy = 0.0f;
        float cx = 0.0f, cy = 0.0f;
        double tMs = 0.0;
        float pressure = 0.0f, tilt = 0.0f, orientation = 0.0f;
    };
    static constexpr int kRawHistCap = 24;
    RawHistSample rawHist_[kRawHistCap]{};
    int rawHistHead_ = 0;
    int rawHistCount_ = 0;

    // Fenêtre glissante de détection d'immobilité (rattrapage sans bruit vers la moyenne du doigt).
    std::deque<RawSample> stillWindow_;
    bool caughtUpInHold_ = false;
    float holdAnchorSx_ = 0.0f;
    float holdAnchorSy_ = 0.0f;
    float rawStillAnchorSx_ = 0.0f;
    float rawStillAnchorSy_ = 0.0f;
    double rawStillStartMs_ = 0.0;

    // État de la pression simulée (coordonnées d'écran filtrées).
    float prevPressureScreenX_ = 0.0f;
    float prevPressureScreenY_ = 0.0f;
    double lastPressureTimeMs_ = 0.0;
    float smoothedSpeedDpPerMs_ = 0.0f;
    float dwellAccumulator_ = 0.0f;
    float lastSimPressure_ = 0.0f;   // dernière pression simulée émise (limite de montée)

    // Plage de touchMajor observée depuis le début de la session.
    bool hasTouchMajorRange_ = false;
    float touchMajorMin_ = 0.0f;
    float touchMajorMax_ = 0.0f;
};

} // namespace esquisse
