#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <map>
#include <malloc.h>
#include <memory>
#include <new>
#include <string>
#include <vector>

#include <zlib.h>

#include "doc/crc32.hpp"
#include "formats/FormatTypes.hpp"
#include "formats/JpegWriter.hpp"
#include "formats/OraCodec.hpp"
#include "formats/PngCodec.hpp"
#include "formats/Premul.hpp"
#include "formats/PsdReader.hpp"
#include "formats/PsdWriter.hpp"
#include "formats/ZipCodec.hpp"
#include "../doc/test_temp_dir.hpp"
#include "tiles/TileConstants.hpp"

namespace esquisse::formats::test {
namespace {

#if !defined(__SANITIZE_ADDRESS__)
#if defined(__has_feature)
#if __has_feature(address_sanitizer)
#define ESQUISSE_HAS_ASAN 1
#endif
#endif
#else
#define ESQUISSE_HAS_ASAN 1
#endif

/// Image en mémoire organisée par tuiles 256×256 RGBA8 prémultipliées.
class MemoryTileCanvas final : public TileSource, public TileSink {
public:
    MemoryTileCanvas(int w, int h)
        : w_(w),
          h_(h),
          tilesX_((w + static_cast<int>(kTileWidth) - 1) / static_cast<int>(kTileWidth)),
          tilesY_((h + static_cast<int>(kTileHeight) - 1) / static_cast<int>(kTileHeight)),
          tiles_(static_cast<std::size_t>(tilesX_) * static_cast<std::size_t>(tilesY_)) {}

    int width() const override { return w_; }
    int height() const override { return h_; }

    bool readTile(int tx, int ty, std::uint8_t* rgbaPremul256x256) override {
        if (tx < 0 || ty < 0 || tx >= tilesX_ || ty >= tilesY_) {
            std::memset(rgbaPremul256x256, 0, kTileBytes);
            return true;
        }
        const auto& t = tiles_[static_cast<std::size_t>(ty) * tilesX_ + tx];
        if (t.empty()) {
            std::memset(rgbaPremul256x256, 0, kTileBytes);
        } else {
            std::memcpy(rgbaPremul256x256, t.data(), kTileBytes);
        }
        return true;
    }

    void writeTile(int tx, int ty, const std::uint8_t* rgbaPremul) override {
        if (tx < 0 || ty < 0 || tx >= tilesX_ || ty >= tilesY_) {
            return;
        }
        auto& t = tiles_[static_cast<std::size_t>(ty) * tilesX_ + tx];
        t.assign(rgbaPremul, rgbaPremul + kTileBytes);
    }

    void setStraightPixel(int x, int y, std::uint8_t r, std::uint8_t g, std::uint8_t b, std::uint8_t a) {
        if (x < 0 || y < 0 || x >= w_ || y >= h_) return;
        const int tx = x / static_cast<int>(kTileWidth);
        const int ty = y / static_cast<int>(kTileHeight);
        auto& t = tiles_[static_cast<std::size_t>(ty) * tilesX_ + tx];
        if (t.empty()) {
            t.assign(kTileBytes, 0);
        }
        const std::uint8_t straight[4] = {r, g, b, a};
        const int lx = x % static_cast<int>(kTileWidth);
        const int ly = y % static_cast<int>(kTileHeight);
        straightToPremul(straight, t.data() + (static_cast<std::size_t>(ly) * kTileWidth + lx) * 4u);
    }

    void fillRectStraight(int x0, int y0, int x1, int y1,
                          std::uint8_t r, std::uint8_t g, std::uint8_t b, std::uint8_t a) {
        for (int y = std::max(0, y0); y < std::min(h_, y1); ++y) {
            for (int x = std::max(0, x0); x < std::min(w_, x1); ++x) {
                setStraightPixel(x, y, r, g, b, a);
            }
        }
    }

