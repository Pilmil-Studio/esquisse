#include <gtest/gtest.h>
#include "innovations/PigmentPhysics.hpp"

#include <algorithm>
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

TEST(PigmentPhysicsTest, ImpastoLightingKeepsFlatSurfacesAndPremultipliedPixels) {
    constexpr int kWindow = ImpastoLighting::kWindow;
    constexpr int kSide = ImpastoLighting::kSide;
    std::vector<std::uint8_t> window(kWindow * kWindow, 200);
    std::vector<std::int16_t> k(kSide * kSide, 1);
    ImpastoLighting::factors(window.data(), k.data());
    for (const std::int16_t v : k) ASSERT_EQ(v, 0);   // plat : rien ne change

    // Plateau : bord gauche éclairé, bord droit ombré.
    std::fill(window.begin(), window.end(), 0);
    for (int y = 64; y < 192; ++y) {
        for (int x = 64; x < 192; ++x) window[y * kWindow + x] = 220;
    }
    ImpastoLighting::factors(window.data(), k.data());
    EXPECT_GT(k[128 * kSide + 63], 0);
    EXPECT_LT(k[128 * kSide + 190], 0);

    // Pixels semi-transparents : l'alpha reste, aucune couleur ne le dépasse.
    std::vector<std::uint8_t> rgba(kSide * kSide * 4);
    for (int p = 0; p < kSide * kSide; ++p) {
        rgba[p * 4] = 100;
        rgba[p * 4 + 1] = 10;
        rgba[p * 4 + 2] = 0;
        rgba[p * 4 + 3] = 100;
    }
    ImpastoLighting::shade(rgba.data(), k.data(), 0, kSide * kSide);
    for (int p = 0; p < kSide * kSide; ++p) {
        ASSERT_EQ(rgba[p * 4 + 3], 100);
        for (int c = 0; c < 3; ++c) ASSERT_LE(rgba[p * 4 + c], 100);
    }
}

} // namespace
} // namespace esquisse
