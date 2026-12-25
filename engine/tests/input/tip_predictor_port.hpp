#pragma once

#include "esquisse_engine.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

namespace esquisse::test {

// Port C++ fidèle de shared/src/commonMain/kotlin/fr/pilmil/esquisse/input/TipPredictor.kt
class TipPredictorPort {
public:
    static constexpr double kLeadMs = 4.0;
    static constexpr double kLegacyLeadMs = 12.0;
    static constexpr double kMaxHorizonMs = 18.5;
    static constexpr double kLegacyMaxHorizonMs = 32.0;
    static constexpr float kMaxStepPx = 96.0f;
    static constexpr float kMinStepPx = 0.5f;
    static constexpr double kDefaultFramePeriodMs = 1000.0 / 60.0;
    static constexpr double kGainRampMs = 64.0;
    static constexpr double kSpeedEmaTauMs = 14.0;
    static constexpr double kLeadFrameFraction = 0.24;
    static constexpr double kMinLeadMs = 1.5;
    static constexpr double kStaleMinStartMs = 10.5;
    static constexpr double kStaleSampleMult = 1.15;
    static constexpr double kStalePadMs = 4.5;
    static constexpr double kStaleMinSpanMs = 16.0;
    static constexpr double kStalePeriodMult = 1.40;
    static constexpr double kMaxHorizonPeriodMult = 1.45;
    static constexpr float kKinematicBrakeRatio = 0.88f;
    static constexpr float kHoldMaxExcessDp = 3.5f;
    static constexpr float kHoldMinRecentRatio = 0.65f;
    static constexpr float kRetractMinDropDp = 1.2f;
    static constexpr float kRetractFraction = 0.45f;
    static constexpr float kMaxStepDp = 64.0f;
    static constexpr float kMinStepDp = 0.5f / 1.5f;
    static constexpr float kSlowSpeedDpPerMs = 0.08f / 1.5f;
    static constexpr float kFullSpeedDpPerMs = 0.4f / 1.5f;
    static constexpr float kSlowSpeed = 0.08f;
    static constexpr float kFullSpeed = 0.4f;
    static constexpr double kWindowMs = 45.0;
    static constexpr double kRecentMs = 12.0;
    static constexpr double kLegacyRecentMs = 16.0;
    static constexpr float kBrakeCutoffRatio = 0.70f;
    static constexpr float kSteadyFullRatio = 0.92f;
    static constexpr double kMinSpanMs = 12.0;
    static constexpr int kMinSamples = 3;
    static constexpr float kMinCos = 0.8f;
    static constexpr float kStraightFullCos = 0.94f;
    static constexpr float kMaxOmega = 0.02f;
    static constexpr float kStaleStartMs = 24.0f;
    static constexpr float kStaleEndMs = 48.0f;
    static constexpr float kGainRise = 0.25f;
    static constexpr int kCapacity = 24;

    explicit TipPredictorPort(float dpPerPx = 1.5f, bool legacyMode = false) noexcept
        : dpPerPx_(dpPerPx), legacyMode_(legacyMode) {}

    void reset() noexcept {
        count_ = 0;
        next_ = 0;
        gain_ = 0.0f;
        smoothSpeed_ = 0.0f;
        hasPrevTip_ = false;
        prevTipX_ = 0.0f;
        prevTipY_ = 0.0f;
        lastPredictMs_ = std::numeric_limits<double>::quiet_NaN();
    }

    void add(const es_raw_sample& s) noexcept {
        if (count_ > 0 && !(s.t_ms > buf_[index(0)].t_ms)) return;
        buf_[next_] = s;
        next_ = (next_ + 1) % kCapacity;
        if (count_ < kCapacity) ++count_;
    }

