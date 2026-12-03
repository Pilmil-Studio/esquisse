#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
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

// Liseré aquarelle : un trait de couleur unie qui repasse sur lui-même ne doit pas changer la teinte des
// pixels de bord. Tolérance = demi-pas de quantification du prémultiplié ramené en non-prémultiplié (255 / alpha).
// Renvoie le pire dépassement (en octets) sur les pixels d'alpha > 0,02 ; <= 0 si tout est dans la tolérance.
double worstHueExcess(const std::uint8_t* rgba, int w, int h, std::uint32_t colorRgba, int stride, int* outPixels) {
    const int cr = static_cast<int>((colorRgba >> 16) & 0xFFu);
    const int cg = static_cast<int>((colorRgba >> 8) & 0xFFu);
    const int cb = static_cast<int>(colorRgba & 0xFFu);
    const int want[3] = {cr, cg, cb};
    double worst = -1e9;
    int n = 0;
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const std::uint8_t* p = rgba + (static_cast<std::size_t>(y) * static_cast<std::size_t>(stride) + static_cast<std::size_t>(x)) * 4u;
            if (p[3] <= 5) {
                continue;
            }
            ++n;
            for (int c = 0; c < 3; ++c) {
                const double un = static_cast<double>(p[c]) * 255.0 / static_cast<double>(p[3]);
                const double tol = 0.75 * 255.0 / static_cast<double>(p[3]) + 1.5;
                worst = std::max(worst, std::fabs(un - static_cast<double>(want[c])) - tol);
            }
        }
    }
    if (outPixels != nullptr) {
        *outPixels = n;
    }
    return worst;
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
    rb.compositeTile(RenderBackend::Composite::Below, 0, 0, tileA.data(), 1.0f, BlendMode::Normal, nullptr);
    rb.compositeTile(RenderBackend::Composite::Below, 0, 0, tileB.data(), 0.5f, BlendMode::Normal, nullptr);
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
    rb.compositeTile(RenderBackend::Composite::Above, 0, 0, tileA.data(), 1.0f, BlendMode::Normal, nullptr);
    rb.compositeTile(RenderBackend::Composite::Above, 0, 0, tileB.data(), 1.0f, BlendMode::Multiply, nullptr);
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
    PresentOptions opts{};
    opts.paperGrain = 0.0f;
    rb.setPresentOptions(opts);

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
    PresentOptions opts{};
    opts.paperGrain = 0.0f;
    rb.setPresentOptions(opts);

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
        rb.compositeTile(RenderBackend::Composite::Below, 0, 0, belowTile.data(), 0.75f, BlendMode::Normal, nullptr);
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

