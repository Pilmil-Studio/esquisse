#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

#include "brush/BrushParams.hpp"
#include "brush/StrokeBuilder.hpp"
#include "core/RecordCodec.hpp"
#include "input/ShadingStage.hpp"
#include "render_cpu/CpuRenderBackend.hpp"
#include "render_cpu/PixelMath.hpp"

namespace esquisse {
namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kTilt60 = 1.0471976f;

float wrapPi(float a) {
    while (a > kPi) a -= 2.0f * kPi;
    while (a <= -kPi) a += 2.0f * kPi;
    return a;
}

// Tampon isolé du Crayon (pression 1) avec l'inclinaison et l'azimut donnés.
Dab pencilDab(float tilt, float azimuth) {
    const BrushParams params = presetParams(BrushPreset::Pencil);
    const BrushSample s{64.0f, 64.0f, 0.0f, 1.0f, tilt, azimuth};
    const std::vector<Dab> dabs = buildStroke(params, 1ULL, &s, 1);
    EXPECT_EQ(dabs.size(), 1u);
    return dabs.empty() ? Dab{} : dabs[0];
}

struct Footprint {
    int widthX = 0;       // pixels couverts sur la ligne du centre, axe x
    int widthY = 0;       // pixels couverts sur la colonne du centre, axe y
    std::uint8_t center = 0;
};

Footprint stampAndMeasure(const Dab& dab) {
    CpuRenderBackend rb;
    EXPECT_TRUE(rb.init(128, 128));
    StrokeStyle style{};
    style.rgba = 0xFF000000u;
    style.opacity = 1.0f;
    style.hardness = presetParams(BrushPreset::Pencil).hardness;
    rb.beginStroke(style);
    rb.stampWet(&dab, 1);
    Footprint f;
    for (int i = 0; i < 128; ++i) {
        if (rb.wetByte(64u * 128u + static_cast<std::size_t>(i)) > 0) ++f.widthX;
        if (rb.wetByte(static_cast<std::size_t>(i) * 128u + 64u) > 0) ++f.widthY;
    }
    f.center = rb.wetByte(64u * 128u + 64u);
    return f;
}

std::vector<BrushSample> lineSamples(float tilt, float orientation) {
    std::vector<BrushSample> v;
    for (int i = 0; i < 24; ++i) {
        v.push_back(BrushSample{10.0f + 3.0f * static_cast<float>(i), 40.0f + 0.2f * static_cast<float>(i),
                                8.0f * static_cast<float>(i), 0.3f + 0.02f * static_cast<float>(i), tilt, orientation});
    }
    return v;
}

} // namespace

// --- Tampon elliptique ----------------------------------------------------------------------------------------------

TEST(TiltEllipseTest, RoundDabIgnoresAngleAndMatchesRadialFormula) {
    const Dab base{40.3f, 41.7f, 9.0f, 0.8f, 0.0f};
    Dab rotated = base;
    rotated.angle = 1.234f; // aspect = 1 : l'angle ne sert qu'au grain, jamais à la forme

    CpuRenderBackend a;
    CpuRenderBackend b;
    ASSERT_TRUE(a.init(96, 96));
    ASSERT_TRUE(b.init(96, 96));
    StrokeStyle style{};
    style.opacity = 1.0f;
    style.hardness = 0.45f;
    a.beginStroke(style);
    b.beginStroke(style);
    a.stampWet(&base, 1);
    b.stampWet(&rotated, 1);
    for (int y = 0; y < 96; ++y) {
        for (int x = 0; x < 96; ++x) {
            const float dx = static_cast<float>(x) + 0.5f - base.x;
            const float dy = static_cast<float>(y) + 0.5f - base.y;
            const float cov = pixel_math::dabCoverage(std::sqrt(dx * dx + dy * dy), base.radius, style.hardness);
            const std::uint8_t expected = pixel_math::wetToByte(pixel_math::floatToU16(cov * base.flow));
            const std::size_t idx = static_cast<std::size_t>(y) * 96u + static_cast<std::size_t>(x);
            ASSERT_EQ(a.wetByte(idx), expected) << x << "," << y;
            ASSERT_EQ(b.wetByte(idx), expected) << x << "," << y;
        }
    }
}

