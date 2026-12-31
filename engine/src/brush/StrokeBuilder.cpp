#include "brush/StrokeBuilder.hpp"

#include "innovations/PcStudioTools.hpp"
#include "innovations/PigmentPhysics.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace esquisse {

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kTwoPi = 6.28318530717958647692f;
constexpr float kMinDist = 1e-4f;

struct Vec2 {
    float x = 0.0f;
    float y = 0.0f;
};

float smoothstep01(float u) noexcept {
    const float c = std::clamp(u, 0.0f, 1.0f);
    return c * c * (3.0f - 2.0f * c);
}

float shapePressure(float pressure, float gamma) noexcept {
    const float p = std::clamp(pressure, 0.0f, 1.0f);
    if (!std::isfinite(gamma) || gamma <= 0.0f || gamma == 1.0f) {
        return p;
    }
    return std::pow(p, std::clamp(gamma, 0.05f, 10.0f));
}

// `startPressure` : pression du premier échantillon (point de pose), référence neutre de la zone de départ.
float mapRadius(const BrushParams& params, float pressure, float startPressure, float arcLenPx,
                float attackLenPx, float attackMin) noexcept {
    const float p = shapePressure(pressure, params.pressureGamma);
    const float factor = params.minRadiusFactor +
                         (params.maxRadiusFactor - params.minRadiusFactor) * p;

    if (params.startStyle == EdgeStyle::Legacy) {
        float attack = 1.0f;
        if (attackLenPx > 0.0f && arcLenPx < attackLenPx) {
            // Montée douce (smoothstep) de attackMin à 1 sur la longueur d'attaque.
            const float u = std::clamp(arcLenPx / attackLenPx, 0.0f, 1.0f);
            attack = attackMin + (1.0f - attackMin) * (u * u * (3.0f - 2.0f * u));
        }
        return std::max(1.0f, params.baseRadius * factor * attack);
    }

    const float nominal = params.baseRadius;
    float attack = 1.0f;
    float attackSpan = 0.0f;
    if (params.startStyle == EdgeStyle::Soft) {
        attackSpan = nominal;
        attack = 0.7f + 0.3f * smoothstep01(arcLenPx / std::max(nominal, 1e-3f));
    } else if (params.startStyle == EdgeStyle::Tapered) {
        attackSpan = attackLenPx;
        if (attackLenPx > 0.0f && arcLenPx < attackLenPx) {
            attack = attackMin + (1.0f - attackMin) * smoothstep01(arcLenPx / attackLenPx);
        }
    }

    // Zone de départ : pas de bourrelet. Le facteur de vitesse (porté par la pression) est neutralisé au départ
    // (on part du facteur de la pression de pose) puis rendu progressivement ; le rayon ne dépasse pas le nominal.
    const float zone = std::max(attackSpan, 2.0f * nominal);
    float effFactor = factor;
    float cap = std::numeric_limits<float>::max();
    if (arcLenPx < zone) {
        const float ps = shapePressure(startPressure, params.pressureGamma);
        const float startFactor = params.minRadiusFactor +
                                  (params.maxRadiusFactor - params.minRadiusFactor) * ps;
        const float ramp = smoothstep01(arcLenPx / zone);
        effFactor = startFactor + (factor - startFactor) * ramp;
        cap = nominal;
    }
    return std::max(1.0f, std::min(params.baseRadius * effFactor * attack, cap));
}

float mapFlow(const BrushParams& params, float pressure) noexcept {
    const float p = shapePressure(pressure, params.pressureGamma);
    const float factor = params.minOpacityFactor +
                         (params.maxOpacityFactor - params.minOpacityFactor) * p;
    return std::clamp(factor, 0.04f, 1.0f);
}

// Facteur d'effet de l'inclinaison : tiltResponse * sin(tilt), tilt borné à [0, pi/2].
float tiltFactor(const BrushParams& params, float tilt) noexcept {
    if (params.tiltResponse <= 0.0f) {
        return 0.0f;
    }
    const float t = std::clamp(tilt, 0.0f, 0.5f * kPi);
    return std::clamp(params.tiltResponse, 0.0f, 1.0f) * std::sin(t);
}

