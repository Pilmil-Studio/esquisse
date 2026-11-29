#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <vector>

#include "render_cpu/CpuRenderBackend.hpp"
#include "render_cpu/PixelMath.hpp"
#include "tiles/TileConstants.hpp"

namespace esquisse {
namespace {

constexpr int kTileSize = static_cast<int>(kTileWidth);

std::array<std::uint8_t, 4> readPixel(const std::vector<std::uint8_t>& buf, int width, int x, int y) {
    const std::size_t idx =
        (static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x)) * 4u;
    return {buf[idx + 0], buf[idx + 1], buf[idx + 2], buf[idx + 3]};
}

std::uint64_t fnv1a64(const std::vector<std::uint8_t>& data) noexcept {
    std::uint64_t hash = 14695981039346656037ULL;
    for (std::uint8_t byte : data) {
        hash ^= static_cast<std::uint64_t>(byte);
        hash *= 1099511628211ULL;
    }
    return hash;
}

TEST(CpuRenderBackendTest, IsolatedDabCenterZeroOutsideAndSymmetric) {
    CpuRenderBackend rb;
    ASSERT_TRUE(rb.init(64, 64));

    StrokeStyle style{};
    style.rgba = 0xFF102030u;
    style.opacity = 1.0f;
    style.hardness = 0.5f;
    style.grainStrength = 0.9f; // ignoré par le rendu CPU
    rb.beginStroke(style);

    const Dab dab{32.5f, 32.5f, 8.0f, 0.5f, 0.0f};
    rb.stampWet(&dab, 1);

    // Centre (32, 32) échantillonné à (32.5, 32.5) : d = 0, couverture = 1 -> 255 * 0.5 = 128.
    const std::uint8_t centerWet = rb.wetByte(32 * 64 + 32);
    EXPECT_EQ(centerWet, pixel_math::floatToByte(0.5f));

    // Hors du rayon (dist >= 8) : 0.
    EXPECT_EQ(rb.wetByte(32 * 64 + 41), 0);
    EXPECT_EQ(rb.wetByte(41 * 64 + 32), 0);
    EXPECT_EQ(rb.wetByte(32 * 64 + 24), 0);
    EXPECT_EQ(rb.wetByte(24 * 64 + 32), 0);

    // Symétrie par rapport au centre (32, 32).
    for (int dy = -8; dy <= 8; ++dy) {
        for (int dx = -8; dx <= 8; ++dx) {
            const std::uint8_t ref = rb.wetByte((32 + dy) * 64 + (32 + dx));
            EXPECT_EQ(rb.wetByte((32 - dy) * 64 + (32 + dx)), ref);
            EXPECT_EQ(rb.wetByte((32 + dy) * 64 + (32 - dx)), ref);
            EXPECT_EQ(rb.wetByte((32 + dx) * 64 + (32 + dy)), ref);
        }
    }
}

TEST(CpuRenderBackendTest, BigDot500DabsSaturationNeverExceedsOpacity) {
    CpuRenderBackend rb;
    ASSERT_TRUE(rb.init(32, 32));

    // Référence pleine couverture à opacité 0.6 : round(0.6 * 255) = 153.
    const std::uint8_t expectedFullAlpha = pixel_math::floatToByte(0.6f);
    EXPECT_EQ(expectedFullAlpha, 153u);

    StrokeStyle style{};
    style.rgba = 0xFFCC4422u;
    style.opacity = 0.6f;
    style.hardness = 0.7f;
    rb.beginStroke(style);

    const Dab dab{16.5f, 16.5f, 6.0f, 0.3f, 0.0f};
    std::vector<Dab> dabs(500, dab);
    rb.stampWet(dabs.data(), static_cast<int>(dabs.size()));
    rb.commitWet(CanvasRect{0, 0, 32, 32});

    const auto px = readPixel(rb.active(), 32, 16, 16);
    // Masque 16 bits : même à flow 0,3, la couverture atteint le plein et l'alpha vaut exactement 153.
    EXPECT_EQ(px[3], expectedFullAlpha);
    EXPECT_EQ(rb.wetByte(16 * 32 + 16), 0);
    EXPECT_EQ(px[0], pixel_math::mul255(0xCCu, px[3]));
    EXPECT_EQ(px[1], pixel_math::mul255(0x44u, px[3]));
    EXPECT_EQ(px[2], pixel_math::mul255(0x22u, px[3]));

    // Avec flow = 0.6 (>= 0.5), wet atteint exactement 255 et l'alpha final vaut exactement 153.
    CpuRenderBackend rbHighFlow;
    ASSERT_TRUE(rbHighFlow.init(32, 32));
    rbHighFlow.beginStroke(style);
    const Dab dabHigh{16.5f, 16.5f, 6.0f, 0.6f, 0.0f};
    std::vector<Dab> dabsHigh(500, dabHigh);
    rbHighFlow.stampWet(dabsHigh.data(), static_cast<int>(dabsHigh.size()));
    rbHighFlow.commitWet(CanvasRect{0, 0, 32, 32});
    EXPECT_EQ(readPixel(rbHighFlow.active(), 32, 16, 16)[3], expectedFullAlpha);
}

TEST(CpuRenderBackendTest, EraseFullOpacityClearsPaintedSquare) {
    CpuRenderBackend rb;
    ASSERT_TRUE(rb.init(32, 32));

    // Peindre un carré plein [8, 16) x [8, 16).
    StrokeStyle paintStyle{};
    paintStyle.rgba = 0xFF336699u;
    paintStyle.opacity = 1.0f;
    paintStyle.hardness = 1.0f;
    rb.beginStroke(paintStyle);
    const Dab paintDab{12.0f, 12.0f, 12.0f, 1.0f, 0.0f};
    rb.stampWet(&paintDab, 1);
    rb.commitWet(CanvasRect{8, 8, 16, 16});

    for (int y = 8; y < 16; ++y) {
        for (int x = 8; x < 16; ++x) {
            EXPECT_EQ(readPixel(rb.active(), 32, x, y), (std::array<std::uint8_t, 4>{0x33, 0x66, 0x99, 0xFF}));
        }
    }

    // Gommer le carré à opacité 1.
    StrokeStyle eraseStyle{};
    eraseStyle.opacity = 1.0f;
    eraseStyle.erase = true;
    eraseStyle.hardness = 1.0f;
    rb.beginStroke(eraseStyle);
    rb.stampWet(&paintDab, 1);
    rb.commitWet(CanvasRect{8, 8, 16, 16});

    for (int y = 8; y < 16; ++y) {
        for (int x = 8; x < 16; ++x) {
            EXPECT_EQ(readPixel(rb.active(), 32, x, y), (std::array<std::uint8_t, 4>{0, 0, 0, 0}));
        }
    }
}

TEST(CpuRenderBackendTest, CompositeNormalAndMultiplyExactValues) {
    CpuRenderBackend rb;
    ASSERT_TRUE(rb.init(16, 16));

    std::vector<std::uint8_t> tileA(kTileBytes, 0);
    std::vector<std::uint8_t> tileB(kTileBytes, 0);

    // Pixel (1, 2) de tileA (dessous) : prémultiplié (200, 100, 50, 200).
    const std::size_t idx12 = (2u * kTileWidth + 1u) * 4u;
    tileA[idx12 + 0] = 200;
    tileA[idx12 + 1] = 100;
    tileA[idx12 + 2] = 50;
    tileA[idx12 + 3] = 200;

    // Pixel (1, 2) de tileB (dessus) : opaque bleu (0, 0, 255, 255), composé à opacité 0.5 -> (0, 0, 128, 128).
    tileB[idx12 + 0] = 0;
    tileB[idx12 + 1] = 0;
    tileB[idx12 + 2] = 255;
    tileB[idx12 + 3] = 255;

    // Pixel (3, 4) pour Multiply :
    // dessous : blanc opaque (255, 255, 255, 255)
    // dessus : (200, 100, 40, 200) à opacité 1.0
    // Cr = mul255(s, 255) + mul255(s, 0) + mul255(255, 255 - 200) = s + 55 -> (255, 155, 95, 255)
    const std::size_t idx34 = (4u * kTileWidth + 3u) * 4u;
    tileA[idx34 + 0] = 255;
    tileA[idx34 + 1] = 255;
    tileA[idx34 + 2] = 255;
    tileA[idx34 + 3] = 255;

    tileB[idx34 + 0] = 200;
    tileB[idx34 + 1] = 100;
    tileB[idx34 + 2] = 40;
    tileB[idx34 + 3] = 200;

    // Test Normal sur Below.
    rb.beginComposite(RenderBackend::Composite::Below);
    rb.compositeTile(RenderBackend::Composite::Below, 0, 0, tileA.data(), 1.0f, BlendMode::Normal);
    rb.compositeTile(RenderBackend::Composite::Below, 0, 0, tileB.data(), 0.5f, BlendMode::Normal);
    rb.endComposite(RenderBackend::Composite::Below);

    // Calcul à la main pour (1, 2) Normal :
    // src = (0, 0, 128, 128), invA = 127.
    // R = 0 + (200*127 + 127)/255 = 100
    // G = 0 + (100*127 + 127)/255 = 50
    // B = 128 + (50*127 + 127)/255 = 128 + 25 = 153
    // A = 128 + (200*127 + 127)/255 = 128 + 100 = 228
    EXPECT_EQ(readPixel(rb.below(), 16, 1, 2), (std::array<std::uint8_t, 4>{100, 50, 153, 228}));

    // Test Multiply sur Above (même pixel (1, 2) et (3, 4)).
    rb.beginComposite(RenderBackend::Composite::Above);
    rb.compositeTile(RenderBackend::Composite::Above, 0, 0, tileA.data(), 1.0f, BlendMode::Normal);
    rb.compositeTile(RenderBackend::Composite::Above, 0, 0, tileB.data(), 1.0f, BlendMode::Multiply);
    rb.endComposite(RenderBackend::Composite::Above);

    // Pour (1, 2) Multiply :
    // Cb=(200,100,50,200), Cs=(0,0,255,255) -> Cr_B = 50 + 55 + 0 = 105, ar = 255.
    EXPECT_EQ(readPixel(rb.above(), 16, 1, 2), (std::array<std::uint8_t, 4>{0, 0, 105, 255}));
    EXPECT_EQ(readPixel(rb.above(), 16, 3, 4), (std::array<std::uint8_t, 4>{255, 155, 95, 255}));
}

TEST(CpuRenderBackendTest, PresentIdentityAndRotatedZoomedTransform) {
    CpuRenderBackend rb;
    ASSERT_TRUE(rb.init(10, 10));
    rb.setScreenSize(20, 20);

    // Peindre uniquement le pixel de toile (2, 3) en rouge opaque via uploadActiveTile.
    std::vector<std::uint8_t> tile(kTileBytes, 0);
    const std::size_t idx = (3u * kTileWidth + 2u) * 4u;
    tile[idx + 0] = 255;
    tile[idx + 1] = 0;
    tile[idx + 2] = 0;
    tile[idx + 3] = 255;
    rb.uploadActiveTile(0, 0, tile.data());

    // 1. Vue identité.
    const float identity[9] = {
        1.0f, 0.0f, 0.0f,
        0.0f, 1.0f, 0.0f,
        0.0f, 0.0f, 1.0f,
    };
    rb.present(identity, CanvasRect{}, nullptr, 0);
    EXPECT_EQ(readPixel(rb.screen(), 20, 2, 3), (std::array<std::uint8_t, 4>{255, 0, 0, 255}));
    // Fond papier #F7F4EE ailleurs.
    EXPECT_EQ(readPixel(rb.screen(), 20, 0, 0), (std::array<std::uint8_t, 4>{0xF7, 0xF4, 0xEE, 0xFF}));

    // 2. Rotation de 90° (x' = -y + 20, y' = x) avec zoom ×2 :
    // sx = -2 * cy + 20, sy = 2 * cx.
    // Le pixel de toile [2, 3) x [3, 4) devient [12, 14) x [4, 6) à l'écran.
    const float rot90Zoom2[9] = {
        0.0f, -2.0f, 20.0f,
        2.0f,  0.0f,  0.0f,
        0.0f,  0.0f,  1.0f,
    };
    rb.present(rot90Zoom2, CanvasRect{}, nullptr, 0);

    for (int sy = 4; sy < 6; ++sy) {
        for (int sx = 12; sx < 14; ++sx) {
            EXPECT_EQ(readPixel(rb.screen(), 20, sx, sy), (std::array<std::uint8_t, 4>{255, 0, 0, 255}));
        }
    }
    EXPECT_EQ(readPixel(rb.screen(), 20, 11, 4), (std::array<std::uint8_t, 4>{0xF7, 0xF4, 0xEE, 0xFF}));
    EXPECT_EQ(readPixel(rb.screen(), 20, 14, 4), (std::array<std::uint8_t, 4>{0xF7, 0xF4, 0xEE, 0xFF}));
}

TEST(CpuRenderBackendTest, PresentDirtyOnlyUpdatesDirtyRegion) {
    CpuRenderBackend rb;
    ASSERT_TRUE(rb.init(16, 16));

    const float identity[9] = {
        1.0f, 0.0f, 0.0f,
        0.0f, 1.0f, 0.0f,
        0.0f, 0.0f, 1.0f,
    };
    // Premier affichage : tout l'écran est papier #F7F4EE.
    rb.present(identity, CanvasRect{}, nullptr, 0);

    // Modifier les pixels (2, 2) (hors dirty) et (10, 10) (dans dirty).
    std::vector<std::uint8_t> tile(kTileBytes, 0);
    const std::size_t idxOut = (2u * kTileWidth + 2u) * 4u;
    tile[idxOut + 1] = 255;
    tile[idxOut + 3] = 255;
    const std::size_t idxIn = (10u * kTileWidth + 10u) * 4u;
    tile[idxIn + 2] = 255;
    tile[idxIn + 3] = 255;
    rb.uploadActiveTile(0, 0, tile.data());

    // Recomposer uniquement [8, 12) x [8, 12).
    rb.present(identity, CanvasRect{8, 8, 12, 12}, nullptr, 0);

    // (10, 10) est mis à jour (bleu), (2, 2) reste papier (#F7F4EE).
    EXPECT_EQ(readPixel(rb.screen(), 16, 10, 10), (std::array<std::uint8_t, 4>{0, 0, 255, 255}));
    EXPECT_EQ(readPixel(rb.screen(), 16, 2, 2), (std::array<std::uint8_t, 4>{0xF7, 0xF4, 0xEE, 0xFF}));
}

TEST(CpuRenderBackendTest, PresentScreenOnlyDabsDoNotMutateWetOrActive) {
    CpuRenderBackend rb;
    ASSERT_TRUE(rb.init(16, 16));

    StrokeStyle style{};
    style.rgba = 0xFF00FF00u;
    style.opacity = 1.0f;
    style.hardness = 1.0f;
    rb.beginStroke(style);

    const Dab predicted{8.5f, 8.5f, 2.0f, 1.0f, 0.0f};
    const float identity[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    rb.present(identity, CanvasRect{}, &predicted, 1);

    EXPECT_EQ(readPixel(rb.screen(), 16, 8, 8), (std::array<std::uint8_t, 4>{0, 255, 0, 255}));
    EXPECT_EQ(rb.wetByte(8 * 16 + 8), 0);
    EXPECT_EQ(readPixel(rb.active(), 16, 8, 8), (std::array<std::uint8_t, 4>{0, 0, 0, 0}));
}

TEST(CpuRenderBackendTest, ReadbackLatencyFlushAndSingleUse) {
    CpuRenderBackend rb;
    ASSERT_TRUE(rb.init(32, 32));
    rb.setReadbackLatency(2);

    std::vector<std::uint8_t> tile(kTileBytes, 0);
    const std::size_t idx = (5u * kTileWidth + 7u) * 4u;
    tile[idx + 0] = 42;
    tile[idx + 1] = 84;
    tile[idx + 2] = 126;
    tile[idx + 3] = 255;
    rb.uploadActiveTile(0, 0, tile.data());

    const ReadbackTicket t1 = rb.requestReadback(0, 0);
    ASSERT_NE(t1, 0u);

    // Modifier active après requestReadback : la relecture doit refléter l'état au moment de l'appel.
    rb.uploadActiveTile(0, 0, nullptr);

    std::vector<std::uint8_t> out(kTileBytes, 0);
    EXPECT_FALSE(rb.pollReadback(t1, out.data())); // 1er appel
    EXPECT_FALSE(rb.pollReadback(t1, out.data())); // 2e appel
    EXPECT_TRUE(rb.pollReadback(t1, out.data()));  // 3e appel : prêt !
    EXPECT_EQ(out[idx + 0], 42);
    EXPECT_EQ(out[idx + 1], 84);
    EXPECT_EQ(out[idx + 2], 126);
    EXPECT_EQ(out[idx + 3], 255);

    // Un ticket lu une fois ne se relit pas.
    EXPECT_FALSE(rb.pollReadback(t1, out.data()));

    // flushReadbacks rend immédiatement disponibles les tickets en attente.
    rb.uploadActiveTile(0, 0, tile.data());
    const ReadbackTicket t2 = rb.requestReadback(0, 0);
    EXPECT_FALSE(rb.pollReadback(t2, out.data())); // reste 1
    rb.flushReadbacks();
    std::fill(out.begin(), out.end(), 0);
    EXPECT_TRUE(rb.pollReadback(t2, out.data()));
    EXPECT_EQ(out[idx + 0], 42);
    EXPECT_FALSE(rb.pollReadback(t2, out.data()));
}

TEST(CpuRenderBackendTest, DeterministicScreenHashAcrossRuns) {
    auto runSequence = []() -> std::uint64_t {
        CpuRenderBackend rb;
        rb.init(128, 128);
        rb.setScreenSize(96, 96);

        std::vector<std::uint8_t> belowTile(kTileBytes, 0);
        for (int y = 0; y < 128; ++y) {
            for (int x = 0; x < 128; ++x) {
                const std::size_t i = (static_cast<std::size_t>(y) * kTileWidth + static_cast<std::size_t>(x)) * 4u;
                belowTile[i + 0] = 30;
                belowTile[i + 1] = 60;
                belowTile[i + 2] = 90;
                belowTile[i + 3] = 180;
            }
        }
        rb.beginComposite(RenderBackend::Composite::Below);
        rb.compositeTile(RenderBackend::Composite::Below, 0, 0, belowTile.data(), 0.75f, BlendMode::Normal);
        rb.endComposite(RenderBackend::Composite::Below);

        StrokeStyle s1{};
        s1.rgba = 0xFFAA3311u;
        s1.opacity = 0.8f;
        s1.hardness = 0.45f;
        rb.beginStroke(s1);
        const Dab dabs[3] = {
            {40.25f, 50.75f, 18.0f, 0.4f, 0.0f},
            {48.50f, 54.00f, 15.0f, 0.5f, 0.0f},
            {56.00f, 58.25f, 12.0f, 0.6f, 0.0f},
        };
        rb.stampWet(dabs, 3);
        rb.commitWet(CanvasRect{10, 10, 90, 90});

        StrokeStyle s2{};
        s2.rgba = 0xFF0055FFu;
        s2.opacity = 0.5f;
        s2.hardness = 0.6f;
        rb.beginStroke(s2);
        const Dab wetDab{60.0f, 60.0f, 10.0f, 0.7f, 0.0f};
        rb.stampWet(&wetDab, 1);

        const Dab preview{70.0f, 65.0f, 6.0f, 0.8f, 0.0f};
        const float view[9] = {
            1.2f, 0.0f, -10.0f,
            0.0f, 1.2f, -12.0f,
            0.0f, 0.0f,   1.0f,
        };
        rb.present(view, CanvasRect{}, &preview, 1);
        return fnv1a64(rb.screen());
    };

    const std::uint64_t h1 = runSequence();
    const std::uint64_t h2 = runSequence();
    EXPECT_EQ(h1, h2);
    EXPECT_NE(h1, 0ULL);
}

// Flow très faible (0,05, aérographe léger) : avec un masque 8 bits, l'accumulation plafonnait
// vers 245/255 ; en 16 bits elle atteint le plein et le trait a bien l'opacité demandée.
TEST(CpuRenderBackendTest, LowFlowReachesFullOpacityWith16BitMask) {
    CpuRenderBackend rb;
    ASSERT_TRUE(rb.init(32, 32));
    StrokeStyle style{};
    style.rgba = 0xFF000000u;
    style.opacity = 1.0f;
    style.hardness = 0.7f;
    rb.beginStroke(style);
    const Dab dab{16.5f, 16.5f, 6.0f, 0.05f, 0.0f};
    std::vector<Dab> dabs(2000, dab);
    rb.stampWet(dabs.data(), static_cast<int>(dabs.size()));
    EXPECT_EQ(rb.wetByte(16 * 32 + 16), 255);
    rb.commitWet(CanvasRect{0, 0, 32, 32});
    EXPECT_EQ(readPixel(rb.active(), 32, 16, 16)[3], 255);
}

} // namespace
} // namespace esquisse
