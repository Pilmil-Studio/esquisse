#include "brush/BrushPreview.hpp"
#include "esquisse_engine.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <vector>

namespace {

int countVisiblePixels(const std::vector<std::uint8_t>& rgba) {
    int count = 0;
    for (std::size_t i = 3; i < rgba.size(); i += 4) {
        if (rgba[i] > 0) {
            ++count;
        }
    }
    return count;
}

bool isPremultiplied(const std::vector<std::uint8_t>& rgba) {
    for (std::size_t i = 0; i < rgba.size(); i += 4) {
        const std::uint8_t a = rgba[i + 3];
        if (rgba[i] > a || rgba[i + 1] > a || rgba[i + 2] > a) {
            return false;
        }
    }
    return true;
}

TEST(BrushPreviewTest, RejectsInvalidArguments) {
    std::vector<std::uint8_t> buf(240u * 64u * 4u);
    EXPECT_EQ(es_brush_render_preview(nullptr, ES_BRUSH_PENCIL, 0.f, 0xFF141413u, 1.f, nullptr, nullptr, 240, 64, nullptr),
              ES_ERR_ARGUMENT);
    EXPECT_EQ(es_brush_render_preview(nullptr, -1, 0.f, 0xFF141413u, 1.f, nullptr, nullptr, 240, 64, buf.data()),
              ES_ERR_ARGUMENT);
    EXPECT_EQ(es_brush_render_preview(nullptr, ES_BRUSH_PENCIL, 0.f, 0xFF141413u, 1.f, nullptr, nullptr, 8, 64, buf.data()),
              ES_ERR_ARGUMENT);
    EXPECT_EQ(es_brush_render_preview(nullptr, ES_BRUSH_PENCIL, 0.f, 0xFF141413u, 1.f, nullptr, nullptr, 240, 4, buf.data()),
              ES_ERR_ARGUMENT);
}

TEST(BrushPreviewTest, AllPresetsRenderDeterministicPremultipliedRgba) {
    constexpr int kW = 192;
    constexpr int kH = 48;
    std::vector<std::uint8_t> first(kW * kH * 4);
    std::vector<std::uint8_t> second(kW * kH * 4);

    for (int preset = 0; preset <= static_cast<int>(esquisse::BrushPreset::Clone); ++preset) {
        SCOPED_TRACE(preset);
        ASSERT_EQ(es_brush_render_preview(nullptr, preset, 0.f, 0xFF141413u, 0.9f, nullptr, nullptr, kW, kH, first.data()),
                  ES_OK);
        ASSERT_EQ(es_brush_render_preview(nullptr, preset, 0.f, 0xFF141413u, 0.9f, nullptr, nullptr, kW, kH, second.data()),
                  ES_OK);
        EXPECT_EQ(first, second);
        EXPECT_TRUE(isPremultiplied(first));
        EXPECT_GT(countVisiblePixels(first), 200);
    }
}

TEST(BrushPreviewTest, GrainAndHardnessAffectOutput) {
    constexpr int kW = 192;
    constexpr int kH = 48;
    std::vector<std::uint8_t> smooth(kW * kH * 4);
    std::vector<std::uint8_t> grainy(kW * kH * 4);
    std::vector<std::uint8_t> soft(kW * kH * 4);
    std::vector<std::uint8_t> hard(kW * kH * 4);

    es_brush_overrides ov{};
    ov.grain_strength = 0.0f;
    ov.hardness = 0.85f;
    ov.speed_sensitivity = -1.f;
    ov.scatter = -1.f;
    ov.tilt_response = -1.f;
    ov.fixed_aspect = -1.f;
    ov.tip_shape = -1;
    ov.wetness = -1.f;
    ASSERT_EQ(es_brush_render_preview(nullptr, ES_BRUSH_BRUSH, 0.f, 0xFF141413u, 1.f, &ov, nullptr, kW, kH, smooth.data()),
              ES_OK);

    ov.grain_strength = 0.95f;
    ASSERT_EQ(es_brush_render_preview(nullptr, ES_BRUSH_BRUSH, 0.f, 0xFF141413u, 1.f, &ov, nullptr, kW, kH, grainy.data()),
              ES_OK);
    EXPECT_NE(smooth, grainy);

    ov.grain_strength = 0.0f;
    ov.hardness = 0.10f;
    ASSERT_EQ(es_brush_render_preview(nullptr, ES_BRUSH_BRUSH, 0.f, 0xFF141413u, 1.f, &ov, nullptr, kW, kH, soft.data()),
              ES_OK);

    ov.hardness = 0.98f;
    ASSERT_EQ(es_brush_render_preview(nullptr, ES_BRUSH_BRUSH, 0.f, 0xFF141413u, 1.f, &ov, nullptr, kW, kH, hard.data()),
              ES_OK);
    EXPECT_NE(soft, hard);
}

TEST(BrushPreviewTest, StartAndEndStylesAffectOutput) {
    constexpr int kW = 192;
    constexpr int kH = 48;
    std::vector<std::uint8_t> round(kW * kH * 4);
    std::vector<std::uint8_t> styled(kW * kH * 4);
    esquisse::BrushPreviewRequest req{};
    req.outWidth = kW;
    req.outHeight = kH;
    req.params.startStyle = esquisse::EdgeStyle::Round;
    req.params.endStyle = esquisse::EdgeStyle::Round;
    ASSERT_TRUE(esquisse::renderBrushPreview(req, round.data()));
    ASSERT_GT(countVisiblePixels(round), 200);

    req.params.startStyle = esquisse::EdgeStyle::Tapered;
    ASSERT_TRUE(esquisse::renderBrushPreview(req, styled.data()));
    EXPECT_NE(round, styled);

    req.params.startStyle = esquisse::EdgeStyle::Round;
    req.params.endStyle = esquisse::EdgeStyle::Tapered;
    ASSERT_TRUE(esquisse::renderBrushPreview(req, styled.data()));
    EXPECT_NE(round, styled);
}

TEST(BrushPreviewTest, ColorJitterProducesColorVariation) {
    constexpr int kW = 192;
    constexpr int kH = 48;
    std::vector<std::uint8_t> plain(kW * kH * 4);
    std::vector<std::uint8_t> jittered(kW * kH * 4);

    ASSERT_EQ(es_brush_render_preview(nullptr, ES_BRUSH_MARKER, 0.f, 0xFFD94A38u, 1.f, nullptr, nullptr, kW, kH, plain.data()),
              ES_OK);

    es_brush_dynamics dyn{};
    dyn.struct_size = sizeof(es_brush_dynamics);
    dyn.spacing_ratio = -1.f;
    dyn.angle_jitter = -1.f;
    dyn.dwell_boost = -1.f;
    dyn.grain_anchor = -1;
    dyn.hue_jitter = 0.7f;
    dyn.sat_jitter = 0.3f;
    dyn.light_jitter = 0.2f;
    dyn.dual_tip_shape = -1;
    dyn.dual_tip_scale = 1.f;
    dyn.pressure_gamma = 1.f;
    dyn.bitmap_tip_id = -1;

    ASSERT_EQ(es_brush_render_preview(nullptr, ES_BRUSH_MARKER, 0.f, 0xFFD94A38u, 1.f, nullptr, &dyn, kW, kH, jittered.data()),
              ES_OK);
    EXPECT_NE(plain, jittered);
    EXPECT_TRUE(isPremultiplied(jittered));
}

} // namespace
