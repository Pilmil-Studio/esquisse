#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "doc/crc32.hpp"
#include "doc/sha256.hpp"
#include "formats/FormatTypes.hpp"
#include "formats/OraCodec.hpp"
#include "formats/PerceptualHash.hpp"
#include "formats/PngCodec.hpp"
#include "formats/Premul.hpp"
#include "formats/ZipCodec.hpp"
#include "../doc/test_temp_dir.hpp"
#include "tiles/TileConstants.hpp"

namespace esquisse::formats::test {
namespace {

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

private:
    int w_ = 0;
    int h_ = 0;
    int tilesX_ = 0;
    int tilesY_ = 0;
    std::vector<std::vector<std::uint8_t>> tiles_;
};

std::vector<std::uint8_t> makeGradientImage(int w, int h, int channels) {
    std::vector<std::uint8_t> buf(static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * channels);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const std::size_t idx = (static_cast<std::size_t>(y) * w + x) * channels;
            buf[idx + 0] = static_cast<std::uint8_t>((x * 255) / std::max(1, w - 1));
            buf[idx + 1] = static_cast<std::uint8_t>((y * 255) / std::max(1, h - 1));
            buf[idx + 2] = static_cast<std::uint8_t>(((x + y) * 127) / std::max(1, w + h - 2));
            if (channels == 4) {
                buf[idx + 3] = 255u;
            }
        }
    }
    return buf;
}

std::vector<std::uint8_t> makeSyntheticDrawing(int w, int h) {
    std::vector<std::uint8_t> buf(static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 3u, 245u);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const std::size_t idx = (static_cast<std::size_t>(y) * w + x) * 3u;
            // Fond dégradé doux asymétrique + formes géométriques contrastées
            const int bgR = 235 - (x * 40) / w;
            const int bgG = 225 - (y * 50) / h;
            const int bgB = 210;
            buf[idx + 0] = static_cast<std::uint8_t>(bgR);
            buf[idx + 1] = static_cast<std::uint8_t>(bgG);
            buf[idx + 2] = static_cast<std::uint8_t>(bgB);

            const int dx = x - w / 3;
            const int dy = y - h / 3;
            if (dx * dx + dy * dy < (w / 5) * (w / 5)) {
                buf[idx + 0] = 32;
                buf[idx + 1] = 48;
                buf[idx + 2] = 96;
            }
            if (x > (w * 5) / 8 && x < (w * 7) / 8 && y > h / 2 && y < (h * 7) / 8) {
                buf[idx + 0] = 180;
                buf[idx + 1] = 45;
                buf[idx + 2] = 30;
            }
            // Trait fin diagonal
            if (std::abs((y - h / 6) * w - (x - w / 8) * (h / 2)) < w * 2) {
                buf[idx + 0] = 20;
                buf[idx + 1] = 20;
                buf[idx + 2] = 25;
            }
        }
    }
    return buf;
}

std::vector<std::uint8_t> boxBlur3x3(const std::vector<std::uint8_t>& src, int w, int h) {
    std::vector<std::uint8_t> out(src.size());
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            for (int c = 0; c < 3; ++c) {
                int sum = 0;
                int cnt = 0;
                for (int ky = -1; ky <= 1; ++ky) {
                    for (int kx = -1; kx <= 1; ++kx) {
                        const int sx = std::clamp(x + kx, 0, w - 1);
                        const int sy = std::clamp(y + ky, 0, h - 1);
                        sum += src[(static_cast<std::size_t>(sy) * w + sx) * 3u + c];
                        ++cnt;
                    }
                }
                out[(static_cast<std::size_t>(y) * w + x) * 3u + c] = static_cast<std::uint8_t>(sum / cnt);
            }
        }
    }
    return out;
}

std::vector<std::uint8_t> resizeBilinearRgb(const std::vector<std::uint8_t>& src, int sw, int sh, int dw, int dh) {
    std::vector<std::uint8_t> out(static_cast<std::size_t>(dw) * static_cast<std::size_t>(dh) * 3u);
    for (int y = 0; y < dh; ++y) {
        const double fy = (static_cast<double>(y) + 0.5) * sh / dh - 0.5;
        const int y0 = std::clamp(static_cast<int>(std::floor(fy)), 0, sh - 1);
        const int y1 = std::clamp(y0 + 1, 0, sh - 1);
        const double wy = fy - std::floor(fy);
        for (int x = 0; x < dw; ++x) {
            const double fx = (static_cast<double>(x) + 0.5) * sw / dw - 0.5;
            const int x0 = std::clamp(static_cast<int>(std::floor(fx)), 0, sw - 1);
            const int x1 = std::clamp(x0 + 1, 0, sw - 1);
            const double wx = fx - std::floor(fx);
            for (int c = 0; c < 3; ++c) {
                const double v00 = src[(static_cast<std::size_t>(y0) * sw + x0) * 3u + c];
                const double v10 = src[(static_cast<std::size_t>(y0) * sw + x1) * 3u + c];
                const double v01 = src[(static_cast<std::size_t>(y1) * sw + x0) * 3u + c];
                const double v11 = src[(static_cast<std::size_t>(y1) * sw + x1) * 3u + c];
                const double v0 = v00 * (1.0 - wx) + v10 * wx;
                const double v1 = v01 * (1.0 - wx) + v11 * wx;
                const int val = static_cast<int>(std::lround(v0 * (1.0 - wy) + v1 * wy));
                out[(static_cast<std::size_t>(y) * dw + x) * 3u + c] =
                    static_cast<std::uint8_t>(std::clamp(val, 0, 255));
            }
        }
    }
    return out;
}

