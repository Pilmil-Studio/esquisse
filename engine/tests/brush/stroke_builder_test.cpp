#include <gtest/gtest.h>

#include "brush/BrushParams.hpp"
#include "brush/StrokeBuilder.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace esquisse {
namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kTwoPi = 6.28318530717958647692f;

// Brosse au comportement d'avant les styles de trait (valeur des anciens journaux).
BrushParams legacyPreset(BrushPreset preset) {
    BrushParams p = presetParams(preset);
    p.startStyle = EdgeStyle::Legacy;
    p.endStyle = EdgeStyle::Legacy;
    return p;
}

bool dabBitEqual(const Dab& a, const Dab& b) {
    return std::memcmp(&a, &b, sizeof(Dab)) == 0;
}

std::vector<BrushSample> makeStraightStroke(float x0, float y0, float x1, float y1,
                                            int count, float totalMs, float pressure = 0.7f) {
    std::vector<BrushSample> out;
    out.reserve(static_cast<std::size_t>(count));
    for (int i = 0; i < count; ++i) {
        const float u = (count > 1) ? static_cast<float>(i) / static_cast<float>(count - 1) : 0.0f;
        out.push_back(BrushSample{
            x0 + (x1 - x0) * u,
            y0 + (y1 - y0) * u,
            totalMs * u,
            pressure,
            0.0f,
            0.0f,
        });
    }
    return out;
}

TEST(BrushContract, SampleLayoutMatchesSpec) {
    EXPECT_EQ(sizeof(BrushSample), 6 * sizeof(float));
    EXPECT_EQ(offsetof(BrushSample, x), 0u);
    EXPECT_EQ(offsetof(BrushSample, y), sizeof(float));
    EXPECT_EQ(offsetof(BrushSample, t), 2 * sizeof(float));
    EXPECT_EQ(offsetof(BrushSample, pressure), 3 * sizeof(float));
    EXPECT_EQ(offsetof(BrushSample, tilt), 4 * sizeof(float));
    EXPECT_EQ(offsetof(BrushSample, orientation), 5 * sizeof(float));
}

