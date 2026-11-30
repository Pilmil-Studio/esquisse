#include <gtest/gtest.h>

#include <cstdint>
#include <cstring>
#include <random>
#include <vector>

#include "formats/FormatTypes.hpp"
#include "formats/OraCodec.hpp"
#include "formats/PngCodec.hpp"
#include "formats/PsdReader.hpp"
#include "formats/ZipCodec.hpp"

namespace esquisse::formats::test {
namespace {

class DiscardTileSink final : public TileSink {
public:
    void writeTile(int, int, const std::uint8_t*) override {}
};

class DiscardTileSource final : public TileSource {
public:
    int width() const override { return 32; }
    int height() const override { return 32; }
    bool readTile(int, int, std::uint8_t* dst) override {
        for (int i = 0; i < 256 * 256; ++i) {
            dst[i * 4 + 0] = static_cast<std::uint8_t>(i & 0xFF);
            dst[i * 4 + 1] = 120;
            dst[i * 4 + 2] = 200;
            dst[i * 4 + 3] = 255;
        }
        return true;
    }
};

void mutateBuffer(std::vector<std::uint8_t>& buf, std::mt19937& rng) {
    if (buf.empty()) return;
    const std::uint32_t op = rng() % 5u;
    if (op == 0) {
        // Inverse des octets aléatoires
        const std::size_t count = 1u + (rng() % 8u);
        for (std::size_t i = 0; i < count; ++i) {
            const std::size_t idx = rng() % buf.size();
            buf[idx] ^= static_cast<std::uint8_t>(1u << (rng() % 8u));
        }
    } else if (op == 1) {
        // Écrase une plage aléatoire
        const std::size_t count = 1u + (rng() % 16u);
        const std::size_t start = rng() % buf.size();
        for (std::size_t i = 0; i < count && start + i < buf.size(); ++i) {
            buf[start + i] = static_cast<std::uint8_t>(rng() & 0xFFu);
        }
    } else if (op == 2) {
        // Troncature aléatoire
        const std::size_t newLen = rng() % buf.size();
        buf.resize(newLen);
    } else if (op == 3 && buf.size() < 65536u) {
        // Insertion d'octets aléatoires
        const std::size_t pos = rng() % (buf.size() + 1u);
        const std::size_t count = 1u + (rng() % 8u);
        buf.insert(buf.begin() + static_cast<std::ptrdiff_t>(pos), count,
                   static_cast<std::uint8_t>(rng() & 0xFFu));
    } else {
        // Suppression d'une tranche
        const std::size_t start = rng() % buf.size();
        const std::size_t len = std::min<std::size_t>(1u + (rng() % 12u), buf.size() - start);
        buf.erase(buf.begin() + static_cast<std::ptrdiff_t>(start),
                  buf.begin() + static_cast<std::ptrdiff_t>(start + len));
    }
}

std::vector<std::uint8_t> makeValidPsdBytes() {
    std::vector<std::uint8_t> out;
    auto pushBe16 = [&](std::uint16_t v) {
        out.push_back(static_cast<std::uint8_t>((v >> 8) & 0xFF));
        out.push_back(static_cast<std::uint8_t>(v & 0xFF));
    };
    auto pushBe32 = [&](std::uint32_t v) {
        out.push_back(static_cast<std::uint8_t>((v >> 24) & 0xFF));
        out.push_back(static_cast<std::uint8_t>((v >> 16) & 0xFF));
        out.push_back(static_cast<std::uint8_t>((v >> 8) & 0xFF));
        out.push_back(static_cast<std::uint8_t>(v & 0xFF));
    };

    // En-tête 8BPS 8x8 RGBA 8 bits
    out.insert(out.end(), {'8', 'B', 'P', 'S'});
    pushBe16(1);
    out.insert(out.end(), 6, 0);
    pushBe16(4);
    pushBe32(8);
    pushBe32(8);
    pushBe16(8);
    pushBe16(3);
    pushBe32(0); // Color mode
    pushBe32(0); // Image resources

    // 1 calque 8x8 RLE
    std::vector<std::uint8_t> chanData;
    // Compression 1 (RLE), 8 lignes de 2 octets (0xF9, 0x7F => 8 répétitions de 0x7F)
    chanData.push_back(0); chanData.push_back(1);
    for (int y = 0; y < 8; ++y) { chanData.push_back(0); chanData.push_back(2); }
    for (int y = 0; y < 8; ++y) { chanData.push_back(0xF9); chanData.push_back(0x7F); }

    std::vector<std::uint8_t> layerInfo;
    auto lPush16 = [&](std::uint16_t v) {
        layerInfo.push_back(static_cast<std::uint8_t>((v >> 8) & 0xFF));
        layerInfo.push_back(static_cast<std::uint8_t>(v & 0xFF));
    };
    auto lPush32 = [&](std::uint32_t v) {
        layerInfo.push_back(static_cast<std::uint8_t>((v >> 24) & 0xFF));
        layerInfo.push_back(static_cast<std::uint8_t>((v >> 16) & 0xFF));
        layerInfo.push_back(static_cast<std::uint8_t>((v >> 8) & 0xFF));
        layerInfo.push_back(static_cast<std::uint8_t>(v & 0xFF));
    };
    lPush16(1); // 1 calque
    lPush32(0); lPush32(0); lPush32(8); lPush32(8);
    lPush16(4); // 4 canaux
    const std::int16_t ids[4] = {-1, 0, 1, 2};
    for (int c = 0; c < 4; ++c) {
        lPush16(static_cast<std::uint16_t>(ids[c]));
        lPush32(static_cast<std::uint32_t>(chanData.size()));
    }
    layerInfo.insert(layerInfo.end(), {'8', 'B', 'I', 'M', 'n', 'o', 'r', 'm'});
    layerInfo.push_back(255); layerInfo.push_back(0); layerInfo.push_back(0); layerInfo.push_back(0);
    // extraData : 4(mask=0) + 4(ranges=0) + 4(pascal name "L0") = 12
    lPush32(12);
    lPush32(0); lPush32(0);
    layerInfo.push_back(2); layerInfo.push_back('L'); layerInfo.push_back('0'); layerInfo.push_back(0);
    for (int c = 0; c < 4; ++c) {
        layerInfo.insert(layerInfo.end(), chanData.begin(), chanData.end());
    }
    if (layerInfo.size() % 2 == 1) layerInfo.push_back(0);

    pushBe32(static_cast<std::uint32_t>(4 + layerInfo.size()));
    pushBe32(static_cast<std::uint32_t>(layerInfo.size()));
    out.insert(out.end(), layerInfo.begin(), layerInfo.end());

    // Composite
    pushBe16(0);
    out.insert(out.end(), 8 * 8 * 4, 0);
    return out;
}

TEST(FormatsFuzzTest, FuzzPng2000Mutations) {
    DiscardTileSource srcImg;
    MemoryByteSink pngSink;
    ASSERT_TRUE(exportPng(srcImg, pngSink, true).ok);
    const auto& seedBytes = pngSink.data();

    std::mt19937 rng(0x12345678u);
    DiscardTileSink sink;
    for (int iter = 0; iter < 2000; ++iter) {
        std::vector<std::uint8_t> mutated = seedBytes;
        mutateBuffer(mutated, rng);
        MemoryByteSource src(mutated);
        int w = 0, h = 0;
        (void)importPng(src, sink, w, h);
    }
}

TEST(FormatsFuzzTest, FuzzZipAndOra2000Mutations) {
    DiscardTileSource srcImg;
    MemoryByteSink oraSink;
    std::vector<OraLayerExport> layers = {{"L0", &srcImg, 0, 0, 1.0f, true, FileBlendMode::Normal}};
    ASSERT_TRUE(exportOra(32, 32, layers, oraSink).ok);
    const auto& seedBytes = oraSink.data();

    class NullOraReceiver final : public OraLayerReceiver {
    public:
        TileSink* beginLayer(const OraLayerImport&) override { return &sink; }
        DiscardTileSink sink;
    } rec;

    std::mt19937 rng(0x87654321u);
    for (int iter = 0; iter < 2000; ++iter) {
        std::vector<std::uint8_t> mutated = seedBytes;
        mutateBuffer(mutated, rng);
        MemoryByteSource src(mutated);
        ZipReader zr;
        if (zr.open(src).ok) {
            std::vector<std::uint8_t> tmp;
            for (std::size_t i = 0; i < zr.entries().size(); ++i) {
                (void)zr.readEntryToMemory(i, tmp, 1024u * 1024u);
            }
        }
        MemoryByteSource oraSrc(mutated);
        (void)importOra(oraSrc, rec);
    }
}

TEST(FormatsFuzzTest, FuzzPsd2000Mutations) {
    const std::vector<std::uint8_t> seedBytes = makeValidPsdBytes();

    class NullPsdReceiver final : public PsdLayerReceiver {
    public:
        TileSink* beginLayer(const PsdLayerImport&) override { return &sink; }
        DiscardTileSink sink;
    } rec;

    std::mt19937 rng(0xCAFEBABEu);
    for (int iter = 0; iter < 2000; ++iter) {
        std::vector<std::uint8_t> mutated = seedBytes;
        mutateBuffer(mutated, rng);
        MemoryByteSource src(mutated);
        (void)importPsd(src, rec);
    }
}

} // namespace
} // namespace esquisse::formats::test
