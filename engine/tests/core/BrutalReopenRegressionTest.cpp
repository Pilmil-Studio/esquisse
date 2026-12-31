// Tests déterministes de non-régression pour les divergences après checkpoint et réouverture brutale :
//  1. état humide (mécanisme historique de la série 36) ;
//  2. pointes bitmap, double pointe, fluidité, texte et redimensionnement ;
//  3. rétablissement (`es_redo`) après `es_doc_checkpoint` suivi d'un arrêt brutal ;
//  4. plusieurs annulations/rétablissements de part et d'autre d'un checkpoint ;
//  5. mini-stress déterministe sans purge préalable de `redoStack_` ;
//  6. transfert autonome d'un calque entre variantes (lien + détachement + renommage), annulable/rétablissable.
// Données fabriquées uniquement.
#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

#include "FxDoc.hpp"
#include "esquisse_engine.h"

namespace esquisse::test {
namespace {

constexpr int kW = 300;
constexpr int kH = 200;
constexpr std::uint32_t kBudget = 32u * 1024u * 1024u;

void registerTestTips(es_engine* e) {
    const auto cross = fxCrossTip();
    std::vector<std::uint8_t> disc(32u * 32u, 0);
    for (int y = 0; y < 32; ++y) {
        for (int x = 0; x < 32; ++x) {
            const float dx = static_cast<float>(x) - 15.5f;
            const float dy = static_cast<float>(y) - 15.5f;
            disc[static_cast<std::size_t>(y) * 32u + static_cast<std::size_t>(x)] =
                static_cast<std::uint8_t>(std::clamp(255.0f - 16.0f * (std::sqrt(dx * dx + dy * dy) - 8.0f), 0.0f, 255.0f));
        }
    }
    EXPECT_EQ(es_brush_tip_register(e, 1, cross.data(), 33, 33), ES_OK);
    EXPECT_EQ(es_brush_tip_register(e, 2, disc.data(), 32, 32), ES_OK);
}

void preparePair(FxDoc& model, FxDoc& tested) {
    model.beforeOpen = registerTestTips;
    tested.beforeOpen = registerTestTips;
    registerTestTips(model.e());
    registerTestTips(tested.e());
    fxInstallTestFont(model, "font.ttf");
    fxInstallTestFont(tested, "font.ttf");
}

::testing::AssertionResult sameComposite(const FxDoc& model, const FxDoc& tested) {
    int mw = 0, mh = 0, tw = 0, th = 0;
    model.size(mw, mh);
    tested.size(tw, th);
    if (mw != tw || mh != th) {
        return ::testing::AssertionFailure() << "taille " << tw << "x" << th << " au lieu de " << mw << "x" << mh;
    }
    const FxImage a = model.compose();
    const FxImage b = tested.compose();
    if (a != b) {
        for (std::size_t i = 0; i < a.size(); ++i) {
            if (a[i] != b[i]) {
                const std::size_t p = i / 4u;
                return ::testing::AssertionFailure()
                       << "écart au pixel (" << p % static_cast<std::size_t>(mw) << ", "
                       << p / static_cast<std::size_t>(mw) << ") canal " << i % 4u << " : "
                       << static_cast<int>(b[i]) << " au lieu de " << static_cast<int>(a[i]);
            }
        }
    }
    return ::testing::AssertionSuccess();
}

int wetStroke(FxDoc& d, std::uint32_t color, float x0, float x1, float y, std::uint64_t seed, double t0, float wetness) {
    es_brush_overrides ov{};
    ov.grain_strength = ov.hardness = ov.speed_sensitivity = ov.scatter = ov.tilt_response = ov.fixed_aspect = -1.0f;
    ov.start_style = ov.end_style = ov.tip_shape = -1;
    ov.wetness = wetness;
    return d.stroke(ES_BRUSH_GOUACHE, color, x0, x1, y, 14.0f, seed, t0, 0.9f, &ov, 1.0f, nullptr);
}

TEST(BrutalReopenRegressionTest, WetTilesSurviveCheckpointAndBrutalReopen) {
    FxDoc model(kW, kH, kBudget);
    FxDoc tested(kW, kH, kBudget);
    preparePair(model, tested);

    const FxImage base = fxPattern(kW, kH);
    ASSERT_EQ(model.layer(base, kW, kH), tested.layer(base, kW, kH));

    ASSERT_EQ(wetStroke(model, 0xFFD03020u, 20, 180, 70, 11u, 100.0, 0.7f), ES_OK);
    ASSERT_EQ(wetStroke(tested, 0xFFD03020u, 20, 180, 70, 11u, 100.0, 0.7f), ES_OK);
    ASSERT_EQ(es_doc_checkpoint(tested.e()), ES_OK);

    // Second trait humide proche dans le temps : doit mélanger le même pigment résiduel après arrêt brutal.
    ASSERT_EQ(wetStroke(model, 0xFF2050D0u, 60, 220, 74, 22u, 650.0, 0.65f), ES_OK);
    ASSERT_EQ(wetStroke(tested, 0xFF2050D0u, 60, 220, 74, 22u, 650.0, 0.65f), ES_OK);
    tested.restart(false);
    ASSERT_TRUE(sameComposite(model, tested));

    ASSERT_EQ(wetStroke(model, 0xFF30B040u, 80, 260, 76, 33u, 1100.0, 0.6f), ES_OK);
    ASSERT_EQ(wetStroke(tested, 0xFF30B040u, 80, 260, 76, 33u, 1100.0, 0.6f), ES_OK);
    ASSERT_TRUE(sameComposite(model, tested));
}

TEST(BrutalReopenRegressionTest, BitmapTipDualTipLiquifyTextResizeSurviveBrutalReopen) {
    FxDoc model(kW, kH, kBudget);
    FxDoc tested(kW, kH, kBudget);
    preparePair(model, tested);

    const FxImage base = fxPattern(kW, kH);
    ASSERT_EQ(model.layer(base, kW, kH), tested.layer(base, kW, kH));

    es_brush_dynamics dyn = fxTipDynamics(1);
    dyn.dual_tip_shape = 2;
    dyn.dual_tip_scale = 1.4f;
    dyn.dual_tip_strength = 0.55f;
    dyn.hue_jitter = 0.15f;
    dyn.contour_noise = 0.2f;
    ASSERT_EQ(model.stroke(ES_BRUSH_MARKER, 0xFFE07020u, 30, 230, 90, 12.0f, 101u, 100.0, 0.9f, nullptr, 0.0f, &dyn), ES_OK);
    ASSERT_EQ(tested.stroke(ES_BRUSH_MARKER, 0xFFE07020u, 30, 230, 90, 12.0f, 101u, 100.0, 0.9f, nullptr, 0.0f, &dyn), ES_OK);

    // Fluidité (déformation) via API directe.
    const float pts[6] = {90.f, 80.f, 130.f, 105.f, 170.f, 120.f};
    ASSERT_EQ(es_liquify_stroke(model.e(), 0, 28.0f, 0.65f, pts, 3), ES_OK);
    ASSERT_EQ(es_liquify_stroke(tested.e(), 0, 28.0f, 0.65f, pts, 3), ES_OK);

    es_text_layer_info txt{};
    txt.struct_size = sizeof(txt);
    txt.x = 40.f;
    txt.y = 140.f;
    txt.font_px = 24.f;
    txt.argb = 0xFF1E1E20u;
    std::snprintf(txt.font_id, sizeof(txt.font_id), "font.ttf");
    std::snprintf(txt.utf8_text, sizeof(txt.utf8_text), "Esquisse");
    ASSERT_GT(es_text_layer_add(model.e(), 0, -1, &txt), 0);
    ASSERT_GT(es_text_layer_add(tested.e(), 0, -1, &txt), 0);

    ASSERT_EQ(es_canvas_resize(model.e(), 240, 160, 4, 0), ES_OK);
    ASSERT_EQ(es_canvas_resize(tested.e(), 240, 160, 4, 0), ES_OK);
    ASSERT_EQ(es_doc_checkpoint(tested.e()), ES_OK);

    ASSERT_EQ(es_undo(model.e()), 1);
    ASSERT_EQ(es_undo(tested.e()), 1);
    ASSERT_EQ(es_redo(model.e()), 1);
    ASSERT_EQ(es_redo(tested.e()), 1);
    tested.restart(false);
    ASSERT_TRUE(sameComposite(model, tested));
}

TEST(BrutalReopenRegressionTest, RedoAfterCheckpointSurvivesBrutalReopen) {
    FxDoc model(kW, kH, kBudget);
    FxDoc tested(kW, kH, kBudget);
    preparePair(model, tested);

    const FxImage base = fxPattern(kW, kH);
    ASSERT_EQ(model.layer(base, kW, kH), tested.layer(base, kW, kH));

    ASSERT_EQ(model.stroke(ES_BRUSH_MARKER, 0xFF102030u, 30, 210, 60, 8.0f, 7u, 100.0), ES_OK);
    ASSERT_EQ(tested.stroke(ES_BRUSH_MARKER, 0xFF102030u, 30, 210, 60, 8.0f, 7u, 100.0), ES_OK);
    const FxImage withStroke = model.compose();

    ASSERT_EQ(es_undo(model.e()), 1);
    ASSERT_EQ(es_undo(tested.e()), 1);
    ASSERT_EQ(es_doc_checkpoint(tested.e()), ES_OK);

    ASSERT_EQ(es_redo(model.e()), 1);
    ASSERT_EQ(es_redo(tested.e()), 1);
    ASSERT_EQ(model.compose(), withStroke);
    ASSERT_TRUE(sameComposite(model, tested));

    tested.restart(false);
    EXPECT_EQ(tested.compose(), withStroke);
    ASSERT_TRUE(sameComposite(model, tested));

    // L'étape rétablie doit rester annulable après réouverture brutale.
    ASSERT_EQ(es_undo(model.e()), 1);
    ASSERT_EQ(es_undo(tested.e()), 1);
    ASSERT_TRUE(sameComposite(model, tested));
}

TEST(BrutalReopenRegressionTest, MultiStepUndoRedoAcrossCheckpointSurvivesBrutalReopen) {
    FxDoc model(kW, kH, kBudget);
    FxDoc tested(kW, kH, kBudget);
    preparePair(model, tested);

    const FxImage base = fxPattern(kW, kH);
    ASSERT_EQ(model.layer(base, kW, kH), tested.layer(base, kW, kH));

    ASSERT_EQ(model.stroke(ES_BRUSH_PEN, 0xFFC02020u, 20, 240, 50, 7.0f, 1u, 100.0), ES_OK);
    ASSERT_EQ(tested.stroke(ES_BRUSH_PEN, 0xFFC02020u, 20, 240, 50, 7.0f, 1u, 100.0), ES_OK);
    ASSERT_EQ(model.stroke(ES_BRUSH_MARKER, 0xFF2020C0u, 20, 240, 120, 10.0f, 2u, 400.0), ES_OK);
    ASSERT_EQ(tested.stroke(ES_BRUSH_MARKER, 0xFF2020C0u, 20, 240, 120, 10.0f, 2u, 400.0), ES_OK);

    ASSERT_EQ(es_undo(model.e()), 1);
    ASSERT_EQ(es_undo(tested.e()), 1);
    ASSERT_EQ(es_undo(model.e()), 1);
    ASSERT_EQ(es_undo(tested.e()), 1);
    ASSERT_EQ(es_doc_checkpoint(tested.e()), ES_OK);

    ASSERT_EQ(es_redo(model.e()), 1);
    ASSERT_EQ(es_redo(tested.e()), 1);
    tested.restart(false);
    ASSERT_TRUE(sameComposite(model, tested));

    ASSERT_EQ(model.stroke(ES_BRUSH_CHARCOAL, 0xFF30A030u, 40, 220, 155, 9.0f, 3u, 800.0), ES_OK);
    ASSERT_EQ(tested.stroke(ES_BRUSH_CHARCOAL, 0xFF30A030u, 40, 220, 155, 9.0f, 3u, 800.0), ES_OK);
    ASSERT_EQ(es_undo(model.e()), 1);
    ASSERT_EQ(es_undo(tested.e()), 1);
    ASSERT_EQ(es_redo(model.e()), 1);
    ASSERT_EQ(es_redo(tested.e()), 1);
    tested.restart(false);
    ASSERT_TRUE(sameComposite(model, tested));
}

TEST(BrutalReopenRegressionTest, DeterministicMiniStressWithoutDropRedo) {
    std::uint64_t rng = 0x5EED1234C0FFEE99ULL;
    auto nextU64 = [&]() {
        rng += 0x9E3779B97F4A7C15ULL;
        std::uint64_t z = rng;
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
        return z ^ (z >> 31);
    };
    auto range = [&](int lo, int hi) { return lo + static_cast<int>(nextU64() % static_cast<std::uint64_t>(hi - lo + 1)); };

    FxDoc model(kW, kH, kBudget);
    FxDoc tested(kW, kH, kBudget);
    preparePair(model, tested);

    const FxImage base = fxPattern(kW, kH);
    ASSERT_EQ(model.layer(base, kW, kH), tested.layer(base, kW, kH));

    double clockMs = 100.0;
    for (int step = 0; step < 150; ++step) {
        const int roll = range(0, 99);
        if (roll < 10) {
            ASSERT_EQ(es_doc_checkpoint(tested.e()), ES_OK) << "checkpoint à step=" << step;
            continue;
        }
        if (roll < 16) {
            // Arrêt brutal : un checkpoint vide redoStack_ au rechargement, on ne compare donc qu'en maintenant
            // la cohérence sur les opérations de tracé/undo/redo hors redos non rejoués.
            const bool hadRedo = (es_history_state(tested.e()) & ES_HISTORY_CAN_REDO) != 0;
            tested.restart(false);
            ASSERT_TRUE(sameComposite(model, tested)) << "arrêt brutal à step=" << step;
            if (hadRedo) {
                // Après arrêt brutal, redoStack_ est vide côté testé : on aligne la suite en purgeant celle du modèle.
                clockMs += 500.0;
                ASSERT_EQ(model.stroke(ES_BRUSH_MARKER, 0xFF808080u, 10, 20, 10, 3.0f, 999u + step, clockMs), ES_OK);
                ASSERT_EQ(tested.stroke(ES_BRUSH_MARKER, 0xFF808080u, 10, 20, 10, 3.0f, 999u + step, clockMs), ES_OK);
                ASSERT_TRUE(sameComposite(model, tested));
            }
            continue;
        }
        if (roll < 38) {
            const int t = es_undo(tested.e());
            if (t == 1) {
                if (es_undo(model.e()) != 1) {
                    ASSERT_EQ(es_redo(tested.e()), 1);
                }
            }
            ASSERT_TRUE(sameComposite(model, tested)) << "undo à step=" << step;
            continue;
        }
        if (roll < 56) {
            if ((es_history_state(tested.e()) & ES_HISTORY_CAN_REDO) != 0) {
                ASSERT_EQ(es_redo(model.e()), 1);
                ASSERT_EQ(es_redo(tested.e()), 1);
                ASSERT_TRUE(sameComposite(model, tested)) << "redo à step=" << step;
            }
            continue;
        }
        clockMs += static_cast<double>(range(150, 4000));
        const float x0 = static_cast<float>(range(10, 240));
        const float x1 = static_cast<float>(range(20, 280));
        const float y = static_cast<float>(range(15, 185));
        const std::uint32_t col = 0xFF000000u | static_cast<std::uint32_t>(nextU64() & 0xFFFFFFu);
        const std::uint64_t seed = nextU64();
        const float wet = (roll < 72) ? 0.5f : 0.0f;
        ASSERT_EQ(wet > 0.0f ? wetStroke(model, col, x0, x1, y, seed, clockMs, wet)
                             : model.stroke(ES_BRUSH_MARKER, col, x0, x1, y, 6.0f, seed, clockMs),
                  ES_OK);
        ASSERT_EQ(wet > 0.0f ? wetStroke(tested, col, x0, x1, y, seed, clockMs, wet)
                             : tested.stroke(ES_BRUSH_MARKER, col, x0, x1, y, 6.0f, seed, clockMs),
                  ES_OK);
        if (step % 15 == 0) {
            ASSERT_TRUE(sameComposite(model, tested)) << "step=" << step;
        }
    }
    ASSERT_TRUE(sameComposite(model, tested));
}

TEST(BrutalReopenRegressionTest, VariantLayerTransferUndoRedoAndBrutalReopen) {
    // Crée un répertoire parent commun contenant la variante source et la feuille cible.
    TempDir root;
    const std::string srcDir = root.file("sheet_source");
    const std::string dstDir = root.file("sheet_target");
    std::filesystem::create_directories(srcDir);
    std::filesystem::create_directories(dstDir);

    auto makeEngine = [](int w, int h) -> std::pair<std::unique_ptr<CpuRenderBackend>, es_engine*> {
        es_config cfg{};
        cfg.budget_bytes = kBudget;
        cfg.canvas_w = static_cast<std::uint32_t>(w);
        cfg.canvas_h = static_cast<std::uint32_t>(h);
        cfg.dp_per_px = 1.5f;
        auto backend = std::make_unique<CpuRenderBackend>();
        es_engine* e = es_engine_create(&cfg, backend.get());
        EXPECT_NE(e, nullptr);
        EXPECT_EQ(es_gl_init(e), ES_OK);
        return {std::move(backend), e};
    };

    // 1. Prépare le feuillet source avec un calque peint et un checkpoint.
    int sourceLayerId = -1;
    FxImage sourcePattern = fxPattern(kW, kH);
    {
        auto [b, e] = makeEngine(kW, kH);
        ASSERT_EQ(es_doc_open(e, srcDir.c_str()), ES_OK);
        ASSERT_EQ(es_set_present_options(e, 0xFFF7F4EEu, 0.0f, 0, ES_GRID_NONE, 64.0f, 0u), ES_OK);
        sourceLayerId = es_import_image(e, sourcePattern.data(), kW, kH, ES_IMPORT_NORMAL);
        ASSERT_GT(sourceLayerId, 0);
        ASSERT_EQ(es_doc_checkpoint(e), ES_OK);
        ASSERT_EQ(es_doc_close(e), ES_OK);
        es_engine_destroy(e);
    }

    // 2. Ouvre le feuillet cible, transfère le calque depuis la variante source, vérifie undo/redo et arrêt brutal.
    FxImage beforeTransfer;
    FxImage afterTransfer;
    {
        auto [b, e] = makeEngine(kW, kH);
        ASSERT_EQ(es_doc_open(e, dstDir.c_str()), ES_OK);
        ASSERT_EQ(es_set_present_options(e, 0xFFF7F4EEu, 0.0f, 0, ES_GRID_NONE, 64.0f, 0u), ES_OK);
        beforeTransfer.resize(static_cast<std::size_t>(kW) * kH * 4u);
        ASSERT_EQ(es_export_band(e, 1.0f, 0, kH, beforeTransfer.data()), ES_OK);

        const int transferredId = es_layer_add_sheet_link(e, "sheet_source", sourceLayerId, 1);
        ASSERT_GT(transferredId, 0);
        ASSERT_EQ(es_layer_detach_linked_raster(e, transferredId), ES_OK);
        ASSERT_EQ(es_layer_set_name(e, transferredId, "Calque transféré"), ES_OK);
        afterTransfer.resize(static_cast<std::size_t>(kW) * kH * 4u);
        ASSERT_EQ(es_export_band(e, 1.0f, 0, kH, afterTransfer.data()), ES_OK);
        EXPECT_NE(afterTransfer, beforeTransfer);

        // Le transfert doit rester immédiatement annulable et rétablissable.
        ASSERT_EQ(es_undo(e), 1);
        FxImage undone(static_cast<std::size_t>(kW) * kH * 4u);
        ASSERT_EQ(es_export_band(e, 1.0f, 0, kH, undone.data()), ES_OK);
        EXPECT_EQ(undone, beforeTransfer);

        ASSERT_EQ(es_redo(e), 1);
        FxImage redone(static_cast<std::size_t>(kW) * kH * 4u);
        ASSERT_EQ(es_export_band(e, 1.0f, 0, kH, redone.data()), ES_OK);
        EXPECT_EQ(redone, afterTransfer);

        // Simule un arrêt brutal (sans es_doc_close).
        es_engine_destroy(e);
    }

    // 3. Supprime la variante source : le calque transféré étant détaché, le feuillet cible reste autonome et identique.
    std::filesystem::remove_all(srcDir);
    {
        auto [b, e] = makeEngine(kW, kH);
        ASSERT_EQ(es_doc_open(e, dstDir.c_str()), ES_OK);
        ASSERT_EQ(es_set_present_options(e, 0xFFF7F4EEu, 0.0f, 0, ES_GRID_NONE, 64.0f, 0u), ES_OK);
        FxImage reopened(static_cast<std::size_t>(kW) * kH * 4u);
        ASSERT_EQ(es_export_band(e, 1.0f, 0, kH, reopened.data()), ES_OK);
        EXPECT_EQ(reopened, afterTransfer);
        ASSERT_EQ(es_doc_close(e), ES_OK);
        es_engine_destroy(e);
    }
}

TEST(BrutalReopenRegressionTest, StructuralRedoAfterCheckpointPreservesUndoHistory) {
    auto runSequence = [](bool checkpointBeforeRedo) -> int {
        FxDoc d(kW, kH, kBudget);
        EXPECT_EQ(d.stroke(ES_BRUSH_PEN, 0xFF141413u, 20.0f, 120.0f, 40.0f, 8.0f, 1u, 100.0, 0.9f, nullptr, 1.0f, nullptr), ES_OK);
        EXPECT_EQ(d.stroke(ES_BRUSH_PEN, 0xFF141413u, 20.0f, 120.0f, 90.0f, 8.0f, 2u, 200.0, 0.9f, nullptr, 1.0f, nullptr), ES_OK);

        const int dupId = es_layer_duplicate(d.e(), 1);
        EXPECT_GT(dupId, 0);
        EXPECT_EQ(es_undo(d.e()), 1);
        if (checkpointBeforeRedo) {
            EXPECT_EQ(es_doc_checkpoint(d.e()), ES_OK);
        }
        EXPECT_EQ(es_redo(d.e()), 1);

        int undoCount = 0;
        while (es_undo(d.e()) == 1) {
            ++undoCount;
        }
        return undoCount;
    };

    const int withoutCheckpoint = runSequence(false);
    const int withCheckpoint = runSequence(true);
    EXPECT_EQ(withoutCheckpoint, 3);
    EXPECT_EQ(withCheckpoint, withoutCheckpoint);
}

} // namespace
} // namespace esquisse::test