    std::array<std::uint8_t, 4> getPremulPixel(int x, int y) const {
        if (x < 0 || y < 0 || x >= w_ || y >= h_) return {0, 0, 0, 0};
        const int tx = x / static_cast<int>(kTileWidth);
        const int ty = y / static_cast<int>(kTileHeight);
        const auto& t = tiles_[static_cast<std::size_t>(ty) * tilesX_ + tx];
        if (t.empty()) return {0, 0, 0, 0};
        const int lx = x % static_cast<int>(kTileWidth);
        const int ly = y % static_cast<int>(kTileHeight);
        const std::size_t idx = (static_cast<std::size_t>(ly) * kTileWidth + lx) * 4u;
        return {t[idx], t[idx + 1], t[idx + 2], t[idx + 3]};
    }

private:
    int w_ = 0;
    int h_ = 0;
    int tilesX_ = 0;
    int tilesY_ = 0;
    std::vector<std::vector<std::uint8_t>> tiles_;
};

std::string scriptPath(const char* filename) {
    std::filesystem::path p(__FILE__);
    return (p.parent_path() / filename).string();
}

void appendBe32(std::vector<std::uint8_t>& out, std::uint32_t v) {
    out.push_back(static_cast<std::uint8_t>((v >> 24) & 0xFFu));
    out.push_back(static_cast<std::uint8_t>((v >> 16) & 0xFFu));
    out.push_back(static_cast<std::uint8_t>((v >> 8) & 0xFFu));
    out.push_back(static_cast<std::uint8_t>(v & 0xFFu));
}

void appendPngChunk(std::vector<std::uint8_t>& out, const char type[4],
                    const std::vector<std::uint8_t>& data) {
    appendBe32(out, static_cast<std::uint32_t>(data.size()));
    out.insert(out.end(), type, type + 4);
    out.insert(out.end(), data.begin(), data.end());
    std::uint32_t crc = crc32Update(0u, type, 4);
    if (!data.empty()) {
        crc = crc32Update(crc, data.data(), data.size());
    }
    appendBe32(out, crc);
}

std::vector<std::uint8_t> zlibCompress(const std::vector<std::uint8_t>& raw) {
    uLongf bound = compressBound(static_cast<uLong>(raw.size()));
    std::vector<std::uint8_t> out(bound);
    EXPECT_EQ(compress2(out.data(), &bound, raw.data(), static_cast<uLong>(raw.size()), Z_DEFAULT_COMPRESSION), Z_OK);
    out.resize(bound);
    return out;
}

std::vector<std::uint8_t> buildCustomPng(int w, int h, std::uint8_t bitDepth, std::uint8_t colorType,
                                         std::uint8_t interlace,
                                         const std::vector<std::uint8_t>& rawScanlines,
                                         const std::vector<std::uint8_t>& plte = {},
                                         const std::vector<std::uint8_t>& trns = {}) {
    std::vector<std::uint8_t> out = {0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A};
    std::vector<std::uint8_t> ihdr(13);
    ihdr[0] = static_cast<std::uint8_t>((w >> 24) & 0xFF);
    ihdr[1] = static_cast<std::uint8_t>((w >> 16) & 0xFF);
    ihdr[2] = static_cast<std::uint8_t>((w >> 8) & 0xFF);
    ihdr[3] = static_cast<std::uint8_t>(w & 0xFF);
    ihdr[4] = static_cast<std::uint8_t>((h >> 24) & 0xFF);
    ihdr[5] = static_cast<std::uint8_t>((h >> 16) & 0xFF);
    ihdr[6] = static_cast<std::uint8_t>((h >> 8) & 0xFF);
    ihdr[7] = static_cast<std::uint8_t>(h & 0xFF);
    ihdr[8] = bitDepth;
    ihdr[9] = colorType;
    ihdr[10] = 0;
    ihdr[11] = 0;
    ihdr[12] = interlace;
    appendPngChunk(out, "IHDR", ihdr);
    if (!plte.empty()) appendPngChunk(out, "PLTE", plte);
    if (!trns.empty()) appendPngChunk(out, "tRNS", trns);
    appendPngChunk(out, "IDAT", zlibCompress(rawScanlines));
    appendPngChunk(out, "IEND", {});
    return out;
}

// --- Tests PNG ----------------------------------------------------------------------------------

TEST(FormatsPngTest, RoundtripSyntheticAndPartialAlpha) {
    constexpr int W = 300;
    constexpr int H = 270;
    MemoryTileCanvas src(W, H);

    // Remplit avec dégradé et transparence partielle couvrant plusieurs tuiles
    for (int y = 0; y < H; ++y) {
        for (int x = 0; x < W; ++x) {
            if (x < 50 && y < 50) {
                continue; // transparent (0,0,0,0)
            }
            const auto r = static_cast<std::uint8_t>((x * 255) / W);
            const auto g = static_cast<std::uint8_t>((y * 255) / H);
            const auto b = static_cast<std::uint8_t>(((x + y) * 127) / (W + H));
            const auto a = static_cast<std::uint8_t>((x % 3 == 0) ? 255 : ((x * 7 + y * 3) % 254) + 1);
            src.setStraightPixel(x, y, r, g, b, a);
        }
    }

    MemoryByteSink pngSink;
    FormatStatus st = exportPng(src, pngSink, true);
    ASSERT_TRUE(st.ok) << st.message;

    MemoryByteSource pngSrc(pngSink.data());
    MemoryTileCanvas dst(W, H);
    int outW = 0, outH = 0;
    st = importPng(pngSrc, dst, outW, outH);
    ASSERT_TRUE(st.ok) << st.message;
    EXPECT_EQ(outW, W);
    EXPECT_EQ(outH, H);

    for (int y = 0; y < H; ++y) {
        for (int x = 0; x < W; ++x) {
            const auto p0 = src.getPremulPixel(x, y);
            const auto p1 = dst.getPremulPixel(x, y);
            EXPECT_EQ(p0[3], p1[3]) << "Alpha mismatch at (" << x << "," << y << ")";
            for (int c = 0; c < 3; ++c) {
                EXPECT_LE(std::abs(static_cast<int>(p0[c]) - static_cast<int>(p1[c])), 1)
                    << "Channel " << c << " mismatch at (" << x << "," << y << ")";
            }
        }
    }
}

TEST(FormatsPngTest, ColorTypes0_2_3_4_6_And16BitAndAdam7Error) {
    // Type 0 : Gris 8 bits + tRNS
    {
        std::vector<std::uint8_t> raw = {0, 10, 200, 0, 200, 50};
        auto png = buildCustomPng(2, 2, 8, 0, 0, raw, {}, {0x00, 200});
        MemoryByteSource src(png);
        MemoryTileCanvas dst(2, 2);
        int w = 0, h = 0;
        auto st = importPng(src, dst, w, h);
        ASSERT_TRUE(st.ok) << st.message;
        EXPECT_EQ(dst.getPremulPixel(0, 0), (std::array<std::uint8_t, 4>{10, 10, 10, 255}));
        EXPECT_EQ(dst.getPremulPixel(1, 0), (std::array<std::uint8_t, 4>{0, 0, 0, 0}));
        EXPECT_EQ(dst.getPremulPixel(1, 1), (std::array<std::uint8_t, 4>{50, 50, 50, 255}));
    }

    // Type 2 : RGB 16 bits -> ramené à 8 bits
    {
        std::vector<std::uint8_t> raw = {0, 0xAB, 0x00, 0xCD, 0x00, 0xEF, 0x00};
        auto png = buildCustomPng(1, 1, 16, 2, 0, raw);
        MemoryByteSource src(png);
        MemoryTileCanvas dst(1, 1);
        int w = 0, h = 0;
        auto st = importPng(src, dst, w, h);
        ASSERT_TRUE(st.ok) << st.message;
        EXPECT_EQ(dst.getPremulPixel(0, 0), (std::array<std::uint8_t, 4>{0xAB, 0xCD, 0xEF, 255}));
    }

    // Type 3 : Indexé 8 bits + PLTE + tRNS
    {
        std::vector<std::uint8_t> plte = {255, 0, 0, 0, 255, 0};
        std::vector<std::uint8_t> trns = {255, 128};
        std::vector<std::uint8_t> raw = {0, 0, 1};
        auto png = buildCustomPng(2, 1, 8, 3, 0, raw, plte, trns);
        MemoryByteSource src(png);
        MemoryTileCanvas dst(2, 1);
        int w = 0, h = 0;
        auto st = importPng(src, dst, w, h);
        ASSERT_TRUE(st.ok) << st.message;
        EXPECT_EQ(dst.getPremulPixel(0, 0), (std::array<std::uint8_t, 4>{255, 0, 0, 255}));
        EXPECT_EQ(dst.getPremulPixel(1, 0), (std::array<std::uint8_t, 4>{0, 128, 0, 128}));
    }

    // Type 4 : Gris + Alpha 16 bits
    {
        std::vector<std::uint8_t> raw = {0, 0x80, 0x00, 0xFF, 0xFF};
        auto png = buildCustomPng(1, 1, 16, 4, 0, raw);
        MemoryByteSource src(png);
        MemoryTileCanvas dst(1, 1);
        int w = 0, h = 0;
        auto st = importPng(src, dst, w, h);
        ASSERT_TRUE(st.ok) << st.message;
        EXPECT_EQ(dst.getPremulPixel(0, 0), (std::array<std::uint8_t, 4>{0x80, 0x80, 0x80, 255}));
    }

    // Type 6 : RGBA 16 bits
    {
        std::vector<std::uint8_t> raw = {0, 0x40, 0, 0x80, 0, 0xC0, 0, 0xFF, 0};
        auto png = buildCustomPng(1, 1, 16, 6, 0, raw);
        MemoryByteSource src(png);
        MemoryTileCanvas dst(1, 1);
        int w = 0, h = 0;
        auto st = importPng(src, dst, w, h);
        ASSERT_TRUE(st.ok) << st.message;
        EXPECT_EQ(dst.getPremulPixel(0, 0), (std::array<std::uint8_t, 4>{0x40, 0x80, 0xC0, 255}));
    }

    // Adam7 refusé proprement
    {
        std::vector<std::uint8_t> raw = {0, 0, 0, 0, 255};
        auto png = buildCustomPng(1, 1, 8, 6, 1, raw);
        MemoryByteSource src(png);
        MemoryTileCanvas dst(1, 1);
        int w = 0, h = 0;
        auto st = importPng(src, dst, w, h);
        EXPECT_FALSE(st.ok);
        EXPECT_EQ(st.error, FormatError::Unsupported);
    }
}

// --- Test ZIP -----------------------------------------------------------------------------------

TEST(FormatsZipTest, StoreDeflateStreamingAndBombLimit) {
    MemoryByteSink sink;
    ZipWriter writer;
    ASSERT_TRUE(writer.begin(sink).ok);

    const std::string hello = "image/openraster";
    ASSERT_TRUE(writer.writeEntry("mimetype", hello.data(), hello.size(), false).ok);

    std::string repeated(4096, 'A');
    ASSERT_TRUE(writer.beginEntry("big.txt", true).ok);
    ASSERT_TRUE(writer.writeData(repeated.data(), 2000).ok);
    ASSERT_TRUE(writer.writeData(repeated.data() + 2000, 2096).ok);
    ASSERT_TRUE(writer.endEntry().ok);
    ASSERT_TRUE(writer.finish().ok);

    MemoryByteSource src(sink.data());
    ZipReader reader;
    ASSERT_TRUE(reader.open(src).ok);
    ASSERT_EQ(reader.entries().size(), 2u);
    EXPECT_EQ(reader.entries()[0].name, "mimetype");
    EXPECT_EQ(reader.entries()[0].method, 0);

    std::vector<std::uint8_t> out;
    ASSERT_TRUE(reader.readEntryToMemory(1, out, 16384).ok);
    EXPECT_EQ(std::string(out.begin(), out.end()), repeated);

    // Protection contre les bombes de décompression : plafond < taille déclarée
    auto bombSt = reader.readEntryToMemory(1, out, 1024);
    EXPECT_FALSE(bombSt.ok);
    EXPECT_EQ(bombSt.error, FormatError::LimitExceeded);
}

// --- Test OpenRaster ----------------------------------------------------------------------------

TEST(FormatsOraTest, RoundtripThreeLayersThreeModes) {
    constexpr int W = 300;
    constexpr int H = 270;

    MemoryTileCanvas layer0(W, H);
    layer0.fillRectStraight(0, 0, W, H, 200, 180, 160, 255); // fond

    MemoryTileCanvas layer1(100, 100);
    layer1.fillRectStraight(0, 0, 100, 100, 128, 255, 255, 255); // Multiply sur zone décalée

    MemoryTileCanvas layer2(W, H);
    layer2.fillRectStraight(20, 20, 120, 120, 40, 60, 200, 180); // Screen à 50%

    std::vector<OraLayerExport> layers = {
        {"Fond", &layer0, 0, 0, 1.0f, true, FileBlendMode::Normal},
        {"Ombre", &layer1, 50, 40, 1.0f, true, FileBlendMode::Multiply},
        {"Lueur", &layer2, 0, 0, 0.5f, false, FileBlendMode::Screen},
    };

    MemoryByteSink oraSink;
    FormatStatus st = exportOra(W, H, layers, oraSink);
    ASSERT_TRUE(st.ok) << st.message;

    struct CollectedLayer {
        OraLayerImport meta;
        std::unique_ptr<MemoryTileCanvas> canvas;
    };
    class Receiver final : public OraLayerReceiver {
    public:
        void onCanvasSize(int w, int h) override {
            canvasW = w;
            canvasH = h;
        }
        TileSink* beginLayer(const OraLayerImport& meta) override {
            auto c = std::make_unique<MemoryTileCanvas>(canvasW, canvasH);
            TileSink* ptr = c.get();
            items.push_back({meta, std::move(c)});
            return ptr;
        }
        int canvasW = 0, canvasH = 0;
        std::vector<CollectedLayer> items;
    } rec;

    MemoryByteSource oraSrc(oraSink.data());
    st = importOra(oraSrc, rec);
    ASSERT_TRUE(st.ok) << st.message;
    EXPECT_TRUE(st.warnings.empty());
    EXPECT_EQ(rec.canvasW, W);
    EXPECT_EQ(rec.canvasH, H);
    ASSERT_EQ(rec.items.size(), 3u);

    EXPECT_EQ(rec.items[0].meta.name, "Fond");
    EXPECT_EQ(rec.items[0].meta.blendMode, FileBlendMode::Normal);
    EXPECT_TRUE(rec.items[0].meta.visible);

    EXPECT_EQ(rec.items[1].meta.name, "Ombre");
    EXPECT_EQ(rec.items[1].meta.x, 50);
    EXPECT_EQ(rec.items[1].meta.y, 40);
    EXPECT_EQ(rec.items[1].meta.blendMode, FileBlendMode::Multiply);
    // Vérifie le décalage (x=50, y=40) respecté dans les tuiles du calque
    EXPECT_EQ(rec.items[1].canvas->getPremulPixel(49, 40)[3], 0);
    EXPECT_EQ(rec.items[1].canvas->getPremulPixel(50, 40), (std::array<std::uint8_t, 4>{128, 255, 255, 255}));

    EXPECT_EQ(rec.items[2].meta.name, "Lueur");
    EXPECT_NEAR(rec.items[2].meta.opacity, 0.5f, 1e-3f);
    EXPECT_FALSE(rec.items[2].meta.visible);
    EXPECT_EQ(rec.items[2].meta.blendMode, FileBlendMode::Screen);
}

TEST(FormatsOraTest, NestedStacksUnknownAttributesAndWarnings) {
    // Simule un .ora écrit par un autre outil avec attributs inconnus, pile imbriquée et mode inconnu
    MemoryTileCanvas img(16, 16);
    img.fillRectStraight(0, 0, 16, 16, 50, 100, 150, 255);
    MemoryByteSink pngBuf;
    ASSERT_TRUE(exportPng(img, pngBuf, true).ok);

    MemoryByteSink zipSink;
    ZipWriter zip;
    ASSERT_TRUE(zip.begin(zipSink).ok);
    const std::string mime = "image/openraster";
    ASSERT_TRUE(zip.writeEntry("mimetype", mime.data(), mime.size(), false).ok);

    const std::string stackXml =
        "<?xml version='1.0' encoding='UTF-8'?>\n"
        "<!-- commentaire externe -->\n"
        "<image version=\"0.0.5\" w=\"128\" h=\"96\" xres=\"300\" custom=\"abc\">\n"
        "  <stack isolation=\"isolate\">\n"
        "    <stack name=\"Groupe\" x=\"12\" y=\"8\" opacity=\"0.5\" composite-op=\"svg:multiply\">\n"
        "      <layer name=\"Calque &amp; 1\" src=\"data/l0.png\" x=\"4\" y=\"2\" opacity=\"0.8\""
        " visibility=\"visible\" composite-op=\"krita:unknown_mode\" selected=\"true\"/>\n"
        "      <text name=\"Titre\" x=\"0\" y=\"0\"/>\n"
        "    </stack>\n"
        "  </stack>\n"
        "</image>\n";
    ASSERT_TRUE(zip.writeEntry("stack.xml", stackXml.data(), stackXml.size(), true).ok);
    ASSERT_TRUE(zip.writeEntry("data/l0.png", pngBuf.data().data(), pngBuf.data().size(), false).ok);
    ASSERT_TRUE(zip.finish().ok);

    class Receiver final : public OraLayerReceiver {
    public:
        void onCanvasSize(int w, int h) override { cw = w; ch = h; }
        TileSink* beginLayer(const OraLayerImport& meta) override {
            layers.push_back(meta);
            canvas = std::make_unique<MemoryTileCanvas>(cw, ch);
            return canvas.get();
        }
        int cw = 0, ch = 0;
        std::vector<OraLayerImport> layers;
        std::unique_ptr<MemoryTileCanvas> canvas;
    } rec;

    MemoryByteSource src(zipSink.data());
    FormatStatus st = importOra(src, rec);
    ASSERT_TRUE(st.ok) << st.message;
    ASSERT_EQ(rec.layers.size(), 1u);
    EXPECT_EQ(rec.layers[0].name, "Calque & 1");
    EXPECT_EQ(rec.layers[0].x, 16);
    EXPECT_EQ(rec.layers[0].y, 10);
    EXPECT_NEAR(rec.layers[0].opacity, 0.4f, 1e-4f);
    EXPECT_EQ(rec.layers[0].blendMode, FileBlendMode::Normal);
    EXPECT_GE(st.warnings.size(), 3u); // pile imbriquée + mode inconnu + <text>
    EXPECT_EQ(rec.canvas->getPremulPixel(16, 10), (std::array<std::uint8_t, 4>{50, 100, 150, 255}));
}

// --- Vérification externe par Pillow ------------------------------------------------------------

TEST(FormatsExternalTest, VerifyPngJpegOraPsdWithPillow) {
    if (std::system("python3 -c \"import PIL\" >/dev/null 2>&1") != 0) {
        GTEST_SKIP() << "python3 ou Pillow indisponible";
    }

    esquisse::test::TempDir tmp;
    const std::string pngPath = tmp.file("out.png");
    const std::string jpgPath = tmp.file("out.jpg");
    const std::string oraPath = tmp.file("out.ora");

    // 1. PNG et JPEG 300x270
    MemoryTileCanvas canvas(300, 270);
    canvas.fillRectStraight(20, 20, 80, 80, 220, 40, 30, 255);
    canvas.fillRectStraight(120, 120, 200, 200, 20, 40, 220, 128);

    {
        FileByteSink f(pngPath);
        ASSERT_TRUE(f.isOpen());
        auto st = exportPng(canvas, f, true);
        ASSERT_TRUE(st.ok) << st.message;
        ASSERT_TRUE(f.close());
    }
    {
        FileByteSink f(jpgPath);
        ASSERT_TRUE(f.isOpen());
        auto st = exportJpeg(canvas, f, 92, kDefaultPaperRgb);
        ASSERT_TRUE(st.ok) << st.message;
        ASSERT_TRUE(f.close());
    }

    // 2. ORA 320x280
    MemoryTileCanvas l0(320, 280);
    l0.fillRectStraight(0, 0, 320, 280, 240, 230, 210, 255);
    MemoryTileCanvas l1(320, 280);
    l1.fillRectStraight(30, 30, 180, 180, 100, 150, 200, 255);
    {
        FileByteSink f(oraPath);
        ASSERT_TRUE(f.isOpen());
        std::vector<OraLayerExport> layers = {
            {"Papier", &l0, 0, 0, 1.0f, true, FileBlendMode::Normal},
            {"Lavis", &l1, 0, 0, 0.75f, true, FileBlendMode::Multiply},
        };
        auto st = exportOra(320, 280, layers, f);
        ASSERT_TRUE(st.ok) << st.message;
        ASSERT_TRUE(f.close());
    }

    // 3. PSD 64x48 : un calque masqué dans un groupe
    const std::string psdPath = tmp.file("out.psd");
    {
        std::vector<PsdLayerExport> nodes(2);
        nodes[0].name = "Dossier";
        nodes[0].isGroup = true;
        nodes[0].blendMode = FileBlendMode::PassThrough;
        nodes[1].name = "Aplat";
        nodes[1].parentIndex = 0;
        nodes[1].right = 64;
        nodes[1].bottom = 48;
        nodes[1].readBand = [](int, int rows, std::uint8_t* out) {
            std::memset(out, 90, static_cast<std::size_t>(rows) * 64u * 4u);
            return true;
        };
        nodes[1].mask.present = true;
        nodes[1].mask.defaultValue = 0;
        auto st = exportPsd(psdPath.c_str(), 64, 48, nodes, [](int, int rows, std::uint8_t* out) {
            std::memset(out, 222, static_cast<std::size_t>(rows) * 64u * 4u);
            return true;
        });
        ASSERT_TRUE(st.ok) << st.message;
    }

    const std::string cmd = "python3 -I \"" + scriptPath("verify_with_pillow.py") + "\" \"" +
                            pngPath + "\" \"" + jpgPath + "\" \"" + oraPath + "\" \"" + psdPath + "\"";
    EXPECT_EQ(std::system(cmd.c_str()), 0);
}

// --- Tests PSD ----------------------------------------------------------------------------------

TEST(FormatsPsdTest, ImportGeneratedFixturesAndRejectUnsupported) {
    if (std::system("python3 --version >/dev/null 2>&1") != 0) {
        GTEST_SKIP() << "python3 indisponible";
    }

    esquisse::test::TempDir tmp;
    const std::string cmd = "python3 -I \"" + scriptPath("make_psd_fixture.py") + "\" \"" + tmp.path() + "\"";
    ASSERT_EQ(std::system(cmd.c_str()), 0);

    class Receiver final : public PsdLayerReceiver {
    public:
        void onCanvasSize(int w, int h) override { cw = w; ch = h; }
        TileSink* beginLayer(const PsdLayerImport& meta) override {
            auto c = std::make_unique<MemoryTileCanvas>(cw, ch);
            TileSink* ptr = c.get();
            metas.push_back(meta);
            canvases.push_back(std::move(c));
            return ptr;
        }
        int cw = 0, ch = 0;
        std::vector<PsdLayerImport> metas;
        std::vector<std::unique_ptr<MemoryTileCanvas>> canvases;
    };

    // 1. PSD 2 calques (brut + RLE Multiply 50% + masque ignoré)
    {
        FileByteSource src(tmp.file("two_layers.psd"));
        ASSERT_TRUE(src.isOpen());
        Receiver rec;
        FormatStatus st = importPsd(src, rec);
        ASSERT_TRUE(st.ok) << st.message;
        ASSERT_EQ(rec.cw, 64);
        ASSERT_EQ(rec.ch, 48);
        ASSERT_EQ(rec.metas.size(), 2u);
        EXPECT_FALSE(st.warnings.empty()); // masque de calque ignoré

        EXPECT_EQ(rec.metas[0].name, "Fond");
        EXPECT_EQ(rec.metas[0].blendMode, FileBlendMode::Normal);
        EXPECT_NEAR(rec.metas[0].opacity, 1.0f, 1e-3f);
        EXPECT_EQ(rec.canvases[0]->getPremulPixel(0, 0), (std::array<std::uint8_t, 4>{20, 140, 180, 255}));

        EXPECT_EQ(rec.metas[1].name, "Ombre RLE");
        EXPECT_EQ(rec.metas[1].blendMode, FileBlendMode::Multiply);
        EXPECT_NEAR(rec.metas[1].opacity, 128.0f / 255.0f, 1e-3f);
        EXPECT_EQ(rec.canvases[1]->getPremulPixel(9, 8)[3], 0);
        EXPECT_EQ(rec.canvases[1]->getPremulPixel(10, 8), (std::array<std::uint8_t, 4>{200, 60, 40, 255}));
    }

    // 2. Sans calques -> image composite
    {
        FileByteSource src(tmp.file("composite_only.psd"));
        ASSERT_TRUE(src.isOpen());
        Receiver rec;
        FormatStatus st = importPsd(src, rec);
        ASSERT_TRUE(st.ok) << st.message;
        ASSERT_EQ(rec.metas.size(), 1u);
        EXPECT_EQ(rec.canvases[0]->getPremulPixel(5, 5), (std::array<std::uint8_t, 4>{100, 150, 200, 255}));
    }

    // 3. Formats non pris en charge -> erreur claire
    for (const char* name : {"16bit.psd", "32bit.psd", "cmyk.psd", "lab.psd"}) {
        FileByteSource src(tmp.file(name));
        ASSERT_TRUE(src.isOpen());
        Receiver rec;
        FormatStatus st = importPsd(src, rec);
        EXPECT_FALSE(st.ok) << name;
        EXPECT_EQ(st.error, FormatError::Unsupported) << name;
        EXPECT_NE(st.message.find("non pris"), std::string::npos) << st.message;
    }

    // 4. Groupe PSD aplati (lsct 1 / lsct 3), visibilité, nom Unicode (luni)
    {
        std::vector<std::uint8_t> psd;
        auto push16 = [&](std::uint16_t v) {
            psd.push_back(static_cast<std::uint8_t>((v >> 8) & 0xFF));
            psd.push_back(static_cast<std::uint8_t>(v & 0xFF));
        };
        auto push32 = [&](std::uint32_t v) {
            psd.push_back(static_cast<std::uint8_t>((v >> 24) & 0xFF));
            psd.push_back(static_cast<std::uint8_t>((v >> 16) & 0xFF));
            psd.push_back(static_cast<std::uint8_t>((v >> 8) & 0xFF));
            psd.push_back(static_cast<std::uint8_t>(v & 0xFF));
        };
        auto pushVec16 = [](std::vector<std::uint8_t>& v, std::uint16_t val) {
            v.push_back(static_cast<std::uint8_t>((val >> 8) & 0xFF));
            v.push_back(static_cast<std::uint8_t>(val & 0xFF));
        };
        auto pushVec32 = [](std::vector<std::uint8_t>& v, std::uint32_t val) {
            v.push_back(static_cast<std::uint8_t>((val >> 24) & 0xFF));
            v.push_back(static_cast<std::uint8_t>((val >> 16) & 0xFF));
            v.push_back(static_cast<std::uint8_t>((val >> 8) & 0xFF));
            v.push_back(static_cast<std::uint8_t>(val & 0xFF));
        };

        psd.insert(psd.end(), {'8', 'B', 'P', 'S'});
        push16(1);
        psd.insert(psd.end(), 6, 0);
        push16(4); push32(4); push32(4); push16(8); push16(3);
        push32(0); push32(0);

        std::vector<std::uint8_t> li;
        pushVec16(li, 3); // </Groupe>, Calque interne, Groupe (de bas en haut)

        auto addRec = [&](int w, int h, std::uint8_t op, std::uint8_t flags,
                          const char* name, std::uint32_t lsctType, bool hasLsct,
                          const char* luniAscii) {
            pushVec32(li, 0); pushVec32(li, 0); pushVec32(li, h); pushVec32(li, w);
            pushVec16(li, 4);
            const std::int16_t cids[4] = {-1, 0, 1, 2};
            const std::uint32_t clen = 2u + static_cast<std::uint32_t>(w * h);
            for (int c = 0; c < 4; ++c) {
                pushVec16(li, static_cast<std::uint16_t>(cids[c]));
                pushVec32(li, clen);
            }
            li.insert(li.end(), {'8', 'B', 'I', 'M', 'n', 'o', 'r', 'm'});
            li.push_back(op); li.push_back(0); li.push_back(flags); li.push_back(0);

            std::vector<std::uint8_t> extra;
            pushVec32(extra, 0); pushVec32(extra, 0);
            const std::size_t nlen = std::strlen(name);
            extra.push_back(static_cast<std::uint8_t>(nlen));
            extra.insert(extra.end(), name, name + nlen);
            const std::size_t pad = (4u - ((1u + nlen) % 4u)) % 4u;
            extra.insert(extra.end(), pad, 0);
            if (hasLsct) {
                extra.insert(extra.end(), {'8', 'B', 'I', 'M', 'l', 's', 'c', 't'});
                pushVec32(extra, 4);
                pushVec32(extra, lsctType);
            }
            if (luniAscii) {
                const std::size_t ulen = std::strlen(luniAscii);
                extra.insert(extra.end(), {'8', 'B', 'I', 'M', 'l', 'u', 'n', 'i'});
                pushVec32(extra, static_cast<std::uint32_t>(4 + ulen * 2));
                pushVec32(extra, static_cast<std::uint32_t>(ulen));
                for (std::size_t k = 0; k < ulen; ++k) {
                    extra.push_back(0);
                    extra.push_back(static_cast<std::uint8_t>(luniAscii[k]));
                }
            }
            pushVec32(li, static_cast<std::uint32_t>(extra.size()));
            li.insert(li.end(), extra.begin(), extra.end());
        };

        addRec(0, 0, 255, 0, "</Group>", 3, true, nullptr);
        addRec(4, 4, 255, 0, "Old", 0, false, "CalqueGroupe");
        addRec(0, 0, 128, 0x02, "Grp", 1, true, nullptr); // groupe masqué à ~50%

        // Données de canaux : 0x0, 4x4, 0x0
        for (int c = 0; c < 4; ++c) { pushVec16(li, 0); }
        for (int c = 0; c < 4; ++c) {
            pushVec16(li, 0);
            li.insert(li.end(), 16, static_cast<std::uint8_t>(c == 0 ? 255 : 90));
        }
        for (int c = 0; c < 4; ++c) { pushVec16(li, 0); }
        if (li.size() % 2 == 1) li.push_back(0);

        push32(static_cast<std::uint32_t>(4 + li.size()));
        push32(static_cast<std::uint32_t>(li.size()));
        psd.insert(psd.end(), li.begin(), li.end());
        push16(0);
        psd.insert(psd.end(), 4 * 4 * 4, 0);

        MemoryByteSource src(psd);
        Receiver rec;
        FormatStatus st = importPsd(src, rec);
        ASSERT_TRUE(st.ok) << st.message;
        ASSERT_EQ(rec.metas.size(), 1u);
        EXPECT_EQ(rec.metas[0].name, "CalqueGroupe");
        EXPECT_FALSE(rec.metas[0].visible);
        EXPECT_NEAR(rec.metas[0].opacity, 128.0f / 255.0f, 1e-3f);
        EXPECT_EQ(rec.canvases[0]->getPremulPixel(1, 1), (std::array<std::uint8_t, 4>{90, 90, 90, 255}));
    }
}

// --- Modes de fusion, groupes et masques (évolution 19) ----------------------------------------

constexpr std::array<FileBlendMode, 17> kLayerModes = {
    FileBlendMode::Normal,     FileBlendMode::Multiply,   FileBlendMode::Screen,
    FileBlendMode::Overlay,    FileBlendMode::Darken,     FileBlendMode::Lighten,
    FileBlendMode::ColorDodge, FileBlendMode::Add,        FileBlendMode::SoftLight,
    FileBlendMode::Hue,        FileBlendMode::Color,      FileBlendMode::ColorBurn,
    FileBlendMode::HardLight,  FileBlendMode::Difference, FileBlendMode::Exclusion,
    FileBlendMode::Saturation, FileBlendMode::Luminosity};

/// Masque de toile en mémoire, avec le rectangle aligné sur les tuiles écrites.
struct TestMask {
    std::map<std::pair<int, int>, std::vector<std::uint8_t>> tiles;
    std::uint8_t defaultValue = 255;

