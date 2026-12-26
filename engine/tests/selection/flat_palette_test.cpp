#include <gtest/gtest.h>

#include "selection/FlatPalette.hpp"

namespace esquisse {
namespace {

TEST(FlatPalette, RecolorsEveryMatchingIndexAndPreservesTransparency) {
    FlatPalette palette;
    const std::array<std::uint8_t, 4> labels{0, 1, 2, 1};
    std::array<std::uint8_t, 16> pixels{};

    EXPECT_FALSE(palette.setColor(0, 0xFFFFFFFF));
    ASSERT_TRUE(palette.setColor(1, 0xFF00FF00));
    ASSERT_TRUE(palette.setColor(2, 0xFFFF0000));
    ASSERT_TRUE(palette.setColor(1, 0x800000FF));
    EXPECT_FALSE(palette.setColor(1, 0x800000FF));
    palette.render(labels.data(), labels.size(), pixels.data());

    const std::array<std::uint8_t, 16> expected{
        0, 0, 0, 0, 0, 0, 128, 128, 255, 0, 0, 255, 0, 0, 128, 128,
    };
    EXPECT_EQ(pixels, expected);
    EXPECT_TRUE(FlatPalette::uses(labels.data(), labels.size(), 1));
    EXPECT_FALSE(FlatPalette::uses(labels.data(), labels.size(), 3));
}

} // namespace
} // namespace esquisse
