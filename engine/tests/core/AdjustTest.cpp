// Réglages v2 (destructifs) et calques de réglage non destructifs (Jalon 4/5). Données fabriquées uniquement.
#include <gtest/gtest.h>

#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

#include "FxDoc.hpp"
#include "esquisse_engine.h"

namespace esquisse::test {
namespace {

constexpr int kW = 300;   // deux tuiles de large, une de haut
constexpr int kH = 200;

// Réglage ponctuel (sans voisinage) qui touche courbes, balance et teinte : donne le même résultat en destructif
// et en calque de réglage.
es_adjust_v2 pointwise() {
    es_adjust_v2 a = fxIdentityAdjust();
    a.hue_deg = 30.0f;
    a.saturation = 20.0f;
    a.lightness = -10.0f;
    a.contrast = 15.0f;
    for (int i = 0; i < 256; ++i) {
        a.curves_luma[i] = static_cast<std::uint8_t>(255 - i);
        a.curves_r[i] = static_cast<std::uint8_t>(std::lround(255.0 * std::pow(i / 255.0, 0.7)));
        a.curves_b[i] = static_cast<std::uint8_t>(std::min(255, i + 20));
    }
    a.bal_shadows[0] = 0.3f;
    a.bal_shadows[1] = -0.2f;
    a.bal_midtones[2] = 0.25f;
    a.bal_highlights[0] = -0.4f;
    a.bal_highlights[1] = 0.1f;
    return a;
}

// Réglage riche : flous, dégradé, grain, trame, netteté (tous les champs de la structure).
es_adjust_v2 everything() {
    es_adjust_v2 a = pointwise();
    a.blur_px = 3.5f;
    a.gradient_map_enabled = 1;
    a.grad_color0 = 0xFF102030u;
    a.grad_color1 = 0xFFE0D0C0u;
    a.motion_blur_px = 6.0f;
    a.motion_angle_deg = 37.0f;
    a.radial_blur_px = 4.0f;
    a.radial_cx = 120.0f;
    a.radial_cy = 80.0f;
    a.sharpen_amount = 0.6f;
    a.grain_amount = 0.2f;
    a.halftone_px = 5.0f;
    return a;
}

::testing::AssertionResult sameAdjust(const es_adjust_v2& a, const es_adjust_v2& b) {
    auto bad = [](const char* what) { return ::testing::AssertionFailure() << "champ différent : " << what; };
    if (a.hue_deg != b.hue_deg) return bad("hue_deg");
    if (a.saturation != b.saturation) return bad("saturation");
    if (a.lightness != b.lightness) return bad("lightness");
    if (a.contrast != b.contrast) return bad("contrast");
    if (a.blur_px != b.blur_px) return bad("blur_px");
    if (std::memcmp(a.curves_luma, b.curves_luma, 256) != 0) return bad("curves_luma");
    if (std::memcmp(a.curves_r, b.curves_r, 256) != 0) return bad("curves_r");
    if (std::memcmp(a.curves_g, b.curves_g, 256) != 0) return bad("curves_g");
    if (std::memcmp(a.curves_b, b.curves_b, 256) != 0) return bad("curves_b");
    for (int i = 0; i < 3; ++i) {
        if (a.bal_shadows[i] != b.bal_shadows[i]) return bad("bal_shadows");
        if (a.bal_midtones[i] != b.bal_midtones[i]) return bad("bal_midtones");
        if (a.bal_highlights[i] != b.bal_highlights[i]) return bad("bal_highlights");
    }
    if (a.gradient_map_enabled != b.gradient_map_enabled) return bad("gradient_map_enabled");
    if (a.grad_color0 != b.grad_color0) return bad("grad_color0");
    if (a.grad_color1 != b.grad_color1) return bad("grad_color1");
    if (a.motion_blur_px != b.motion_blur_px) return bad("motion_blur_px");
    if (a.motion_angle_deg != b.motion_angle_deg) return bad("motion_angle_deg");
    if (a.radial_blur_px != b.radial_blur_px) return bad("radial_blur_px");
    if (a.radial_cx != b.radial_cx) return bad("radial_cx");
    if (a.radial_cy != b.radial_cy) return bad("radial_cy");
    if (a.sharpen_amount != b.sharpen_amount) return bad("sharpen_amount");
    if (a.grain_amount != b.grain_amount) return bad("grain_amount");
    if (a.halftone_px != b.halftone_px) return bad("halftone_px");
    return ::testing::AssertionSuccess();
}

es_adjust_v2 getAdjust(es_engine* e, int id, int* rc = nullptr) {
    es_adjust_v2 out{};
    out.struct_size = sizeof(out);
    const int r = es_adjust_layer_get(e, id, &out);
    if (rc != nullptr) {
        *rc = r;
    }
    return out;
}

// --- Aller-retour des paramètres -----------------------------------------------------------------------------

TEST(AdjustLayerTest, EveryFieldRoundTripsThroughAddAndGet) {
    FxDoc doc(kW, kH);
    doc.patternLayer();
    const es_adjust_v2 in = everything();
    const int id = es_adjust_layer_add(doc.e(), 0, -1, &in);
    ASSERT_GT(id, 0);
    int rc = 0;
    EXPECT_TRUE(sameAdjust(getAdjust(doc.e(), id, &rc), in));
    EXPECT_EQ(rc, ES_OK);
}

TEST(AdjustLayerTest, CurvesBalanceAndBlursSurviveSetGetWithoutLoss) {
    FxDoc doc(kW, kH);
    doc.patternLayer();
    const es_adjust_v2 first = pointwise();
    const int id = es_adjust_layer_add(doc.e(), 0, -1, &first);
    ASSERT_GT(id, 0);
    es_adjust_v2 second = everything();
    second.curves_g[10] = 99;           // une seule case de LUT différente suffit à être détectée
    second.bal_midtones[1] = -0.0625f;
    second.motion_angle_deg = -45.0f;
    ASSERT_EQ(es_adjust_layer_set(doc.e(), id, &second), ES_OK);
    EXPECT_TRUE(sameAdjust(getAdjust(doc.e(), id), second));
}

TEST(AdjustLayerTest, GetSetAndAddRefuseBadArguments) {
    FxDoc doc(kW, kH);
    const int pixels = doc.patternLayer();
    const es_adjust_v2 ok = pointwise();
    es_adjust_v2 out{};
    out.struct_size = sizeof(out);

    es_adjust_v2 bad = ok;
    bad.struct_size = 4;
    EXPECT_EQ(es_adjust_layer_add(doc.e(), 0, -1, &bad), ES_ERR_ARGUMENT);
    bad = ok;
    bad.hue_deg = 181.0f;
    EXPECT_EQ(es_adjust_layer_add(doc.e(), 0, -1, &bad), ES_ERR_ARGUMENT);
    bad = ok;
    bad.blur_px = 51.0f;
    EXPECT_EQ(es_adjust_layer_add(doc.e(), 0, -1, &bad), ES_ERR_ARGUMENT);
    bad = ok;
    bad.bal_shadows[2] = 1.5f;
    EXPECT_EQ(es_adjust_layer_add(doc.e(), 0, -1, &bad), ES_ERR_ARGUMENT);
    bad = ok;
    bad.grain_amount = std::nanf("");
    EXPECT_EQ(es_adjust_layer_add(doc.e(), 0, -1, &bad), ES_ERR_ARGUMENT);
    EXPECT_EQ(es_adjust_layer_add(doc.e(), 0, -1, nullptr), ES_ERR_ARGUMENT);
    EXPECT_EQ(es_adjust_layer_add(doc.e(), 0, 99, &ok), ES_ERR_ARGUMENT);
    EXPECT_EQ(es_adjust_layer_add(doc.e(), 999, -1, &ok), ES_ERR_ARGUMENT);

    // Un calque de pixels n'est pas un calque de réglage.
    EXPECT_EQ(es_adjust_layer_set(doc.e(), pixels, &ok), ES_ERR_ARGUMENT);
    EXPECT_EQ(es_adjust_layer_get(doc.e(), pixels, &out), ES_ERR_ARGUMENT);
    EXPECT_EQ(es_adjust_layer_get(doc.e(), 0, &out), ES_ERR_ARGUMENT);
    EXPECT_EQ(es_adjust_layer_get(doc.e(), 4242, &out), ES_ERR_ARGUMENT);
    out.struct_size = 8;
    const int id = es_adjust_layer_add(doc.e(), 0, -1, &ok);
    ASSERT_GT(id, 0);
    EXPECT_EQ(es_adjust_layer_get(doc.e(), id, &out), ES_ERR_ARGUMENT);
    // Rien n'a été ajouté par les refus : un seul calque de réglage.
    EXPECT_EQ(es_history_state(doc.e()) & ES_HISTORY_CAN_UNDO, ES_HISTORY_CAN_UNDO);
}

// --- Destructif et non destructif ------------------------------------------------------------------------------

TEST(AdjustLayerTest, PointwiseCommitMatchesAnAdjustmentLayerOnTheSameSource) {
    FxDoc destructive(kW, kH);
    destructive.patternLayer();
    const FxImage before = destructive.compose();
    const es_adjust_v2 a = pointwise();
    ASSERT_EQ(es_adjust_v2_commit(destructive.e(), &a), ES_OK);
    const FxImage committed = destructive.compose();
    ASSERT_NE(fxHash(committed), fxHash(before)) << "le réglage de test ne change rien";

    FxDoc live(kW, kH);
    live.patternLayer();
    ASSERT_EQ(fxHash(live.compose()), fxHash(before));
    ASSERT_GT(es_adjust_layer_add(live.e(), 0, -1, &a), 0);
    EXPECT_EQ(fxMaxDiff(live.compose(), committed), 0);
}

TEST(AdjustLayerTest, BlurAgreesAwayFromTileAndCanvasEdges) {
    es_adjust_v2 a = fxIdentityAdjust();
    a.blur_px = 2.0f;

    FxDoc destructive(kW, kH);
    destructive.patternLayer();
    const FxImage before = destructive.compose();
    ASSERT_EQ(es_adjust_v2_commit(destructive.e(), &a), ES_OK);
    const FxImage committed = destructive.compose();
    ASSERT_NE(fxHash(committed), fxHash(before));

    FxDoc live(kW, kH);
    live.patternLayer();
    ASSERT_GT(es_adjust_layer_add(live.e(), 0, -1, &a), 0);
    const FxImage layered = live.compose();
    ASSERT_NE(fxHash(layered), fxHash(before));

    // Le calque de réglage ne voit que sa tuile : on compare loin des bords de tuile (x = 256) et de toile.
    int worst = 0;
    for (int y = 20; y < kH - 20; ++y) {
        for (int x = 20; x < 256 - 20; ++x) {
            for (int c = 0; c < 4; ++c) {
                const std::size_t i = (static_cast<std::size_t>(y) * kW + x) * 4u + c;
                worst = std::max(worst, std::abs(static_cast<int>(committed[i]) - static_cast<int>(layered[i])));
            }
        }
    }
    EXPECT_LE(worst, 1);
}

TEST(AdjustLayerTest, CommitIsRestrictedToTheSelectionAndUndoRestoresExactly) {
    FxDoc doc(kW, kH);
    doc.patternLayer();
    const FxImage before = doc.compose();
    const float lasso[] = {40, 30, 140, 30, 140, 110, 40, 110};
    ASSERT_EQ(es_selection_lasso(doc.e(), lasso, 4, 0), ES_OK);
    const es_adjust_v2 a = pointwise();
    ASSERT_EQ(es_adjust_v2_commit(doc.e(), &a), ES_OK);
    const FxImage after = doc.compose();
    auto px = [&](const FxImage& img, int x, int y) {
        return img[(static_cast<std::size_t>(y) * kW + x) * 4u + 1];
    };
    EXPECT_NE(px(after, 80, 60), px(before, 80, 60));
    EXPECT_EQ(px(after, 200, 150), px(before, 200, 150));
    EXPECT_EQ(px(after, 10, 10), px(before, 10, 10));

    ASSERT_EQ(es_undo(doc.e()), 1);
    EXPECT_EQ(doc.compose(), before);
    ASSERT_EQ(es_redo(doc.e()), 1);
    EXPECT_EQ(doc.compose(), after);
}

TEST(AdjustCommitTest, IdentityIsANoOpWithoutHistoryStep) {
    FxDoc doc(kW, kH);
    doc.patternLayer();
    const int state = es_history_state(doc.e());
    const FxImage before = doc.compose();
    const es_adjust_v2 identity = fxIdentityAdjust();
    EXPECT_EQ(es_adjust_v2_commit(doc.e(), &identity), ES_OK);
    EXPECT_EQ(es_history_state(doc.e()), state);
    EXPECT_EQ(doc.compose(), before);
}

TEST(AdjustCommitTest, PreviewNeverTouchesTheDocumentAndCommitCancelsIt) {
    FxDoc doc(kW, kH);
    doc.patternLayer();
    const FxImage before = doc.compose();
    const es_adjust_v2 a = pointwise();
    ASSERT_EQ(es_adjust_preview(doc.e(), &a), ES_OK);
    EXPECT_EQ(doc.compose(), before);
    ASSERT_EQ(es_adjust_preview(doc.e(), nullptr), ES_OK);
    EXPECT_EQ(doc.compose(), before);

    ASSERT_EQ(es_adjust_preview(doc.e(), &a), ES_OK);
    ASSERT_EQ(es_adjust_v2_commit(doc.e(), &a), ES_OK);
    const FxImage withPreview = doc.compose();

    FxDoc other(kW, kH);
    other.patternLayer();
    ASSERT_EQ(es_adjust_v2_commit(other.e(), &a), ES_OK);
    EXPECT_EQ(withPreview, other.compose());
}

TEST(AdjustCommitTest, RefusesAdjustmentLayersAndBadArguments) {
    FxDoc doc(kW, kH);
    doc.patternLayer();
    const es_adjust_v2 a = pointwise();
    es_adjust_v2 bad = a;
    bad.struct_size = 0;
    EXPECT_EQ(es_adjust_v2_commit(doc.e(), &bad), ES_ERR_ARGUMENT);
    EXPECT_EQ(es_adjust_preview(doc.e(), &bad), ES_ERR_ARGUMENT);
    EXPECT_EQ(es_adjust_v2_commit(doc.e(), nullptr), ES_ERR_ARGUMENT);
    bad = a;
    bad.contrast = -101.0f;
    EXPECT_EQ(es_adjust_v2_commit(doc.e(), &bad), ES_ERR_ARGUMENT);

    const int id = es_adjust_layer_add(doc.e(), 0, -1, &a);
    ASSERT_GT(id, 0);
    ASSERT_EQ(es_layer_set_active(doc.e(), id), ES_OK);
    EXPECT_EQ(es_adjust_v2_commit(doc.e(), &a), ES_ERR_STATE);
    EXPECT_EQ(es_adjust_preview(doc.e(), &a), ES_ERR_STATE);
}

// --- Annuler / rétablir ---------------------------------------------------------------------------------------

TEST(AdjustLayerTest, UndoRedoOfAddAndSetWalksTheWholeHistory) {
    FxDoc doc(kW, kH);
    doc.patternLayer();
    const FxImage base = doc.compose();

    const es_adjust_v2 first = pointwise();
    const int id = es_adjust_layer_add(doc.e(), 0, -1, &first);
    ASSERT_GT(id, 0);
    const FxImage withFirst = doc.compose();
    ASSERT_NE(fxHash(withFirst), fxHash(base));

    es_adjust_v2 second = fxIdentityAdjust();
    second.hue_deg = -90.0f;
    second.lightness = 25.0f;
    ASSERT_EQ(es_adjust_layer_set(doc.e(), id, &second), ES_OK);
    const FxImage withSecond = doc.compose();
    ASSERT_NE(fxHash(withSecond), fxHash(withFirst));
    EXPECT_TRUE(sameAdjust(getAdjust(doc.e(), id), second));

    // Annuler le réglage : les paramètres et l'image d'avant reviennent.
    ASSERT_EQ(es_undo(doc.e()), 1);
    EXPECT_TRUE(sameAdjust(getAdjust(doc.e(), id), first));
    EXPECT_EQ(doc.compose(), withFirst);
    // Annuler l'ajout : le calque disparaît.
    ASSERT_EQ(es_undo(doc.e()), 1);
    int rc = 0;
    getAdjust(doc.e(), id, &rc);
    EXPECT_EQ(rc, ES_ERR_ARGUMENT);
    EXPECT_EQ(doc.compose(), base);

    // Rétablir dans l'ordre.
    ASSERT_EQ(es_redo(doc.e()), 1);
    EXPECT_TRUE(sameAdjust(getAdjust(doc.e(), id), first));
    EXPECT_EQ(doc.compose(), withFirst);
    ASSERT_EQ(es_redo(doc.e()), 1);
    EXPECT_TRUE(sameAdjust(getAdjust(doc.e(), id), second));
    EXPECT_EQ(doc.compose(), withSecond);
    EXPECT_EQ(es_redo(doc.e()), 0);
}

TEST(AdjustLayerTest, ANewEditAfterUndoDropsTheRedoBranch) {
    FxDoc doc(kW, kH);
    doc.patternLayer();
    const es_adjust_v2 a = pointwise();
    const int id = es_adjust_layer_add(doc.e(), 0, -1, &a);
    ASSERT_GT(id, 0);
    es_adjust_v2 b = fxIdentityAdjust();
    b.saturation = -60.0f;
    ASSERT_EQ(es_adjust_layer_set(doc.e(), id, &b), ES_OK);
    ASSERT_EQ(es_undo(doc.e()), 1);
    es_adjust_v2 c = fxIdentityAdjust();
    c.contrast = 40.0f;
    ASSERT_EQ(es_adjust_layer_set(doc.e(), id, &c), ES_OK);
    EXPECT_EQ(es_history_state(doc.e()) & ES_HISTORY_CAN_REDO, 0);
    EXPECT_TRUE(sameAdjust(getAdjust(doc.e(), id), c));
}

// --- Rejeu du journal -------------------------------------------------------------------------------------------

TEST(AdjustReplayTest, CrashReopenReplaysDestructiveAndLayerAdjustments) {
    FxDoc doc(kW, kH);
    doc.patternLayer();
    const es_adjust_v2 destructive = pointwise();
    ASSERT_EQ(es_adjust_v2_commit(doc.e(), &destructive), ES_OK);
    const es_adjust_v2 live = everything();
    const int id = es_adjust_layer_add(doc.e(), 0, -1, &live);
    ASSERT_GT(id, 0);
    es_adjust_v2 changed = fxIdentityAdjust();
    changed.hue_deg = 120.0f;
    changed.curves_luma[128] = 7;
    ASSERT_EQ(es_adjust_layer_set(doc.e(), id, &changed), ES_OK);
    const FxImage expected = doc.compose();

    doc.restart(false);   // arrêt brutal : rejeu du journal seul
    EXPECT_EQ(doc.compose(), expected);
    EXPECT_TRUE(sameAdjust(getAdjust(doc.e(), id), changed));
}

TEST(AdjustReplayTest, CleanCloseAfterCheckpointKeepsParametersAndPixels) {
    FxDoc doc(kW, kH);
    doc.patternLayer();
    const es_adjust_v2 destructive = pointwise();
    ASSERT_EQ(es_adjust_v2_commit(doc.e(), &destructive), ES_OK);
    const es_adjust_v2 live = everything();
    const int id = es_adjust_layer_add(doc.e(), 0, -1, &live);
    ASSERT_GT(id, 0);
    ASSERT_EQ(es_doc_checkpoint(doc.e()), ES_OK);
    const FxImage expected = doc.compose();

    doc.restart(true);
    EXPECT_EQ(doc.compose(), expected);
    EXPECT_TRUE(sameAdjust(getAdjust(doc.e(), id), live));
}

TEST(AdjustReplayTest, JournalAfterCheckpointIsReplayedOnTopOfTheSnapshot) {
    FxDoc doc(kW, kH);
    doc.patternLayer();
    const es_adjust_v2 live = pointwise();
    const int id = es_adjust_layer_add(doc.e(), 0, -1, &live);
    ASSERT_GT(id, 0);
    ASSERT_EQ(es_doc_checkpoint(doc.e()), ES_OK);
    es_adjust_v2 later = fxIdentityAdjust();
    later.lightness = 35.0f;
    ASSERT_EQ(es_adjust_layer_set(doc.e(), id, &later), ES_OK);
    const es_adjust_v2 commit = everything();
    ASSERT_EQ(es_layer_set_active(doc.e(), 1), ES_OK);
    ASSERT_EQ(es_adjust_v2_commit(doc.e(), &commit), ES_OK);
    const FxImage expected = doc.compose();

    doc.restart(false);
    EXPECT_EQ(doc.compose(), expected);
    EXPECT_TRUE(sameAdjust(getAdjust(doc.e(), id), later));
}

// Limite assumée : state.bin ne porte pas les étapes de structure (nouveau calque, calque de réglage ou de texte). Au
// checkpoint, l'historique jusqu'à la dernière de ces étapes est abandonné, comme pour tout ajout de calque ; seul reste
// ce qui suit (ici le dernier trait). Sans calque de réglage, les traits précédents restent annulables.
TEST(AdjustReplayTest, UndoHistoryIsCutAtTheLastStructureStepWhenCheckpointedWithAnAdjustmentLayer) {
    auto depthAfter = [](bool withAdjustLayer, bool cleanClose) {
        FxDoc doc(kW, kH);
        doc.patternLayer();
        for (int i = 0; i < 3; ++i) {
            EXPECT_EQ(doc.stroke(ES_BRUSH_MARKER, 0xFF2040D0u, 30.0f, 200.0f, 30.0f + 40.0f * i, 10.0f, 1u + i,
                                 i * 5000.0), ES_OK);
        }
        if (withAdjustLayer) {
            const es_adjust_v2 a = pointwise();
            EXPECT_GT(es_adjust_layer_add(doc.e(), 0, -1, &a), 0);
        }
        EXPECT_EQ(doc.stroke(ES_BRUSH_MARKER, 0xFF2040D0u, 30.0f, 200.0f, 150.0f, 10.0f, 9u, 20000.0), ES_OK);
        EXPECT_EQ(es_doc_checkpoint(doc.e()), ES_OK);
        doc.restart(cleanClose);
        int n = 0;
        while (es_undo(doc.e()) == 1) {
            ++n;
        }
        return n;
    };
    for (const bool clean : {false, true}) {
        const char* mode = clean ? "fermeture propre" : "arrêt brutal";
        EXPECT_EQ(depthAfter(true, clean), 1) << mode;
        EXPECT_GT(depthAfter(false, clean), 1) << mode;
    }
}

} // namespace
} // namespace esquisse::test
