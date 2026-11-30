#pragma once

#include "input/InputStage.hpp"
#include "input/OneEuroFilter.hpp"

#include <cmath>
#include <cstddef>
#include <vector>

namespace esquisse {

/**
 * Mode ombrage : donne une inclinaison virtuelle et un azimut simulé aux échantillons du doigt.
 *
 * Les échantillons qui ont déjà une inclinaison réelle (tilt != 0 : stylet) ne sont pas modifiés. Les autres
 * reçoivent `tilt = tiltRad` et `orientation` = azimut, soit la direction de la tangente du trait + 90° (la mine
 * couchée s'étale de part et d'autre du trait, comme un crayon tenu à plat).
 *
 * Départ du trait : tant que le doigt n'a pas parcouru kSeedPx en ligne droite depuis le point de pose, la direction est
 * trop incertaine (un écart de 1 px fait tourner la tangente de plusieurs dizaines de degrés). L'azimut provisoire est
 * alors la corde depuis le point de pose (dès kProvisionalPx), puis la corde sert de graine au filtre ; à ce moment, les
 * échantillons du même lot qui l'attendaient sont recalés sur l'azimut établi.
 * Ensuite la tangente est une moyenne exponentielle des déplacements (fenêtre d'environ kTangentWindowPx de trait),
 * et l'angle passe dans un 1€ filter sur l'angle déplié (pas de saut au passage −π/π). L'azimut est figé quand la
 * vitesse est quasi nulle : un tremblement du doigt ne fait pas tourner le tampon.
 *
 * L'état dépend de l'historique du trait : c'est pourquoi le moteur applique cette étape avant le journal, qui
 * enregistre les échantillons déjà transformés (cf. RecordCodec.hpp).
 */
class ShadingStage {
public:
    static constexpr float kDefaultTiltRad = 1.05f;      // ≈ 60°
    static constexpr float kTangentWindowPx = 12.0f;     // longueur de trait sur laquelle la tangente est moyennée
    static constexpr float kFreezeSpeedPxPerMs = 0.02f;  // 20 px/s : en dessous, l'azimut ne bouge plus
    static constexpr float kSeedPx = 12.0f;              // corde minimale pour établir l'azimut filtré
    static constexpr float kProvisionalPx = 3.0f;        // corde minimale pour un azimut provisoire

    void setOptions(bool on, float tiltRad) noexcept {
        enabled_ = on;
        tiltRad_ = tiltRad;
    }
    bool enabled() const noexcept { return enabled_; }
    float tiltRad() const noexcept { return tiltRad_; }
    /// Dernier azimut calculé (0 avant le premier déplacement) : sert aux affichages provisoires.
    float azimuth() const noexcept { return azimuth_; }

    /// Début de trait : remet l'état à zéro.
    void beginStroke() noexcept {
        hasPrev_ = false;
        hasAzimuth_ = false;
        dirX_ = 0.0f;
        dirY_ = 0.0f;
        unwrapped_ = 0.0f;
        azimuth_ = 0.0f;
        filter_.setParams(kMinCutoffHz, kBeta, kDCutoffHz);
        filter_.reset();
    }

    /// Transforme les échantillons de `v` dans l'ordre d'émission.
    void apply(std::vector<StrokeSample>& v) noexcept {
        if (!enabled_) {
            return;
        }
        std::size_t firstPending = v.size(); // premier échantillon du lot posé avant que l'azimut soit établi
        for (std::size_t i = 0; i < v.size(); ++i) {
            StrokeSample& s = v[i];
            const bool hadAzimuth = hasAzimuth_;
            update(s.x, s.y, s.t);
            if (s.tilt == 0.0f) {
                s.tilt = tiltRad_;
                s.orientation = azimuth_;
                if (!hasAzimuth_ && firstPending == v.size()) {
                    firstPending = i;
                }
            }
            if (!hadAzimuth && hasAzimuth_) {
                // Azimut tout juste établi : les échantillons en attente dans ce lot le reprennent.
                for (std::size_t j = firstPending; j < i; ++j) {
                    if (v[j].tilt == tiltRad_) {
                        v[j].orientation = azimuth_;
                    }
                }
                firstPending = v.size();
            }
        }
    }

private:
    static constexpr float kPi = 3.14159265358979323846f;
    static constexpr float kTwoPi = 6.28318530717958647692f;
    static constexpr float kMinCutoffHz = 2.0f;
    static constexpr float kBeta = 0.3f;
    static constexpr float kDCutoffHz = 1.0f;

    static float wrapToPi(float a) noexcept {
        while (a > kPi) {
            a -= kTwoPi;
        }
        while (a <= -kPi) {
            a += kTwoPi;
        }
        return a;
    }

    void update(float x, float y, float tMs) noexcept {
        if (!hasPrev_) {
            hasPrev_ = true;
            startX_ = prevX_ = x;
            startY_ = prevY_ = y;
            prevT_ = tMs;
            return;
        }
        const float dx = x - prevX_;
        const float dy = y - prevY_;
        const float ds = std::sqrt(dx * dx + dy * dy);
        const float dt = tMs - prevT_;
        prevX_ = x;
        prevY_ = y;
        prevT_ = tMs;

        if (!hasAzimuth_) {
            const float cx = x - startX_;
            const float cy = y - startY_;
            const float chord = std::sqrt(cx * cx + cy * cy);
            if (chord < kProvisionalPx) {
                return;
            }
            const float chordAngle = wrapToPi(std::atan2(cy, cx) + 0.5f * kPi);
            azimuth_ = chordAngle;
            if (chord >= kSeedPx) {
                dirX_ = cx;
                dirY_ = cy;
                unwrapped_ = chordAngle;
                filter_.reset();
                filter_.filter(unwrapped_, 0.0f, tMs);
                hasAzimuth_ = true;
            }
            return;
        }

        if (ds < 1e-4f) {
            return;
        }
        // Quasi immobile : on ne touche ni à la tangente ni au filtre (le dernier azimut est conservé).
        if (dt > 1e-3f && ds / dt < kFreezeSpeedPxPerMs) {
            return;
        }

        const float w = std::exp(-ds / kTangentWindowPx);
        dirX_ = dirX_ * w + dx;
        dirY_ = dirY_ * w + dy;
        const float target = std::atan2(dirY_, dirX_) + 0.5f * kPi;
        // Angle déplié : toujours à moins de π de la valeur précédente, donc continu au passage −π/π.
        unwrapped_ += wrapToPi(target - unwrapped_);
        unwrapped_ = filter_.filter(unwrapped_, 0.0f, tMs).first;
        azimuth_ = wrapToPi(unwrapped_);
    }

    bool enabled_ = false;
    float tiltRad_ = kDefaultTiltRad;

    bool hasPrev_ = false;
    bool hasAzimuth_ = false;
    float startX_ = 0.0f;
    float startY_ = 0.0f;
    float prevX_ = 0.0f;
    float prevY_ = 0.0f;
    float prevT_ = 0.0f;
    float dirX_ = 0.0f;
    float dirY_ = 0.0f;
    float unwrapped_ = 0.0f;
    float azimuth_ = 0.0f;
    OneEuroFilter filter_{kMinCutoffHz, kBeta, kDCutoffHz};
};

} // namespace esquisse