float lerpAngle(float a, float b, float t) noexcept {
    float diff = std::fmod(b - a, kTwoPi);
    if (diff > kPi) {
        diff -= kTwoPi;
    } else if (diff < -kPi) {
        diff += kTwoPi;
    }
    return a + diff * t;
}

Vec2 evalCentripetalCatmullRom(Vec2 p0, Vec2 p1, Vec2 p2, Vec2 p3, float u) noexcept {
    auto knotStep = [](Vec2 a, Vec2 b) noexcept -> float {
        const float d = std::hypot(b.x - a.x, b.y - a.y);
        return (d > kMinDist) ? std::sqrt(d) : 1e-2f;
    };

    const float dt0 = knotStep(p0, p1);
    const float dt1 = knotStep(p1, p2);
    const float dt2 = knotStep(p2, p3);

    const float t0 = 0.0f;
    const float t1 = t0 + dt0;
    const float t2 = t1 + dt1;
    const float t3 = t2 + dt2;

    const float t = t1 + u * (t2 - t1);

    auto lerpPt = [](Vec2 a, Vec2 b, float ta, float tb, float tv) noexcept -> Vec2 {
        const float w = (tv - ta) / (tb - ta);
        return {a.x + (b.x - a.x) * w, a.y + (b.y - a.y) * w};
    };

    const Vec2 a1 = lerpPt(p0, p1, t0, t1, t);
    const Vec2 a2 = lerpPt(p1, p2, t1, t2, t);
    const Vec2 a3 = lerpPt(p2, p3, t2, t3, t);

    const Vec2 b1 = lerpPt(a1, a2, t0, t2, t);
    const Vec2 b2 = lerpPt(a2, a3, t1, t3, t);

    return lerpPt(b1, b2, t1, t2, t);
}

// Temps mis à parcourir un diamètre : ce que le tampon « reste » sur place.
std::uint32_t dwellMs(float radius, float pxPerMs) noexcept {
    return static_cast<std::uint32_t>(std::min(800.0f, 2.0f * radius / std::max(pxPerMs, 0.001f)));
}

template <class Samples>
Vec2 resolvePrevControlPoint(const Samples& samples, std::size_t segIndex) noexcept {
    const Vec2 p1{samples[segIndex].x, samples[segIndex].y};
    const Vec2 p2{samples[segIndex + 1].x, samples[segIndex + 1].y};
    for (std::size_t i = segIndex; i > 0; --i) {
        const Vec2 candidate{samples[i - 1].x, samples[i - 1].y};
        if (std::hypot(candidate.x - p1.x, candidate.y - p1.y) >= kMinDist) {
            return candidate;
        }
    }
    return {2.0f * p1.x - p2.x, 2.0f * p1.y - p2.y};
}

template <class Samples>
Vec2 resolveNextControlPoint(const Samples& samples, std::size_t segIndex,
                             bool useEndPhantom) noexcept {
    const Vec2 p1{samples[segIndex].x, samples[segIndex].y};
    const Vec2 p2{samples[segIndex + 1].x, samples[segIndex + 1].y};
    if (!useEndPhantom && segIndex + 2 < samples.size()) {
        const Vec2 candidate{samples[segIndex + 2].x, samples[segIndex + 2].y};
        if (std::hypot(candidate.x - p2.x, candidate.y - p2.y) >= kMinDist) {
            return candidate;
        }
    }
    return {2.0f * p2.x - p1.x, 2.0f * p2.y - p1.y};
}

} // namespace

std::uint64_t StrokeBuilder::Rng::nextU64() noexcept {
    state += 0x9e3779b97f4a7c15ULL;
    std::uint64_t z = state;
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
    return z ^ (z >> 31);
}

float StrokeBuilder::Rng::nextFloat01() noexcept {
    return static_cast<float>(nextU64() >> 40) * (1.0f / 16777216.0f);
}

float StrokeBuilder::Rng::nextSigned() noexcept {
    return nextFloat01() * 2.0f - 1.0f;
}