    void fill(int x0, int y0, int x1, int y1, std::uint8_t value) {
        for (int y = y0; y < y1; ++y) {
            for (int x = x0; x < x1; ++x) {
                auto& t = tiles[{x / 256, y / 256}];
                if (t.empty()) t.assign(kTilePixels, defaultValue);
                t[static_cast<std::size_t>(y % 256) * 256u + static_cast<std::size_t>(x % 256)] = value;
            }
        }
    }

    std::uint8_t at(int x, int y) const {
        const auto it = tiles.find({x / 256, y / 256});
        if (it == tiles.end()) return defaultValue;
        return it->second[static_cast<std::size_t>(y % 256) * 256u + static_cast<std::size_t>(x % 256)];
    }

    MaskExport toExport(bool enabled = true) const {
        MaskExport m;
        m.present = true;
        m.enabled = enabled;
        m.defaultValue = defaultValue;
        for (const auto& [key, tile] : tiles) {
            const int l = key.first * 256, t = key.second * 256;
            if (!m.hasRect()) {
                m.left = l; m.top = t; m.right = l + 256; m.bottom = t + 256;
            } else {
                m.left = std::min(m.left, l); m.top = std::min(m.top, t);
                m.right = std::max(m.right, l + 256); m.bottom = std::max(m.bottom, t + 256);
            }
        }
        m.readTile = [this](int tx, int ty, std::uint8_t* out) {
            const auto it = tiles.find({tx, ty});
            if (it == tiles.end()) {
                std::memset(out, defaultValue, kTilePixels);
            } else {
                std::memcpy(out, it->second.data(), kTilePixels);
            }
            return true;
        };
        return m;
    }
};

struct MaskCanvas final : public MaskSink {
    std::map<std::pair<int, int>, std::vector<std::uint8_t>> tiles;
    void writeMaskTile(int tx, int ty, const std::uint8_t* gray) override {
        tiles[{tx, ty}].assign(gray, gray + kTilePixels);
    }
};

struct ReadNode {
    std::string name;
    bool isGroup = false;
    int depth = 0;
    float opacity = 1.0f;
    bool visible = true;
    bool collapsed = false;
    FileBlendMode mode = FileBlendMode::Normal;
    std::unique_ptr<MemoryTileCanvas> pixels;
    bool hasMask = false;
    PsdMaskImport mask;
    std::unique_ptr<MaskCanvas> maskTiles;

