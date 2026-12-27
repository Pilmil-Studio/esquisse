#include <gtest/gtest.h>

#include "doc/SheetRasterSource.hpp"
#include "doc/checkpointer.hpp"
#include "tiles/TileConstants.hpp"
#include "test_temp_dir.hpp"

namespace esquisse {

TEST(SheetRasterSource, ReadsSavedTilesAndMaskWithoutOpeningTheDocument) {
    test::TempDir dir;
    DocState initial;
    initial.canvas_width = 512;
    initial.canvas_height = 256;
    LayerState layer;
    layer.id = 1;
    layer.group_flags = kNodeFlagHasMask | kNodeFlagMaskEnabled;
    initial.layers.push_back(layer);

    const auto key = makeTileKey(1, 0, 0);
    std::vector<std::uint8_t> pixels(kTileBytes, 200);
    std::vector<std::uint8_t> mask(kMaskTileBytes, 128);
    DocState saved;
    ASSERT_EQ(Checkpointer::run(dir.path(), initial, 12, {{key, pixels}, {key | kLayerMask8Plane, mask}}, saved),
              DocStatus::Ok);

    SheetRasterSource source;
    ASSERT_EQ(source.open(dir.path(), 1), DocStatus::Ok);
    EXPECT_EQ(source.sequence(), 12u);
    std::vector<std::uint8_t> output(kTileBytes);
    ASSERT_TRUE(source.readTile(0, 0, output.data()));
    EXPECT_EQ(output, std::vector<std::uint8_t>(kTileBytes, 100));
    ASSERT_TRUE(source.readTile(1, 0, output.data()));
    EXPECT_EQ(output, std::vector<std::uint8_t>(kTileBytes, 0));

    std::fill(pixels.begin(), pixels.end(), 100);
    ASSERT_EQ(Checkpointer::run(dir.path(), saved, 13, {{key, pixels}}, initial), DocStatus::Ok);
    ASSERT_EQ(source.open(dir.path(), 1), DocStatus::Ok);
    EXPECT_EQ(source.sequence(), 13u);
    ASSERT_TRUE(source.readTile(0, 0, output.data()));
    EXPECT_EQ(output.front(), 50u);
    EXPECT_EQ(source.open(dir.path(), 2), DocStatus::InvalidArgument);
    EXPECT_FALSE(source.readTile(0, 0, output.data()));
}

} // namespace esquisse