void StrokeBuilder::applyJitter(const BrushParams& params, Rng& rng, float& radius, float& flow,
                                float& x, float& y, float& angle) noexcept {
    if (params.scatter > 0.0f) {
        const float theta = rng.nextFloat01() * kTwoPi;
        const float dist = std::sqrt(rng.nextFloat01()) * params.scatter * radius;
        x += std::cos(theta) * dist;
        y += std::sin(theta) * dist;
    }
    if (params.angleJitter > 0.0f) {
        angle += rng.nextSigned() * params.angleJitter;
    }
    if (params.opacityJitter > 0.0f) {
        const float oj = std::clamp(params.opacityJitter, 0.0f, 1.0f);
        flow = std::clamp(flow * (1.0f - rng.nextFloat01() * oj), 0.01f, 1.0f);
    }
    if (params.contourNoise > 0.0f) {
        const float cn = std::clamp(params.contourNoise, 0.0f, 1.0f);
        radius = std::max(1.0f, radius * (1.0f + rng.nextSigned() * cn * 0.15f));
    }
    if (params.dualTipShape >= 0 && params.dualTipStrength > 0.0f) {
        const float ds = std::clamp(params.dualTipStrength, 0.0f, 1.0f);
        flow = std::clamp(flow * (1.0f - ds * 0.25f * rng.nextFloat01()), 0.01f, 1.0f);
    }
}

std::uint32_t StrokeBuilder::jitterColor(std::uint32_t baseArgb, const BrushParams& params,
                                         std::uint64_t seed, std::uint32_t dabIndex) noexcept {
    if (params.hueJitter <= 0.0f && params.satJitter <= 0.0f && params.lightJitter <= 0.0f) {
        return baseArgb;
    }
    Rng rng(seed ^ (static_cast<std::uint64_t>(dabIndex) * 0x9e3779b97f4a7c15ULL));
    const float rH = rng.nextSigned();
    const float rS = rng.nextSigned();
    const float rL = rng.nextSigned();
    return shiftColour(baseArgb, params, rH, rS, rL);
}

void StrokeBuilder::colourJitterBytes(const BrushParams& params, Rng& rng, std::uint8_t out[3]) noexcept {
    if (params.hueJitter <= 0.0f && params.satJitter <= 0.0f && params.lightJitter <= 0.0f) {
        return;
    }
    for (int i = 0; i < 3; ++i) {
        out[i] = static_cast<std::uint8_t>(static_cast<std::int8_t>(std::lround(rng.nextSigned() * 127.0f)));
    }
}

void StrokeBuilder::dabColour(Rng& rng, float pressure, float tilt, float speed,
                              std::uint8_t out[3]) const noexcept {
    if (!colourDynamics_) {
        colourJitterBytes(params_, rng, out);
        return;
    }
    const float jitter[3] = {params_.hueJitter, params_.satJitter, params_.lightJitter};
    // Ne tire que si la gigue par tampon tirait déjà : les réglages de couleur ne déplacent aucun tampon.
    float dab[3] = {0.0f, 0.0f, 0.0f};
    if (jitter[0] > 0.0f || jitter[1] > 0.0f || jitter[2] > 0.0f) {
        for (float& v : dab) v = rng.nextSigned();
    }
    const float p = std::clamp(pressure, 0.0f, 1.0f);
    const float t = std::clamp(tilt / (0.5f * kPi), 0.0f, 1.0f);
    for (std::size_t c = 0; c < 3; ++c) {
        const float shift = jitter[c] * dab[c] + strokeShift_[c] * params_.strokeColour[c] +
                            params_.pressureColour[c] * p + params_.tiltColour[c] * t + params_.speedColour[c] * speed;
        const float v = colourAmps_[c] > 0.0f ? std::clamp(shift / colourAmps_[c], -1.0f, 1.0f) : 0.0f;
        out[c] = static_cast<std::uint8_t>(static_cast<std::int8_t>(std::lround(v * 127.0f)));
    }
}