    void predict(double frameMs, double sentMs, std::vector<es_raw_sample>& out,
                 double framePeriodMs = kDefaultFramePeriodMs) noexcept {
        out.clear();
        if (count_ == 0) return;
        for (int back = count_ - 1; back >= 0; --back) {
            const es_raw_sample& s = buf_[index(back)];
            if (s.t_ms > sentMs) out.push_back(s);
        }

        const es_raw_sample& last = buf_[index(0)];
        const double newestT = last.t_ms;
        int n = 0;
        double sumT = 0.0, sumX = 0.0, sumY = 0.0;
        while (n < count_ && newestT - buf_[index(n)].t_ms <= kWindowMs) {
            const es_raw_sample& s = buf_[index(n)];
            sumT += s.t_ms - newestT;
            sumX += s.sx;
            sumY += s.sy;
            ++n;
        }
        const double spanMs = newestT - buf_[index(n - 1)].t_ms;
        if (n < kMinSamples || spanMs < kMinSpanMs) {
            gain_ = 0.0f;
            smoothSpeed_ = 0.0f;
            hasPrevTip_ = false;
            lastPredictMs_ = std::numeric_limits<double>::quiet_NaN();
            return;
        }
        const double meanT = sumT / n;
        const double meanX = sumX / n;
        const double meanY = sumY / n;
        double stt = 0.0, stx = 0.0, sty = 0.0;
        for (int back = 0; back < n; ++back) {
            const es_raw_sample& s = buf_[index(back)];
            const double dt = s.t_ms - newestT - meanT;
            stt += dt * dt;
            stx += dt * (s.sx - meanX);
            sty += dt * (s.sy - meanY);
        }
        if (stt <= 1e-9) {
            gain_ = 0.0f;
            smoothSpeed_ = 0.0f;
            hasPrevTip_ = false;
            lastPredictMs_ = std::numeric_limits<double>::quiet_NaN();
            return;
        }
        const float vx = static_cast<float>(stx / stt);
        const float vy = static_cast<float>(sty / stt);
        const float speed = std::hypot(vx, vy);

        const double recentWindowMs = legacyMode_ ? kLegacyRecentMs : kRecentMs;
        int back = 1;
        while (back < n - 1 && newestT - buf_[index(back)].t_ms < recentWindowMs) ++back;
        const es_raw_sample& old = buf_[index(back)];
        const float recentDt = static_cast<float>(newestT - old.t_ms);
        if (recentDt <= 1e-4f) {
            gain_ = 0.0f;
            smoothSpeed_ = 0.0f;
            hasPrevTip_ = false;
            lastPredictMs_ = std::numeric_limits<double>::quiet_NaN();
            return;
        }
        const float rx = (last.sx - old.sx) / recentDt;
        const float ry = (last.sy - old.sy) / recentDt;
        const float recent = std::hypot(rx, ry);

        if (legacyMode_) {
            predictLegacy(frameMs, newestT, last, vx, vy, speed, rx, ry, recent, recentDt, meanT, out);
            return;
        }

        const float scale = std::max(0.5f, dpPerPx_);
        const float slowSpeed = kSlowSpeedDpPerMs * scale;
        const float fullSpeed = kFullSpeedDpPerMs * scale;
        const float maxStepPx = kMaxStepDp * scale;
        const float minStepPx = kMinStepDp * scale;
        const double safePeriod = std::clamp(framePeriodMs, 4.0, 33.4);
        const double leadMs = std::clamp(safePeriod * kLeadFrameFraction, kMinLeadMs, kLeadMs);
        const double sampleDt = std::clamp(spanMs / std::max(1, n - 1), 3.5, 18.0);
        const double staleStartMs = std::max(kStaleMinStartMs, sampleDt * kStaleSampleMult + kStalePadMs);
        const double staleSpanMs = std::max(kStaleMinSpanMs, safePeriod * kStalePeriodMult);
        const double staleEndMs = staleStartMs + staleSpanMs;
        const double maxHorizonMs = std::min(kMaxHorizonMs, std::min(staleStartMs + leadMs, safePeriod * kMaxHorizonPeriodMult));

        const double effectiveFrameMs = std::isnan(lastPredictMs_) ? frameMs : std::max(frameMs, lastPredictMs_);
        const double dtPredictMs = std::isnan(lastPredictMs_)
            ? std::min(safePeriod, std::max(1.0, spanMs))
            : std::clamp(effectiveFrameMs - lastPredictMs_, 0.0, 100.0);
        lastPredictMs_ = effectiveFrameMs;

        const double age = std::max(0.0, effectiveFrameMs - newestT);
        const double effAge = std::min(age, staleStartMs);
        const double horizon = std::clamp(effAge + leadMs, 0.0, maxHorizonMs);
        float target = 0.0f;
        float straight = 0.0f;
        float fresh = 0.0f;
        bool hasArc = false;
        float omega = 0.0f;
        float rxN = (speed > 1e-6f) ? vx / speed : 0.0f;
        float ryN = (speed > 1e-6f) ? vy / speed : 0.0f;

        if (speed > slowSpeed && recent > 0.0f) {
            const float moving = std::clamp((speed - slowSpeed) / (fullSpeed - slowSpeed), 0.0f, 1.0f);
            const float dot = vx * rx + vy * ry;
            const float cosAngle = dot / (speed * recent);
            straight = std::clamp((cosAngle - kMinCos) / (kStraightFullCos - kMinCos), 0.0f, 1.0f);
            const float steady = std::clamp(
                (recent / speed - kBrakeCutoffRatio) / (kSteadyFullRatio - kBrakeCutoffRatio), 0.0f, 1.0f);
            fresh = std::clamp(static_cast<float>((staleEndMs - age) / (staleEndMs - staleStartMs)), 0.0f, 1.0f);
            target = moving * straight * steady * steady * fresh;
            if (cosAngle >= kMinCos) {
                const float cross = vx * ry - vy * rx;
                const float dTheta = std::atan2(cross, dot);
                const float dtAngle = std::max(4.0f, -0.5f * recentDt - static_cast<float>(meanT));
                omega = std::clamp(dTheta / dtAngle, -kMaxOmega, kMaxOmega);
                rxN = rx / recent;
                ryN = ry / recent;
                hasArc = true;
            }
            if (smoothSpeed_ > 0.0f && straight >= 0.99f && std::fabs(recent - speed) <= 0.15f * speed) {
                const float emaAlpha = std::clamp(
                    static_cast<float>(dtPredictMs / (dtPredictMs + kSpeedEmaTauMs)), 0.0f, 1.0f);
                smoothSpeed_ += (speed - smoothSpeed_) * emaAlpha;
            } else {
                smoothSpeed_ = speed;
            }
        } else {
            smoothSpeed_ = 0.0f;
        }

        const float predSpeed = (smoothSpeed_ > 0.0f) ? smoothSpeed_ : speed;
        const float effSpeed = (recent > 0.0f) ? std::min(predSpeed, recent) : predSpeed;
        const float gainStep = static_cast<float>(dtPredictMs / kGainRampMs);
        gain_ = (target <= gain_) ? target : std::min(target, gain_ + gainStep);

        if (speed <= 1e-6f || horizon <= 0.0) {
            hasPrevTip_ = false;
            return;
        }

        float rawDist = effSpeed * gain_ * static_cast<float>(horizon);
        if (speed > slowSpeed && recent > 0.0f && recent < kKinematicBrakeRatio * speed && rawDist > 0.0f) {
            const float dtAngleBrake = std::max(4.0f, -0.5f * recentDt - static_cast<float>(meanT));
            const float aPar = (recent - speed) / dtAngleBrake;
            const float tStop = -recent / aPar;
            const float hEff = std::min(static_cast<float>(horizon), tStop);
            const float kinDist = std::max(0.0f, recent * hEff + 0.5f * aPar * hEff * hEff) * gain_;
            rawDist = std::min(rawDist, kinDist);
        }

        const float ux = vx / speed;
        const float uy = vy / speed;
        const float fitX = static_cast<float>(meanX - (ux * predSpeed) * meanT);
        const float fitY = static_cast<float>(meanY - (uy * predSpeed) * meanT);
        const float errX = fitX - last.sx;
        const float errY = fitY - last.sy;
        const float errPar = errX * ux + errY * uy;
        const float errPerp = -errX * uy + errY * ux;
        const float wPar = straight * 0.92f;
        const float wPerp = (straight * straight * 0.85f) *
                            (1.0f - std::clamp(std::fabs(errPerp) / (2.0f * scale), 0.0f, 1.0f));
        const float anchorX = last.sx + (ux * (errPar * wPar) - uy * (errPerp * wPerp));
        const float anchorY = last.sy + (uy * (errPar * wPar) + ux * (errPerp * wPerp));

        const float baseAngle = hasArc ? 0.5f * omega * recentDt : 0.0f;
        const float endHalfArc = hasArc ? 0.5f * omega * static_cast<float>(horizon) : 0.0f;
        const float endRot = baseAngle + endHalfArc;
        const float endC = std::cos(endRot);
        const float endS = std::sin(endRot);
        const float dirEndX = rxN * endC - ryN * endS;
        const float dirEndY = rxN * endS + ryN * endC;

        float finalDist = std::min(rawDist, maxStepPx);
        if (hasPrevTip_ && straight >= 0.85f && fresh > 0.0f && speed > slowSpeed && horizon > 0.0) {
            const float prevAhead = (prevTipX_ - anchorX) * dirEndX + (prevTipY_ - anchorY) * dirEndY;
            if (prevAhead > finalDist && prevAhead <= maxStepPx) {
                if (age <= staleStartMs && recent >= kHoldMinRecentRatio * speed &&
                    (prevAhead - finalDist) <= kHoldMaxExcessDp * scale) {
                    finalDist = prevAhead;
                } else {
                    const float dropRate = std::clamp(
                        static_cast<float>(kRetractFraction * (dtPredictMs / 16.67)), 0.12f, 0.50f);
                    const float maxDrop = std::max(kRetractMinDropDp * scale, prevAhead * dropRate);
                    const float retracted = std::max(finalDist, prevAhead - maxDrop);
                    const float freshCap = std::max(rawDist, prevAhead * std::max(0.45f, fresh));
                    finalDist = std::min(retracted, freshCap);
                }
            }
        } else {
            hasPrevTip_ = false;
        }
        if (finalDist < minStepPx || horizon <= 0.0) {
            hasPrevTip_ = false;
            return;
        }

        if (rawDist <= 1e-5f) {
            es_raw_sample p = last;
            p.sx = anchorX + dirEndX * finalDist;
            p.sy = anchorY + dirEndY * finalDist;
            p.t_ms = newestT + std::max(1.0, horizon * 0.5);
            out.push_back(p);
            prevTipX_ = p.sx;
            prevTipY_ = p.sy;
            hasPrevTip_ = true;
            return;
        }

        const float arcSweep = hasArc ? std::fabs(omega * static_cast<float>(horizon)) : 0.0f;
        const int steps = (arcSweep > 0.14f) ? 3 : ((arcSweep > 0.05f) ? 2 : 1);
        for (int k = 1; k <= steps; ++k) {
            const double u = static_cast<double>(k) / static_cast<double>(steps);
            const float dtK = static_cast<float>(horizon * u);
            const float halfArc = hasArc ? 0.5f * omega * dtK : 0.0f;
            const float rot = baseAngle + halfArc;
            const float c = std::cos(rot);
            const float s = std::sin(rot);
            const float dirX = rxN * c - ryN * s;
            const float dirY = rxN * s + ryN * c;
            const float chordFactor = (hasArc && std::fabs(halfArc) > 1e-3f) ? std::sin(halfArc) / halfArc : 1.0f;
            const float distK = finalDist * static_cast<float>(u) * chordFactor;
            es_raw_sample p = last;
            p.sx = anchorX + dirX * distK;
            p.sy = anchorY + dirY * distK;
            p.t_ms = newestT + horizon * u;
            out.push_back(p);
            if (k == steps) {
                prevTipX_ = p.sx;
                prevTipY_ = p.sy;
                hasPrevTip_ = true;
            }
        }
    }

private:
    void predictLegacy(double frameMs, double newestT, const es_raw_sample& last,
                       float vx, float vy, float speed, float rx, float ry, float recent,
                       float recentDt, double meanT, std::vector<es_raw_sample>& out) noexcept {
        float target = 0.0f;
        float dirX = (speed > 1e-6f) ? vx / speed : 0.0f;
        float dirY = (speed > 1e-6f) ? vy / speed : 0.0f;
        if (speed > kSlowSpeed && recent > 0.0f) {
            const float moving = std::clamp((speed - kSlowSpeed) / (kFullSpeed - kSlowSpeed), 0.0f, 1.0f);
            const float dot = vx * rx + vy * ry;
            const float cosAngle = dot / (speed * recent);
            const float straight = std::clamp((cosAngle - kMinCos) / (1.0f - kMinCos), 0.0f, 1.0f);
            const float steady = std::min(1.0f, recent / speed);
            const float age = static_cast<float>(frameMs - newestT);
            const float fresh = std::clamp((kStaleEndMs - age) / (kStaleEndMs - kStaleStartMs), 0.0f, 1.0f);
            target = moving * straight * steady * steady * fresh;
            if (cosAngle >= kMinCos) {
                const float cross = vx * ry - vy * rx;
                const float dTheta = std::atan2(cross, dot);
                const float dtAngle = std::max(4.0f, -0.5f * recentDt - static_cast<float>(meanT));
                const float omega = std::clamp(dTheta / dtAngle, -kMaxOmega, kMaxOmega);
                const float horizonEst = static_cast<float>(std::clamp(frameMs + kLegacyLeadMs - newestT, 0.0, kLegacyMaxHorizonMs));
                const float rot = omega * (0.5f * recentDt + 0.5f * horizonEst);
                const float rxN = rx / recent;
                const float ryN = ry / recent;
                const float c = std::cos(rot);
                const float s = std::sin(rot);
                dirX = rxN * c - ryN * s;
                dirY = rxN * s + ryN * c;
            }
        }
        gain_ = std::min(target, gain_ + kGainRise);
        const double horizon = std::clamp(frameMs + kLegacyLeadMs - newestT, 0.0, kLegacyMaxHorizonMs);
        const float dist = speed * gain_ * static_cast<float>(horizon);
        float dx = dirX * dist;
        float dy = dirY * dist;
        const float length = std::hypot(dx, dy);
        if (length < kMinStepPx) return;
        if (length > kMaxStepPx) {
            dx *= kMaxStepPx / length;
            dy *= kMaxStepPx / length;
        }
        es_raw_sample p = last;
        p.sx = last.sx + dx;
        p.sy = last.sy + dy;
        p.t_ms = newestT + horizon;
        out.push_back(p);
    }

    int index(int back) const noexcept { return (next_ - 1 - back + 2 * kCapacity) % kCapacity; }

    float dpPerPx_ = 1.5f;
    bool legacyMode_ = false;
    es_raw_sample buf_[kCapacity]{};
    int count_ = 0;
    int next_ = 0;
    float gain_ = 0.0f;
    float smoothSpeed_ = 0.0f;
    bool hasPrevTip_ = false;
    float prevTipX_ = 0.0f;
    float prevTipY_ = 0.0f;
    double lastPredictMs_ = std::numeric_limits<double>::quiet_NaN();
};

} // namespace esquisse::test