/// Simule une recompression JPEG (sous-échantillonnage 4:2:0 + quantification par blocs 8x8).
std::vector<std::uint8_t> simulateJpegQuantization(const std::vector<std::uint8_t>& src, int w, int h) {
    std::vector<std::uint8_t> out = src;
    for (int by = 0; by < h; by += 4) {
        for (int bx = 0; bx < w; bx += 4) {
            int sumR = 0, sumG = 0, sumB = 0, cnt = 0;
            for (int y = by; y < std::min(h, by + 4); ++y) {
                for (int x = bx; x < std::min(w, bx + 4); ++x) {
                    const std::size_t idx = (static_cast<std::size_t>(y) * w + x) * 3u;
                    sumR += src[idx + 0];
                    sumG += src[idx + 1];
                    sumB += src[idx + 2];
                    ++cnt;
                }
            }
            const int avgR = sumR / cnt;
            const int avgG = sumG / cnt;
            const int avgB = sumB / cnt;
            for (int y = by; y < std::min(h, by + 4); ++y) {
                for (int x = bx; x < std::min(w, bx + 4); ++x) {
                    const std::size_t idx = (static_cast<std::size_t>(y) * w + x) * 3u;
                    for (int c = 0; c < 3; ++c) {
                        const int avg = (c == 0) ? avgR : (c == 1 ? avgG : avgB);
                        const int mixed = (static_cast<int>(src[idx + c]) * 3 + avg) / 4;
                        const int quant = std::clamp((mixed / 8) * 8 + 4, 0, 255);
                        out[idx + c] = static_cast<std::uint8_t>(quant);
                    }
                }
            }
        }
    }
    return out;
}

std::uint32_t readBe32Test(const std::uint8_t* p) {
    return (static_cast<std::uint32_t>(p[0]) << 24) |
           (static_cast<std::uint32_t>(p[1]) << 16) |
           (static_cast<std::uint32_t>(p[2]) << 8) |
           static_cast<std::uint32_t>(p[3]);
}

void writeBe32Test(std::uint8_t* p, std::uint32_t v) {
    p[0] = static_cast<std::uint8_t>((v >> 24) & 0xFFu);
    p[1] = static_cast<std::uint8_t>((v >> 16) & 0xFFu);
    p[2] = static_cast<std::uint8_t>((v >> 8) & 0xFFu);
    p[3] = static_cast<std::uint8_t>(v & 0xFFu);
}

std::size_t findPngChunkOffset(const std::vector<std::uint8_t>& png, const char type[4]) {
    std::size_t pos = 8;
    while (pos + 12 <= png.size()) {
        const std::uint32_t len = readBe32Test(png.data() + pos);
        if (std::memcmp(png.data() + pos + 4, type, 4) == 0) {
            return pos;
        }
        pos += 12u + len;
    }
    return std::string::npos;
}

void updatePngChunkCrc(std::vector<std::uint8_t>& png, std::size_t chunkOffset) {
    const std::uint32_t len = readBe32Test(png.data() + chunkOffset);
    const std::uint32_t crc = crc32(png.data() + chunkOffset + 4, 4u + len);
    writeBe32Test(png.data() + chunkOffset + 8u + len, crc);
}

std::unique_ptr<MemoryTileCanvas> makeDemoCanvas(int w, int h, bool withFineStrokes = true) {
    auto canvas = std::make_unique<MemoryTileCanvas>(w, h);
    canvas->fillRectStraight(0, 0, w, h, 244, 240, 232, 255);
    canvas->fillRectStraight(w / 8, h / 8, w / 2, h / 2, 42, 76, 130, 255);
    canvas->fillRectStraight(w / 3, h / 3, (w * 7) / 8, (h * 7) / 8, 190, 68, 52, 180);
    if (withFineStrokes) {
        for (int i = 0; i < std::min(w, h); ++i) {
            canvas->setStraightPixel(i, i, 15, 20, 25, 255);
            if (w - 1 - i >= 0) {
                canvas->setStraightPixel(w - 1 - i, i / 2, 220, 160, 40, 220);
            }
        }
    }
    return canvas;
}