std::uint32_t StrokeBuilder::shiftColour(std::uint32_t baseArgb, const BrushParams& params,
                                         float rH, float rS, float rL) noexcept {
    const std::uint8_t a = static_cast<std::uint8_t>((baseArgb >> 24) & 0xFFu);
    const float r = static_cast<float>((baseArgb >> 16) & 0xFFu) / 255.0f;
    const float g = static_cast<float>((baseArgb >> 8) & 0xFFu) / 255.0f;
    const float b = static_cast<float>(baseArgb & 0xFFu) / 255.0f;

    const float maxC = std::max({r, g, b});
    const float minC = std::min({r, g, b});
    const float delta = maxC - minC;
    float l = 0.5f * (maxC + minC);
    float s = 0.0f;
    float h = 0.0f;
    if (delta > 1e-6f) {
        s = delta / (1.0f - std::fabs(2.0f * l - 1.0f));
        if (maxC == r) {
            h = 60.0f * std::fmod((g - b) / delta, 6.0f);
        } else if (maxC == g) {
            h = 60.0f * ((b - r) / delta + 2.0f);
        } else {
            h = 60.0f * ((r - g) / delta + 4.0f);
        }
        if (h < 0.0f) {
            h += 360.0f;
        }
    }

    h = std::fmod(h + rH * std::clamp(params.hueJitter, 0.0f, 1.0f) * 180.0f + 360.0f, 360.0f);
    s = std::clamp(s + rS * std::clamp(params.satJitter, 0.0f, 1.0f), 0.0f, 1.0f);
    l = std::clamp(l + rL * std::clamp(params.lightJitter, 0.0f, 1.0f), 0.0f, 1.0f);

    const float c = (1.0f - std::fabs(2.0f * l - 1.0f)) * s;
    const float x = c * (1.0f - std::fabs(std::fmod(h / 60.0f, 2.0f) - 1.0f));
    const float m = l - 0.5f * c;
    float rr = 0.0f, gg = 0.0f, bb = 0.0f;
    if (h < 60.0f) { rr = c; gg = x; }
    else if (h < 120.0f) { rr = x; gg = c; }
    else if (h < 180.0f) { gg = c; bb = x; }
    else if (h < 240.0f) { gg = x; bb = c; }
    else if (h < 300.0f) { rr = x; bb = c; }
    else { rr = c; bb = x; }

    const auto toByte = [](float v) noexcept -> std::uint32_t {
        return static_cast<std::uint32_t>(std::clamp(std::lround(v * 255.0f), 0L, 255L));
    };
    return (static_cast<std::uint32_t>(a) << 24) |
           (toByte(rr + m) << 16) |
           (toByte(gg + m) << 8) |
           toByte(bb + m);
}

Dab StrokeBuilder::applyTilt(const Dab& dab, float tiltK) noexcept {
    if (tiltK <= 0.0f) {
        return dab;
    }
    const float stretch = 1.0f + 1.5f * tiltK;
    Dab out = dab;
    out.radius = dab.radius * stretch;
    out.aspect = dab.aspect / stretch;
    out.flow = dab.flow * (1.0f - 0.45f * tiltK);
    return out;
}

void StrokeBuilder::updateAttack(const SampleView& samples, Attack& attack) const noexcept {
    if (attack.known || samples.size() < 3) {
        return;
    }
    // Vitesse du premier segment réel : on saute l'échantillon 0 (point de pose) car le doigt y reste
    // 30 à 80 ms avant de partir (zone morte) ; ce délai faisait passer tout départ pour un départ lent.
    const BrushSample& s1 = samples[1];
    const BrushSample& s2 = samples[2];
    const float arc = std::hypot(s2.x - s1.x, s2.y - s1.y);
    const float dt = std::max(1.0f, s2.t - s1.t);
    const float v0 = arc / dt;                                          // px de toile / ms
    const float speedNorm = std::clamp((v0 - 0.15f) / (1.5f - 0.15f), 0.0f, 1.0f);
    // Le doigt accélère après la pose : la vitesse mesurée ici sous-estime celle du trait. L'attaque reste
    // donc longue même au plus lent (1,5× l'effilement) pour que le début ne dépasse pas le corps du trait.
    attack.lenPx = params_.taperLengthPx * (1.5f + 1.5f * speedNorm);   // lent : 1,5× ; rapide : 3×
    attack.minF = 0.30f - 0.20f * speedNorm;                            // lent : bout rond ; rapide : pointe
    attack.known = true;
}