    std::uint8_t maskAt(int x, int y) const {
        const auto it = maskTiles->tiles.find({x / 256, y / 256});
        if (it == maskTiles->tiles.end()) return mask.defaultValue;
        return it->second[static_cast<std::size_t>(y % 256) * 256u + static_cast<std::size_t>(x % 256)];
    }
};

/// Récepteur ORA et PSD qui enregistre l'arbre dans l'ordre reçu (bas vers haut).
class TreeReceiver final : public OraLayerReceiver, public PsdLayerReceiver {
public:
    explicit TreeReceiver(int maxDepth) : maxDepth_(maxDepth) {}
    void onCanvasSize(int w, int h) override { cw = w; ch = h; }
    int maxGroupDepth() const override { return maxDepth_; }

    TileSink* beginLayer(const OraLayerImport& m) override {
        return addLayer(m.name, m.opacity, m.visible, m.blendMode);
    }
    TileSink* beginLayer(const PsdLayerImport& m) override {
        return addLayer(m.name, m.opacity, m.visible, m.blendMode);
    }
    void endLayer(const OraLayerImport&, TileSink*) override { current_ = -1; }
    void endLayer(const PsdLayerImport&, TileSink*) override { current_ = -1; }
    void beginGroup(const OraGroupImport& m) override {
        addGroup(m.name, m.opacity, m.visible, m.blendMode, false);
    }
    void beginGroup(const PsdGroupImport& m) override {
        addGroup(m.name, m.opacity, m.visible, m.blendMode, m.collapsed);
    }
    void endGroup() override { --depth_; current_ = -1; }
    MaskSink* beginMask(const PsdMaskImport& m) override {
        if (current_ < 0) return nullptr;
        ReadNode& n = nodes[static_cast<std::size_t>(current_)];
        n.hasMask = true;
        n.mask = m;
        n.maskTiles = std::make_unique<MaskCanvas>();
        return n.maskTiles.get();
    }

    const ReadNode* find(const std::string& name) const {
        for (const auto& n : nodes) {
            if (n.name == name) return &n;
        }
        return nullptr;
    }

    int cw = 0, ch = 0;
    int openDepth() const { return depth_; }
    std::vector<ReadNode> nodes;

private:
    TileSink* addLayer(const std::string& name, float opacity, bool visible, FileBlendMode mode) {
        ReadNode n;
        n.name = name; n.depth = depth_; n.opacity = opacity; n.visible = visible; n.mode = mode;
        n.pixels = std::make_unique<MemoryTileCanvas>(cw, ch);
        TileSink* sink = n.pixels.get();
        current_ = static_cast<int>(nodes.size());
        nodes.push_back(std::move(n));
        return sink;
    }
    void addGroup(const std::string& name, float opacity, bool visible, FileBlendMode mode, bool collapsed) {
        ReadNode n;
        n.name = name; n.isGroup = true; n.depth = depth_; n.opacity = opacity; n.visible = visible;
        n.mode = mode; n.collapsed = collapsed;
        current_ = static_cast<int>(nodes.size());
        nodes.push_back(std::move(n));
        ++depth_;
    }

