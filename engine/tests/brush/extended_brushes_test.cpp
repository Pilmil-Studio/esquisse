#include "brush/BrushParams.hpp"
#include "brush/StrokeBuilder.hpp"
#include "core/RecordCodec.hpp"
#include "render_cpu/CpuRenderBackend.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <vector>

namespace esquisse {
namespace {

TEST(ExtendedBrushesTest, AllNewPresetsHaveValidParams) {
    const BrushPreset presets[] = {
        BrushPreset::Charcoal,
        BrushPreset::BrushPen,
        BrushPreset::Gouache,
        BrushPreset::Airbrush,
        BrushPreset::GPen,
        BrushPreset::MechanicalPencil,
        BrushPreset::Calligraphy,
        BrushPreset::KneadedEraser,
        BrushPreset::Splatter,
    };
    for (BrushPreset p : presets) {
        const BrushParams bp = presetParams(p);
        EXPECT_GT(bp.spacingRatio, 0.0f);
        EXPECT_GE(bp.hardness, 0.0f);
        EXPECT_LE(bp.hardness, 1.0f);
        EXPECT_GE(bp.grainStrength, 0.0f);
        EXPECT_LE(bp.grainStrength, 1.0f);
        EXPECT_GT(bp.fixedAspect, 0.0f);
        EXPECT_LE(bp.fixedAspect, 1.0f);
    }
    EXPECT_TRUE(presetParams(BrushPreset::KneadedEraser).erase);
    EXPECT_EQ(presetParams(BrushPreset::Charcoal).grainAnchor, GrainAnchor::Canvas);
    EXPECT_LT(presetParams(BrushPreset::Calligraphy).fixedAspect, 0.5f);
    EXPECT_GT(presetParams(BrushPreset::Gouache).mixRatio, 0.0f);
}

TEST(ExtendedBrushesTest, CalligraphyEmitsEllipticalDabs) {
    BrushParams bp = presetParams(BrushPreset::Calligraphy);
    bp.baseRadius = 12.0f;
    const BrushSample samples[] = {
        {10.0f, 20.0f, 0.0f, 0.8f, 0.0f, 0.0f},
        {40.0f, 20.0f, 20.0f, 0.8f, 0.0f, 0.0f},
        {70.0f, 20.0f, 40.0f, 0.8f, 0.0f, 0.0f},
    };
    const std::vector<Dab> dabs = buildStroke(bp, 42u, samples, 3);
    ASSERT_FALSE(dabs.empty());
    for (const Dab& d : dabs) {
        EXPECT_NEAR(d.aspect, bp.fixedAspect, 1e-4f);
        EXPECT_NEAR(d.angle, bp.fixedAngle, 1e-4f);
    }
}

TEST(ExtendedBrushesTest, InkAndGPenHaveHighWidthRatio) {
    for (BrushPreset p : {BrushPreset::BrushPen, BrushPreset::GPen}) {
        BrushParams bp = presetParams(p);
        bp.baseRadius = 16.0f;
        const BrushSample samples[] = {
            {10.0f, 50.0f, 0.0f, 0.1f, 0.0f, 0.0f},
            {50.0f, 50.0f, 10.0f, 0.1f, 0.0f, 0.0f},
            {90.0f, 50.0f, 80.0f, 1.0f, 0.0f, 0.0f},
            {130.0f, 50.0f, 160.0f, 1.0f, 0.0f, 0.0f},
        };
        const std::vector<Dab> dabs = buildStroke(bp, 7u, samples, 4);
        ASSERT_FALSE(dabs.empty());
        float minR = dabs.front().radius;
        float maxR = dabs.front().radius;
        for (const Dab& d : dabs) {
            minR = std::min(minR, d.radius);
            maxR = std::max(maxR, d.radius);
        }
        EXPECT_GT(maxR / std::max(0.01f, minR), 4.0f);
    }
}

TEST(ExtendedBrushesTest, CharcoalCanvasGrainCorrelatesAcrossTwoStrokes) {
    CpuRenderBackend backend;
    ASSERT_TRUE(backend.init(128, 128));

    BrushParams bp = presetParams(BrushPreset::Charcoal);
    bp.baseRadius = 18.0f;
    StrokeStyle style;
    style.rgba = 0xFF000000u;
    style.opacity = 1.0f;
    style.hardness = bp.hardness;
    style.grainStrength = bp.grainStrength;
    style.grainAnchor = bp.grainAnchor;

    const Dab dab{64.0f, 64.0f, 18.0f, 0.7f, 0.0f, 1.0f};
    backend.beginStroke(style);
    backend.stampWet(&dab, 1);
    backend.commitWet(CanvasRect{0, 0, 128, 128});

    std::vector<std::uint8_t> tile1(256u * 256u * 4u, 0);
    // Readback from CpuRenderBackend via composite or active tile:
    // Use a second backend to compare identical canvas-anchored grain at same position.
    CpuRenderBackend backend2;
    ASSERT_TRUE(backend2.init(128, 128));
    backend2.beginStroke(style);
    backend2.stampWet(&dab, 1);
    backend2.commitWet(CanvasRect{0, 0, 128, 128});

    // Verify both backends produce non-uniform (grainy) and identical alpha at (64,64).
    const auto& out1 = backend.active();
    const auto& out2 = backend2.active();
    EXPECT_EQ(out1, out2);

    // Check variance in the interior of the dab (non-flat due to canvas grain).
    std::uint8_t minA = 255;
    std::uint8_t maxA = 0;
    for (int y = 56; y <= 72; ++y) {
        for (int x = 56; x <= 72; ++x) {
            const std::uint8_t a = out1[(static_cast<std::size_t>(y) * 128u + static_cast<std::size_t>(x)) * 4u + 3u];
            minA = std::min(minA, a);
            maxA = std::max(maxA, a);
        }
    }
    EXPECT_GT(maxA - minA, 10);
}

TEST(ExtendedBrushesTest, AirbrushAccumulatesMonotonically) {
    CpuRenderBackend backend;
    ASSERT_TRUE(backend.init(64, 64));

    BrushParams bp = presetParams(BrushPreset::Airbrush);
    StrokeStyle style;
    style.rgba = 0xFF000000u;
    style.opacity = 1.0f;
    style.hardness = bp.hardness;

    const Dab dab{32.0f, 32.0f, 16.0f, 0.10f, 0.0f, 1.0f};
    std::uint8_t prevAlpha = 0;
    for (int pass = 0; pass < 4; ++pass) {
        backend.beginStroke(style);
        backend.stampWet(&dab, 1);
        backend.commitWet(CanvasRect{0, 0, 64, 64});
        const std::uint8_t alpha = backend.active()[(32u * 64u + 32u) * 4u + 3u];
        EXPECT_GT(alpha, prevAlpha);
        prevAlpha = alpha;
    }
}

TEST(ExtendedBrushesTest, RecordCodecRoundtripExtendedStrokeBegin) {
    StrokeBeginPayload in{};
    in.layerId = 3;
    in.preset = static_cast<std::uint8_t>(BrushPreset::Gouache);
    in.color = 0xFF336699u;
    in.opacity = 0.92f;
    in.seed = 123456789ull;
    in.params = presetParams(BrushPreset::Gouache);
    in.params.baseRadius = 24.0f;
    in.params.fixedAspect = 0.45f;
    in.params.fixedAngle = 0.5f;

    const std::vector<std::uint8_t> encoded = encodeStrokeBegin(in);
    StrokeBeginPayload out{};
    ASSERT_TRUE(decodeStrokeBegin(encoded, out));
    EXPECT_EQ(out.params.grainAnchor, GrainAnchor::Canvas);
    EXPECT_NEAR(out.params.fixedAspect, 0.45f, 1e-5f);
    EXPECT_NEAR(out.params.fixedAngle, 0.5f, 1e-5f);
    EXPECT_NEAR(out.params.mixRatio, in.params.mixRatio, 1e-5f);
}

} // namespace
} // namespace esquisse
