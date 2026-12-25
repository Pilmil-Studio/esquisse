// Dynamique étendue de brosse : jitter de couleur, double pointe, gamma de pression, peinture humide (Jalon 4/5).
// Données fabriquées uniquement.
#include <gtest/gtest.h>

#include <cmath>
#include <cstdint>
#include <set>
#include <vector>

#include "FxDoc.hpp"
#include "brush/BrushParams.hpp"
#include "brush/StrokeBuilder.hpp"
#include "esquisse_engine.h"

namespace esquisse::test {
namespace {

constexpr int kW = 300;
constexpr int kH = 200;

// Toutes les valeurs « préréglage » : seule la dynamique voulue change d'un essai à l'autre.
es_brush_dynamics neutral() {
    es_brush_dynamics d{};
    d.struct_size = sizeof(d);
    d.spacing_ratio = -1.0f;
    d.angle_jitter = -1.0f;
    d.dwell_boost = -1.0f;
    d.grain_anchor = -1;
    d.hue_jitter = -1.0f;
    d.sat_jitter = -1.0f;
    d.light_jitter = -1.0f;
    d.opacity_jitter = -1.0f;
    d.contour_noise = -1.0f;
    d.dual_tip_shape = -1;
    d.dual_tip_scale = -1.0f;
    d.dual_tip_strength = -1.0f;
    d.pressure_gamma = -1.0f;
    d.bitmap_tip_id = -1;
    return d;
}

FxImage paint(const es_brush_dynamics& dyn, std::uint64_t seed = 11, int brush = ES_BRUSH_MARKER,
              float radius = 16.0f) {
    FxDoc doc(kW, kH);
    EXPECT_EQ(doc.stroke(brush, 0xFF3070B0u, 30.0f, 270.0f, 100.0f, radius, seed, 0.0, 1.0f, nullptr, 0.0f, &dyn),
              ES_OK);
    return doc.compose();
}

std::size_t distinctColours(const FxImage& img) {
    std::set<std::uint32_t> colours;
    for (std::size_t i = 0; i + 3 < img.size(); i += 4) {
        if (img[i + 3] == 255 && !(img[i] == 0xF7 && img[i + 1] == 0xF4 && img[i + 2] == 0xEE)) {
            colours.insert((std::uint32_t{img[i]} << 16) | (std::uint32_t{img[i + 1]} << 8) | img[i + 2]);
        }
    }
    return colours.size();
}

// --- Jitter de couleur -----------------------------------------------------------------------------------------------

TEST(DynamicsJitterTest, ColourJitterIsDeterministicForAGivenSeedAndDabIndex) {
    BrushParams p;
    p.hueJitter = 0.3f;
    p.satJitter = 0.2f;
    p.lightJitter = 0.2f;
    constexpr std::uint32_t base = 0x80C03020u;
    std::set<std::uint32_t> seen;
    for (std::uint32_t dab = 0; dab < 64; ++dab) {
        const std::uint32_t a = StrokeBuilder::jitterColor(base, p, 11u, dab);
        EXPECT_EQ(a, StrokeBuilder::jitterColor(base, p, 11u, dab));
        EXPECT_EQ(a >> 24, 0x80u) << "l'alpha ne bouge pas";
        seen.insert(a);
    }
    EXPECT_GT(seen.size(), 32u) << "les tampons successifs doivent varier";
    int differing = 0;
    for (std::uint32_t dab = 0; dab < 64; ++dab) {
        differing += StrokeBuilder::jitterColor(base, p, 11u, dab) != StrokeBuilder::jitterColor(base, p, 12u, dab);
    }
    EXPECT_GT(differing, 48) << "une autre graine doit donner d'autres teintes";
}

TEST(DynamicsJitterTest, ZeroJitterKeepsTheBaseColourAndAmountsAreClamped) {
    BrushParams none;
    for (std::uint32_t dab = 0; dab < 8; ++dab) {
        EXPECT_EQ(StrokeBuilder::jitterColor(0xFF336699u, none, 5u, dab), 0xFF336699u);
    }
    BrushParams one;
    one.hueJitter = one.satJitter = one.lightJitter = 1.0f;
    BrushParams wild;
    wild.hueJitter = wild.satJitter = wild.lightJitter = 40.0f;
    for (std::uint32_t dab = 0; dab < 8; ++dab) {
        EXPECT_EQ(StrokeBuilder::jitterColor(0xFF336699u, wild, 5u, dab), StrokeBuilder::jitterColor(0xFF336699u, one, 5u, dab));
    }
}

TEST(DynamicsJitterTest, SameSeedGivesTheSameStrokeThroughTheApi) {
    es_brush_dynamics d = neutral();
    d.hue_jitter = 0.3f;
    d.sat_jitter = 0.2f;
    d.light_jitter = 0.2f;
    d.opacity_jitter = 0.3f;
    EXPECT_EQ(paint(d, 11), paint(d, 11));
}

// Échoue tant que StrokeBuilder::jitterColor n'est appelée nulle part : la gigue H/S/L est acceptée par l'API et
// journalisée, mais n'atteint pas le rendu.
TEST(DynamicsJitterTest, JitterSpreadsTheColoursAndZeroJitterKeepsOne) {
    es_brush_dynamics flat = neutral();
    flat.hue_jitter = 0.0f;
    flat.sat_jitter = 0.0f;
    flat.light_jitter = 0.0f;
    es_brush_dynamics jittered = flat;
    jittered.hue_jitter = 0.4f;
    jittered.light_jitter = 0.3f;
    const std::size_t plain = distinctColours(paint(flat));
    const std::size_t varied = distinctColours(paint(jittered));
    EXPECT_GT(varied, plain * 3u) << plain << " couleurs sans jitter, " << varied << " avec";
}

TEST(DynamicsJitterTest, JitterAmountsAreClampedToTheUnitRange) {
    es_brush_dynamics wild = neutral();
    wild.hue_jitter = 9.0f;
    wild.sat_jitter = 9.0f;
    wild.light_jitter = 9.0f;
    wild.opacity_jitter = 9.0f;
    wild.contour_noise = 9.0f;
    es_brush_dynamics one = neutral();
    one.hue_jitter = 1.0f;
    one.sat_jitter = 1.0f;
    one.light_jitter = 1.0f;
    one.opacity_jitter = 1.0f;
    one.contour_noise = 1.0f;
    EXPECT_EQ(paint(wild), paint(one));
    es_brush_dynamics none = neutral();
    EXPECT_NE(fxHash(paint(one)), fxHash(paint(none)));
}

TEST(DynamicsJitterTest, JitteredStrokeIsReplayedExactlyAfterCrashAndUndo) {
    es_brush_dynamics d = neutral();
    d.hue_jitter = 0.5f;
    d.sat_jitter = 0.3f;
    d.light_jitter = 0.25f;
    d.opacity_jitter = 0.4f;
    d.angle_jitter = 1.2f;
    FxDoc doc(kW, kH);
    const FxImage blank = doc.compose();
    ASSERT_EQ(doc.stroke(ES_BRUSH_MARKER, 0xFFB04020u, 30.0f, 270.0f, 70.0f, 14.0f, 21, 0.0, 1.0f, nullptr, 0.0f, &d),
              ES_OK);
    ASSERT_EQ(doc.stroke(ES_BRUSH_PEN, 0xFF2080C0u, 30.0f, 270.0f, 130.0f, 12.0f, 22, 4000.0, 1.0f, nullptr, 0.0f, &d),
              ES_OK);
    const FxImage expected = doc.compose();
    doc.restart(false);
    EXPECT_EQ(doc.compose(), expected);
    ASSERT_EQ(es_doc_checkpoint(doc.e()), ES_OK);
    doc.restart(true);
    EXPECT_EQ(doc.compose(), expected);
    ASSERT_EQ(es_undo(doc.e()), 1);
    ASSERT_EQ(es_undo(doc.e()), 1);
    EXPECT_EQ(doc.compose(), blank);
}

// --- Double pointe et gamma de pression : bornes ---------------------------------------------------------------------

TEST(DynamicsBoundsTest, PressureGammaIsClampedAndInvalidValuesKeepThePreset) {
    es_brush_dynamics g1 = neutral();
    g1.pressure_gamma = 1.0f;
    es_brush_dynamics g5 = neutral();
    g5.pressure_gamma = 5.0f;
    es_brush_dynamics g01 = neutral();
    g01.pressure_gamma = 0.1f;
    const FxImage atOne = paint(g1, 11, ES_BRUSH_PEN);
    const FxImage atFive = paint(g5, 11, ES_BRUSH_PEN);
    const FxImage atTenth = paint(g01, 11, ES_BRUSH_PEN);
    ASSERT_NE(fxHash(atFive), fxHash(atOne)) << "le gamma n'a aucun effet : le test des bornes serait creux";
    ASSERT_NE(fxHash(atTenth), fxHash(atOne));

    es_brush_dynamics hi = neutral();
    hi.pressure_gamma = 100.0f;
    es_brush_dynamics lo = neutral();
    lo.pressure_gamma = 0.0001f;
    EXPECT_EQ(paint(hi, 11, ES_BRUSH_PEN), atFive);
    EXPECT_EQ(paint(lo, 11, ES_BRUSH_PEN), atTenth);

    es_brush_dynamics bad = neutral();
    bad.pressure_gamma = std::nanf("");
    const FxImage preset = paint(neutral(), 11, ES_BRUSH_PEN);
    EXPECT_EQ(paint(bad, 11, ES_BRUSH_PEN), preset);
    bad.pressure_gamma = 0.0f;
    EXPECT_EQ(paint(bad, 11, ES_BRUSH_PEN), preset);
    bad.pressure_gamma = -3.0f;
    EXPECT_EQ(paint(bad, 11, ES_BRUSH_PEN), preset);
}

TEST(DynamicsBoundsTest, DualTipScaleStrengthAndShapeAreClamped) {
    es_brush_dynamics base = neutral();
    base.dual_tip_shape = 1;
    base.dual_tip_scale = 1.0f;
    base.dual_tip_strength = 0.8f;
    const FxImage reference = paint(base);
    es_brush_dynamics none = neutral();
    ASSERT_NE(fxHash(reference), fxHash(paint(none))) << "la double pointe n'a aucun effet";

    es_brush_dynamics bigScale = base;
    bigScale.dual_tip_scale = 99.0f;
    es_brush_dynamics fourScale = base;
    fourScale.dual_tip_scale = 4.0f;
    EXPECT_EQ(paint(bigScale), paint(fourScale));
    es_brush_dynamics tinyScale = base;
    tinyScale.dual_tip_scale = 0.00001f;
    es_brush_dynamics tenthScale = base;
    tenthScale.dual_tip_scale = 0.1f;
    EXPECT_EQ(paint(tinyScale), paint(tenthScale));

    es_brush_dynamics overStrength = base;
    overStrength.dual_tip_strength = 7.0f;
    es_brush_dynamics fullStrength = base;
    fullStrength.dual_tip_strength = 1.0f;
    EXPECT_EQ(paint(overStrength), paint(fullStrength));
    es_brush_dynamics noStrength = base;
    noStrength.dual_tip_strength = 0.0f;
    EXPECT_NE(fxHash(paint(fullStrength)), fxHash(paint(noStrength)));

    // Une forme hors de 0..3 revient à « pas de double pointe ».
    es_brush_dynamics badShape = base;
    badShape.dual_tip_shape = 9;
    EXPECT_EQ(paint(badShape), paint(none));
}

TEST(DynamicsBoundsTest, RefusesAStructTooSmallAndAcceptsNoDynamicsAtAll) {
    FxDoc doc(kW, kH);
    es_brush_dynamics d = neutral();
    d.struct_size = 8;
    es_raw_sample first{30.0f, 100.0f, 0.0, 0.8f, -1.f, 0.f, 0.f};
    EXPECT_EQ(es_stroke_begin_dynamics(doc.e(), ES_BRUSH_MARKER, 10.0f, 0xFF000000u, 1.0f, 1u, kFxIdentity, &first,
                                       nullptr, 0.0f, &d), ES_ERR_ARGUMENT);
    EXPECT_EQ(es_stroke_begin_dynamics(doc.e(), ES_BRUSH_MARKER, 10.0f, 0xFF000000u, 1.0f, 1u, kFxIdentity, &first,
                                       nullptr, 0.0f, nullptr), ES_OK);
    EXPECT_EQ(es_stroke_cancel(doc.e()), ES_OK);
    EXPECT_EQ(es_stroke_begin_dynamics(doc.e(), 99, 10.0f, 0xFF000000u, 1.0f, 1u, kFxIdentity, &first, nullptr, 0.0f,
                                       nullptr), ES_ERR_ARGUMENT);
}

// --- Mélange humide persistant ---------------------------------------------------------------------------------------

// Deux traits qui se recouvrent dans la même tuile. Le premier dépose de l'humidité ; le second la reprend (secondWet > 0).
// `between` s'exécute entre les deux (réouverture, checkpoint...). L'écart de 2,4 s dépasse le délai de séchage de 3 s
// compté depuis la fin du premier trait : seule l'humidité des tuiles du rendu (celle qui est sauvegardée) joue, le
// facteur de séchage en session n'intervient pas.
constexpr double kGapMs = 2400.0;

template <class Between>
FxImage wetScene(Between&& between, float secondWet = 1.0f) {
    FxDoc doc(kW, kH);
    es_brush_overrides wet{};
    wet.grain_strength = -1.0f;
    wet.hardness = -1.0f;
    wet.speed_sensitivity = -1.0f;
    wet.start_style = -1;
    wet.end_style = -1;
    wet.scatter = -1.0f;
    wet.tilt_response = -1.0f;
    wet.fixed_aspect = -1.0f;
    wet.tip_shape = -1;
    wet.wetness = 0.5f;
    EXPECT_EQ(doc.stroke(ES_BRUSH_MARKER, 0xFFC02020u, 40.0f, 200.0f, 90.0f, 18.0f, 31, 0.0, 1.0f, &wet, 1.0f), ES_OK);
    between(doc);
    // Le second trait n'a pas d'humidité propre : seule la reprise du premier peut le mélanger.
    es_brush_overrides dry = wet;
    dry.wetness = 0.0f;
    EXPECT_EQ(doc.stroke(ES_BRUSH_MARKER, 0xFF2040D0u, 80.0f, 240.0f, 100.0f, 18.0f, 32, 1000.0 + kGapMs, 1.0f, &dry,
                         secondWet), ES_OK);
    return doc.compose();
}

TEST(DynamicsWetTest, PickupOfTheWetTilesChangesTheSecondStroke) {
    auto nothing = [](FxDoc&) {};
    EXPECT_NE(fxHash(wetScene(nothing, 1.0f)), fxHash(wetScene(nothing, 0.0f)))
        << "l'humidité n'a aucun effet observable : les tests de persistance seraient creux";
}

TEST(DynamicsWetTest, WetTilesSurviveCheckpointAndCleanReopen) {
    auto nothing = [](FxDoc&) {};
    const FxImage continuous = wetScene(nothing);
    const FxImage reopened = wetScene([](FxDoc& doc) {
        ASSERT_EQ(es_doc_checkpoint(doc.e()), ES_OK);
        doc.restart(true);
    });
    EXPECT_EQ(reopened, continuous);
}

TEST(DynamicsWetTest, WetTilesSurviveCheckpointThenCrash) {
    auto nothing = [](FxDoc&) {};
    const FxImage continuous = wetScene(nothing);
    const FxImage crashed = wetScene([](FxDoc& doc) {
        ASSERT_EQ(es_doc_checkpoint(doc.e()), ES_OK);
        doc.restart(false);
    });
    EXPECT_EQ(crashed, continuous);
}

TEST(DynamicsWetTest, WetTilesAreRebuiltByTheJournalWithoutCheckpoint) {
    auto nothing = [](FxDoc&) {};
    const FxImage continuous = wetScene(nothing);
    const FxImage replayed = wetScene([](FxDoc& doc) { doc.restart(false); });
    EXPECT_EQ(replayed, continuous);
}

TEST(DynamicsWetTest, WetStateUsesStateBinNotStaleOrMissingWetTilesBin) {
    auto nothing = [](FxDoc&) {};
    const FxImage continuous = wetScene(nothing);
    const FxImage withRemovedWetBin = wetScene([](FxDoc& doc) {
        ASSERT_EQ(es_doc_checkpoint(doc.e()), ES_OK);
        doc.stop(true);
        // Supprime un éventuel wet_tiles.bin ou écrit un contenu corrompu/plus récent : state.bin doit primer.
        {
            std::ofstream bogus(doc.path() + "/wet_tiles.bin", std::ios::binary | std::ios::trunc);
            const char junk[] = "WET!";
            bogus.write(junk, sizeof(junk));
        }
        doc.start();
    });
    EXPECT_EQ(withRemovedWetBin, continuous);
}

TEST(DynamicsWetTest, OffCanvasStrokeStillDriesAndClearsWetTilesIdenticallyOnReplay) {
    auto runScene = [](bool crashAfterOffCanvas, bool clearByTimeGap) {
        FxDoc doc(kW, kH);
        es_brush_overrides wet{};
        wet.grain_strength = -1.0f;
        wet.hardness = -1.0f;
        wet.speed_sensitivity = -1.0f;
        wet.start_style = -1;
        wet.end_style = -1;
        wet.scatter = -1.0f;
        wet.tilt_response = -1.0f;
        wet.fixed_aspect = -1.0f;
        wet.tip_shape = -1;
        wet.wetness = 0.6f;
        EXPECT_EQ(doc.stroke(ES_BRUSH_MARKER, 0xFFC02020u, 40.0f, 200.0f, 90.0f, 18.0f, 31, 0.0, 1.0f, &wet, 1.0f),
                  ES_OK);

        // Trait entièrement hors toile (!allBounds.empty() && touched.empty()).
        es_brush_overrides dry = wet;
        dry.wetness = 0.0f;
        const double offCanvasT = clearByTimeGap ? 5000.0 : 1200.0;
        EXPECT_EQ(doc.stroke(ES_BRUSH_MARKER, 0xFF2040D0u, -120.0f, -40.0f, 90.0f, 10.0f, 33, offCanvasT, 1.0f,
                             &dry, 1.0f), ES_OK);
        if (crashAfterOffCanvas) {
            doc.restart(false);
        }
        EXPECT_EQ(doc.stroke(ES_BRUSH_MARKER, 0xFF2040D0u, 80.0f, 240.0f, 96.0f, 18.0f, 34, offCanvasT + 300.0,
                             1.0f, &dry, 1.0f), ES_OK);
        return doc.compose();
    };
    EXPECT_EQ(runScene(true, false), runScene(false, false));
    EXPECT_EQ(runScene(true, true), runScene(false, true));
}

// Appel des hôtes Android et iOS : wetness = -1 (réglage de la brosse) et wet_pickup > 0. L'humidité n'agit alors que là
// où un trait récent a mouillé la toile ; une valeur positive de wetness mélangerait partout, même sur du sec.
TEST(DynamicsWetTest, PickupWithDefaultWetnessIsDryOnDryCanvasAndPicksColourWhereStillWet) {
    es_brush_overrides ov{};
    ov.grain_strength = ov.hardness = ov.speed_sensitivity = -1.0f;
    ov.start_style = ov.end_style = -1;
    ov.scatter = ov.tilt_response = ov.fixed_aspect = -1.0f;
    ov.tip_shape = -1;
    ov.wetness = -1.0f;
    constexpr int kWide = 600;   // tuiles x < 256 : zone peinte ; x >= 256 : zone sèche
    const FxImage pattern = fxPattern(kWide, kH);

    auto scene = [&](bool wetFirst, float x0, float x1, float pickup) {
        FxDoc doc(kWide, kH);
        doc.layer(pattern, kWide, kH);
        EXPECT_EQ(doc.stroke(ES_BRUSH_MARKER, 0xFFFF0000u, 40.0f, 200.0f, 90.0f, 18.0f, 31, 0.0, 1.0f, &ov,
                             wetFirst ? 1.0f : 0.0f), ES_OK);
        EXPECT_EQ(doc.stroke(ES_BRUSH_MARKER, 0xFF0000FFu, x0, x1, 100.0f, 18.0f, 32, 1000.0, 1.0f, &ov, pickup),
                  ES_OK);
        return doc.compose();
    };

    // Zone jamais mouillée : la reprise ne change rien.
    EXPECT_EQ(scene(true, 300.0f, 500.0f, 1.0f), scene(true, 300.0f, 500.0f, 0.0f));
    // Zone peinte sans humidité : sèche aussi.
    EXPECT_EQ(scene(false, 80.0f, 230.0f, 1.0f), scene(false, 80.0f, 230.0f, 0.0f));
    // Zone encore humide : le bleu se charge du rouge du dessous.
    const FxImage picked = scene(true, 80.0f, 230.0f, 1.0f);
    const FxImage dry = scene(true, 80.0f, 230.0f, 0.0f);
    int redder = 0;
    for (std::size_t i = 0; i < picked.size(); i += 4u) {
        redder += static_cast<int>(picked[i]) > static_cast<int>(dry[i]) + 10 ? 1 : 0;
    }
    EXPECT_GT(redder, 50);
}

} // namespace
} // namespace esquisse::test