    int maxDepth_;
    int depth_ = 0;
    int current_ = -1;
};

OraLayerExport oraLayer(const char* name, TileSource* src, int parent = -1, float opacity = 1.0f,
                        FileBlendMode mode = FileBlendMode::Normal) {
    OraLayerExport l;
    l.name = name; l.source = src; l.parentIndex = parent; l.opacity = opacity; l.blendMode = mode;
    return l;
}

OraLayerExport oraGroup(const char* name, int parent, FileBlendMode mode, float opacity = 1.0f) {
    OraLayerExport g = oraLayer(name, nullptr, parent, opacity, mode);
    g.isGroup = true;
    return g;
}

/// Décode une image d'une archive .ora en tuiles.
std::unique_ptr<MemoryTileCanvas> readOraPng(const std::vector<std::uint8_t>& ora, const std::string& entry,
                                             int w, int h) {
    MemoryByteSource src(ora);
    ZipReader zip;
    EXPECT_TRUE(zip.open(src).ok);
    const int idx = zip.findEntry(entry);
    if (idx < 0) return nullptr;
    std::vector<std::uint8_t> bytes;
    EXPECT_TRUE(zip.readEntryToMemory(static_cast<std::size_t>(idx), bytes, 1u << 24).ok);
    auto out = std::make_unique<MemoryTileCanvas>(w, h);
    MemoryByteSource png(bytes);
    int pw = 0, ph = 0;
    EXPECT_TRUE(importPng(png, *out, pw, ph).ok);
    return out;
}

std::string readOraText(const std::vector<std::uint8_t>& ora, const std::string& entry) {
    MemoryByteSource src(ora);
    ZipReader zip;
    EXPECT_TRUE(zip.open(src).ok);
    std::vector<std::uint8_t> bytes;
    EXPECT_TRUE(zip.readEntryToMemory(static_cast<std::size_t>(zip.findEntry(entry)), bytes, 1u << 24).ok);
    return std::string(bytes.begin(), bytes.end());
}

bool hasWarning(const FormatStatus& st, const std::string& fragment) {
    return std::any_of(st.warnings.begin(), st.warnings.end(), [&](const std::string& w) {
        return w.find(fragment) != std::string::npos;
    });
}

void expectPixelNear(const MemoryTileCanvas& canvas, int x, int y, std::array<int, 4> expected) {
    const auto p = canvas.getPremulPixel(x, y);
    for (int c = 0; c < 4; ++c) {
        EXPECT_LE(std::abs(static_cast<int>(p[c]) - expected[c]), 1) << "pixel (" << x << "," << y << ") canal " << c;
    }
}

TEST(FormatsBlendTest, SeventeenModesAndPassThroughMapBothWays) {
    for (std::size_t i = 0; i < kLayerModes.size(); ++i) {
        const FileBlendMode mode = kLayerModes[i];
        EXPECT_EQ(static_cast<int>(mode), static_cast<int>(i));
        FileBlendMode back = FileBlendMode::PassThrough;
        EXPECT_TRUE(fileBlendModeFromOra(oraCompositeOpName(mode), back));
        EXPECT_TRUE(back == mode) << "ORA " << i;
        back = FileBlendMode::PassThrough;
        EXPECT_TRUE(fileBlendModeFromPsdKey(psdBlendKey(mode), back));
        EXPECT_TRUE(back == mode) << "PSD " << i;
    }
    FileBlendMode back = FileBlendMode::Normal;
    EXPECT_TRUE(fileBlendModeFromPsdKey("pass", back));
    EXPECT_TRUE(back == FileBlendMode::PassThrough);
    EXPECT_EQ(std::string(psdBlendKey(FileBlendMode::PassThrough)), "pass");
    EXPECT_FALSE(fileBlendModeFromPsdKey("lbrn", back));
    EXPECT_TRUE(back == FileBlendMode::Normal);
    EXPECT_FALSE(fileBlendModeFromOra("krita:inconnu", back));
}

TEST(FormatsOraTest, ThreeLevelGroupsModesAndIsolationRoundtrip) {
    constexpr int W = 32, H = 32;
    MemoryTileCanvas img(W, H);
    img.fillRectStraight(0, 0, W, H, 100, 120, 140, 255);

    std::vector<OraLayerExport> nodes;
    nodes.push_back(oraLayer("Fond", &img));                                 // 0
    nodes.push_back(oraGroup("A", -1, FileBlendMode::PassThrough));          // 1
    nodes.push_back(oraGroup("B", 1, FileBlendMode::Multiply, 0.5f));        // 2
    nodes.push_back(oraGroup("C", 2, FileBlendMode::Normal));                // 3
    std::vector<std::string> names;
    for (std::size_t i = 0; i < kLayerModes.size(); ++i) names.push_back("m" + std::to_string(i));
    for (std::size_t i = 0; i < kLayerModes.size(); ++i) {
        nodes.push_back(oraLayer(names[i].c_str(), &img, 3, 1.0f, kLayerModes[i]));
    }
    nodes.push_back(oraGroup("Vide", -1, FileBlendMode::PassThrough, 0.25f));
    nodes.back().visible = false;

    MemoryByteSink sink;
    FormatStatus st = exportOra(W, H, nodes, sink);
    ASSERT_TRUE(st.ok) << st.message;
    EXPECT_TRUE(hasWarning(st, "Transmettre 'Vide'"));

    const std::string xml = readOraText(sink.data(), "stack.xml");
    EXPECT_NE(xml.find("isolation=\"auto\""), std::string::npos);
    EXPECT_NE(xml.find("composite-op=\"svg:multiply\" isolation=\"isolate\""), std::string::npos);
    EXPECT_NE(xml.find("composite-op=\"svg:plus\""), std::string::npos);
    EXPECT_LT(xml.find("name=\"Vide\""), xml.find("name=\"A\""));   // haut vers bas
    EXPECT_LT(xml.find("name=\"A\""), xml.find("name=\"Fond\""));

    TreeReceiver rec(16);
    MemoryByteSource src(sink.data());
    st = importOra(src, static_cast<OraLayerReceiver&>(rec));
    ASSERT_TRUE(st.ok) << st.message;
    EXPECT_TRUE(st.warnings.empty());
    EXPECT_EQ(rec.openDepth(), 0);
    ASSERT_EQ(rec.nodes.size(), nodes.size());
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        EXPECT_EQ(rec.nodes[i].name, nodes[i].name);
        EXPECT_EQ(rec.nodes[i].isGroup, nodes[i].isGroup);
        EXPECT_TRUE(rec.nodes[i].mode == nodes[i].blendMode) << nodes[i].name;
        EXPECT_NEAR(rec.nodes[i].opacity, nodes[i].opacity, 1e-4f);
        EXPECT_EQ(rec.nodes[i].visible, nodes[i].visible);
    }
    EXPECT_EQ(rec.find("B")->depth, 1);
    EXPECT_EQ(rec.find("C")->depth, 2);
    EXPECT_EQ(rec.find("m16")->depth, 3);
    EXPECT_EQ(rec.find("Vide")->depth, 0);
}

TEST(FormatsOraTest, GroupCompositionInMergedImage) {
    constexpr int W = 8, H = 8;
    MemoryTileCanvas below(W, H), top(W, H);
    below.fillRectStraight(0, 0, W, H, 200, 100, 50, 255);
    top.fillRectStraight(0, 0, W, H, 128, 128, 128, 255);

    auto merged = [&](FileBlendMode groupMode, float opacity, bool childOnTransparent) {
        std::vector<OraLayerExport> nodes;
        if (!childOnTransparent) nodes.push_back(oraLayer("Fond", &below));
        const int group = static_cast<int>(nodes.size());
        nodes.push_back(oraGroup("G", -1, groupMode, opacity));
        nodes.push_back(oraLayer("Haut", &top, group, 1.0f, FileBlendMode::Multiply));
        MemoryByteSink sink;
        EXPECT_TRUE(exportOra(W, H, nodes, sink).ok);
        return readOraPng(sink.data(), "mergedimage.png", W, H);
    };

    // Transmettre opaque : le Produit voit le fond.
    expectPixelNear(*merged(FileBlendMode::PassThrough, 1.0f, false), 2, 2, {100, 50, 25, 255});
    // Transmettre à 50 % : à mi-chemin entre le fond et le résultat.
    expectPixelNear(*merged(FileBlendMode::PassThrough, 0.5f, false), 2, 2, {150, 75, 38, 255});
    // Isolé : le Produit ne voit pas le fond, le groupe Normal recouvre.
    expectPixelNear(*merged(FileBlendMode::Normal, 1.0f, false), 2, 2, {128, 128, 128, 255});
    // Isolé Produit : appliqué une fois, au niveau du groupe.
    expectPixelNear(*merged(FileBlendMode::Multiply, 1.0f, false), 2, 2, {100, 50, 25, 255});
}

TEST(FormatsOraTest, MasksAreBakedWithWarnings) {
    constexpr int W = 300, H = 300;
    MemoryTileCanvas below(W, H), top(W, H);
    below.fillRectStraight(0, 0, W, H, 0, 0, 200, 255);
    top.fillRectStraight(0, 0, W, H, 200, 0, 0, 255);

    TestMask layerMask;                 // cache la colonne gauche
    layerMask.fill(0, 0, 100, H, 0);
    TestMask groupMask;                 // ne révèle que le haut, défaut caché
    groupMask.defaultValue = 0;
    groupMask.fill(0, 0, W, 280, 255);

    std::vector<OraLayerExport> nodes;
    nodes.push_back(oraLayer("Fond", &below));
    nodes.push_back(oraGroup("Dossier", -1, FileBlendMode::Normal));
    nodes.back().mask = groupMask.toExport();
    nodes.push_back(oraLayer("Rouge", &top, 1));
    nodes.back().mask = layerMask.toExport();

    MemoryByteSink sink;
    const FormatStatus st = exportOra(W, H, nodes, sink);
    ASSERT_TRUE(st.ok) << st.message;
    EXPECT_TRUE(hasWarning(st, "calque 'Rouge'"));
    EXPECT_TRUE(hasWarning(st, "groupe 'Dossier'"));
    EXPECT_EQ(readOraText(sink.data(), "stack.xml").find("mask"), std::string::npos);

    const auto png = readOraPng(sink.data(), "data/layer2.png", W, H);
    ASSERT_TRUE(png != nullptr);
    EXPECT_EQ(png->getPremulPixel(10, 10)[3], 0);      // masque du calque
    EXPECT_EQ(png->getPremulPixel(150, 290)[3], 0);    // masque du groupe
    EXPECT_EQ(png->getPremulPixel(270, 10)[3], 255);

    const auto merged = readOraPng(sink.data(), "mergedimage.png", W, H);
    expectPixelNear(*merged, 10, 10, {0, 0, 200, 255});
    expectPixelNear(*merged, 270, 10, {200, 0, 0, 255});
    expectPixelNear(*merged, 270, 290, {0, 0, 200, 255});

    // Masque désactivé : ignoré, avec avertissement.
    nodes[2].mask = layerMask.toExport(false);
    MemoryByteSink second;
    const FormatStatus disabled = exportOra(W, H, nodes, second);
    ASSERT_TRUE(disabled.ok);
    EXPECT_TRUE(hasWarning(disabled, "désactivé"));
    EXPECT_EQ(readOraPng(second.data(), "data/layer2.png", W, H)->getPremulPixel(10, 10)[3], 255);
}

TEST(FormatsOraTest, DepthBeyondReceiverLimitIsFlattenedAndBadTreesRejected) {
    MemoryTileCanvas img(8, 8);
    img.fillRectStraight(0, 0, 8, 8, 10, 20, 30, 255);
    std::vector<OraLayerExport> nodes;
    for (int level = 0; level < 6; ++level) {
        nodes.push_back(oraGroup("g", level - 1, FileBlendMode::PassThrough, level >= 4 ? 0.5f : 1.0f));
    }
    nodes.push_back(oraLayer("feuille", &img, 5));

    MemoryByteSink sink;
    ASSERT_TRUE(exportOra(8, 8, nodes, sink).ok);
    TreeReceiver rec(4);
    MemoryByteSource src(sink.data());
    const FormatStatus st = importOra(src, static_cast<OraLayerReceiver&>(rec));
    ASSERT_TRUE(st.ok) << st.message;
    EXPECT_TRUE(hasWarning(st, "au-delà de 4 niveaux"));
    ASSERT_EQ(rec.nodes.size(), 5u);
    EXPECT_EQ(rec.find("feuille")->depth, 4);
    EXPECT_NEAR(rec.find("feuille")->opacity, 0.25f, 1e-4f);

    std::vector<OraLayerExport> bad = {oraLayer("a", &img), oraLayer("b", &img, 0)};  // parent non groupe
    MemoryByteSink rejected;
    EXPECT_FALSE(exportOra(8, 8, bad, rejected).ok);
    bad = {oraGroup("g", -1, FileBlendMode::PassThrough), oraLayer("dehors", &img),
           oraLayer("dedans", &img, 0)};  // sous-arbre non contigu
    EXPECT_FALSE(exportOra(8, 8, bad, rejected).ok);
}

TEST(FormatsOraTest, PaperMetadataRoundtripPreservesLayerPixels) {
    constexpr int W = 16;
    constexpr int H = 16;
    MemoryTileCanvas img(W, H);
    img.fillRectStraight(2, 3, 6, 5, 180, 90, 45, 200);

    OraDocument doc;
    doc.canvasWidth = W;
    doc.canvasHeight = H;
    doc.paper.present = true;
    doc.paper.colorArgb = 0xFFEFE6D5u;
    doc.paper.grainId = "watercolor";
    doc.paper.grainStrength = 0.085f;

    std::vector<OraLayerExport> layers = {oraLayer("Trait", &img)};
    MemoryByteSink sink;
    const FormatStatus expSt = exportOra(doc, layers, sink);
    ASSERT_TRUE(expSt.ok) << expSt.message;

    const std::string xml = readOraText(sink.data(), "stack.xml");
    EXPECT_NE(xml.find("esquisse:paper-color=\"#FFEFE6D5\""), std::string::npos);
    EXPECT_NE(xml.find("esquisse:paper-grain=\"watercolor\""), std::string::npos);
    EXPECT_NE(xml.find("esquisse:paper-strength=\"0.085\""), std::string::npos);

    class PaperReceiver final : public OraLayerReceiver {
    public:
        void onCanvasSize(int w, int h) override { canvas = std::make_unique<MemoryTileCanvas>(w, h); }
        void onPaper(const OraPaper& p) override {
            paperCalled = true;
            paper = p;
        }
        TileSink* beginLayer(const OraLayerImport& meta) override {
            layerNames.push_back(meta.name);
            return canvas.get();
        }
        bool paperCalled = false;
        OraPaper paper;
        std::vector<std::string> layerNames;
        std::unique_ptr<MemoryTileCanvas> canvas;
    } rec;

    OraDocument importedDoc;
    MemoryByteSource src(sink.data());
    const FormatStatus impSt = importOra(src, rec, &importedDoc);
    ASSERT_TRUE(impSt.ok) << impSt.message;

    EXPECT_TRUE(rec.paperCalled);
    EXPECT_TRUE(importedDoc.paper.present);
    EXPECT_EQ(importedDoc.paper.colorArgb, 0xFFEFE6D5u);
    EXPECT_EQ(importedDoc.paper.grainId, "watercolor");
    EXPECT_NEAR(importedDoc.paper.grainStrength, 0.085f, 1e-4f);
    EXPECT_EQ(rec.paper.colorArgb, importedDoc.paper.colorArgb);
    EXPECT_EQ(rec.paper.grainId, importedDoc.paper.grainId);
    EXPECT_NEAR(rec.paper.grainStrength, importedDoc.paper.grainStrength, 1e-4f);

    ASSERT_EQ(rec.layerNames.size(), 1u);
    EXPECT_EQ(rec.layerNames[0], "Trait");
    ASSERT_NE(rec.canvas, nullptr);
    EXPECT_EQ(rec.canvas->getPremulPixel(4, 5), img.getPremulPixel(4, 5));
    EXPECT_EQ(rec.canvas->getPremulPixel(0, 0), img.getPremulPixel(0, 0));

    // Sans papier renseigné, aucun attribut esquisse:paper-* n'est écrit ni lu.
    MemoryByteSink noPaperSink;
    ASSERT_TRUE(exportOra(W, H, layers, noPaperSink).ok);
    EXPECT_EQ(readOraText(noPaperSink.data(), "stack.xml").find("esquisse:paper-"), std::string::npos);

    PaperReceiver noPaperRec;
    OraDocument noPaperDoc;
    MemoryByteSource noPaperSrc(noPaperSink.data());
    ASSERT_TRUE(importOra(noPaperSrc, noPaperRec, &noPaperDoc).ok);
    EXPECT_FALSE(noPaperRec.paperCalled);
    EXPECT_FALSE(noPaperDoc.paper.present);
}

// --- PSD : groupes et masques ------------------------------------------------------------------

PsdLayerExport psdLayer(const std::string& name, int parent, float opacity, FileBlendMode mode,
                        std::uint8_t value, int width, int height) {
    PsdLayerExport l;
    l.name = name; l.parentIndex = parent; l.opacity = opacity; l.blendMode = mode;
    l.right = width; l.bottom = height;
    l.readBand = [value, width](int, int rows, std::uint8_t* out) {
        for (int i = 0; i < rows * width; ++i) {
            out[i * 4 + 0] = value;
            out[i * 4 + 1] = static_cast<std::uint8_t>(value / 2);
            out[i * 4 + 2] = 7;
            out[i * 4 + 3] = 255;
        }
        return true;
    };
    return l;
}

PsdLayerExport psdGroup(const std::string& name, int parent, float opacity, FileBlendMode mode) {
    PsdLayerExport g;
    g.name = name; g.parentIndex = parent; g.opacity = opacity; g.blendMode = mode; g.isGroup = true;
    return g;
}

TEST(FormatsPsdTest, GroupsAndMasksRoundtrip) {
    constexpr int W = 320, H = 300;
    TestMask layerMask;                        // dégradé sur deux tuiles de large
    for (int x = 0; x < W; ++x) layerMask.fill(x, 10, x + 1, 40, static_cast<std::uint8_t>(x % 256));
    TestMask groupMask;
    groupMask.defaultValue = 0;
    groupMask.fill(20, 260, 60, 290, 200);     // seconde rangée de tuiles
    TestMask empty;                            // « tout cacher » sans tuile
    empty.defaultValue = 0;

    std::vector<PsdLayerExport> nodes;
    nodes.push_back(psdLayer("Fond é", -1, 1.0f, FileBlendMode::Normal, 200, W, H));       // 0
    nodes.push_back(psdGroup("A", -1, 0.3f, FileBlendMode::PassThrough));                 // 1
    nodes.push_back(psdGroup("B", 1, 1.0f, FileBlendMode::Screen));                       // 2
    nodes.back().collapsed = true;
    nodes.back().mask = groupMask.toExport();
    nodes.push_back(psdGroup("C", 2, 0.77f, FileBlendMode::Normal));                      // 3
    nodes.back().visible = false;
    for (std::size_t i = 0; i < kLayerModes.size(); ++i) {
        nodes.push_back(psdLayer("m" + std::to_string(i), 3, static_cast<float>(i + 1) / 19.0f,
                                 kLayerModes[i], static_cast<std::uint8_t>(10 + i), 4, 4));
    }
    nodes.push_back(psdLayer("masqué", -1, 1.0f, FileBlendMode::Normal, 90, W, H));
    nodes.back().mask = layerMask.toExport();
    nodes.push_back(psdLayer("caché", -1, 1.0f, FileBlendMode::Normal, 91, 4, 4));
    nodes.back().mask = empty.toExport(false);
    nodes.push_back(psdGroup("Vide", -1, 1.0f, FileBlendMode::PassThrough));

    esquisse::test::TempDir tmp;
    const std::string path = tmp.file("groupes.psd");
    FormatStatus st = exportPsd(path.c_str(), W, H, nodes, [](int, int rows, std::uint8_t* out) {
        std::memset(out, 255, static_cast<std::size_t>(rows) * W * 4u);
        return true;
    });
    ASSERT_TRUE(st.ok) << st.message;

    TreeReceiver rec(16);
    FileByteSource src(path);
    st = importPsd(src, static_cast<PsdLayerReceiver&>(rec));
    ASSERT_TRUE(st.ok) << st.message;
    EXPECT_TRUE(st.warnings.empty());
    EXPECT_EQ(rec.openDepth(), 0);
    ASSERT_EQ(rec.nodes.size(), nodes.size());
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        const ReadNode& got = rec.nodes[i];
        EXPECT_EQ(got.name, nodes[i].name);
        EXPECT_EQ(got.isGroup, nodes[i].isGroup);
        EXPECT_TRUE(got.mode == nodes[i].blendMode) << nodes[i].name;
        EXPECT_LE(std::fabs(got.opacity - nodes[i].opacity), 1.0f / 255.0f) << nodes[i].name;
        EXPECT_EQ(got.visible, nodes[i].visible);
        EXPECT_EQ(got.hasMask, nodes[i].mask.present) << nodes[i].name;
    }
    EXPECT_EQ(rec.find("m0")->depth, 3);
    EXPECT_TRUE(rec.find("B")->collapsed);
    EXPECT_FALSE(rec.find("C")->collapsed);
    EXPECT_EQ(rec.find("m3")->pixels->getPremulPixel(1, 1), (std::array<std::uint8_t, 4>{13, 6, 7, 255}));
    EXPECT_EQ(rec.find("masqué")->pixels->getPremulPixel(300, 299),
              (std::array<std::uint8_t, 4>{90, 45, 7, 255}));    // le masque ne touche pas aux pixels