TEST(CpuRenderBackendTest, BlendModesScreenOverlayDarkenLightenAndClipBase) {
    CpuRenderBackend rb;
    ASSERT_TRUE(rb.init(16, 16));

    std::vector<std::uint8_t> baseTile(kTileBytes, 0);
    std::vector<std::uint8_t> topTile(kTileBytes, 0);
    std::vector<std::uint8_t> clipTile(kTileBytes, 0);

    const std::size_t idx = (1u * kTileWidth + 1u) * 4u;
    // Dessous : (102, 204, 51, 255)
    baseTile[idx + 0] = 102;
    baseTile[idx + 1] = 204;
    baseTile[idx + 2] = 51;
    baseTile[idx + 3] = 255;

    // Dessus : (153, 102, 204, 255)
    topTile[idx + 0] = 153;
    topTile[idx + 1] = 102;
    topTile[idx + 2] = 204;
    topTile[idx + 3] = 255;

    auto runMode = [&](BlendMode mode, const std::uint8_t* clip) {
        rb.beginComposite(RenderBackend::Composite::Below);
        rb.compositeTile(RenderBackend::Composite::Below, 0, 0, baseTile.data(), 1.0f, BlendMode::Normal, nullptr);
        rb.compositeTile(RenderBackend::Composite::Below, 0, 0, topTile.data(), 1.0f, mode, clip);
        rb.endComposite(RenderBackend::Composite::Below);
        return readPixel(rb.below(), 16, 1, 1);
    };

    // Screen : Cr = Cs + Cb - Cs*Cb -> (194, 224, 214, 255)
    EXPECT_EQ(runMode(BlendMode::Screen, nullptr), (std::array<std::uint8_t, 4>{194, 224, 214, 255}));
    // Overlay : R=122, G=194, B=82
    EXPECT_EQ(runMode(BlendMode::Overlay, nullptr), (std::array<std::uint8_t, 4>{122, 194, 82, 255}));
    // Darken : min -> (102, 102, 51, 255)
    EXPECT_EQ(runMode(BlendMode::Darken, nullptr), (std::array<std::uint8_t, 4>{102, 102, 51, 255}));
    // Lighten : max -> (153, 204, 204, 255)
    EXPECT_EQ(runMode(BlendMode::Lighten, nullptr), (std::array<std::uint8_t, 4>{153, 204, 204, 255}));

    // clipBase avec alpha 0 en (1, 1) : dessous intact.
    EXPECT_EQ(runMode(BlendMode::Normal, clipTile.data()), (std::array<std::uint8_t, 4>{102, 204, 51, 255}));

    // clipBase avec alpha 128 en (1, 1) : source divisée par ~2 avant fusion Normal.
    clipTile[idx + 3] = 128;
    // src' = mul255((153, 102, 204, 255), 128) = (77, 51, 102, 128), invA = 127
    // R = 77 + mul255(102, 127) = 77 + 51 = 128
    // G = 51 + mul255(204, 127) = 51 + 102 = 153
    // B = 102 + mul255(51, 127) = 102 + 25 = 127
    EXPECT_EQ(runMode(BlendMode::Normal, clipTile.data()), (std::array<std::uint8_t, 4>{128, 153, 127, 255}));
}

TEST(CpuRenderBackendTest, AlphaLockPreservesAlphaForPaintAndIgnoresErase) {
    CpuRenderBackend rb;
    ASSERT_TRUE(rb.init(16, 16));

    std::vector<std::uint8_t> tile(kTileBytes, 0);
    const std::size_t idx = (2u * kTileWidth + 2u) * 4u;
    tile[idx + 0] = 200;
    tile[idx + 1] = 100;
    tile[idx + 2] = 50;
    tile[idx + 3] = 200;
    rb.uploadActiveTile(0, 0, tile.data());

    // Peindre en vert à opacité 0.5 avec alphaLock = true sur toute la zone.
    StrokeStyle lockPaint{};
    lockPaint.rgba = 0xFF00FF00u;
    lockPaint.opacity = 0.5f;
    lockPaint.hardness = 1.0f;
    lockPaint.alphaLock = true;
    rb.beginStroke(lockPaint);
    const Dab dab{8.0f, 8.0f, 12.0f, 1.0f, 0.0f};
    rb.stampWet(&dab, 1);
    rb.commitWet(CanvasRect{0, 0, 16, 16});

    // Pixel transparent (10, 10) reste transparent.
    EXPECT_EQ(readPixel(rb.active(), 16, 10, 10), (std::array<std::uint8_t, 4>{0, 0, 0, 0}));
    // Pixel (2, 2) garde alpha = 200 : R=100, G=150, B=25, A=200.
    EXPECT_EQ(readPixel(rb.active(), 16, 2, 2), (std::array<std::uint8_t, 4>{100, 150, 25, 200}));

    // Gomme avec alphaLock = true : sans effet sur l'alpha (ni le RVB).
    StrokeStyle lockErase{};
    lockErase.opacity = 1.0f;
    lockErase.erase = true;
    lockErase.hardness = 1.0f;
    lockErase.alphaLock = true;
    rb.beginStroke(lockErase);
    rb.stampWet(&dab, 1);
    rb.commitWet(CanvasRect{0, 0, 16, 16});
    EXPECT_EQ(readPixel(rb.active(), 16, 2, 2), (std::array<std::uint8_t, 4>{100, 150, 25, 200}));
}

