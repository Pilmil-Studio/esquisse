// Gomme de traits sur la toile : repérage d'un trait récent du calque actif (es_history_stroke_at).
// Couvre l'index borné par calque et par tuile : traits superposés (du plus récent au plus ancien), visibilité
// effective (dossier parent compris), verrouillage, imports raster, opérations d'autres calques, gommes locales,
// symétrie et sélection historique.
#include <gtest/gtest.h>

#include <algorithm>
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
         std::uint32_t color = 0xFF223344u, const es_brush_overrides* overrides = nullptr, float wetPickup = 0.f,
         float opacity = 1.0f) {
    const es_raw_sample s0 = raw(x0, y0, 0.0);
    int rc = e.beginStroke(brush, 5.0f, color, opacity, seed, kView, &s0, overrides, wetPickup);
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
    EXPECT_EQ(e.historyStrokeAt(256.f, 192.f, 3.f), ES_ERR_UNSUPPORTED);
    EXPECT_EQ(e.historyStrokeAt(32.f, 32.f, 3.f), 0);   // image centrée : ici le calque est vide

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

TEST(StrokeEraserTest, SearchWindowReaches512StepsAndIsStillBounded) {
    Fixture f;
    ASSERT_TRUE(f.open());
    Engine& e = f.engine;
    const int base = e.historyCount();   // étapes déjà écrites (calque actif posé à l'ouverture)
    ASSERT_EQ(line(e, ES_BRUSH_PEN, 400.f, 20.f, 460.f, 20.f, 1u), ES_OK);   // sortira de la fenêtre
    ASSERT_EQ(line(e, ES_BRUSH_PEN, 400.f, 60.f, 460.f, 60.f, 2u), ES_OK);   // reste dedans
    for (int i = 0; i < 511; ++i) {
        const float y = 100.f + static_cast<float>(i % 20) * 10.f;
        ASSERT_EQ(line(e, ES_BRUSH_PEN, 20.f, y, 80.f, y, static_cast<std::uint64_t>(i + 3)), ES_OK);
    }
    ASSERT_EQ(e.historyCount(), base + 513);
    EXPECT_EQ(e.historyStrokeAt(430.f, 60.f, 2.f), base + 2);
    EXPECT_EQ(e.historyStrokeAt(430.f, 20.f, 2.f), 0);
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

std::vector<std::uint8_t> composed(Engine& e) {
    std::vector<std::uint8_t> rgba(512u * 512u * 4u);
    int w = 0, h = 0;
    EXPECT_EQ(e.renderThumbnail(512, rgba.data(), &w, &h), ES_OK);
    rgba.resize(static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 4u);
    return rgba;
}

TEST(StrokeEraserTest, ZeroOpacityAncestorGroupIsNotErasable) {
    Fixture f;
    ASSERT_TRUE(f.open());
    Engine& e = f.engine;
    ASSERT_EQ(line(e, ES_BRUSH_PEN, 40.f, 100.f, 200.f, 100.f), ES_OK);
    const int step = e.historyCount();
    const int outer = e.groupAdd(0, 0);
    ASSERT_GT(outer, 0);
    const int inner = e.groupAdd(outer, 0);
    ASSERT_GT(inner, 0);
    ASSERT_EQ(e.reparentLayer(f.layerId, inner, 0), ES_OK);
    ASSERT_EQ(e.setActiveLayer(f.layerId), ES_OK);
    EXPECT_EQ(e.historyStrokeAt(100.f, 100.f, 3.f), step);

    ASSERT_EQ(e.setLayerProps(outer, 0.f, ES_BLEND_NORMAL, true, false, false), ES_OK);
    EXPECT_EQ(e.historyStrokeAt(100.f, 100.f, 3.f), 0);
    ASSERT_EQ(e.setLayerProps(outer, 0.4f, ES_BLEND_NORMAL, true, false, false), ES_OK);
    EXPECT_EQ(e.historyStrokeAt(100.f, 100.f, 3.f), step);
    ASSERT_EQ(e.closeDocument(), ES_OK);
}

TEST(StrokeEraserTest, PixelHiddenByALayerOrGroupMaskIsNotErasable) {
    for (const bool onGroup : {false, true}) {
        Fixture f;
        ASSERT_TRUE(f.open());
        Engine& e = f.engine;
        int carrier = f.layerId;
        if (onGroup) {
            carrier = e.groupAdd(0, 0);
            ASSERT_GT(carrier, 0);
            ASSERT_EQ(e.reparentLayer(f.layerId, carrier, 0), ES_OK);
            ASSERT_EQ(e.setActiveLayer(f.layerId), ES_OK);
        }
        ASSERT_EQ(line(e, ES_BRUSH_PEN, 40.f, 100.f, 280.f, 100.f), ES_OK);
        const int step = e.historyCount();
        // Masque révélant la moitié gauche seulement.
        const float rect[8] = {0.f, 0.f, 150.f, 0.f, 150.f, 384.f, 0.f, 384.f};
        ASSERT_EQ(e.selectionLasso(rect, 4, 0), ES_OK);
        ASSERT_EQ(e.maskAdd(carrier, ES_MASK_FROM_SELECTION), ES_OK);
        ASSERT_EQ(e.selectionClear(), ES_OK);
        ASSERT_EQ(e.setActiveLayer(f.layerId), ES_OK);

        EXPECT_EQ(e.historyStrokeAt(100.f, 100.f, 3.f), step) << onGroup;
        EXPECT_EQ(e.historyStrokeAt(220.f, 100.f, 3.f), 0) << onGroup;
        EXPECT_EQ(e.historyStrokeAt(270.f, 100.f, 3.f), 0) << onGroup;   // seconde tuile
        ASSERT_EQ(e.maskSetEnabled(carrier, false), ES_OK);
        EXPECT_EQ(e.historyStrokeAt(220.f, 100.f, 3.f), step) << onGroup;   // le pixel se voit de nouveau
        ASSERT_EQ(e.closeDocument(), ES_OK);
    }
}

TEST(StrokeEraserTest, SelectiveUndoOnlyBlocksTheTilesItPatchedOnItsLayer) {
    Fixture f(1024, 512);
    ASSERT_TRUE(f.open());
    Engine& e = f.engine;
    const int other = e.addLayer(e.layerCount());
    ASSERT_GT(other, 0);
    ASSERT_EQ(e.setActiveLayer(other), ES_OK);
    ASSERT_EQ(line(e, ES_BRUSH_PEN, 40.f, 100.f, 200.f, 100.f, 1u), ES_OK);
    const int otherStep = e.historyCount();

    ASSERT_EQ(e.setActiveLayer(f.layerId), ES_OK);
    ASSERT_EQ(line(e, ES_BRUSH_PEN, 40.f, 60.f, 200.f, 60.f, 2u), ES_OK);
    const int near = e.historyCount();
    ASSERT_EQ(line(e, ES_BRUSH_PEN, 600.f, 60.f, 700.f, 60.f, 3u), ES_OK);
    const int far = e.historyCount();
    ASSERT_EQ(line(e, ES_BRUSH_PEN, 600.f, 400.f, 700.f, 400.f, 4u), ES_OK);
    const int kept = e.historyCount();

    ASSERT_EQ(e.historyStrokeAt(100.f, 60.f, 3.f), near);
    ASSERT_EQ(e.historySelectiveUndo(near), ES_OK);
    EXPECT_EQ(e.historyStrokeAt(100.f, 200.f, 3.f), 0);    // tuile corrigée, mais rien n'est jamais passé ici
    // Second retrait sur le même calque, dans une autre tuile.
    ASSERT_EQ(e.historyStrokeAt(650.f, 60.f, 3.f), far);
    ASSERT_EQ(e.historySelectiveUndo(far), ES_OK);
    EXPECT_EQ(e.historyStrokeAt(650.f, 400.f, 3.f), kept);
    // L'autre calque n'a rien perdu, dans les tuiles mêmes que le premier retrait a corrigées.
    ASSERT_EQ(e.setActiveLayer(other), ES_OK);
    EXPECT_EQ(e.historyStrokeAt(100.f, 100.f, 3.f), otherStep);
    ASSERT_EQ(e.closeDocument(), ES_OK);
}

TEST(StrokeEraserTest, SequentialSelectiveUndosDoNotBringRemovedStrokesBack) {
    // Trois traits croisés dans la même tuile, retirés dans les deux ordres : seul le dernier doit rester.
    const auto run = [](const std::vector<int>& strokes, const std::vector<int>& removals) {
        Fixture f;
        EXPECT_TRUE(f.open());
        Engine& e = f.engine;
        const int base = e.historyCount();
        for (const int s : strokes) {
            const float y = 60.f + 30.f * static_cast<float>(s);
            EXPECT_EQ(line(e, ES_BRUSH_PEN, 40.f, y, 200.f, 150.f - y * 0.5f, static_cast<std::uint64_t>(s + 1)), ES_OK);
        }
        for (const int r : removals) {
            EXPECT_EQ(e.historyCanSelectiveUndo(base + r), 1);
            EXPECT_EQ(e.historySelectiveUndo(base + r), ES_OK);
            EXPECT_EQ(e.historyCanSelectiveUndo(base + r), 0);   // déjà retiré
        }
        const auto image = composed(e);
        EXPECT_EQ(e.closeDocument(), ES_OK);
        return image;
    };
    const auto expected = run({2}, {});
    EXPECT_EQ(run({0, 1, 2}, {1, 2}), expected);
    EXPECT_EQ(run({0, 1, 2}, {2, 1}), expected);
    EXPECT_NE(run({0, 1, 2}, {2}), expected);
}

TEST(StrokeEraserTest, UndoneSelectiveUndoCanBeRedoneOnAnotherStroke) {
    Fixture f;
    ASSERT_TRUE(f.open());
    Engine& e = f.engine;
    const int base = e.historyCount();
    ASSERT_EQ(line(e, ES_BRUSH_PEN, 40.f, 60.f, 200.f, 60.f, 1u), ES_OK);
    const auto onlyFirst = composed(e);
    ASSERT_EQ(line(e, ES_BRUSH_PEN, 40.f, 120.f, 200.f, 120.f, 2u), ES_OK);
    ASSERT_EQ(e.historySelectiveUndo(base + 1), ES_OK);
    ASSERT_EQ(e.undo(), 1);
    ASSERT_EQ(e.historySelectiveUndo(base + 2), ES_OK);
    EXPECT_EQ(composed(e), onlyFirst);

    // Annuler puis tracer : l'histoire ne dit plus quelle étape l'annulation a dépilée, on refuse plutôt que deviner.
    ASSERT_EQ(line(e, ES_BRUSH_PEN, 40.f, 180.f, 200.f, 180.f, 3u), ES_OK);
    ASSERT_EQ(e.undo(), 1);
    EXPECT_EQ(e.historyCanSelectiveUndo(base + 1), 0);
    EXPECT_EQ(e.historySelectiveUndo(base + 1), ES_ERR_STATE);
    EXPECT_EQ(composed(e), onlyFirst);
    ASSERT_EQ(e.closeDocument(), ES_OK);
}

TEST(StrokeEraserTest, UndoingACanvasOperationDoesNotCountAsUndoingTheSelectiveUndo) {
    Fixture f;
    ASSERT_TRUE(f.open());
    Engine& e = f.engine;
    const int base = e.historyCount();
    ASSERT_EQ(line(e, ES_BRUSH_PEN, 40.f, 60.f, 200.f, 60.f, 1u), ES_OK);
    ASSERT_EQ(line(e, ES_BRUSH_PEN, 40.f, 120.f, 200.f, 120.f, 2u), ES_OK);
    ASSERT_EQ(e.historySelectiveUndo(base + 1), ES_OK);
    const auto image = composed(e);
    ASSERT_EQ(e.canvasTransform(0), ES_OK);
    ASSERT_EQ(e.undo(), 1);                                    // annule le miroir, pas le retrait
    ASSERT_EQ(composed(e), image);
    EXPECT_EQ(e.historyCanSelectiveUndo(base + 1), 0);         // toujours retiré
    EXPECT_EQ(e.historySelectiveUndo(base + 2), ES_ERR_STATE); // refusé plutôt que de faire réapparaître le premier
    EXPECT_EQ(composed(e), image);
    ASSERT_EQ(e.closeDocument(), ES_OK);
}

TEST(StrokeEraserTest, EmptyAreaReturnsZeroDespiteABarrierElsewhere) {
    Fixture f;
    ASSERT_TRUE(f.open());
    Engine& e = f.engine;
    ASSERT_EQ(line(e, ES_BRUSH_PEN, 40.f, 100.f, 120.f, 100.f, 1u), ES_OK);
    // Remplissage borné à une petite sélection : barrière du calque, mais le reste de la toile est vide.
    const float rect[8] = {400.f, 300.f, 440.f, 300.f, 440.f, 340.f, 400.f, 340.f};
    ASSERT_EQ(e.selectionLasso(rect, 4, 0), ES_OK);
    ASSERT_GE(e.fill(420.f, 320.f, 0xFF00AA00u, 0.f, 0, false), 0);
    ASSERT_EQ(e.selectionClear(), ES_OK);

    EXPECT_EQ(e.historyStrokeAt(200.f, 230.f, 3.f), 0);                    // même tuile que le trait
    EXPECT_EQ(e.historyStrokeAt(480.f, 40.f, 3.f), 0);
    EXPECT_EQ(e.historyStrokeAt(420.f, 320.f, 3.f), ES_ERR_UNSUPPORTED);   // sur le remplissage
    EXPECT_EQ(e.historyStrokeAt(80.f, 100.f, 3.f), ES_ERR_UNSUPPORTED);    // trait antérieur

    // Gomme passée sur une zone vierge : rien à expliquer non plus.
    ASSERT_EQ(line(e, ES_BRUSH_ERASER, 300.f, 40.f, 300.f, 100.f, 2u), ES_OK);
    EXPECT_EQ(e.historyStrokeAt(300.f, 70.f, 3.f), 0);
    ASSERT_EQ(e.closeDocument(), ES_OK);
}

TEST(StrokeEraserTest, CloneSourceIsNoBarrierAndCloneStrokesBlockLocally) {
    Fixture f;
    ASSERT_TRUE(f.open());
    Engine& e = f.engine;
    ASSERT_EQ(line(e, ES_BRUSH_PEN, 40.f, 100.f, 200.f, 100.f, 1u), ES_OK);
    const int pen = e.historyCount();
    ASSERT_EQ(e.setCloneSource(60.f, 100.f, f.layerId, true), ES_OK);
    EXPECT_EQ(e.historyStrokeAt(100.f, 100.f, 3.f), pen);

    ASSERT_EQ(line(e, ES_BRUSH_CLONE, 380.f, 300.f, 460.f, 300.f, 2u), ES_OK);
    EXPECT_EQ(e.historyStrokeAt(420.f, 300.f, 3.f), ES_ERR_UNSUPPORTED);
    EXPECT_EQ(e.historyStrokeAt(100.f, 100.f, 3.f), pen);
    // Toute brosse copie tant que la source est active.
    ASSERT_EQ(line(e, ES_BRUSH_PEN, 380.f, 300.f, 460.f, 300.f, 3u), ES_OK);
    EXPECT_EQ(e.historyStrokeAt(420.f, 300.f, 3.f), ES_ERR_UNSUPPORTED);
    ASSERT_EQ(e.clearCloneSource(), ES_OK);
    ASSERT_EQ(line(e, ES_BRUSH_PEN, 380.f, 40.f, 460.f, 40.f, 4u), ES_OK);
    EXPECT_EQ(e.historyStrokeAt(420.f, 40.f, 3.f), e.historyCount());
    ASSERT_EQ(e.closeDocument(), ES_OK);
}

TEST(StrokeEraserTest, TileableStrokeIsFoundOnTheOppositeEdge) {
    Fixture f;
    ASSERT_TRUE(f.open());
    Engine& e = f.engine;
    ASSERT_EQ(line(e, ES_BRUSH_PEN, 460.f, 200.f, 552.f, 200.f, 1u), ES_OK);
    EXPECT_EQ(e.historyStrokeAt(20.f, 200.f, 3.f), 0);     // sans raccord, rien de l'autre côté
    ASSERT_EQ(e.setTileablePreview(true), ES_OK);
    ASSERT_EQ(line(e, ES_BRUSH_PEN, 460.f, 100.f, 552.f, 100.f, 2u), ES_OK);
    const int step = e.historyCount();
    ASSERT_EQ(e.setTileablePreview(false), ES_OK);

    EXPECT_EQ(e.historyStrokeAt(490.f, 100.f, 3.f), step);
    EXPECT_EQ(e.historyStrokeAt(20.f, 100.f, 3.f), step);
    EXPECT_EQ(e.historyStrokeAt(200.f, 100.f, 3.f), 0);
    ASSERT_EQ(e.closeDocument(), ES_OK);
}

TEST(StrokeEraserTest, StrokeWithoutPixelsUnderTheTapIsNotSelected) {
    Fixture f;
    ASSERT_TRUE(f.open());
    Engine& e = f.engine;
    // Pointe image dont seul le tiers haut est opaque : le bas du trait est dans l'emprise des tampons, sans rien déposer.
    std::vector<std::uint8_t> tip(32u * 32u, 0u);
    std::fill_n(tip.begin(), 11u * 32u, std::uint8_t{255});
    ASSERT_EQ(e.registerBrushTip(3, tip.data(), 32, 32), ES_OK);
    es_brush_dynamics dyn{};
    dyn.struct_size = sizeof(dyn);
    dyn.spacing_ratio = dyn.angle_jitter = dyn.dwell_boost = -1.f;
    dyn.grain_anchor = dyn.dual_tip_shape = -1;
    dyn.dual_tip_scale = dyn.pressure_gamma = 1.f;
    dyn.bitmap_tip_id = 3;
    const es_raw_sample s0 = raw(100.f, 200.f, 0.0);
    ASSERT_EQ(e.beginStroke(ES_BRUSH_MARKER, 24.0f, 0xFF223344u, 1.0f, 7u, kView, &s0, nullptr, 0.f, &dyn), ES_OK);
    std::vector<es_raw_sample> pts;
    for (int k = 1; k <= 12; ++k) pts.push_back(raw(100.f + 15.f * static_cast<float>(k), 200.f, k * 10.0));
    ASSERT_EQ(e.addStrokeSamples(pts.data(), static_cast<int>(pts.size())), ES_OK);
    ASSERT_EQ(e.endStroke(), ES_OK);
    const int step = e.historyCount();

    EXPECT_EQ(e.historyStrokeAt(190.f, 188.f, 1.f), step);
    EXPECT_EQ(e.historyStrokeAt(190.f, 212.f, 1.f), 0);
    ASSERT_EQ(e.closeDocument(), ES_OK);
}

TEST(StrokeEraserTest, CanvasFlipHidesOlderStrokeGeometry) {
    Fixture f;
    ASSERT_TRUE(f.open());
    Engine& e = f.engine;
    ASSERT_EQ(line(e, ES_BRUSH_PEN, 40.f, 100.f, 120.f, 100.f, 1u), ES_OK);
    ASSERT_EQ(line(e, ES_BRUSH_PEN, 392.f, 100.f, 472.f, 100.f, 2u), ES_OK);
    ASSERT_EQ(e.canvasTransform(0), ES_OK);
    // Miroir horizontal : les deux traits ont échangé leur place : désigner l'un par l'ancienne géométrie retirerait l'autre.
    EXPECT_EQ(e.historyStrokeAt(80.f, 100.f, 3.f), ES_ERR_UNSUPPORTED);
    ASSERT_EQ(line(e, ES_BRUSH_PEN, 200.f, 300.f, 280.f, 300.f, 3u), ES_OK);
    EXPECT_EQ(e.historyStrokeAt(240.f, 300.f, 3.f), e.historyCount());
    EXPECT_EQ(e.historyStrokeAt(80.f, 100.f, 3.f), ES_ERR_UNSUPPORTED);
    ASSERT_EQ(e.closeDocument(), ES_OK);
}

// --- Atténuation, aperçu, calques écrêtés ou à alpha verrouillé ---------------------------------

TEST(StrokeEraserTest, AttenuationMatchesTheStrokeDrawnAtReducedOpacity) {
    Fixture f;
    ASSERT_TRUE(f.open());
    Engine& e = f.engine;
    ASSERT_EQ(line(e, ES_BRUSH_PEN, 40.f, 100.f, 200.f, 100.f, 1u), ES_OK);
    const int target = e.historyCount();
    ASSERT_EQ(line(e, ES_BRUSH_PEN, 120.f, 40.f, 120.f, 200.f, 2u, 0xFF993311u), ES_OK);
    ASSERT_EQ(e.historySelectiveUndo(target, 0.5f), ES_OK);

    Fixture ref;
    ASSERT_TRUE(ref.open());
    ASSERT_EQ(line(ref.engine, ES_BRUSH_PEN, 40.f, 100.f, 200.f, 100.f, 1u, 0xFF223344u, nullptr, 0.f, 0.5f), ES_OK);
    ASSERT_EQ(line(ref.engine, ES_BRUSH_PEN, 120.f, 40.f, 120.f, 200.f, 2u, 0xFF993311u), ES_OK);
    EXPECT_EQ(composed(e), composed(ref.engine));
    // Le trait atténué reste visible, donc repérable.
    EXPECT_EQ(e.historyStrokeAt(60.f, 100.f, 3.f), target);
    ASSERT_EQ(e.closeDocument(), ES_OK);
}

TEST(StrokeEraserTest, AttenuationSurvivesALaterRemovalAndReopening) {
    Fixture f;
    ASSERT_TRUE(f.open());
    Engine& e = f.engine;
    ASSERT_EQ(line(e, ES_BRUSH_PEN, 40.f, 100.f, 200.f, 100.f, 1u), ES_OK);
    const int first = e.historyCount();
    ASSERT_EQ(line(e, ES_BRUSH_PEN, 40.f, 200.f, 200.f, 200.f, 2u), ES_OK);
    const int second = e.historyCount();
    ASSERT_EQ(e.historySelectiveUndo(first, 0.5f), ES_OK);
    ASSERT_EQ(e.historySelectiveUndo(first, 0.5f), ES_OK);   // deux fois de moitié : un quart
    ASSERT_EQ(e.historySelectiveUndo(second), ES_OK);

    Fixture ref;
    ASSERT_TRUE(ref.open());
    ASSERT_EQ(line(ref.engine, ES_BRUSH_PEN, 40.f, 100.f, 200.f, 100.f, 1u, 0xFF223344u, nullptr, 0.f, 0.25f), ES_OK);
    EXPECT_EQ(composed(e), composed(ref.engine));
    ASSERT_EQ(e.closeDocument(), ES_OK);
    ASSERT_EQ(e.openDocument(f.dir.path().c_str()), ES_OK);
    EXPECT_EQ(composed(e), composed(ref.engine));

    // Retirer ensuite le trait atténué ne le fait pas revenir.
    ASSERT_EQ(e.historySelectiveUndo(first), ES_OK);
    Fixture blank;
    ASSERT_TRUE(blank.open());
    EXPECT_EQ(composed(e), composed(blank.engine));
    ASSERT_EQ(e.closeDocument(), ES_OK);
}

TEST(StrokeEraserTest, PreviewShowsTheResultWithoutWritingItAndTheChangeCanBeUndone) {
    Fixture f;
    ASSERT_TRUE(f.open());
    Engine& e = f.engine;
    ASSERT_EQ(line(e, ES_BRUSH_PEN, 40.f, 100.f, 200.f, 100.f, 1u), ES_OK);
    const int target = e.historyCount();
    ASSERT_EQ(line(e, ES_BRUSH_PEN, 120.f, 40.f, 120.f, 200.f, 2u), ES_OK);
    const auto before = composed(e);
    const int steps = e.historyCount();

    std::vector<std::uint8_t> preview(512u * 512u * 4u);
    int w = 0, h = 0;
    ASSERT_EQ(e.historySelectivePreview(target, 0.f, 512, preview.data(), &w, &h), ES_OK);
    preview.resize(static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 4u);
    EXPECT_NE(preview, before);
    EXPECT_EQ(composed(e), before);
    EXPECT_EQ(e.historyCount(), steps);

    ASSERT_EQ(e.historySelectiveUndo(target), ES_OK);
    EXPECT_EQ(composed(e), preview);
    ASSERT_EQ(e.undo(), 1);
    EXPECT_EQ(composed(e), before);
    ASSERT_EQ(e.closeDocument(), ES_OK);
}

TEST(StrokeEraserTest, RemovalWithSymmetryAndSelectionMatchesADrawingWithoutTheStroke) {
    const float rect[8] = {0.f, 0.f, 300.f, 0.f, 300.f, 384.f, 0.f, 384.f};
    const auto draw = [&](Engine& e, bool withTarget, int* target) {
        if (withTarget) {
            ASSERT_EQ(e.setSymmetry(ES_SYM_VERTICAL, 256.f, 0.f, 0), ES_OK);
            ASSERT_EQ(e.selectionLasso(rect, 4, 0), ES_OK);
            ASSERT_EQ(line(e, ES_BRUSH_PEN, 60.f, 100.f, 120.f, 100.f, 1u), ES_OK);
            *target = e.historyCount();
            ASSERT_EQ(e.selectionClear(), ES_OK);
            ASSERT_EQ(e.setSymmetry(ES_SYM_NONE, 0.f, 0.f, 0), ES_OK);
        }
        ASSERT_EQ(line(e, ES_BRUSH_PEN, 90.f, 60.f, 90.f, 200.f, 2u), ES_OK);
    };
    Fixture f;
    ASSERT_TRUE(f.open());
    int target = 0;
    draw(f.engine, true, &target);
    ASSERT_EQ(f.engine.historySelectiveUndo(target), ES_OK);
    Fixture ref;
    ASSERT_TRUE(ref.open());
    draw(ref.engine, false, nullptr);
    EXPECT_EQ(composed(f.engine), composed(ref.engine));
}

TEST(StrokeEraserTest, ClippedLayerStrokeIsErasableOnlyWhereItsBaseShowsIt) {
    Fixture f;
    ASSERT_TRUE(f.open());
    Engine& e = f.engine;
    ASSERT_EQ(line(e, ES_BRUSH_PEN, 40.f, 100.f, 150.f, 100.f, 1u), ES_OK);   // base
    const int clipped = e.addLayer(e.layerCount());
    ASSERT_GT(clipped, 0);
    ASSERT_EQ(e.setLayerProps(clipped, 1.f, ES_BLEND_NORMAL, true, false, true), ES_OK);
    ASSERT_EQ(e.setActiveLayer(clipped), ES_OK);
    ASSERT_EQ(line(e, ES_BRUSH_PEN, 40.f, 100.f, 300.f, 100.f, 2u, 0xFF993311u), ES_OK);
    const int step = e.historyCount();
    EXPECT_EQ(e.historyStrokeAt(100.f, 100.f, 3.f), step);
    EXPECT_EQ(e.historyStrokeAt(250.f, 100.f, 3.f), 0);   // hors de la base : rien n'est affiché
    ASSERT_EQ(e.setLayerProps(f.layerId, 1.f, ES_BLEND_NORMAL, false, false, false), ES_OK);
    EXPECT_EQ(e.historyStrokeAt(100.f, 100.f, 3.f), 0);   // base masquée
    ASSERT_EQ(e.closeDocument(), ES_OK);
}

TEST(StrokeEraserTest, AlphaLockedLayerAllowsOnlyChangesThatKeepTransparency) {
    Fixture f;
    ASSERT_TRUE(f.open());
    Engine& e = f.engine;
    ASSERT_EQ(line(e, ES_BRUSH_PEN, 40.f, 100.f, 200.f, 100.f, 1u), ES_OK);
    const int shape = e.historyCount();
    ASSERT_EQ(e.setLayerProps(f.layerId, 1.f, ES_BLEND_NORMAL, true, true, false), ES_OK);
    const auto locked = composed(e);
    ASSERT_EQ(line(e, ES_BRUSH_PEN, 120.f, 60.f, 120.f, 140.f, 2u, 0xFF993311u), ES_OK);
    const int colour = e.historyCount();

    // Le trait posé avant le verrou a créé la transparence actuelle : le retirer la changerait.
    std::vector<std::uint8_t> preview(512u * 512u * 4u);
    int w = 0, h = 0;
    EXPECT_EQ(e.historySelectivePreview(shape, 0.f, 512, preview.data(), &w, &h), ES_ERR_UNSUPPORTED);
    EXPECT_EQ(e.historySelectiveUndo(shape), ES_ERR_UNSUPPORTED);

    EXPECT_EQ(e.historyStrokeAt(120.f, 100.f, 3.f), colour);
    ASSERT_EQ(e.historySelectiveUndo(colour), ES_OK);
    EXPECT_EQ(composed(e), locked);
    ASSERT_EQ(e.closeDocument(), ES_OK);
}

TEST(StrokeEraserTest, RemovalIsRefusedWhenALaterUndoCouldPopAnotherStroke) {
    Fixture f;
    ASSERT_TRUE(f.open());
    Engine& e = f.engine;
    ASSERT_EQ(line(e, ES_BRUSH_PEN, 40.f, 100.f, 200.f, 100.f, 1u), ES_OK);
    ASSERT_EQ(line(e, ES_BRUSH_PEN, 40.f, 200.f, 200.f, 200.f, 2u), ES_OK);
    const int second = e.historyCount();
    ASSERT_EQ(e.undo(), 1);
    const auto before = composed(e);
    // Sans le trait visé, « annuler » dépilerait le premier trait.
    EXPECT_EQ(e.historyCanSelectiveUndo(second), 0);
    EXPECT_EQ(e.historySelectiveUndo(second), ES_ERR_STATE);
    EXPECT_EQ(composed(e), before);
    ASSERT_EQ(e.closeDocument(), ES_OK);
}

TEST(StrokeEraserTest, RemovalStaysAllowedWhenLaterUndosTargetNewerStrokes) {
    Fixture f;
    ASSERT_TRUE(f.open());
    Engine& e = f.engine;
    ASSERT_EQ(line(e, ES_BRUSH_PEN, 40.f, 100.f, 200.f, 100.f, 1u), ES_OK);
    const int first = e.historyCount();
    ASSERT_EQ(line(e, ES_BRUSH_PEN, 40.f, 200.f, 200.f, 200.f, 2u), ES_OK);
    ASSERT_EQ(e.undo(), 1);
    ASSERT_EQ(e.redo(), 1);
    ASSERT_EQ(e.undo(), 1);
    ASSERT_EQ(e.historySelectiveUndo(first), ES_OK);
    Fixture blank;
    ASSERT_TRUE(blank.open());
    EXPECT_EQ(composed(e), composed(blank.engine));
    ASSERT_EQ(e.closeDocument(), ES_OK);
}

TEST(StrokeEraserTest, AStepReportsTheLayerItWouldChangeEvenWhenAnotherIsActive) {
    Fixture f;
    ASSERT_TRUE(f.open());
    Engine& e = f.engine;
    ASSERT_EQ(line(e, ES_BRUSH_PEN, 40.f, 100.f, 200.f, 100.f), ES_OK);
    const int step = e.historyCount();
    const int other = e.addLayer(e.layerCount());
    ASSERT_GT(other, 0);
    ASSERT_EQ(e.setActiveLayer(other), ES_OK);
    EXPECT_EQ(e.historyStepLayer(step), f.layerId);
    EXPECT_EQ(e.historyStepLayer(e.historyCount()), 0);   // ajout de calque : rien à retirer
    ASSERT_EQ(e.closeDocument(), ES_OK);
}

TEST(StrokeEraserTest, PreviewKeepsTheCopiesClonedOnOtherLayers) {
    Fixture f;
    ASSERT_TRUE(f.open());
    Engine& e = f.engine;
    ASSERT_EQ(line(e, ES_BRUSH_PEN, 40.f, 100.f, 200.f, 100.f, 1u), ES_OK);
    const int target = e.historyCount();
    const int copy = e.addLayer(e.layerCount());
    ASSERT_GT(copy, 0);
    ASSERT_EQ(e.setActiveLayer(copy), ES_OK);
    ASSERT_EQ(e.setCloneSource(40.f, 100.f, f.layerId, true), ES_OK);
    ASSERT_EQ(line(e, ES_BRUSH_CLONE, 40.f, 250.f, 200.f, 250.f, 2u), ES_OK);
    ASSERT_EQ(e.setActiveLayer(f.layerId), ES_OK);

    std::vector<std::uint8_t> preview(512u * 512u * 4u);
    int w = 0, h = 0;
    ASSERT_EQ(e.historySelectivePreview(target, 0.f, 512, preview.data(), &w, &h), ES_OK);
    preview.resize(static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 4u);
    ASSERT_EQ(e.historySelectiveUndo(target), ES_OK);
    EXPECT_EQ(preview, composed(e));
    Fixture blank;
    ASSERT_TRUE(blank.open());
    EXPECT_NE(composed(e), composed(blank.engine));   // la copie est restée
    ASSERT_EQ(e.closeDocument(), ES_OK);
}

}  // namespace
}  // namespace esquisse
