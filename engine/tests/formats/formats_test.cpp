#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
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

TEST(FormatsExternalTest, VerifyPngJpegOraWithPillow) {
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

    const std::string cmd = "python3 -I \"" + scriptPath("verify_with_pillow.py") + "\" \"" +
                            pngPath + "\" \"" + jpgPath + "\" \"" + oraPath + "\"";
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

} // namespace
} // namespace esquisse::formats::test
