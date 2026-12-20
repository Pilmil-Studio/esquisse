// Gomme de traits sur la toile : repérage d'un trait récent du calque actif (es_history_stroke_at).
// Couvre l'index borné par calque et par tuile : traits superposés (du plus récent au plus ancien), visibilité
// effective (dossier parent compris), verrouillage, imports raster, opérations d'autres calques, gommes locales,
// symétrie et sélection historique.
#include <gtest/gtest.h>

#include <cstdint>
#include <vector>

#include "../doc/test_temp_dir.hpp"
#include "core/Engine.hpp"
#include "esquisse_engine.h"
#include "render_cpu/CpuRenderBackend.hpp"

namespace esquisse {
namespace {

constexpr float kView[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};

es_raw_sample raw(float x, float y, double t) {
    es_raw_sample s{};
    s.sx = x;
    s.sy = y;
    s.t_ms = t;
    s.pressure = 0.8f;
    s.touch_major = -1.0f;
    return s;
}

// Trait en ligne droite de (x0, y0) à (x1, y1), un échantillon tous les 10 px environ.
int line(Engine& e, int brush, float x0, float y0, float x1, float y1, std::uint64_t seed = 7u,
         std::uint32_t color = 0xFF223344u, const es_brush_overrides* overrides = nullptr, float wetPickup = 0.f) {
    const es_raw_sample s0 = raw(x0, y0, 0.0);
    int rc = e.beginStroke(brush, 5.0f, color, 1.0f, seed, kView, &s0, overrides, wetPickup);
    if (rc != ES_OK) return rc;
    std::vector<es_raw_sample> pts;
    const int n = 12;
    for (int k = 1; k <= n; ++k) {
        const float t = static_cast<float>(k) / static_cast<float>(n);
        pts.push_back(raw(x0 + (x1 - x0) * t, y0 + (y1 - y0) * t, k * 10.0));
    }
    rc = e.addStrokeSamples(pts.data(), static_cast<int>(pts.size()));
    if (rc != ES_OK) return rc;
    return e.endStroke();
}

struct Fixture {
    test::TempDir dir;
    CpuRenderBackend backend;
    Engine engine;
    int layerId = 0;

    explicit Fixture(std::uint32_t w = 512, std::uint32_t h = 384)
        : engine(makeConfig(w, h), &backend) {}

    static es_config makeConfig(std::uint32_t w, std::uint32_t h) {
        es_config cfg{};
        cfg.canvas_w = w;
        cfg.canvas_h = h;
        cfg.budget_bytes = 48u * 1024u * 1024u;
        return cfg;
    }