TEST(TiltEllipseTest, EllipseIsElongatedAlongItsAngle) {
    Dab d{64.5f, 64.5f, 20.0f, 1.0f, 0.0f, 0.4f};
    d.angle = 0.0f;
    const Footprint h = stampAndMeasure(d);
    EXPECT_GT(h.widthX, 2 * h.widthY - 6);
    d.angle = 0.5f * kPi;
    const Footprint v = stampAndMeasure(d);
    EXPECT_GT(v.widthY, 2 * v.widthX - 6);
}

// --- Réponse à l'inclinaison --------------------------------------------------------------------------------------

TEST(TiltResponseTest, PresetsUseDecidedResponses) {
    EXPECT_FLOAT_EQ(presetParams(BrushPreset::Pencil).tiltResponse, 0.8f);
    EXPECT_FLOAT_EQ(presetParams(BrushPreset::Soft).tiltResponse, 0.6f);
    EXPECT_FLOAT_EQ(presetParams(BrushPreset::Smudge).tiltResponse, 0.5f);
    for (BrushPreset p : {BrushPreset::Pen, BrushPreset::Brush, BrushPreset::Eraser, BrushPreset::Marker,
                          BrushPreset::Watercolor}) {
        EXPECT_FLOAT_EQ(presetParams(p).tiltResponse, 0.0f) << static_cast<int>(p);
    }
}

TEST(TiltResponseTest, PencilTilt60StretchesAlongAzimuthAndDepositsLess) {
    const Dab upright = pencilDab(0.0f, 0.0f);
    const Dab tilted = pencilDab(kTilt60, 0.0f);

    EXPECT_FLOAT_EQ(upright.aspect, 1.0f);
    const float k = 1.0f + 1.5f * 0.8f * std::sin(kTilt60);
    EXPECT_NEAR(tilted.radius, upright.radius * k, 1e-3f);
    EXPECT_NEAR(tilted.aspect, 1.0f / k, 1e-4f);
    EXPECT_NEAR(tilted.flow, upright.flow * (1.0f - 0.45f * 0.8f * std::sin(kTilt60)), 1e-4f);
    EXPECT_NEAR(tilted.angle, 0.0f, 1e-6f);

    const Footprint fu = stampAndMeasure(upright);
    const Footprint ft = stampAndMeasure(tilted);
    EXPECT_GT(static_cast<float>(ft.widthX), 1.5f * static_cast<float>(ft.widthY)); // allongé dans l'axe de l'azimut
    EXPECT_LT(ft.center, fu.center);                                                // moins couvrant
    EXPECT_NEAR(static_cast<float>(fu.widthX), static_cast<float>(fu.widthY), 2.0f); // sans inclinaison : rond

    // Azimut vertical : l'allongement suit.
    const Footprint fv = stampAndMeasure(pencilDab(kTilt60, 0.5f * kPi));
    EXPECT_GT(static_cast<float>(fv.widthY), 1.5f * static_cast<float>(fv.widthX));
}

TEST(TiltResponseTest, ZeroResponseBrushIsUnchangedWithOrWithoutTilt) {
    const BrushParams pen = presetParams(BrushPreset::Pen);
    ASSERT_FLOAT_EQ(pen.tiltResponse, 0.0f);
    const auto flat = lineSamples(0.0f, 0.0f);
    const auto tilted = lineSamples(kTilt60, 1.0f);
    const auto a = buildStroke(pen, 5ULL, flat.data(), static_cast<int>(flat.size()));
    const auto b = buildStroke(pen, 5ULL, tilted.data(), static_cast<int>(tilted.size()));
    ASSERT_EQ(a.size(), b.size());
    ASSERT_FALSE(a.empty());
    for (std::size_t i = 0; i < a.size(); ++i) {
        EXPECT_EQ(a[i].x, b[i].x);
        EXPECT_EQ(a[i].y, b[i].y);
        EXPECT_EQ(a[i].radius, b[i].radius);
        EXPECT_EQ(a[i].flow, b[i].flow);
        EXPECT_EQ(a[i].aspect, 1.0f);
        EXPECT_EQ(b[i].aspect, 1.0f);
    }
}

