#include <gtest/gtest.h>

#include <algorithm>

#include "selection/GuidedFlatClosures.hpp"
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

TEST(GuidedFlats, TemporaryClosureStopsLeakThroughNativeInk) {
    constexpr std::uint32_t width = 5;
    constexpr std::uint32_t height = 5;
    constexpr auto budget = width * height * kGuidedFlatsBytesPerPixel;
    std::vector<std::uint8_t> blocked(width * height);
    blocked[2] = 1;
    blocked[2 + 3 * width] = 1;
    blocked[2 + 4 * width] = 2;
    const auto fill = [&] {
        return guidedFlats(width, height, {{0, 2, 1}}, budget,
                           [&](auto x, auto y) { return blocked[x + y * width] != 0; });
    };

    const auto open = fill();
    ASSERT_TRUE(open);
    EXPECT_EQ((*open)[4], 1);
    const auto native = blocked;
    const auto applyClosures = [&](const std::vector<FlatClosure>& closures) {
        for (const auto& closure : closures) {
            rasterizeFlatClosure(closure, 10, 20, width, height, [&](auto x, auto y) {
                auto& pixel = blocked[x + y * width];
                if (pixel == 0) pixel = 3;
            });
        }
    };
    applyClosures({});
    EXPECT_EQ(fill(), open);

    applyClosures({{12, 20, 12, 24}});
    const auto closed = fill();
    ASSERT_TRUE(closed);
    EXPECT_EQ((*closed)[4], 0);
    EXPECT_EQ((*closed)[4 * width], 1);
    EXPECT_EQ(blocked[2], native[2]);
    EXPECT_EQ(blocked[2 + 3 * width], native[2 + 3 * width]);
    EXPECT_EQ(blocked[2 + 4 * width], native[2 + 4 * width]);
}

TEST(GuidedFlats, DiagonalClosureIncludesBothPixelsAtGridCorners) {
    std::vector<std::uint8_t> blocked(16);
    const auto mark = [&](auto x, auto y) { ++blocked.at(x + y * 4); };
    rasterizeFlatClosure({0, 0, 3, 3}, 0, 0, 4, 4, mark);
    const std::vector<std::uint8_t> expected{
        1, 1, 0, 0,
        1, 1, 1, 0,
        0, 1, 1, 1,
        0, 0, 1, 1,
    };
    EXPECT_EQ(blocked, expected);

    const auto labels = guidedFlats(4, 4, {{3, 0, 1}}, 16 * kGuidedFlatsBytesPerPixel,
                                    [&](auto x, auto y) { return blocked[x + y * 4] != 0; });
    ASSERT_TRUE(labels);
    EXPECT_EQ((*labels)[3], 1);
    EXPECT_EQ((*labels)[12], 0);

    std::fill(blocked.begin(), blocked.end(), 0);
    rasterizeFlatClosure({3, 3, 0, 0}, 0, 0, 4, 4, mark);
    EXPECT_EQ(blocked, expected);
}

TEST(GuidedFlats, CropKeepsTheOriginalSegmentFootprint) {
    constexpr FlatClosure closure{-3, 4, 5, 0};
    std::vector<std::uint8_t> full(9 * 5);
    rasterizeFlatClosure(closure, -3, 0, 9, 5, [&](auto x, auto y) { ++full.at(x + y * 9); });
    std::vector<std::uint8_t> cropped(4 * 3);
    rasterizeFlatClosure(closure, -1, 1, 4, 3, [&](auto x, auto y) {
        EXPECT_LT(x, 4u);
        EXPECT_LT(y, 3u);
        ++cropped.at(x + y * 4);
    });
    EXPECT_EQ(cropped, (std::vector<std::uint8_t>{
        0, 0, 0, 1,
        0, 1, 1, 1,
        1, 1, 0, 0,
    }));
    for (std::size_t y = 0; y < 3; ++y) {
        for (std::size_t x = 0; x < 4; ++x) {
            EXPECT_EQ(cropped[x + y * 4], full[x + 2 + (y + 1) * 9]);
        }
    }
}

TEST(GuidedFlats, ClosureHandlesEmptyRegionsAndSinglePixels) {
    const auto unexpected = [](auto, auto) { ADD_FAILURE(); };
    rasterizeFlatClosure({-2, -2, 2, 2}, 0, 0, 0, 2, unexpected);
    rasterizeFlatClosure({-2, -2, 2, 2}, 0, 0, 2, 0, unexpected);
    rasterizeFlatClosure({-2, -2, -1, -1}, 0, 0, 2, 2, unexpected);
    rasterizeFlatClosure({0, -1, 3, -1}, 0, 0, 3, 3, unexpected);

    int calls = 0;
    rasterizeFlatClosure({-1, 2, -1, 2}, -2, 1, 2, 2, [&](auto x, auto y) {
        EXPECT_EQ(x, 1u);
        EXPECT_EQ(y, 1u);
        ++calls;
    });
    EXPECT_EQ(calls, 1);
}

TEST(GuidedFlats, ExtremeClosureCoordinatesOnlyVisitTheSelection) {
    std::vector<std::uint8_t> blocked(9);
    const auto mark = [&](auto x, auto y) {
        EXPECT_LT(x, 3u);
        EXPECT_LT(y, 3u);
        ++blocked.at(x + y * 3);
    };
    rasterizeFlatClosure({INT32_MIN, INT32_MIN, INT32_MAX, INT32_MAX},
                         INT32_MAX - 2, INT32_MAX - 2, 3, 3, mark);
    EXPECT_EQ(blocked, (std::vector<std::uint8_t>{1, 1, 0, 1, 1, 1, 0, 1, 1}));

    std::fill(blocked.begin(), blocked.end(), 0);
    rasterizeFlatClosure({INT32_MIN, INT32_MAX, INT32_MAX, INT32_MIN}, -1, -2, 3, 3, mark);
    EXPECT_EQ(blocked, (std::vector<std::uint8_t>{0, 1, 1, 1, 1, 1, 1, 1, 0}));
}

} // namespace
} // namespace esquisse