    const ReadNode& masked = *rec.find("masqué");
    const ReadNode& group = *rec.find("B");
    EXPECT_TRUE(masked.mask.enabled);
    EXPECT_EQ(masked.mask.defaultValue, 255);
    EXPECT_EQ(group.mask.defaultValue, 0);
    for (int y = 0; y < H; ++y) {
        for (int x = 0; x < W; ++x) {
            ASSERT_EQ(masked.maskAt(x, y), layerMask.at(x, y));
            ASSERT_EQ(group.maskAt(x, y), groupMask.at(x, y));
        }
    }
    const ReadNode& hidden = *rec.find("caché");
    EXPECT_FALSE(hidden.mask.enabled);
    EXPECT_EQ(hidden.mask.defaultValue, 0);
    EXPECT_TRUE(hidden.maskTiles->tiles.empty());

    // Récepteur sans groupes ni masques : aplati, avec avertissements.
    class FlatReceiver final : public PsdLayerReceiver {
    public:
        TileSink* beginLayer(const PsdLayerImport& meta) override {
            metas.push_back(meta);
            return nullptr;
        }
        std::vector<PsdLayerImport> metas;
    } flat;
    FileByteSource again(path);
    st = importPsd(again, flat);
    ASSERT_TRUE(st.ok) << st.message;
    EXPECT_EQ(flat.metas.size(), 1u + kLayerModes.size() + 2u);
    EXPECT_FALSE(flat.metas[1].visible);
    EXPECT_NEAR(flat.metas[1].opacity, (1.0f / 19.0f) * 0.77f * 0.3f, 0.01f);
    EXPECT_TRUE(hasWarning(st, "'B') : mode de fusion"));
    EXPECT_TRUE(hasWarning(st, "ignoré sur 'B'"));