TEST(BrushContract, PresetsMatchPrototypeValues) {
    const BrushParams pencil = presetParams(BrushPreset::Pencil);
    EXPECT_FLOAT_EQ(pencil.minRadiusFactor, 0.22f);
    EXPECT_FLOAT_EQ(pencil.maxRadiusFactor, 1.02f);
    EXPECT_FLOAT_EQ(pencil.minOpacityFactor, 0.20f);
    EXPECT_FLOAT_EQ(pencil.maxOpacityFactor, 0.90f);
    EXPECT_FLOAT_EQ(pencil.hardness, 0.62f);
    EXPECT_FLOAT_EQ(pencil.grainStrength, 0.80f);
    EXPECT_FLOAT_EQ(pencil.spacingRatio, 0.20f);
    EXPECT_FLOAT_EQ(pencil.taperLengthPx, 14.0f);
    EXPECT_FLOAT_EQ(pencil.speedSensitivity, 0.90f);
    EXPECT_FLOAT_EQ(pencil.dwellBoost, 0.20f);
    EXPECT_FALSE(pencil.erase);
    EXPECT_FLOAT_EQ(pencil.scatter, 0.0f);
    EXPECT_FLOAT_EQ(pencil.angleJitter, 0.0f);

    const BrushParams pen = presetParams(BrushPreset::Pen);
    EXPECT_FLOAT_EQ(pen.minRadiusFactor, 0.12f);
    EXPECT_FLOAT_EQ(pen.maxRadiusFactor, 1.0f);
    EXPECT_FLOAT_EQ(pen.minOpacityFactor, 0.85f);
    EXPECT_FLOAT_EQ(pen.maxOpacityFactor, 1.0f);
    EXPECT_FLOAT_EQ(pen.hardness, 0.88f);
    EXPECT_FLOAT_EQ(pen.grainStrength, 0.04f);
    EXPECT_FLOAT_EQ(pen.spacingRatio, 0.18f);
    EXPECT_FLOAT_EQ(pen.taperLengthPx, 24.0f);
    EXPECT_FLOAT_EQ(pen.speedSensitivity, 0.65f);
    EXPECT_FLOAT_EQ(pen.dwellBoost, 0.12f);
    EXPECT_FALSE(pen.erase);

    const BrushParams brush = presetParams(BrushPreset::Brush);
    EXPECT_FLOAT_EQ(brush.minRadiusFactor, 0.30f);
    EXPECT_FLOAT_EQ(brush.maxRadiusFactor, 1.10f);
    EXPECT_FLOAT_EQ(brush.minOpacityFactor, 0.22f);
    EXPECT_FLOAT_EQ(brush.maxOpacityFactor, 0.88f);
    EXPECT_FLOAT_EQ(brush.hardness, 0.22f);
    EXPECT_FLOAT_EQ(brush.grainStrength, 0.28f);
    EXPECT_FLOAT_EQ(brush.spacingRatio, 0.20f);
    EXPECT_FLOAT_EQ(brush.taperLengthPx, 22.0f);
    EXPECT_FLOAT_EQ(brush.speedSensitivity, 0.68f);
    EXPECT_FLOAT_EQ(brush.dwellBoost, 0.25f);
    EXPECT_FALSE(brush.erase);

    const BrushParams eraser = presetParams(BrushPreset::Eraser);
    EXPECT_FLOAT_EQ(eraser.minRadiusFactor, 0.75f);
    EXPECT_FLOAT_EQ(eraser.maxRadiusFactor, 1.0f);
    EXPECT_FLOAT_EQ(eraser.minOpacityFactor, 0.85f);
    EXPECT_FLOAT_EQ(eraser.maxOpacityFactor, 1.0f);
    EXPECT_FLOAT_EQ(eraser.hardness, 0.75f);
    EXPECT_FLOAT_EQ(eraser.grainStrength, 0.0f);
    EXPECT_FLOAT_EQ(eraser.spacingRatio, 0.22f);
    EXPECT_FLOAT_EQ(eraser.taperLengthPx, 10.0f);
    EXPECT_FLOAT_EQ(eraser.speedSensitivity, 0.40f);
    EXPECT_FLOAT_EQ(eraser.dwellBoost, 0.0f);
    EXPECT_TRUE(eraser.erase);
}

TEST(StrokeBuilderTest, BitExactDeterminismWithSeed) {
    BrushParams params = presetParams(BrushPreset::Pencil);
    params.baseRadius = 12.0f;
    params.scatter = 0.25f;
    params.angleJitter = 0.6f;

    std::vector<BrushSample> samples;
    for (int i = 0; i < 20; ++i) {
        const float u = static_cast<float>(i) / 19.0f;
        samples.push_back(BrushSample{
            50.0f + u * 250.0f,
            100.0f + std::sin(u * 4.0f) * 40.0f,
            u * 200.0f,
            0.3f + 0.6f * std::sin(u * kPi),
            0.2f,
            u * 1.5f,
        });
    }

    const std::vector<Dab> run1 = buildStroke(params, 0x123456789ABCDEF0ULL,
                                              samples.data(), static_cast<int>(samples.size()));
    const std::vector<Dab> run2 = buildStroke(params, 0x123456789ABCDEF0ULL,
                                              samples.data(), static_cast<int>(samples.size()));
    const std::vector<Dab> diffSeed = buildStroke(params, 0x0FEDCBA987654321ULL,
                                                  samples.data(), static_cast<int>(samples.size()));

    ASSERT_FALSE(run1.empty());
    ASSERT_EQ(run1.size(), run2.size());
    for (std::size_t i = 0; i < run1.size(); ++i) {
        EXPECT_TRUE(dabBitEqual(run1[i], run2[i])) << "Mismatch at dab " << i;
    }

    bool anyDiff = (run1.size() != diffSeed.size());
    if (!anyDiff) {
        for (std::size_t i = 0; i < run1.size(); ++i) {
            if (!dabBitEqual(run1[i], diffSeed[i])) {
                anyDiff = true;
                break;
            }
        }
    }
    EXPECT_TRUE(anyDiff);
}

