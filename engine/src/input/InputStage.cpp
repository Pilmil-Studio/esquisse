#include "input/InputStage.hpp"
#include "innovations/PcStudioTools.hpp"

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

float interp4(float t, float v0, float v25, float v50, float v100) noexcept {
    if (t <= 0.25f) {
        return v0 + (v25 - v0) * (t / 0.25f);
    }
    if (t <= 0.50f) {
        return v25 + (v50 - v25) * ((t - 0.25f) / 0.25f);
    }
    return v50 + (v100 - v50) * ((t - 0.50f) / 0.50f);
}

} // namespace

InputProfile InputProfile::fromStabilization(float amount) noexcept {
    InputProfile p{};
    const float t = std::clamp(amount, 0.0f, 1.0f);
    if (t <= 0.0f) {
        return p;
    }
    p.minCutoffHz = interp4(t, 1.20f, 0.90f, 0.60f, 0.30f);
    p.beta = interp4(t, 0.015f, 0.020f, 0.032f, 0.022f);
    p.dCutoffHz = interp4(t, 1.00f, 0.85f, 0.70f, 0.45f);
    p.stylusMinCutoffHz = interp4(t, 10.0f, 6.0f, 3.0f, 1.0f);
    p.tremorNotchBlend = interp4(t, 0.0f, 0.50f, 0.90f, 1.00f);
    p.tremorNotchFreqHz = (t <= 0.50f) ? 7.2f : (7.2f - 0.2f * ((t - 0.50f) / 0.50f));
    p.tremorNotchQMin = (t <= 0.50f) ? 0.95f : (0.95f - 0.20f * ((t - 0.50f) / 0.50f));
    p.tremorNotchQMax = (t <= 0.50f) ? 1.75f : (1.75f - 0.35f * ((t - 0.50f) / 0.50f));
    p.arcSmoothDp = interp4(t, 0.0f, 2.2f, 3.6f, 6.0f);
    p.stringPullDp = (t <= 0.60f) ? 0.0f : (20.0f * ((t - 0.60f) / 0.40f));
    return p;
}

void InputStage::resetSession() noexcept {
    hasTouchMajorRange_ = false;
    touchMajorMin_ = 0.0f;
    touchMajorMax_ = 0.0f;
}

double InputStage::holdDurationMs() const noexcept {
    if (!active_) {
        return 0.0;
    }
    return std::max(0.0, std::min(lastSampleTimeMs_ - lastEmittedTimeMs_, lastSampleTimeMs_ - rawStillStartMs_));
}

double InputStage::holdDurationAt(double tMs) const noexcept {
    if (!active_) {
        return 0.0;
    }
    return std::max(0.0, std::min(tMs - lastEmittedTimeMs_, tMs - rawStillStartMs_));
}

void InputStage::lastRawCanvas(float& outX, float& outY) const noexcept {
    outX = prevRawCanvasX_;
    outY = prevRawCanvasY_;
}

void InputStage::resetNotch(float sx, float sy) noexcept {
    notchIc1X_ = 0.0;
    notchIc2X_ = sx;
    notchIc1Y_ = 0.0;
    notchIc2Y_ = sy;
}

void InputStage::pushRawHistory(const RawSample& s, float cx, float cy, float pressure) noexcept {
    if (rawHistCount_ > 0) {
        const RawHistSample& prev = rawHist_[rawHistHead_];
        if (std::fabs(s.tMs - prev.tMs) <= 1e-4 &&
            std::hypot(s.sx - prev.sx, s.sy - prev.sy) <= 1e-4f) {
            return;
        }
    }
    rawHistHead_ = (rawHistHead_ + 1) % kRawHistCap;
    rawHist_[rawHistHead_] = {s.sx, s.sy, cx, cy, s.tMs, pressure, s.tilt, s.orientation};
    if (rawHistCount_ < kRawHistCap) {
        ++rawHistCount_;
    }
}

void InputStage::resetRawHistory(const RawSample& s, float cx, float cy, float pressure) noexcept {
    rawHistHead_ = 0;
    rawHistCount_ = 1;
    rawHist_[0] = {s.sx, s.sy, cx, cy, s.tMs, pressure, s.tilt, s.orientation};
}

void InputStage::filterTremorNotch(float rawSx, float rawSy, double dtSec, float& outSx, float& outSy) noexcept {
    const float blend = std::clamp(profile_.tremorNotchBlend, 0.0f, 1.0f);
    if (blend <= 0.0f) {
        outSx = rawSx;
        outSy = rawSy;
        return;
    }
    const double fs = std::clamp(1.0 / std::max(dtSec, 1e-4), 30.0, 500.0);
    const float spdEst = std::hypot(filter_.smoothedDx(), filter_.smoothedDy()) * speedScale();
    const float tSpd = std::clamp((spdEst - 300.0f) / 1200.0f, 0.0f, 1.0f);
    const double q = std::max(0.2, static_cast<double>(profile_.tremorNotchQMin + tSpd * (profile_.tremorNotchQMax - profile_.tremorNotchQMin)));
    const double f0 = std::min(static_cast<double>(profile_.tremorNotchFreqHz), 0.42 * fs);

    // SVF trapézoïdal sans saut DC
    const double g = std::tan(static_cast<double>(kPi) * f0 / fs);
    const double k = 1.0 / q;
    const double a1 = 1.0 / (1.0 + g * (g + k));
    const double a2 = g * a1;
    const double a3 = g * a2;

    const double v3x = static_cast<double>(rawSx) - notchIc2X_;
    const double v1x = a1 * notchIc1X_ + a2 * v3x;
    const double v2x = notchIc2X_ + a2 * notchIc1X_ + a3 * v3x;
    notchIc1X_ = 2.0 * v1x - notchIc1X_;
    notchIc2X_ = 2.0 * v2x - notchIc2X_;
    outSx = rawSx - blend * static_cast<float>(k * v1x);

    const double v3y = static_cast<double>(rawSy) - notchIc2Y_;
    const double v1y = a1 * notchIc1Y_ + a2 * v3y;
    const double v2y = notchIc2Y_ + a2 * notchIc1Y_ + a3 * v3y;
    notchIc1Y_ = 2.0 * v1y - notchIc1Y_;
    notchIc2Y_ = 2.0 * v2y - notchIc2Y_;
    outSy = rawSy - blend * static_cast<float>(k * v1y);
}

