#include <gtest/gtest.h>

#include "tiles/LinkedTileContents.hpp"

namespace esquisse {
namespace {

TEST(LinkedTileContents, SharesEditsUntilDetachThenKeepsUnchangedTilesShared) {
    auto first = std::make_shared<LinkedTileContents>();
    auto linked = first;
    first->replace(1, 101);
    linked->replace(2, 102);

    EXPECT_EQ(first->find(2), 102u);
    auto detached = *linked;
    detached.replace(2, 202);
    EXPECT_EQ(first->find(2), 102u);
    EXPECT_EQ(detached.find(2), 202u);
    EXPECT_EQ(detached.find(1), first->find(1));

    first->erase(1);
    EXPECT_FALSE(linked->find(1));
    EXPECT_EQ(detached.find(1), 101u);
}

} // namespace
} // namespace esquisse