TEST(StrokeBuilderTest, BatchedAddPlusFinishMatchesBuildStrokeBitExact) {
    BrushParams params = presetParams(BrushPreset::Pen);
    params.baseRadius = 14.0f;
    params.scatter = 0.15f;
    params.angleJitter = 0.3f;

    std::vector<BrushSample> samples;
    for (int i = 0; i < 25; ++i) {
        const float a = static_cast<float>(i) * 0.25f;
        samples.push_back(BrushSample{
            200.0f + std::cos(a) * (80.0f + static_cast<float>(i) * 2.0f),
            200.0f + std::sin(a) * (80.0f + static_cast<float>(i) * 2.0f),
            static_cast<float>(i) * 12.0f,
            0.25f + 0.7f * (static_cast<float>(i % 7) / 6.0f),
            0.0f,
            a,
        });
    }

    const std::uint64_t seed = 424242ULL;
    const std::vector<Dab> reference = buildStroke(params, seed, samples.data(),
                                                   static_cast<int>(samples.size()));
    ASSERT_GT(reference.size(), 10u);

    const std::vector<std::vector<int>> batchesList = {
        {1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1},
        {2, 0, 3, 1, 5, 2, 4, 8},
        {7, 6, 12},
        {25},
    };

    for (const auto& batches : batchesList) {
        StrokeBuilder builder;
        builder.begin(params, seed);

        std::vector<Dab> committed;
        std::vector<Dab> provisional;
        std::size_t offset = 0;
        for (int batchSize : batches) {
            builder.add(samples.data() + offset, batchSize, committed, provisional);
            offset += static_cast<std::size_t>(batchSize);
        }
        ASSERT_EQ(offset, samples.size());

        std::vector<Dab> all;
        builder.finish(all);
        ASSERT_EQ(all.size(), reference.size());
        for (std::size_t i = 0; i < reference.size(); ++i) {
            EXPECT_TRUE(dabBitEqual(all[i], reference[i])) << "Mismatch at dab " << i;
        }
    }
}

TEST(StrokeBuilderTest, UnionOfCommittedIsExactPrefixOutsideEndTaper) {
    BrushParams params = presetParams(BrushPreset::Brush);
    params.baseRadius = 15.0f;
    params.taperLengthPx = 22.0f;

    std::vector<BrushSample> samples;
    for (int i = 0; i < 30; ++i) {
        const float u = static_cast<float>(i) / 29.0f;
        samples.push_back(BrushSample{
            20.0f + u * 350.0f,
            120.0f + std::sin(u * 5.0f) * 35.0f,
            u * 400.0f,
            0.6f,
            0.0f,
            0.0f,
        });
    }

    StrokeBuilder builder;
    builder.begin(params, 999ULL);

    std::vector<Dab> unionCommitted;
    std::vector<Dab> committed;
    std::vector<Dab> provisional;

    const int batches[] = {1, 1, 2, 3, 1, 4, 2, 5, 3, 4, 4};
    std::size_t offset = 0;
    for (int b : batches) {
        builder.add(samples.data() + offset, b, committed, provisional);
        unionCommitted.insert(unionCommitted.end(), committed.begin(), committed.end());
        offset += static_cast<std::size_t>(b);
    }
    ASSERT_EQ(offset, samples.size());
    EXPECT_FALSE(provisional.empty());

    std::vector<Dab> finished;
    builder.finish(finished);

    ASSERT_LT(unionCommitted.size(), finished.size());

    // Compter les tampons avant la zone d'effilement de fin (distance depuis la fin > taperLengthPx).
    float distFromEnd = 0.0f;
    std::size_t taperStartIdx = finished.size();
    for (std::size_t i = finished.size(); i > 1; --i) {
        const float step = std::hypot(finished[i - 1].x - finished[i - 2].x,
                                      finished[i - 1].y - finished[i - 2].y);
        distFromEnd += step;
        if (distFromEnd > params.taperLengthPx + 1.0f) {
            taperStartIdx = i - 2;
            break;
        }
    }

    const std::size_t prefixLen = std::min(unionCommitted.size(), taperStartIdx);
    ASSERT_GT(prefixLen, 20u);
    for (std::size_t i = 0; i < prefixLen; ++i) {
        EXPECT_TRUE(dabBitEqual(unionCommitted[i], finished[i])) << "Prefix mismatch at dab " << i;
    }
}

