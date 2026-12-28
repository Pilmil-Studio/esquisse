#include <gtest/gtest.h>
#include "innovations/PcStudioTools.hpp"

#include <cmath>
#include <vector>

namespace esquisse {
namespace {

TEST(PcStudioToolsTest, InkIntersectionEraserTrimsOverhangOnly) {
    std::vector<InkPolyline> strokes = {
        {{0.0f, 10.0f, 1.0f}, {20.0f, 10.0f, 1.0f}},
        {{10.0f, 0.0f, 1.0f}, {10.0f, 20.0f, 1.0f}},
    };
    ASSERT_TRUE(InkIntersectionEraser::eraseTailToNearestIntersection(strokes, 18.0f, 10.0f, 3.0f));
    EXPECT_NEAR(strokes[0].back().x, 10.0f, 1e-3f);
    EXPECT_NEAR(strokes[0].front().x, 0.0f, 1e-3f);
}

TEST(PcStudioToolsTest, ParallelRulerAndLiftOffTaper) {
    InkPoint snapped = RulerConstraints::snapParallel({10.0f, 7.0f, 0.8f}, 0.0f, 0.0f, 0.0f);
    EXPECT_NEAR(snapped.x, 10.0f, 1e-4f);
    EXPECT_NEAR(snapped.y, 0.0f, 1e-4f);

    // Foyer à l'origine, trait commencé sur la diagonale : le point y est ramené.
    InkPoint radial = RulerConstraints::snapRadial({10.0f, 6.0f, 0.8f}, 0.0f, 0.0f, 3.0f, 3.0f);
    EXPECT_NEAR(radial.x, 8.0f, 1e-4f);
    EXPECT_NEAR(radial.y, 8.0f, 1e-4f);

    std::vector<InkPoint> pts(6, {0.0f, 0.0f, 0.8f});
    LiftOffTaper::applyTailTaper(pts, 3, 0.1f);
    EXPECT_FLOAT_EQ(pts[0].pressure, 0.8f);
    EXPECT_LT(pts[5].pressure, pts[4].pressure);
    EXPECT_NEAR(pts[5].pressure, 0.08f, 1e-4f);
}

TEST(PcStudioToolsTest, ShadingAssistCastsDirectionalShadow) {
    std::vector<std::uint8_t> lineart(16 * 16 * 4, 0);
    // Ligne verticale d'encrage en x = 8
    for (int y = 2; y < 14; ++y) {
        lineart[(y * 16 + 8) * 4 + 3] = 255;
    }
    auto shadow = ShadingAssist::computeShadowPass(lineart.data(), 16, 16, 1.0f, 0.0f, 0x80203040u, 5);
    ASSERT_EQ(shadow.size(), lineart.size());
    // Côté gauche (ombre portée) > 0, côté droit (face à la lumière) = 0
    EXPECT_GT(shadow[(8 * 16 + 6) * 4 + 3], 0);
    EXPECT_EQ(shadow[(8 * 16 + 10) * 4 + 3], 0);
}

} // namespace
} // namespace esquisse
