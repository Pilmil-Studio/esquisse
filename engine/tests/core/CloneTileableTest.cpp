// Tampon de clonage, aperçu raccordable et pointes bitmap (Jalon 4/5). Données fabriquées uniquement.
#include <gtest/gtest.h>

#include <cstdint>
#include <vector>

#include "FxDoc.hpp"
#include "esquisse_engine.h"

namespace esquisse::test {
namespace {

constexpr int kW = 300;
constexpr int kH = 200;

// Motif dans la moitié gauche, moitié droite transparente : un clone y est facile à reconnaître.
FxImage leftHalfPattern() {
    FxImage img(static_cast<std::size_t>(kW) * kH * 4u, 0);
    for (int y = 0; y < kH; ++y) {
        for (int x = 0; x < kW / 2; ++x) {
            std::uint8_t* p = &img[(static_cast<std::size_t>(y) * kW + x) * 4u];
            p[0] = static_cast<std::uint8_t>((x * 5) % 256);
            p[1] = static_cast<std::uint8_t>((y * 3) % 256);
            p[2] = static_cast<std::uint8_t>((x + y) % 256);
            p[3] = 255;
        }
    }
    return img;
}

const std::uint8_t* px(const FxImage& img, int x, int y) {
    return &img[(static_cast<std::size_t>(y) * kW + x) * 4u];
}

// Nombre d'octets qui diffèrent dans la colonne [x0, x1) de l'image.
int changedBytes(const FxImage& a, const FxImage& b, int x0, int x1) {
    int n = 0;
    for (int y = 0; y < kH; ++y) {
        for (int x = x0; x < x1; ++x) {
            for (int c = 0; c < 4; ++c) {
                n += px(a, x, y)[c] != px(b, x, y)[c] ? 1 : 0;
            }
        }
    }
    return n;
}

// --- Source de clonage -----------------------------------------------------------------------------------------------

TEST(CloneSourceTest, CloneStrokeCopiesTheSourceRegion) {
    FxDoc doc(kW, kH);
    const int id = doc.layer(leftHalfPattern(), kW, kH);
    ASSERT_EQ(es_clone_set_source(doc.e(), 50.0f, 100.0f, id, 1), ES_OK);
    const FxImage before = doc.compose();
    ASSERT_EQ(doc.stroke(ES_BRUSH_CLONE, 0xFF000000u, 200.0f, 260.0f, 100.0f, 14.0f, 3), ES_OK);
    const FxImage after = doc.compose();
    ASSERT_GT(changedBytes(before, after, 150, kW), 0);
    // Décalage constant entre le trait et la source : (x, y) reçoit (x - 150, y).
    for (const int dx : {0, 20, 40}) {
        for (int c = 0; c < 3; ++c) {
            EXPECT_EQ(px(after, 200 + dx, 100)[c], px(before, 50 + dx, 100)[c]) << "dx " << dx << " canal " << c;
        }
    }
}

TEST(CloneSourceTest, SourceIsJournaledAndReplayedAfterCrashAndCheckpoint) {
    FxDoc doc(kW, kH);
    const int id = doc.layer(leftHalfPattern(), kW, kH);
    ASSERT_EQ(es_clone_set_source(doc.e(), 50.0f, 100.0f, id, 1), ES_OK);
    ASSERT_EQ(doc.stroke(ES_BRUSH_CLONE, 0xFF000000u, 200.0f, 260.0f, 100.0f, 14.0f, 3), ES_OK);
    // Seconde source, non alignée : le rejeu doit appliquer chaque source au bon trait.
    ASSERT_EQ(es_clone_set_source(doc.e(), 20.0f, 40.0f, id, 0), ES_OK);
    ASSERT_EQ(doc.stroke(ES_BRUSH_CLONE, 0xFF000000u, 180.0f, 240.0f, 150.0f, 10.0f, 4, 5000.0), ES_OK);
    ASSERT_EQ(doc.stroke(ES_BRUSH_CLONE, 0xFF000000u, 200.0f, 260.0f, 170.0f, 10.0f, 5, 9000.0), ES_OK);
    const FxImage expected = doc.compose();

    doc.restart(false);
    EXPECT_EQ(doc.compose(), expected);

    ASSERT_EQ(es_doc_checkpoint(doc.e()), ES_OK);
    doc.restart(true);
    EXPECT_EQ(doc.compose(), expected);
}

// La source est journalisée : un arrêt brutal la rejoue. Une fermeture propre (instantané, journal vidé) doit donner le
// même résultat pour un trait de clonage fait juste après la réouverture.
TEST(CloneSourceTest, SourceSurvivesCheckpointAndCleanReopen) {
    auto scenario = [](int restartMode) {   // 0 : aucune, 1 : arrêt brutal, 2 : fermeture propre
        FxDoc doc(kW, kH);
        const int id = doc.layer(leftHalfPattern(), kW, kH);
        EXPECT_EQ(es_clone_set_source(doc.e(), 50.0f, 100.0f, id, 1), ES_OK);
        if (restartMode == 1) {
            doc.restart(false);
        } else if (restartMode == 2) {
            doc.restart(true);
        }
        EXPECT_EQ(doc.stroke(ES_BRUSH_CLONE, 0xFF000000u, 200.0f, 260.0f, 100.0f, 14.0f, 3), ES_OK);
        return doc.compose();
    };
    const FxImage continuous = scenario(0);
    EXPECT_EQ(scenario(1), continuous) << "après arrêt brutal";
    EXPECT_EQ(scenario(2), continuous) << "après fermeture propre";
}

TEST(CloneSourceTest, ClearWithoutSourceIsANoOpAndClearAfterSetIsReplayed) {
    FxDoc doc(kW, kH);
    const int id = doc.layer(leftHalfPattern(), kW, kH);
    const int steps = es_history_count(doc.e());
    const int state = es_history_state(doc.e());
    const FxImage before = doc.compose();
    EXPECT_EQ(es_clone_clear_source(doc.e()), ES_OK);
    EXPECT_EQ(es_clone_clear_source(doc.e()), ES_OK);
    EXPECT_EQ(es_history_count(doc.e()), steps);
    EXPECT_EQ(es_history_state(doc.e()), state);
    EXPECT_EQ(doc.compose(), before);

    ASSERT_EQ(es_clone_set_source(doc.e(), 50.0f, 100.0f, id, 1), ES_OK);
    ASSERT_EQ(doc.stroke(ES_BRUSH_CLONE, 0xFF000000u, 200.0f, 240.0f, 100.0f, 12.0f, 3), ES_OK);
    ASSERT_EQ(es_clone_clear_source(doc.e()), ES_OK);
    EXPECT_EQ(es_clone_clear_source(doc.e()), ES_OK);   // déjà effacée
    ASSERT_EQ(doc.stroke(ES_BRUSH_CLONE, 0xFF000000u, 200.0f, 240.0f, 150.0f, 12.0f, 4, 7000.0), ES_OK);
    const FxImage expected = doc.compose();
    doc.restart(false);
    EXPECT_EQ(doc.compose(), expected);
}

// La copie de l'image de référence vit dans un calque masqué : le clonage doit la lire quand même, et le rejouer.
TEST(CloneSourceTest, CopiesFromAHiddenLayerAndReplaysIt) {
    FxDoc doc(kW, kH);
    const int target = doc.layer(FxImage(static_cast<std::size_t>(kW) * kH * 4u, 0), kW, kH);
    const int source = doc.layer(leftHalfPattern(), kW, kH);
    ASSERT_EQ(es_layer_set_props(doc.e(), static_cast<std::uint32_t>(source), 1.0f, 0, 0, 0, 0), ES_OK);
    ASSERT_EQ(es_layer_set_active(doc.e(), static_cast<std::uint32_t>(target)), ES_OK);
    const FxImage before = doc.compose();
    ASSERT_EQ(es_clone_set_source(doc.e(), 50.0f, 100.0f, source, 1), ES_OK);
    ASSERT_EQ(doc.stroke(ES_BRUSH_CLONE, 0xFF000000u, 200.0f, 260.0f, 100.0f, 14.0f, 3), ES_OK);
    const FxImage expected = doc.compose();
    EXPECT_GT(changedBytes(before, expected, 150, kW), 0);
    doc.restart(false);
    EXPECT_EQ(doc.compose(), expected);
}

TEST(CloneSourceTest, RefusesUnknownLayersAndCallsDuringAStroke) {
    FxDoc doc(kW, kH);
    const int id = doc.layer(leftHalfPattern(), kW, kH);
    EXPECT_EQ(es_clone_set_source(doc.e(), 10.0f, 10.0f, 4242, 1), ES_ERR_ARGUMENT);
    EXPECT_EQ(es_clone_set_source(doc.e(), 10.0f, 10.0f, -2, 1), ES_ERR_ARGUMENT);

    es_raw_sample first{50.0f, 50.0f, 0.0, 0.8f, -1.f, 0.f, 0.f};
    ASSERT_EQ(es_stroke_begin(doc.e(), ES_BRUSH_PEN, 8.0f, 0xFF000000u, 1.0f, 1u, kFxIdentity, &first), ES_OK);
    EXPECT_EQ(es_clone_set_source(doc.e(), 10.0f, 10.0f, id, 1), ES_ERR_STATE);
    ASSERT_EQ(es_clone_set_source(doc.e(), 10.0f, 10.0f, id, 1) == ES_OK, false);
    EXPECT_EQ(es_stroke_cancel(doc.e()), ES_OK);
    EXPECT_EQ(es_clone_set_source(doc.e(), 10.0f, 10.0f, id, 1), ES_OK);
}

TEST(CloneSourceTest, CanvasOperationDropsTheSourceConsistentlyOnReplay) {
    FxDoc doc(kW, kH);
    const int id = doc.layer(leftHalfPattern(), kW, kH);
    ASSERT_EQ(es_clone_set_source(doc.e(), 50.0f, 100.0f, id, 1), ES_OK);
    ASSERT_EQ(es_canvas_transform(doc.e(), 0), ES_OK);   // les coordonnées de la source n'ont plus de sens
    const int steps = es_history_count(doc.e());
    EXPECT_EQ(es_clone_clear_source(doc.e()), ES_OK);     // déjà remise à zéro : rien à journaliser
    EXPECT_EQ(es_history_count(doc.e()), steps);
    ASSERT_EQ(doc.stroke(ES_BRUSH_CLONE, 0xFF000000u, 100.0f, 160.0f, 100.0f, 12.0f, 3), ES_OK);
    const FxImage expected = doc.compose();
    doc.restart(false);
    EXPECT_EQ(doc.compose(), expected);
}

TEST(CloneSourceTest, SupportsActiveLayerCompositeAndSpecificLayerSources) {
    // Couche 1 : rectangle rouge sur [0..150). Couche 2 (active) : rectangle bleu sur [0..150).
    FxImage redLeft(static_cast<std::size_t>(kW) * kH * 4u, 0);
    FxImage blueLeft(static_cast<std::size_t>(kW) * kH * 4u, 0);
    for (int y = 0; y < kH; ++y) {
        for (int x = 0; x < kW / 2; ++x) {
            const std::size_t idx = (static_cast<std::size_t>(y) * kW + x) * 4u;
            redLeft[idx + 0u] = 220;
            redLeft[idx + 3u] = 255;
            blueLeft[idx + 2u] = 220;
            blueLeft[idx + 3u] = 128;   // alpha 50% pour distinguer composite vs calque actif
        }
    }

    // 1) layerId = -1 : calque actif uniquement (bleu, pas rouge).
    {
        FxDoc doc(kW, kH);
        doc.layer(redLeft, kW, kH);
        doc.layer(blueLeft, kW, kH);
        ASSERT_EQ(es_clone_set_source(doc.e(), 50.0f, 100.0f, -1, 1), ES_OK);
        ASSERT_EQ(doc.stroke(ES_BRUSH_CLONE, 0xFF000000u, 220.0f, 240.0f, 100.0f, 14.0f, 11), ES_OK);
        const FxImage img = doc.compose();
        // Sur le fond papier clair (~247), le bleu semi-transparent (R petit, B élevé) domine sur le rouge.
        EXPECT_GT(px(img, 230, 100)[2], px(img, 230, 100)[0] + 20);
        const FxImage beforeCrash = img;
        doc.restart(false);
        EXPECT_EQ(doc.compose(), beforeCrash);
    }

    // 2) layerId = 0 : composite visible (rouge + bleu -> R > 80 et B > 80 mélangés).
    {
        FxDoc doc(kW, kH);
        const int rId = doc.layer(redLeft, kW, kH);
        doc.layer(blueLeft, kW, kH);
        const int targetId = doc.layer(FxImage(static_cast<std::size_t>(kW) * kH * 4u, 0), kW, kH);
        ASSERT_GT(targetId, rId);
        ASSERT_EQ(es_clone_set_source(doc.e(), 50.0f, 100.0f, 0, 1), ES_OK);
        ASSERT_EQ(doc.stroke(ES_BRUSH_CLONE, 0xFF000000u, 220.0f, 240.0f, 100.0f, 14.0f, 12), ES_OK);
        const FxImage img = doc.compose();
        // Composite source opaque : le canal rouge du dessous (220) contribue fortement (~110).
        EXPECT_GT(px(img, 230, 100)[0], 90);
        EXPECT_GT(px(img, 230, 100)[2], 90);
        doc.restart(false);
        EXPECT_EQ(doc.compose(), img);
    }
}

TEST(CloneSourceTest, OnlyActivatesForCloneBrushNotOtherBrushes) {
    FxImage redLeft(static_cast<std::size_t>(kW) * kH * 4u, 0);
    for (int y = 0; y < kH; ++y) {
        for (int x = 0; x < kW / 2; ++x) {
            const std::size_t idx = (static_cast<std::size_t>(y) * kW + x) * 4u;
            redLeft[idx + 0u] = 240;
            redLeft[idx + 3u] = 255;
        }
    }
    FxDoc doc(kW, kH);
    const int srcId = doc.layer(redLeft, kW, kH);
    doc.layer(FxImage(static_cast<std::size_t>(kW) * kH * 4u, 0), kW, kH);
    ASSERT_EQ(es_clone_set_source(doc.e(), 50.0f, 100.0f, srcId, 1), ES_OK);

    // Avec un stylo bleu, la source de clonage ne doit PAS détourner le trait.
    ASSERT_EQ(doc.stroke(ES_BRUSH_MARKER, 0xFF0000FFu, 210.0f, 250.0f, 100.0f, 14.0f, 15), ES_OK);
    const FxImage img = doc.compose();
    EXPECT_LT(px(img, 230, 100)[0], 30);
    EXPECT_GT(px(img, 230, 100)[2], 200);
}

int changedRows(const FxImage& a, const FxImage& b, int y0, int y1) {
    int n = 0;
    for (int y = y0; y < y1; ++y) {
        for (int x = 0; x < kW; ++x) {
            for (int c = 0; c < 4; ++c) {
                n += px(a, x, y)[c] != px(b, x, y)[c] ? 1 : 0;
            }
        }
    }
    return n;
}

// --- Aperçu raccordable ----------------------------------------------------------------------------------------------

TEST(TileablePreviewTest, StrokeWrapsAroundTheEdgesOnlyWhenEnabled) {
    // Trait épais qui part du bord gauche : avec l'aperçu raccordable, la part qui sort revient par la droite.
    FxDoc plain(kW, kH);
    const FxImage plainBefore = plain.compose();
    ASSERT_EQ(plain.stroke(ES_BRUSH_MARKER, 0xFFFF0000u, 2.0f, 60.0f, 100.0f, 20.0f, 5), ES_OK);
    EXPECT_EQ(changedBytes(plainBefore, plain.compose(), 270, kW), 0);

    FxDoc wrap(kW, kH);
    ASSERT_EQ(es_set_tileable_preview(wrap.e(), 1), ES_OK);
    const FxImage wrapBefore = wrap.compose();
    ASSERT_EQ(wrap.stroke(ES_BRUSH_MARKER, 0xFFFF0000u, 2.0f, 60.0f, 100.0f, 20.0f, 5), ES_OK);
    const FxImage wrapAfter = wrap.compose();
    EXPECT_GT(changedBytes(wrapBefore, wrapAfter, 270, kW), 0);
    // Le côté gauche est le même dans les deux documents : seul le retour par la droite diffère.
    EXPECT_EQ(changedBytes(plain.compose(), wrapAfter, 0, 200), 0);

    // On peut désactiver l'aperçu : le trait suivant ne revient plus de l'autre côté.
    ASSERT_EQ(es_set_tileable_preview(wrap.e(), 0), ES_OK);
    const FxImage mid = wrap.compose();
    ASSERT_EQ(wrap.stroke(ES_BRUSH_MARKER, 0xFF0000FFu, 2.0f, 60.0f, 30.0f, 20.0f, 6, 4000.0), ES_OK);
    EXPECT_EQ(changedBytes(mid, wrap.compose(), 270, kW), 0);
}

TEST(TileablePreviewTest, WrappedStrokeIsReplayedAfterCrashAndUndoRestoresBothSides) {
    FxDoc doc(kW, kH);
    const FxImage blank = doc.compose();
    ASSERT_EQ(es_set_tileable_preview(doc.e(), 1), ES_OK);
    ASSERT_EQ(doc.stroke(ES_BRUSH_MARKER, 0xFF20A040u, 296.0f, 240.0f, 60.0f, 18.0f, 7), ES_OK);
    ASSERT_EQ(doc.stroke(ES_BRUSH_MARKER, 0xFFFF0000u, 2.0f, 60.0f, 130.0f, 20.0f, 8, 3000.0), ES_OK);
    const FxImage expected = doc.compose();
    ASSERT_NE(fxHash(expected), fxHash(blank));

    doc.restart(false);
    EXPECT_EQ(doc.compose(), expected);

    ASSERT_EQ(es_undo(doc.e()), 1);
    ASSERT_EQ(es_undo(doc.e()), 1);
    EXPECT_EQ(doc.compose(), blank);
}

TEST(TileablePreviewTest, SeparateXAndYWrappingModes) {
    // Mode 0 = désactivé, 1 = X+Y, 2 = X seul, 3 = Y seul. Argument invalide refusé.
    FxDoc doc(kW, kH);
    EXPECT_EQ(es_set_tileable_preview(doc.e(), -1), ES_ERR_ARGUMENT);
    EXPECT_EQ(es_set_tileable_preview(doc.e(), 4), ES_ERR_ARGUMENT);
    for (int mode = 0; mode <= 3; ++mode) {
        EXPECT_EQ(es_set_tileable_preview(doc.e(), mode), ES_OK);
    }

    // Contrôle que le rejeu après arrêt brutal reste déterministe dans les modes 2 (X) et 3 (Y).
    for (const int mode : {2, 3}) {
        FxDoc d(kW, kH);
        EXPECT_EQ(es_set_tileable_preview(d.e(), mode), ES_OK);
        EXPECT_EQ(d.stroke(ES_BRUSH_MARKER, 0xFFFF0000u, 2.0f, 12.0f, 2.0f, 18.0f, 21u + mode), ES_OK);
        const FxImage expected = d.compose();
        d.restart(false);
        EXPECT_EQ(d.compose(), expected);
    }
}

// --- Pointes bitmap : bornes d'enregistrement ---------------------------------------------------------------------

TEST(BitmapTipTest, RegistrationBoundsAreEnforced) {
    FxDoc doc(kW, kH);
    const std::vector<std::uint8_t> big(256u * 256u, 255);
    EXPECT_EQ(es_brush_tip_register(doc.e(), 0, big.data(), 256, 256), ES_OK);
    EXPECT_EQ(es_brush_tip_register(doc.e(), 0, big.data(), 1, 1), ES_OK);        // remplace l'ancienne
    EXPECT_EQ(es_brush_tip_register(doc.e(), 7, big.data(), 256, 1), ES_OK);
    EXPECT_EQ(es_brush_tip_register(doc.e(), 8, big.data(), 1, 256), ES_OK);
    EXPECT_EQ(es_brush_tip_register(doc.e(), 2, big.data(), 257, 16), ES_ERR_ARGUMENT);
    EXPECT_EQ(es_brush_tip_register(doc.e(), 2, big.data(), 16, 257), ES_ERR_ARGUMENT);
    EXPECT_EQ(es_brush_tip_register(doc.e(), 2, big.data(), 0, 16), ES_ERR_ARGUMENT);
    EXPECT_EQ(es_brush_tip_register(doc.e(), 2, big.data(), 16, 0), ES_ERR_ARGUMENT);
    EXPECT_EQ(es_brush_tip_register(doc.e(), 2, big.data(), -4, 16), ES_ERR_ARGUMENT);
    EXPECT_EQ(es_brush_tip_register(doc.e(), -1, big.data(), 16, 16), ES_ERR_ARGUMENT);
    EXPECT_EQ(es_brush_tip_register(doc.e(), 2, nullptr, 16, 16), ES_ERR_ARGUMENT);
}

TEST(BitmapTipTest, TipShapesTheStrokeAndAnUnknownIdFallsBackToTheRoundTip) {
    const std::vector<std::uint8_t> tip = fxCrossTip();
    auto paint = [&](int tipId, bool registerTip) {
        FxDoc doc(kW, kH);
        if (registerTip) {
            EXPECT_EQ(es_brush_tip_register(doc.e(), 3, tip.data(), 33, 33), ES_OK);
        }
        const es_brush_dynamics dyn = fxTipDynamics(tipId);
        EXPECT_EQ(doc.stroke(ES_BRUSH_MARKER, 0xFF303030u, 60.0f, 220.0f, 100.0f, 24.0f, 9, 0.0, 1.0f, nullptr, 0.0f,
                             &dyn), ES_OK);
        return doc.compose();
    };
    const FxImage round = paint(-1, false);
    const FxImage cross = paint(3, true);
    const FxImage unknown = paint(5, true);   // id 5 jamais enregistré
    EXPECT_NE(fxHash(cross), fxHash(round));
    EXPECT_EQ(fxHash(unknown), fxHash(round));
}

TEST(BitmapTipTest, ReplayNeedsTheTipRegisteredBeforeOpeningAndThenMatches) {
    const std::vector<std::uint8_t> tip = fxCrossTip();
    FxDoc doc(kW, kH);
    doc.beforeOpen = [&](es_engine* e) { EXPECT_EQ(es_brush_tip_register(e, 3, tip.data(), 33, 33), ES_OK); };
    doc.restart(true);   // ré-ouvre avec la pointe déjà enregistrée
    const es_brush_dynamics dyn = fxTipDynamics(3);
    ASSERT_EQ(doc.stroke(ES_BRUSH_MARKER, 0xFF303030u, 60.0f, 220.0f, 100.0f, 24.0f, 9, 0.0, 1.0f, nullptr, 0.0f, &dyn),
              ES_OK);
    const FxImage expected = doc.compose();
    doc.restart(false);
    EXPECT_EQ(doc.compose(), expected);
}

// --- Pointes bitmap dans les moteurs temporaires (reprise, frise, timelapse, retrait sélectif) ----------------------

constexpr int kTipId = 3;

int tipStroke(FxDoc& doc, std::uint32_t color, float x0, float x1, float y, std::uint64_t seed) {
    const es_brush_dynamics dyn = fxTipDynamics(kTipId);
    return doc.stroke(ES_BRUSH_MARKER, color, x0, x1, y, 24.0f, seed, 0.0, 1.0f, nullptr, 0.0f, &dyn);
}

void registerCross(es_engine* e) {
    const std::vector<std::uint8_t> tip = fxCrossTip();
    EXPECT_EQ(es_brush_tip_register(e, kTipId, tip.data(), 33, 33), ES_OK);
}

FxImage preview(FxDoc& doc, int step) {
    FxImage out(static_cast<std::size_t>(kW) * kW * 4u);
    int w = 0, h = 0;
    EXPECT_EQ(es_history_preview(doc.e(), step, kW, out.data(), &w, &h), ES_OK);
    out.resize(static_cast<std::size_t>(w) * h * 4u);
    return out;
}

FxImage thumbnail(FxDoc& doc) {
    FxImage out(static_cast<std::size_t>(kW) * kW * 4u);
    int w = 0, h = 0;
    EXPECT_EQ(es_render_thumbnail(doc.e(), kW, out.data(), &w, &h), ES_OK);
    out.resize(static_cast<std::size_t>(w) * h * 4u);
    return out;
}

// Ordre de l'appli Android : pointe enregistrée, document ouvert, puis rendu initialisé (le journal y est rejoué).
TEST(BitmapTipTest, CrashRecoveryKeepsTheTipWhenRegisteredBeforeOpenAndGlInit) {
    FxDoc doc(kW, kH);
    registerCross(doc.e());
    ASSERT_EQ(tipStroke(doc, 0xFF303030u, 60.0f, 220.0f, 100.0f, 9), ES_OK);
    const FxImage expected = doc.compose();
    doc.stop(false);   // arrêt brutal

    es_config cfg{};
    cfg.budget_bytes = 32u * 1024u * 1024u;
    cfg.canvas_w = kW;
    cfg.canvas_h = kH;
    cfg.dp_per_px = 1.5f;
    CpuRenderBackend backend;
    es_engine* e = es_engine_create(&cfg, &backend);
    ASSERT_NE(e, nullptr);
    registerCross(e);
    backend.clearBitmapTips();   // rendu neuf : seul le registre du moteur peut les rendre à glInit
    ASSERT_EQ(es_doc_open(e, doc.path().c_str()), ES_OK);
    ASSERT_EQ(es_gl_init(e), ES_OK);
    ASSERT_EQ(es_set_present_options(e, 0xFFF7F4EEu, 0.0f, 0, ES_GRID_NONE, 64.0f, 0u), ES_OK);
    FxImage recovered(static_cast<std::size_t>(kW) * kH * 4u);
    EXPECT_EQ(es_export_band(e, 1.0f, 0, kH, recovered.data()), ES_OK);
    EXPECT_EQ(recovered, expected);
    EXPECT_EQ(es_doc_close(e), ES_OK);
    es_engine_destroy(e);
}

TEST(BitmapTipTest, SelectiveUndoReplaysTheOtherStrokesWithTheirTip) {
    auto paint = [](bool withMiddle) {
        FxDoc doc(kW, kH);
        registerCross(doc.e());
        EXPECT_EQ(tipStroke(doc, 0xFF303030u, 60.0f, 220.0f, 90.0f, 9), ES_OK);
        if (withMiddle) {
            EXPECT_EQ(doc.stroke(ES_BRUSH_MARKER, 0xFFC02020u, 80.0f, 200.0f, 100.0f, 20.0f, 10), ES_OK);
        }
        EXPECT_EQ(tipStroke(doc, 0xFF2040D0u, 70.0f, 210.0f, 115.0f, 11), ES_OK);
        if (withMiddle) {
            EXPECT_EQ(es_history_selective_undo(doc.e(), 2), ES_OK);
        }
        return doc.compose();
    };
    EXPECT_EQ(paint(true), paint(false));
}

TEST(BitmapTipTest, HistoryPreviewAndTimelapseUseTheTip) {
    FxDoc doc(kW, kH);
    ASSERT_EQ(doc.stroke(ES_BRUSH_MARKER, 0xFFC02020u, 80.0f, 200.0f, 40.0f, 12.0f, 10), ES_OK);
    (void)preview(doc, 1);   // moteur d'aperçu déjà construit : la pointe enregistrée ensuite doit l'atteindre
    registerCross(doc.e());
    ASSERT_EQ(tipStroke(doc, 0xFF303030u, 60.0f, 220.0f, 120.0f, 9), ES_OK);
    const FxImage expected = thumbnail(doc);
    EXPECT_EQ(preview(doc, 2), expected);

    ASSERT_EQ(es_timelapse_open(doc.e(), kW, 2), ES_OK);
    FxImage frame(static_cast<std::size_t>(kW) * kW * 4u);
    FxImage last;
    int w = 0, h = 0;
    while (es_timelapse_next(doc.e(), frame.data(), &w, &h) == 1) {
        last.assign(frame.begin(), frame.begin() + static_cast<std::ptrdiff_t>(w) * h * 4);
    }
    es_timelapse_close(doc.e());
    EXPECT_EQ(last, expected);
}

} // namespace
} // namespace esquisse::test