TEST(TiltResponseTest, ResponsiveBrushWithoutTiltIsUnchanged) {
    // Crayon sans inclinaison : mêmes tampons qu'avec tiltResponse = 0.
    BrushParams pencil = presetParams(BrushPreset::Pencil);
    BrushParams noResponse = pencil;
    noResponse.tiltResponse = 0.0f;
    const auto s = lineSamples(0.0f, 0.0f);
    const auto a = buildStroke(pencil, 9ULL, s.data(), static_cast<int>(s.size()));
    const auto b = buildStroke(noResponse, 9ULL, s.data(), static_cast<int>(s.size()));
    ASSERT_EQ(a.size(), b.size());
    for (std::size_t i = 0; i < a.size(); ++i) {
        EXPECT_EQ(a[i].radius, b[i].radius);
        EXPECT_EQ(a[i].flow, b[i].flow);
        EXPECT_EQ(a[i].aspect, 1.0f);
    }
}

TEST(TiltResponseTest, StrokeBeginV5RoundTripsAndV4DecodesWithoutResponse) {
    StrokeBeginPayload in{};
    in.params = presetParams(BrushPreset::Pencil);
    auto bytes = encodeStrokeBegin(in);
    ASSERT_EQ(bytes[0], 5u);
    StrokeBeginPayload out{};
    ASSERT_TRUE(decodeStrokeBegin(bytes, out));
    EXPECT_FLOAT_EQ(out.params.tiltResponse, 0.8f);

    // Charge v4 (sans la réponse à l'inclinaison) : tiltResponse = 0, le reste est lu comme avant.
    std::vector<std::uint8_t> v4(bytes.begin(), bytes.end() - 4);
    v4[0] = 4;
    StrokeBeginPayload old{};
    ASSERT_TRUE(decodeStrokeBegin(v4, old));
    EXPECT_FLOAT_EQ(old.params.tiltResponse, 0.0f);
    EXPECT_EQ(old.params.startStyle, in.params.startStyle);
    EXPECT_EQ(old.params.endStyle, in.params.endStyle);
    EXPECT_FLOAT_EQ(old.params.baseRadius, in.params.baseRadius);

    // Une charge v5 tronquée est refusée.
    std::vector<std::uint8_t> truncated(bytes.begin(), bytes.end() - 4);
    EXPECT_FALSE(decodeStrokeBegin(truncated, old));
}

// --- Azimut simulé --------------------------------------------------------------------------------------------------

TEST(ShadingStageTest, StraightHorizontalStrokeHasStableAzimuth) {
    ShadingStage stage;
    stage.setOptions(true, 1.05f);
    stage.beginStroke();
    std::vector<StrokeSample> v;
    for (int i = 0; i < 200; ++i) {
        v.push_back(StrokeSample{10.0f + 2.0f * static_cast<float>(i), 100.0f, 8.0f * static_cast<float>(i), 0.7f, 0.0f, 0.0f});
    }
    stage.apply(v);
    double sum = 0.0;
    for (const auto& s : v) {
        EXPECT_FLOAT_EQ(s.tilt, 1.05f);
        sum += s.orientation;
    }
    const double mean = sum / static_cast<double>(v.size());
    double var = 0.0;
    for (const auto& s : v) {
        var += (s.orientation - mean) * (s.orientation - mean);
    }
    EXPECT_LT(std::sqrt(var / static_cast<double>(v.size())), 0.05);
    EXPECT_NEAR(mean, 0.5 * kPi, 0.05); // tangente (0) + 90°
}

TEST(ShadingStageTest, OnePixelJitterDoesNotRotateTheAzimuth) {
    ShadingStage stage;
    stage.setOptions(true, 1.05f);
    stage.beginStroke();
    std::vector<StrokeSample> v;
    for (int i = 0; i < 200; ++i) {
        const float jitter = (i % 2 == 0) ? -1.0f : 1.0f;
        v.push_back(StrokeSample{10.0f + 2.0f * static_cast<float>(i), 100.0f + jitter, 8.0f * static_cast<float>(i), 0.7f, 0.0f, 0.0f});
    }
    stage.apply(v);
    for (std::size_t i = 0; i < v.size(); ++i) {
        EXPECT_LT(std::fabs(v[i].orientation - 0.5f * kPi), 0.2f) << i;
        if (i > 0) {
            EXPECT_LT(std::fabs(v[i].orientation - v[i - 1].orientation), 0.2f) << i;
        }
    }
}