TEST(StrokeBuilderTest, SpacingWithinFivePercentOnIrregularCircleAndSpiral) {
    BrushParams params = presetParams(BrushPreset::Pen);
    params.baseRadius = 15.0f;
    params.spacingRatio = 0.20f;
    params.taperLengthPx = 20.0f;

    // Cercle échantillonné irrégulièrement.
    {
        std::vector<BrushSample> circle;
        const float dThetas[] = {0.06f, 0.28f, 0.09f, 0.34f, 0.11f, 0.25f};
        float theta = 0.0f;
        float tMs = 0.0f;
        int idx = 0;
        while (theta < kTwoPi) {
            circle.push_back(BrushSample{
                300.0f + 160.0f * std::cos(theta),
                300.0f + 160.0f * std::sin(theta),
                tMs,
                0.8f,
                0.0f,
                0.0f,
            });
            const float dt = dThetas[idx % 6];
            theta += dt;
            tMs += dt * 100.0f;
            ++idx;
        }

        const std::vector<Dab> dabs = buildStroke(params, 1ULL, circle.data(),
                                                  static_cast<int>(circle.size()));
        ASSERT_GT(dabs.size(), 40u);

        // Vérifier l'espacement sur le corps du trait (hors attaque initiale et effilement final).
        for (std::size_t i = 10; i + 10 < dabs.size(); ++i) {
            const float actual = std::hypot(dabs[i].x - dabs[i - 1].x,
                                            dabs[i].y - dabs[i - 1].y);
            const float avgR = 0.5f * (dabs[i - 1].radius + dabs[i].radius);
            const float expected = std::max(1.2f, avgR * params.spacingRatio);
            EXPECT_NEAR(actual, expected, expected * 0.05f) << "Circle dab " << i;
        }
    }

    // Spirale échantillonnée irrégulièrement.
    {
        std::vector<BrushSample> spiral;
        const float dThetas[] = {0.07f, 0.30f, 0.10f, 0.26f, 0.14f};
        float theta = 0.0f;
        float tMs = 0.0f;
        int idx = 0;
        while (theta < 3.0f * kPi) {
            const float r = 60.0f + 25.0f * theta;
            spiral.push_back(BrushSample{
                400.0f + r * std::cos(theta),
                400.0f + r * std::sin(theta),
                tMs,
                0.8f,
                0.0f,
                0.0f,
            });
            const float dt = dThetas[idx % 5];
            theta += dt;
            tMs += dt * 120.0f;
            ++idx;
        }

        const std::vector<Dab> dabs = buildStroke(params, 2ULL, spiral.data(),
                                                  static_cast<int>(spiral.size()));
        ASSERT_GT(dabs.size(), 60u);

        for (std::size_t i = 10; i + 10 < dabs.size(); ++i) {
            const float actual = std::hypot(dabs[i].x - dabs[i - 1].x,
                                            dabs[i].y - dabs[i - 1].y);
            const float avgR = 0.5f * (dabs[i - 1].radius + dabs[i].radius);
            const float expected = std::max(1.2f, avgR * params.spacingRatio);
            EXPECT_NEAR(actual, expected, expected * 0.05f) << "Spiral dab " << i;
        }
    }
}

