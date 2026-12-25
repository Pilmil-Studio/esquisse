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
    static constexpr double kLeadMs = 12.0;
    static constexpr double kMaxHorizonMs = 32.0;
    static constexpr double kDefaultFramePeriodMs = 1000.0 / 60.0;
    static constexpr double kGainRampMs = 64.0;
    static constexpr double kSpeedEmaTauMs = 14.0;
    static constexpr double kLeadFrameFraction = 0.72;
    static constexpr double kMinLeadMs = 5.0;
    static constexpr float kMaxStepDp = 64.0f;
    static constexpr float kMinStepDp = 0.5f / 1.5f;
    static constexpr float kSlowSpeedDpPerMs = 0.08f / 1.5f;
    static constexpr float kFullSpeedDpPerMs = 0.4f / 1.5f;
    static constexpr double kWindowMs = 45.0;
    static constexpr double kRecentMs = 12.0;
    static constexpr float kBrakeCutoffRatio = 0.70f;
    static constexpr float kSteadyFullRatio = 0.92f;
    static constexpr double kMinSpanMs = 12.0;
    static constexpr int kMinSamples = 3;
    static constexpr float kMinCos = 0.8f;
    static constexpr float kStraightFullCos = 0.94f;
    static constexpr float kMaxOmega = 0.02f;
    static constexpr float kStaleStartMs = 24.0f;
    static constexpr float kStaleEndMs = 48.0f;
    static constexpr int kCapacity = 24;

    explicit TipPredictorPort(float dpPerPx = 1.5f) noexcept : dpPerPx_(dpPerPx) {}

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
            hasPrevTip_ = false;
            return;
        }
        const float vx = static_cast<float>(stx / stt);
        const float vy = static_cast<float>(sty / stt);
        const float speed = std::hypot(vx, vy);

        int back = 1;
        while (back < n - 1 && newestT - buf_[index(back)].t_ms < kRecentMs) ++back;
        const es_raw_sample& old = buf_[index(back)];
        const float recentDt = static_cast<float>(newestT - old.t_ms);
        if (recentDt <= 1e-4f) {
            gain_ = 0.0f;
            hasPrevTip_ = false;
            return;
        }
        const float rx = (last.sx - old.sx) / recentDt;
        const float ry = (last.sy - old.sy) / recentDt;
        const float recent = std::hypot(rx, ry);

        const float scale = std::max(0.5f, dpPerPx_);
        const float slowSpeed = kSlowSpeedDpPerMs * scale;
        const float fullSpeed = kFullSpeedDpPerMs * scale;
        const float maxStepPx = kMaxStepDp * scale;
        const float minStepPx = kMinStepDp * scale;
        const double safePeriod = std::clamp(framePeriodMs, 4.0, 33.4);
        const double leadMs = std::clamp(safePeriod * kLeadFrameFraction, kMinLeadMs, kLeadMs);
        const double maxHorizonMs = std::min(kMaxHorizonMs, safePeriod * 2.0);

        const double effectiveFrameMs = std::isnan(lastPredictMs_) ? frameMs : std::max(frameMs, lastPredictMs_);
        const double dtPredictMs = std::isnan(lastPredictMs_)
            ? std::min(safePeriod, std::max(1.0, spanMs))
            : std::clamp(effectiveFrameMs - lastPredictMs_, 0.0, 100.0);
        lastPredictMs_ = effectiveFrameMs;

        const double horizon = std::clamp(effectiveFrameMs + leadMs - newestT, 0.0, maxHorizonMs);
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
            const float age = static_cast<float>(effectiveFrameMs - newestT);
            fresh = std::clamp((kStaleEndMs - age) / (kStaleEndMs - kStaleStartMs), 0.0f, 1.0f);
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

        const float rawDist = effSpeed * gain_ * static_cast<float>(horizon);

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
        if (hasPrevTip_ && straight >= 0.85f && fresh > 0.2f && speed > slowSpeed && horizon > 0.0) {
            const float prevAhead = (prevTipX_ - anchorX) * dirEndX + (prevTipY_ - anchorY) * dirEndY;
            if (prevAhead > finalDist && prevAhead <= maxStepPx) {
                finalDist = prevAhead;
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

        const float scaleCap = finalDist / rawDist;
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
            const float distK = effSpeed * gain_ * dtK * chordFactor * scaleCap;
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
    int index(int back) const noexcept { return (next_ - 1 - back + 2 * kCapacity) % kCapacity; }

    float dpPerPx_ = 1.5f;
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