// --- Tests PerceptualHash -----------------------------------------------------------------------

TEST(PerceptualHashTest, HexHelpersAndHammingDistance) {
    EXPECT_EQ(formatHex64(0x0123456789abcdefULL), "0123456789abcdef");
    EXPECT_EQ(formatHex64(0ULL), "0000000000000000");
    EXPECT_EQ(formatHex64(0xFFFFFFFFFFFFFFFFULL), "ffffffffffffffff");

    std::uint64_t parsed = 0;
    EXPECT_TRUE(parseHex64("0123456789ABCDEF", parsed));
    EXPECT_EQ(parsed, 0x0123456789abcdefULL);
    EXPECT_FALSE(parseHex64("012345", parsed));
    EXPECT_FALSE(parseHex64("0123456789abcdeg", parsed));

    EXPECT_EQ(hammingDistance64(0ULL, 0ULL), 0);
    EXPECT_EQ(hammingDistance64(0ULL, 0xFFFFFFFFFFFFFFFFULL), 64);
    EXPECT_EQ(hammingDistance64(0x0F0F0F0F0F0F0F0FULL, 0x0000000000000000ULL), 32);

    const std::string id = isccStyleVisualId(0x1234ULL, 0xabcdULL);
    EXPECT_EQ(id, "ESQ-SB1:0000000000001234:000000000000abcd");
}

TEST(PerceptualHashTest, UniformCheckerboardGradientAndSmallImages) {
    // Image uniforme : dhash vaut 0 et bit DC (bit 0) de phash vaut 0
    std::vector<std::uint8_t> uniform(128u * 128u * 3u, 180u);
    PerceptualHashes uniformHash{};
    ASSERT_TRUE(computePerceptualHashes(uniform.data(), 128, 128, 3, uniformHash));
    EXPECT_EQ(uniformHash.dhash64, 0ULL);
    EXPECT_EQ(uniformHash.phash64 & 1ULL, 0ULL);

    // Damier
    std::vector<std::uint8_t> checker(128u * 128u * 3u);
    for (int y = 0; y < 128; ++y) {
        for (int x = 0; x < 128; ++x) {
            const std::uint8_t v = (((x / 16) + (y / 16)) % 2 == 0) ? 240u : 20u;
            const std::size_t idx = (static_cast<std::size_t>(y) * 128u + x) * 3u;
            checker[idx + 0] = v;
            checker[idx + 1] = v;
            checker[idx + 2] = v;
        }
    }
    PerceptualHashes checkerHash{};
    ASSERT_TRUE(computePerceptualHashes(checker.data(), 128, 128, 3, checkerHash));
    EXPECT_NE(checkerHash.phash64, 0ULL);

    // Dégradé
    const auto grad = makeGradientImage(128, 128, 3);
    PerceptualHashes gradHash{};
    ASSERT_TRUE(computePerceptualHashes(grad.data(), 128, 128, 3, gradHash));
    EXPECT_NE(gradHash.phash64, checkerHash.phash64);
    EXPECT_GT(hammingDistance64(gradHash.phash64, checkerHash.phash64), kDefaultPhashMaxDist);

    // Très petites dimensions (< 32 et < 9) et dimensions non divisibles
    for (const auto& dims : std::vector<std::pair<int, int>>{{1, 1}, {5, 7}, {17, 31}, {33, 65}}) {
        const auto small = makeGradientImage(dims.first, dims.second, 4);
        PerceptualHashes h{};
        EXPECT_TRUE(computePerceptualHashes(small.data(), dims.first, dims.second, 4, h));
    }
}

TEST(PerceptualHashTest, AlphaCompositedOnWhiteMatchesPrecompositedRgb) {
    constexpr int W = 64, H = 64;
    std::vector<std::uint8_t> rgba(static_cast<std::size_t>(W) * H * 4u);
    std::vector<std::uint8_t> rgbOnWhite(static_cast<std::size_t>(W) * H * 3u);
    for (int y = 0; y < H; ++y) {
        for (int x = 0; x < W; ++x) {
            const std::uint8_t r = static_cast<std::uint8_t>((x * 4) % 256);
            const std::uint8_t g = static_cast<std::uint8_t>((y * 4) % 256);
            const std::uint8_t b = 120u;
            const std::uint8_t a = static_cast<std::uint8_t>((x + y) * 2 % 256);
            const std::size_t i4 = (static_cast<std::size_t>(y) * W + x) * 4u;
            const std::size_t i3 = (static_cast<std::size_t>(y) * W + x) * 3u;
            rgba[i4 + 0] = r;
            rgba[i4 + 1] = g;
            rgba[i4 + 2] = b;
            rgba[i4 + 3] = a;
            rgbOnWhite[i3 + 0] = static_cast<std::uint8_t>((r * a + 255u * (255u - a) + 127u) / 255u);
            rgbOnWhite[i3 + 1] = static_cast<std::uint8_t>((g * a + 255u * (255u - a) + 127u) / 255u);
            rgbOnWhite[i3 + 2] = static_cast<std::uint8_t>((b * a + 255u * (255u - a) + 127u) / 255u);
        }
    }
    PerceptualHashes hRgba{}, hRgb{};
    ASSERT_TRUE(computePerceptualHashes(rgba.data(), W, H, 4, hRgba));
    ASSERT_TRUE(computePerceptualHashes(rgbOnWhite.data(), W, H, 3, hRgb));
    EXPECT_EQ(hRgba.phash64, hRgb.phash64);
    EXPECT_EQ(hRgba.dhash64, hRgb.dhash64);
}

