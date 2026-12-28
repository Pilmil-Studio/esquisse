#include "input/Calibration.hpp"

#include <algorithm>
#include <cmath>

namespace esquisse {

namespace {

float percentile(std::vector<float>& v, float q) {
    const auto n = static_cast<std::size_t>(q * static_cast<float>(v.size() - 1) + 0.5f);
    std::nth_element(v.begin(), v.begin() + static_cast<std::ptrdiff_t>(n), v.end());
    return v[n];
}

bool longEnough(const std::vector<RawSample>& s) {
    return s.size() >= 16 && s.back().tMs - s.front().tMs >= kCalibMinDurationMs;
}

// 95e centile de la distance de chaque point émis à la droite qui ajuste ses voisins (fenêtre glissante), en dp.
// Géométrique : insensible aux variations de vitesse, et nul sur une droite.
float residualDp(const std::vector<RawSample>& raw, int stabilizationPct, float dpPerPx) {
    constexpr float identity[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    InputStage stage;
    std::vector<StrokeSample> out;
    stage.begin(raw.front(), InputProfile::fromStabilization(static_cast<float>(stabilizationPct) / 100.0f), identity,
                dpPerPx);
    for (std::size_t i = 1; i < raw.size(); ++i) {
        stage.add(raw[i], out);
    }
    stage.flushPending(out);
    stage.end();

    std::vector<float> dist;
    const float half = kCalibWindowMs * 0.5f;
    std::size_t lo = 0, hi = 0;
    for (const StrokeSample& p : out) {
        if (p.t - half < out.front().t || p.t + half > out.back().t) {
            continue;
        }
        while (out[lo].t < p.t - half) ++lo;
        while (hi < out.size() && out[hi].t <= p.t + half) ++hi;
        if (hi - lo < 3) {
            continue;
        }
        double mx = 0, my = 0;
        for (std::size_t i = lo; i < hi; ++i) {
            mx += out[i].x;
            my += out[i].y;
        }
        const auto n = static_cast<double>(hi - lo);
        mx /= n;
        my /= n;
        double sxx = 0, sxy = 0, syy = 0;
        for (std::size_t i = lo; i < hi; ++i) {
            const double dx = out[i].x - mx, dy = out[i].y - my;
            sxx += dx * dx;
            sxy += dx * dy;
            syy += dy * dy;
        }
        const double angle = 0.5 * std::atan2(2.0 * sxy, sxx - syy);
        const double d = std::fabs((p.y - my) * std::cos(angle) - (p.x - mx) * std::sin(angle));
        dist.push_back(static_cast<float>(d) / dpPerPx);
    }
    return dist.empty() ? -1.0f : percentile(dist, kCalibHighPercentile);
}

}  // namespace

CalibrationResult calibrateInput(const std::vector<RawSample>& steady, const std::vector<RawSample>& varied,
                                 float dpPerPx) {
    CalibrationResult r;
    if (!(dpPerPx > 0.0f)) {
        return r;
    }
    const InputProfile defaults;

    if (longEnough(steady)) {
        const float raw = residualDp(steady, 0, dpPerPx);
        if (raw >= 0.0f) {
            r.residualRawDp = r.residualChosenDp = raw;
            // Seul un niveau qui atteint le seuil est proposé : sinon le lissage en place reste.
            for (int pct = 0; pct <= kCalibMaxStabilizationPct; pct += kCalibStabilizationStepPct) {
                const float d = pct == 0 ? raw : residualDp(steady, pct, dpPerPx);
                if (d >= 0.0f && d <= defaults.stillRadiusDp) {
                    r.hasStabilization = true;
                    r.stabilizationPct = pct;
                    r.residualChosenDp = d;
                    break;
                }
            }
        }
    }

    if (!longEnough(varied)) {
        return r;
    }
    if (varied.front().pressure >= 0.0f) {
        std::vector<float> p;
        p.reserve(varied.size());
        for (const RawSample& s : varied) {
            p.push_back(std::clamp(s.pressure, 0.0f, 1.0f));
        }
        const float lo = percentile(p, kCalibLowPercentile);
        const float hi = percentile(p, kCalibHighPercentile);
        // Une pression presque constante (capteur binaire, appui jamais varié) ne borne rien.
        if (hi - lo >= 0.1f) {
            r.hasPressure = true;
            r.pressureMin = lo;
            r.pressureMax = hi;
        }
        return r;
    }
    std::vector<float> speeds;
    speeds.reserve(varied.size());
    float smoothed = 0.0f;
    for (std::size_t i = 1; i < varied.size(); ++i) {
        const float dist = std::hypot(varied[i].sx - varied[i - 1].sx, varied[i].sy - varied[i - 1].sy) / dpPerPx;
        const float dt = std::max(defaults.simMinDtMs, static_cast<float>(varied[i].tMs - varied[i - 1].tMs));
        // Même lissage que la pression simulée.
        smoothed += defaults.simSpeedAlphaUp * (dist / dt - smoothed);
        speeds.push_back(smoothed);
    }
    const float lo = percentile(speeds, kCalibLowPercentile);
    const float hi = percentile(speeds, kCalibHighPercentile);
    // Garde-fou : une plage trop étroite ferait sauter la pression au moindre changement de vitesse.
    if (hi - lo >= defaults.simSpeedRangeDpPerMs * 0.25f) {
        r.hasSpeed = true;
        r.speedMinDpPerMs = lo;
        r.speedRangeDpPerMs = hi - lo;
    }
    return r;
}

}  // namespace esquisse
