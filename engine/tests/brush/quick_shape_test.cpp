#include <gtest/gtest.h>

#include "brush/QuickShape.hpp"
#include "brush/StrokeBuilder.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace esquisse {
namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kTwoPi = 6.28318530717958647692f;

struct DeterministicRng {
    std::uint32_t state = 123456789u;
    float signedUnit() {
        state = state * 1664525u + 1013904223u;
        const float u = static_cast<float>(state >> 8) / 16777216.0f;
        return u * 2.0f - 1.0f;
    }
};

std::vector<BrushSample> makeNoisyLine(float x0, float y0, float x1, float y1,
                                       int count, float noisePx, std::uint32_t seed) {
    DeterministicRng rng{seed};
    const float dx = x1 - x0;
    const float dy = y1 - y0;
    const float len = std::hypot(dx, dy);
    const float nx = (len > 0.0f) ? (-dy / len) : 0.0f;
    const float ny = (len > 0.0f) ? (dx / len) : 0.0f;

    std::vector<BrushSample> out;
    out.reserve(static_cast<std::size_t>(count));
    for (int i = 0; i < count; ++i) {
        const float u = static_cast<float>(i) / static_cast<float>(count - 1);
        const float jitter = (i == 0 || i == count - 1) ? 0.0f : rng.signedUnit() * noisePx;
        out.push_back(BrushSample{
            x0 + dx * u + nx * jitter,
            y0 + dy * u + ny * jitter,
            u * 300.0f,
            0.3f + 0.5f * u,
            0.0f,
            0.0f,
        });
    }
    return out;
}

std::vector<BrushSample> makeNoisyEllipse(float cx, float cy, float rx, float ry, float rot,
                                          float startAngle, float sweepAngle, int count,
                                          float noisePx, std::uint32_t seed) {
    DeterministicRng rng{seed};
    const float cosR = std::cos(rot);
    const float sinR = std::sin(rot);

    std::vector<BrushSample> out;
    out.reserve(static_cast<std::size_t>(count));
    for (int i = 0; i < count; ++i) {
        const float u = static_cast<float>(i) / static_cast<float>(count - 1);
        const float a = startAngle + sweepAngle * u;
        const float lx = rx * std::cos(a);
        const float ly = ry * std::sin(a);
        const float x = cx + lx * cosR - ly * sinR + rng.signedUnit() * noisePx;
        const float y = cy + lx * sinR + ly * cosR + rng.signedUnit() * noisePx;
        out.push_back(BrushSample{x, y, u * 500.0f, 0.5f + 0.3f * std::sin(u * kPi), 0.0f, 0.0f});
    }
    return out;
}

TEST(QuickShapeTest, NoisyLinesDetectedAndEndpointsProjected) {
    const struct {
        float x0, y0, x1, y1;
        std::uint32_t seed;
    } cases[] = {
        {20.0f, 100.0f, 260.0f, 100.0f, 11u},   // horizontale
        {80.0f, 30.0f, 80.0f, 250.0f, 22u},     // verticale
        {40.0f, 40.0f, 220.0f, 190.0f, 33u},    // diagonale
    };

    for (const auto& c : cases) {
        auto stroke = makeNoisyLine(c.x0, c.y0, c.x1, c.y1, 90, 1.5f, c.seed);
        // Décale légèrement les extrémités hors de l'axe pour vérifier la projection orthogonale.
        stroke.front().x += 1.0f;
        stroke.front().y -= 1.0f;
        stroke.back().x -= 1.0f;
        stroke.back().y += 1.0f;

        const QuickShapeResult res = detectQuickShape(stroke.data(), static_cast<int>(stroke.size()));
        EXPECT_EQ(res.type, QuickShapeType::Line);
        EXPECT_GT(res.score, 0.4f);

        const auto gen = generateQuickShape(res, stroke.data(), static_cast<int>(stroke.size()));
        ASSERT_GE(gen.size(), 10u);
        EXPECT_NEAR(gen.front().x, res.x0, 1e-3f);
        EXPECT_NEAR(gen.front().y, res.y0, 1e-3f);
        EXPECT_NEAR(gen.back().x, res.x1, 1e-3f);
        EXPECT_NEAR(gen.back().y, res.y1, 1e-3f);

        // Vérifie que les extrémités générées restent proches des extrémités d'origine projetées.
        EXPECT_NEAR(res.x0, c.x0, 3.0f);
        EXPECT_NEAR(res.y0, c.y0, 3.0f);
        EXPECT_NEAR(res.x1, c.x1, 3.0f);
        EXPECT_NEAR(res.y1, c.y1, 3.0f);
    }
}

