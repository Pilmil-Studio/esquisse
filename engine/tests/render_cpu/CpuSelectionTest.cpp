// Peindre dans la sélection (v3, partie C) côté rendu CPU de référence : le masque humide, l'estompe et les tampons
// provisoires sont multipliés par la couverture de sélection fournie tuile par tuile.
#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <vector>

#include "render_cpu/CpuRenderBackend.hpp"
#include "tiles/TileConstants.hpp"

namespace esquisse {
namespace {

constexpr int kSide = 512;

StrokeStyle opaqueRed() {
    StrokeStyle st{};
    st.rgba = 0xFFFF0000u;
    st.opacity = 1.0f;
    st.hardness = 1.0f;
    return st;
}

Dab bigDab(float x, float y, float r) {
    Dab d;
    d.x = x;
    d.y = y;
    d.radius = r;
    d.flow = 1.0f;
    return d;
}

// Couverture : 0 à gauche de x = 100, 128 sur la colonne 100, 255 à droite (tuile (0, 0) seulement).
std::vector<std::uint8_t> halfTile() {
    std::vector<std::uint8_t> m(kTileWidth * kTileHeight, 255);
    for (std::size_t y = 0; y < kTileHeight; ++y) {
        for (std::size_t x = 0; x < kTileWidth; ++x) {
            m[y * kTileWidth + x] = x < 100 ? 0 : (x == 100 ? 128 : 255);
        }
    }
    return m;
}

std::uint8_t alphaAt(const CpuRenderBackend& b, int x, int y) {
    return b.active()[(static_cast<std::size_t>(y) * kSide + x) * 4u + 3u];
}

TEST(CpuSelectionTest, CommitIsMultipliedByTheCoverageAndOutsideStaysEmpty) {
    CpuRenderBackend b;
    ASSERT_TRUE(b.init(kSide, kSide));
    const auto mask = halfTile();
    b.setSelectionActive(true);
    b.setSelectionTile(0, 0, mask.data());
    b.beginStroke(opaqueRed());
    const Dab d = bigDab(100.0f, 100.0f, 40.0f);
    b.stampWet(&d, 1);
    b.commitWet(CanvasRect{40, 40, 160, 160});
    EXPECT_EQ(alphaAt(b, 99, 100), 0);
    EXPECT_EQ(alphaAt(b, 80, 100), 0);
    EXPECT_NEAR(alphaAt(b, 100, 100), 128, 1);
    EXPECT_EQ(alphaAt(b, 101, 100), 255);
    EXPECT_EQ(alphaAt(b, 130, 100), 255);
}

TEST(CpuSelectionTest, TilesNeverProvidedCountForZero) {
    CpuRenderBackend b;
    ASSERT_TRUE(b.init(kSide, kSide));
    b.setSelectionActive(true);   // aucune tuile fournie
    b.beginStroke(opaqueRed());
    const Dab d = bigDab(100.0f, 100.0f, 40.0f);
    b.stampWet(&d, 1);
    b.commitWet(CanvasRect{40, 40, 160, 160});
    for (std::size_t i = 3; i < b.active().size(); i += 4) {
        ASSERT_EQ(b.active()[i], 0);
    }
}

TEST(CpuSelectionTest, InactiveSelectionChangesNothing) {
    CpuRenderBackend plain;
    CpuRenderBackend masked;
    ASSERT_TRUE(plain.init(kSide, kSide));
    ASSERT_TRUE(masked.init(kSide, kSide));
    const auto mask = halfTile();
    masked.setSelectionActive(true);
    masked.setSelectionTile(0, 0, mask.data());
    masked.setSelectionActive(false);   // désactivée : les tuiles sont oubliées
    const Dab d = bigDab(100.0f, 100.0f, 40.0f);
    for (CpuRenderBackend* b : {&plain, &masked}) {
        b->beginStroke(opaqueRed());
        b->stampWet(&d, 1);
        b->commitWet(CanvasRect{40, 40, 160, 160});
    }
    EXPECT_EQ(plain.active(), masked.active());
}

TEST(CpuSelectionTest, ErasingAndPigmentFollowTheSameMask) {
    for (const bool erase : {true, false}) {
        CpuRenderBackend b;
        ASSERT_TRUE(b.init(kSide, kSide));
        // Calque actif opaque bleu sur la tuile (0, 0).
        std::vector<std::uint8_t> tile(kTileBytes);
        for (std::size_t i = 0; i < tile.size(); i += 4) {
            tile[i] = 0; tile[i + 1] = 0; tile[i + 2] = 255; tile[i + 3] = 255;
        }
        b.uploadActiveTile(0, 0, tile.data());
        const auto mask = halfTile();
        b.setSelectionActive(true);
        b.setSelectionTile(0, 0, mask.data());
        StrokeStyle st = opaqueRed();
        st.erase = erase;
        st.pigment = !erase;
        b.beginStroke(st);
        const Dab d = bigDab(100.0f, 100.0f, 40.0f);
        b.stampWet(&d, 1);
        b.commitWet(CanvasRect{40, 40, 160, 160});
        // Hors sélection : le calque d'origine, intact.
        EXPECT_EQ(b.active()[(100u * kSide + 80u) * 4u + 3u], 255) << erase;
        EXPECT_EQ(b.active()[(100u * kSide + 80u) * 4u + 2u], 255) << erase;
        // Dans la sélection : modifié.
        const std::uint8_t* in = b.active().data() + (100u * kSide + 130u) * 4u;
        if (erase) {
            EXPECT_EQ(in[3], 0);
        } else {
            EXPECT_GT(in[0], 0);
        }
    }
}

TEST(CpuSelectionTest, DirectBrushCoefficientIsMasked) {
    CpuRenderBackend b;
    ASSERT_TRUE(b.init(kSide, kSide));
    std::vector<std::uint8_t> tile(kTileBytes, 0);
    for (std::size_t y = 0; y < kTileHeight; ++y) {
        for (std::size_t x = 0; x < kTileWidth; ++x) {
            const std::size_t i = (y * kTileWidth + x) * 4u;
            const std::uint8_t v = (x / 8) % 2 == 0 ? 255 : 0;   // bandes verticales : l'estompe les mélange
            tile[i] = v; tile[i + 1] = v; tile[i + 2] = v; tile[i + 3] = 255;
        }
    }
    b.uploadActiveTile(0, 0, tile.data());
    const std::vector<std::uint8_t> before = b.active();
    const auto mask = halfTile();
    b.setSelectionActive(true);
    b.setSelectionTile(0, 0, mask.data());
    b.beginStroke(opaqueRed());
    const Dab dabs[2] = {bigDab(60.0f, 100.0f, 30.0f), bigDab(135.0f, 100.0f, 30.0f)};
    b.stampDirect(dabs, 2, DirectParams{0.6f});
    int changedOutside = 0;
    int changedInside = 0;
    for (int y = 60; y < 140; ++y) {
        for (int x = 20; x < 180; ++x) {
            const std::size_t i = (static_cast<std::size_t>(y) * kSide + x) * 4u;
            if (b.active()[i] != before[i]) {
                (x < 100 ? changedOutside : changedInside)++;
            }
        }
    }
    EXPECT_EQ(changedOutside, 0);
    EXPECT_GT(changedInside, 50);
}

TEST(CpuSelectionTest, ScreenOnlyDabsAreMaskedLikeTheCommittedStroke) {
    CpuRenderBackend b;
    ASSERT_TRUE(b.init(kSide, kSide));
    const auto mask = halfTile();
    b.setSelectionActive(true);
    b.setSelectionTile(0, 0, mask.data());
    PresentOptions opts{};
    opts.paperGrain = 0.0f;
    b.setPresentOptions(opts);
    b.beginStroke(opaqueRed());
    const float identity[9] = {1.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 1.f};
    const Dab d = bigDab(100.0f, 100.0f, 30.0f);
    b.present(identity, CanvasRect{0, 0, kSide, kSide}, &d, 1);
    const auto px = [&](int x, int y) {
        const std::size_t i = (static_cast<std::size_t>(y) * b.screenWidth() + x) * 4u;
        return std::array<std::uint8_t, 4>{b.screen()[i], b.screen()[i + 1], b.screen()[i + 2], b.screen()[i + 3]};
    };
    // Hors sélection : le fond papier ; dans la sélection : le rouge du trait.
    EXPECT_NE(px(120, 100)[1], px(80, 100)[1]);
    EXPECT_EQ(px(80, 100), px(60, 60));
}

} // namespace
} // namespace esquisse
