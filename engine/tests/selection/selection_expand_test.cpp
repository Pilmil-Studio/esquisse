// Sélection : dilater / contracter de -20 à +20 px (Jalon 4/5). Données fabriquées uniquement.
#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

#include "../core/FxDoc.hpp"
#include "esquisse_engine.h"
#include "selection/SelectionMask.hpp"

namespace esquisse {
namespace {

using test::FxDoc;

// Masque 8 bits w x h avec un carré [x0, x1) x [y0, y1) plein.
std::vector<std::uint8_t> squareMask(int w, int h, int x0, int y0, int x1, int y1) {
    std::vector<std::uint8_t> m(static_cast<std::size_t>(w) * h, 0);
    for (int y = y0; y < y1; ++y) {
        for (int x = x0; x < x1; ++x) {
            m[static_cast<std::size_t>(y) * w + x] = 255;
        }
    }
    return m;
}

int at(const std::vector<std::uint8_t>& m, int w, int x, int y) { return m[static_cast<std::size_t>(y) * w + x]; }

double area(const std::vector<std::uint8_t>& m) {
    double s = 0.0;
    for (const std::uint8_t v : m) {
        s += v / 255.0;
    }
    return s;
}

SelectionDesc squareDesc(float x0, float y0, float x1, float y1) {
    SelectionDesc d;
    d.whole = false;
    d.polys.push_back(SelectionPolygon{kSelectionModeAdd, {x0, y0, x1, y0, x1, y1, x0, y1}});
    return d;
}

std::vector<std::uint8_t> tileOf(const SelectionDesc& d, int tx, int ty) {
    std::vector<std::uint8_t> out(kSelectionTilePixels);
    computeSelectionMaskTile(d, tx, ty, out.data());
    return out;
}

// --- Morphologie sur le masque ----------------------------------------------------------------------------------------

TEST(SelectionExpandMaskTest, DilationFollowsTheDistanceToTheEdge) {
    constexpr int W = 160;
    auto m = squareMask(W, W, 50, 50, 110, 110);
    SelectionMask::expand(m.data(), W, W, W, 5.0f);
    // Au milieu d'un côté : couverture = 0,5 + (rayon - distance), bornée à [0, 1].
    EXPECT_EQ(at(m, W, 49, 80), 255);   // distance 1
    EXPECT_EQ(at(m, W, 46, 80), 255);   // distance 4
    EXPECT_EQ(at(m, W, 45, 80), 128);   // distance 5 = rayon : demi-couverture
    EXPECT_EQ(at(m, W, 44, 80), 0);
    EXPECT_EQ(at(m, W, 113, 80), 255);  // dernier pixel plein : x = 109
    EXPECT_EQ(at(m, W, 114, 80), 128);
    EXPECT_EQ(at(m, W, 115, 80), 0);
    EXPECT_EQ(at(m, W, 80, 44), 0);
    EXPECT_EQ(at(m, W, 80, 45), 128);
    EXPECT_EQ(at(m, W, 80, 80), 255);   // l'intérieur ne bouge pas
    // Un coin est arrondi : la diagonale à 5 px de l'angle est dehors.
    EXPECT_EQ(at(m, W, 46, 46), 0);
}

TEST(SelectionExpandMaskTest, ErosionFollowsTheDistanceToTheEdge) {
    constexpr int W = 160;
    auto m = squareMask(W, W, 50, 50, 110, 110);
    SelectionMask::expand(m.data(), W, W, W, -5.0f);
    EXPECT_EQ(at(m, W, 50, 80), 0);
    EXPECT_EQ(at(m, W, 53, 80), 0);     // distance 4 du dehors
    EXPECT_EQ(at(m, W, 54, 80), 128);   // distance 5 : demi-couverture
    EXPECT_EQ(at(m, W, 55, 80), 255);
    EXPECT_EQ(at(m, W, 80, 80), 255);
    EXPECT_EQ(at(m, W, 80, 54), 128);
    EXPECT_EQ(at(m, W, 109, 80), 0);
    EXPECT_EQ(at(m, W, 105, 80), 128);
}

TEST(SelectionExpandMaskTest, DilateThenErodeIsCloseToIdentityOnAConvexShape) {
    constexpr int W = 200;
    const auto original = squareMask(W, W, 60, 60, 140, 140);
    for (const float d : {2.0f, 6.0f, 12.0f, 20.0f}) {
        auto closed = original;
        SelectionMask::expand(closed.data(), W, W, W, d);
        const double grown = area(closed);
        SelectionMask::expand(closed.data(), W, W, W, -d);
        EXPECT_GT(grown, area(original));
        // L'aire revient à moins de 3 % (la demi-couverture de bord coûte au plus un demi-pixel de périmètre).
        EXPECT_NEAR(area(closed), area(original), area(original) * 0.03) << "d = " << d;
        // À 3 px ou plus du bord, rien n'a changé : à l'intérieur, et le long des côtés à l'extérieur. Les coins gardent
        // un résidu de demi-couverture (seuil à 128 entre les deux passes), qu'on ne contrôle pas.
        for (int y = 0; y < W; ++y) {
            for (int x = 0; x < W; ++x) {
                const int dx = std::min(std::abs(x - 60), std::abs(x - 139));
                const int dy = std::min(std::abs(y - 60), std::abs(y - 139));
                const bool inside = x >= 60 && x < 140 && y >= 60 && y < 140;
                const bool alongSides = (x >= 60 && x < 140) || (y >= 60 && y < 140);
                const bool farFromEdge = inside ? std::min(dx, dy) >= 3
                                                : (alongSides && (x < 57 || x > 142 || y < 57 || y > 142));
                if (farFromEdge) {
                    ASSERT_EQ(at(closed, W, x, y), at(original, W, x, y)) << "(" << x << "," << y << ") d = " << d;
                }
            }
        }
    }
}

TEST(SelectionExpandMaskTest, ErodeThenDilateIsCloseToIdentityOnAConvexShape) {
    constexpr int W = 200;
    const auto original = squareMask(W, W, 50, 60, 150, 140);
    for (const float d : {3.0f, 10.0f, 20.0f}) {
        auto opened = original;
        SelectionMask::expand(opened.data(), W, W, W, -d);
        const double shrunk = area(opened);
        SelectionMask::expand(opened.data(), W, W, W, d);
        EXPECT_LT(shrunk, area(original));
        EXPECT_NEAR(area(opened), area(original), area(original) * 0.05) << "d = " << d;
    }
}

TEST(SelectionExpandMaskTest, GrowAndShrinkAreMonotonic) {
    constexpr int W = 160;
    const auto original = squareMask(W, W, 55, 55, 105, 105);
    double previous = area(original);
    for (const float d : {1.0f, 3.0f, 7.0f, 14.0f, 20.0f}) {
        auto m = original;
        SelectionMask::expand(m.data(), W, W, W, d);
        EXPECT_GT(area(m), previous) << "d = " << d;
        previous = area(m);
    }
    previous = area(original);
    for (const float d : {-1.0f, -3.0f, -7.0f, -14.0f, -20.0f}) {
        auto m = original;
        SelectionMask::expand(m.data(), W, W, W, d);
        EXPECT_LT(area(m), previous) << "d = " << d;
        previous = area(m);
    }
}

TEST(SelectionExpandMaskTest, AmountsAreClampedToPlusMinusTwenty) {
    constexpr int W = 160;
    const auto original = squareMask(W, W, 50, 50, 110, 110);
    auto big = original;
    auto twenty = original;
    SelectionMask::expand(big.data(), W, W, W, 500.0f);
    SelectionMask::expand(twenty.data(), W, W, W, 20.0f);
    EXPECT_EQ(big, twenty);
    auto deep = original;
    auto minusTwenty = original;
    SelectionMask::expand(deep.data(), W, W, W, -500.0f);
    SelectionMask::expand(minusTwenty.data(), W, W, W, -20.0f);
    EXPECT_EQ(deep, minusTwenty);
    // 20 px mangent un carré de 30 px de côté (le centre est à 15 px du bord).
    auto small = squareMask(W, W, 60, 60, 90, 90);
    SelectionMask::expand(small.data(), W, W, W, -20.0f);
    EXPECT_EQ(area(small), 0.0);
    // Sous le centième de pixel, rien ne bouge.
    auto still = original;
    SelectionMask::expand(still.data(), W, W, W, 0.005f);
    EXPECT_EQ(still, original);
    SelectionMask::expand(still.data(), W, W, W, -0.005f);
    EXPECT_EQ(still, original);
}

TEST(SelectionExpandMaskTest, UniformMasksAreLeftAlone) {
    constexpr int W = 40;
    std::vector<std::uint8_t> empty(static_cast<std::size_t>(W) * W, 0);
    std::vector<std::uint8_t> full(static_cast<std::size_t>(W) * W, 255);
    auto e = empty;
    auto f = full;
    SelectionMask::expand(e.data(), W, W, W, 10.0f);
    SelectionMask::expand(f.data(), W, W, W, -10.0f);
    EXPECT_EQ(e, empty);
    EXPECT_EQ(f, full);
}

// --- Description de sélection ----------------------------------------------------------------------------------------

TEST(SelectionExpandDescTest, DescriptionClampsAndTilesAgreeAcrossTheSeam) {
    SelectionDesc d = squareDesc(226.0f, 80.0f, 286.0f, 140.0f);   // à cheval sur la couture x = 256
    d.expand(6.0f);
    EXPECT_EQ(d.expandPx, 6.0f);
    d.expand(100.0f);
    EXPECT_EQ(d.expandPx, 20.0f);
    d.expand(-100.0f);
    EXPECT_EQ(d.expandPx, -20.0f);

    d.expand(6.0f);
    const auto left = tileOf(d, 0, 0);
    const auto right = tileOf(d, 1, 0);
    // Rangée 110 : valeur attendue en fonction de la distance au bord le plus proche (centres de pixels).
    for (int x = 215; x < 300; ++x) {
        const int dist = x < 226 ? 226 - x : (x >= 286 ? x - 285 : 0);
        const float cov = dist == 0 ? 1.0f : std::clamp(0.5f + (6.0f - static_cast<float>(dist)), 0.0f, 1.0f);
        const int expected = static_cast<int>(cov * 255.0f + 0.5f);
        const int got = x < 256 ? left[static_cast<std::size_t>(110) * kSelectionTileSize + x]
                                : right[static_cast<std::size_t>(110) * kSelectionTileSize + (x - 256)];
        ASSERT_EQ(got, expected) << "x = " << x;
    }
}

TEST(SelectionExpandDescTest, ZeroRestoresTheOriginalMaskExactly) {
    SelectionDesc d = squareDesc(40.5f, 33.25f, 120.75f, 90.0f);
    const auto before = tileOf(d, 0, 0);
    d.expand(9.0f);
    EXPECT_NE(tileOf(d, 0, 0), before);
    d.expand(-9.0f);
    EXPECT_NE(tileOf(d, 0, 0), before);
    d.expand(0.0f);
    EXPECT_EQ(tileOf(d, 0, 0), before);
}

TEST(SelectionExpandDescTest, GrowthIsSymmetricForAFullyOpenAndAnInvertedSelection) {
    SelectionDesc d = squareDesc(100.0f, 100.0f, 160.0f, 160.0f);
    d.expand(8.0f);
    const auto grown = tileOf(d, 0, 0);
    SelectionDesc inv = squareDesc(100.0f, 100.0f, 160.0f, 160.0f);
    inv.invert = true;
    inv.expand(-8.0f);
    const auto invShrunk = tileOf(inv, 0, 0);
    // Dilater la sélection = contracter son complément : les deux masques se complètent à 1 niveau près.
    int worst = 0;
    for (std::size_t i = 0; i < grown.size(); ++i) {
        worst = std::max(worst, std::abs(static_cast<int>(grown[i]) + static_cast<int>(invShrunk[i]) - 255));
    }
    EXPECT_LE(worst, 1);
}

// --- API du moteur ----------------------------------------------------------------------------------------------------

TEST(SelectionExpandApiTest, RefusesNonFiniteAndIgnoresAnAbsentSelection) {
    FxDoc doc(300, 200);
    doc.patternLayer();
    EXPECT_EQ(es_selection_expand(doc.e(), 5.0f), ES_OK);   // pas de sélection : sans effet
    const float lasso[] = {40, 40, 120, 40, 120, 100, 40, 100};
    ASSERT_EQ(es_selection_lasso(doc.e(), lasso, 4, 0), ES_OK);
    EXPECT_EQ(es_selection_expand(doc.e(), std::nanf("")), ES_ERR_ARGUMENT);
    EXPECT_EQ(es_selection_expand(doc.e(), INFINITY), ES_ERR_ARGUMENT);
    EXPECT_EQ(es_selection_expand(doc.e(), 5.0f), ES_OK);
}

TEST(SelectionExpandApiTest, ExpandIsAbsoluteNotCumulativeAndAffectsErase) {
    FxDoc doc(300, 200);
    doc.patternLayer();
    const test::FxImage before = doc.compose();
    const float lasso[] = {100, 60, 160, 60, 160, 120, 100, 120};
    ASSERT_EQ(es_selection_lasso(doc.e(), lasso, 4, 0), ES_OK);
    ASSERT_EQ(es_selection_expand(doc.e(), 10.0f), ES_OK);
    ASSERT_EQ(es_selection_expand(doc.e(), 10.0f), ES_OK);   // pas 20 : la valeur remplace la précédente
    ASSERT_EQ(es_selection_erase(doc.e()), ES_OK);
    const test::FxImage after = doc.compose();
    auto alpha = [&](const test::FxImage& img, int x, int y) {
        return img[(static_cast<std::size_t>(y) * 300 + x) * 4u];
    };
    // Dilatée de 10 px : (95, 90) est effacé (papier), (85, 90) ne l'est pas (20 px du bord).
    EXPECT_EQ(alpha(after, 95, 90), 0xF7);
    EXPECT_EQ(alpha(after, 85, 90), alpha(before, 85, 90));
    ASSERT_EQ(es_undo(doc.e()), 1);
    EXPECT_EQ(doc.compose(), before);

    // Contractée de 10 px : le bord du lasso reste intact, le centre est effacé.
    ASSERT_EQ(es_selection_expand(doc.e(), -10.0f), ES_OK);
    ASSERT_EQ(es_selection_erase(doc.e()), ES_OK);
    const test::FxImage eroded = doc.compose();
    EXPECT_EQ(alpha(eroded, 105, 90), alpha(before, 105, 90));
    EXPECT_EQ(alpha(eroded, 130, 90), 0xF7);
}

// Une sélection dilatée au-delà de la boîte de ses polygones, jusque dans la tuile voisine, doit être honorée.
TEST(SelectionExpandApiTest, DilatedSelectionReachesTheNeighbourTileForErase) {
    FxDoc doc(400, 200);
    doc.patternLayer();
    const test::FxImage before = doc.compose();
    const float lasso[] = {200, 60, 250, 60, 250, 120, 200, 120};   // reste dans la tuile x = 0 (0..255)
    ASSERT_EQ(es_selection_lasso(doc.e(), lasso, 4, 0), ES_OK);
    ASSERT_EQ(es_selection_expand(doc.e(), 15.0f), ES_OK);          // jusqu'à x = 264 : tuile x = 1
    ASSERT_EQ(es_selection_erase(doc.e()), ES_OK);
    const test::FxImage after = doc.compose();
    auto red = [&](const test::FxImage& img, int x, int y) {
        return img[(static_cast<std::size_t>(y) * 400 + x) * 4u];
    };
    EXPECT_EQ(red(after, 245, 90), 0xF7) << "dans la boîte d'origine";
    EXPECT_EQ(red(after, 258, 90), 0xF7) << "dans la dilatation, tuile voisine";
}

TEST(SelectionExpandApiTest, RefusedDuringAStroke) {
    FxDoc doc(300, 200);
    doc.patternLayer();
    const float lasso[] = {40, 40, 120, 40, 120, 100, 40, 100};
    ASSERT_EQ(es_selection_lasso(doc.e(), lasso, 4, 0), ES_OK);
    es_raw_sample first{50.0f, 50.0f, 0.0, 0.8f, -1.f, 0.f, 0.f};
    ASSERT_EQ(es_stroke_begin(doc.e(), ES_BRUSH_PEN, 8.0f, 0xFF000000u, 1.0f, 1u, test::kFxIdentity, &first), ES_OK);
    EXPECT_EQ(es_selection_expand(doc.e(), 5.0f), ES_ERR_STATE);
    EXPECT_EQ(es_stroke_cancel(doc.e()), ES_OK);
    EXPECT_EQ(es_selection_expand(doc.e(), 5.0f), ES_OK);
}

} // namespace
} // namespace esquisse