TEST(QuickShapeTest, IntentionalCurveDoesNotBecomeLine) {
    // Arc volontairement courbé (corde 200 px, flèche 16 px = 8 % de la corde).
    const float r = 320.5f;
    const auto arc = makeNoisyEllipse(150.0f, 400.0f, r, r, 0.0f,
                                      -kPi * 0.5f - 0.32f, 0.64f, 80, 0.5f, 77u);
    const QuickShapeResult res = detectQuickShape(arc.data(), static_cast<int>(arc.size()));
    EXPECT_NE(res.type, QuickShapeType::Line);
    EXPECT_EQ(res.type, QuickShapeType::Arc);
}

TEST(QuickShapeTest, NoisyCirclesAndArcsDetectedWithinThreePercent) {
    // Cercle complet bruité ±1,5 px.
    {
        const float cx = 200.0f, cy = 180.0f, r = 90.0f;
        const auto circle = makeNoisyEllipse(cx, cy, r, r, 0.0f, 0.2f, kTwoPi * 0.98f, 120, 1.5f, 101u);
        const QuickShapeResult res = detectQuickShape(circle.data(), static_cast<int>(circle.size()));
        EXPECT_EQ(res.type, QuickShapeType::Ellipse);
        EXPECT_TRUE(res.closed);
        EXPECT_NEAR(res.cx, cx, r * 0.03f);
        EXPECT_NEAR(res.cy, cy, r * 0.03f);
        EXPECT_NEAR(res.rx, r, r * 0.03f);
        EXPECT_NEAR(res.ry, r, r * 0.03f);
        EXPECT_GT(res.score, 0.5f);
    }

    // Arcs bruités ±1,5 px (80° et 210°, sens horaire et anti-horaire).
    const struct {
        float start, sweep;
        std::uint32_t seed;
    } arcCases[] = {
        {0.3f, 1.4f, 202u},
        {2.5f, -3.6f, 303u},
    };
    for (const auto& ac : arcCases) {
        const float cx = 140.0f, cy = 160.0f, r = 85.0f;
        const auto arc = makeNoisyEllipse(cx, cy, r, r, 0.0f, ac.start, ac.sweep, 90, 1.5f, ac.seed);
        const QuickShapeResult res = detectQuickShape(arc.data(), static_cast<int>(arc.size()));
        EXPECT_EQ(res.type, QuickShapeType::Arc);
        EXPECT_FALSE(res.closed);
        EXPECT_NEAR(res.cx, cx, r * 0.03f);
        EXPECT_NEAR(res.cy, cy, r * 0.03f);
        EXPECT_NEAR(res.rx, r, r * 0.03f);
        EXPECT_NEAR(res.ry, r, r * 0.03f);
        EXPECT_GT(res.score, 0.5f);
    }
}

TEST(QuickShapeTest, TiltedEllipsesDetectedAccurately) {
    const struct {
        float cx, cy, rx, ry, rot;
        std::uint32_t seed;
    } cases[] = {
        {240.0f, 200.0f, 120.0f, 55.0f, 0.62f, 404u},   // +35,5°
        {180.0f, 220.0f, 100.0f, 45.0f, -0.85f, 505u},  // -48,7°
    };

    for (const auto& c : cases) {
        const auto ell = makeNoisyEllipse(c.cx, c.cy, c.rx, c.ry, c.rot,
                                          0.0f, -kTwoPi * 0.97f, 140, 1.2f, c.seed);
        const QuickShapeResult res = detectQuickShape(ell.data(), static_cast<int>(ell.size()));
        ASSERT_EQ(res.type, QuickShapeType::Ellipse);
        EXPECT_TRUE(res.closed);
        EXPECT_NEAR(res.cx, c.cx, c.rx * 0.04f);
        EXPECT_NEAR(res.cy, c.cy, c.rx * 0.04f);
        EXPECT_NEAR(res.rx, c.rx, c.rx * 0.04f);
        EXPECT_NEAR(res.ry, c.ry, c.ry * 0.05f);

        // Comparaison d'angle modulo pi.
        float angleDiff = std::fmod(std::abs(res.rotation - c.rot), kPi);
        if (angleDiff > kPi * 0.5f) {
            angleDiff = kPi - angleDiff;
        }
        EXPECT_LT(angleDiff, 0.08f);
    }
}