void StrokeBuilder::begin(const BrushParams& params, std::uint64_t seed) {
    params_ = params;
    seed_ = seed;
    samples_.clear();
    committedDabs_.clear();
    state_ = SegmentState{};
    state_.rng = Rng(seed);
    colourDynamics_ = hasColourDynamics(params);
    if (colourDynamics_) {
        Rng stroke(seed ^ 0x5354524f4b45434cULL);
        for (float& v : strokeShift_) v = stroke.nextSigned();
        const BrushParams amp = colourAmplitudes(params);
        colourAmps_ = {amp.hueJitter, amp.satJitter, amp.lightJitter};
    }
    nextSegmentToCommit_ = 0;
    attack_ = Attack{};
    attack_.lenPx = params.taperLengthPx * 1.5f;   // provisoire (= départ lent) tant que la vitesse n'est pas connue
    attack_.minF = 0.30f;
}

Dab StrokeBuilder::firstDab(const BrushSample& s0, const Attack& attack, Rng& rng, float& tiltK) const noexcept {
    float x = s0.x;
    float y = s0.y;
    float radius = mapRadius(params_, s0.pressure, s0.pressure, 0.0f, attack.lenPx, attack.minF);
    float flow = mapFlow(params_, s0.pressure);
    const float aspect = std::clamp(params_.fixedAspect, 0.05f, 1.0f);
    float angle = (aspect < 1.0f && params_.tiltResponse <= 0.0f) ? params_.fixedAngle : s0.orientation;
    if (params_.dryAccumulation) {
        flow *= DryAccumulation::dwellFactor(0);
    }
    applyJitter(params_, rng, radius, flow, x, y, angle);
    Dab dab{x, y, radius, flow, angle, aspect, static_cast<std::uint8_t>(params_.tipShape), {0, 0, 0}};
    dabColour(rng, s0.pressure, s0.tilt, 0.0f, dab.colourJitter);
    tiltK = tiltFactor(params_, s0.tilt);
    return dab;
}