TEST(PerceptualHashTest, StabilityUnderNoiseBlurResizeAndJpegSimulation) {
    constexpr int W = 256, H = 256;
    const auto orig = makeSyntheticDrawing(W, H);
    PerceptualHashes origHash{};
    ASSERT_TRUE(computePerceptualHashes(orig.data(), W, H, 3, origHash));

    // 1. Bruit léger déterministe (+/- 5)
    auto noisy = orig;
    for (std::size_t i = 0; i < noisy.size(); ++i) {
        const int delta = static_cast<int>((i * 37u) % 11u) - 5;
        noisy[i] = static_cast<std::uint8_t>(std::clamp(static_cast<int>(noisy[i]) + delta, 0, 255));
    }
    PerceptualHashes noisyHash{};
    ASSERT_TRUE(computePerceptualHashes(noisy.data(), W, H, 3, noisyHash));
    EXPECT_LE(hammingDistance64(origHash.phash64, noisyHash.phash64), kDefaultPhashMaxDist);
    EXPECT_LE(hammingDistance64(origHash.dhash64, noisyHash.dhash64), kDefaultDhashMaxDist);

    // 2. Flou 3x3
    const auto blurred = boxBlur3x3(orig, W, H);
    PerceptualHashes blurHash{};
    ASSERT_TRUE(computePerceptualHashes(blurred.data(), W, H, 3, blurHash));
    EXPECT_LE(hammingDistance64(origHash.phash64, blurHash.phash64), kDefaultPhashMaxDist);
    EXPECT_LE(hammingDistance64(origHash.dhash64, blurHash.dhash64), kDefaultDhashMaxDist);

    // 3. Redimensionnement 256 -> 160
    const auto resized = resizeBilinearRgb(orig, W, H, 160, 160);
    PerceptualHashes resizeHash{};
    ASSERT_TRUE(computePerceptualHashes(resized.data(), 160, 160, 3, resizeHash));
    EXPECT_LE(hammingDistance64(origHash.phash64, resizeHash.phash64), kDefaultPhashMaxDist);
    EXPECT_LE(hammingDistance64(origHash.dhash64, resizeHash.dhash64), kDefaultDhashMaxDist);

    // 4. Simulation quantification JPEG
    const auto jpegSim = simulateJpegQuantization(orig, W, H);
    PerceptualHashes jpegHash{};
    ASSERT_TRUE(computePerceptualHashes(jpegSim.data(), W, H, 3, jpegHash));
    EXPECT_LE(hammingDistance64(origHash.phash64, jpegHash.phash64), kDefaultPhashMaxDist);
    EXPECT_LE(hammingDistance64(origHash.dhash64, jpegHash.dhash64), kDefaultDhashMaxDist);

    // 5. Image totalement différente (inversée) : forte divergence
    auto inverted = orig;
    for (auto& b : inverted) {
        b = static_cast<std::uint8_t>(255u - b);
    }
    PerceptualHashes invHash{};
    ASSERT_TRUE(computePerceptualHashes(inverted.data(), W, H, 3, invHash));
    EXPECT_GT(hammingDistance64(origHash.phash64, invHash.phash64), kDefaultPhashMaxDist);
    EXPECT_GT(hammingDistance64(origHash.dhash64, invHash.dhash64), kDefaultDhashMaxDist);
}

// --- Tests PngCodec provenance ------------------------------------------------------------------

TEST(PngProvenanceTest, DisabledProvenanceIsByteIdenticalToLegacyExport) {
    auto canvas = makeDemoCanvas(96, 80);

    MemoryByteSink plainSink;
    ASSERT_TRUE(exportPng(*canvas, plainSink, true).ok);

    PngProvenanceOptions disabledOpts;
    disabledOpts.enabled = false;
    disabledOpts.embedXmp = true;
    MemoryByteSink optSink;
    ASSERT_TRUE(exportPng(*canvas, optSink, true, &disabledOpts).ok);

    EXPECT_EQ(plainSink.data(), optSink.data());
}