void InputStage::updateStillWindow(const RawSample& s) noexcept {
    stillWindow_.push_back(s);
    const double maxKeepMs = std::max(100.0, static_cast<double>(profile_.stillCatchUpWindowMs) + 12.0);
    while (stillWindow_.size() > 1u && (s.tMs - stillWindow_.front().tMs) > maxKeepMs) {
        stillWindow_.pop_front();
    }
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
    const float pSpeed = profile_.simBodyBasePressure - curvedSpeed * profile_.simBodySpeedAttenuation + dwellAccumulator_ * profile_.simDwellBoost;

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
    if (axisState_ == AxisState::Deciding) {
        held_[0] = pendingFirst_;
        heldCount_ = 1;
        return;
    }
    snapToGuides(pendingFirst_.x, pendingFirst_.y);
    lastEmittedX_ = pendingFirst_.x;
    lastEmittedY_ = pendingFirst_.y;
    out.push_back(pendingFirst_);
}

void InputStage::flushPending(std::vector<StrokeSample>& out) {
    if (hasPendingFirst_) {
        hasPendingFirst_ = false;               // appui bref : pression initiale du profil
        if (firstIsSimulated_) {
            // Sans mouvement, la pression initiale (0,78) donnait un point plus gros qu'un début de trait.
            pendingFirst_.pressure = std::min(pendingFirst_.pressure, profile_.simStartPressureMax);
        }
        axisState_ = AxisState::Free;
        snapToGuides(pendingFirst_.x, pendingFirst_.y);
        lastEmittedX_ = pendingFirst_.x;
        lastEmittedY_ = pendingFirst_.y;
        out.push_back(pendingFirst_);
        return;
    }
    if (heldCount_ > 0) {
        axisState_ = AxisState::Free;           // trait trop court pour avoir une direction
        releaseHeld(out);
    }

    // Au lever, le trait rejoint le doigt (sauf si la corde tirée est active).
    if (!active_ || !hasLastEmitted_ || profile_.stringPullDp > 0.0f) {
        return;
    }

    float targetSx = prevRaw_.sx;
    float targetSy = prevRaw_.sy;
    if (caughtUpInHold_) {
        targetSx = holdAnchorSx_;
        targetSy = holdAnchorSy_;
    } else if (stillWindow_.size() >= 3u &&
               (lastSampleTimeMs_ - stillWindow_.front().tMs) >= static_cast<double>(profile_.stillCatchUpWindowMs)) {
        double sumX = 0.0, sumY = 0.0;
        for (const auto& w : stillWindow_) {
            sumX += w.sx;
            sumY += w.sy;
        }
        const float meanSx = static_cast<float>(sumX / static_cast<double>(stillWindow_.size()));
        const float meanSy = static_cast<float>(sumY / static_cast<double>(stillWindow_.size()));
        float maxDist = 0.0f;
        for (const auto& w : stillWindow_) {
            maxDist = std::max(maxDist, std::hypot(w.sx - meanSx, w.sy - meanSy));
        }
        const float stillR = std::max(1.0f, profile_.stillCatchUpRadiusDp * dpPerPx_);
        if (maxDist <= stillR) {
            targetSx = meanSx;
            targetSy = meanSy;
        }
    }

    float cx = 0.0f, cy = 0.0f;
    screenToCanvas(targetSx, targetSy, cx, cy);
    snapToGuides(cx, cy);
    if (std::hypot(cx - lastEmittedX_, cy - lastEmittedY_) > 0.25f) {
        const float p = (prevRaw_.pressure >= 0.0f)
            ? applyStylusCurve(prevRaw_.pressure, profile_)
            : lastSimPressure_;
        const StrokeSample catchUp = makeSample(cx, cy, lastSampleTimeMs_, p, prevRaw_.tilt, prevRaw_.orientation);
        lastEmittedX_ = cx;
        lastEmittedY_ = cy;
        lastEmittedSx_ = targetSx;
        lastEmittedSy_ = targetSy;
        out.push_back(catchUp);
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

bool InputStage::gridSnapActive() const noexcept {
    if (!gridSnap_.enabled) {
        return false;
    }
    switch (gridSnap_.gridType) {
    case GridSnapType::Dots:
    case GridSnapType::Squares:
    case GridSnapType::Isometric:
        return std::isfinite(gridSnap_.spacingPx) && gridSnap_.spacingPx > 0.0f;
    case GridSnapType::Thirds:
        return true;
    case GridSnapType::None:
        break;
    }
    return false;
}

void InputStage::decideAxis(float cx, float cy) noexcept {
    constexpr float kPerspectiveObservePx = 12.0f;
    constexpr float kGridObservePx = 4.0f;
    constexpr float kCos20Deg = 0.9396926f;     // au-delà de 20° d'écart, le trait reste libre
    constexpr float kCos30Deg = 0.8660254f;

    const float dx = cx - axisOriginX_;
    const float dy = cy - axisOriginY_;
    const float dist = std::hypot(dx, dy);
    // Grille : 4 px de toile, et jamais moins de 4 px d'écran (toile dézoomée), où l'angle ne serait que du bruit.
    const float canvasPerScreen = std::hypot(view_[0], view_[3]);
    const float observe = axisSource_ == AxisSource::Perspective
        ? kPerspectiveObservePx
        : kGridObservePx * std::max(1.0f, canvasPerScreen);
    if (dist < observe) {
        return;
    }

    float bestDot = 0.0f;
    const auto checkDir = [&](float ax, float ay) {
        const float len = std::hypot(ax, ay);
        if (len <= 1e-4f) {
            return;
        }
        const float d = std::abs(dx * ax + dy * ay) / (dist * len);
        if (d > bestDot) {
            bestDot = d;
            axisDirX_ = ax / len;
            axisDirY_ = ay / len;
        }
    };
    checkDir(0.0f, 1.0f);
    if (axisSource_ == AxisSource::Grid && gridSnap_.gridType == GridSnapType::Isometric) {
        checkDir(kCos30Deg, 0.5f);
        checkDir(kCos30Deg, -0.5f);
    } else {
        checkDir(1.0f, 0.0f);
    }
    if (axisSource_ == AxisSource::Perspective) {
        for (int i = 0; i < std::min(persp_.vpCount, 3); ++i) {
            checkDir(persp_.vpX[i] - axisOriginX_, persp_.vpY[i] - axisOriginY_);
        }
    }
    axisState_ = bestDot >= kCos20Deg ? AxisState::Locked : AxisState::Free;
    if (axisState_ == AxisState::Locked && axisSource_ == AxisSource::Grid) {
        alignOriginToGrid();
    }
}

void InputStage::alignOriginToGrid() noexcept {
    // Cote de l'origine sur la normale à l'axe : les lignes de la grille y sont les multiples du pas.
    const float nx = -axisDirY_;
    const float ny = axisDirX_;
    const float offset = nx * axisOriginX_ + ny * axisOriginY_;
    float target = offset;
    if (gridSnap_.gridType == GridSnapType::Thirds) {
        // Lignes très espacées : on ne rejoint un tiers que si le trait part à côté.
        constexpr float kThirdsCatchPx = 24.0f;
        const float size = std::abs(nx) > 0.5f ? gridSnap_.canvasW : gridSnap_.canvasH;
        const float sign = (nx + ny) < 0.0f ? -1.0f : 1.0f;
        float best = kThirdsCatchPx;
        for (int k = 1; k <= 2 && size > 0.0f; ++k) {
            const float line = sign * size * static_cast<float>(k) / 3.0f;
            if (std::abs(line - offset) <= best) {
                best = std::abs(line - offset);
                target = line;
            }
        }
    } else {
        const float spacing = std::max(1.0f, gridSnap_.spacingPx);   // même plancher que l'affichage
        target = std::round(offset / spacing) * spacing;
    }
    axisOriginX_ += nx * (target - offset);
    axisOriginY_ += ny * (target - offset);
}

void InputStage::snapToGuides(float& cx, float& cy) const noexcept {
    if (axisState_ == AxisState::Locked) {
        const float proj = (cx - axisOriginX_) * axisDirX_ + (cy - axisOriginY_) * axisDirY_;
        cx = axisOriginX_ + proj * axisDirX_;
        cy = axisOriginY_ + proj * axisDirY_;
    }
    if (ruled_) {
        const InkPoint q = RulerConstraints::snapAlong({cx, cy}, ruledX_, ruledY_, ruledDirX_, ruledDirY_);
        cx = q.x;
        cy = q.y;
    } else if (shapeSnapActive() && shapeGuide_.type <= 2) {
        const float rad = shapeGuide_.angleDeg * kPi / 180.0f;
        const float cs = std::cos(rad);
        const float sn = std::sin(rad);
        const float dx = cx - shapeGuide_.cx;
        const float dy = cy - shapeGuide_.cy;
        const float lx = cs * dx + sn * dy;
        const float ly = -sn * dx + cs * dy;
        float sx = lx;
        float sy = ly;
        if (shapeGuide_.type == 1) {
            sy = 0.0f;
        } else if (shapeGuide_.type == 2 && shapeGuide_.rx > 1e-3f && shapeGuide_.ry > 1e-3f) {
            const float ang = std::atan2(ly / shapeGuide_.ry, lx / shapeGuide_.rx);
            sx = shapeGuide_.rx * std::cos(ang);
            sy = shapeGuide_.ry * std::sin(ang);
        }
        cx = shapeGuide_.cx + cs * sx - sn * sy;
        cy = shapeGuide_.cy + sn * sx + cs * sy;
    }
}

void InputStage::anchorRuled(float startX, float startY) noexcept {
    ruled_ = false;
    if (!shapeSnapActive() || shapeGuide_.type < 3) return;
    ruledX_ = startX;
    ruledY_ = startY;
    if (shapeGuide_.type == 3) {
        const float rad = shapeGuide_.angleDeg * kPi / 180.0f;
        ruledDirX_ = std::cos(rad);
        ruledDirY_ = std::sin(rad);
    } else {
        // Posé sur le foyer, le trait n'a pas de direction : il reste libre.
        constexpr float kFocusDeadPx = 4.0f;
        const float dx = startX - shapeGuide_.cx;
        const float dy = startY - shapeGuide_.cy;
        const float len = std::hypot(dx, dy);
        if (len < kFocusDeadPx) return;
        ruledDirX_ = dx / len;
        ruledDirY_ = dy / len;
    }
    ruled_ = true;
}

void InputStage::releaseHeld(std::vector<StrokeSample>& out) noexcept {
    const int count = heldCount_;
    heldCount_ = 0;
    for (int i = 0; i < count; ++i) {
        StrokeSample s = held_[i];
        snapToGuides(s.x, s.y);
        if (i > 0 && std::hypot(s.x - lastEmittedX_, s.y - lastEmittedY_) < profile_.minCanvasStepPx) {
            continue;
        }
        lastEmittedX_ = s.x;
        lastEmittedY_ = s.y;
        out.push_back(s);
    }
}

bool InputStage::tryEmitSample(const StrokeSample& sampleIn, std::vector<StrokeSample>& out) noexcept {
    StrokeSample sample = sampleIn;
    snapToGuides(sample.x, sample.y);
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
    if (axisState_ == AxisState::Deciding) {
        held_[heldCount_++] = sampleIn;
        decideAxis(sampleIn.x, sampleIn.y);
        if (axisState_ == AxisState::Deciding && heldCount_ == kHeldCap) {
            axisState_ = AxisState::Free;
        }
        if (axisState_ != AxisState::Deciding) {
            releaseHeld(out);
        }
        return true;
    }
    out.push_back(sample);
    return true;
}

void InputStage::begin(const RawSample& s, const InputProfile& p, const float view[9], float dpPerPx) {
    profile_ = p;
    if (s.pressure >= 0.0f) {
        profile_.minCutoffHz = std::max(profile_.minCutoffHz, profile_.stylusMinCutoffHz);
        profile_.tremorNotchBlend *= std::clamp(profile_.stylusTremorScale, 0.0f, 1.0f);
        profile_.arcSmoothDp *= std::clamp(profile_.stylusArcScale, 0.0f, 1.0f);
    }
    if (view != nullptr) {
        for (int i = 0; i < 9; ++i) {
            view_[i] = view[i];
        }
    } else {
        view_[0] = 1.0f; view_[1] = 0.0f; view_[2] = 0.0f;
        view_[3] = 0.0f; view_[4] = 1.0f; view_[5] = 0.0f;
        view_[6] = 0.0f; view_[7] = 0.0f; view_[8] = 1.0f;
    }
    axisSource_ = perspectiveSnapActive() ? AxisSource::Perspective
        : (!shapeSnapActive() && gridSnapActive()) ? AxisSource::Grid : AxisSource::None;
    axisState_ = axisSource_ == AxisSource::None ? AxisState::Free : AxisState::Deciding;
    heldCount_ = 0;
    screenToCanvas(s.sx, s.sy, axisOriginX_, axisOriginY_);
    anchorRuled(axisOriginX_, axisOriginY_);
    dpPerPx_ = (dpPerPx > 1e-4f) ? dpPerPx : 1.5f;

    filter_.setParams(profile_.minCutoffHz, profile_.beta, profile_.dCutoffHz, speedScale());
    prevRawSegLenPx_ = 0.0f;
    derivativeSeeded_ = false;
    filter_.reset();
    resetNotch(s.sx, s.sy);
    arcHead_ = 0;
    arcCount_ = 1;
    arcTotal_ = 0.0f;
    arcWindow_[0] = {s.sx, s.sy, 0.0f};
    stillWindow_.clear();
    stillWindow_.push_back(s);
    caughtUpInHold_ = false;
    holdAnchorSx_ = s.sx;
    holdAnchorSy_ = s.sy;
    rawStillAnchorSx_ = s.sx;
    rawStillAnchorSy_ = s.sy;
    rawStillStartMs_ = s.tMs;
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
    resetRawHistory(s, cx, cy, effP);
}

InputStage InputStage::cloneForPreview() const noexcept {
    InputStage copy;
    copy.outcome_ = outcome_;
    copy.firstIsSimulated_ = firstIsSimulated_;
    copy.derivativeSeeded_ = derivativeSeeded_;
    copy.prevRawSegLenPx_ = prevRawSegLenPx_;
    copy.firstTouchMajor_ = firstTouchMajor_;
    copy.firstRawSx_ = firstRawSx_;
    copy.firstRawSy_ = firstRawSy_;
    copy.firstRawT_ = firstRawT_;
    copy.profile_ = profile_;
    for (int i = 0; i < 9; ++i) {
        copy.view_[i] = view_[i];
    }
    copy.dpPerPx_ = dpPerPx_;
    copy.filter_ = filter_;
    copy.active_ = active_;
    copy.startTimeMs_ = startTimeMs_;
    copy.hasPendingFirst_ = hasPendingFirst_;
    copy.pendingFirst_ = pendingFirst_;
    copy.prevRaw_ = prevRaw_;
    copy.prevRawPressure_ = prevRawPressure_;
    copy.prevRawCanvasX_ = prevRawCanvasX_;
    copy.prevRawCanvasY_ = prevRawCanvasY_;
    copy.hasLastEmitted_ = hasLastEmitted_;
    copy.lastEmittedX_ = lastEmittedX_;
    copy.lastEmittedY_ = lastEmittedY_;
    copy.lastEmittedSx_ = lastEmittedSx_;
    copy.lastEmittedSy_ = lastEmittedSy_;
    copy.pullSx_ = pullSx_;
    copy.pullSy_ = pullSy_;
    copy.lastEmittedTimeMs_ = lastEmittedTimeMs_;
    copy.lastSampleTimeMs_ = lastSampleTimeMs_;
    copy.notchIc1X_ = notchIc1X_;
    copy.notchIc2X_ = notchIc2X_;
    copy.notchIc1Y_ = notchIc1Y_;
    copy.notchIc2Y_ = notchIc2Y_;
    copy.arcHead_ = arcHead_;
    copy.arcCount_ = arcCount_;
    copy.arcTotal_ = arcTotal_;
    for (int i = 0; i < kArcWindowCap; ++i) {
        copy.arcWindow_[i] = arcWindow_[i];
    }
    copy.rawHistHead_ = rawHistHead_;
    copy.rawHistCount_ = rawHistCount_;
    for (int i = 0; i < kRawHistCap; ++i) {
        copy.rawHist_[i] = rawHist_[i];
    }
    copy.caughtUpInHold_ = caughtUpInHold_;
    copy.holdAnchorSx_ = holdAnchorSx_;
    copy.holdAnchorSy_ = holdAnchorSy_;
    copy.rawStillAnchorSx_ = rawStillAnchorSx_;
    copy.rawStillAnchorSy_ = rawStillAnchorSy_;
    copy.rawStillStartMs_ = rawStillStartMs_;
    copy.prevPressureScreenX_ = prevPressureScreenX_;
    copy.prevPressureScreenY_ = prevPressureScreenY_;
    copy.lastPressureTimeMs_ = lastPressureTimeMs_;
    copy.smoothedSpeedDpPerMs_ = smoothedSpeedDpPerMs_;
    copy.dwellAccumulator_ = dwellAccumulator_;
    copy.lastSimPressure_ = lastSimPressure_;
    copy.hasTouchMajorRange_ = hasTouchMajorRange_;
    copy.touchMajorMin_ = touchMajorMin_;
    copy.touchMajorMax_ = touchMajorMax_;
    copy.persp_ = persp_;
    copy.shapeGuide_ = shapeGuide_;
    copy.gridSnap_ = gridSnap_;
    copy.ruled_ = ruled_;
    copy.ruledX_ = ruledX_;
    copy.ruledY_ = ruledY_;
    copy.ruledDirX_ = ruledDirX_;
    copy.ruledDirY_ = ruledDirY_;
    copy.axisSource_ = axisSource_;
    copy.axisState_ = axisState_;
    copy.axisOriginX_ = axisOriginX_;
    copy.axisOriginY_ = axisOriginY_;
    copy.axisDirX_ = axisDirX_;
    copy.axisDirY_ = axisDirY_;
    copy.heldCount_ = heldCount_;
    std::copy_n(held_, heldCount_, copy.held_);
    return copy;
}

void InputStage::preview(const RawSample* samples, int n, std::vector<StrokeSample>& out) const {
    out.clear();
    if (!active_ || samples == nullptr || n <= 0) {
        return;
    }
    // Avec un guide aimanté, l'aperçu doit donner exactement les points que le trait réel posera.
    if (profile_.stringPullDp > 0.0f || perspectiveSnapActive() || shapeSnapActive() || gridSnapActive()) {
        InputStage tmp = cloneForPreview();
        for (int i = 0; i < n; ++i) {
            tmp.addStep(samples[i], false, out);
        }
        return;
    }

    // Pont d'aperçu direct sans retard de phase du filtre 1€ : cohérent avec la queue vive à avance nulle
    // (même recul de zone morte), sans muter l'état réel ni le journal.
    InputStage tmp = cloneForPreview();
    const float dead = std::max(0.0f, tmp.profile_.stillRadiusDp) * tmp.dpPerPx_;
    const float stillR = std::max(1.0f, tmp.profile_.stillCatchUpRadiusDp * tmp.dpPerPx_);
    const float holdExitR = std::max(stillR * 1.35f, 5.0f * tmp.dpPerPx_);
    bool emittedAny = false;
    float prevPredSx = 0.0f;
    float prevPredSy = 0.0f;

    for (int i = 0; i < n; ++i) {
        const RawSample& s = samples[i];
        if (tmp.caughtUpInHold_) {
            if (std::hypot(s.sx - tmp.holdAnchorSx_, s.sy - tmp.holdAnchorSy_) <= holdExitR) {
                continue;
            }
            tmp.caughtUpInHold_ = false;
        }

        float targetSx = s.sx;
        float targetSy = s.sy;
        if (!emittedAny) {
            const float d = std::hypot(s.sx - tmp.lastEmittedSx_, s.sy - tmp.lastEmittedSy_);
            if (d <= dead || d <= 1e-4f) {
                prevPredSx = s.sx;
                prevPredSy = s.sy;
                continue;
            }
            const float r = (d - dead) / d;
            targetSx = tmp.lastEmittedSx_ + (s.sx - tmp.lastEmittedSx_) * r;
            targetSy = tmp.lastEmittedSy_ + (s.sy - tmp.lastEmittedSy_) * r;
        } else {
            const float dx = s.sx - prevPredSx;
            const float dy = s.sy - prevPredSy;
            const float seg = std::hypot(dx, dy);
            if (seg <= 1e-4f) {
                continue;
            }
            const float candSx = s.sx - dead * (dx / seg);
            const float candSy = s.sy - dead * (dy / seg);
            if ((candSx - tmp.lastEmittedSx_) * dx + (candSy - tmp.lastEmittedSy_) * dy > 0.0f) {
                targetSx = candSx;
                targetSy = candSy;
            } else {
                targetSx = tmp.lastEmittedSx_ + dx;
                targetSy = tmp.lastEmittedSy_ + dy;
            }
        }
        prevPredSx = s.sx;
        prevPredSy = s.sy;

        float cx = 0.0f;
        float cy = 0.0f;
        tmp.screenToCanvas(targetSx, targetSy, cx, cy);
        const float stepDx = cx - tmp.lastEmittedX_;
        const float stepDy = cy - tmp.lastEmittedY_;
        if (tmp.hasLastEmitted_ &&
            stepDx * stepDx + stepDy * stepDy < tmp.profile_.minCanvasStepPx * tmp.profile_.minCanvasStepPx) {
            continue;
        }

        const double tMs = std::max(s.tMs, tmp.lastEmittedTimeMs_ + 1.0);
        const double pTimeMs = std::max(tMs, tmp.lastPressureTimeMs_ + static_cast<double>(tmp.profile_.simMinDtMs));
        const float distDp = std::hypot(targetSx - tmp.lastEmittedSx_, targetSy - tmp.lastEmittedSy_) / tmp.dpPerPx_;
        tmp.emitPendingFirst(s.sx, s.sy, tMs, out);
        const float effP = tmp.computeEffectivePressure(targetSx, targetSy, distDp, false, pTimeMs, s.pressure, s.touchMajor);
        const StrokeSample emitted = tmp.makeSample(cx, cy, tMs, effP, s.tilt, s.orientation);
        if (tmp.tryEmitSample(emitted, out)) {
            emittedAny = true;
            tmp.lastEmittedSx_ = targetSx;
            tmp.lastEmittedSy_ = targetSy;
            tmp.lastEmittedTimeMs_ = tMs;
        }
    }
}

void InputStage::add(const RawSample& s, std::vector<StrokeSample>& out) {
    addStep(s, true, out);
}

void InputStage::addStep(const RawSample& s, bool allowHoldCatchUp, std::vector<StrokeSample>& out) {
    if (!active_) {
        return;
    }

    const double rawDtMs = s.tMs - prevRaw_.tMs;
    const float curSegLenPx = std::hypot(s.sx - prevRaw_.sx, s.sy - prevRaw_.sy);
    lastSampleTimeMs_ = std::max(lastSampleTimeMs_, s.tMs);
    outcome_ = Outcome::None;
    if (rawDtMs <= 1e-4 && curSegLenPx <= 1e-4f) {
        outcome_ = Outcome::Duplicate;
        return; // doublon historique/courant MotionEvent
    }
    const double rawDtSec = (rawDtMs > 1e-4) ? rawDtMs * 0.001 : (1.0 / 120.0);

    const float rawDx = (s.sx - prevRaw_.sx) / static_cast<float>(rawDtSec);
    const float rawDy = (s.sy - prevRaw_.sy) / static_cast<float>(rawDtSec);
    const float rawSpeedSq = rawDx * rawDx + rawDy * rawDy;

    updateTouchMajorRange(s.touchMajor);
    if (allowHoldCatchUp) {
        updateStillWindow(s);
    }

    const float sc = speedScale();
    const float stillR = std::max(1.0f, profile_.stillCatchUpRadiusDp * dpPerPx_);
    if (!caughtUpInHold_ && std::hypot(s.sx - rawStillAnchorSx_, s.sy - rawStillAnchorSy_) > stillR) {
        rawStillAnchorSx_ = s.sx;
        rawStillAnchorSy_ = s.sy;
        rawStillStartMs_ = s.tMs;
    }

    float rawCx = 0.0f;
    float rawCy = 0.0f;
    screenToCanvas(s.sx, s.sy, rawCx, rawCy);

    const bool useStringPull = profile_.stringPullDp > 0.0f;

    // Rattrapage d'immobilité (après que le trait a démarré) : après ~85-95 ms dans le rayon de tremblement,
    // on émet un unique point vers la moyenne lissée du doigt (pas le point brut) sans attendre la sortie
    // de la zone morte, puis on ignore les oscillations suivantes tant que le doigt reste immobile.
    if (allowHoldCatchUp && !hasPendingFirst() && hasLastEmitted_) {
        if (caughtUpInHold_) {
            const float holdExitR = std::max(stillR * 1.35f, 5.0f * dpPerPx_);
            if (std::hypot(s.sx - holdAnchorSx_, s.sy - holdAnchorSy_) <= holdExitR) {
                outcome_ = Outcome::HoldIgnored;
                prevRawSegLenPx_ = curSegLenPx;
                prevRaw_ = s;
                prevRawCanvasX_ = rawCx;
                prevRawCanvasY_ = rawCy;
                pushRawHistory(s, rawCx, rawCy, prevRawPressure_);
                return;
            }
            caughtUpInHold_ = false;
            stillWindow_.clear();
            stillWindow_.push_back(s);
            const double exitDt = std::max(0.016, rawDtSec);
            filter_.resetTo(holdAnchorSx_, holdAnchorSy_,
                            (s.sx - holdAnchorSx_) / static_cast<float>(exitDt),
                            (s.sy - holdAnchorSy_) / static_cast<float>(exitDt),
                            prevRaw_.tMs);
            resetNotch(holdAnchorSx_, holdAnchorSy_);
            arcHead_ = 0;
            arcCount_ = 1;
            arcTotal_ = 0.0f;
            arcWindow_[0] = {holdAnchorSx_, holdAnchorSy_, 0.0f};
            rawHistCount_ = 0;
        } else {
            // Vérifie si le doigt est resté dans un rayon fixe (anchor) et faible dispersion sur la fenêtre.
            bool windowStill = false;
            float meanSx = s.sx;
            float meanSy = s.sy;
            if (stillWindow_.size() >= 4u &&
                (s.tMs - stillWindow_.front().tMs) >= static_cast<double>(profile_.stillCatchUpWindowMs)) {
                double sumX = 0.0, sumY = 0.0;
                for (const auto& w : stillWindow_) {
                    sumX += w.sx;
                    sumY += w.sy;
                }
                meanSx = static_cast<float>(sumX / static_cast<double>(stillWindow_.size()));
                meanSy = static_cast<float>(sumY / static_cast<double>(stillWindow_.size()));
                float maxDist = 0.0f;
                for (const auto& w : stillWindow_) {
                    maxDist = std::max(maxDist, std::hypot(w.sx - meanSx, w.sy - meanSy));
                }
                const std::size_t kHalf = stillWindow_.size() / 2u;
                double fX = 0.0, fY = 0.0, bX = 0.0, bY = 0.0;
                for (std::size_t i = 0; i < kHalf; ++i) {
                    fX += stillWindow_[i].sx;
                    fY += stillWindow_[i].sy;
                    const std::size_t bi = stillWindow_.size() - 1u - i;
                    bX += stillWindow_[bi].sx;
                    bY += stillWindow_[bi].sy;
                }
                const float driftDist = std::hypot(
                    static_cast<float>((bX - fX) / static_cast<double>(kHalf)),
                    static_cast<float>((bY - fY) / static_cast<double>(kHalf)));
                const double spanSec = (s.tMs - stillWindow_.front().tMs) * 0.001;
                const float driftSpeedHalfToHalf = (spanSec > 1e-4) ? (driftDist / static_cast<float>(spanSec)) : 0.0f;
                windowStill = (maxDist <= stillR) &&
                              (std::hypot(s.sx - meanSx, s.sy - meanSy) <= stillR) &&
                              (driftSpeedHalfToHalf * sc <= profile_.stillMaxDriftPxPerSec);
            }

            if (windowStill) {
                outcome_ = Outcome::HoldCatchUp;
                caughtUpInHold_ = true;
                holdAnchorSx_ = meanSx;
                holdAnchorSy_ = meanSy;
                filter_.resetTo(meanSx, meanSy, 0.0f, 0.0f, s.tMs);
                resetNotch(meanSx, meanSy);
                arcHead_ = 0;
                arcCount_ = 1;
                arcTotal_ = 0.0f;
                arcWindow_[0] = {meanSx, meanSy, 0.0f};
                resetRawHistory(s, rawCx, rawCy, prevRawPressure_);

                float targetSx = meanSx;
                float targetSy = meanSy;
                if (useStringPull) {
                    const float pullPx = profile_.stringPullDp * dpPerPx_;
                    const float pdx = meanSx - pullSx_;
                    const float pdy = meanSy - pullSy_;
                    const float pdist = std::hypot(pdx, pdy);
                    if (pdist > pullPx && pdist > 1e-6f) {
                        const float ratio = (pdist - pullPx) / pdist;
                        pullSx_ += pdx * ratio;
                        pullSy_ += pdy * ratio;
                    }
                    targetSx = pullSx_;
                    targetSy = pullSy_;
                }

                float catchCx = 0.0f, catchCy = 0.0f;
                screenToCanvas(targetSx, targetSy, catchCx, catchCy);
                snapToGuides(catchCx, catchCy);
                if (std::hypot(catchCx - lastEmittedX_, catchCy - lastEmittedY_) > 0.25f) {
                    const float p = (s.pressure >= 0.0f)
                        ? applyStylusCurve(s.pressure, profile_)
                        : lastSimPressure_;
                    const StrokeSample catchSample = makeSample(
                        catchCx, catchCy, s.tMs, p, s.tilt, s.orientation);
                    lastEmittedX_ = catchCx;
                    lastEmittedY_ = catchCy;
                    lastEmittedSx_ = targetSx;
                    lastEmittedSy_ = targetSy;
                    // La durée de maintien compte depuis le début de l'immobilité (début de la fenêtre), pas depuis
                    // les derniers points du filtre émis pendant qu'il rattrapait : QuickShape à ~450 ms d'arrêt.
                    lastEmittedTimeMs_ = std::min(lastEmittedTimeMs_, stillWindow_.front().tMs);
                    prevPressureScreenX_ = meanSx;
                    prevPressureScreenY_ = meanSy;
                    lastPressureTimeMs_ = s.tMs;
                    out.push_back(catchSample);
                }
                prevRawSegLenPx_ = curSegLenPx;
                prevRaw_ = s;
                prevRawCanvasX_ = rawCx;
                prevRawCanvasY_ = rawCy;
                return;
            }
        }
    }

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
    const float prevSpeedSq = (prevDx * prevDx + prevDy * prevDy) * sc * sc;
    const float scaledRawSpeedSq = rawSpeedSq * sc * sc;

    const float minPrevSq = profile_.cornerMinPrevSpeedPxPerSec * profile_.cornerMinPrevSpeedPxPerSec;
    const float minCurSq = profile_.cornerMinCurSpeedPxPerSec * profile_.cornerMinCurSpeedPxPerSec;
    const float microStopSq = profile_.microStopSpeedPxPerSec * profile_.microStopSpeedPxPerSec;

    bool cornerDetected = false;
    RawHistSample cornerVertex{};
    float cornerInX = 0.0f;
    float cornerInY = 0.0f;
    float cornerOutVx = rawDx;
    float cornerOutVy = rawDy;
    const float minSegPx = std::max(0.0f, profile_.cornerMinSegmentDp) * dpPerPx_;
    if (prevSpeedSq > minPrevSq && rawHistCount_ >= 2 && minSegPx > 0.0f) {
        int mBack = -1;
        RawHistSample mPt{};
        float px = s.sx;
        float py = s.sy;
        float arcOut = 0.0f;
        for (int back = 0; back < rawHistCount_; ++back) {
            const int idx = (rawHistHead_ - back + kRawHistCap) % kRawHistCap;
            const RawHistSample& pt = rawHist_[idx];
            arcOut += std::hypot(px - pt.sx, py - pt.sy);
            px = pt.sx;
            py = pt.sy;
            const double dtOut = (s.tMs - pt.tMs) * 0.001;
            if (dtOut > 0.14) {
                break;
            }
            const float distOut = std::hypot(s.sx - pt.sx, s.sy - pt.sy);
            if (distOut >= minSegPx) {
                if (dtOut > 1e-4 && arcOut <= 1.50f * distOut &&
                    (distOut / static_cast<float>(dtOut)) * sc >= profile_.cornerMinCurSpeedPxPerSec) {
                    mBack = back;
                    mPt = pt;
                }
                break;
            }
        }
        if (mBack >= 0) {
            int aBack = -1;
            RawHistSample aPt{};
            float axPrev = mPt.sx;
            float ayPrev = mPt.sy;
            float arcIn = 0.0f;
            for (int back = mBack + 1; back < rawHistCount_; ++back) {
                const int idx = (rawHistHead_ - back + kRawHistCap) % kRawHistCap;
                const RawHistSample& pt = rawHist_[idx];
                arcIn += std::hypot(axPrev - pt.sx, ayPrev - pt.sy);
                axPrev = pt.sx;
                ayPrev = pt.sy;
                const double dtIn = (mPt.tMs - pt.tMs) * 0.001;
                if (dtIn > 0.14) {
                    break;
                }
                const float distIn = std::hypot(mPt.sx - pt.sx, mPt.sy - pt.sy);
                if (distIn >= minSegPx) {
                    if (dtIn > 1e-4 && arcIn <= 1.50f * distIn &&
                        (distIn / static_cast<float>(dtIn)) * sc >= profile_.cornerMinPrevSpeedPxPerSec) {
                        aBack = back;
                        aPt = pt;
                    }
                    break;
                }
            }
            if (aBack >= 0) {
                const float vInX = mPt.sx - aPt.sx;
                const float vInY = mPt.sy - aPt.sy;
                const float vOutX = s.sx - mPt.sx;
                const float vOutY = s.sy - mPt.sy;
                const float dIn = std::hypot(vInX, vInY);
                const float dOut = std::hypot(vOutX, vOutY);
                const float dot = (vInX * vOutX + vInY * vOutY) / std::max(1e-6f, dIn * dOut);
                const float cosThreshold = std::cos(profile_.cornerAngleDeg * kPi / 180.0f);
                if (dot < cosThreshold) {
                    cornerDetected = true;
                    cornerVertex = mPt;
                    // Raffiner le sommet exact : point de la fenêtre [A..s] le plus éloigné de la corde A → s.
                    const float chordX = s.sx - aPt.sx;
                    const float chordY = s.sy - aPt.sy;
                    const float chordLen = std::hypot(chordX, chordY);
                    if (chordLen > 1e-4f) {
                        float bestDist = -1.0f;
                        for (int back = 0; back < aBack; ++back) {
                            const int idx = (rawHistHead_ - back + kRawHistCap) % kRawHistCap;
                            const RawHistSample& cand = rawHist_[idx];
                            const float perp = std::fabs((cand.sx - aPt.sx) * chordY - (cand.sy - aPt.sy) * chordX);
                            if (perp > bestDist) {
                                bestDist = perp;
                                cornerVertex = cand;
                            }
                        }
                    }
                    cornerInX = cornerVertex.sx - aPt.sx;
                    cornerInY = cornerVertex.sy - aPt.sy;
                    const double vDtOut = (s.tMs - cornerVertex.tMs) * 0.001;
                    if (vDtOut > 1e-4) {
                        cornerOutVx = (s.sx - cornerVertex.sx) / static_cast<float>(vDtOut);
                        cornerOutVy = (s.sy - cornerVertex.sy) / static_cast<float>(vDtOut);
                    }
                }
            }
        }
    } else if (prevSpeedSq > minPrevSq && scaledRawSpeedSq > minCurSq &&
               curSegLenPx >= minSegPx && prevRawSegLenPx_ >= minSegPx) {
        const float dot = (prevDx * rawDx + prevDy * rawDy) /
                          std::max(1e-6f, std::hypot(prevDx, prevDy) * std::hypot(rawDx, rawDy));
        const float cosThreshold = std::cos(profile_.cornerAngleDeg * kPi / 180.0f);
        if (dot < cosThreshold) {
            cornerDetected = true;
            cornerVertex = {prevRaw_.sx, prevRaw_.sy, prevRawCanvasX_, prevRawCanvasY_,
                            prevRaw_.tMs, prevRawPressure_, prevRaw_.tilt, prevRaw_.orientation};
            cornerInX = prevDx;
            cornerInY = prevDy;
        }
    }

    float fx = s.sx;
    float fy = s.sy;
    if (cornerDetected) {
        if (!useStringPull) {
            // Émettre le sommet brut précédent s'il est en avant du dernier point émis (aucun retour arrière).
            if ((cornerVertex.sx - lastEmittedSx_) * cornerInX +
                (cornerVertex.sy - lastEmittedSy_) * cornerInY >= 0.0f) {
                const double vertexTimeMs = std::max(cornerVertex.tMs, lastEmittedTimeMs_);
                const StrokeSample vertexSample = makeSample(
                    cornerVertex.cx, cornerVertex.cy, vertexTimeMs,
                    cornerVertex.pressure, cornerVertex.tilt, cornerVertex.orientation);
                emitPendingFirst(cornerVertex.sx, cornerVertex.sy, vertexTimeMs, out);
                if (tryEmitSample(vertexSample, out)) {
                    lastEmittedSx_ = cornerVertex.sx;
                    lastEmittedSy_ = cornerVertex.sy;
                    lastEmittedTimeMs_ = std::max(lastEmittedTimeMs_, vertexTimeMs);
                    prevPressureScreenX_ = cornerVertex.sx;
                    prevPressureScreenY_ = cornerVertex.sy;
                    lastPressureTimeMs_ = vertexTimeMs;
                }
            }
        }
        // Après un sommet, le filtre repart à la vitesse réelle sortante du doigt.
        filter_.resetTo(s.sx, s.sy, cornerOutVx, cornerOutVy, s.tMs);
        resetNotch(s.sx, s.sy);
        arcHead_ = 0;
        arcCount_ = 1;
        arcTotal_ = 0.0f;
        arcWindow_[0] = {s.sx, s.sy, 0.0f};
        rawHistCount_ = 0;
    } else if (rawDtSec * 1000.0 >= profile_.microStopMinGapMs && scaledRawSpeedSq < microStopSq) {
        // Micro-arrêt : recaler l'état du filtre sur le point brut pour supprimer le retard accumulé.
        filter_.resetTo(s.sx, s.sy, 0.0f, 0.0f, s.tMs);
        resetNotch(s.sx, s.sy);
        arcHead_ = 0;
        arcCount_ = 1;
        arcTotal_ = 0.0f;
        arcWindow_[0] = {s.sx, s.sy, 0.0f};
        rawHistCount_ = 0;
    } else {
        float notchSx = s.sx;
        float notchSy = s.sy;
        filterTremorNotch(s.sx, s.sy, rawDtSec, notchSx, notchSy);
        const auto filtered = filter_.filter(notchSx, notchSy, s.tMs);
        fx = filtered.first;
        fy = filtered.second;
        filterArcLength(fx, fy, fx, fy);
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
        outcome_ = insideDeadZone ? Outcome::DeadZone : Outcome::MinStep;
        prevRawSegLenPx_ = curSegLenPx;
        prevRaw_ = s;
        prevRawCanvasX_ = rawCx;
        prevRawCanvasY_ = rawCy;
        pushRawHistory(s, rawCx, rawCy, prevRawPressure_);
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
        outcome_ = Outcome::Emitted;
        lastEmittedSx_ = strokeSx;
        lastEmittedSy_ = strokeSy;
        lastEmittedTimeMs_ = std::max(lastEmittedTimeMs_, s.tMs);
    }

    prevRawSegLenPx_ = curSegLenPx;
    prevRaw_ = s;
    prevRawPressure_ = effP;
    prevRawCanvasX_ = rawCx;
    prevRawCanvasY_ = rawCy;
    pushRawHistory(s, rawCx, rawCy, effP);
}

void InputStage::end() {
    active_ = false;
    hasPendingFirst_ = false;
    hasLastEmitted_ = false;
    heldCount_ = 0;
    axisState_ = AxisState::Free;
    pullSx_ = 0.0f;
    pullSy_ = 0.0f;
    lastEmittedTimeMs_ = 0.0;
    lastSampleTimeMs_ = 0.0;
    stillWindow_.clear();
    caughtUpInHold_ = false;
    rawStillAnchorSx_ = 0.0f;
    rawStillAnchorSy_ = 0.0f;
    rawStillStartMs_ = 0.0;
    resetNotch(0.0f, 0.0f);
    arcHead_ = 0;
    arcCount_ = 0;
    arcTotal_ = 0.0f;
    rawHistHead_ = 0;
    rawHistCount_ = 0;
    filter_.reset();
}

void InputStage::filterArcLength(float sx, float sy, float& outSx, float& outSy) noexcept {
    if (profile_.arcSmoothDp <= 0.0f) {
        outSx = sx;
        outSy = sy;
        return;
    }
    // Réduction progressive de la fenêtre à haute vitesse (hachures, boucles rapides) pour éviter la lourdeur.
    const float filterSpeedDpPerSec = std::hypot(filter_.smoothedDx(), filter_.smoothedDy()) / dpPerPx_;
    const float u = std::clamp((filterSpeedDpPerSec - 100.0f) / 280.0f, 0.0f, 1.0f);
    const float smooth = u * u * (3.0f - 2.0f * u);
    const float effectiveArcDp = profile_.arcSmoothDp * (1.0f - 0.85f * smooth);
    const float windowPx = effectiveArcDp * dpPerPx_;
    if (windowPx <= 1e-4f) {
        outSx = sx;
        outSy = sy;
        return;
    }
    if (arcCount_ > 0) {
        const ArcSample& prev = arcWindow_[arcHead_];
        const float ds = std::hypot(sx - prev.sx, sy - prev.sy);
        if (ds > 1e-4f) {
            arcTotal_ += ds;
            arcHead_ = (arcHead_ + 1) % kArcWindowCap;
            arcWindow_[arcHead_] = {sx, sy, arcTotal_};
            if (arcCount_ < kArcWindowCap) {
                ++arcCount_;
            }
        }
    } else {
        arcHead_ = 0;
        arcCount_ = 1;
        arcTotal_ = 0.0f;
        arcWindow_[0] = {sx, sy, 0.0f};
    }

    if (arcCount_ <= 1) {
        outSx = sx;
        outSy = sy;
        return;
    }

    // Intégration par longueur de segment (point milieu) : invariante face à la cadence 60/120/240 Hz.
    double sumW = 0.0;
    double sumX = 0.0;
    double sumY = 0.0;
    for (int back = 0; back + 1 < arcCount_; ++back) {
        const int idxA = (arcHead_ - back + kArcWindowCap) % kArcWindowCap;
        const int idxB = (arcHead_ - (back + 1) + kArcWindowCap) % kArcWindowCap;
        const ArcSample& a = arcWindow_[idxA];
        const ArcSample& b = arcWindow_[idxB];
        const float distA = arcTotal_ - a.arc;
        if (distA >= windowPx) {
            break;
        }
        const float segLen = a.arc - b.arc;
        if (segLen <= 1e-5f) {
            continue;
        }
        const float distB = arcTotal_ - b.arc;
        float tClip = 1.0f;
        if (distB > windowPx) {
            tClip = std::clamp((windowPx - distA) / (distB - distA), 0.0f, 1.0f);
        }
        const float effLen = segLen * tClip;
        const float endX = a.sx + (b.sx - a.sx) * tClip;
        const float endY = a.sy + (b.sy - a.sy) * tClip;
        const float midDist = distA + 0.5f * effLen;
        const double q = 1.0 - static_cast<double>(midDist / windowPx);
        const double w = static_cast<double>(effLen) * q * q;
        if (w > 0.0) {
            sumW += w;
            sumX += w * 0.5 * static_cast<double>(a.sx + endX);
            sumY += w * 0.5 * static_cast<double>(a.sy + endY);
        }
    }
    if (sumW > 1e-6) {
        outSx = static_cast<float>(sumX / sumW);
        outSy = static_cast<float>(sumY / sumW);
    } else {
        outSx = sx;
        outSy = sy;
    }
}

} // namespace esquisse