TEST(StrokeBuilderTest, ContinuityOnCoarseTwelvePointCircle) {
    BrushParams params = presetParams(BrushPreset::Pen);
    params.baseRadius = 10.0f;
    params.spacingRatio = 0.20f;

    std::vector<BrushSample> circle;
    constexpr int kPoints = 12;
    for (int i = 0; i <= kPoints; ++i) {
        const float theta = kTwoPi * static_cast<float>(i) / static_cast<float>(kPoints);
        circle.push_back(BrushSample{
            250.0f + 150.0f * std::cos(theta),
            250.0f + 150.0f * std::sin(theta),
            static_cast<float>(i) * 20.0f,
            0.75f,
            0.0f,
            0.0f,
        });
    }

    const std::vector<Dab> dabs = buildStroke(params, 7ULL, circle.data(),
                                              static_cast<int>(circle.size()));
    ASSERT_GT(dabs.size(), 50u);

    float maxAngleDeg = 0.0f;
    for (std::size_t i = 1; i + 1 < dabs.size(); ++i) {
        const float vx1 = dabs[i].x - dabs[i - 1].x;
        const float vy1 = dabs[i].y - dabs[i - 1].y;
        const float vx2 = dabs[i + 1].x - dabs[i].x;
        const float vy2 = dabs[i + 1].y - dabs[i].y;
        const float len1 = std::hypot(vx1, vy1);
        const float len2 = std::hypot(vx2, vy2);
        ASSERT_GT(len1, 1e-3f);
        ASSERT_GT(len2, 1e-3f);

        const float cosA = std::clamp((vx1 * vx2 + vy1 * vy2) / (len1 * len2), -1.0f, 1.0f);
        const float angleDeg = std::acos(cosA) * (180.0f / kPi);
        maxAngleDeg = std::max(maxAngleDeg, angleDeg);
        EXPECT_LE(angleDeg, 10.0f) << "Corner detected at dab " << i;
    }
    EXPECT_LT(maxAngleDeg, 10.0f);
}

TEST(StrokeBuilderTest, EndTaperMinimalRadiusNoOvershootAndIgnoresLast40msSlowdown) {
    BrushParams params = legacyPreset(BrushPreset::Pencil);
    params.baseRadius = 20.0f;
    params.taperLengthPx = 24.0f;

    // 1. Vérifier que le dernier tampon a le rayon minimal et ne dépasse pas le dernier échantillon.
    {
        const auto samples = makeStraightStroke(10.0f, 50.0f, 210.0f, 50.0f, 15, 140.0f, 0.8f);
        const std::vector<Dab> dabs = buildStroke(params, 3ULL, samples.data(),
                                                  static_cast<int>(samples.size()));
        ASSERT_GT(dabs.size(), 10u);

        const float expectedMinR = std::max(0.75f, params.baseRadius * params.minRadiusFactor * 0.45f);
        EXPECT_NEAR(dabs.back().radius, expectedMinR, 1e-4f);

        for (const Dab& d : dabs) {
            EXPECT_GE(d.x, 10.0f - 1e-4f);
            EXPECT_LE(d.x, 210.0f + 1e-4f);
            EXPECT_NEAR(d.y, 50.0f, 1e-3f);
        }
    }

    // 2. Trait qui ralentit et appuie plus fort dans ses 40 dernières ms :
    // le rayon dans les 40 dernières ms ne doit pas dépasser celui d'avant cette fenêtre.
    {
        std::vector<BrushSample> samples;
        // Phase rapide / régulière : t = 0..160 ms, x = 0..200 px, pression = 0.40
        for (int i = 0; i <= 16; ++i) {
            samples.push_back(BrushSample{
                static_cast<float>(i) * 12.5f,
                100.0f,
                static_cast<float>(i) * 10.0f,
                0.40f,
                0.0f,
                0.0f,
            });
        }
        // Décélération dans les 40 dernières ms (t = 170..200 ms) avec hausse de pression simulée.
        samples.push_back(BrushSample{205.0f, 100.0f, 170.0f, 0.65f, 0.0f, 0.0f});
        samples.push_back(BrushSample{208.0f, 100.0f, 180.0f, 0.80f, 0.0f, 0.0f});
        samples.push_back(BrushSample{210.0f, 100.0f, 190.0f, 0.92f, 0.0f, 0.0f});
        samples.push_back(BrushSample{211.0f, 100.0f, 200.0f, 1.00f, 0.0f, 0.0f});

        const std::vector<Dab> dabs = buildStroke(params, 5ULL, samples.data(),
                                                  static_cast<int>(samples.size()));
        ASSERT_GT(dabs.size(), 15u);

        // Avant x = 200 px (t <= 160 ms), la pression vaut 0.40 :
        const float factorPre = params.minRadiusFactor +
                                (params.maxRadiusFactor - params.minRadiusFactor) * 0.40f;
        const float preSlowdownRadius = params.baseRadius * factorPre;

        for (const Dab& d : dabs) {
            if (d.x > 200.0f) {
                EXPECT_LE(d.radius, preSlowdownRadius + 1e-4f);
            }
            EXPECT_LE(d.x, 211.0f + 1e-4f);
        }

        const float expectedMinR = std::max(0.75f, params.baseRadius * params.minRadiusFactor * 0.45f);
        EXPECT_NEAR(dabs.back().radius, expectedMinR, 1e-4f);
    }
}