TEST(PngProvenanceTest, SignedPngWithEsQpAndXmpMatchesPlainArtifactHash) {
    for (bool withAlpha : {true, false}) {
        auto canvas = makeDemoCanvas(110, 90);

        MemoryByteSink plainSink;
        ASSERT_TRUE(exportPng(*canvas, plainSink, withAlpha).ok);
        const Digest256 expectedArtifact = Sha256::hash(plainSink.data().data(), plainSink.data().size());

        const std::string fakeProofDigest =
            "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";
        PngProvenanceDigest capturedDigest{};
        bool callbackCalled = false;

        PngProvenanceOptions opts;
        opts.enabled = true;
        opts.embedXmp = true;
        opts.signCallback = [&](const PngProvenanceDigest& d) {
            callbackCalled = true;
            capturedDigest = d;
            return std::string("{\"envelope_version\":1,\"proof_digest_sha256\":\"") +
                   fakeProofDigest + "\"}";
        };

        MemoryByteSink signedSink;
        ASSERT_TRUE(exportPng(*canvas, signedSink, withAlpha, &opts).ok);
        ASSERT_TRUE(callbackCalled);

        // Égalité stricte de artifactSha256 avec le PNG exporté nu !
        EXPECT_EQ(capturedDigest.artifactSha256, expectedArtifact);
        EXPECT_EQ(capturedDigest.width, 110);
        EXPECT_EQ(capturedDigest.height, 90);
        EXPECT_EQ(capturedDigest.channels, withAlpha ? 4 : 3);

        // Inspection mémoire
        const PngProvenanceInspection inspMem =
            inspectPngProvenance(signedSink.data().data(), signedSink.data().size());
        ASSERT_TRUE(inspMem.status.ok) << inspMem.status.message;
        EXPECT_EQ(inspMem.width, 110);
        EXPECT_EQ(inspMem.height, 90);
        EXPECT_EQ(inspMem.channels, withAlpha ? 4 : 3);
        EXPECT_EQ(inspMem.artifactSha256, expectedArtifact);
        EXPECT_EQ(inspMem.canonicalPixelsSha256, capturedDigest.canonicalPixelsSha256);
        EXPECT_EQ(inspMem.phash64, capturedDigest.phash64);
        EXPECT_EQ(inspMem.dhash64, capturedDigest.dhash64);
        EXPECT_EQ(inspMem.isccStyleVisualId, capturedDigest.isccStyleVisualId);
        EXPECT_TRUE(inspMem.hasEsQp);
        EXPECT_NE(inspMem.esQpJson.find(fakeProofDigest), std::string::npos);
        EXPECT_TRUE(inspMem.hasXmp);
        EXPECT_LE(inspMem.xmpXml.size(), 1024u);
        EXPECT_NE(inspMem.xmpXml.find("http://cv.iptc.org/newscodes/digitalsourcetype/digitalArt"),
                  std::string::npos);
        EXPECT_NE(inspMem.xmpXml.find(capturedDigest.isccStyleVisualId), std::string::npos);
        EXPECT_NE(inspMem.xmpXml.find(fakeProofDigest), std::string::npos);

        // Inspection depuis fichier disque + réimportation PNG standard
        esquisse::test::TempDir tmp;
        const std::string filePath = tmp.file("signed.png");
        {
            FileByteSink fSink(filePath);
            ASSERT_TRUE(fSink.isOpen());
            ASSERT_TRUE(fSink.write(signedSink.data().data(), signedSink.data().size()));
            ASSERT_TRUE(fSink.close());
        }
        const PngProvenanceInspection inspDisk = inspectPngProvenance(filePath);
        ASSERT_TRUE(inspDisk.status.ok) << inspDisk.status.message;
        EXPECT_EQ(inspDisk.artifactSha256, expectedArtifact);
        EXPECT_EQ(inspDisk.canonicalPixelsSha256, capturedDigest.canonicalPixelsSha256);
        EXPECT_EQ(inspDisk.esQpJson, inspMem.esQpJson);

        MemoryByteSource reimportSrc(signedSink.data());
        MemoryTileCanvas reimported(110, 90);
        int rw = 0, rh = 0;
        ASSERT_TRUE(importPng(reimportSrc, reimported, rw, rh).ok);
        EXPECT_EQ(rw, 110);
        EXPECT_EQ(rh, 90);
    }
}

