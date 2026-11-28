#include <gtest/gtest.h>
#include "tiles/ColdStorage.hpp"

TEST(Smoke, TileKeyPacking) {
    EXPECT_EQ(esquisse::makeTileKey(1, 2, 3), (1ull << 32) | (2ull << 16) | 3ull);
}