    TreeReceiver shallow(2);
    FileByteSource third(path);
    st = importPsd(third, static_cast<PsdLayerReceiver&>(shallow));
    ASSERT_TRUE(st.ok) << st.message;
    EXPECT_TRUE(hasWarning(st, "au-delà de 2 niveaux"));
    EXPECT_EQ(shallow.find("m0")->depth, 2);
    EXPECT_TRUE(shallow.find("C") == nullptr);
}

TEST(FormatsPsdTest, ExternalFixtureGroupsAndMaskFlags) {
    if (std::system("python3 --version >/dev/null 2>&1") != 0) {
        GTEST_SKIP() << "python3 indisponible";
    }
    esquisse::test::TempDir tmp;
    const std::string cmd = "python3 -I \"" + scriptPath("make_psd_fixture.py") + "\" \"" + tmp.path() + "\"";
    ASSERT_EQ(std::system(cmd.c_str()), 0);

    TreeReceiver rec(16);
    FileByteSource src(tmp.file("groups_masks.psd"));
    ASSERT_TRUE(src.isOpen());
    const FormatStatus st = importPsd(src, static_cast<PsdLayerReceiver&>(rec));
    ASSERT_TRUE(st.ok) << st.message;
    ASSERT_EQ(rec.nodes.size(), 4u);
    EXPECT_EQ(rec.openDepth(), 0);
    EXPECT_EQ(rec.nodes[0].name, "G1");
    EXPECT_TRUE(rec.nodes[0].mode == FileBlendMode::PassThrough);
    EXPECT_TRUE(rec.nodes[1].mode == FileBlendMode::Multiply);   // la clé de lsct prime
    EXPECT_TRUE(rec.nodes[1].collapsed);
    EXPECT_TRUE(rec.nodes[2].mode == FileBlendMode::Normal);
    EXPECT_EQ(rec.nodes[3].name, "Feuille");
    EXPECT_EQ(rec.nodes[3].depth, 3);
    EXPECT_TRUE(rec.nodes[3].mode == FileBlendMode::Add);

    // Masque relatif au calque et inversé : valeurs et couleur par défaut retournées.
    const ReadNode& leaf = rec.nodes[3];
    ASSERT_TRUE(leaf.hasMask);
    EXPECT_EQ(leaf.mask.left, 4);
    EXPECT_EQ(leaf.mask.top, 2);
    EXPECT_EQ(leaf.mask.defaultValue, 255);
    EXPECT_EQ(leaf.maskAt(4, 2), 245);
    EXPECT_EQ(leaf.maskAt(0, 0), 255);
    // Groupe : masque absolu, désactivé.
    const ReadNode& g2 = rec.nodes[1];
    ASSERT_TRUE(g2.hasMask);
    EXPECT_FALSE(g2.mask.enabled);
    EXPECT_EQ(g2.mask.defaultValue, 0);
    EXPECT_EQ(g2.maskAt(1, 1), 180);
    EXPECT_TRUE(hasWarning(st, "vectoriel"));
}

// --- Test pic mémoire 4096×4096 PNG -------------------------------------------------------------

TEST(FormatsMemoryTest, ExportPng4096x4096MemoryPeakUnder2MBPlusOneTileRow) {
    constexpr int W = 4096;
    constexpr int H = 4096;
    constexpr std::size_t kOneTileRowBytes = 16u * kTileBytes; // 4 Mo (16 tuiles de 256 Ko)

    class SyntheticTileSource final : public TileSource {
    public:
        int width() const override { return W; }
        int height() const override { return H; }
        bool readTile(int tx, int ty, std::uint8_t* dst) override {
            const std::uint8_t r = static_cast<std::uint8_t>((tx * 17) & 0xFF);
            const std::uint8_t g = static_cast<std::uint8_t>((ty * 31) & 0xFF);
            for (std::size_t i = 0; i < kTilePixels; ++i) {
                dst[i * 4 + 0] = r;
                dst[i * 4 + 1] = g;
                dst[i * 4 + 2] = static_cast<std::uint8_t>(i & 0xFF);
                dst[i * 4 + 3] = 255;
            }
            sampleHeapPeak();
            return true;
        }
        void sampleHeapPeak() {
#if defined(__GLIBC__) && !defined(ESQUISSE_HAS_ASAN)
            const struct mallinfo2 mi = mallinfo2();
            const std::size_t live = mi.uordblks + mi.hblkhd;
            if (live > baseMallinfo) {
                const std::size_t delta = live - baseMallinfo;
                if (delta > maxMallinfoDelta) maxMallinfoDelta = delta;
            }
#endif
        }
        std::size_t baseMallinfo = 0;
        std::size_t maxMallinfoDelta = 0;
    } tileSrc;

    class CountingSink final : public ByteSink {
    public:
        explicit CountingSink(SyntheticTileSource& s) : sampler(s) {}
        bool write(const void*, std::size_t size) override {
            totalBytes += size;
            sampler.sampleHeapPeak();
            return true;
        }
        SyntheticTileSource& sampler;
        std::size_t totalBytes = 0;
    } sink(tileSrc);

#if defined(__GLIBC__) && !defined(ESQUISSE_HAS_ASAN)
    {
        const struct mallinfo2 mi = mallinfo2();
        tileSrc.baseMallinfo = mi.uordblks + mi.hblkhd;
    }
#endif

    FormatStatus st = exportPng(tileSrc, sink, true);

#if defined(__GLIBC__) && !defined(ESQUISSE_HAS_ASAN)
    EXPECT_GT(tileSrc.maxMallinfoDelta, kOneTileRowBytes);
    const std::size_t glibcExtra =
        (tileSrc.maxMallinfoDelta > kOneTileRowBytes) ? (tileSrc.maxMallinfoDelta - kOneTileRowBytes) : 0;
    EXPECT_LT(glibcExtra, 2u * 1024u * 1024u) << "Surplus total (avec zlib) = " << glibcExtra << " octets";
#endif

    ASSERT_TRUE(st.ok) << st.message;
    EXPECT_GT(sink.totalBytes, 1024u);
}

// --- Fidélité des échanges : écrêtage PSD, papier ORA, luminance ----------------------------------

TEST(FormatsPsdTest, ClippingFlagRoundtrip) {
    constexpr int W = 16, H = 16;
    std::vector<PsdLayerExport> nodes;
    nodes.push_back(psdLayer("base", -1, 1.0f, FileBlendMode::Normal, 200, W, H));
    nodes.push_back(psdLayer("écrêté", -1, 0.5f, FileBlendMode::Multiply, 90, W, H));
    nodes.back().clip = true;
    nodes.push_back(psdGroup("G", -1, 1.0f, FileBlendMode::PassThrough));
    nodes.push_back(psdLayer("base G", 2, 1.0f, FileBlendMode::Normal, 50, W, H));
    nodes.push_back(psdLayer("écrêté G", 2, 1.0f, FileBlendMode::Normal, 60, W, H));
    nodes.back().clip = true;

    esquisse::test::TempDir tmp;
    const auto white = [](int, int rows, std::uint8_t* out) {
        std::memset(out, 255, static_cast<std::size_t>(rows) * W * 4u);
        return true;
    };
    class ClipReceiver final : public PsdLayerReceiver {
    public:
        TileSink* beginLayer(const PsdLayerImport& meta) override {
            metas.push_back(meta);
            return nullptr;
        }
        int maxGroupDepth() const override { return 4; }
        std::vector<PsdLayerImport> metas;
    };

    const std::string path = tmp.file("clip.psd");
    ASSERT_TRUE(exportPsd(path.c_str(), W, H, nodes, white).ok);
    ClipReceiver rec;
    FileByteSource src(path);
    const FormatStatus st = importPsd(src, rec);
    ASSERT_TRUE(st.ok) << st.message;
    EXPECT_TRUE(st.warnings.empty());
    ASSERT_EQ(rec.metas.size(), 4u);
    const bool expected[4] = {false, true, false, true};
    for (std::size_t i = 0; i < 4u; ++i) EXPECT_EQ(rec.metas[i].clip, expected[i]) << rec.metas[i].name;

    // Second aller-retour depuis ce qui a été lu : l'écrêtage ne dérive pas.
    std::vector<PsdLayerExport> again;
    for (const PsdLayerImport& m : rec.metas) {
        again.push_back(psdLayer(m.name, -1, m.opacity, m.blendMode, 10, W, H));
        again.back().clip = m.clip;
    }
    const std::string path2 = tmp.file("clip2.psd");
    ASSERT_TRUE(exportPsd(path2.c_str(), W, H, again, white).ok);
    ClipReceiver rec2;
    FileByteSource src2(path2);
    ASSERT_TRUE(importPsd(src2, rec2).ok);
    ASSERT_EQ(rec2.metas.size(), 4u);
    for (std::size_t i = 0; i < 4u; ++i) EXPECT_EQ(rec2.metas[i].clip, expected[i]);
}