void StrokeBuilder::evaluateSegment(const SampleView& samples, const Attack& attack, std::size_t segIndex,
                                    bool useEndPhantom, SegmentState& state,
                                    std::vector<InternalDab>* outInternal,
                                    std::vector<Dab>* outDabs) const {
    const float attackLenPx = attack.lenPx;
    const float attackMin = attack.minF;
    const BrushSample& s1 = samples[segIndex];
    const BrushSample& s2 = samples[segIndex + 1];

    const Vec2 p1{s1.x, s1.y};
    const Vec2 p2{s2.x, s2.y};
    const float chord = std::hypot(p2.x - p1.x, p2.y - p1.y);
    if (chord < kMinDist) {
        return;
    }

    const Vec2 p0 = resolvePrevControlPoint(samples, segIndex);
    const Vec2 p3 = resolveNextControlPoint(samples, segIndex, useEndPhantom);

    const int subSteps = std::clamp(static_cast<int>(std::ceil(chord / 0.5f)), 4, 2048);

    const float fixedAspect = std::clamp(params_.fixedAspect, 0.05f, 1.0f);
    const bool useFixedAngle = (fixedAspect < 1.0f && params_.tiltResponse <= 0.0f);
    // Même échelle que l'attaque du trait : 0,15 à 1,5 px de toile par ms.
    const float speed = !colourDynamics_
        ? 0.0f
        : std::clamp((chord / std::max(1.0f, s2.t - s1.t) - 0.15f) / (1.5f - 0.15f), 0.0f, 1.0f);

    const float pxPerMs = params_.dryAccumulation ? chord / std::max(1.0f, s2.t - s1.t) : 0.0f;

    auto emit = [&](float x, float y, float radius, float flow, float angle,
                    float arcPos, float timeMs, float tiltK, float pressure, float tilt) {
        if (useFixedAngle) {
            angle = params_.fixedAngle;
        }
        if (params_.dryAccumulation) {
            flow *= DryAccumulation::dwellFactor(dwellMs(radius, pxPerMs));
        }
        applyJitter(params_, state.rng, radius, flow, x, y, angle);
        Dab dab{x, y, radius, flow, angle, fixedAspect,
                static_cast<std::uint8_t>(params_.tipShape), {0, 0, 0}};
        dabColour(state.rng, pressure, tilt, speed, dab.colourJitter);
        if (outInternal != nullptr) {
            outInternal->push_back(InternalDab{dab, arcPos, timeMs, tiltK});
        }
        if (outDabs != nullptr) {
            outDabs->push_back(applyTilt(dab, tiltK));
        }
    };

    float prevX = p1.x;
    float prevY = p1.y;
    float prevP = std::clamp(s1.pressure, 0.0f, 1.0f);
    float prevTime = s1.t;
    float prevAngle = s1.orientation;
    float prevTilt = s1.tilt;
    const float startP = std::clamp(samples[0].pressure, 0.0f, 1.0f);
    float prevR = mapRadius(params_, prevP, startP, state.arcLen, attackLenPx, attackMin);

    for (int i = 1; i <= subSteps; ++i) {
        const float u = static_cast<float>(i) / static_cast<float>(subSteps);
        const Vec2 pt = evalCentripetalCatmullRom(p0, p1, p2, p3, u);
        const float ds = std::hypot(pt.x - prevX, pt.y - prevY);
        const float p = std::clamp(s1.pressure + (s2.pressure - s1.pressure) * u, 0.0f, 1.0f);
        const float timeMs = s1.t + (s2.t - s1.t) * u;
        const float angle = lerpAngle(s1.orientation, s2.orientation, u);
        const float tilt = s1.tilt + (s2.tilt - s1.tilt) * u;

        if (ds > 1e-6f) {
            const float r = mapRadius(params_, p, startP, state.arcLen + ds, attackLenPx, attackMin);
            const float avgR = 0.5f * (prevR + r);
            const float step = std::max(1.2f, avgR * params_.spacingRatio);
            const float dPhase = ds / step;

            float remainingPhase = dPhase;
            float baseAlpha = 0.0f;
            while (state.phase + remainingPhase >= 1.0f) {
                const float needPhase = 1.0f - state.phase;
                const float alpha = std::clamp(baseAlpha + needPhase / dPhase, 0.0f, 1.0f);
                const float dabArc = state.arcLen + ds * alpha;
                const float dabP = std::clamp(prevP + (p - prevP) * alpha, 0.0f, 1.0f);
                const float dabR = mapRadius(params_, dabP, startP, dabArc, attackLenPx, attackMin);
                const float dabFlow = mapFlow(params_, dabP);
                const float dabTime = prevTime + (timeMs - prevTime) * alpha;
                const float dabAngle = lerpAngle(prevAngle, angle, alpha);
                const float dabX = prevX + (pt.x - prevX) * alpha;
                const float dabY = prevY + (pt.y - prevY) * alpha;
                const float dabTilt = prevTilt + (tilt - prevTilt) * alpha;
                const float dabTiltK = tiltFactor(params_, dabTilt);

                emit(dabX, dabY, dabR, dabFlow, dabAngle, dabArc, dabTime, dabTiltK, dabP, dabTilt);

                remainingPhase -= needPhase;
                baseAlpha = alpha;
                state.phase = 0.0f;
            }
            state.phase += remainingPhase;
            state.arcLen += ds;
            prevR = r;
        }

        prevX = pt.x;
        prevY = pt.y;
        prevP = p;
        prevTime = timeMs;
        prevAngle = angle;
        prevTilt = tilt;
    }
}

void StrokeBuilder::add(const BrushSample* samples, int n,
                        std::vector<Dab>& committed, std::vector<Dab>& provisional) {
    committed.clear();
    provisional.clear();

    if (samples != nullptr && n > 0) {
        for (int i = 0; i < n; ++i) {
            samples_.push_back(samples[i]);
            const SampleView view{samples_.data(), samples_.size(), nullptr, 0};
            if (samples_.size() == 1) {
                float tiltK = 0.0f;
                const Dab dab = firstDab(samples_[0], attack_, state_.rng, tiltK);
                committedDabs_.push_back(InternalDab{dab, 0.0f, samples_[0].t, tiltK});
                committed.push_back(applyTilt(dab, tiltK));
            }

            updateAttack(view, attack_);
            while (samples_.size() >= nextSegmentToCommit_ + 3) {
                evaluateSegment(view, attack_, nextSegmentToCommit_, false, state_, &committedDabs_, &committed);
                ++nextSegmentToCommit_;
            }
        }
    }

    if (samples_.size() >= 2 && nextSegmentToCommit_ == samples_.size() - 2) {
        SegmentState tempState = state_;
        const SampleView view{samples_.data(), samples_.size(), nullptr, 0};
        evaluateSegment(view, attack_, nextSegmentToCommit_, true, tempState, nullptr, &provisional);
    }
}