TEST(PngProvenanceTest, PixelAlterationAndChunkTransplantationAreDetected) {
    auto canvasA = makeDemoCanvas(80, 64, true);
    auto canvasB = makeDemoCanvas(80, 64, true);
    canvasB->setStraightPixel(10, 10, 250, 10, 200, 255); // altération d'un seul pixel

    PngProvenanceDigest digestA{};
    PngProvenanceOptions optsA;
    optsA.enabled = true;
    optsA.signCallback = [&](const PngProvenanceDigest& d) {
        digestA = d;
        return "{\"envelope_version\":1,\"proof_digest_sha256\":\"" +
               Sha256::toHex(d.canonicalPixelsSha256) + "\"}";
    };

    MemoryByteSink sinkA;
    ASSERT_TRUE(exportPng(*canvasA, sinkA, true, &optsA).ok);

    MemoryByteSink sinkBPlain;
    ASSERT_TRUE(exportPng(*canvasB, sinkBPlain, true).ok);
    const PngProvenanceInspection inspB =
        inspectPngProvenance(sinkBPlain.data().data(), sinkBPlain.data().size());
    ASSERT_TRUE(inspB.status.ok);
    EXPECT_NE(inspB.canonicalPixelsSha256, digestA.canonicalPixelsSha256);
    EXPECT_NE(inspB.artifactSha256, digestA.artifactSha256);

    // Transplantation du chunk esQp de A dans B (avant IEND de B)
    const std::size_t esQpOff = findPngChunkOffset(sinkA.data(), "esQp");
    ASSERT_NE(esQpOff, std::string::npos);
    const std::uint32_t esQpLen = readBe32Test(sinkA.data().data() + esQpOff);
    const std::size_t esQpTotalBytes = 12u + esQpLen;

    const std::size_t iendOffB = findPngChunkOffset(sinkBPlain.data(), "IEND");
    ASSERT_NE(iendOffB, std::string::npos);

    std::vector<std::uint8_t> transplanted;
    transplanted.insert(transplanted.end(), sinkBPlain.data().begin(),
                        sinkBPlain.data().begin() + static_cast<std::ptrdiff_t>(iendOffB));
    transplanted.insert(transplanted.end(), sinkA.data().begin() + static_cast<std::ptrdiff_t>(esQpOff),
                        sinkA.data().begin() + static_cast<std::ptrdiff_t>(esQpOff + esQpTotalBytes));
    transplanted.insert(transplanted.end(), sinkBPlain.data().begin() + static_cast<std::ptrdiff_t>(iendOffB),
                        sinkBPlain.data().end());

    const PngProvenanceInspection inspTransplant =
        inspectPngProvenance(transplanted.data(), transplanted.size());
    ASSERT_TRUE(inspTransplant.status.ok) << inspTransplant.status.message;
    EXPECT_TRUE(inspTransplant.hasEsQp);
    // Le chunk transplanté contient le digest de A, qui diverge du digest recalculé sur B !
    EXPECT_NE(inspTransplant.canonicalPixelsSha256, digestA.canonicalPixelsSha256);
    EXPECT_NE(inspTransplant.artifactSha256, digestA.artifactSha256);
    EXPECT_EQ(inspTransplant.esQpJson.find(Sha256::toHex(inspTransplant.canonicalPixelsSha256)),
              std::string::npos);
}

TEST(PngProvenanceTest, CorruptedTruncatedCrcAndOversizedImagesFailSafely) {
    auto canvas = makeDemoCanvas(64, 64);
    PngProvenanceOptions opts;
    opts.enabled = true;
    opts.embedXmp = true;
    opts.signCallback = [](const PngProvenanceDigest&) { return "{\"v\":1}"; };

    MemoryByteSink sink;
    ASSERT_TRUE(exportPng(*canvas, sink, true, &opts).ok);
    const auto& valid = sink.data();

    // 1. Tronqué
    for (std::size_t trunc : {std::size_t{0}, std::size_t{7}, std::size_t{20}, valid.size() - 5u}) {
        const auto insp = inspectPngProvenance(valid.data(), trunc);
        EXPECT_FALSE(insp.status.ok);
    }

    // 2. CRC invalide sur esQp / IDAT / IHDR
    for (const char* chunkName : {"IHDR", "IDAT", "esQp", "iTXt", "IEND"}) {
        auto bad = valid;
        const std::size_t off = findPngChunkOffset(bad, chunkName);
        ASSERT_NE(off, std::string::npos) << chunkName;
        const std::uint32_t len = readBe32Test(bad.data() + off);
        bad[off + 8u + len] ^= 0x01u;
        const auto insp = inspectPngProvenance(bad.data(), bad.size());
        EXPECT_FALSE(insp.status.ok) << chunkName;
    }

    // 3. Flux zlib corrompu mais CRC IDAT recalculé
    {
        auto badZlib = valid;
        const std::size_t off = findPngChunkOffset(badZlib, "IDAT");
        ASSERT_NE(off, std::string::npos);
        const std::uint32_t len = readBe32Test(badZlib.data() + off);
        ASSERT_GT(len, 0u);
        badZlib[off + 8u] ^= 0xFFu;
        updatePngChunkCrc(badZlib, off);
        const auto insp = inspectPngProvenance(badZlib.data(), badZlib.size());
        EXPECT_FALSE(insp.status.ok);
    }

    // 4. Garde-fou anti-OOM : IHDR 16384 x 16384 (> 256 Mio) avec CRC valide
    {
        auto oomPng = valid;
        const std::size_t ihdrOff = findPngChunkOffset(oomPng, "IHDR");
        ASSERT_NE(ihdrOff, std::string::npos);
        writeBe32Test(oomPng.data() + ihdrOff + 8u, 16384u);
        writeBe32Test(oomPng.data() + ihdrOff + 12u, 16384u);
        updatePngChunkCrc(oomPng, ihdrOff);
        const auto insp = inspectPngProvenance(oomPng.data(), oomPng.size());
        EXPECT_FALSE(insp.status.ok);
        EXPECT_EQ(insp.status.error, FormatError::LimitExceeded);
    }

    // 5. Octets excédentaires après IEND
    {
        auto trailing = valid;
        trailing.push_back(0x00u);
        const auto insp = inspectPngProvenance(trailing.data(), trailing.size());
        EXPECT_FALSE(insp.status.ok);
    }
}