TEST(CpuRenderBackendTest, PigmentBluePlusYellowProducesGreenAndSourceOverOnEmpty) {
    CpuRenderBackend rb;
    ASSERT_TRUE(rb.init(16, 16));

    // Peindre du bleu pigmentaire (#1050D0) sur [0, 8) x [0, 8), laisser [8, 16) transparent.
    std::vector<std::uint8_t> tile(kTileBytes, 0);
    for (int y = 0; y < 8; ++y) {
        for (int x = 0; x < 8; ++x) {
            const std::size_t i = (static_cast<std::size_t>(y) * kTileWidth + static_cast<std::size_t>(x)) * 4u;
            tile[i + 0] = 0x10;
            tile[i + 1] = 0x50;
            tile[i + 2] = 0xD0;
            tile[i + 3] = 0xFF;
        }
    }
    rb.uploadActiveTile(0, 0, tile.data());

    // Mélange pigmentaire avec jaune (#F0D010) à opacité 0.5.
    StrokeStyle pig{};
    pig.rgba = 0xFFF0D010u;
    pig.opacity = 0.5f;
    pig.hardness = 1.0f;
    pig.pigment = true;
    rb.beginStroke(pig);
    const Dab dab{8.0f, 8.0f, 12.0f, 1.0f, 0.0f};
    rb.stampWet(&dab, 1);
    rb.commitWet(CanvasRect{0, 0, 16, 16});

    // Bleu + jaune -> vert franc : G > R et G > B.
    const auto mixed = readPixel(rb.active(), 16, 4, 4);
    EXPECT_EQ(mixed[3], 255);
    EXPECT_GT(mixed[1], mixed[0]);
    EXPECT_GT(mixed[1], mixed[2]);

    // Sur zone transparente (10, 10) : source-over normal du jaune à opacité 0.5.
    const auto onEmpty = readPixel(rb.active(), 16, 10, 10);
    EXPECT_EQ(onEmpty[3], 128);
    EXPECT_EQ(onEmpty[0], pixel_math::mul255(0xF0, 128));
    EXPECT_EQ(onEmpty[1], pixel_math::mul255(0xD0, 128));
    EXPECT_EQ(onEmpty[2], pixel_math::mul255(0x10, 128));
}

TEST(CpuRenderBackendTest, WatercolorSelfOverlapKeepsHueOnEdges) {
    CpuRenderBackend rb;
    ASSERT_TRUE(rb.init(256, 256));

    // Trait A horizontal, trait B vertical qui le recoupe, trait C qui repasse exactement sur A : même couleur.
    StrokeStyle st{};
    st.rgba = 0xFF1B365Du; // bleu outremer (ARGB : R=0x1B, G=0x36, B=0x5D)
    st.opacity = 0.8f;
    st.hardness = 0.2f;
    st.pigment = true;
    const CanvasRect all{0, 0, 256, 256};
    auto pass = [&](bool horizontal) {
        rb.beginStroke(st);
        for (int i = 0; i <= 40; ++i) {
            const float u = static_cast<float>(i) / 40.0f;
            const Dab d = horizontal ? Dab{40.0f + 160.0f * u, 100.0f, 14.0f, 0.7f, 0.0f}
                                     : Dab{120.0f, 40.0f + 120.0f * u, 14.0f, 0.7f, 0.0f};
            rb.stampWet(&d, 1);
        }
        rb.commitWet(all);
    };
    pass(true);
    pass(false);
    pass(true);
    pass(false);
    int n = 0;
    const double excess = worstHueExcess(rb.active().data(), 256, 256, st.rgba, 256, &n);
    EXPECT_GT(n, 1000);
    EXPECT_LE(excess, 0.0) << "pixel de bord dont la teinte dérive de la couleur choisie";
}