void StrokeBuilder::preview(const BrushSample* extra, int n,
                            std::vector<Dab>& outCommitted, std::vector<Dab>& outProvisional) const {
    outCommitted.clear();
    outProvisional.clear();

    // Même déroulé que add(), sur un état local de taille fixe : les échantillons déjà reçus restent en place
    // (lus à travers la vue), seuls l'état du segment (dont le Rng), l'attaque et le compteur sont copiés.
    SegmentState state = state_;
    Attack attack = attack_;
    std::size_t nextSeg = nextSegmentToCommit_;
    SampleView view{samples_.data(), samples_.size(), extra, 0};

    if (extra != nullptr && n > 0) {
        for (int i = 0; i < n; ++i) {
            view.nb = static_cast<std::size_t>(i) + 1;
            if (view.size() == 1) {
                float tiltK = 0.0f;
                const Dab dab = firstDab(view[0], attack, state.rng, tiltK);
                outCommitted.push_back(applyTilt(dab, tiltK));
            }

            updateAttack(view, attack);
            while (view.size() >= nextSeg + 3) {
                evaluateSegment(view, attack, nextSeg, false, state, nullptr, &outCommitted);
                ++nextSeg;
            }
        }
    }

    if (view.size() >= 2 && nextSeg == view.size() - 2) {
        SegmentState tempState = state;
        evaluateSegment(view, attack, nextSeg, true, tempState, nullptr, &outProvisional);
    }
}

// Effile la toute fin d'un geste levé en mouvement. Borné à ce qui a été tracé dans les 80 dernières ms (à peine
// affiché : pas de saut visible) et à 6 rayons ; un doigt immobile avant la levée ne garde aucun tampon dans la fenêtre.
void StrokeBuilder::applyLiftTaper(std::vector<InternalDab>& dabs) const {
    if (dabs.empty()) {
        return;
    }
    const float since = samples_.back().t - 80.0f;
    const float from = dabs.back().arcPos - 6.0f * params_.baseRadius;
    std::size_t first = dabs.size();
    while (first > 0 && dabs[first - 1].timeMs >= since && dabs[first - 1].arcPos >= from) {
        --first;
    }
    const std::size_t count = dabs.size() - first;
    if (count < 2) {
        return;
    }
    std::vector<InkPoint> ramp(count);
    LiftOffTaper::applyTailTaper(ramp, static_cast<int>(count), 1.0f - 0.9f * std::min(params_.liftTaper, 1.0f));
    for (std::size_t i = 0; i < count; ++i) {
        float& r = dabs[first + i].dab.radius;
        r = std::max(std::min(r, 0.75f), r * ramp[i].pressure);
    }
}

