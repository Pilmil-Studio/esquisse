#include <gtest/gtest.h>

#include "selection/GuidedFlats.hpp"

namespace esquisse {
namespace {

TEST(GuidedFlats, RespectsBarriersAndLeavesUnseededRegionsEmpty) {
    auto wall = [](auto x, auto) { return x == 2; };
    const auto labels = guidedFlats(5, 1, {{0, 0, 1}, {2, 0, 2}, {5, 0, 3}}, 25, wall);

    ASSERT_TRUE(labels);
    EXPECT_EQ(*labels, (std::vector<std::uint8_t>{1, 1, 0, 0, 0}));
}

TEST(GuidedFlats, ResolvesEqualDistancesBySeedOrder) {
    auto clear = [](auto, auto) { return false; };
    const auto labels = guidedFlats(5, 1, {{4, 0, 2}, {0, 0, 1}}, 25, clear);

    ASSERT_TRUE(labels);
    EXPECT_EQ(*labels, (std::vector<std::uint8_t>{1, 1, 2, 2, 2}));
}

TEST(GuidedFlats, RejectsOversizedWorkBeforeSampling) {
    auto unexpected = [](auto, auto) {
        ADD_FAILURE();
        return false;
    };
    EXPECT_FALSE(guidedFlats(5, 1, {{0, 0, 1}}, 24, unexpected));
    EXPECT_FALSE(guidedFlats(UINT32_MAX, UINT32_MAX, {{0, 0, 1}}, SIZE_MAX, unexpected));
}

} // namespace
} // namespace esquisse