    bool open() {
        if (engine.glInit() != ES_OK || engine.openDocument(dir.path().c_str()) != ES_OK) return false;
        es_layer_info info{};
        if (engine.getLayerInfo(0, &info) != ES_OK) return false;
        layerId = info.id;
        return engine.setActiveLayer(layerId) == ES_OK;
    }
};

TEST(StrokeEraserTest, OverlappingStrokesAreTieBrokenFromNewestToOldest) {
    Fixture f;
    ASSERT_TRUE(f.open());
    Engine& e = f.engine;
    ASSERT_EQ(line(e, ES_BRUSH_PEN, 40.f, 100.f, 200.f, 100.f, 1u), ES_OK);
    const int first = e.historyCount();
    ASSERT_EQ(line(e, ES_BRUSH_PEN, 120.f, 40.f, 120.f, 200.f, 2u), ES_OK);
    const int second = e.historyCount();
    ASSERT_GT(second, first);

    EXPECT_EQ(e.historyStrokeAt(120.f, 100.f, 3.f), second);   // croisement : le plus récent gagne
    EXPECT_EQ(e.historyStrokeAt(60.f, 100.f, 3.f), first);
    EXPECT_EQ(e.historyStrokeAt(120.f, 60.f, 3.f), second);
    EXPECT_EQ(e.historyStrokeAt(180.f, 100.f, 3.f), first);
    EXPECT_EQ(e.historyStrokeAt(400.f, 300.f, 3.f), 0);
    ASSERT_EQ(e.closeDocument(), ES_OK);
}

TEST(StrokeEraserTest, FindsStrokesInEveryTileOfALargeCanvas) {
    Fixture f(1024, 1024);
    ASSERT_TRUE(f.open());
    Engine& e = f.engine;
    std::vector<int> steps;
    const float xs[3] = {100.f, 400.f, 900.f};
    const float ys[3] = {100.f, 600.f, 950.f};
    for (int i = 0; i < 3; ++i) {
        ASSERT_EQ(line(e, ES_BRUSH_PEN, xs[i], ys[i], xs[i] + 80.f, ys[i], static_cast<std::uint64_t>(i + 1)), ES_OK);
        steps.push_back(e.historyCount());
    }
    for (int i = 0; i < 3; ++i) {
        EXPECT_EQ(e.historyStrokeAt(xs[i] + 40.f, ys[i], 3.f), steps[static_cast<std::size_t>(i)]) << i;
    }
    EXPECT_EQ(e.historyStrokeAt(600.f, 300.f, 3.f), 0);
    // Un trait ajouté ensuite est vu par l'index (invalidé par le journal).
    ASSERT_EQ(line(e, ES_BRUSH_PEN, 600.f, 300.f, 680.f, 300.f, 9u), ES_OK);
    EXPECT_EQ(e.historyStrokeAt(640.f, 300.f, 3.f), e.historyCount());
    ASSERT_EQ(e.closeDocument(), ES_OK);
}

TEST(StrokeEraserTest, HiddenLayerOrHiddenParentFolderIsNotErasable) {
    Fixture f;
    ASSERT_TRUE(f.open());
    Engine& e = f.engine;
    ASSERT_EQ(line(e, ES_BRUSH_PEN, 40.f, 100.f, 200.f, 100.f), ES_OK);
    const int step = e.historyCount();
    EXPECT_EQ(e.historyStrokeAt(100.f, 100.f, 3.f), step);

    // Dossier parent masqué : la visibilité du calque lui-même reste vraie.
    const std::int32_t hidden[1] = {f.layerId};
    ASSERT_EQ(e.setGroupHiddenLayers(hidden, 1), ES_OK);
    EXPECT_EQ(e.historyStrokeAt(100.f, 100.f, 3.f), 0);
    ASSERT_EQ(e.setGroupHiddenLayers(nullptr, 0), ES_OK);
    EXPECT_EQ(e.historyStrokeAt(100.f, 100.f, 3.f), step);

    // Calque masqué, puis opacité nulle.
    ASSERT_EQ(e.setLayerProps(f.layerId, 1.f, ES_BLEND_NORMAL, false, false, false), ES_OK);
    EXPECT_EQ(e.historyStrokeAt(100.f, 100.f, 3.f), 0);
    ASSERT_EQ(e.setLayerProps(f.layerId, 0.f, ES_BLEND_NORMAL, true, false, false), ES_OK);
    EXPECT_EQ(e.historyStrokeAt(100.f, 100.f, 3.f), 0);
    ASSERT_EQ(e.setLayerProps(f.layerId, 1.f, ES_BLEND_NORMAL, true, false, false), ES_OK);
    // Changer des propriétés ne modifie aucun pixel : le trait redevient repérable.
    EXPECT_EQ(e.historyStrokeAt(100.f, 100.f, 3.f), step);
    ASSERT_EQ(e.closeDocument(), ES_OK);
}

TEST(StrokeEraserTest, AlphaLockedOrClippedLayerIsNotErasable) {
    Fixture f;
    ASSERT_TRUE(f.open());
    Engine& e = f.engine;
    ASSERT_EQ(line(e, ES_BRUSH_PEN, 40.f, 100.f, 200.f, 100.f), ES_OK);
    const int step = e.historyCount();
    ASSERT_EQ(e.setLayerProps(f.layerId, 1.f, ES_BLEND_NORMAL, true, true, false), ES_OK);
    EXPECT_EQ(e.historyStrokeAt(100.f, 100.f, 3.f), 0);
    ASSERT_EQ(e.setLayerProps(f.layerId, 1.f, ES_BLEND_NORMAL, true, false, false), ES_OK);
    EXPECT_EQ(e.historyStrokeAt(100.f, 100.f, 3.f), step);
    ASSERT_EQ(e.closeDocument(), ES_OK);
}

TEST(StrokeEraserTest, OperationsOnOtherLayersDoNotBlockTheSearch) {
    Fixture f;
    ASSERT_TRUE(f.open());
    Engine& e = f.engine;
    ASSERT_EQ(line(e, ES_BRUSH_PEN, 40.f, 100.f, 200.f, 100.f), ES_OK);
    const int step = e.historyCount();

    const int other = e.addLayer(e.layerCount());
    ASSERT_GT(other, 0);
    ASSERT_EQ(e.setActiveLayer(other), ES_OK);
    ASSERT_GE(e.fill(300.f, 300.f, 0xFF00AA00u, 0.f, 0, false), 0);   // remplissage d'un autre calque
    ASSERT_EQ(line(e, ES_BRUSH_PEN, 300.f, 60.f, 380.f, 60.f, 5u), ES_OK);
    const int otherStep = e.historyCount();
    EXPECT_EQ(e.historyStrokeAt(340.f, 60.f, 3.f), otherStep);
    // Le trait du premier calque n'est pas sur le calque actif ; le remplissage de celui-ci borne la recherche.
    EXPECT_EQ(e.historyStrokeAt(100.f, 100.f, 3.f), ES_ERR_UNSUPPORTED);

    ASSERT_EQ(e.setActiveLayer(f.layerId), ES_OK);
    EXPECT_EQ(e.historyStrokeAt(100.f, 100.f, 3.f), step);
    EXPECT_EQ(e.historyStrokeAt(340.f, 60.f, 3.f), 0);
    ASSERT_EQ(e.closeDocument(), ES_OK);
}

TEST(StrokeEraserTest, FillOnTheActiveLayerBlocksOlderStrokesButNotNewerOnes) {
    Fixture f;
    ASSERT_TRUE(f.open());
    Engine& e = f.engine;
    ASSERT_EQ(line(e, ES_BRUSH_PEN, 40.f, 100.f, 200.f, 100.f, 1u), ES_OK);
    ASSERT_GE(e.fill(400.f, 300.f, 0xFFFFAA00u, 0.f, 0, false), 0);
    ASSERT_EQ(line(e, ES_BRUSH_PEN, 40.f, 200.f, 200.f, 200.f, 2u), ES_OK);
    const int newer = e.historyCount();

    EXPECT_EQ(e.historyStrokeAt(100.f, 200.f, 3.f), newer);
    // Le trait antérieur au remplissage a pu être recouvert : on l'explique au lieu de dire « rien ».
    EXPECT_EQ(e.historyStrokeAt(100.f, 100.f, 3.f), ES_ERR_UNSUPPORTED);
    ASSERT_EQ(e.closeDocument(), ES_OK);
}

TEST(StrokeEraserTest, RasterImportIsNeverACandidateAndOnlyBlocksItsOwnLayer) {
    Fixture f;
    ASSERT_TRUE(f.open());
    Engine& e = f.engine;
    ASSERT_EQ(line(e, ES_BRUSH_PEN, 40.f, 100.f, 200.f, 100.f), ES_OK);
    const int step = e.historyCount();

    std::vector<std::uint8_t> img(64u * 64u * 4u, 0xFFu);
    const int imported = e.importImage(img.data(), 64, 64, ES_IMPORT_NORMAL);
    ASSERT_GT(imported, 0);
    ASSERT_EQ(e.setActiveLayer(imported), ES_OK);
    // Le calque importé ne contient aucun trait : le contenu raster n'est pas un trait que l'on sait retirer.
    EXPECT_EQ(e.historyStrokeAt(32.f, 32.f, 3.f), ES_ERR_UNSUPPORTED);

    ASSERT_EQ(e.setActiveLayer(f.layerId), ES_OK);
    EXPECT_EQ(e.historyStrokeAt(100.f, 100.f, 3.f), step);
    ASSERT_EQ(e.closeDocument(), ES_OK);
}

TEST(StrokeEraserTest, LocalEraserBlocksOnlyUnderItsFootprint) {
    Fixture f;
    ASSERT_TRUE(f.open());
    Engine& e = f.engine;
    ASSERT_EQ(line(e, ES_BRUSH_PEN, 40.f, 100.f, 200.f, 100.f, 1u), ES_OK);
    const int step = e.historyCount();
    // Gomme loin du trait : le trait reste repérable.
    ASSERT_EQ(line(e, ES_BRUSH_ERASER, 450.f, 40.f, 450.f, 200.f, 2u), ES_OK);
    EXPECT_EQ(e.historyStrokeAt(100.f, 100.f, 3.f), step);
    // Gomme sur le trait : son effet sur les pixels n'est pas connu.
    ASSERT_EQ(line(e, ES_BRUSH_ERASER, 150.f, 60.f, 150.f, 140.f, 3u), ES_OK);
    EXPECT_EQ(e.historyStrokeAt(100.f, 100.f, 3.f), ES_ERR_UNSUPPORTED);
    EXPECT_EQ(e.historyStrokeAt(150.f, 100.f, 3.f), ES_ERR_UNSUPPORTED);
    ASSERT_EQ(e.closeDocument(), ES_OK);
}

TEST(StrokeEraserTest, SymmetricStrokeIsFoundOnItsMirroredCopy) {
    Fixture f;
    ASSERT_TRUE(f.open());
    Engine& e = f.engine;
    ASSERT_EQ(e.setSymmetry(ES_SYM_VERTICAL, 256.f, 0.f, 0), ES_OK);
    ASSERT_EQ(line(e, ES_BRUSH_PEN, 60.f, 100.f, 120.f, 100.f), ES_OK);
    const int step = e.historyCount();
    ASSERT_EQ(e.setSymmetry(ES_SYM_NONE, 0.f, 0.f, 0), ES_OK);

    EXPECT_EQ(e.historyStrokeAt(90.f, 100.f, 3.f), step);
    EXPECT_EQ(e.historyStrokeAt(422.f, 100.f, 3.f), step);   // 512 - 90 : copie miroir
    EXPECT_EQ(e.historyStrokeAt(256.f, 100.f, 3.f), 0);
    EXPECT_EQ(e.historyStrokeAt(90.f, 250.f, 3.f), 0);
    ASSERT_EQ(e.closeDocument(), ES_OK);
}

TEST(StrokeEraserTest, StrokeDrawnInASelectionIsOnlyFoundInsideThatSelection) {
    Fixture f;
    ASSERT_TRUE(f.open());
    Engine& e = f.engine;
    const float rect[8] = {0.f, 0.f, 200.f, 0.f, 200.f, 384.f, 0.f, 384.f};
    ASSERT_EQ(e.selectionLasso(rect, 4, 0), ES_OK);
    ASSERT_EQ(line(e, ES_BRUSH_PEN, 100.f, 100.f, 300.f, 100.f), ES_OK);
    const int step = e.historyCount();
    ASSERT_EQ(e.selectionClear(), ES_OK);

    EXPECT_EQ(e.historyStrokeAt(150.f, 100.f, 3.f), step);
    // Les tampons passent ici, mais la sélection n'a rien déposé : pas de trait visible à retirer.
    EXPECT_EQ(e.historyStrokeAt(280.f, 100.f, 3.f), 0);
    ASSERT_EQ(e.closeDocument(), ES_OK);
}

TEST(StrokeEraserTest, SearchWindowIsBoundedAndNewStrokesAreIndexedAfterAJournalChange) {
    Fixture f;
    ASSERT_TRUE(f.open());
    Engine& e = f.engine;
    const int base = e.historyCount();   // étapes déjà écrites (calque actif posé à l'ouverture)
    for (int i = 0; i < 70; ++i) {
        const float y = 10.f + static_cast<float>(i % 35) * 10.f;
        const float x = (i < 35) ? 20.f : 300.f;
        ASSERT_EQ(line(e, ES_BRUSH_PEN, x, y, x + 60.f, y, static_cast<std::uint64_t>(i + 1)), ES_OK);
    }
    const int total = e.historyCount();
    ASSERT_EQ(total, base + 70);
    // Le dernier trait (i = 69) : x = 300, y = 10 + 34 * 10 = 350.
    EXPECT_EQ(e.historyStrokeAt(330.f, 350.f, 2.f), total);
    // Le premier trait (i = 0) est hors de la fenêtre des 64 dernières étapes.
    EXPECT_EQ(e.historyStrokeAt(50.f, 10.f, 2.f), 0);
    // Un trait dans la fenêtre reste repérable (i = 40 : x = 300, y = 60).
    EXPECT_EQ(e.historyStrokeAt(330.f, 60.f, 2.f), base + 41);
    ASSERT_EQ(e.closeDocument(), ES_OK);
}

TEST(StrokeEraserTest, LiquifyBlocksUnderItsFootprintAndLeavesOtherLayersUnaffected) {
    Fixture f;
    ASSERT_TRUE(f.open());
    Engine& e = f.engine;

    const int other = e.addLayer(e.layerCount());
    ASSERT_GT(other, 0);
    ASSERT_EQ(e.setActiveLayer(other), ES_OK);
    ASSERT_EQ(line(e, ES_BRUSH_PEN, 300.f, 60.f, 380.f, 60.f, 1u), ES_OK);
    const int otherStep = e.historyCount();

    ASSERT_EQ(e.setActiveLayer(f.layerId), ES_OK);
    ASSERT_EQ(line(e, ES_BRUSH_PEN, 40.f, 100.f, 200.f, 100.f, 2u), ES_OK);
    ASSERT_EQ(line(e, ES_BRUSH_PEN, 40.f, 320.f, 200.f, 320.f, 3u), ES_OK);
    const int farStep = e.historyCount();

    // Fluidité sur une petite zone autour de (150, 100) : bloque localement, pas ailleurs ni sur l'autre calque.
    const float lqPts[4] = {150.f, 80.f, 150.f, 120.f};
    ASSERT_EQ(e.liquifyStroke(0, 20.f, 0.5f, lqPts, 2), ES_OK);

    EXPECT_EQ(e.historyStrokeAt(150.f, 100.f, 3.f), ES_ERR_UNSUPPORTED);
    EXPECT_EQ(e.historyStrokeAt(100.f, 320.f, 3.f), farStep);

    // Un trait dessiné après la déformation sur le même calque reste repérable.
    ASSERT_EQ(line(e, ES_BRUSH_PEN, 100.f, 100.f, 220.f, 100.f, 4u), ES_OK);
    const int afterStep = e.historyCount();
    EXPECT_EQ(e.historyStrokeAt(150.f, 100.f, 3.f), afterStep);

    // L'autre calque n'est pas affecté par la fluidité du premier.
    ASSERT_EQ(e.setActiveLayer(other), ES_OK);
    EXPECT_EQ(e.historyStrokeAt(340.f, 60.f, 3.f), otherStep);
    ASSERT_EQ(e.closeDocument(), ES_OK);
}

TEST(StrokeEraserTest, TransformMeshBlocksOnlyItsTargetLayer) {
    Fixture f;
    ASSERT_TRUE(f.open());
    Engine& e = f.engine;

    const int other = e.addLayer(e.layerCount());
    ASSERT_GT(other, 0);
    ASSERT_EQ(e.setActiveLayer(other), ES_OK);
    ASSERT_EQ(line(e, ES_BRUSH_PEN, 300.f, 60.f, 380.f, 60.f, 1u), ES_OK);
    const int otherStep = e.historyCount();

    ASSERT_EQ(e.setActiveLayer(f.layerId), ES_OK);
    ASSERT_EQ(line(e, ES_BRUSH_PEN, 40.f, 100.f, 200.f, 100.f, 2u), ES_OK);

    // Maillage 3x3 sur la toile avec déformation du nœud central.
    ASSERT_EQ(e.transformBegin(), ES_OK);
    const float mesh[18] = {
        0.f,   0.f,   256.f, 0.f,   512.f, 0.f,
        0.f,   192.f, 270.f, 205.f, 512.f, 192.f,
        0.f,   384.f, 256.f, 384.f, 512.f, 384.f,
    };
    ASSERT_EQ(e.transformUpdateMesh(mesh), ES_OK);
    ASSERT_EQ(e.transformCommit(), ES_OK);

    EXPECT_EQ(e.historyStrokeAt(100.f, 100.f, 3.f), ES_ERR_UNSUPPORTED);

    ASSERT_EQ(line(e, ES_BRUSH_PEN, 40.f, 220.f, 200.f, 220.f, 3u), ES_OK);
    const int afterStep = e.historyCount();
    EXPECT_EQ(e.historyStrokeAt(100.f, 220.f, 3.f), afterStep);

    ASSERT_EQ(e.setActiveLayer(other), ES_OK);
    EXPECT_EQ(e.historyStrokeAt(340.f, 60.f, 3.f), otherStep);
    ASSERT_EQ(e.closeDocument(), ES_OK);
}

TEST(StrokeEraserTest, WetMixStrokesBlockOnlyUnderTheirFootprintAndPreserveSelectiveUndo) {
    Fixture f;
    ASSERT_TRUE(f.open());
    Engine& e = f.engine;

    ASSERT_EQ(line(e, ES_BRUSH_PEN, 40.f, 100.f, 200.f, 100.f, 1u), ES_OK);
    const int pen1 = e.historyCount();
    ASSERT_EQ(line(e, ES_BRUSH_PEN, 40.f, 200.f, 200.f, 200.f, 2u), ES_OK);
    ASSERT_EQ(line(e, ES_BRUSH_PEN, 40.f, 300.f, 200.f, 300.f, 3u), ES_OK);

    es_brush_overrides wetOv{-1.f, -1.f, -1.f, -1, -1, -1.f, -1.f, -1.f, -1, 0.5f};

    // Traits humides hors emprise : pen1 reste repérable.
    ASSERT_EQ(line(e, ES_BRUSH_SMUDGE, 420.f, 240.f, 470.f, 240.f, 4u), ES_OK);
    ASSERT_EQ(line(e, ES_BRUSH_WATERCOLOR, 420.f, 290.f, 470.f, 290.f, 5u), ES_OK);
    ASSERT_EQ(line(e, ES_BRUSH_PEN, 420.f, 340.f, 470.f, 340.f, 6u, 0xFF223344u, &wetOv, 0.6f), ES_OK);
    EXPECT_EQ(e.historyStrokeAt(100.f, 100.f, 3.f), pen1);

    // Traits humides superposés : bloquent sous leur emprise.
    ASSERT_EQ(line(e, ES_BRUSH_SMUDGE, 150.f, 80.f, 150.f, 120.f, 7u), ES_OK);
    EXPECT_EQ(e.historyStrokeAt(150.f, 100.f, 3.f), ES_ERR_UNSUPPORTED);

    ASSERT_EQ(line(e, ES_BRUSH_WATERCOLOR, 80.f, 180.f, 80.f, 220.f, 8u), ES_OK);
    EXPECT_EQ(e.historyStrokeAt(80.f, 200.f, 3.f), ES_ERR_UNSUPPORTED);

    ASSERT_EQ(line(e, ES_BRUSH_PEN, 80.f, 280.f, 80.f, 320.f, 9u, 0xFF223344u, &wetOv, 0.6f), ES_OK);
    EXPECT_EQ(e.historyStrokeAt(80.f, 300.f, 3.f), ES_ERR_UNSUPPORTED);

    // Un trait sec dessiné après un trait humide reste repérable.
    ASSERT_EQ(line(e, ES_BRUSH_PEN, 40.f, 300.f, 140.f, 300.f, 10u), ES_OK);
    const int penAfterWet = e.historyCount();
    EXPECT_EQ(e.historyStrokeAt(80.f, 300.f, 3.f), penAfterWet);

    // Retrait sélectif d'un trait antérieur à des traits humides non chevauchants.
    ASSERT_EQ(line(e, ES_BRUSH_PEN, 300.f, 60.f, 380.f, 60.f, 11u), ES_OK);
    const int target = e.historyCount();
    ASSERT_EQ(line(e, ES_BRUSH_WATERCOLOR, 300.f, 160.f, 380.f, 160.f, 12u), ES_OK);
    EXPECT_EQ(e.historyStrokeAt(340.f, 60.f, 3.f), target);
    EXPECT_EQ(e.historyCanSelectiveUndo(target), 1);
    EXPECT_EQ(e.historySelectiveUndo(target), ES_OK);
    ASSERT_EQ(e.closeDocument(), ES_OK);
}

}  // namespace
}  // namespace esquisse