// --- Tests OraCodec provenance ------------------------------------------------------------------

TEST(OraProvenanceTest, SignedOraRoundtripAndEntryTamperingDetection) {
    constexpr int W = 96, H = 72;
    auto bg = makeDemoCanvas(W, H, false);
    auto fg = std::make_unique<MemoryTileCanvas>(W, H);
    fg->fillRectStraight(12, 12, 48, 48, 25, 190, 120, 200);

    std::vector<OraLayerExport> layers;
    layers.push_back({"Fond", bg.get(), 0, 0, 1.0f, true, FileBlendMode::Normal, false, -1, {}});
    layers.push_back({"Trait", fg.get(), 0, 0, 0.85f, true, FileBlendMode::Multiply, false, -1, {}});

    OraPaper paper;
    paper.present = true;
    paper.colorArgb = 0xFFF7F4EEu;
    paper.grainStrength = 0.1f;

    OraProvenanceDigest captured{};
    OraExportOptions opts;
    opts.paperInMergedImage = true;
    opts.provenanceCallback = [&](const OraProvenanceDigest& d) {
        captured = d;
        return "{\"envelope_version\":1,\"ora_entries_sha256\":\"" +
               Sha256::toHex(d.oraEntriesSha256) + "\"}";
    };

    esquisse::test::TempDir tmp;
    const std::string oraPath = tmp.file("artwork.ora");
    {
        FileByteSink sink(oraPath);
        ASSERT_TRUE(sink.isOpen());
        const FormatStatus st = exportOra(W, H, layers, sink, paper, opts);
        ASSERT_TRUE(st.ok) << st.message;
        ASSERT_TRUE(sink.close());
    }

    const OraProvenanceDigest origDigest = captured;
    const OraProvenanceInspection insp = inspectOraProvenance(oraPath);
    ASSERT_TRUE(insp.status.ok) << insp.status.message;
    EXPECT_EQ(insp.width, W);
    EXPECT_EQ(insp.height, H);
    EXPECT_TRUE(insp.hasProof);
    EXPECT_EQ(insp.oraEntriesSha256, origDigest.oraEntriesSha256);
    EXPECT_EQ(insp.canonicalPixelsSha256, origDigest.canonicalPixelsSha256);
    EXPECT_EQ(insp.phash64, origDigest.phash64);
    EXPECT_EQ(insp.dhash64, origDigest.dhash64);
    EXPECT_EQ(insp.isccStyleVisualId, origDigest.isccStyleVisualId);
    EXPECT_NE(insp.proofJson.find(Sha256::toHex(origDigest.oraEntriesSha256)), std::string::npos);

    // Altération d'un seul pixel dans un calque -> oraEntriesSha256 et canonicalPixelsSha256 changent
    auto bgTampered = makeDemoCanvas(W, H, false);
    bgTampered->setStraightPixel(5, 5, 1, 2, 3, 255);
    std::vector<OraLayerExport> layersTampered = layers;
    layersTampered[0].source = bgTampered.get();

    OraExportOptions tamperedOpts;
    tamperedOpts.paperInMergedImage = true;
    MemoryByteSink tamperedSink;
    ASSERT_TRUE(exportOra(W, H, layersTampered, tamperedSink, paper, tamperedOpts).ok);
    MemoryByteSource tamperedSrc(tamperedSink.data());
    const OraProvenanceInspection inspTampered = inspectOraProvenance(tamperedSrc);
    ASSERT_TRUE(inspTampered.status.ok);
    EXPECT_NE(inspTampered.oraEntriesSha256, origDigest.oraEntriesSha256);

    // Altération d'un octet dans data/layer0.png seul (mergedimage.png inchangé) -> oraEntriesSha256 change
    {
        FileByteSource origSrc(oraPath);
        ASSERT_TRUE(origSrc.isOpen());
        ZipReader reader;
        ASSERT_TRUE(reader.open(origSrc).ok);

        MemoryByteSink modifiedZipSink;
        ZipWriter writer;
        ASSERT_TRUE(writer.begin(modifiedZipSink).ok);
        for (std::size_t i = 0; i < reader.entries().size(); ++i) {
            const auto& e = reader.entries()[i];
            std::vector<std::uint8_t> data;
            ASSERT_TRUE(reader.readEntryToMemory(i, data, 16u * 1024u * 1024u).ok);
            if (e.name == "data/layer0.png") {
                data.push_back(0x00u);
            }
            ASSERT_TRUE(writer.writeEntry(e.name, data.data(), data.size(), e.method != 0).ok);
        }
        ASSERT_TRUE(writer.finish().ok);

        MemoryByteSource modSrc(modifiedZipSink.data());
        const OraProvenanceInspection inspModLayer = inspectOraProvenance(modSrc);
        ASSERT_TRUE(inspModLayer.status.ok) << inspModLayer.status.message;
        EXPECT_EQ(inspModLayer.canonicalPixelsSha256, origDigest.canonicalPixelsSha256);
        EXPECT_NE(inspModLayer.oraEntriesSha256, origDigest.oraEntriesSha256);
    }

    // Altération d'un octet dans stack.xml en reconstruisant un ZIP valide -> oraEntriesSha256 change !
    {
        FileByteSource origSrc(oraPath);
        ASSERT_TRUE(origSrc.isOpen());
        ZipReader reader;
        ASSERT_TRUE(reader.open(origSrc).ok);

        MemoryByteSink modifiedZipSink;
        ZipWriter writer;
        ASSERT_TRUE(writer.begin(modifiedZipSink).ok);
        for (std::size_t i = 0; i < reader.entries().size(); ++i) {
            const auto& e = reader.entries()[i];
            std::vector<std::uint8_t> data;
            ASSERT_TRUE(reader.readEntryToMemory(i, data, 16u * 1024u * 1024u).ok);
            if (e.name == "stack.xml" && !data.empty()) {
                data.push_back(' ');
            }
            ASSERT_TRUE(writer.writeEntry(e.name, data.data(), data.size(), e.method != 0).ok);
        }
        ASSERT_TRUE(writer.finish().ok);

        MemoryByteSource modSrc(modifiedZipSink.data());
        const OraProvenanceInspection inspModXml = inspectOraProvenance(modSrc);
        ASSERT_TRUE(inspModXml.status.ok) << inspModXml.status.message;
        EXPECT_NE(inspModXml.oraEntriesSha256, origDigest.oraEntriesSha256);
    }
}

