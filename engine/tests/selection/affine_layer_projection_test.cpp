#include <gtest/gtest.h>

#include "selection/AffineLayerProjection.hpp"

namespace esquisse {
namespace {

class SinglePixel final : public LiftedSource {
    void readRegion(int x, int y, int width, int height, std::uint8_t* output) override {
        for (int row = 0; row < height; ++row) {
            for (int column = 0; column < width; ++column) {
                const auto color = x + column == 0 && y + row == 0 ? 255 : 0;
                *output++ = static_cast<std::uint8_t>(color);
                *output++ = 0;
                *output++ = 0;
                *output++ = static_cast<std::uint8_t>(color);
            }
        }
    }
};

TEST(AffineLayerProjection, ReprojectsFromTheSameSourceAfterAnEdit) {
    SinglePixel source;
    Affine move;
    move.tx = 256;
    AffineLayerProjection first(move, {0, 0, 1, 1}, source);
    ASSERT_TRUE(first.valid());
    EXPECT_EQ(first.bounds().x0, 256);

    std::array<std::uint8_t, 8> output{};
    ASSERT_TRUE(first.renderTileRegion({255, 0, 257, 1}, output.data()));
    EXPECT_EQ(output[3], 0);
    EXPECT_EQ(output[7], 255);

    move.tx = 255;
    AffineLayerProjection edited(move, {0, 0, 1, 1}, source);
    ASSERT_TRUE(edited.renderTileRegion({255, 0, 257, 1}, output.data()));
    EXPECT_EQ(output[3], 255);
    EXPECT_EQ(output[7], 0);
}

} // namespace
} // namespace esquisse
