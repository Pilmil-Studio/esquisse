#include "input/InputStage.hpp"
#include "brush/StrokeBuilder.hpp"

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

// Trait lent au stylet (retour d'essai : « le trait lent avec stylet a un retard qu'il n'y a pas en trait rapide »).
// Au doigt, la coupure basse du 1€ (~1 Hz) laisse ~130 ms de traîne au ralenti ; au stylet, elle doit rester courte.
TEST(InputStageTest, SlowStylusLineLagIsSmallerThanFinger) {
    auto lagFor = [](float pressure, const InputProfile& profile) {
        InputStage stage;
        const double dtMs = 1000.0 / 120.0;
        const float speed = 60.0f; // px/s : trait lent et appliqué
        stage.begin(makeRaw(0.0f, 50.0f, 0.0, pressure), profile, kIdentityView, kSmT510DpPerPx);
        std::vector<StrokeSample> out;
        for (int i = 1; i <= 240; ++i) {
            const double tMs = i * dtMs;
            stage.add(makeRaw(speed * static_cast<float>(tMs * 0.001), 50.0f, tMs, pressure), out);
        }
        stage.end();
        const float lastRawX = speed * static_cast<float>(240 * dtMs * 0.001);
        return out.empty() ? 1e9f : lastRawX - out.back().x;
    };
    const InputProfile byDefault = InputProfile::fromStabilization(0.25f);
    const float finger = lagFor(-1.0f, byDefault);
    const float stylus = lagFor(0.5f, byDefault);
    EXPECT_LT(stylus, finger * 0.5f);
    // 60 px/s : moins de 2,5 px de traîne, soit moins de ~40 ms.
    EXPECT_LT(stylus, 2.5f);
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

// C.1 : Après un trait puis 120 ms d'immobilité avec tremblement (4–12 Hz, 0,5–2 px), le trait rattrape
// la moyenne du doigt (retard résiduel <= 1 px) et aucun point de bruit n'est émis ensuite.
TEST(InputStageTest, HoldCatchUpReachesFingerAverageWithinOnePxAndEmitsNoNoiseAfter) {
    for (float stab : {0.0f, 0.5f}) {
        InputStage stage;
        const InputProfile profile = InputProfile::fromStabilization(stab);
        stage.begin(makeRaw(50.0f, 100.0f, 0.0), profile, kIdentityView, kSmT510DpPerPx);

        std::vector<StrokeSample> out;
        double t = 0.0;
        const double dt = 1000.0 / 120.0;
        float x = 50.0f;
        for (int i = 1; i <= 36; ++i) { // ~0,6 px/ms sur 300 ms
            t += dt;
            x += 5.0f;
            stage.add(makeRaw(x, 100.0f, t), out);
        }
        ASSERT_GT(out.size(), 5u);
        const float holdX = x;
        const float holdY = 100.0f;

        // Immobilité de 350 ms avec tremblement 4-12 Hz (±1,2 px).
        std::size_t countAt120ms = 0;
        for (int i = 1; i <= 42; ++i) {
            t += dt;
            const double sec = t * 0.001;
            const float jx = 0.6f * std::sin(2.0 * 3.14159265 * 5.2 * sec) +
                             0.5f * std::cos(2.0 * 3.14159265 * 9.7 * sec);
            const float jy = 0.7f * std::cos(2.0 * 3.14159265 * 6.4 * sec) +
                             0.5f * std::sin(2.0 * 3.14159265 * 11.1 * sec);
            stage.add(makeRaw(holdX + jx, holdY + jy, t), out);
            if (i == 15) { // 15 * 8.33 = 125 ms
                countAt120ms = out.size();
                const float err120 = std::hypot(out.back().x - holdX, out.back().y - holdY);
                EXPECT_LE(err120, 1.0f) << "stab=" << stab;
            }
        }
        // Aucun point de bruit émis entre 125 ms et 350 ms.
        EXPECT_EQ(out.size(), countAt120ms) << "stab=" << stab;
        EXPECT_GE(stage.holdDurationMs(), 300.0);
        stage.end();
    }
}

// B.2 : Au lever sans corde tirée, le trait rejoint le doigt ; avec corde tirée (100 %), il ne saute pas.
TEST(InputStageTest, LiftJoinsFingerUnlessStringPullActive) {
    const double dt = 1000.0 / 120.0;
    {
        InputStage stage;
        stage.begin(makeRaw(20.0f, 80.0f, 0.0), InputProfile::fromStabilization(0.5f),
                    kIdentityView, kSmT510DpPerPx);
        std::vector<StrokeSample> out;
        for (int i = 1; i <= 24; ++i) {
            stage.add(makeRaw(20.0f + i * 5.0f, 80.0f, i * dt), out);
        }
        stage.flushPending(out);
        stage.end();
        ASSERT_FALSE(out.empty());
        EXPECT_NEAR(out.back().x, 140.0f, 0.5f);
        EXPECT_NEAR(out.back().y, 80.0f, 0.5f);
    }
    {
        InputStage stage;
        const InputProfile prof = InputProfile::fromStabilization(1.0f); // stringPullDp = 20 dp = 30 px
        stage.begin(makeRaw(20.0f, 80.0f, 0.0), prof, kIdentityView, kSmT510DpPerPx);
        std::vector<StrokeSample> out;
        for (int i = 1; i <= 30; ++i) {
            stage.add(makeRaw(20.0f + i * 5.0f, 80.0f, i * dt), out);
        }
        const std::size_t beforeFlush = out.size();
        stage.flushPending(out);
        stage.end();
        EXPECT_EQ(out.size(), beforeFlush);
        EXPECT_LT(out.back().x, 170.0f - 25.0f);
    }
}

// B.1–B.3 : Mesures de lissage (0, 25, 50, 100 %), retard à 0,5 et 1,5 px/ms, et préservation d'angles Z / carré.
TEST(InputStageTest, StabilizationBenchmarkAndCornerPreservation) {
    const double dt = 1000.0 / 120.0;
    constexpr float kTwoPi = 6.28318530717958647692f;

    auto runNoisyLine = [&](float stab, float speedPxMs, float& outRms, float& outLag) {
        InputStage stage;
        const InputProfile prof = InputProfile::fromStabilization(stab);
        stage.begin(makeRaw(50.0f, 200.0f, 0.0), prof, kIdentityView, kSmT510DpPerPx);
        std::vector<StrokeSample> out;
        std::uint32_t rng = 13579u;
        auto noise = [&rng]() {
            rng = rng * 1664525u + 1013904223u;
            return (static_cast<float>(rng >> 8) / 16777216.0f - 0.5f) * 1.0f; // ±0.5 px capteur
        };
        float lastX = 50.0f;
        for (int i = 1; i <= 120; ++i) {
            const double tMs = i * dt;
            const float sec = static_cast<float>(tMs * 0.001);
            const float x = 50.0f + speedPxMs * static_cast<float>(tMs);
            const float tremY = 0.55f * std::sin(kTwoPi * 4.7f * sec) +
                                0.50f * std::sin(kTwoPi * 8.1f * sec + 1.1f) +
                                0.45f * std::sin(kTwoPi * 11.4f * sec + 2.3f) +
                                noise();
            const float tremX = 0.30f * std::cos(kTwoPi * 6.3f * sec) + noise() * 0.5f;
            lastX = x + tremX;
            stage.add(makeRaw(lastX, 200.0f + tremY, tMs), out);
        }
        stage.end();
        ASSERT_GT(out.size(), 25u);
        double sq = 0.0;
        std::size_t count = 0;
        for (std::size_t i = out.size() / 4u; i < out.size(); ++i) {
            const double dy = static_cast<double>(out[i].y) - 200.0;
            sq += dy * dy;
            ++count;
        }
        outRms = static_cast<float>(std::sqrt(sq / static_cast<double>(count)));
        outLag = lastX - out.back().x;
    };

    auto measureZCornerError = [&](float stab) {
        InputStage stage;
        const InputProfile prof = InputProfile::fromStabilization(stab);
        const struct { float x, y; } pts[] = {
            {40.0f, 40.0f}, {240.0f, 40.0f}, {40.0f, 240.0f}, {240.0f, 240.0f}
        };
        std::vector<RawSample> raws;
        double t = 0.0;
        const float speed = 0.8f; // tracé rapide
        for (int s = 0; s < 3; ++s) {
            const float dx = pts[s + 1].x - pts[s].x;
            const float dy = pts[s + 1].y - pts[s].y;
            const float len = std::hypot(dx, dy);
            const int steps = std::max(2, static_cast<int>(len / (speed * static_cast<float>(dt))));
            const int i0 = (s == 0) ? 0 : 1;
            for (int i = i0; i <= steps; ++i) {
                const float u = static_cast<float>(i) / static_cast<float>(steps);
                raws.push_back(makeRaw(pts[s].x + dx * u, pts[s].y + dy * u, t));
                t += dt;
            }
        }
        stage.begin(raws.front(), prof, kIdentityView, kSmT510DpPerPx);
        std::vector<StrokeSample> out;
        for (std::size_t i = 1; i < raws.size(); ++i) {
            stage.add(raws[i], out);
        }
        stage.flushPending(out);
        stage.end();
        const float d1 = minDistanceToPolyline(240.0f, 40.0f, out);
        const float d2 = minDistanceToPolyline(40.0f, 240.0f, out);
        return std::max(d1, d2);
    };

    float rmsPrev = 1e9f;
    for (float stab : {0.0f, 0.25f, 0.50f, 1.00f}) {
        float rms02 = 0.0f, lag02 = 0.0f;
        float rms05 = 0.0f, lag05 = 0.0f;
        float rms15 = 0.0f, lag15 = 0.0f;
        runNoisyLine(stab, 0.2f, rms02, lag02);
        runNoisyLine(stab, 0.5f, rms05, lag05);
        runNoisyLine(stab, 1.5f, rms15, lag15);
        const float cornerErr = measureZCornerError(stab);
        std::printf("stab=%3.0f%% | rms@0.2=%.3f rms@0.5=%.3f rms@1.5=%.3f | lag@0.5=%.1fpx lag@1.5=%.1fpx | z_err=%.2fpx\n",
                    stab * 100.0f, rms02, rms05, rms15, lag05, lag15, cornerErr);
        EXPECT_LE(rms05, rmsPrev + 1e-4f);
        rmsPrev = rms05;
        if (stab <= 0.50f + 1e-4f) {
            EXPECT_LE(lag05, 15.0f);
            EXPECT_LE(cornerErr, 3.0f);
        }
        if (stab == 0.0f) {
            EXPECT_LE(lag05, 9.5f);
        }
    }
}

TEST(InputStageTest, FingerSlowEllipseContinuousCoverageAndStableRadius) {
    const double dt = 1000.0 / 120.0;
    constexpr float kTwoPi = 6.28318530717958647692f;
    const float cx = 400.0f;
    const float cy = 400.0f;
    const float rx = 180.0f;
    const float ry = 60.0f;

    std::vector<RawSample> raws;
    double t = 0.0;
    float theta = 0.0f;
    while (theta < kTwoPi) {
        const float sTheta = std::sin(theta);
        const float speedPxMs = 0.05f + 0.75f * (sTheta * sTheta);

        const float ex = cx + rx * std::cos(theta);
        const float ey = cy + ry * std::sin(theta);

        const float sec = static_cast<float>(t * 0.001);
        const float tremX = 0.55f * std::sin(kTwoPi * 5.2f * sec) + 0.45f * std::cos(kTwoPi * 9.7f * sec);
        const float tremY = 0.50f * std::cos(kTwoPi * 6.8f * sec) + 0.50f * std::sin(kTwoPi * 11.3f * sec);

        raws.push_back(makeRaw(ex + tremX, ey + tremY, t, -1.0f, 9.0f));

        const float ds = speedPxMs * static_cast<float>(dt);
        const float drDtheta = std::hypot(rx * std::sin(theta), ry * std::cos(theta));
        const float dTheta = (drDtheta > 1e-4f) ? (ds / drDtheta) : 0.01f;
        theta += dTheta;
        t += dt;
    }

    for (BrushPreset preset : {BrushPreset::Pencil, BrushPreset::Pen}) {
        const BrushParams bp = presetParams(preset);
        for (float stab : {0.0f, 0.5f}) {
            InputStage stage;
            const InputProfile prof = InputProfile::fromStabilization(stab);
            stage.begin(raws.front(), prof, kIdentityView, kSmT510DpPerPx);
            std::vector<StrokeSample> out;
            for (std::size_t i = 1; i < raws.size(); ++i) {
                stage.add(raws[i], out);
            }
            stage.flushPending(out);
            stage.end();

            ASSERT_GT(out.size(), 20u);

            std::vector<BrushSample> bs;
            bs.reserve(out.size());
            for (const auto& s : out) {
                bs.push_back(BrushSample{s.x, s.y, s.t, s.pressure, s.tilt, s.orientation});
            }

            const std::vector<Dab> dabs = buildStroke(bp, 12345u, bs.data(), static_cast<int>(bs.size()));
            ASSERT_GT(dabs.size(), 30u);

            for (std::size_t i = 0; i + 1 < dabs.size(); ++i) {
                const float dist = std::hypot(dabs[i + 1].x - dabs[i].x, dabs[i + 1].y - dabs[i].y);
                const float avgR = 0.5f * (dabs[i].radius + dabs[i + 1].radius);
                // Écart max entre tampons : tolérance élargie avec la pression de corps 1,0 -> 0,15 (mesuré : 1,62 px).
                const float maxAllowedDist = std::max(1.7f, avgR * bp.spacingRatio * 1.35f);
                EXPECT_LE(dist, maxAllowedDist) << "Trou détecté entre tampons " << i << " et " << (i + 1)
                                                << " pour preset " << static_cast<int>(preset) << " stab " << stab;
            }

            const std::size_t iStart = dabs.size() / 10u;
            const std::size_t iEnd = dabs.size() - dabs.size() / 10u;
            ASSERT_LT(iStart, iEnd);

            std::vector<float> radii;
            radii.reserve(iEnd - iStart);
            for (std::size_t i = iStart; i < iEnd; ++i) {
                radii.push_back(dabs[i].radius);
            }
            std::vector<float> sortedRadii = radii;
            std::sort(sortedRadii.begin(), sortedRadii.end());
            const float medianR = sortedRadii[sortedRadii.size() / 2u];
            ASSERT_GT(medianR, 0.1f);

            for (std::size_t i = 0; i < radii.size(); ++i) {
                EXPECT_GE(radii[i], 0.70f * medianR)
                    << "Rayon trop fin à l'indice " << (iStart + i) << " (rayon=" << radii[i]
                    << ", médian=" << medianR << ") pour preset " << static_cast<int>(preset) << " stab " << stab;
                // 1,70 : à vitesse lente la pression de corps monte à 1,0 et le trait s'épaissit (mesuré : jusqu'à 1,61
                // sur Pen) ; la limite détecte encore un vrai tas.
                EXPECT_LE(radii[i], 1.70f * medianR)
                    << "Rayon trop épais à l'indice " << (iStart + i) << " (rayon=" << radii[i]
                    << ", médian=" << medianR << ") pour preset " << static_cast<int>(preset) << " stab " << stab;
            }
        }
    }
}

TEST(InputStageTest, PreviewDoesNotMutateRealStrokeEmission) {
    const InputProfile profile = InputProfile::fromStabilization(0.6f);
    std::vector<RawSample> path;
    for (int i = 0; i <= 30; ++i) {
        const float x = 20.0f + static_cast<float>(i) * 7.5f;
        const float y = 40.0f + std::sin(static_cast<float>(i) * 0.25f) * 18.0f;
        path.push_back(makeRaw(x, y, static_cast<double>(i) * 8.0));
    }

    InputStage ref;
    ref.begin(path[0], profile, kIdentityView, kSmT510DpPerPx);
    std::vector<StrokeSample> refOut;
    for (std::size_t i = 1; i < path.size(); ++i) {
        ref.add(path[i], refOut);
    }
    ref.flushPending(refOut);
    ref.end();

    InputStage withPreview;
    withPreview.begin(path[0], profile, kIdentityView, kSmT510DpPerPx);
    std::vector<StrokeSample> actualOut;
    std::vector<StrokeSample> previewOut;
    for (std::size_t i = 1; i < path.size(); ++i) {
        const RawSample pred[2] = {
            makeRaw(path[i].sx + 10.0f, path[i].sy + 4.0f, path[i].tMs + 6.0),
            makeRaw(path[i].sx + 20.0f, path[i].sy + 8.0f, path[i].tMs + 14.0),
        };
        withPreview.preview(pred, 2, previewOut);
        withPreview.add(path[i], actualOut);
    }
    withPreview.flushPending(actualOut);
    withPreview.end();

    ASSERT_EQ(actualOut.size(), refOut.size());
    for (std::size_t i = 0; i < refOut.size(); ++i) {
        EXPECT_FLOAT_EQ(actualOut[i].x, refOut[i].x);
        EXPECT_FLOAT_EQ(actualOut[i].y, refOut[i].y);
        EXPECT_FLOAT_EQ(actualOut[i].t, refOut[i].t);
        EXPECT_FLOAT_EQ(actualOut[i].pressure, refOut[i].pressure);
        EXPECT_FLOAT_EQ(actualOut[i].tilt, refOut[i].tilt);
        EXPECT_FLOAT_EQ(actualOut[i].orientation, refOut[i].orientation);
    }
}

TEST(InputStageTest, PerspectiveGuidesSnapAndFree) {
    InputStage stage;
    InputProfile profile;
    InputStage::PerspectiveGuides g;
    g.vpCount = 1;
    g.vpX[0] = 500.0f;
    g.vpY[0] = 500.0f;
    g.snap = true;
    stage.setPerspectiveGuides(g);

    // Trait à ~3° du rayon vers (500, 500) depuis (0, 0) : doit être aimanté sur y == x.
    stage.begin(makeRaw(0.0f, 0.0f, 0.0), profile, kIdentityView, kSmT510DpPerPx);
    std::vector<StrokeSample> snapped;
    for (int i = 1; i <= 10; ++i) {
        stage.add(makeRaw(i * 10.0f, i * 10.5f, i * 16.0), snapped);
    }
    stage.end();
    ASSERT_GE(snapped.size(), 5u);
    const auto& last = snapped.back();
    EXPECT_NEAR(last.x, last.y, 1.5f);

    // Trait à 30° de tous les rayons (horizontale, verticale, (500, 500)) : reste libre.
    stage.begin(makeRaw(0.0f, 0.0f, 0.0), profile, kIdentityView, kSmT510DpPerPx);
    std::vector<StrokeSample> freeStroke;
    for (int i = 1; i <= 10; ++i) {
        stage.add(makeRaw(i * 10.0f, i * 4.5f, i * 16.0), freeStroke);
    }
    stage.end();
    ASSERT_GE(freeStroke.size(), 5u);
    EXPECT_NEAR(freeStroke.back().y / freeStroke.back().x, 0.45f, 0.08f);
}

TEST(InputStageTest, RulerEllipseSnap) {
    InputStage stage;
    InputProfile profile;
    profile.stillRadiusDp = 0.0f;
    profile.minCanvasStepPx = 0.5f;

    InputStage::ShapeGuide ruler;
    ruler.type = 1;
    ruler.cx = 100.0f;
    ruler.cy = 100.0f;
    ruler.angleDeg = 0.0f;
    ruler.snap = true;
    stage.setShapeGuide(ruler);

    stage.begin(makeRaw(110.0f, 130.0f, 0.0), profile, kIdentityView, kSmT510DpPerPx);
    std::vector<StrokeSample> rOut;
    stage.add(makeRaw(140.0f, 145.0f, 16.0), rOut);
    stage.end();
    ASSERT_FALSE(rOut.empty());
    EXPECT_NEAR(rOut.back().y, 100.0f, 0.01f);

    InputStage::ShapeGuide ell;
    ell.type = 2;
    ell.cx = 200.0f;
    ell.cy = 200.0f;
    ell.rx = 100.0f;
    ell.ry = 50.0f;
    ell.angleDeg = 0.0f;
    ell.snap = true;
    stage.setShapeGuide(ell);

    stage.begin(makeRaw(260.0f, 220.0f, 0.0), profile, kIdentityView, kSmT510DpPerPx);
    std::vector<StrokeSample> eOut;
    stage.add(makeRaw(270.0f, 240.0f, 16.0), eOut);
    stage.end();
    ASSERT_FALSE(eOut.empty());
    const float ex = (eOut.back().x - 200.0f) / 100.0f;
    const float ey = (eOut.back().y - 200.0f) / 50.0f;
    EXPECT_NEAR(ex * ex + ey * ey, 1.0f, 0.01f);
}

TEST(InputStageTest, ArcLengthSmoothReducesSlowJitterWithoutRoundingCorners) {
    const double dt = 1000.0 / 120.0;
    InputProfile withoutArc = InputProfile::fromStabilization(0.25f);
    withoutArc.arcSmoothDp = 0.0f;
    InputProfile withArc = withoutArc;
    withArc.arcSmoothDp = 3.0f;

    auto measureSlowRms = [&](const InputProfile& prof) {
        InputStage stage;
        stage.begin(makeRaw(40.0f, 120.0f, 0.0), prof, kIdentityView, kSmT510DpPerPx);
        std::vector<StrokeSample> out;
        for (int i = 1; i <= 120; ++i) {
            const double tMs = i * dt;
            const float x = 40.0f + 0.25f * static_cast<float>(tMs);
            const float jitterY = ((i % 2 == 0) ? 1.0f : -1.0f) * 0.9f;
            stage.add(makeRaw(x, 120.0f + jitterY, tMs), out);
        }
        stage.end();
        double sq = 0.0;
        std::size_t count = 0;
        for (std::size_t i = out.size() / 4u; i < out.size(); ++i) {
            const double dy = static_cast<double>(out[i].y) - 120.0;
            sq += dy * dy;
            ++count;
        }
        return std::sqrt(sq / static_cast<double>(std::max<std::size_t>(1, count)));
    };

    const double rmsNoArc = measureSlowRms(withoutArc);
    const double rmsWithArc = measureSlowRms(withArc);
    EXPECT_LT(rmsWithArc, rmsNoArc);

    // Sommet à 90° préservé malgré arcSmoothDp > 0 (la fenêtre est réinitialisée sur le coin).
    InputStage cornerStage;
    cornerStage.begin(makeRaw(20.0f, 20.0f, 0.0), withArc, kIdentityView, kSmT510DpPerPx);
    std::vector<StrokeSample> cornerOut;
    double t = dt;
    for (int i = 1; i <= 20; ++i, t += dt) {
        cornerStage.add(makeRaw(20.0f + static_cast<float>(i) * 8.0f, 20.0f, t), cornerOut);
    }
    for (int i = 1; i <= 20; ++i, t += dt) {
        cornerStage.add(makeRaw(180.0f, 20.0f + static_cast<float>(i) * 8.0f, t), cornerOut);
    }
    cornerStage.flushPending(cornerOut);
    cornerStage.end();
    EXPECT_LT(minDistanceToPolyline(180.0f, 20.0f, cornerOut), 2.0f);
}

TEST(InputStageTest, PreviewMatchesLiveTailAtZeroAdvanceAndPreservesPredictedLead) {
    const InputProfile profile = InputProfile::fromStabilization(0.5f);
    InputStage stage;
    const double dt = 1000.0 / 120.0;
    stage.begin(makeRaw(20.0f, 100.0f, 0.0), profile, kIdentityView, kSmT510DpPerPx);
    std::vector<StrokeSample> realOut;
    RawSample lastRaw = makeRaw(20.0f, 100.0f, 0.0);
    for (int i = 1; i <= 30; ++i) {
        lastRaw = makeRaw(20.0f + static_cast<float>(i) * 8.0f, 100.0f, static_cast<double>(i) * dt);
        stage.add(lastRaw, realOut);
    }

    float esx = 0.0f, esy = 0.0f;
    stage.lastEmittedScreen(esx, esy);
    const float dead = stage.stillRadiusPx();
    const float d = std::hypot(lastRaw.sx - esx, lastRaw.sy - esy);
    ASSERT_GT(d, dead);
    const float tailX = esx + (lastRaw.sx - esx) * ((d - dead) / d);

    // 1. Point prédit à avance nulle (lastRaw + epsilon) : doit coïncider avec la queue vive sans recul.
    const RawSample zeroLead = makeRaw(lastRaw.sx + 0.05f, lastRaw.sy, lastRaw.tMs + 1.0);
    std::vector<StrokeSample> previewZero;
    stage.preview(&zeroLead, 1, previewZero);
    ASSERT_EQ(previewZero.size(), 1u);
    EXPECT_NEAR(previewZero[0].x, tailX, 0.1f);
    EXPECT_GE(previewZero[0].x, esx);

    // 2. Point prédit +20 px en avant : toute l'avance est restituée (plus mangée par le filtre 1€).
    const RawSample lead20 = makeRaw(lastRaw.sx + 20.0f, lastRaw.sy, lastRaw.tMs + 16.0);
    std::vector<StrokeSample> previewLead;
    stage.preview(&lead20, 1, previewLead);
    ASSERT_EQ(previewLead.size(), 1u);
    EXPECT_NEAR(previewLead[0].x, tailX + 20.0f, 0.25f);

    // 3. Respect d'une règle horizontale en y = 100.
    InputStage::ShapeGuide ruler;
    ruler.type = 1;
    ruler.cx = 0.0f;
    ruler.cy = 100.0f;
    ruler.angleDeg = 0.0f;
    ruler.snap = true;
    stage.setShapeGuide(ruler);
    const RawSample offRuler = makeRaw(lastRaw.sx + 20.0f, 130.0f, lastRaw.tMs + 16.0);
    std::vector<StrokeSample> previewRuler;
    stage.preview(&offRuler, 1, previewRuler);
    ASSERT_EQ(previewRuler.size(), 1u);
    EXPECT_NEAR(previewRuler[0].y, 100.0f, 0.01f);

    // 4. Aucune mutation du trait réel.
    stage.setShapeGuide(InputStage::ShapeGuide{});
    std::vector<StrokeSample> realAfter;
    const RawSample next = makeRaw(lastRaw.sx + 8.0f, 100.0f, lastRaw.tMs + dt);
    InputStage clean = stage;
    clean.add(next, realAfter);
    stage.preview(&lead20, 1, previewLead);
    std::vector<StrokeSample> actualAfter;
    stage.add(next, actualAfter);
    ASSERT_EQ(actualAfter.size(), realAfter.size());
    for (std::size_t i = 0; i < actualAfter.size(); ++i) {
        EXPECT_FLOAT_EQ(actualAfter[i].x, realAfter[i].x);
        EXPECT_FLOAT_EQ(actualAfter[i].y, realAfter[i].y);
    }
    stage.end();
}

TEST(InputStageTest, ChordCornerDetectionWorksAt240HzWithoutTremorFalsePositives) {
    const double dt = 1000.0 / 240.0;
    const float pxPerDp = 1.5f;
    const InputProfile profile = InputProfile::fromStabilization(0.5f);

    // Angle droit à 100 dp/s à 240 Hz (segments bruts de 0,42 dp << cornerMinSegmentDp = 3 dp).
    InputStage corner;
    const float speedPxPerS = 100.0f * pxPerDp;
    const float vx = 60.0f * pxPerDp;
    const float vy = 10.0f * pxPerDp;
    corner.begin(makeRaw(10.0f * pxPerDp, vy, 0.0), profile, kIdentityView, pxPerDp);
    std::vector<StrokeSample> out;
    double t = dt;
    for (int i = 1; i <= 120; ++i, t += dt) {
        const float x = 10.0f * pxPerDp + speedPxPerS * static_cast<float>(i * dt * 0.001);
        corner.add(makeRaw(x, vy, t), out);
    }
    for (int i = 1; i <= 120; ++i, t += dt) {
        const float y = vy + speedPxPerS * static_cast<float>(i * dt * 0.001);
        corner.add(makeRaw(vx, y, t), out);
    }
    corner.flushPending(out);
    corner.end();
    EXPECT_LT(minDistanceToPolyline(vx, vy, out) / pxPerDp, 1.5f);

    // Diagonale lente tremblée à 240 Hz : aucun faux coin qui injecterait le bruit brut.
    InputStage tremor;
    tremor.begin(makeRaw(20.0f, 20.0f, 0.0), profile, kIdentityView, pxPerDp);
    std::vector<StrokeSample> tOut;
    double maxPerp = 0.0;
    for (int i = 1; i <= 360; ++i) {
        const double tMs = i * dt;
        const float s = 0.45f * std::sin(2.0f * 3.14159265f * 8.0f * static_cast<float>(tMs * 0.001));
        const float bx = 20.0f + 45.0f * static_cast<float>(tMs * 0.001);
        const float by = 20.0f + 45.0f * static_cast<float>(tMs * 0.001);
        tremor.add(makeRaw(bx - s * 0.7071f, by + s * 0.7071f, tMs), tOut);
    }
    tremor.end();
    ASSERT_GT(tOut.size(), 15u);
    for (std::size_t i = tOut.size() / 4u; i < tOut.size(); ++i) {
        const double perp = std::fabs((tOut[i].y - tOut[i].x)) * 0.70710678;
        maxPerp = std::max(maxPerp, perp);
    }
    EXPECT_LT(maxPerp, 0.25);
}

} // namespace
} // namespace esquisse