TEST(FormatsPsdTest, WriteFailuresAreReported) {
    std::vector<PsdLayerExport> nodes = {psdLayer("a", -1, 1.0f, FileBlendMode::Normal, 200, 64, 64)};
    const auto white = [](int, int rows, std::uint8_t* out) {
        std::memset(out, 255, static_cast<std::size_t>(rows) * 64u * 4u);
        return true;
    };
    esquisse::test::TempDir tmp;
    const FormatStatus missing = exportPsd((tmp.path() + "/absent/x.psd").c_str(), 64, 64, nodes, white);
    EXPECT_FALSE(missing.ok);
    EXPECT_TRUE(missing.error == FormatError::IoError);
    if (std::filesystem::exists("/dev/full")) {   // disque plein
        const FormatStatus full = exportPsd("/dev/full", 64, 64, nodes, white);
        EXPECT_FALSE(full.ok);
        EXPECT_TRUE(full.error == FormatError::IoError);
    }
    nodes[0].readBand = [](int, int, std::uint8_t*) { return false; };
    const FormatStatus unread = exportPsd(tmp.file("x.psd").c_str(), 64, 64, nodes, white);
    EXPECT_FALSE(unread.ok);
    EXPECT_TRUE(unread.error == FormatError::IoError);
}

/// Papier lu dans une archive dont la pile racine porte `attrs`.
OraDocument importPaper(const std::string& attrs, FormatStatus& st) {
    MemoryByteSink sink;
    ZipWriter zip;
    EXPECT_TRUE(zip.begin(sink).ok);
    EXPECT_TRUE(zip.writeEntry("mimetype", "image/openraster", 16, false).ok);
    const std::string xml = "<image w=\"8\" h=\"8\"><stack " + attrs + "/></image>";
    EXPECT_TRUE(zip.writeEntry("stack.xml", xml.data(), xml.size(), true).ok);
    EXPECT_TRUE(zip.finish().ok);
    TreeReceiver rec(4);
    OraDocument doc;
    MemoryByteSource src(sink.data());
    st = importOra(src, static_cast<OraLayerReceiver&>(rec), &doc);
    return doc;
}

TEST(FormatsOraTest, PaperGrainIdRoundtripAndBounds) {
    MemoryTileCanvas img(8, 8);
    OraDocument doc;
    doc.canvasWidth = doc.canvasHeight = 8;
    doc.paper.present = true;
    doc.paper.colorArgb = 0xFF102030u;
    doc.paper.grainStrength = 0.25f;
    doc.paper.grainId = "aquarelle <300 g> & \"torchon\"";
    std::vector<OraLayerExport> layers = {oraLayer("a", &img)};
    MemoryByteSink sink;
    ASSERT_TRUE(exportOra(doc, layers, sink).ok);
    OraDocument read;
    TreeReceiver rec(4);
    MemoryByteSource src(sink.data());
    ASSERT_TRUE(importOra(src, static_cast<OraLayerReceiver&>(rec), &read).ok);
    EXPECT_EQ(read.paper.grainId, doc.paper.grainId);
    EXPECT_EQ(read.paper.colorArgb, doc.paper.colorArgb);
    EXPECT_FLOAT_EQ(read.paper.grainStrength, 0.25f);

    // Grain seul : le papier est bien signalé, avec la couleur par défaut.
    FormatStatus st;
    const OraDocument alone = importPaper("esquisse:paper-grain=\"kraft\"", st);
    ASSERT_TRUE(st.ok) << st.message;
    EXPECT_TRUE(alone.paper.present);
    EXPECT_EQ(alone.paper.grainId, "kraft");
    EXPECT_EQ(alone.paper.colorArgb & 0xFFFFFFu, kDefaultPaperRgb);

    // Identifiant démesuré : ignoré à la lecture comme à l'écriture.
    const std::string huge(5000, 'g');
    const OraDocument bounded = importPaper("esquisse:paper-grain=\"" + huge + "\"", st);
    ASSERT_TRUE(st.ok);
    EXPECT_TRUE(bounded.paper.grainId.empty());
    EXPECT_FALSE(bounded.paper.present);
    EXPECT_FALSE(st.warnings.empty());
    doc.paper.grainId = huge;
    MemoryByteSink hugeSink;
    st = exportOra(doc, layers, hugeSink);
    ASSERT_TRUE(st.ok);
    EXPECT_TRUE(hasWarning(st, "trop long"));
    EXPECT_EQ(readOraText(hugeSink.data(), "stack.xml").find("esquisse:paper-grain"), std::string::npos);
}

TEST(FormatsOraTest, PaperIsComposedIntoMergedImageOnlyOnRequest) {
    constexpr int W = 300, H = 40;             // deux tuiles de large : le motif doit se répéter
    MemoryTileCanvas img(W, H);
    img.fillRectStraight(0, 0, 100, H, 100, 150, 200, 255);
    img.fillRectStraight(100, 0, 200, H, 100, 150, 200, 128);
    OraPaper paper;
    paper.present = true;
    paper.colorArgb = 0xFF806040u;
    paper.grainStrength = 0.0f;
    std::vector<OraLayerExport> layers = {oraLayer("a", &img)};

    MemoryByteSink plain;
    ASSERT_TRUE(exportOra(W, H, layers, plain, paper).ok);
    const auto transparent = readOraPng(plain.data(), "mergedimage.png", W, H);
    EXPECT_EQ(transparent->getPremulPixel(290, 5)[3], 0);

    OraExportOptions options;
    options.paperInMergedImage = true;
    MemoryByteSink onPaper;
    ASSERT_TRUE(exportOra(W, H, layers, onPaper, paper, options).ok);
    using Px = std::array<std::uint8_t, 4>;
    const auto merged = readOraPng(onPaper.data(), "mergedimage.png", W, H);
    EXPECT_EQ(merged->getPremulPixel(290, 5), (Px{0x80, 0x60, 0x40, 255}));
    EXPECT_EQ(merged->getPremulPixel(50, 5), (Px{100, 150, 200, 255}));
    const Px half = merged->getPremulPixel(150, 5);
    EXPECT_NEAR(half[0], (100 + 0x80) / 2, 1);
    EXPECT_NEAR(half[2], (200 + 0x40) / 2, 1);
    EXPECT_EQ(half[3], 255);
    const auto thumb = readOraPng(onPaper.data(), "Thumbnails/thumbnail.png", 256, 34);
    EXPECT_EQ(thumb->getPremulPixel(250, 5), (Px{0x80, 0x60, 0x40, 255}));
    // Les calques eux-mêmes restent sans papier.
    EXPECT_EQ(readOraPng(onPaper.data(), "data/layer0.png", W, H)->getPremulPixel(290, 5)[3], 0);

    // Avec grain : même formule que l'affichage, motif répété toutes les 256 px.
    paper.grainStrength = 0.5f;
    MemoryByteSink grained;
    ASSERT_TRUE(exportOra(W, H, layers, grained, paper, options).ok);
    const auto textured = readOraPng(grained.data(), "mergedimage.png", W, H);
    const auto pattern = pixel_math::buildPaperGrainTexture();
    bool varies = false;
    for (int x = 200; x < W; ++x) {
        const float delta = (static_cast<float>(pattern[static_cast<std::size_t>(5 * 256 + x % 256)]) / 255.0f - 0.5f) * 0.5f;
        const Px got = textured->getPremulPixel(x, 5);
        ASSERT_EQ(got[0], pixel_math::floatToByte(0x80 / 255.0f + delta)) << x;
        varies = varies || got[0] != 0x80;
    }
    EXPECT_TRUE(varies);

    // Sans papier renseigné, l'option ne fabrique pas de fond.
    MemoryByteSink noPaper;
    ASSERT_TRUE(exportOra(W, H, layers, noPaper, OraPaper{}, options).ok);
    EXPECT_EQ(readOraPng(noPaper.data(), "mergedimage.png", W, H)->getPremulPixel(290, 5)[3], 0);
}

TEST(FormatsBlendTest, LuminanceMatchesTheDisplay) {
    using Blend = void (*)(std::uint8_t*, std::uint8_t, std::uint8_t, std::uint8_t, std::uint8_t);
    const std::pair<FileBlendMode, Blend> modes[] = {
        {FileBlendMode::Hue, [](std::uint8_t* d, std::uint8_t r, std::uint8_t g, std::uint8_t b, std::uint8_t a) { pixel_math::blendHue(d, r, g, b, a); }},
        {FileBlendMode::Color, [](std::uint8_t* d, std::uint8_t r, std::uint8_t g, std::uint8_t b, std::uint8_t a) { pixel_math::blendColor(d, r, g, b, a); }},
        {FileBlendMode::Saturation, [](std::uint8_t* d, std::uint8_t r, std::uint8_t g, std::uint8_t b, std::uint8_t a) { pixel_math::blendSaturation(d, r, g, b, a); }},
        {FileBlendMode::Luminosity, [](std::uint8_t* d, std::uint8_t r, std::uint8_t g, std::uint8_t b, std::uint8_t a) { pixel_math::blendLuminosity(d, r, g, b, a); }},
    };
    const int v[] = {0, 40, 128, 200, 255};
    EXPECT_FLOAT_EQ(detail::lum(1, 0, 0), pixel_math::blendLum(1, 0, 0));
    EXPECT_FLOAT_EQ(detail::lum(0, 1, 0), pixel_math::blendLum(0, 1, 0));
    EXPECT_FLOAT_EQ(detail::lum(0, 0, 1), pixel_math::blendLum(0, 0, 1));
    int worst = 0;
    for (const auto& [mode, display] : modes) {
        for (int i = 0; i < 125 * 125; i += 7) {
            const int s = i % 125, d = i / 125;
            const std::uint8_t src[4] = {static_cast<std::uint8_t>(v[s % 5]), static_cast<std::uint8_t>(v[s / 5 % 5]),
                                         static_cast<std::uint8_t>(v[s / 25]), 255};
            std::uint8_t file[4] = {static_cast<std::uint8_t>(v[d % 5]), static_cast<std::uint8_t>(v[d / 5 % 5]),
                                    static_cast<std::uint8_t>(v[d / 25]), 255};
            std::uint8_t screen[4];
            std::memcpy(screen, file, 4);
            blendPremulPixel(file, src, 1.0f, mode);
            display(screen, src[0], src[1], src[2], src[3]);
            for (int c = 0; c < 4; ++c) worst = std::max(worst, std::abs(file[c] - screen[c]));
        }
    }
    EXPECT_LE(worst, 1);
}

} // namespace
} // namespace esquisse::formats::test
