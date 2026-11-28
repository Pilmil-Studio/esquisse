#pragma once

#include <cmath>
#include <numbers>

namespace esquisse {

/**
 * 1€ Filter (Casiez, Roussel & Vogel, ACM CHI 2012) avec préservation
 * automatique des sommets lors d'un changement brusque de direction.
 */
class OneEuroFilter {
public:
    OneEuroFilter(float minCutoffHz = 1.2f, float beta = 0.015f, float dCutoffHz = 1.0f) noexcept
        : minCutoffHz_(minCutoffHz), beta_(beta), dCutoffHz_(dCutoffHz) {}

    void reset() noexcept {
        initialized_ = false;
        prevX_ = prevY_ = 0.0f;
        prevDx_ = prevDy_ = 0.0f;
        prevTimestampMs_ = 0.0;
    }

    void setParams(float minCutoffHz, float beta) noexcept {
        minCutoffHz_ = minCutoffHz;
        beta_ = beta;
    }

    std::pair<float, float> filter(float x, float y, double timestampMs) noexcept {
        if (!initialized_) {
            initialized_ = true;
            prevX_ = x;
            prevY_ = y;
            prevDx_ = 0.0f;
            prevDy_ = 0.0f;
            prevTimestampMs_ = timestampMs;
            return {x, y};
        }

        double dtSec = (timestampMs - prevTimestampMs_) * 0.001;
        if (dtSec <= 1e-4) {
            dtSec = 1.0 / 120.0;
        }
        prevTimestampMs_ = timestampMs;

        const float dx = (x - prevX_) / static_cast<float>(dtSec);
        const float dy = (y - prevY_) / static_cast<float>(dtSec);

        // Détection de vrai sommet (virage brusque > ~85 deg à vitesse significative) :
        // réduit l'inertie pour ne pas arrondir les angles vifs sans casser le lissage lent.
        const float prevSpeedSq = prevDx_ * prevDx_ + prevDy_ * prevDy_;
        const float curSpeedSq = dx * dx + dy * dy;
        if (prevSpeedSq > 1600.0f && curSpeedSq > 10000.0f) {
            const float dot = (prevDx_ * dx + prevDy_ * dy) /
                              (std::sqrt(prevSpeedSq) * std::sqrt(curSpeedSq));
            if (dot < 0.1f) {
                prevX_ = x;
                prevY_ = y;
                prevDx_ = dx * 0.5f;
                prevDy_ = dy * 0.5f;
                return {x, y};
            }
        }

        const float aD = alpha(dtSec, dCutoffHz_);
        const float edx = lerp(prevDx_, dx, aD);
        const float edy = lerp(prevDy_, dy, aD);
        prevDx_ = edx;
        prevDy_ = edy;

        const float speed = std::sqrt(edx * edx + edy * edy);
        const float cutoff = minCutoffHz_ + beta_ * speed;
        const float a = alpha(dtSec, cutoff);

        prevX_ = lerp(prevX_, x, a);
        prevY_ = lerp(prevY_, y, a);
        return {prevX_, prevY_};
    }

private:
    static float alpha(double dtSec, float cutoffHz) noexcept {
        const float tau = 1.0f / (2.0f * std::numbers::pi_v<float> * cutoffHz);
        return 1.0f / (1.0f + tau / static_cast<float>(dtSec));
    }

    static float lerp(float a, float b, float t) noexcept {
        return a + (b - a) * t;
    }

    float minCutoffHz_;
    float beta_;
    float dCutoffHz_;
    bool initialized_ = false;
    float prevX_ = 0.0f;
    float prevY_ = 0.0f;
    float prevDx_ = 0.0f;
    float prevDy_ = 0.0f;
    double prevTimestampMs_ = 0.0;
};

} // namespace esquisse
