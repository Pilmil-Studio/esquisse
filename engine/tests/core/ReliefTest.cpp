// Relief d'empâtement (évolution 25). Données fabriquées uniquement.
#include <gtest/gtest.h>

#include <cstdlib>
#include <vector>

#include "FakeBackend.hpp"
#include "FxDoc.hpp"
#include "tiles/TileConstants.hpp"

namespace esquisse::test {
namespace {

constexpr int kW = 600;
constexpr int kH = 400;
constexpr std::uint32_t kRed = 0xFFC02020u;

// Trait horizontal à y, à travers la frontière de tuiles x = 256 (et y = 256 pour y proche).
void stroke(es_engine* e, float y, int brush = ES_BRUSH_PEN, float radius = 24.0f) {
    std::vector<es_raw_sample> samples;
    for (int i = 0; i <= 40; ++i) {
        es_raw_sample s{};
        s.sx = 100.0f + static_cast<float>(i) * 10.0f;
        s.sy = y;
        s.t_ms = 1000.0 + i * 8.0;
        s.pressure = 1.0f;
        s.touch_major = -1.0f;
        samples.push_back(s);
    }
    ASSERT_EQ(es_stroke_begin(e, brush, radius, kRed, 1.0f, 7u, kFxIdentity, samples.data()), ES_OK);
    ASSERT_EQ(es_stroke_add(e, samples.data() + 1, static_cast<int>(samples.size()) - 1), ES_OK);
    ASSERT_EQ(es_stroke_end(e), ES_OK);
}

int paintLayer(FxDoc& doc, bool relief) {
    const int id = es_layer_add(doc.e(), 1);
    EXPECT_GT(id, 0);
    EXPECT_EQ(es_layer_set_active(doc.e(), id), ES_OK);
    if (relief) EXPECT_EQ(es_layer_set_relief(doc.e(), id, 1), ES_OK);
    return id;
}

TEST(ReliefTest, DisabledByDefaultAndShadesOnlyPaintedPixels) {
    FxDoc flat(kW, kH), lit(kW, kH);
    const int flatId = paintLayer(flat, false);
    EXPECT_EQ(es_layer_get_relief(flat.e(), flatId), 0);
    const int litId = paintLayer(lit, true);
    EXPECT_EQ(es_layer_get_relief(lit.e(), litId), 1);
    EXPECT_EQ(flat.compose(), lit.compose()) << "activé sans trait : rien ne change";
    stroke(flat.e(), 260.0f);
    stroke(lit.e(), 260.0f);
    const FxImage a = flat.compose();
    const FxImage b = lit.compose();
    EXPECT_NE(a, b);
    for (int x = 0; x < kW; ++x) {
        for (const int y : {100, 380}) {
            ASSERT_EQ(a[(y * kW + x) * 4], b[(y * kW + x) * 4]) << "papier intact";
        }
    }
    // Lumière en haut à gauche : le bord haut s'éclaircit, le bord bas s'assombrit, sans couture de tuile.
    for (const int x : {200, 255, 256, 257, 300}) {
        int lighter = 0, darker = 0;
        for (int y = 230; y < 290; ++y) {
            const int d = b[(y * kW + x) * 4] - a[(y * kW + x) * 4];
            if (d > 0) lighter = y;
            if (d < 0 && darker == 0) darker = y;
        }
        EXPECT_GT(lighter, 0) << x;
        EXPECT_GT(darker, lighter) << x;
    }
    // Désactivé, le dessin revient à plat ; réactivé, la hauteur est toujours là.
    ASSERT_EQ(es_layer_set_relief(lit.e(), litId, 0), ES_OK);
    EXPECT_EQ(lit.compose(), a);
    ASSERT_EQ(es_layer_set_relief(lit.e(), litId, 1), ES_OK);
    EXPECT_EQ(lit.compose(), b);
}

TEST(ReliefTest, UndoRedoReopenAndJournalReplayAreExact) {
    FxDoc doc(kW, kH);
    paintLayer(doc, true);
    stroke(doc.e(), 150.0f);
    const FxImage one = doc.compose();
    stroke(doc.e(), 170.0f);
    const FxImage two = doc.compose();
    ASSERT_EQ(es_undo(doc.e()), 1);
    EXPECT_EQ(doc.compose(), one);
    ASSERT_EQ(es_redo(doc.e()), 1);
    EXPECT_EQ(doc.compose(), two);
    stroke(doc.e(), 160.0f, ES_BRUSH_ERASER, 12.0f);
    const FxImage erased = doc.compose();
    EXPECT_NE(erased, two);

    doc.restart(false);   // arrêt brutal : le journal est rejoué
    EXPECT_EQ(doc.compose(), erased);
    ASSERT_EQ(es_undo(doc.e()), 1);
    EXPECT_EQ(doc.compose(), two);
    ASSERT_EQ(es_redo(doc.e()), 1);
    doc.restart(true);    // state.bin
    EXPECT_EQ(doc.compose(), erased);
    ASSERT_EQ(es_undo(doc.e()), 1);
    EXPECT_EQ(doc.compose(), two);
}

TEST(ReliefTest, SmudgeAndAlphaLockKeepTheHeightAndSelectiveUndoIsRefused) {
    FxDoc doc(kW, kH);
    const int id = paintLayer(doc, true);
    stroke(doc.e(), 150.0f);
    EXPECT_EQ(es_history_can_selective_undo(doc.e(), es_history_count(doc.e())), 0);
    stroke(doc.e(), 150.0f, ES_BRUSH_SMUDGE, 20.0f);
    ASSERT_EQ(es_layer_set_props(doc.e(), id, 1.0f, ES_BLEND_NORMAL, 1, 1, 0), ES_OK);
    stroke(doc.e(), 160.0f);
    const FxImage live = doc.compose();
    doc.restart(false);
    EXPECT_EQ(doc.compose(), live);
}

TEST(ReliefTest, ErasedPaintLosesItsThickness) {
    FxDoc doc(kW, kH), fresh(kW, kH);
    paintLayer(doc, true);
    paintLayer(fresh, true);
    for (int i = 0; i < 3; ++i) stroke(doc.e(), 150.0f);
    stroke(doc.e(), 150.0f, ES_BRUSH_ERASER, 60.0f);
    stroke(doc.e(), 150.0f);
    stroke(fresh.e(), 150.0f);
    EXPECT_LE(fxMaxDiff(doc.compose(), fresh.compose()), 2);
}

TEST(ReliefTest, ActiveLayerDisplayMatchesTheExport) {
    es_config cfg{};
    cfg.budget_bytes = 32u * 1024u * 1024u;
    cfg.canvas_w = kW;
    cfg.canvas_h = kH;
    cfg.dp_per_px = 1.5f;
    TempDir dir;
    FakeBackend backend{0};
    es_engine* e = es_engine_create(&cfg, &backend);
    ASSERT_EQ(es_gl_init(e), ES_OK);
    ASSERT_EQ(es_doc_open(e, dir.path().c_str()), ES_OK);
    ASSERT_EQ(es_set_present_options(e, 0xFFF7F4EEu, 0.0f, 0, ES_GRID_NONE, 64.0f, 0u), ES_OK);
    const int id = es_layer_add(e, 1);
    ASSERT_EQ(es_layer_set_active(e, id), ES_OK);
    ASSERT_EQ(es_layer_set_relief(e, id, 1), ES_OK);
    stroke(e, 260.0f);
    stroke(e, 280.0f);
    std::vector<std::uint8_t> flat(static_cast<std::size_t>(kW) * kH * 4u);
    ASSERT_EQ(es_export_band(e, 1.0f, 0, kH, flat.data()), ES_OK);
    for (const int x : {150, 255, 256, 300}) {
        for (int y = 225; y < 315; ++y) {
            const auto shown = backend.readAbovePixel(x, y);
            if (shown[3] != 255) continue;
            for (int c = 0; c < 3; ++c) {
                ASSERT_LE(std::abs(shown[c] - flat[(static_cast<std::size_t>(y) * kW + x) * 4u + c]), 1)
                    << x << "," << y;
            }
        }
    }
    es_engine_destroy(e);
}

TEST(ReliefTest, BudgetRefusesBeyondThirtyTwoMebibytes) {
    FxDoc doc(2048, 2048, 64u * 1024u * 1024u);
    int refused = 0;
    for (int i = 0; i < 9; ++i) {
        const int id = es_layer_add(doc.e(), i + 1);
        ASSERT_GT(id, 0);
        const int rc = es_layer_set_relief(doc.e(), id, 1);
        if (rc != ES_OK) {
            EXPECT_EQ(rc, ES_ERR_MEMORY);
            ++refused;
        }
    }
    EXPECT_EQ(refused, 1);
}

TEST(ReliefTest, SelectiveUndoIsRefusedWhileHiddenHeightsRemain) {
    FxDoc doc(kW, kH);
    const int id = paintLayer(doc, false);
    stroke(doc.e(), 150.0f, ES_BRUSH_PEN, 60.0f);
    ASSERT_EQ(es_layer_set_relief(doc.e(), id, 1), ES_OK);
    stroke(doc.e(), 150.0f);
    const int step = es_history_count(doc.e());
    ASSERT_EQ(es_layer_set_relief(doc.e(), id, 0), ES_OK);
    // Retirer le trait rendrait les pixels, pas l'épaisseur : son empreinte reviendrait avec le relief.
    EXPECT_EQ(es_history_can_selective_undo(doc.e(), step), 0);
    EXPECT_NE(es_history_selective_undo(doc.e(), step), ES_OK);
}

// Nombre de calques en relief, pour vérifier le plafond (32 Mio : 8 calques en 2048², 5 en 2560²).
int reliefCount(es_engine* e, const std::vector<int>& ids) {
    int n = 0;
    for (const int id : ids) n += es_layer_get_relief(e, id) == 1 ? 1 : 0;
    return n;
}

std::vector<int> reliefLayers(FxDoc& doc, int count) {
    std::vector<int> ids;
    for (int i = 0; i < count; ++i) {
        ids.push_back(es_layer_add(doc.e(), i + 1));
        EXPECT_EQ(es_layer_set_relief(doc.e(), ids.back(), 1), ES_OK);
    }
    return ids;
}

TEST(ReliefTest, CanvasGrowthBeyondTheHeightBudgetIsRefused) {
    FxDoc doc(2048, 2048, 64u * 1024u * 1024u);
    const std::vector<int> ids = reliefLayers(doc, 8);
    EXPECT_EQ(es_canvas_resize(doc.e(), 2560, 2560, 0, 0), ES_ERR_MEMORY);
    EXPECT_EQ(doc.width(), 1024) << "miniature : la toile reste carrée";
    EXPECT_EQ(reliefCount(doc.e(), ids), 8);
    // Sans changer le nombre de tuiles, rien n'est refusé.
    EXPECT_EQ(es_canvas_resize(doc.e(), 2040, 2040, 0, 0), ES_OK);
    for (std::size_t i = 5; i < ids.size(); ++i) ASSERT_EQ(es_layer_set_relief(doc.e(), ids[i], 0), ES_OK);
    EXPECT_EQ(es_canvas_resize(doc.e(), 2560, 2560, 0, 0), ES_OK);
}

TEST(ReliefTest, UndoNeverRestoresMoreHeightsThanTheBudget) {
    FxDoc doc(2560, 2560, 64u * 1024u * 1024u);
    ASSERT_EQ(es_canvas_resize(doc.e(), 2048, 2048, 0, 0), ES_OK);
    const std::vector<int> ids = reliefLayers(doc, 8);
    ASSERT_EQ(es_undo(doc.e()), 1);   // la toile redevient 2560²
    EXPECT_LE(reliefCount(doc.e(), ids), 5);
    doc.restart(false);
    EXPECT_LE(reliefCount(doc.e(), ids), 5);
}

TEST(ReliefTest, DuplicateMergeAndCanvasOpsCarryTheHeight) {
    FxDoc doc(kW, kH);
    paintLayer(doc, false);
    const int id = paintLayer(doc, true);
    stroke(doc.e(), 150.0f);
    const FxImage lit = doc.compose();

    ASSERT_GT(es_layer_duplicate(doc.e(), id), 0);
    ASSERT_EQ(es_undo(doc.e()), 1);
    EXPECT_EQ(doc.compose(), lit);

    ASSERT_EQ(es_layer_merge_down(doc.e(), id), ES_OK);
    EXPECT_LE(fxMaxDiff(doc.compose(), lit), 1) << "la fusion cuit l'éclairage";
    ASSERT_EQ(es_undo(doc.e()), 1);
    EXPECT_EQ(doc.compose(), lit);

    ASSERT_EQ(es_canvas_resize(doc.e(), kW + 100, kH, 0, 0), ES_OK);
    ASSERT_EQ(es_undo(doc.e()), 1);
    EXPECT_EQ(doc.compose(), lit);

    ASSERT_EQ(es_layer_remove(doc.e(), id), ES_OK);
    EXPECT_NE(doc.compose(), lit);
}

} // namespace
} // namespace esquisse::test
