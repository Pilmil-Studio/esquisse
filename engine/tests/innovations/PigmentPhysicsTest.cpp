#include <gtest/gtest.h>
#include "innovations/PigmentPhysics.hpp"

#include <array>
#include <vector>

namespace esquisse {
namespace {

TEST(PigmentPhysicsTest, SpectralBlueAndYellowProducesLuminousGreen) {
    // Bleu + Jaune -> vert (G supérieur à R et B)
    std::uint32_t mixed = SpectralMix::mixRgba(0xFF0044DDu, 0xFFFFDD00u, 0.5f);
    int r = (mixed >> 16) & 0xFF;
    int g = (mixed >> 8) & 0xFF;
    int b = mixed & 0xFF;
    EXPECT_GT(g, r);
    EXPECT_GT(g, b);
    EXPECT_GT(g, 110);
}

TEST(PigmentPhysicsTest, KneadedEraserLiftsPeaksBeforeValleys) {
    std::uint8_t peak = ActivePaper::kneadedErase(200, 0.95f, 0.35f);
    std::uint8_t valley = ActivePaper::kneadedErase(200, 0.05f, 0.35f);
    EXPECT_LT(peak, valley);
}

TEST(PigmentPhysicsTest, DryAccumulationAndScratchMode) {
    std::uint8_t first = DryAccumulation::applyPass(0, 0.6f, 100, 0.8f, false);
    std::uint8_t second = DryAccumulation::applyPass(first, 0.6f, 600, 0.8f, false);
    std::uint8_t scratched = DryAccumulation::applyPass(second, 0.7f, 100, 0.9f, true);
    EXPECT_GT(second, first);
    EXPECT_LT(scratched, second);
}

TEST(PigmentPhysicsTest, ImpastoTileElidesUniformAndShadesRelief) {
    ImpastoTile tile;
    EXPECT_TRUE(tile.isUniform());
    EXPECT_EQ(tile.heapBytes(), 0u);
    tile.set(10, 20, 180);
    EXPECT_FALSE(tile.isUniform());
    EXPECT_EQ(tile.heapBytes(), 256u * 256u);
    EXPECT_EQ(tile.get(10, 20), 180);

    std::vector<std::uint8_t> rgba(16 * 16 * 4, 128);
    for (int i = 0; i < 16 * 16; ++i) rgba[i * 4 + 3] = 255;
    std::vector<std::uint8_t> heights(16 * 16, 0);
    for (int y = 4; y < 12; ++y) {
        for (int x = 4; x < 12; ++x) heights[y * 16 + x] = 220;
    }
    ImpastoLighting::shadeBuffer(rgba.data(), heights.data(), 16, 16, 0.5f, 0.6f, 1.0f);
    // Le bord gauche éclairé diffère du bord droit ombré
    EXPECT_NE(rgba[(8 * 16 + 4) * 4], rgba[(8 * 16 + 11) * 4]);
}

} // namespace
} // namespace esquisse