TEST(QuickShapeTest, RejectsSpiralZigzagAndSCurve) {
    // 1. Spirale (2 tours).
    {
        std::vector<BrushSample> spiral;
        for (int i = 0; i < 160; ++i) {
            const float u = static_cast<float>(i) / 159.0f;
            const float a = u * 4.0f * kPi;
            const float r = 15.0f + 90.0f * u;
            spiral.push_back(BrushSample{200.0f + r * std::cos(a), 200.0f + r * std::sin(a), u * 600.0f, 0.5f, 0.0f, 0.0f});
        }
        EXPECT_EQ(detectQuickShape(spiral.data(), static_cast<int>(spiral.size())).type, QuickShapeType::None);
    }

    // 2. Zigzag (6 segments).
    {
        std::vector<BrushSample> zigzag;
        for (int seg = 0; seg < 6; ++seg) {
            const float x0 = 20.0f + seg * 35.0f;
            const float y0 = (seg % 2 == 0) ? 80.0f : 140.0f;
            const float x1 = 20.0f + (seg + 1) * 35.0f;
            const float y1 = ((seg + 1) % 2 == 0) ? 80.0f : 140.0f;
            for (int k = 0; k < 10; ++k) {
                const float u = static_cast<float>(k) / 10.0f;
                zigzag.push_back(BrushSample{
                    x0 + (x1 - x0) * u,
                    y0 + (y1 - y0) * u,
                    static_cast<float>(seg * 10 + k) * 8.0f,
                    0.5f, 0.0f, 0.0f});
            }
        }
        EXPECT_EQ(detectQuickShape(zigzag.data(), static_cast<int>(zigzag.size())).type, QuickShapeType::None);
    }

    // 3. Courbe en S (onde complète sinusoïdale, forte et douce).
    for (float amp : {30.0f, 12.0f}) {
        std::vector<BrushSample> sCurve;
        for (int i = 0; i < 100; ++i) {
            const float u = static_cast<float>(i) / 99.0f;
            const float x = 30.0f + 220.0f * u;
            const float y = 150.0f + amp * std::sin(u * kTwoPi);
            sCurve.push_back(BrushSample{x, y, u * 400.0f, 0.5f, 0.0f, 0.0f});
        }
        EXPECT_EQ(detectQuickShape(sCurve.data(), static_cast<int>(sCurve.size())).type, QuickShapeType::None);
    }

    // 4. Spirale à un tour qui s'écarte progressivement.
    {
        std::vector<BrushSample> oneTurnSpiral;
        for (int i = 0; i < 100; ++i) {
            const float u = static_cast<float>(i) / 99.0f;
            const float a = u * kTwoPi;
            const float r = 20.0f + 70.0f * u;
            oneTurnSpiral.push_back(BrushSample{
                200.0f + r * std::cos(a), 200.0f + r * std::sin(a), u * 400.0f, 0.5f, 0.0f, 0.0f});
        }
        EXPECT_EQ(detectQuickShape(oneTurnSpiral.data(), static_cast<int>(oneTurnSpiral.size())).type,
                  QuickShapeType::None);
    }
}

TEST(QuickShapeTest, GeneratedSamplesHaveRegularSpacingAndPreserveTheStrokeProfile) {
    // Vérifie sur une ligne, un arc et une ellipse inclinée.
    const std::vector<BrushSample> inputs[] = {
        makeNoisyLine(10.0f, 20.0f, 190.0f, 110.0f, 60, 1.0f, 1u),
        makeNoisyEllipse(150.0f, 150.0f, 80.0f, 80.0f, 0.0f, 0.1f, 2.3f, 70, 1.0f, 2u),
        makeNoisyEllipse(200.0f, 200.0f, 110.0f, 45.0f, 0.5f, 0.0f, kTwoPi * 0.98f, 120, 1.0f, 3u),
    };

    for (const auto& orig : inputs) {
        const QuickShapeResult res = detectQuickShape(orig.data(), static_cast<int>(orig.size()));
        ASSERT_NE(res.type, QuickShapeType::None);

        const auto gen = generateQuickShape(res, orig.data(), static_cast<int>(orig.size()));
        ASSERT_GE(gen.size(), 10u);

        float minStep = 1e9f;
        float maxStep = 0.0f;
        for (std::size_t i = 0; i < gen.size(); ++i) {
            if (i > 0) {
                EXPECT_GE(gen[i].t, gen[i - 1].t);
                const float d = std::hypot(gen[i].x - gen[i - 1].x, gen[i].y - gen[i - 1].y);
                minStep = std::min(minStep, d);
                maxStep = std::max(maxStep, d);
            }
        }
        EXPECT_NEAR(gen.front().t, orig.front().t, 1e-4f);
        EXPECT_NEAR(gen.back().t, orig.back().t, 1e-4f);
        EXPECT_FLOAT_EQ(gen.front().pressure, orig.front().pressure);
        EXPECT_FLOAT_EQ(gen.back().pressure, orig.back().pressure);
        EXPECT_GT(gen[gen.size() / 2].pressure, gen.front().pressure + 0.1f);
        EXPECT_GT(minStep, 1.0f);
        EXPECT_LT(maxStep, 2.2f);
        EXPECT_LT(maxStep - minStep, 0.25f);

        // Vérifie la compatibilité directe avec StrokeBuilder.
        const auto dabs = buildStroke(presetParams(BrushPreset::Pen), 42u,
                                      gen.data(), static_cast<int>(gen.size()));
        EXPECT_FALSE(dabs.empty());
    }
}