TEST(OraProvenanceTest, CorruptedMissingEntriesAndPathTraversalFailSafely) {
    // 1. Archive tronquée / corrompue
    const std::vector<std::uint8_t> garbage = {'P', 'K', 0x03, 0x04, 0x00, 0x01};
    MemoryByteSource garbageSrc(garbage);
    EXPECT_FALSE(inspectOraProvenance(garbageSrc).status.ok);

    // 2. Archive sans mergedimage.png
    {
        MemoryByteSink sink;
        ZipWriter zw;
        ASSERT_TRUE(zw.begin(sink).ok);
        const std::string_view xml = "<image version=\"0.0.5\" w=\"4\" h=\"4\"><stack/></image>";
        ASSERT_TRUE(zw.writeEntry("stack.xml", xml.data(), xml.size(), true).ok);
        ASSERT_TRUE(zw.finish().ok);
        MemoryByteSource src(sink.data());
        const auto insp = inspectOraProvenance(src);
        EXPECT_FALSE(insp.status.ok);
    }

    // 3. Traversée de chemin "../evil"
    {
        MemoryByteSink sink;
        ZipWriter zw;
        ASSERT_TRUE(zw.begin(sink).ok);
        const std::string_view xml = "<image/>";
        ASSERT_TRUE(zw.writeEntry("stack.xml", xml.data(), xml.size(), true).ok);
        ASSERT_TRUE(zw.writeEntry("../evil.txt", "x", 1, false).ok);
        ASSERT_TRUE(zw.finish().ok);
        MemoryByteSource src(sink.data());
        const auto insp = inspectOraProvenance(src);
        EXPECT_FALSE(insp.status.ok);
        EXPECT_EQ(insp.status.error, FormatError::Corrupted);
    }
}

} // namespace
} // namespace esquisse::formats::test