TEST(StrokeBuilderTest, HandlesEmptySingleAndTwoSampleStrokes) {
    const BrushParams params = presetParams(BrushPreset::Eraser);

    EXPECT_TRUE(buildStroke(params, 0ULL, nullptr, 0).empty());

    const BrushSample one{42.0f, 84.0f, 0.0f, 0.6f, 0.0f, 0.5f};
    const std::vector<Dab> oneDab = buildStroke(params, 0ULL, &one, 1);
    ASSERT_EQ(oneDab.size(), 1u);
    EXPECT_FLOAT_EQ(oneDab[0].x, 42.0f);
    EXPECT_FLOAT_EQ(oneDab[0].y, 84.0f);
    EXPECT_FLOAT_EQ(oneDab[0].angle, 0.5f);

    const BrushSample two[2] = {
        {0.0f, 0.0f, 0.0f, 0.5f, 0.0f, 0.0f},
        {40.0f, 0.0f, 20.0f, 0.5f, 0.0f, 0.0f},
    };
    const std::vector<Dab> twoDabs = buildStroke(params, 0ULL, two, 2);
    ASSERT_GT(twoDabs.size(), 2u);
    for (const Dab& d : twoDabs) {
        EXPECT_GE(d.x, 0.0f - 1e-4f);
        EXPECT_LE(d.x, 40.0f + 1e-4f);
    }
}

// Attaque selon la vitesse de départ : rapide → pointe fine et longue ; lente → bout rond, jamais plus épais
// que le corps du trait (plus de « tas » au début).
TEST(StrokeBuilderTest, AttackShapeDependsOnStartSpeed) {
    auto radiusAt = [](float speedPxPerMs, float arc) {
        std::vector<BrushSample> s;
        for (int i = 0; i < 40; ++i) {
            const float t = i * 8.0f;
            s.push_back({10.0f + speedPxPerMs * t, 50.0f, t, 0.6f, 0.0f, 0.0f});
        }
        const auto dabs = buildStroke(legacyPreset(BrushPreset::Pencil), 1, s.data(), static_cast<int>(s.size()));
        float best = 0.0f, bestD = 1e9f, body = 0.0f;
        for (const Dab& d : dabs) {
            const float a = d.x - 10.0f;
            if (std::fabs(a - arc) < bestD) { bestD = std::fabs(a - arc); best = d.radius; }
            if (std::fabs(a - 0.5f * speedPxPerMs * 39 * 8.0f) < 3.0f) body = d.radius;
        }
        return std::make_pair(best, body);
    };
    const auto fast = radiusAt(2.0f, 4.0f);
    const auto slow = radiusAt(0.2f, 4.0f);
    EXPECT_LT(fast.first / fast.second, slow.first / slow.second);   // départ rapide plus pointu
    EXPECT_LT(fast.first / fast.second, 0.35f);
    // Départ lent : jamais plus épais que le corps.
    std::vector<BrushSample> s;
    for (int i = 0; i < 40; ++i) s.push_back({10.0f + 0.2f * i * 8.0f, 50.0f, i * 8.0f, 0.6f, 0.0f, 0.0f});
    const auto dabs = buildStroke(legacyPreset(BrushPreset::Pencil), 1, s.data(), static_cast<int>(s.size()));
    float maxStart = 0.0f;
    for (const Dab& d : dabs) if (d.x - 10.0f < 15.0f) maxStart = std::max(maxStart, d.radius);
    EXPECT_LE(maxStart, slow.second * 1.01f);
}

} // namespace
} // namespace esquisse
