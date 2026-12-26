#include <gtest/gtest.h>

#include "formats/PngCodec.hpp"
#include "formats/PngRegion.hpp"
#include "tiles/TileConstants.hpp"

namespace esquisse::formats {
namespace {

class Source final : public TileSource {
public:
    int width() const override { return 512; }
    int height() const override { return 512; }

    bool readTile(int tx, int ty, std::uint8_t* output) override {
        for (std::size_t offset = 0; offset < kTileBytes; offset += 4) {
            output[offset] = static_cast<std::uint8_t>(tx * 20);
            output[offset + 1] = static_cast<std::uint8_t>(ty * 30);
            output[offset + 2] = 0;
            output[offset + 3] = tx == 0 && ty == 0 ? 0 : 255;
        }
        return true;
    }
};

class Sink final : public TileSink {
public:
    void writeTile(int tx, int ty, const std::uint8_t* pixel) override {
        EXPECT_EQ(tx, 0);
        EXPECT_EQ(ty, 0);
        EXPECT_EQ(pixel[3], 0);
        EXPECT_EQ(pixel[4], 20);
        EXPECT_EQ(pixel[kTileWidth * 4 + 1], 30);
        EXPECT_EQ(pixel[kTileWidth * 4 + 7], 255);
        ++tiles;
    }
    int tiles = 0;
};

TEST(PngRegion, PreservesPixelsAndAlphaAcrossFourSourceTiles) {
    Source source;
    std::vector<std::uint8_t> bytes;
    MemoryByteSink output(&bytes);
    ASSERT_TRUE(exportPngRegion(source, output, {255, 255, 2, 2}).ok);

    MemoryByteSource input(bytes);
    Sink sink;
    int width = 0;
    int height = 0;
    ASSERT_TRUE(importPng(input, sink, width, height).ok);
    EXPECT_EQ(width, 2);
    EXPECT_EQ(height, 2);
    EXPECT_EQ(sink.tiles, 1);
}

TEST(PngRegion, RejectsOutOfBoundsBeforeWriting) {
    Source source;
    std::vector<std::uint8_t> bytes;
    MemoryByteSink output(&bytes);

    EXPECT_FALSE(exportPngRegion(source, output, {511, 255, 2, 2}).ok);
    EXPECT_TRUE(bytes.empty());
}

} // namespace
} // namespace esquisse::formats
