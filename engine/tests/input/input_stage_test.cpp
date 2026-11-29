#include "input/InputStage.hpp"

#include <gtest/gtest.h>

#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

namespace esquisse {
namespace {

constexpr float kIdentityView[9] = {
    1.0f, 0.0f, 0.0f,
    0.0f, 1.0f, 0.0f,
    0.0f, 0.0f, 1.0f
};

// Zoom 0,5 : 1 px écran = 2 px toile.
constexpr float kZoomHalfView[9] = {
    2.0f, 0.0f, 0.0f,
    0.0f, 2.0f, 0.0f,
    0.0f, 0.0f, 1.0f
};

constexpr float kSmT510DpPerPx = 1.5f;

RawSample makeRaw(float sx, float sy, double tMs, float pressure = -1.0f, float touchMajor = -1.0f,
                  float tilt = 0.0f, float orientation = 0.0f) {
    return RawSample{sx, sy, tMs, pressure, touchMajor, tilt, orientation};
}

float pointToSegmentDist(float px, float py, float ax, float ay, float bx, float by) {
    const float vx = bx - ax;
    const float vy = by - ay;
    const float wx = px - ax;
    const float wy = py - ay;
    const float lenSq = vx * vx + vy * vy;
    if (lenSq <= 1e-8f) {
        return std::hypot(px - ax, py - ay);
    }
    const float t = std::clamp((wx * vx + wy * vy) / lenSq, 0.0f, 1.0f);
    const float projX = ax + t * vx;
    const float projY = ay + t * vy;
    return std::hypot(px - projX, py - projY);
}

float minDistanceToPolyline(float px, float py, const std::vector<StrokeSample>& pts) {
    float best = 1e9f;
    for (std::size_t i = 0; i < pts.size(); ++i) {
        best = std::min(best, std::hypot(px - pts[i].x, py - pts[i].y));
        if (i + 1 < pts.size()) {
            best = std::min(best, pointToSegmentDist(px, py, pts[i].x, pts[i].y, pts[i + 1].x, pts[i + 1].y));
        }
    }
    return best;
}

TEST(InputStageTest, SlowNoisySineReducesNoiseByAtLeastThreeX) {
    InputStage stage;
    InputProfile profile;
    const int n = 480; // 4 s à 120 Hz
    const double dtMs = 1000.0 / 120.0;
    const float speedX = 30.0f; // tracé lent : 30 px/s

    std::vector<float> inputNoise;
    std::vector<RawSample> raws;
    inputNoise.reserve(n);
    raws.reserve(n);

    // Générateur déterministe pseudo-aléatoire (LCG) produisant un bruit dans [-2, +2] px.
    uint32_t rng = 123456789u;
    auto nextNoise = [&rng]() -> float {
        rng = rng * 1664525u + 1013904223u;
        const float u = static_cast<float>(rng >> 8) / static_cast<float>(1u << 24);
        return (u * 2.0f - 1.0f) * 2.0f;
    };

    auto idealY = [](float x) -> float {
        return 100.0f + 12.0f * std::sin(x * 0.03f);
    };

    for (int i = 0; i < n; ++i) {
        const double tMs = i * dtMs;
        const float x = 10.0f + speedX * static_cast<float>(tMs * 0.001);
        const float noise = nextNoise();
        inputNoise.push_back(noise);
        raws.push_back(makeRaw(x, idealY(x) + noise, tMs));
    }

    stage.begin(raws[0], profile, kIdentityView, kSmT510DpPerPx);
    std::vector<StrokeSample> out;
    for (int i = 1; i < n; ++i) {
        stage.add(raws[i], out);
    }
    stage.end();

    // La zone morte de 1 dp retire les points des passages les plus lents.
    ASSERT_GT(out.size(), 60u);

    auto stddev = [](const std::vector<float>& v, std::size_t skip) {
        double mean = 0.0;
        const std::size_t count = v.size() - skip;
        for (std::size_t i = skip; i < v.size(); ++i) {
            mean += v[i];
        }
        mean /= static_cast<double>(count);
        double var = 0.0;
        for (std::size_t i = skip; i < v.size(); ++i) {
            const double d = v[i] - mean;
            var += d * d;
        }
        return std::sqrt(var / static_cast<double>(count));
    };

    std::vector<float> outErr;
    outErr.reserve(out.size());
    for (const auto& s : out) {
        outErr.push_back(s.y - idealY(s.x));
    }

    const double inStd = stddev(inputNoise, 20);
    const double outStd = stddev(outErr, 20);
    EXPECT_LT(outStd * 3.0, inStd) << "inStd=" << inStd << " outStd=" << outStd;
}

TEST(InputStageTest, FastStraightLineLagBounded) {
    // 1. Avec le profil du prototype (beta = 0.015), le retard asymptotique théorique est 1/(2*pi*0.015) ~ 10.6 px.
    {
        InputStage stage;
        InputProfile profile;
        const double dtMs = 1000.0 / 60.0;
        const float speed = 1500.0f; // px/s

        stage.begin(makeRaw(0.0f, 50.0f, 0.0), profile, kIdentityView, kSmT510DpPerPx);
        std::vector<StrokeSample> out;
        for (int i = 1; i <= 60; ++i) {
            const double tMs = i * dtMs;
            const float x = speed * static_cast<float>(tMs * 0.001);
            stage.add(makeRaw(x, 50.0f, tMs), out);
        }
        stage.end();

        ASSERT_FALSE(out.empty());
        const float lastRawX = speed * static_cast<float>(60 * dtMs * 0.001);
        const float lag = lastRawX - out.back().x;
        EXPECT_GE(lag, 0.0f);
        EXPECT_LT(lag, 11.0f);
    }

    // 2. Avec un profil réactif (beta = 0.06, stylet rapide), le retard reste sous 3 px d'écran.
    {
        InputStage stage;
        InputProfile profile;
        profile.minCutoffHz = 3.0f;
        profile.beta = 0.06f;
        const double dtMs = 1000.0 / 60.0;
        const float speed = 1500.0f; // px/s

        stage.begin(makeRaw(0.0f, 50.0f, 0.0), profile, kIdentityView, kSmT510DpPerPx);
        std::vector<StrokeSample> out;
        for (int i = 1; i <= 60; ++i) {
            const double tMs = i * dtMs;
            const float x = speed * static_cast<float>(tMs * 0.001);
            stage.add(makeRaw(x, 50.0f, tMs), out);
        }
        stage.end();

        ASSERT_FALSE(out.empty());
        const float lastRawX = speed * static_cast<float>(60 * dtMs * 0.001);
        const float lag = lastRawX - out.back().x;
        EXPECT_GE(lag, 0.0f);
        EXPECT_LT(lag, 3.0f);
    }
}

TEST(InputStageTest, RightAngleAtMediumSpeedPreservesVertex) {
    InputStage stage;
    InputProfile profile;
    const double dtMs = 1000.0 / 60.0;
    const float stepPx = 6.0f; // 360 px/s (vitesse moyenne)
    const float vertexX = 120.0f;
    const float vertexY = 20.0f;

    std::vector<RawSample> raws;
    double tMs = 0.0;
    for (int i = 0; i <= 20; ++i) {
        raws.push_back(makeRaw(static_cast<float>(i) * stepPx, vertexY, tMs));
        tMs += dtMs;
    }
    for (int j = 1; j <= 20; ++j) {
        raws.push_back(makeRaw(vertexX, vertexY + static_cast<float>(j) * stepPx, tMs));
        tMs += dtMs;
    }

    stage.begin(raws[0], profile, kIdentityView, kSmT510DpPerPx);
    std::vector<StrokeSample> out;
    for (std::size_t i = 1; i < raws.size(); ++i) {
        stage.add(raws[i], out);
    }
    stage.end();

    const float distToVertex = minDistanceToPolyline(vertexX, vertexY, out);
    EXPECT_LT(distToVertex, 2.0f);
}

TEST(InputStageTest, MicroStopResetsFilterToRawPoint) {
    InputStage stage;
    InputProfile profile;
    const double dtMs = 16.0;

    stage.begin(makeRaw(0.0f, 0.0f, 0.0), profile, kIdentityView, kSmT510DpPerPx);
    std::vector<StrokeSample> out;
    for (int i = 1; i <= 15; ++i) {
        stage.add(makeRaw(i * 10.0f, 0.0f, i * dtMs), out);
    }
    // Micro-arrêt pendant 200 ms avec léger déplacement de 2 px (10 px/s < 15 px/s),
    // juste au-delà de la zone morte de 1 dp (1,5 px).
    const double pauseTime = 15 * dtMs + 200.0;
    const std::size_t before = out.size();
    stage.add(makeRaw(152.0f, 0.0f, pauseTime), out);
    stage.end();

    ASSERT_GT(out.size(), before);
    EXPECT_NEAR(out.back().x, 152.0f, 1e-4f);
    EXPECT_NEAR(out.back().y, 0.0f, 1e-4f);
}

TEST(InputStageTest, SimulatedPressureIdenticalAtZoom1AndZoomHalf) {
    InputProfile profile;
    std::vector<RawSample> gesture;
    for (int i = 0; i < 40; ++i) {
        const double tMs = i * 16.0;
        const float sx = 20.0f + i * 5.0f + 0.3f * i * i * 0.1f;
        const float sy = 40.0f + 8.0f * std::sin(i * 0.25f);
        gesture.push_back(makeRaw(sx, sy, tMs, -1.0f));
    }

    auto runWithView = [&](const float view[9]) {
        InputStage stage;
        stage.begin(gesture[0], profile, view, kSmT510DpPerPx);
        std::vector<StrokeSample> out;
        for (std::size_t i = 1; i < gesture.size(); ++i) {
            stage.add(gesture[i], out);
        }
        stage.end();
        return out;
    };

    const auto outZoom1 = runWithView(kIdentityView);
    const auto outZoomHalf = runWithView(kZoomHalfView);

    ASSERT_EQ(outZoom1.size(), outZoomHalf.size());
    ASSERT_FALSE(outZoom1.empty());
    for (std::size_t i = 0; i < outZoom1.size(); ++i) {
        EXPECT_FLOAT_EQ(outZoom1[i].pressure, outZoomHalf[i].pressure) << "index=" << i;
        EXPECT_FLOAT_EQ(outZoomHalf[i].x, outZoom1[i].x * 2.0f) << "index=" << i;
        EXPECT_FLOAT_EQ(outZoomHalf[i].y, outZoom1[i].y * 2.0f) << "index=" << i;
    }
}

TEST(InputStageTest, DeterminismBitForBit) {
    InputProfile profile;
    std::vector<RawSample> gesture;
    for (int i = 0; i < 50; ++i) {
        gesture.push_back(makeRaw(
            10.0f + i * 4.5f,
            30.0f + 15.0f * std::cos(i * 0.2f),
            100.0 + i * 14.0,
            -1.0f,
            12.0f + static_cast<float>(i % 7),
            0.1f,
            0.5f));
    }

    auto run = [&]() {
        InputStage stage;
        stage.begin(gesture[0], profile, kZoomHalfView, 2.0f);
        std::vector<StrokeSample> out;
        for (std::size_t i = 1; i < gesture.size(); ++i) {
            stage.add(gesture[i], out);
        }
        stage.end();
        return out;
    };

    const auto a = run();
    const auto b = run();
    ASSERT_EQ(a.size(), b.size());
    ASSERT_FALSE(a.empty());
    EXPECT_EQ(std::memcmp(a.data(), b.data(), a.size() * sizeof(StrokeSample)), 0);
}

TEST(InputStageTest, StylusPressureClampedAndGammaCurved) {
    InputStage stage;
    InputProfile profile;
    profile.stylusPressureGamma = 2.0f;

    stage.begin(makeRaw(0.0f, 0.0f, 0.0, 0.01f, -1.0f, 0.25f, 1.1f), profile, kIdentityView, kSmT510DpPerPx);
    std::vector<StrokeSample> out;
    stage.add(makeRaw(10.0f, 0.0f, 16.0, 0.5f, -1.0f, 0.3f, 1.2f), out);
    stage.add(makeRaw(20.0f, 0.0f, 32.0, 1.4f, -1.0f, 0.4f, 1.3f), out);
    stage.end();

    ASSERT_EQ(out.size(), 3u);
    EXPECT_FLOAT_EQ(out[0].pressure, 0.08f); // borné en bas à 0,08
    EXPECT_FLOAT_EQ(out[1].pressure, 0.25f); // 0,5^2
    EXPECT_FLOAT_EQ(out[2].pressure, 1.0f);  // borné en haut à 1,0
    EXPECT_FLOAT_EQ(out[0].tilt, 0.25f);
    EXPECT_FLOAT_EQ(out[1].orientation, 1.2f);
}

TEST(InputStageTest, DropsSubThresholdCanvasPoints) {
    InputStage stage;
    InputProfile profile;
    stage.begin(makeRaw(10.0f, 10.0f, 0.0), profile, kIdentityView, kSmT510DpPerPx);
    std::vector<StrokeSample> out;
    // Déplacement de 0,2 px (< 0,6 px) : ignoré. Le point de départ n'est émis qu'avec le premier vrai point.
    stage.add(makeRaw(10.2f, 10.0f, 16.0), out);
    EXPECT_EQ(out.size(), 0u);
    // Déplacement net au-delà de la zone morte (1 dp = 1,5 px, après retard du filtre) : émis.
    stage.add(makeRaw(30.0f, 10.0f, 32.0), out);
    EXPECT_EQ(out.size(), 2u);
    stage.end();
}

TEST(InputStageTest, TouchMajorContributesWhenWeighted) {
    InputStage stage;
    InputProfile profile;
    profile.touchMajorWeight = 1.0f;
    profile.simPressureRisePerDp = 1000.0f;  // ce test vérifie touchMajor seul, sans limite de montée

    // Établit une plage observée [10, 30] puis teste les deux bornes à vitesse identique.
    stage.begin(makeRaw(0.0f, 0.0f, 0.0, -1.0f, 10.0f), profile, kIdentityView, kSmT510DpPerPx);
    std::vector<StrokeSample> out;
    stage.add(makeRaw(20.0f, 0.0f, 16.0, -1.0f, 30.0f), out);
    stage.add(makeRaw(40.0f, 0.0f, 32.0, -1.0f, 10.0f), out);
    stage.end();

    ASSERT_EQ(out.size(), 3u);
    EXPECT_FLOAT_EQ(out[1].pressure, 1.0f);
    EXPECT_FLOAT_EQ(out[2].pressure, 0.05f); // borné par simMinPressure = 0.05
}

TEST(InputStageTest, TouchMajorRangePersistsAcrossStrokes) {
    InputStage stage;
    InputProfile profile;
    profile.touchMajorWeight = 1.0f;
    // Ce test porte sur la surface de contact, pas sur la limite de pression au départ.
    profile.simStartPressureMax = 1.0f;
    profile.simPressureRisePerDp = 1.0f;

    // Trait 1 : établit la plage [10, 30] sur la session.
    stage.begin(makeRaw(0.0f, 0.0f, 0.0, -1.0f, 10.0f), profile, kIdentityView, kSmT510DpPerPx);
    std::vector<StrokeSample> out1;
    stage.add(makeRaw(20.0f, 0.0f, 16.0, -1.0f, 30.0f), out1);
    stage.end();

    // Trait 2 : touchMajor = 20 -> milieu de [10, 30] -> pression 0,5 dès le premier point.
    stage.begin(makeRaw(50.0f, 50.0f, 100.0, -1.0f, 20.0f), profile, kIdentityView, kSmT510DpPerPx);
    std::vector<StrokeSample> out2;
    stage.add(makeRaw(70.0f, 50.0f, 116.0, -1.0f, 20.0f), out2);
    stage.end();

    ASSERT_EQ(out2.size(), 2u);
    EXPECT_NEAR(out2[0].pressure, 0.5f, 1e-4f);
    EXPECT_NEAR(out2[1].pressure, 0.5f, 1e-4f);
}

TEST(InputStageTest, BeginFollowedBySameSampleDoesNotDuplicate) {
    InputStage stage;
    InputProfile profile;
    const RawSample s0 = makeRaw(10.0f, 20.0f, 0.0);
    stage.begin(s0, profile, kIdentityView, kSmT510DpPerPx);
    std::vector<StrokeSample> out;
    stage.add(s0, out);
    stage.add(makeRaw(25.0f, 20.0f, 16.0), out);
    stage.end();

    ASSERT_EQ(out.size(), 2u);
    EXPECT_FLOAT_EQ(out[0].x, 10.0f);
    EXPECT_FLOAT_EQ(out[0].y, 20.0f);
    EXPECT_FLOAT_EQ(out[0].t, 0.0f);
}


// Doigt immobile qui tremble (±0,7 px à 120 Hz pendant 1 s) : aucun échantillon ne doit
// sortir, sinon le trait repasse sur place et dépose un gros point.
TEST(InputStageTest, StillFingerWithTremorEmitsNothing) {
    InputStage stage;
    InputProfile profile;
    stage.begin(makeRaw(100.0f, 100.0f, 0.0), profile, kIdentityView, kSmT510DpPerPx);
    std::vector<StrokeSample> out;
    std::uint32_t rng = 12345u;
    auto jitter = [&rng]() {
        rng = rng * 1664525u + 1013904223u;
        return (static_cast<float>(rng >> 8) / 16777216.0f) * 1.4f - 0.7f;
    };
    for (int i = 1; i <= 120; ++i) {
        stage.add(makeRaw(100.0f + jitter(), 100.0f + jitter(), i * (1000.0 / 120.0)), out);
    }
    EXPECT_EQ(out.size(), 0u);  // rien pendant l'appui immobile
    stage.flushPending(out);
    stage.end();
    EXPECT_EQ(out.size(), 1u);  // seulement le point de départ, émis en fin de trait
}

// Trait à vitesse moyenne, puis on reste appuyé 600 ms (avec tremblement), puis on repart
// doucement : la pression ne doit pas avoir gonflé pendant l'arrêt.
TEST(InputStageTest, HoldDoesNotInflateSimulatedPressure) {
    InputStage stage;
    InputProfile profile;
    stage.begin(makeRaw(0.0f, 0.0f, 0.0), profile, kIdentityView, kSmT510DpPerPx);
    std::vector<StrokeSample> out;
    double t = 0.0;
    const double dt = 1000.0 / 120.0;
    float x = 0.0f;
    for (int i = 0; i < 40; ++i) {          // ~1,2 px/ms pendant 333 ms
        t += dt;
        x += 10.0f;
        stage.add(makeRaw(x, 0.0f, t), out);
    }
    ASSERT_GT(out.size(), 2u);
    const float pBeforeHold = out.back().pressure;
    const std::size_t nBeforeHold = out.size();

    std::uint32_t rng = 777u;
    auto jitter = [&rng]() {
        rng = rng * 1664525u + 1013904223u;
        return (static_cast<float>(rng >> 8) / 16777216.0f) * 1.2f - 0.6f;
    };
    // 600 ms immobile. Les ~300 premières ms, le trait filtré rattrape le doigt (mouvement réel) ;
    // ensuite plus rien ne doit sortir malgré le tremblement.
    std::size_t nAfterCatchUp = 0;
    for (int i = 0; i < 72; ++i) {
        t += dt;
        stage.add(makeRaw(x + jitter(), jitter(), t), out);
        if (i == 35) {
            nAfterCatchUp = out.size();
        }
    }
    EXPECT_EQ(out.size(), nAfterCatchUp);

    for (int i = 0; i < 6; ++i) {           // reprise lente : 2 px par échantillon
        t += dt;
        x += 2.0f;
        stage.add(makeRaw(x, 0.0f, t), out);
    }
    stage.end();
    ASSERT_GT(out.size(), nBeforeHold);
    // La pression ne peut monter que de 0,02 par dp parcouru depuis le dernier point d'avant l'arrêt.
    float travelledPx = 0.0f;
    for (std::size_t i = nBeforeHold; i < out.size(); ++i) {
        travelledPx += std::hypot(out[i].x - out[i - 1].x, out[i].y - out[i - 1].y);
        const float allowed = pBeforeHold + profile.simPressureRisePerDp * (travelledPx / kSmT510DpPerPx);
        EXPECT_LE(out[i].pressure, allowed + 1e-3f);
    }
}

TEST(InputStageTest, StringPullTremorWithinRopeDoesNotMoveStroke) {
    InputStage stage;
    InputProfile profile;
    profile.stringPullDp = 10.0f;

    const float originX = 100.0f;
    const float originY = 120.0f;
    stage.begin(makeRaw(originX, originY, 0.0), profile, kIdentityView, kSmT510DpPerPx);

    std::vector<StrokeSample> out;
    std::uint32_t rng = 424242u;
    auto jitter3Dp = [&rng]() {
        rng = rng * 1664525u + 1013904223u;
        const float u = static_cast<float>(rng >> 8) / 16777216.0f;
        return (u * 2.0f - 1.0f) * 3.0f * kSmT510DpPerPx; // ±3 dp
    };

    for (int i = 1; i <= 120; ++i) {
        stage.add(makeRaw(originX + jitter3Dp(), originY + jitter3Dp(), i * (1000.0 / 120.0)), out);
    }
    stage.flushPending(out);
    stage.end();

    ASSERT_EQ(out.size(), 1u); // seul le point initial émis
    EXPECT_FLOAT_EQ(out[0].x, originX);
    EXPECT_FLOAT_EQ(out[0].y, originY);
}

TEST(InputStageTest, StringPullStraightLineStopsRopeLengthBehindFingerAndNoCatchUpOnEnd) {
    InputStage stage;
    InputProfile profile;
    profile.stringPullDp = 10.0f;

    const float startX = 20.0f;
    const float startY = 50.0f;
    const float fingerTargetX = startX + 50.0f * kSmT510DpPerPx; // +50 dp
    stage.begin(makeRaw(startX, startY, 0.0, 0.6f), profile, kIdentityView, kSmT510DpPerPx);

    std::vector<StrokeSample> out;
    double t = 0.0;
    const double dt = 1000.0 / 120.0;
    const int moveSteps = 25; // pas de 2 dp (> zone morte de 1 dp)
    for (int i = 1; i <= moveSteps; ++i) {
        t += dt;
        const float x = startX + (50.0f * static_cast<float>(i) / moveSteps) * kSmT510DpPerPx;
        const float p = 0.2f + 0.7f * (static_cast<float>(i) / moveSteps);
        stage.add(makeRaw(x, startY, t, p), out);
    }
    // Arrêt de 250 ms au bout pour laisser le filtre 1€ se caler sur le doigt (le recalage immédiat sur le point
    // brut a été retiré : il laissait passer le tremblement).
    for (int i = 0; i < 30; ++i) {
        t += dt;
        stage.add(makeRaw(fingerTargetX, startY, t, 0.9f), out);
    }
    const std::size_t countBeforeEnd = out.size();
    stage.end();

    // Aucun rattrapage automatique au lever.
    EXPECT_EQ(out.size(), countBeforeEnd);
    ASSERT_GT(out.size(), 5u);

    const float expectedEndX = fingerTargetX - 10.0f * kSmT510DpPerPx;
    EXPECT_NEAR(out.back().x, expectedEndX, 1.0f * kSmT510DpPerPx);
    EXPECT_NEAR(out.back().y, startY, 0.5f);
    // La pression suit le doigt.
    EXPECT_NEAR(out.back().pressure, 0.9f, 1e-4f);
}

TEST(InputStageTest, StringPullAppliesDeadZoneAndPressureRiseLimitAfterRope) {
    InputStage stage;
    InputProfile profile;
    profile.stringPullDp = 10.0f;

    stage.begin(makeRaw(0.0f, 0.0f, 0.0, -1.0f), profile, kIdentityView, kSmT510DpPerPx);
    std::vector<StrokeSample> out;
    double t = 0.0;
    const double dt = 1000.0 / 120.0;
    float x = 0.0f;
    for (int i = 0; i < 40; ++i) {
        t += dt;
        x += 6.0f;
        stage.add(makeRaw(x, 0.0f, t, -1.0f), out);
    }
    ASSERT_GT(out.size(), 2u);
    const float p0 = out[0].pressure;
    float travelledPx = 0.0f;
    for (std::size_t i = 1; i < out.size(); ++i) {
        travelledPx += std::hypot(out[i].x - out[i - 1].x, out[i].y - out[i - 1].y);
        const float allowed = p0 + profile.simPressureRisePerDp * (travelledPx / kSmT510DpPerPx);
        EXPECT_LE(out[i].pressure, allowed + 1e-3f);
    }
    stage.end();
}

TEST(InputStageTest, HoldDurationGrowsDuringTremorAndResetsOnEmit) {
    InputStage stage;
    InputProfile profile;
    EXPECT_DOUBLE_EQ(stage.holdDurationMs(), 0.0);

    stage.begin(makeRaw(50.0f, 50.0f, 100.0), profile, kIdentityView, kSmT510DpPerPx);
    EXPECT_DOUBLE_EQ(stage.holdDurationMs(), 0.0);

    std::vector<StrokeSample> out;
    // Tremblement de ±0,5 px (< zone morte de 1 dp = 1,5 px) pendant 500 ms.
    std::uint32_t rng = 999u;
    auto tinyJitter = [&rng]() {
        rng = rng * 1664525u + 1013904223u;
        return (static_cast<float>(rng >> 8) / 16777216.0f - 0.5f) * 1.0f;
    };
    double prevHold = 0.0;
    for (int i = 1; i <= 50; ++i) {
        const double tMs = 100.0 + i * 10.0;
        stage.add(makeRaw(50.0f + tinyJitter(), 50.0f + tinyJitter(), tMs), out);
        EXPECT_GE(stage.holdDurationMs(), prevHold);
        prevHold = stage.holdDurationMs();
    }
    EXPECT_EQ(out.size(), 0u);  // le point de départ attend le premier vrai mouvement
    EXPECT_NEAR(stage.holdDurationMs(), 500.0, 1e-6);

    // Un déplacement net émet un point et remet holdDurationMs à ~0.
    const std::size_t beforeEmit = out.size();
    stage.add(makeRaw(80.0f, 50.0f, 610.0), out);
    ASSERT_GT(out.size(), beforeEmit);
    EXPECT_NEAR(stage.holdDurationMs(), 0.0, 1e-6);

    stage.end();
    EXPECT_DOUBLE_EQ(stage.holdDurationMs(), 0.0);
}

// Le début du trait suit la vitesse réelle du geste : rapide → fin, lent → plus épais
// (avant, la vitesse lissée partait d'une valeur lente fixe et tout début de trait était épais).
TEST(InputStageTest, FirstPointPressureFollowsGestureSpeed) {
    auto firstPressure = [](float stepPx) {
        InputStage stage;
        InputProfile profile;
        stage.begin(makeRaw(100.0f, 100.0f, 0.0), profile, kIdentityView, kSmT510DpPerPx);
        std::vector<StrokeSample> out;
        for (int i = 1; i <= 10; ++i) {
            stage.add(makeRaw(100.0f + stepPx * i, 100.0f, i * 8.0), out);
        }
        stage.end();
        EXPECT_FALSE(out.empty());
        return out.empty() ? -1.0f : out[0].pressure;
    };
    const float fast = firstPressure(20.0f);  // 2,5 px/ms
    const float slow = firstPressure(2.0f);   // 0,25 px/ms
    EXPECT_LT(fast, 0.45f);
    EXPECT_GT(slow, fast + 0.25f);
}

// Démarrage du trait : un doigt qui part du repos à 0,5 px/ms (120 Hz). Avant correction, la dérivée du 1€ Filter
// partait de zéro (lissée à 1 Hz) : le trait rampait ~300 ms derrière le doigt avant de rattraper.
TEST(InputStageTest, StrokeStartLagIsSmall) {
    InputStage stage;
    InputProfile profile;
    stage.begin(makeRaw(100.0f, 100.0f, 0.0), profile, kIdentityView, kSmT510DpPerPx);
    std::vector<StrokeSample> out;
    const double dt = 1000.0 / 120.0;
    float lagAt50 = -1.0f, lagAt100 = -1.0f;
    for (int i = 1; i <= 12; ++i) {
        const float x = 100.0f + 0.5f * static_cast<float>(i * dt);
        stage.add(makeRaw(x, 100.0f, i * dt), out);
        const float lag = out.empty() ? (x - 100.0f) : (x - out.back().x);
        if (i == 6) lagAt50 = lag;
        if (i == 12) lagAt100 = lag;
    }
    std::printf("retard au demarrage : %.1f px a 50 ms, %.1f px a 100 ms\n", lagAt50, lagAt100);
    EXPECT_LT(lagAt50, 10.0f);
    EXPECT_LT(lagAt100, 12.0f);
}

} // namespace
} // namespace esquisse
