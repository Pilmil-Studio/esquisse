#include <gtest/gtest.h>

#include "doc/VisibilityComposition.hpp"

namespace esquisse {
namespace {

TEST(VisibilityComposition, RestoresNodeVisibilityByIdAfterReordering) {
    LayerState group;
    group.id = 1;
    group.kind = kNodeGroup;
    group.visible = false;
    LayerState child;
    child.id = 2;
    child.parent_id = group.id;
    auto composition = VisibilityComposition::capture("Nuit", {group, child});

    group.visible = true;
    child.visible = false;
    child.opacity = 0.5f;
    std::vector<LayerState> layers{child, group};

    EXPECT_EQ(composition.name, "Nuit");
    EXPECT_EQ(composition.apply(layers), (std::vector<std::uint32_t>{2, 1}));
    EXPECT_TRUE(layers[0].visible);
    EXPECT_FLOAT_EQ(layers[0].opacity, 0.5f);
    EXPECT_FALSE(layers[1].visible);
    EXPECT_TRUE(composition.apply(layers).empty());
}

TEST(VisibilityComposition, PreservesNewNodesAndIgnoresDeletedNodes) {
    LayerState deleted;
    deleted.id = 3;
    auto composition = VisibilityComposition::capture("Jour", {deleted});

    LayerState added;
    added.id = 4;
    added.visible = false;
    std::vector<LayerState> layers{added};

    EXPECT_TRUE(composition.apply(layers).empty());
    EXPECT_FALSE(layers[0].visible);
    EXPECT_EQ(layers.size(), 1u);
}

} // namespace
} // namespace esquisse