TEST(CpuRenderBackendTest, ActiveClippedMasksActiveAndWetAtPresent) {
    CpuRenderBackend rb;
    ASSERT_TRUE(rb.init(16, 16));
    PresentOptions opts{};
    opts.paperColor = 0xFFFFFFFFu;
    opts.paperGrain = 0.0f;
    rb.setPresentOptions(opts);

    std::vector<std::uint8_t> clipTile(kTileBytes, 0);
    // (1, 1) alpha 0 ; (5, 5) alpha 128 ; (8, 8) alpha 255
    clipTile[(5u * kTileWidth + 5u) * 4u + 3] = 128;
    clipTile[(8u * kTileWidth + 8u) * 4u + 3] = 255;
    rb.uploadClipBaseTile(0, 0, clipTile.data());
    rb.setActiveClipped(true);

    StrokeStyle style{};
    style.rgba = 0xFFFF0000u;
    style.opacity = 1.0f;
    style.hardness = 1.0f;
    rb.beginStroke(style);
    const Dab dab{8.0f, 8.0f, 12.0f, 1.0f, 0.0f};
    rb.stampWet(&dab, 1);

    const float identity[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    rb.present(identity, CanvasRect{}, nullptr, 0);

    // (1, 1) masqué -> blanc papier
    EXPECT_EQ(readPixel(rb.screen(), 16, 1, 1), (std::array<std::uint8_t, 4>{255, 255, 255, 255}));
    // (5, 5) alpha base 128 -> rouge à ~50 % sur blanc = (255, 127, 127, 255)
    EXPECT_EQ(readPixel(rb.screen(), 16, 5, 5), (std::array<std::uint8_t, 4>{255, 127, 127, 255}));
    // (8, 8) alpha base 255 -> rouge plein
    EXPECT_EQ(readPixel(rb.screen(), 16, 8, 8), (std::array<std::uint8_t, 4>{255, 0, 0, 255}));

    // Sans écrêtage, (1, 1) redevient rouge.
    rb.setActiveClipped(false);
    rb.present(identity, CanvasRect{}, nullptr, 0);
    EXPECT_EQ(readPixel(rb.screen(), 16, 1, 1), (std::array<std::uint8_t, 4>{255, 0, 0, 255}));
}

TEST(CpuRenderBackendTest, ActiveOpacityAppliesToTheWholeLayerInBothRenderModes) {
    CpuRenderBackend rb;
    ASSERT_TRUE(rb.init(16, 16));
    PresentOptions opts{};
    opts.paperColor = 0xFFFFFFFFu;
    opts.paperGrain = 0.0f;
    rb.setPresentOptions(opts);

    std::vector<std::uint8_t> tile(kTileBytes, 0);
    const auto pixel = (8u * kTileWidth + 8u) * 4u;
    tile[pixel + 3] = 255;
    rb.uploadActiveTile(0, 0, tile.data());

    const float identity[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    for (const bool finalMode : {false, true}) {
        rb.setFinalMode(finalMode);
        for (const float opacity : {0.0f, 0.1f, 1.0f}) {
            rb.setActiveOpacity(opacity);
            if (finalMode) {
                rb.finalTileBegin(0, 0);
                rb.finalTileEnd();
            }
            rb.present(identity, CanvasRect{}, nullptr, 0);
            const auto gray = static_cast<std::uint8_t>(255 - pixel_math::floatToByte(opacity));
            EXPECT_EQ(readPixel(rb.screen(), 16, 8, 8), (std::array<std::uint8_t, 4>{gray, gray, gray, 255}));
            EXPECT_EQ(rb.active()[(8u * 16 + 8u) * 4u + 3u], 255);
        }
    }
}

TEST(CpuRenderBackendTest, FinalModeCompositesFullStackIntoAbove) {
    CpuRenderBackend rb;
    ASSERT_TRUE(rb.init(16, 16));
    PresentOptions opts{};
    opts.paperColor = 0xFFFFFFFFu;
    opts.paperGrain = 0.0f;
    rb.setPresentOptions(opts);

    // below = vert opaque en (4, 4)
    std::vector<std::uint8_t> belowTile(kTileBytes, 0);
    const std::size_t idx = (4u * kTileWidth + 4u) * 4u;
    belowTile[idx + 1] = 255;
    belowTile[idx + 3] = 255;
    rb.beginComposite(RenderBackend::Composite::Below);
    rb.compositeTile(RenderBackend::Composite::Below, 0, 0, belowTile.data(), 1.0f, BlendMode::Normal, nullptr);
    rb.endComposite(RenderBackend::Composite::Below);

    // active = rouge à 50 % (128, 0, 0, 128) en (4, 4) -> (128, 127, 0, 255)
    std::vector<std::uint8_t> activeTile(kTileBytes, 0);
    activeTile[idx + 0] = 128;
    activeTile[idx + 3] = 128;
    rb.uploadActiveTile(0, 0, activeTile.data());

    // calque du dessus en mode Darken : (60, 200, 100, 255) -> min avec (128, 127, 0) = (60, 127, 0, 255)
    std::vector<std::uint8_t> topTile(kTileBytes, 0);
    topTile[idx + 0] = 60;
    topTile[idx + 1] = 200;
    topTile[idx + 2] = 100;
    topTile[idx + 3] = 255;

    rb.setFinalMode(true);
    rb.finalTileBegin(0, 0);
    rb.finalTileApply(topTile.data(), 1.0f, BlendMode::Darken, nullptr);
    rb.finalTileEnd();

    // Vider active pour prouver que present() en mode final n'affiche que above (+ papier).
    rb.uploadActiveTile(0, 0, nullptr);
    const float identity[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    rb.present(identity, CanvasRect{}, nullptr, 0);
    EXPECT_EQ(readPixel(rb.screen(), 16, 4, 4), (std::array<std::uint8_t, 4>{60, 127, 0, 255}));
}

TEST(CpuRenderBackendTest, StampDirectSmudgesColorAlongGestureDirection) {
    CpuRenderBackend rb;
    ASSERT_TRUE(rb.init(32, 32));

    // Moitié gauche rouge, moitié droite bleue.
    std::vector<std::uint8_t> tile(kTileBytes, 0);
    for (int y = 0; y < 32; ++y) {
        for (int x = 0; x < 32; ++x) {
            const std::size_t i = (static_cast<std::size_t>(y) * kTileWidth + static_cast<std::size_t>(x)) * 4u;
            if (x < 16) {
                tile[i + 0] = 255;
            } else {
                tile[i + 2] = 255;
            }
            tile[i + 3] = 255;
        }
    }
    rb.uploadActiveTile(0, 0, tile.data());

    StrokeStyle style{};
    style.hardness = 1.0f;
    rb.beginStroke(style);

    // Le 1er tampon ne modifie rien ; le 2e déplace de dx=+4 vers la droite (zone bleue reçoit du rouge).
    const Dab dabs[2] = {
        {15.5f, 16.5f, 6.0f, 1.0f, 0.0f},
        {19.5f, 16.5f, 6.0f, 1.0f, 0.0f},
    };
    rb.stampDirect(&dabs[0], 1, DirectParams{0.8f});
    EXPECT_EQ(readPixel(rb.active(), 32, 19, 16), (std::array<std::uint8_t, 4>{0, 0, 255, 255}));

    rb.stampDirect(&dabs[1], 1, DirectParams{0.8f});
    // En (19, 16) : active_avant(15, 16) = (255, 0, 0, 255), active(19, 16) = (0, 0, 255, 255)
    // Résultat à k = 0.8 : (204, 0, 51, 255)
    EXPECT_EQ(readPixel(rb.active(), 32, 19, 16), (std::array<std::uint8_t, 4>{204, 0, 51, 255}));
}

TEST(CpuRenderBackendTest, PresentOptionsGrayscalePaperWorkspaceAndGrids) {
    CpuRenderBackend rb;
    ASSERT_TRUE(rb.init(64, 64));
    rb.setScreenSize(80, 80);

    // 1. Niveaux de gris Rec. 709 sur fond rouge pur (255, 0, 0) : Y = round(0.2126 * 255) = 54.
    PresentOptions opts{};
    opts.paperColor = 0xFFFF0000u;
    opts.paperGrain = 0.0f;
    opts.workspaceColor = 0xFF102030u;
    opts.grayscale = true;
    rb.setPresentOptions(opts);

    const float identity[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    rb.present(identity, CanvasRect{}, nullptr, 0);
    EXPECT_EQ(readPixel(rb.screen(), 80, 10, 10), (std::array<std::uint8_t, 4>{54, 54, 54, 255}));
    // Espace de travail hors toile (70, 70) converti aussi en niveaux de gris : round(0.2126*16 + 0.7152*32 + 0.0722*48) = 30.
    EXPECT_EQ(readPixel(rb.screen(), 80, 70, 70), (std::array<std::uint8_t, 4>{30, 30, 30, 255}));

    // 2. Grain papier : variation présente quand paperGrain > 0, nulle quand 0.
    opts.paperColor = 0xFFF7F4EEu;
    opts.paperGrain = 0.25f;
    opts.grayscale = false;
    rb.setPresentOptions(opts);
    rb.present(identity, CanvasRect{}, nullptr, 0);
    bool hasGrainVariation = false;
    const auto p0 = readPixel(rb.screen(), 80, 0, 0);
    for (int y = 0; y < 16; ++y) {
        for (int x = 0; x < 16; ++x) {
            if (readPixel(rb.screen(), 80, x, y) != p0) {
                hasGrainVariation = true;
            }
        }
    }
    EXPECT_TRUE(hasGrainVariation);

    // 3. Présence des 4 types de grilles (points, carreaux, isométrique, tiers),
    // avec rotation + zoom.
    const float rotZoom[9] = {
        std::cos(0.4f) * 1.5f, -std::sin(0.4f) * 1.5f, 20.0f,
        std::sin(0.4f) * 1.5f,  std::cos(0.4f) * 1.5f, -5.0f,
        0.0f,                   0.0f,                   1.0f,
    };
    const GridType grids[4] = {GridType::Dots, GridType::Squares, GridType::Isometric, GridType::Thirds};
    for (GridType g : grids) {
        PresentOptions gOpts{};
        gOpts.paperColor = 0xFFFFFFFFu;
        gOpts.paperGrain = 0.0f;
        gOpts.workspaceColor = 0xFF262628u;
        gOpts.grid = g;
        gOpts.gridSpacing = 16.0f;
        gOpts.gridColor = 0xFF000000u;
        rb.setPresentOptions(gOpts);
        rb.present(rotZoom, CanvasRect{}, nullptr, 0);

        int darkPixels = 0;
        for (int sy = 0; sy < 80; ++sy) {
            for (int sx = 0; sx < 80; ++sx) {
                const auto px = readPixel(rb.screen(), 80, sx, sy);
                // Dans la feuille blanche, un pixel de grille est plus sombre que 250.
                if (px[0] < 250 && px != std::array<std::uint8_t, 4>{0x26, 0x26, 0x28, 0xFF}) {
                    ++darkPixels;
                }
            }
        }
        EXPECT_GT(darkPixels, 0) << "Grille absente pour GridType=" << static_cast<int>(g);
    }
}

} // namespace
} // namespace esquisse
