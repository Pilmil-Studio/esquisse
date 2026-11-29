#include "input/InputStage.hpp"

#include <algorithm>
#include <cmath>

namespace esquisse {

namespace {

constexpr float kPi = 3.14159265358979323846f;

float applyStylusCurve(float hwPressure, const InputProfile& p) noexcept {
    const float clamped = std::clamp(hwPressure, p.stylusMinPressure, p.stylusMaxPressure);
    const float gamma = std::max(p.stylusPressureGamma, 1e-4f);
    const float curved = (gamma == 1.0f) ? clamped : std::pow(clamped, gamma);
    return std::clamp(curved, p.stylusMinPressure, p.stylusMaxPressure);
}

} // namespace

void InputStage::resetSession() noexcept {
    hasTouchMajorRange_ = false;
    touchMajorMin_ = 0.0f;
    touchMajorMax_ = 0.0f;
}

double InputStage::holdDurationMs() const noexcept {
    if (!active_) {
        return 0.0;
    }
    return std::max(0.0, lastSampleTimeMs_ - lastEmittedTimeMs_);
}

void InputStage::screenToCanvas(float sx, float sy, float& cx, float& cy) const noexcept {
    const float w = view_[6] * sx + view_[7] * sy + view_[8];
    const float invW = (std::abs(w) > 1e-6f) ? (1.0f / w) : 1.0f;
    cx = (view_[0] * sx + view_[1] * sy + view_[2]) * invW;
    cy = (view_[3] * sx + view_[4] * sy + view_[5]) * invW;
}

void InputStage::updateTouchMajorRange(float touchMajor) noexcept {
    if (touchMajor < 0.0f) {
        return;
    }
    if (!hasTouchMajorRange_) {
        touchMajorMin_ = touchMajor;
        touchMajorMax_ = touchMajor;
        hasTouchMajorRange_ = true;
    } else {
        touchMajorMin_ = std::min(touchMajorMin_, touchMajor);
        touchMajorMax_ = std::max(touchMajorMax_, touchMajor);
    }
}

float InputStage::computeInitialPressure(const RawSample& s) noexcept {
    if (s.pressure >= 0.0f) {
        return applyStylusCurve(s.pressure, profile_);
    }

    smoothedSpeedDpPerMs_ = profile_.simInitialSpeedDpPerMs;
    dwellAccumulator_ = 0.0f;
    lastPressureTimeMs_ = s.tMs;

    float p = profile_.simInitialPressure;
    if (s.touchMajor >= 0.0f && profile_.touchMajorWeight > 0.0f) {
        const float span = touchMajorMax_ - touchMajorMin_;
        if (span > 1e-4f) {
            const float pContact = std::clamp((s.touchMajor - touchMajorMin_) / span, 0.0f, 1.0f);
            const float w = std::clamp(profile_.touchMajorWeight, 0.0f, 1.0f);
            p = p + w * (pContact - p);
        }
    }
    p = std::clamp(p, profile_.simMinPressure, profile_.simMaxPressure);
    lastSimPressure_ = p;
    return p;
}

float InputStage::computeEffectivePressure(
    float fx, float fy, float strokeDistDp, bool useStringPull,
    double timestampMs, float hwPressure, float touchMajor
) noexcept {
    if (hwPressure >= 0.0f) {
        return applyStylusCurve(hwPressure, profile_);
    }

    const float dxDp = (fx - prevPressureScreenX_) / dpPerPx_;
    const float dyDp = (fy - prevPressureScreenY_) / dpPerPx_;
    const float distDp = std::sqrt(dxDp * dxDp + dyDp * dyDp);
    const double dtMs = std::max(static_cast<double>(profile_.simMinDtMs), timestampMs - lastPressureTimeMs_);

    prevPressureScreenX_ = fx;
    prevPressureScreenY_ = fy;
    lastPressureTimeMs_ = timestampMs;

    const float instantSpeedDpPerMs = distDp / static_cast<float>(dtMs);
    const float speedAlpha = (instantSpeedDpPerMs > smoothedSpeedDpPerMs_)
        ? profile_.simSpeedAlphaUp
        : profile_.simSpeedAlphaDown;
    smoothedSpeedDpPerMs_ += speedAlpha * (instantSpeedDpPerMs - smoothedSpeedDpPerMs_);

    if (smoothedSpeedDpPerMs_ < profile_.simDwellSpeedThresholdDpPerMs) {
        dwellAccumulator_ = std::min(1.0f, dwellAccumulator_ + static_cast<float>(dtMs) * profile_.simDwellGainPerMs);
    } else {
        dwellAccumulator_ = std::max(0.0f, dwellAccumulator_ - static_cast<float>(dtMs) * profile_.simDwellDecayPerMs);
    }

    const float safeRange = std::max(profile_.simSpeedRangeDpPerMs, 1e-6f);
    const float speedNorm = std::clamp((smoothedSpeedDpPerMs_ - profile_.simSpeedMinDpPerMs) / safeRange, 0.0f, 1.0f);
    const float curvedSpeed = std::pow(speedNorm, profile_.simSpeedExponent);
    const float pSpeed = 1.0f - curvedSpeed * profile_.simSpeedAttenuation + dwellAccumulator_ * profile_.simDwellBoost;

    float p = pSpeed;
    if (touchMajor >= 0.0f && profile_.touchMajorWeight > 0.0f) {
        const float span = touchMajorMax_ - touchMajorMin_;
        if (span > 1e-4f) {
            const float pContact = std::clamp((touchMajor - touchMajorMin_) / span, 0.0f, 1.0f);
            const float w = std::clamp(profile_.touchMajorWeight, 0.0f, 1.0f);
            p = pSpeed + w * (pContact - pSpeed);
        }
    }
    p = std::clamp(p, profile_.simMinPressure, profile_.simMaxPressure);
    // Montée limitée par la distance parcourue (après la corde) : ralentir ou s'arrêter ne fait plus grossir le trait.
    const float riseDistDp = useStringPull ? strokeDistDp : distDp;
    const float maxRise = std::max(0.0f, profile_.simPressureRisePerDp) * riseDistDp;
    p = std::min(p, lastSimPressure_ + maxRise);
    lastSimPressure_ = p;
    return p;
}

float InputStage::pressureFromSpeed(float speedDpPerMs) const noexcept {
    const float safeRange = std::max(profile_.simSpeedRangeDpPerMs, 1e-6f);
    const float speedNorm = std::clamp((speedDpPerMs - profile_.simSpeedMinDpPerMs) / safeRange, 0.0f, 1.0f);
    const float curvedSpeed = std::pow(speedNorm, profile_.simSpeedExponent);
    return std::clamp(1.0f - curvedSpeed * profile_.simSpeedAttenuation, profile_.simMinPressure, profile_.simMaxPressure);
}

void InputStage::emitPendingFirst(float rawSx, float rawSy, double tMs, std::vector<StrokeSample>& out) noexcept {
    if (!hasPendingFirst_) {
        return;
    }
    hasPendingFirst_ = false;
    if (firstIsSimulated_) {
        const float dxDp = (rawSx - firstRawSx_) / dpPerPx_;
        const float dyDp = (rawSy - firstRawSy_) / dpPerPx_;
        const double dtMs = std::max(static_cast<double>(profile_.simMinDtMs), tMs - firstRawT_);
        const float speed = std::sqrt(dxDp * dxDp + dyDp * dyDp) / static_cast<float>(dtMs);
        smoothedSpeedDpPerMs_ = speed;          // la vitesse lissée part de la vitesse réelle du geste
        float p = pressureFromSpeed(speed);
        if (firstTouchMajor_ >= 0.0f && profile_.touchMajorWeight > 0.0f) {
            const float span = touchMajorMax_ - touchMajorMin_;
            if (span > 1e-4f) {
                const float pContact = std::clamp((firstTouchMajor_ - touchMajorMin_) / span, 0.0f, 1.0f);
                const float w = std::clamp(profile_.touchMajorWeight, 0.0f, 1.0f);
                p = std::clamp(p + w * (pContact - p), profile_.simMinPressure, profile_.simMaxPressure);
            }
        }
        p = std::min(p, profile_.simStartPressureMax);
        pendingFirst_.pressure = p;
        lastSimPressure_ = p;
    }
    out.push_back(pendingFirst_);
}

void InputStage::flushPending(std::vector<StrokeSample>& out) {
    if (hasPendingFirst_) {
        hasPendingFirst_ = false;               // appui bref : pression initiale du profil
        if (firstIsSimulated_) {
            // Sans mouvement, la pression initiale (0,78) donnait un point plus gros qu'un début de trait.
            pendingFirst_.pressure = std::min(pendingFirst_.pressure, profile_.simStartPressureMax);
        }
        out.push_back(pendingFirst_);
    }
}

StrokeSample InputStage::makeSample(
    float cx, float cy, double timestampMs, float pressure, float tilt, float orientation
) const noexcept {
    StrokeSample out{};
    out.x = cx;
    out.y = cy;
    out.t = static_cast<float>(std::max(0.0, timestampMs - startTimeMs_));
    out.pressure = pressure;
    out.tilt = tilt;
    out.orientation = orientation;
    return out;
}

bool InputStage::tryEmitSample(const StrokeSample& sample, std::vector<StrokeSample>& out) noexcept {
    if (hasLastEmitted_) {
        const float dx = sample.x - lastEmittedX_;
        const float dy = sample.y - lastEmittedY_;
        if (dx * dx + dy * dy < profile_.minCanvasStepPx * profile_.minCanvasStepPx) {
            return false;
        }
    }
    hasLastEmitted_ = true;
    lastEmittedX_ = sample.x;
    lastEmittedY_ = sample.y;
    out.push_back(sample);
    return true;
}

void InputStage::begin(const RawSample& s, const InputProfile& p, const float view[9], float dpPerPx) {
    profile_ = p;
    if (view != nullptr) {
        for (int i = 0; i < 9; ++i) {
            view_[i] = view[i];
        }
    } else {
        view_[0] = 1.0f; view_[1] = 0.0f; view_[2] = 0.0f;
        view_[3] = 0.0f; view_[4] = 1.0f; view_[5] = 0.0f;
        view_[6] = 0.0f; view_[7] = 0.0f; view_[8] = 1.0f;
    }
    dpPerPx_ = (dpPerPx > 1e-4f) ? dpPerPx : 1.5f;

    filter_.setParams(profile_.minCutoffHz, profile_.beta, profile_.dCutoffHz);
    prevRawSegLenPx_ = 0.0f;
    derivativeSeeded_ = false;
    filter_.reset();
    const auto [fx, fy] = filter_.filter(s.sx, s.sy, s.tMs);

    float cx = 0.0f;
    float cy = 0.0f;
    screenToCanvas(fx, fy, cx, cy);

    active_ = true;
    startTimeMs_ = s.tMs;
    lastEmittedTimeMs_ = s.tMs;
    lastSampleTimeMs_ = s.tMs;
    updateTouchMajorRange(s.touchMajor);

    prevPressureScreenX_ = fx;
    prevPressureScreenY_ = fy;
    const float effP = computeInitialPressure(s);

    pendingFirst_ = makeSample(cx, cy, s.tMs, effP, s.tilt, s.orientation);
    hasPendingFirst_ = true;
    firstIsSimulated_ = (s.pressure < 0.0f);
    firstTouchMajor_ = s.touchMajor;
    firstRawSx_ = s.sx;
    firstRawSy_ = s.sy;
    firstRawT_ = s.tMs;

    hasLastEmitted_ = true;
    lastEmittedX_ = cx;
    lastEmittedY_ = cy;
    lastEmittedSx_ = fx;
    lastEmittedSy_ = fy;
    pullSx_ = fx;
    pullSy_ = fy;

    prevRaw_ = s;
    prevRawPressure_ = effP;
    prevRawCanvasX_ = cx;
    prevRawCanvasY_ = cy;
}

void InputStage::add(const RawSample& s, std::vector<StrokeSample>& out) {
    if (!active_) {
        return;
    }

    lastSampleTimeMs_ = std::max(lastSampleTimeMs_, s.tMs);

    updateTouchMajorRange(s.touchMajor);

    const double actualDtSec = (s.tMs - filter_.prevTimestampMs()) * 0.001;
    const double segDtSec = (actualDtSec > 1e-4) ? actualDtSec : (1.0 / 120.0);

    const float rawDx = (s.sx - prevRaw_.sx) / static_cast<float>(segDtSec);
    const float rawDy = (s.sy - prevRaw_.sy) / static_cast<float>(segDtSec);
    const float rawSpeedSq = rawDx * rawDx + rawDy * rawDy;

    // Démarrage : la dérivée du 1€ Filter part de zéro et se lisse à dCutoff (1 Hz) : il lui fallait ~300 ms pour
    // atteindre la vitesse du doigt, et le trait rampait derrière lui au début (mesuré : 16 px de retard à 50 ms).
    // On l'initialise avec la vitesse brute du premier segment.
    // Seulement quand le doigt a vraiment quitté la zone morte : un tremblement sur place ne doit pas compter.
    if (!derivativeSeeded_) {
        const float mdx = s.sx - firstRawSx_;
        const float mdy = s.sy - firstRawSy_;
        const float stillPx = std::max(0.0f, profile_.stillRadiusDp) * dpPerPx_;
        const double elapsedSec = (s.tMs - firstRawT_) * 0.001;
        if (elapsedSec > 1e-4 && mdx * mdx + mdy * mdy > stillPx * stillPx) {
            const float vx = mdx / static_cast<float>(elapsedSec);
            const float vy = mdy / static_cast<float>(elapsedSec);
            filter_.resetTo(filter_.prevX(), filter_.prevY(), vx, vy, filter_.prevTimestampMs());
            derivativeSeeded_ = true;
        }
    }

    const float prevDx = filter_.smoothedDx();
    const float prevDy = filter_.smoothedDy();
    const float prevSpeedSq = prevDx * prevDx + prevDy * prevDy;

    const float minPrevSq = profile_.cornerMinPrevSpeedPxPerSec * profile_.cornerMinPrevSpeedPxPerSec;
    const float minCurSq = profile_.cornerMinCurSpeedPxPerSec * profile_.cornerMinCurSpeedPxPerSec;
    const float microStopSq = profile_.microStopSpeedPxPerSec * profile_.microStopSpeedPxPerSec;

    bool cornerDetected = false;
    const float curSegLenPx = std::hypot(s.sx - prevRaw_.sx, s.sy - prevRaw_.sy);
    const float minSegPx = std::max(0.0f, profile_.cornerMinSegmentDp) * dpPerPx_;
    if (prevSpeedSq > minPrevSq && rawSpeedSq > minCurSq &&
        curSegLenPx >= minSegPx && prevRawSegLenPx_ >= minSegPx) {
        const float dot = (prevDx * rawDx + prevDy * rawDy) /
                          (std::sqrt(prevSpeedSq) * std::sqrt(rawSpeedSq));
        const float cosThreshold = std::cos(profile_.cornerAngleDeg * kPi / 180.0f);
        if (dot < cosThreshold) {
            cornerDetected = true;
        }
    }

    const bool useStringPull = profile_.stringPullDp > 0.0f;
    float fx = s.sx;
    float fy = s.sy;
    if (cornerDetected) {
        if (!useStringPull) {
            // Émettre le sommet brut précédent si distinct, puis recaler le filtre sur le point courant.
            const StrokeSample vertexSample = makeSample(
                prevRawCanvasX_, prevRawCanvasY_, prevRaw_.tMs,
                prevRawPressure_, prevRaw_.tilt, prevRaw_.orientation);
            emitPendingFirst(prevRaw_.sx, prevRaw_.sy, prevRaw_.tMs, out);
            if (tryEmitSample(vertexSample, out)) {
                lastEmittedSx_ = prevRaw_.sx;
                lastEmittedSy_ = prevRaw_.sy;
                lastEmittedTimeMs_ = std::max(lastEmittedTimeMs_, prevRaw_.tMs);
                prevPressureScreenX_ = prevRaw_.sx;
                prevPressureScreenY_ = prevRaw_.sy;
                lastPressureTimeMs_ = prevRaw_.tMs;
            }
        }
        // Après un sommet, le filtre repart à la vitesse réelle du doigt (et non de zéro, ce qui recréait le retard).
        filter_.resetTo(s.sx, s.sy, rawDx, rawDy, s.tMs);
    } else if (actualDtSec * 1000.0 >= profile_.microStopMinGapMs && rawSpeedSq < microStopSq) {
        // Micro-arrêt : recaler l'état du filtre sur le point brut pour supprimer le retard accumulé.
        filter_.resetTo(s.sx, s.sy, 0.0f, 0.0f, s.tMs);
    } else {
        const auto filtered = filter_.filter(s.sx, s.sy, s.tMs);
        fx = filtered.first;
        fy = filtered.second;
    }

    float strokeSx = fx;
    float strokeSy = fy;
    if (useStringPull) {
        const float pullPx = profile_.stringPullDp * dpPerPx_;
        const float pullDx = fx - pullSx_;
        const float pullDy = fy - pullSy_;
        const float pullDist = std::hypot(pullDx, pullDy);
        if (pullDist > pullPx && pullDist > 1e-6f) {
            const float advance = pullDist - pullPx;
            const float ratio = advance / pullDist;
            pullSx_ += pullDx * ratio;
            pullSy_ += pullDy * ratio;
        }
        strokeSx = pullSx_;
        strokeSy = pullSy_;
    }

    float cx = 0.0f;
    float cy = 0.0f;
    screenToCanvas(strokeSx, strokeSy, cx, cy);

    float rawCx = 0.0f;
    float rawCy = 0.0f;
    screenToCanvas(s.sx, s.sy, rawCx, rawCy);

    // Vérifier la distance minimale de 0,6 px de toile et la zone morte avant de faire avancer la pression.
    const float stepDx = cx - lastEmittedX_;
    const float stepDy = cy - lastEmittedY_;
    const float stillPx = std::max(0.0f, profile_.stillRadiusDp) * dpPerPx_;
    const float sDx = strokeSx - lastEmittedSx_;
    const float sDy = strokeSy - lastEmittedSy_;
    const float strokeMoveSq = sDx * sDx + sDy * sDy;
    const bool insideDeadZone = strokeMoveSq < stillPx * stillPx;
    const bool zeroMoveWithString = useStringPull && strokeMoveSq <= 1e-12f;
    if (hasLastEmitted_ &&
        (zeroMoveWithString || insideDeadZone ||
         stepDx * stepDx + stepDy * stepDy < profile_.minCanvasStepPx * profile_.minCanvasStepPx)) {
        prevRawSegLenPx_ = curSegLenPx;
        prevRaw_ = s;
        prevRawCanvasX_ = rawCx;
        prevRawCanvasY_ = rawCy;
        return;
    }

    const float strokeDistDp = std::sqrt(strokeMoveSq) / dpPerPx_;
    // D'abord le point de départ : sa pression se calcule sur le segment départ → ce point,
    // avant que computeEffectivePressure ne déplace la référence de vitesse.
    emitPendingFirst(s.sx, s.sy, s.tMs, out);
    const float effP = computeEffectivePressure(
        fx, fy, strokeDistDp, useStringPull, s.tMs, s.pressure, s.touchMajor);
    const StrokeSample emitted = makeSample(cx, cy, s.tMs, effP, s.tilt, s.orientation);
    if (tryEmitSample(emitted, out)) {
        lastEmittedSx_ = strokeSx;
        lastEmittedSy_ = strokeSy;
        lastEmittedTimeMs_ = std::max(lastEmittedTimeMs_, s.tMs);
    }

    prevRawSegLenPx_ = curSegLenPx;
    prevRaw_ = s;
    prevRawPressure_ = effP;
    prevRawCanvasX_ = rawCx;
    prevRawCanvasY_ = rawCy;
}

void InputStage::end() {
    active_ = false;
    hasPendingFirst_ = false;
    hasLastEmitted_ = false;
    pullSx_ = 0.0f;
    pullSy_ = 0.0f;
    lastEmittedTimeMs_ = 0.0;
    lastSampleTimeMs_ = 0.0;
    filter_.reset();
}

} // namespace esquisse