void StrokeBuilder::finish(std::vector<Dab>& all) {
    all.clear();
    if (samples_.empty()) {
        return;
    }

    std::vector<InternalDab> finalDabs = committedDabs_;
    SegmentState finalState = state_;
    if (samples_.size() >= 2 && nextSegmentToCommit_ == samples_.size() - 2) {
        const SampleView view{samples_.data(), samples_.size(), nullptr, 0};
        evaluateSegment(view, attack_, nextSegmentToCommit_, true, finalState, &finalDabs, nullptr);
    }

    const bool taperedEnd = (params_.endStyle == EdgeStyle::Legacy || params_.endStyle == EdgeStyle::Tapered);
    if (!taperedEnd && finalDabs.size() > 1) {
        // Fin Round/Soft : pas de bourrelet (vitesse neutralisée et rayon borné au nominal sur les
        // max(longueur, 2 × rayon) derniers px), puis rampe courte vers 0,7 du rayon pour Soft.
        const float nominal = params_.baseRadius;
        const float sEnd = finalDabs.back().arcPos;
        const float sZone = std::max(0.0f, sEnd - 2.0f * nominal);

        float refRadius = finalDabs.front().dab.radius;
        float refFlow = finalDabs.front().dab.flow;
        for (const auto& idab : finalDabs) {
            if (idab.arcPos <= sZone) {
                refRadius = idab.dab.radius;
                refFlow = idab.dab.flow;
            }
        }
        const float sSoft = sEnd - nominal;
        for (auto& idab : finalDabs) {
            if (idab.arcPos <= sZone) {
                continue;
            }
            idab.dab.radius = std::min({idab.dab.radius, refRadius, nominal});
            idab.dab.flow = std::min(idab.dab.flow, refFlow);
            if (params_.endStyle == EdgeStyle::Soft) {
                const float t = smoothstep01((idab.arcPos - sSoft) / std::max(nominal, 1e-3f));
                idab.dab.radius = std::max(1.0f, idab.dab.radius * (1.0f - 0.3f * t));
            }
        }
    }

    if (taperedEnd && params_.taperLengthPx > 0.0f && !finalDabs.empty()) {
        const float sEnd = finalDabs.back().arcPos;
        const float sStart = std::max(0.0f, sEnd - params_.taperLengthPx);

        // Ignorer la décélération des 40 dernières ms : référence prise avant cette fenêtre.
        const double cutoffMs = static_cast<double>(samples_.back().t) - 40.0;
        bool hasPreCutoff = false;
        float refRadius = finalDabs.front().dab.radius;
        float refFlow = finalDabs.front().dab.flow;

        for (const auto& idab : finalDabs) {
            if (static_cast<double>(idab.timeMs) <= cutoffMs) {
                refRadius = idab.dab.radius;
                refFlow = idab.dab.flow;
                hasPreCutoff = true;
            }
        }

        if (hasPreCutoff) {
            for (auto& idab : finalDabs) {
                if (static_cast<double>(idab.timeMs) > cutoffMs) {
                    idab.dab.radius = std::min(idab.dab.radius, refRadius);
                    idab.dab.flow = std::min(idab.dab.flow, refFlow);
                }
            }
        } else {
            bool foundTaperStart = false;
            for (auto& idab : finalDabs) {
                if (idab.arcPos >= sStart) {
                    if (!foundTaperStart) {
                        refRadius = idab.dab.radius;
                        refFlow = idab.dab.flow;
                        foundTaperStart = true;
                    }
                    idab.dab.radius = std::min(idab.dab.radius, refRadius);
                    idab.dab.flow = std::min(idab.dab.flow, refFlow);
                }
            }
        }

        const float minEndBase = std::max(0.75f, params_.baseRadius * params_.minRadiusFactor * 0.45f);
        if (finalDabs.size() == 1) {
            auto& d = finalDabs[0].dab;
            const float baseR = d.radius;
            const float baseF = d.flow;
            const float minEndR = std::min(baseR, minEndBase);
            constexpr float t = 0.5f;
            constexpr float taper = 1.0f - (t * t);
            d.radius = minEndR + (baseR - minEndR) * taper;
            d.flow = std::clamp(baseF * (0.20f + 0.80f * taper), 0.03f, 1.0f);
        } else {
            const float taperSpan = sEnd - sStart;
            const std::size_t count = finalDabs.size();
            for (std::size_t i = 0; i < count; ++i) {
                auto& idab = finalDabs[i];
                if (taperSpan > kMinDist && idab.arcPos < sStart) {
                    continue;
                }
                const float t = (taperSpan > kMinDist)
                    ? std::clamp((idab.arcPos - sStart) / taperSpan, 0.0f, 1.0f)
                    : static_cast<float>(i) / static_cast<float>(count - 1);
                const float taper = 1.0f - (t * t);
                const float baseR = idab.dab.radius;
                const float baseF = idab.dab.flow;
                const float minEndR = std::min(baseR, minEndBase);
                idab.dab.radius = minEndR + (baseR - minEndR) * taper;
                idab.dab.flow = std::clamp(baseF * (0.20f + 0.80f * taper), 0.03f, 1.0f);
            }
        }
    }

    if (params_.liftTaper > 0.0f) {
        applyLiftTaper(finalDabs);
    }

    all.reserve(finalDabs.size());
    for (const auto& idab : finalDabs) {
        all.push_back(applyTilt(idab.dab, idab.tiltK));
    }
}

std::vector<Dab> buildStroke(const BrushParams& params, std::uint64_t seed,
                             const BrushSample* samples, int n) {
    StrokeBuilder builder;
    builder.begin(params, seed);
    std::vector<Dab> committed;
    std::vector<Dab> provisional;
    builder.add(samples, n, committed, provisional);
    std::vector<Dab> all;
    builder.finish(all);
    return all;
}

} // namespace esquisse
