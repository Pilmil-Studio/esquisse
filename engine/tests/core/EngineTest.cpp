#include <gtest/gtest.h>

#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <random>
#include <string>
#include <vector>

#include "core/Engine.hpp"
#include "core/RecordCodec.hpp"
#include "doc/checkpointer.hpp"
#include "doc/journal.hpp"
#include "../doc/test_temp_dir.hpp"
#include "esquisse_engine.h"
#include "tiles/TileConstants.hpp"

#include "FakeBackend.hpp"

#include <sys/stat.h>

namespace esquisse {
namespace {

constexpr float kIdentityView[9] = {
    1.0f, 0.0f, 0.0f,
    0.0f, 1.0f, 0.0f,
    0.0f, 0.0f, 1.0f
};

std::uint64_t fnv1a(const std::vector<std::uint8_t>& data) noexcept {
    std::uint64_t h = 14695981039346656037ULL;
    for (std::uint8_t b : data) {
        h ^= b;
        h *= 1099511628211ULL;
    }
    return h;
}

es_config makeConfig(std::uint32_t w = 512, std::uint32_t h = 512,
                     std::uint32_t budget = 32u * 1024u * 1024u) {
    es_config cfg{};
    cfg.budget_bytes = budget;
    cfg.canvas_w = w;
    cfg.canvas_h = h;
    cfg.dp_per_px = 1.5f;
    return cfg;
}

es_raw_sample makeRaw(float x, float y, double tMs, float pressure = 0.7f) {
    es_raw_sample s{};
    s.sx = x;
    s.sy = y;
    s.t_ms = tMs;
    s.pressure = pressure;
    s.touch_major = -1.0f;
    s.tilt = 0.0f;
    s.orientation = 0.0f;
    return s;
}

void drawSimpleStroke(es_engine* e, int brush, float x0, float y0, float x1, float y1,
                      std::uint32_t color, float radius = 10.0f, float opacity = 1.0f,
                      std::uint64_t seed = 42u, double tBase = 0.0) {
    const es_raw_sample s0 = makeRaw(x0, y0, tBase, 0.7f);
    ASSERT_EQ(es_stroke_begin(e, brush, radius, color, opacity, seed, kIdentityView, &s0), ES_OK);

    std::vector<es_raw_sample> pts;
    const int steps = 8;
    for (int i = 1; i <= steps; ++i) {
        const float u = static_cast<float>(i) / static_cast<float>(steps);
        pts.push_back(makeRaw(x0 + (x1 - x0) * u, y0 + (y1 - y0) * u, tBase + i * 12.0, 0.7f));
    }
    ASSERT_EQ(es_stroke_add(e, pts.data(), static_cast<int>(pts.size())), ES_OK);
    ASSERT_EQ(es_stroke_end(e), ES_OK);
}

std::vector<std::uint64_t> hashAllCanvasTilesViaBackend(
    es_engine* e, test::FakeBackend& backend, const std::vector<int>& layerIds,
    std::uint32_t w, std::uint32_t h) {
    const int txCount = static_cast<int>((w + kTileWidth - 1u) / kTileWidth);
    const int tyCount = static_cast<int>((h + kTileHeight - 1u) / kTileHeight);
    std::vector<std::uint64_t> hashes;
    for (int lid : layerIds) {
        EXPECT_EQ(es_layer_set_active(e, lid), ES_OK);
        for (int ty = 0; ty < tyCount; ++ty) {
            for (int tx = 0; tx < txCount; ++tx) {
                hashes.push_back(fnv1a(backend.readActiveTile(tx, ty)));
            }
        }
    }
    return hashes;
}

TEST(RecordCodecTest, RoundTripsAllPayloadTypes) {
    StrokeBeginPayload sb;
    sb.layerId = 7;
    sb.preset = ES_BRUSH_BRUSH;
    sb.color = 0xFF112233u;
    sb.opacity = 0.65f;
    sb.seed = 0x123456789ABCDEF0ULL;
    sb.params = presetParams(BrushPreset::Brush);
    sb.params.baseRadius = 14.5f;
    sb.params.scatter = 0.25f;
    sb.params.angleJitter = 0.5f;

    const auto sbBytes = encodeStrokeBegin(sb);
    ASSERT_EQ(sbBytes[0], kRecordPayloadVersion);
    StrokeBeginPayload sbOut{};
    ASSERT_TRUE(decodeStrokeBegin(sbBytes, sbOut));
    EXPECT_EQ(sbOut.layerId, sb.layerId);
    EXPECT_EQ(sbOut.preset, sb.preset);
    EXPECT_EQ(sbOut.color, sb.color);
    EXPECT_FLOAT_EQ(sbOut.opacity, sb.opacity);
    EXPECT_EQ(sbOut.seed, sb.seed);
    EXPECT_FLOAT_EQ(sbOut.params.baseRadius, sb.params.baseRadius);
    EXPECT_FLOAT_EQ(sbOut.params.hardness, sb.params.hardness);
    EXPECT_EQ(sbOut.params.erase, sb.params.erase);

    const std::vector<StrokeSample> samples = {
        {10.5f, 20.5f, 0.0f, 0.4f, 0.1f, 0.2f},
        {30.5f, 40.5f, 16.0f, 0.8f, 0.3f, 0.4f},
    };
    const auto ssBytes = encodeStrokeSamples(samples);
    ASSERT_EQ(ssBytes[0], kRecordPayloadVersion);
    std::vector<StrokeSample> ssOut;
    ASSERT_TRUE(decodeStrokeSamples(ssBytes, ssOut));
    ASSERT_EQ(ssOut.size(), samples.size());
    EXPECT_FLOAT_EQ(ssOut[1].x, samples[1].x);
    EXPECT_FLOAT_EQ(ssOut[1].pressure, samples[1].pressure);

    const auto emptyBytes = encodeEmptyRecordPayload();
    ASSERT_EQ(emptyBytes.size(), 1u);
    EXPECT_TRUE(decodeEmptyRecordPayload(emptyBytes));

    LayerOpPayload lo;
    lo.op = LayerOpKind::SetProps;
    lo.layerId = 3;
    lo.opacity = 0.75f;
    lo.blendMode = ES_BLEND_MULTIPLY;
    lo.visible = false;
    lo.alphaLock = true;
    lo.clip = true;
    const auto loBytes = encodeLayerOp(lo);
    ASSERT_EQ(loBytes[0], kRecordPayloadVersion);
    LayerOpPayload loOut{};
    ASSERT_TRUE(decodeLayerOp(loBytes, loOut));
    EXPECT_EQ(loOut.op, LayerOpKind::SetProps);
    EXPECT_EQ(loOut.layerId, 3u);
    EXPECT_FLOAT_EQ(loOut.opacity, 0.75f);
    EXPECT_EQ(loOut.blendMode, ES_BLEND_MULTIPLY);
    EXPECT_FALSE(loOut.visible);
    EXPECT_TRUE(loOut.alphaLock);
    EXPECT_TRUE(loOut.clip);
}

TEST(EngineTest, StrokeTilesInStoreMatchFakeBackendPixels) {
    test::TempDir dir;
    test::FakeBackend backend(0);
    const es_config cfg = makeConfig(512, 512);
    es_engine* e = es_engine_create(&cfg, &backend);
    ASSERT_NE(e, nullptr);
    ASSERT_EQ(es_gl_init(e), ES_OK);
    ASSERT_EQ(es_doc_open(e, dir.path().c_str()), ES_OK);

    // Trait traversant plusieurs tuiles (0,0) -> (1,1).
    drawSimpleStroke(e, ES_BRUSH_PEN, 220.0f, 220.0f, 300.0f, 300.0f, 0xFFCC3311u, 12.0f, 0.85f);
    // Déclenche le relevé des relectures et l'affichage.
    es_render_full(e, kIdentityView);

    es_mem_stats stats{};
    es_mem_stats_get(e, &stats);
    EXPECT_EQ(stats.readback_pending, 0u);

    // Sauvegarde via checkpoint et compare les tuiles rechargées aux pixels du FakeBackend.
    ASSERT_EQ(es_doc_checkpoint(e), ES_OK);
    ASSERT_EQ(es_doc_close(e), ES_OK);

    test::FakeBackend backend2(0);
    es_engine* e2 = es_engine_create(&cfg, &backend2);
    ASSERT_NE(e2, nullptr);
    ASSERT_EQ(es_gl_init(e2), ES_OK);
    ASSERT_EQ(es_doc_open(e2, dir.path().c_str()), ES_OK);

    bool anyNonZero = false;
    for (int ty = 0; ty < 2; ++ty) {
        for (int tx = 0; tx < 2; ++tx) {
            const auto p1 = backend.readActiveTile(tx, ty);
            const auto p2 = backend2.readActiveTile(tx, ty);
            EXPECT_EQ(fnv1a(p1), fnv1a(p2)) << "tx=" << tx << " ty=" << ty;
            for (std::uint8_t b : p1) {
                if (b != 0u) {
                    anyNonZero = true;
                    break;
                }
            }
        }
    }
    EXPECT_TRUE(anyNonZero);

    es_doc_close(e2);
    es_engine_destroy(e2);
    es_engine_destroy(e);
}

// Une diagonale sur une toile de 8×8 tuiles : seules les tuiles réellement touchées sont relues
// (environ 2 par pas de diagonale), pas les 64 du rectangle englobant.
TEST(EngineTest, DiagonalStrokeReadsBackOnlyTouchedTiles) {
    test::TempDir dir;
    test::FakeBackend backend(0);
    const es_config cfg = makeConfig(2048, 2048);
    es_engine* e = es_engine_create(&cfg, &backend);
    ASSERT_NE(e, nullptr);
    ASSERT_EQ(es_gl_init(e), ES_OK);
    ASSERT_EQ(es_doc_open(e, dir.path().c_str()), ES_OK);
    const int before = backend.requestReadbackCalls();
    drawSimpleStroke(e, ES_BRUSH_PEN, 20.0f, 20.0f, 2020.0f, 2020.0f, 0xFF000000u, 6.0f, 1.0f);
    const int readbacks = backend.requestReadbackCalls() - before;
    EXPECT_GE(readbacks, 8);
    EXPECT_LE(readbacks, 24);
    es_doc_close(e);
    es_engine_destroy(e);
}

TEST(EngineTest, UndoRedoWithChainedStrokesAndReadbackLatency) {
    test::TempDir dir;
    test::FakeBackend backend(3); // latence de relecture = 3
    const es_config cfg = makeConfig(512, 512);
    es_engine* e = es_engine_create(&cfg, &backend);
    ASSERT_NE(e, nullptr);
    ASSERT_EQ(es_gl_init(e), ES_OK);
    ASSERT_EQ(es_doc_open(e, dir.path().c_str()), ES_OK);

    auto snapshotActive = [&]() {
        std::vector<std::uint64_t> h;
        for (int ty = 0; ty < 2; ++ty) {
            for (int tx = 0; tx < 2; ++tx) {
                h.push_back(fnv1a(backend.readActiveTile(tx, ty)));
            }
        }
        return h;
    };

    const auto state0 = snapshotActive();

    // Trait 1 sur la zone (40,40) -> (180,180).
    drawSimpleStroke(e, ES_BRUSH_PEN, 40.0f, 40.0f, 180.0f, 180.0f, 0xFF1155AAu, 14.0f, 0.9f, 1u, 0.0);
    const auto state1 = snapshotActive();
    EXPECT_NE(state1, state0);

    // Les relectures du trait 1 ne sont pas encore arrivées !
    es_mem_stats statsMid{};
    es_mem_stats_get(e, &statsMid);
    EXPECT_GT(statsMid.readback_pending, 0u);

    // Enchaîne immédiatement le trait 2 sur la MÊME tuile avant que le trait 1 ne soit relu.
    drawSimpleStroke(e, ES_BRUSH_BRUSH, 60.0f, 160.0f, 190.0f, 50.0f, 0xFFDD4422u, 16.0f, 0.8f, 2u, 200.0);
    const auto state2 = snapshotActive();
    EXPECT_NE(state2, state1);

    // Annule le trait 2 -> doit retrouver exactement l'état d'après le trait 1.
    EXPECT_EQ(es_undo(e), 1);
    EXPECT_EQ(snapshotActive(), state1);

    // Annule le trait 1 -> doit retrouver exactement l'état initial vide.
    EXPECT_EQ(es_undo(e), 1);
    EXPECT_EQ(snapshotActive(), state0);

    // Pile d'annulation vide.
    EXPECT_EQ(es_undo(e), 0);

    // Rétablit le trait 1 puis le trait 2.
    EXPECT_EQ(es_redo(e), 1);
    EXPECT_EQ(snapshotActive(), state1);
    EXPECT_EQ(es_redo(e), 1);
    EXPECT_EQ(snapshotActive(), state2);
    EXPECT_EQ(es_redo(e), 0);

    ASSERT_EQ(es_doc_close(e), ES_OK);
    es_engine_destroy(e);
}

TEST(EngineTest, StrokeCancelCreatesNoHistoryAndChangesNoTiles) {
    test::TempDir dir;
    test::FakeBackend backend(0);
    const es_config cfg = makeConfig(512, 512);
    es_engine* e = es_engine_create(&cfg, &backend);
    ASSERT_NE(e, nullptr);
    ASSERT_EQ(es_gl_init(e), ES_OK);
    ASSERT_EQ(es_doc_open(e, dir.path().c_str()), ES_OK);

    drawSimpleStroke(e, ES_BRUSH_PEN, 50.0f, 50.0f, 150.0f, 150.0f, 0xFF22AA44u, 10.0f, 1.0f, 10u, 0.0);
    es_render_full(e, kIdentityView);

    const std::uint64_t beforeHash = fnv1a(backend.readActiveTile(0, 0));

    // Démarre un deuxième trait provisoire puis l'annule.
    const es_raw_sample first = makeRaw(60.0f, 120.0f, 500.0, 0.8f);
    ASSERT_EQ(es_stroke_begin(e, ES_BRUSH_PEN, 15.0f, 0xFFFF0000u, 1.0f, 99u, kIdentityView, &first), ES_OK);
    const es_raw_sample mid[2] = {makeRaw(90.0f, 120.0f, 520.0, 0.8f), makeRaw(130.0f, 120.0, 540.0, 0.8f)};
    ASSERT_EQ(es_stroke_add(e, mid, 2), ES_OK);
    ASSERT_EQ(es_stroke_cancel(e), ES_OK);

    EXPECT_TRUE(backend.wetIsAllZero());
    EXPECT_EQ(fnv1a(backend.readActiveTile(0, 0)), beforeHash);

    // Un seul es_undo doit annuler le premier trait (aucune entrée pour le trait annulé).
    EXPECT_EQ(es_undo(e), 1);
    EXPECT_EQ(es_undo(e), 0);

    ASSERT_EQ(es_doc_close(e), ES_OK);
    es_engine_destroy(e);
}

TEST(EngineTest, BrutalShutdownRecoveryMatchesReferenceAcross20Seeds) {
    const es_config cfg = makeConfig(512, 512);

    struct Cmd {
        enum Kind { Stroke, CancelStroke, Undo, Redo, AddLayer, SwitchLayer } kind = Stroke;
        int brush = ES_BRUSH_PEN;
        float x0 = 0.0f, y0 = 0.0f, x1 = 0.0f, y1 = 0.0f;
        std::uint32_t color = 0xFF000000u;
        float radius = 8.0f;
        float opacity = 1.0f;
        std::uint64_t seed = 1u;
        int targetLayerIdx = 0;
    };

    for (std::uint64_t testSeed = 1; testSeed <= 20; ++testSeed) {
        std::mt19937_64 rng(testSeed * 9973ULL);
        std::uniform_int_distribution<int> opDist(0, 99);
        std::uniform_real_distribution<float> coordDist(20.0f, 490.0f);
        std::uniform_int_distribution<int> brushDist(0, 3);
        std::uniform_int_distribution<int> crashDist(30, 195);

        const int crashAt = crashDist(rng);
        const bool crashMidStroke = (testSeed % 3 == 0);

        std::vector<Cmd> cmds;
        cmds.reserve(200);
        int simLayerCount = 1;
        for (int i = 0; i < 200; ++i) {
            Cmd c;
            const int roll = opDist(rng);
            if (roll < 70) {
                c.kind = Cmd::Stroke;
            } else if (roll < 80) {
                c.kind = Cmd::Undo;
            } else if (roll < 85) {
                c.kind = Cmd::Redo;
            } else if (roll < 90 && simLayerCount < 4) {
                c.kind = Cmd::AddLayer;
                ++simLayerCount;
            } else if (roll < 96) {
                c.kind = Cmd::SwitchLayer;
                c.targetLayerIdx = static_cast<int>(rng() % static_cast<std::uint64_t>(simLayerCount));
            } else {
                c.kind = Cmd::CancelStroke;
            }
            c.brush = brushDist(rng);
            c.x0 = coordDist(rng);
            c.y0 = coordDist(rng);
            c.x1 = coordDist(rng);
            c.y1 = coordDist(rng);
            c.color = 0xFF000000u | static_cast<std::uint32_t>(rng() & 0xFFFFFFu);
            c.radius = 5.0f + static_cast<float>(rng() % 12u);
            c.opacity = 0.4f + 0.6f * static_cast<float>(rng() % 10u) / 9.0f;
            c.seed = rng();
            cmds.push_back(c);
        }

        test::TempDir crashDir;
        test::TempDir refDir;

        auto execCmd = [](es_engine* eng, const Cmd& c, std::vector<int>& layerIds, double tBase) {
            switch (c.kind) {
            case Cmd::Stroke:
                drawSimpleStroke(eng, c.brush, c.x0, c.y0, c.x1, c.y1,
                                 c.color, c.radius, c.opacity, c.seed, tBase);
                break;
            case Cmd::CancelStroke: {
                const es_raw_sample s0 = makeRaw(c.x0, c.y0, tBase, 0.6f);
                ASSERT_EQ(es_stroke_begin(eng, c.brush, c.radius, c.color, c.opacity, c.seed,
                                          kIdentityView, &s0), ES_OK);
                const es_raw_sample s1 = makeRaw(c.x1, c.y1, tBase + 15.0, 0.6f);
                ASSERT_EQ(es_stroke_add(eng, &s1, 1), ES_OK);
                ASSERT_EQ(es_stroke_cancel(eng), ES_OK);
                break;
            }
            case Cmd::Undo:
                ASSERT_GE(es_undo(eng), 0);
                break;
            case Cmd::Redo:
                ASSERT_GE(es_redo(eng), 0);
                break;
            case Cmd::AddLayer: {
                const int newId = es_layer_add(eng, static_cast<int>(layerIds.size()));
                ASSERT_GT(newId, 0);
                layerIds.push_back(newId);
                ASSERT_EQ(es_layer_set_active(eng, newId), ES_OK);
                break;
            }
            case Cmd::SwitchLayer: {
                const int idx = c.targetLayerIdx % static_cast<int>(layerIds.size());
                ASSERT_EQ(es_layer_set_active(eng, layerIds[static_cast<std::size_t>(idx)]), ES_OK);
                break;
            }
            }
        };

        std::vector<int> crashLayerIds = {1};
        {
            test::FakeBackend b1(2);
            es_engine* e1 = es_engine_create(&cfg, &b1);
            ASSERT_NE(e1, nullptr);
            ASSERT_EQ(es_gl_init(e1), ES_OK);
            ASSERT_EQ(es_doc_open(e1, crashDir.path().c_str()), ES_OK);

            for (int i = 0; i < crashAt; ++i) {
                execCmd(e1, cmds[static_cast<std::size_t>(i)], crashLayerIds, i * 200.0);
            }
            if (crashMidStroke) {
                const es_raw_sample s0 = makeRaw(100.0f, 100.0f, crashAt * 200.0, 0.8f);
                ASSERT_EQ(es_stroke_begin(e1, ES_BRUSH_PEN, 12.0f, 0xFFFF00FFu, 1.0f,
                                          777u, kIdentityView, &s0), ES_OK);
                const es_raw_sample s1 = makeRaw(200.0f, 200.0f, crashAt * 200.0 + 16.0, 0.8f);
                ASSERT_EQ(es_stroke_add(e1, &s1, 1), ES_OK);
            }
            // Destruction brutale sans es_doc_close !
            es_engine_destroy(e1);
        }

        // Moteur de référence exécutant exactement les mêmes commandes jusqu'au dernier STROKE_END.
        std::vector<int> refLayerIds = {1};
        test::FakeBackend bRef(2);
        es_engine* eRef = es_engine_create(&cfg, &bRef);
        ASSERT_NE(eRef, nullptr);
        ASSERT_EQ(es_gl_init(eRef), ES_OK);
        ASSERT_EQ(es_doc_open(eRef, refDir.path().c_str()), ES_OK);
        for (int i = 0; i < crashAt; ++i) {
            execCmd(eRef, cmds[static_cast<std::size_t>(i)], refLayerIds, i * 200.0);
        }
        es_render_full(eRef, kIdentityView);
        ASSERT_EQ(refLayerIds, crashLayerIds);

        // Réouverture du dossier crashé (alterne l'ordre gl_init / doc_open).
        test::FakeBackend b2(0);
        es_engine* e2 = es_engine_create(&cfg, &b2);
        ASSERT_NE(e2, nullptr);
        if (testSeed % 2 == 0) {
            ASSERT_EQ(es_gl_init(e2), ES_OK);
            ASSERT_EQ(es_doc_open(e2, crashDir.path().c_str()), ES_OK);
        } else {
            ASSERT_EQ(es_doc_open(e2, crashDir.path().c_str()), ES_OK);
            ASSERT_EQ(es_gl_init(e2), ES_OK);
        }

        const auto expectedHashes = hashAllCanvasTilesViaBackend(eRef, bRef, refLayerIds, 512, 512);
        const auto actualHashes = hashAllCanvasTilesViaBackend(e2, b2, crashLayerIds, 512, 512);
        EXPECT_EQ(actualHashes, expectedHashes) << "testSeed=" << testSeed << " crashAt=" << crashAt;

        es_doc_close(eRef);
        es_doc_close(e2);
        es_engine_destroy(eRef);
        es_engine_destroy(e2);
    }
}

TEST(EngineTest, GlReleaseAndInitPreservesContentAndHistory) {
    test::TempDir dir;
    test::FakeBackend backend(1);
    const es_config cfg = makeConfig(512, 512);
    es_engine* e = es_engine_create(&cfg, &backend);
    ASSERT_NE(e, nullptr);
    ASSERT_EQ(es_gl_init(e), ES_OK);
    ASSERT_EQ(es_doc_open(e, dir.path().c_str()), ES_OK);

    drawSimpleStroke(e, ES_BRUSH_PEN, 30.0f, 30.0f, 150.0f, 150.0f, 0xFF112233u, 10.0f, 1.0f, 1u, 0.0);
    drawSimpleStroke(e, ES_BRUSH_PEN, 150.0f, 30.0f, 30.0f, 150.0f, 0xFFAA4411u, 10.0f, 1.0f, 2u, 200.0);
    es_render_full(e, kIdentityView);

    // Capture l'état avant gl_release.
    const auto beforeHash = fnv1a(backend.readActiveTile(0, 0));

    es_gl_release(e);
    EXPECT_FALSE(backend.ready());

    // Sans rendu prêt, les fonctions de trait renvoient ES_ERR_STATE.
    const es_raw_sample s0 = makeRaw(10.0f, 10.0f, 400.0, 0.5f);
    EXPECT_EQ(es_stroke_begin(e, ES_BRUSH_PEN, 8.0f, 0xFF000000u, 1.0f, 3u, kIdentityView, &s0),
              ES_ERR_STATE);

    ASSERT_EQ(es_gl_init(e), ES_OK);
    EXPECT_TRUE(backend.ready());
    EXPECT_EQ(fnv1a(backend.readActiveTile(0, 0)), beforeHash);

    // L'historique est conservé après le cycle release -> init.
    EXPECT_EQ(es_undo(e), 1);
    EXPECT_NE(fnv1a(backend.readActiveTile(0, 0)), beforeHash);
    EXPECT_EQ(es_redo(e), 1);
    EXPECT_EQ(fnv1a(backend.readActiveTile(0, 0)), beforeHash);

    ASSERT_EQ(es_doc_close(e), ES_OK);
    es_engine_destroy(e);
}

TEST(EngineTest, LayersCompositeBelowAndRejectMultiplyAboveActive) {
    test::TempDir dir;
    test::FakeBackend backend(0);
    const es_config cfg = makeConfig(256, 256);
    es_engine* e = es_engine_create(&cfg, &backend);
    ASSERT_NE(e, nullptr);
    ASSERT_EQ(es_gl_init(e), ES_OK);
    ASSERT_EQ(es_doc_open(e, dir.path().c_str()), ES_OK);

    // Calque 1 (bas) : dessine un trait rouge.
    drawSimpleStroke(e, ES_BRUSH_PEN, 40.0f, 40.0f, 120.0f, 120.0f, 0xFFFF0000u, 12.0f, 1.0f, 1u, 0.0);
    es_render_full(e, kIdentityView);
    const auto layer1Tile = backend.readActiveTile(0, 0);

    // Ajoute calque 2 au-dessus et l'active : below doit correspondre au calque 1.
    const int layer2 = es_layer_add(e, 1);
    ASSERT_GT(layer2, 1);
    ASSERT_EQ(es_layer_set_active(e, layer2), ES_OK);
    EXPECT_EQ(fnv1a(backend.readBelowTile(0, 0)), fnv1a(layer1Tile));

    // Calque 2 en Multiply alors qu'il est actif est autorisé (rien en Multiply au-dessus).
    EXPECT_EQ(es_layer_set_props(e, layer2, 1.0f, ES_BLEND_MULTIPLY, 1, 0, 0), ES_OK);

    // Revenir sur calque 1 mettrait calque 2 (Multiply) AU-DESSUS de l'actif -> ES_ERR_UNSUPPORTED.
    EXPECT_EQ(es_layer_set_active(e, 1), ES_ERR_UNSUPPORTED);

    // Repasse calque 2 en Normal -> activation du calque 1 redevient possible.
    EXPECT_EQ(es_layer_set_props(e, layer2, 1.0f, ES_BLEND_NORMAL, 1, 0, 0), ES_OK);
    EXPECT_EQ(es_layer_set_active(e, 1), ES_OK);

    // Tenter de passer calque 2 (au-dessus de l'actif 1) en Multiply -> ES_ERR_UNSUPPORTED.
    EXPECT_EQ(es_layer_set_props(e, layer2, 1.0f, ES_BLEND_MULTIPLY, 1, 0, 0), ES_ERR_UNSUPPORTED);

    ASSERT_EQ(es_doc_close(e), ES_OK);
    es_engine_destroy(e);
}

TEST(EngineTest, UndoSpillsToDiskBeyond8MBAndRespects200StepsLimit) {
    test::TempDir dir;
    test::FakeBackend backend(0);
    // Toile 2048x2048 (64 tuiles) pour dépasser aisément 8 Mo d'historique LZ4 avant 200 traits.
    const es_config cfg = makeConfig(2048, 2048, 48u * 1024u * 1024u);
    es_engine* e = es_engine_create(&cfg, &backend);
    ASSERT_NE(e, nullptr);
    ASSERT_EQ(es_gl_init(e), ES_OK);
    ASSERT_EQ(es_doc_open(e, dir.path().c_str()), ES_OK);

    // D'abord un trait complexe couvrant plusieurs tuiles pour créer un fond non uniforme.
    for (int i = 0; i < 205; ++i) {
        const float y0 = 30.0f + static_cast<float>((i * 47) % 1900);
        const float y1 = 1950.0f - static_cast<float>((i * 31) % 1800);
        const es_raw_sample s0 = makeRaw(30.0f, y0, i * 200.0, 0.75f);
        ASSERT_EQ(es_stroke_begin(e, ES_BRUSH_BRUSH, 24.0f,
                                  0xFF000000u | static_cast<std::uint32_t>((i + 1) * 2654435761u),
                                  0.7f, static_cast<std::uint64_t>(i + 1), kIdentityView, &s0),
                  ES_OK);
        std::vector<es_raw_sample> pts;
        for (int k = 1; k <= 16; ++k) {
            const float u = static_cast<float>(k) / 16.0f;
            const float x = 30.0f + u * 1980.0f;
            const float y = y0 + (y1 - y0) * u + 40.0f * std::sin(u * 12.0f + static_cast<float>(i));
            pts.push_back(makeRaw(x, y, i * 200.0 + k * 8.0, 0.5f + 0.4f * std::cos(u * 6.0f)));
        }
        ASSERT_EQ(es_stroke_add(e, pts.data(), static_cast<int>(pts.size())), ES_OK);
        ASSERT_EQ(es_stroke_end(e), ES_OK);
    }
    es_render_full(e, kIdentityView);

    es_mem_stats stats{};
    es_mem_stats_get(e, &stats);
    EXPECT_LE(stats.undo_ram_bytes, Engine::kMaxUndoRamBytes);

    // Vérifie qu'undo.pack a bien reçu des entrées déchargées.
    struct stat undoSt {};
    ASSERT_EQ(::stat(dir.file("undo.pack").c_str(), &undoSt), 0);
    EXPECT_GT(undoSt.st_size, 0);

    // Limite stricte de 200 étapes d'annulation (relit aussi les entrées déchargées sur disque).
    int undoCount = 0;
    while (es_undo(e) == 1) {
        ++undoCount;
    }
    EXPECT_EQ(undoCount, 200);

    ASSERT_EQ(es_doc_close(e), ES_OK);
    es_engine_destroy(e);
}

TEST(EngineTest, FrontRenderPredictedDabsTapStrokeLayerRemoveAndTrim) {
    test::TempDir dir;
    test::FakeBackend backend(0);
    const es_config cfg = makeConfig(512, 512);
    es_engine* e = es_engine_create(&cfg, &backend);
    ASSERT_NE(e, nullptr);
    ASSERT_EQ(es_gl_init(e), ES_OK);
    ASSERT_EQ(es_doc_open(e, dir.path().c_str()), ES_OK);

    // Clic simple sans es_stroke_add (1 point).
    const es_raw_sample tap = makeRaw(80.0f, 80.0f, 0.0, 0.8f);
    ASSERT_EQ(es_stroke_begin(e, ES_BRUSH_PEN, 12.0f, 0xFF00AA00u, 1.0f, 1u, kIdentityView, &tap), ES_OK);
    ASSERT_EQ(es_stroke_end(e), ES_OK);
    es_render_full(e, kIdentityView);
    const auto afterTapHash = fnv1a(backend.readActiveTile(0, 0));

    // Trait en cours + es_render_front avec points prédits : n'altère pas active tant que non commité.
    const es_raw_sample s0 = makeRaw(200.0f, 200.0f, 100.0, 0.7f);
    ASSERT_EQ(es_stroke_begin(e, ES_BRUSH_PEN, 10.0f, 0xFF0000FFu, 1.0f, 2u, kIdentityView, &s0), ES_OK);
    const es_raw_sample s1 = makeRaw(215.0f, 200.0f, 112.0, 0.7f);
    ASSERT_EQ(es_stroke_add(e, &s1, 1), ES_OK);
    const es_raw_sample predicted[2] = {
        makeRaw(230.0f, 200.0f, 124.0, 0.7f),
        makeRaw(245.0f, 200.0f, 136.0, 0.7f),
    };
    es_render_front(e, kIdentityView, predicted, 2);
    EXPECT_GT(backend.lastScreenOnlyCount(), 0);
    EXPECT_EQ(fnv1a(backend.readActiveTile(0, 0)), afterTapHash);
    ASSERT_EQ(es_stroke_cancel(e), ES_OK);

    // Ajout puis suppression d'un calque actif.
    const int layer2 = es_layer_add(e, 1);
    ASSERT_GT(layer2, 1);
    ASSERT_EQ(es_layer_set_active(e, layer2), ES_OK);
    drawSimpleStroke(e, ES_BRUSH_PEN, 20.0f, 20.0f, 60.0f, 60.0f, 0xFFFF0000u, 8.0f, 1.0f, 3u, 200.0);
    ASSERT_EQ(es_layer_remove(e, layer2), ES_OK);
    EXPECT_EQ(fnv1a(backend.readActiveTile(0, 0)), afterTapHash);

    // Trim niveau 1 puis niveau 2 : les tuiles passent HOT -> WARM -> COLD.
    es_trim(e, 1);
    es_mem_stats st1{};
    es_mem_stats_get(e, &st1);
    EXPECT_EQ(st1.tiles_hot, 0u);

    es_trim(e, 2);
    es_mem_stats st2{};
    es_mem_stats_get(e, &st2);
    EXPECT_EQ(st2.tiles_hot, 0u);
    EXPECT_EQ(st2.tiles_warm, 0u);
    EXPECT_EQ(st2.undo_ram_bytes, 0u);

    ASSERT_EQ(es_doc_close(e), ES_OK);
    es_engine_destroy(e);
}

TEST(EngineTest, NullEngineAndInvalidArgumentsReturnErrorsWithoutCrashing) {
    // Fonctions avec e == NULL
    EXPECT_EQ(es_engine_create(nullptr, nullptr), nullptr);
    es_engine_destroy(nullptr);
    EXPECT_LT(es_doc_open(nullptr, "/tmp/unused"), 0);
    EXPECT_LT(es_doc_checkpoint(nullptr), 0);
    EXPECT_LT(es_doc_close(nullptr), 0);
    EXPECT_LT(es_layer_add(nullptr, 0), 0);
    EXPECT_LT(es_layer_remove(nullptr, 1), 0);
    EXPECT_LT(es_layer_set_active(nullptr, 1), 0);
    EXPECT_LT(es_layer_set_props(nullptr, 1, 1.0f, ES_BLEND_NORMAL, 1, 0, 0), 0);
    EXPECT_LT(es_stroke_begin(nullptr, ES_BRUSH_PEN, 5.0f, 0xFF000000u, 1.0f, 1u, kIdentityView, nullptr), 0);
    EXPECT_LT(es_stroke_add(nullptr, nullptr, 1), 0);
    EXPECT_LT(es_stroke_cancel(nullptr), 0);
    EXPECT_LT(es_stroke_end(nullptr), 0);
    EXPECT_LT(es_undo(nullptr), 0);
    EXPECT_LT(es_redo(nullptr), 0);
    EXPECT_LT(es_gl_init(nullptr), 0);
    es_gl_release(nullptr);
    es_render_front(nullptr, kIdentityView, nullptr, 0);
    es_render_full(nullptr, kIdentityView);
    es_trim(nullptr, 1);

    es_mem_stats stats{};
    stats.pool_used = 999u;
    es_mem_stats_get(nullptr, &stats);
    EXPECT_EQ(stats.pool_used, 0u);
    es_mem_stats_get(nullptr, nullptr);

    // Configurations invalides
    test::FakeBackend backend(0);
    es_config badCfg = makeConfig(0, 512);
    EXPECT_EQ(es_engine_create(&badCfg, &backend), nullptr);
    badCfg = makeConfig(512, 512, 0);
    EXPECT_EQ(es_engine_create(&badCfg, &backend), nullptr);
    badCfg = makeConfig(512, 512);
    badCfg.dp_per_px = 0.0f;
    EXPECT_EQ(es_engine_create(&badCfg, &backend), nullptr);
    EXPECT_EQ(es_engine_create(&badCfg, nullptr), nullptr);

    // Moteur valide, sans document ouvert
    const es_config goodCfg = makeConfig(512, 512);
    es_engine* e = es_engine_create(&goodCfg, &backend);
    ASSERT_NE(e, nullptr);
    EXPECT_EQ(es_doc_checkpoint(e), ES_ERR_STATE);
    EXPECT_EQ(es_doc_close(e), ES_ERR_STATE);
    EXPECT_EQ(es_layer_add(e, 0), ES_ERR_STATE);
    EXPECT_EQ(es_layer_remove(e, 1), ES_ERR_STATE);
    EXPECT_EQ(es_layer_set_active(e, 1), ES_ERR_STATE);
    EXPECT_EQ(es_layer_set_props(e, 1, 1.0f, ES_BLEND_NORMAL, 1, 0, 0), ES_ERR_STATE);
    EXPECT_EQ(es_undo(e), ES_ERR_STATE);
    EXPECT_EQ(es_redo(e), ES_ERR_STATE);
    EXPECT_EQ(es_doc_open(e, nullptr), ES_ERR_ARGUMENT);
    EXPECT_EQ(es_doc_open(e, ""), ES_ERR_ARGUMENT);

    // Avec document ouvert et backend prêt
    test::TempDir dir;
    ASSERT_EQ(es_gl_init(e), ES_OK);
    ASSERT_EQ(es_doc_open(e, dir.path().c_str()), ES_OK);

    EXPECT_EQ(es_layer_add(e, -1), ES_ERR_ARGUMENT);
    EXPECT_EQ(es_layer_add(e, 99), ES_ERR_ARGUMENT);
    EXPECT_EQ(es_layer_remove(e, 0), ES_ERR_ARGUMENT);
    EXPECT_EQ(es_layer_remove(e, 99), ES_ERR_ARGUMENT);
    EXPECT_EQ(es_layer_remove(e, 1), ES_ERR_STATE); // dernier calque
    EXPECT_EQ(es_layer_set_active(e, 0), ES_ERR_ARGUMENT);
    EXPECT_EQ(es_layer_set_active(e, 99), ES_ERR_ARGUMENT);
    EXPECT_EQ(es_layer_set_props(e, 1, -0.1f, ES_BLEND_NORMAL, 1, 0, 0), ES_ERR_ARGUMENT);
    EXPECT_EQ(es_layer_set_props(e, 1, 1.5f, ES_BLEND_NORMAL, 1, 0, 0), ES_ERR_ARGUMENT);
    EXPECT_EQ(es_layer_set_props(e, 1, 1.0f, 42, 1, 0, 0), ES_ERR_ARGUMENT);
    EXPECT_EQ(es_layer_set_props(e, 1, std::numeric_limits<float>::quiet_NaN(), ES_BLEND_NORMAL, 1, 0, 0),
              ES_ERR_ARGUMENT);

    const es_raw_sample raw = makeRaw(10.0f, 10.0f, 0.0);
    EXPECT_EQ(es_stroke_begin(e, 99, 5.0f, 0xFF000000u, 1.0f, 1u, kIdentityView, &raw), ES_ERR_ARGUMENT);
    EXPECT_EQ(es_stroke_begin(e, ES_BRUSH_PEN, 0.0f, 0xFF000000u, 1.0f, 1u, kIdentityView, &raw),
              ES_ERR_ARGUMENT);
    EXPECT_EQ(es_stroke_begin(e, ES_BRUSH_PEN, 5.0f, 0xFF000000u, 2.0f, 1u, kIdentityView, &raw),
              ES_ERR_ARGUMENT);
    EXPECT_EQ(es_stroke_begin(e, ES_BRUSH_PEN, 5.0f, 0xFF000000u, 1.0f, 1u, nullptr, &raw),
              ES_ERR_ARGUMENT);
    EXPECT_EQ(es_stroke_begin(e, ES_BRUSH_PEN, 5.0f, 0xFF000000u, 1.0f, 1u, kIdentityView, nullptr),
              ES_ERR_ARGUMENT);
    EXPECT_EQ(es_stroke_add(e, &raw, 1), ES_ERR_STATE);
    EXPECT_EQ(es_stroke_cancel(e), ES_ERR_STATE);
    EXPECT_EQ(es_stroke_end(e), ES_ERR_STATE);

    ASSERT_EQ(es_stroke_begin(e, ES_BRUSH_PEN, 5.0f, 0xFF000000u, 1.0f, 1u, kIdentityView, &raw), ES_OK);
    EXPECT_EQ(es_stroke_add(e, nullptr, 1), ES_ERR_ARGUMENT);
    EXPECT_EQ(es_stroke_add(e, &raw, 0), ES_ERR_ARGUMENT);
    EXPECT_EQ(es_stroke_add(e, &raw, -3), ES_ERR_ARGUMENT);
    EXPECT_EQ(es_stroke_cancel(e), ES_OK);

    es_render_front(e, nullptr, nullptr, 0);
    es_render_full(e, nullptr);
    es_mem_stats_get(e, nullptr);

    ASSERT_EQ(es_doc_close(e), ES_OK);
    es_engine_destroy(e);
}

} // namespace
} // namespace esquisse
