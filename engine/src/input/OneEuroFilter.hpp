#pragma once

#include <cmath>
#include <utility>

namespace esquisse {

/**
 * 1€ Filter (Casiez, Roussel & Vogel, ACM CHI 2012).
 * Filtre passe-bas adaptatif sur deux composantes (x, y) en coordonnées d'écran.
 */
class OneEuroFilter {
public:
    OneEuroFilter(float minCutoffHz = 1.2f, float beta = 0.015f, float dCutoffHz = 1.0f, float speedScale = 1.0f) noexcept
        : minCutoffHz_(minCutoffHz), beta_(beta), dCutoffHz_(dCutoffHz), speedScale_(speedScale) {}

    void reset() noexcept {
        initialized_ = false;
        prevX_ = 0.0f;
        prevY_ = 0.0f;
        prevRawX_ = 0.0f;
        prevRawY_ = 0.0f;
        prevDx_ = 0.0f;
        prevDy_ = 0.0f;
        prevTimestampMs_ = 0.0;
    }

    /// Replace l'état interne du filtre sur un point brut (préservation des sommets / micro-arrêt).
    void resetTo(float x, float y, float dx, float dy, double timestampMs) noexcept {
        initialized_ = true;
        prevX_ = x;
        prevY_ = y;
        prevRawX_ = x;
        prevRawY_ = y;
        prevDx_ = dx;
        prevDy_ = dy;
        prevTimestampMs_ = timestampMs;
    }

    void setParams(float minCutoffHz, float beta, float dCutoffHz = 1.0f, float speedScale = 1.0f) noexcept {
        minCutoffHz_ = minCutoffHz;
        beta_ = beta;
        dCutoffHz_ = dCutoffHz;
        speedScale_ = speedScale;
    }

    void setSpeedScale(float speedScale) noexcept { speedScale_ = speedScale; }

    std::pair<float, float> filter(float x, float y, double timestampMs) noexcept {
        if (!initialized_) {
            resetTo(x, y, 0.0f, 0.0f, timestampMs);
            return {x, y};
        }

        double dtSec = (timestampMs - prevTimestampMs_) * 0.001;
        if (dtSec <= 1e-4) {
            dtSec = 1.0 / 120.0;
        }
        prevTimestampMs_ = prevTimestampMs_ > timestampMs ? prevTimestampMs_ : timestampMs;

        // Dérivée discrète sur les entrées brutes (Casiez et al. 2012).
        const float dx = (x - prevRawX_) / static_cast<float>(dtSec);
        const float dy = (y - prevRawY_) / static_cast<float>(dtSec);
        prevRawX_ = x;
        prevRawY_ = y;

        const float aD = alpha(dtSec, dCutoffHz_);
        const float edx = lerp(prevDx_, dx, aD);
        const float edy = lerp(prevDy_, dy, aD);
        prevDx_ = edx;
        prevDy_ = edy;

        const float speed = std::sqrt(edx * edx + edy * edy) * speedScale_;
        const float cutoff = minCutoffHz_ + beta_ * speed;
        const float a = alpha(dtSec, cutoff);

        prevX_ = lerp(prevX_, x, a);
        prevY_ = lerp(prevY_, y, a);
        return {prevX_, prevY_};
    }

    bool isInitialized() const noexcept { return initialized_; }
    float prevX() const noexcept { return prevX_; }
    float prevY() const noexcept { return prevY_; }
    float smoothedDx() const noexcept { return prevDx_; }
    float smoothedDy() const noexcept { return prevDy_; }
    double prevTimestampMs() const noexcept { return prevTimestampMs_; }

private:
    static constexpr float kPi = 3.14159265358979323846f;

    static float alpha(double dtSec, float cutoffHz) noexcept {
        const float safeCutoff = cutoffHz > 1e-4f ? cutoffHz : 1e-4f;
        const float tau = 1.0f / (2.0f * kPi * safeCutoff);
        return 1.0f / (1.0f + tau / static_cast<float>(dtSec));
    }

    static float lerp(float a, float b, float t) noexcept {
        return a + (b - a) * t;
    }

    float minCutoffHz_;
    float beta_;
    float dCutoffHz_;
    float speedScale_ = 1.0f;
    bool initialized_ = false;
    float prevX_ = 0.0f;
    float prevY_ = 0.0f;
    float prevRawX_ = 0.0f;
    float prevRawY_ = 0.0f;
    float prevDx_ = 0.0f;
    float prevDy_ = 0.0f;
    double prevTimestampMs_ = 0.0;
};

} // namespace esquisse
