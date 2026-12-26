#include <gtest/gtest.h>

#include "selection/NamedSelections.hpp"

namespace esquisse {
namespace {

TEST(NamedSelections, ReusesBudgetOnReplacementAndDeletion) {
    NamedSelections saved(3);
    SelectionDesc triangle;
    triangle.whole = false;
    triangle.polys.push_back({kSelectionModeAdd, {0, 0, 10, 0, 0, 10}});

    ASSERT_TRUE(saved.save("Silhouette", triangle));
    EXPECT_FALSE(saved.save("Ombre", triangle));
    EXPECT_FALSE(saved.save("Silhouette", SelectionDesc{}));
    ASSERT_NE(saved.find("Silhouette"), nullptr);
    EXPECT_EQ(*saved.find("Silhouette"), triangle);

    triangle.featherPx = 2;
    ASSERT_TRUE(saved.save("Silhouette", triangle));
    EXPECT_EQ(*saved.find("Silhouette"), triangle);
    EXPECT_TRUE(saved.erase("Silhouette"));
    EXPECT_EQ(saved.find("Silhouette"), nullptr);
    EXPECT_TRUE(saved.save("Ombre", triangle));
}

} // namespace
} // namespace esquisse