TEST(ShadingStageTest, AzimuthCrossesMinusPiPiWithoutJump) {
    ShadingStage stage;
    stage.setOptions(true, 1.05f);
    stage.beginStroke();
    // Trait descendant (tangente ≈ +90°, donc azimut ≈ ±180°) qui serpente de part et d'autre.
    std::vector<StrokeSample> v;
    for (int i = 0; i < 400; ++i) {
        const float x = 100.0f + 20.0f * std::sin(0.05f * static_cast<float>(i));
        const float y = 10.0f + 2.0f * static_cast<float>(i);
        v.push_back(StrokeSample{x, y, 8.0f * static_cast<float>(i), 0.7f, 0.0f, 0.0f});
    }
    stage.apply(v);
    bool sawPositive = false;
    bool sawNegative = false;
    for (std::size_t i = 1; i < v.size(); ++i) {
        EXPECT_LT(std::fabs(wrapPi(v[i].orientation - v[i - 1].orientation)), 0.1f) << i;
        EXPECT_GT(std::fabs(v[i].orientation), 2.4f) << i;
        sawPositive = sawPositive || v[i].orientation > 0.0f;
        sawNegative = sawNegative || v[i].orientation < 0.0f;
    }
    EXPECT_TRUE(sawPositive);
    EXPECT_TRUE(sawNegative);
}

TEST(ShadingStageTest, AzimuthIsFrozenWhenAlmostStill) {
    ShadingStage stage;
    stage.setOptions(true, 1.05f);
    stage.beginStroke();
    std::vector<StrokeSample> v;
    for (int i = 0; i < 40; ++i) {
        v.push_back(StrokeSample{10.0f + 2.0f * static_cast<float>(i), 100.0f, 8.0f * static_cast<float>(i), 0.7f, 0.0f, 0.0f});
    }
    stage.apply(v);
    const float before = stage.azimuth();
    // Dérive verticale très lente (0,6 px en 400 ms = 1,5 px/s) : l'azimut ne doit pas bouger.
    std::vector<StrokeSample> drift;
    for (int i = 1; i <= 10; ++i) {
        drift.push_back(StrokeSample{88.0f, 100.0f + 0.6f * static_cast<float>(i), 312.0f + 400.0f * static_cast<float>(i), 0.7f, 0.0f, 0.0f});
    }
    stage.apply(drift);
    for (const auto& s : drift) {
        EXPECT_FLOAT_EQ(s.orientation, before);
    }
}

TEST(ShadingStageTest, RealTiltIsLeftUntouchedAndOffIsANoOp) {
    ShadingStage stage;
    stage.setOptions(true, 1.05f);
    stage.beginStroke();
    std::vector<StrokeSample> pen;
    for (int i = 0; i < 30; ++i) {
        pen.push_back(StrokeSample{10.0f + 2.0f * static_cast<float>(i), 50.0f, 8.0f * static_cast<float>(i), 0.7f, 0.4f, 2.0f});
    }
    const auto ref = pen;
    stage.apply(pen);
    for (std::size_t i = 0; i < pen.size(); ++i) {
        EXPECT_EQ(pen[i].tilt, ref[i].tilt);
        EXPECT_EQ(pen[i].orientation, ref[i].orientation);
    }

    ShadingStage off;
    off.setOptions(false, 1.05f);
    off.beginStroke();
    std::vector<StrokeSample> finger;
    for (int i = 0; i < 30; ++i) {
        finger.push_back(StrokeSample{10.0f + 2.0f * static_cast<float>(i), 50.0f, 8.0f * static_cast<float>(i), 0.7f, 0.0f, 0.0f});
    }
    off.apply(finger);
    for (const auto& s : finger) {
        EXPECT_EQ(s.tilt, 0.0f);
        EXPECT_EQ(s.orientation, 0.0f);
    }
}

} // namespace esquisse