TEST(QuickShapeTest, MapsPressureAndTimeByDistanceWithUnevenlySpacedInput) {
    QuickShapeResult line{};
    line.type = QuickShapeType::Line;
    line.x1 = 100.0f;
    const BrushSample original[] = {
        {0.0f, 0.0f, 10.0f, 0.2f, 0.0f, 0.0f},
        {50.0f, 0.0f, 70.0f, 0.9f, 0.0f, 0.0f},
        {90.0f, 0.0f, 90.0f, 0.5f, 0.0f, 0.0f},
        {100.0f, 0.0f, 100.0f, 0.3f, 0.0f, 0.0f},
    };
    const auto generated = generateQuickShape(line, original, 4, 25.0f);
    ASSERT_EQ(generated.size(), 5u);
    EXPECT_FLOAT_EQ(generated[1].pressure, 0.55f);
    EXPECT_FLOAT_EQ(generated[1].t, 40.0f);
    EXPECT_FLOAT_EQ(generated[2].pressure, 0.9f);
    EXPECT_FLOAT_EQ(generated[2].t, 70.0f);
}


// Retour d'essai : « QuickShape qui gère l'overlap ». Une forme fermée tracée en repassant sur son début reste reconnue.
TEST(QuickShapeTest, ClosedShapesDrawnWithOverlapAreRecognized) {
    for (float turns : {1.2f, 1.35f, 1.5f}) {
        const auto c = makeNoisyEllipse(200.0f, 180.0f, 90.0f, 90.0f, 0.0f, 0.2f, kTwoPi * turns, 160, 1.5f, 101u);
        const QuickShapeResult rc = detectQuickShape(c.data(), static_cast<int>(c.size()));
        EXPECT_EQ(rc.type, QuickShapeType::Ellipse) << "cercle, tours=" << turns;
        EXPECT_TRUE(rc.closed);
        EXPECT_NEAR(rc.rx, 90.0f, 90.0f * 0.04f);
        const auto e = makeNoisyEllipse(200.0f, 180.0f, 120.0f, 60.0f, 0.4f, 0.2f, kTwoPi * turns, 160, 1.5f, 7u);
        const QuickShapeResult re = detectQuickShape(e.data(), static_cast<int>(e.size()));
        EXPECT_EQ(re.type, QuickShapeType::Ellipse) << "ellipse, tours=" << turns;
        EXPECT_NEAR(re.rx, 120.0f, 120.0f * 0.05f);
        EXPECT_NEAR(re.ry, 60.0f, 60.0f * 0.08f);
    }
}

TEST(QuickShapeTest, CircleCrossingInitialSegmentWithLargeJitterStillCloses) {
    // Le retour passe près du début du trait avec un léger décalage et dépasse de 0,25 tour.
    auto pts = makeNoisyEllipse(200.0f, 200.0f, 100.0f, 100.0f, 0.0f, 0.0f, kTwoPi * 1.25f, 140, 1.5f, 42u);
    for (std::size_t i = 85; i < pts.size(); ++i) {
        const float u = std::min(1.0f, static_cast<float>(i - 85) / 27.0f);
        pts[i].x += 14.0f * u;
    }
    const QuickShapeResult r = detectQuickShape(pts.data(), static_cast<int>(pts.size()));
    EXPECT_EQ(r.type, QuickShapeType::Ellipse);
    EXPECT_TRUE(r.closed);
}
} // namespace
} // namespace esquisse
