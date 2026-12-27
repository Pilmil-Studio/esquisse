// Rejeu déterministe d'InputStage : trajectoires synthétiques définies en dp, échantillonnées à 60/120/240 Hz,
// converties en px à 1, 1,5 et 3 px/dp. Caractérise le filtre livré (base de comparaison pour un futur changement
// de vitesse en dp/s) ; les assertions des scénarios sont des garde-fous larges, pas des seuils de qualité.
// Le tableau des métriques (en dp) est imprimé sur stdout. Données fabriquées uniquement.
#include "input/InputStage.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <random>
#include <string>
#include <vector>

namespace esquisse {
namespace {

constexpr float kIdentity[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
constexpr double kT0 = 1000.0;
constexpr float kStabilization = 0.5f;

struct Pt { double x, y; };   // dp

struct Scenario {
    const char* name;
    double durationS;
    bool stylus;                       // pression matérielle (sinon pression simulée du doigt)
    Pt (*pos)(double t);               // position en dp au temps t (s)
    double (*pressure)(double t);      // pression matérielle, utilisée si stylus
};

double noNoisePressure(double) { return 0.5; }

Pt posDiagonal(double t) { return {10.0 + 30.0 * t * 0.8660254, 10.0 + 30.0 * t * 0.5}; }

// Tremblement : sinus 8 Hz de 0,3 dp perpendiculaire à la diagonale + bruit pseudo-aléatoire (graine fixe).
// Le bruit est tiré par l'indice d'échantillon dans le générateur ; ici seule la partie sinus est déterministe en t.
Pt posTremorSine(double t) {
    const double s = 0.3 * std::sin(2.0 * M_PI * 8.0 * t);
    const Pt p = posDiagonal(t);
    return {p.x - s * 0.5, p.y + s * 0.8660254};
}

Pt posCircle(double t) {
    const double r = 12.0, omega = 60.0 / r;   // 60 dp/s
    return {60.0 + r * std::cos(omega * t), 60.0 + r * std::sin(omega * t)};
}

Pt posCorner(double t) {
    return t <= 0.5 ? Pt{10.0 + 100.0 * t, 10.0} : Pt{60.0, 10.0 + 100.0 * (t - 0.5)};
}

Pt posAccel(double t) { return {10.0 + 0.5 * 300.0 * t * t, 40.0}; }

Pt posStopResume(double t) {
    if (t <= 0.4) return {10.0 + 150.0 * t, 40.0};
    if (t <= 0.9) return {70.0, 40.0};
    return {70.0 + 150.0 * (t - 0.9), 40.0};
}

Pt posLine80(double t) { return {10.0 + 80.0 * t, 40.0}; }
double pressureVarying(double t) { return 0.55 + 0.35 * std::sin(2.0 * M_PI * 1.5 * t); }

const Scenario kScenarios[] = {
    {"diag_lente",   1.5, false, posDiagonal,   noNoisePressure},
    {"diag_tremor",  1.5, false, posTremorSine, noNoisePressure},
    {"cercles",      1.5, false, posCircle,     noNoisePressure},
    {"angle_90",     1.0, false, posCorner,     noNoisePressure},
    {"acceleration", 1.2, false, posAccel,      noNoisePressure},
    {"arret_reprise", 1.3, false, posStopResume, noNoisePressure},
    {"pression_var", 1.0, true,  posLine80,     pressureVarying},
};

struct In { double xDp, yDp, tMs; float pressure; };

// Fonction pure : mêmes arguments, même suite d'entrées.
std::vector<In> makeInputs(const Scenario& sc, double hz, bool addNoise) {
    std::mt19937 rng(12345u);
    std::uniform_real_distribution<double> u(-0.25, 0.25);
    std::vector<In> v;
    const int n = static_cast<int>(std::floor(sc.durationS * hz + 1e-9)) + 1;
    for (int k = 0; k < n; ++k) {
        const double t = k / hz;
        Pt p = sc.pos(t);
        if (addNoise) {
            p.x += u(rng);
            p.y += u(rng);
        }
        v.push_back({p.x, p.y, kT0 + t * 1000.0, sc.stylus ? static_cast<float>(sc.pressure(t)) : -1.0f});
    }
    return v;
}

struct Replayed {
    std::vector<StrokeSample> out;
    double finalTrailDp = 0.0;
    double maxTrailDp = 0.0;
};

// Convention de l'appli : CanvasSurface.kt passe displayMetrics.density (= px/dp) comme dp_per_px, alors que
// esquisse_engine.h documente « 1 dp = dp_per_px pixels ». `appConvention` = true reproduit ce qui est livré.
Replayed replay(const std::vector<In>& in, double pxPerDp, float stabilization, bool appConvention = true) {
    Replayed r;
    InputStage st;
    const InputProfile prof = InputProfile::fromStabilization(stabilization);
    auto raw = [&](const In& s) {
        return RawSample{static_cast<float>(s.xDp * pxPerDp), static_cast<float>(s.yDp * pxPerDp), s.tMs,
                         s.pressure, -1.0f, 0.0f, 0.0f};
    };
    st.begin(raw(in[0]), prof, kIdentity,
             static_cast<float>(appConvention ? pxPerDp : 1.0 / pxPerDp));
    bool any = false;
    float lx = 0, ly = 0;
    for (std::size_t i = 0; i < in.size(); ++i) {
        const std::size_t before = r.out.size();
        st.add(raw(in[i]), r.out);
        if (r.out.size() > before) {
            lx = r.out.back().x;
            ly = r.out.back().y;
            any = true;
        }
        if (any) {
            const double d = std::hypot(in[i].xDp * pxPerDp - lx, in[i].yDp * pxPerDp - ly) / pxPerDp;
            r.maxTrailDp = std::max(r.maxTrailDp, d);
            r.finalTrailDp = d;
        }
    }
    return r;
}

bool sameBits(const std::vector<StrokeSample>& a, const std::vector<StrokeSample>& b) {
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (std::memcmp(&a[i].x, &b[i].x, sizeof(float)) || std::memcmp(&a[i].y, &b[i].y, sizeof(float)) ||
            std::memcmp(&a[i].pressure, &b[i].pressure, sizeof(float)))
            return false;
    }
    return true;
}

// Écart-type (dp) de la distance signée des sorties à la diagonale idéale.
double residualNoiseDp(const std::vector<StrokeSample>& out, double pxPerDp) {
    const double nx = -0.5, ny = 0.8660254;   // normale de la diagonale
    std::vector<double> d;
    for (const auto& s : out) d.push_back(((s.x / pxPerDp - 10.0) * nx + (s.y / pxPerDp - 10.0) * ny));
    if (d.size() < 2) return 0.0;
    double m = 0.0;
    for (double v : d) m += v;
    m /= static_cast<double>(d.size());
    double q = 0.0;
    for (double v : d) q += (v - m) * (v - m);
    return std::sqrt(q / static_cast<double>(d.size()));
}

// Dépassement (dp) au-delà du sommet (60, 10) dans la direction d'arrivée (+x).
double overshootDp(const std::vector<StrokeSample>& out, double pxPerDp) {
    double best = 0.0;
    for (const auto& s : out) best = std::max(best, s.x / pxPerDp - 60.0);
    return best;
}

double pressureGap(const std::vector<StrokeSample>& out, const Scenario& sc) {
    double sum = 0.0;
    for (const auto& s : out) sum += std::fabs(s.pressure - sc.pressure(s.t * 0.001));
    return out.empty() ? 0.0 : sum / static_cast<double>(out.size());
}

double maxPressureStep(const std::vector<StrokeSample>& out) {
    double m = 0.0;
    for (std::size_t i = 1; i < out.size(); ++i) m = std::max(m, static_cast<double>(std::fabs(out[i].pressure - out[i - 1].pressure)));
    return m;
}

// Écart (dp) du sommet (60, 10) à la polyligne émise.
double cornerErrorDp(const std::vector<StrokeSample>& out, double pxPerDp) {
    double best = 1e9;
    const double vx = 60.0 * pxPerDp;
    const double vy = 10.0 * pxPerDp;
    for (std::size_t i = 0; i + 1 < out.size(); ++i) {
        const double ax = out[i].x, ay = out[i].y;
        const double bx = out[i + 1].x, by = out[i + 1].y;
        const double dx = bx - ax, dy = by - ay;
        const double lenSq = dx * dx + dy * dy;
        const double u = lenSq > 1e-9 ? std::clamp(((vx - ax) * dx + (vy - ay) * dy) / lenSq, 0.0, 1.0) : 0.0;
        const double d = std::hypot(vx - (ax + dx * u), vy - (ay + dy * u)) / pxPerDp;
        best = std::min(best, d);
    }
    return best;
}

TEST(InputStageReplay, ObservedCase120HzIdentityStabilization50) {
    // 120 échantillons/s, doigt à 200 dp/s pendant 1 s en ligne droite, stabilisation 50 %, convention de l'appli
    // (dp_per_px = densité). Avec le filtre normalisé en dp/s (réf. 1,5 px/dp), la traîne est invariante en densité.
    const double density[] = {1.0, 1.5, 3.0};
    double trails[3]{};
    double minTrail = 1e9, maxTrail = 0.0;
    for (int i = 0; i < 3; ++i) {
        std::vector<In> in;
        for (int k = 0; k <= 120; ++k) {
            const double t = k / 120.0;
            in.push_back({10.0 + 200.0 * t, 40.0, kT0 + t * 1000.0, -1.0f});
        }
        const Replayed r = replay(in, density[i], 0.5f);
        trails[i] = r.finalTrailDp;
        minTrail = std::min(minTrail, trails[i]);
        maxTrail = std::max(maxTrail, trails[i]);
        std::printf("[cas observé] %.1f px/dp : traîne finale %.3f dp\n", density[i], trails[i]);
        EXPECT_LE(trails[i], 8.5) << density[i] << " px/dp";
    }
    EXPECT_LE(maxTrail - minTrail, 0.5) << "dispersion entre densités";
}

TEST(InputStageReplay, Deterministic) {
    for (const Scenario& sc : kScenarios) {
        for (double hz : {60.0, 120.0, 240.0}) {
            for (double d : {1.0, 1.5, 3.0}) {
                const auto in = makeInputs(sc, hz, true);
                const Replayed a = replay(in, d, kStabilization);
                const Replayed b = replay(in, d, kStabilization);
                EXPECT_TRUE(sameBits(a.out, b.out)) << sc.name << " " << hz << " Hz " << d << " px/dp";
                EXPECT_TRUE(sameBits(a.out, replay(makeInputs(sc, hz, true), d, kStabilization).out)) << sc.name;
            }
        }
    }
}

TEST(InputStageReplay, MetricsTableAndGuardrails) {
    std::printf("\n%-14s %5s %6s | %7s %7s %8s %8s %8s %6s\n", "scenario", "Hz", "px/dp", "trFin", "trMax", "bruit",
                "depass", "dPress", "nOut");
    for (const Scenario& sc : kScenarios) {
        const bool noisy = std::strcmp(sc.name, "diag_tremor") == 0;
        for (double hz : {60.0, 120.0, 240.0}) {
            for (double d : {1.0, 1.5, 3.0}) {
                const auto in = makeInputs(sc, hz, noisy);
                const Replayed r = replay(in, d, kStabilization);
                ASSERT_FALSE(r.out.empty()) << sc.name;

                double minX = 1e9, minY = 1e9, maxX = -1e9, maxY = -1e9;
                for (const In& s : in) {
                    minX = std::min(minX, s.xDp); maxX = std::max(maxX, s.xDp);
                    minY = std::min(minY, s.yDp); maxY = std::max(maxY, s.yDp);
                }
                for (const auto& s : r.out) {
                    ASSERT_TRUE(std::isfinite(s.x) && std::isfinite(s.y) && std::isfinite(s.pressure)) << sc.name;
                    EXPECT_GE(s.x / d, minX - 10.0) << sc.name;
                    EXPECT_LE(s.x / d, maxX + 10.0) << sc.name;
                    EXPECT_GE(s.y / d, minY - 10.0) << sc.name;
                    EXPECT_LE(s.y / d, maxY + 10.0) << sc.name;
                    EXPECT_GE(s.pressure, 0.0f);
                    EXPECT_LE(s.pressure, 1.0f);
                }
                EXPECT_TRUE(std::isfinite(r.finalTrailDp));
                EXPECT_LT(r.maxTrailDp, 200.0) << sc.name;

                const bool isNoise = noisy;
                const bool isCorner = std::strcmp(sc.name, "angle_90") == 0;
                const double noise = isNoise ? residualNoiseDp(r.out, d) : NAN;
                const double over = isCorner ? overshootDp(r.out, d) : NAN;
                if (isCorner) {
                    EXPECT_LT(cornerErrorDp(r.out, d), 1.5) << hz << " Hz " << d << " px/dp";
                    EXPECT_LE(over, 0.25) << hz << " Hz " << d << " px/dp";
                }
                const double dp = sc.stylus ? pressureGap(r.out, sc) : maxPressureStep(r.out);
                std::printf("%-14s %5.0f %6.1f | %7.2f %7.2f %8.3f %8.3f %8.3f %6zu\n", sc.name, hz, d,
                            r.finalTrailDp, r.maxTrailDp, noise, over, dp, r.out.size());
            }
        }
    }
    std::printf("(trFin/trMax en dp ; bruit = écart-type dp ; depass = dp au-delà du sommet ; dPress = écart moyen à la "
                "pression matérielle (stylet) ou plus grand saut de pression simulée)\n");
}

} // namespace
} // namespace esquisse
