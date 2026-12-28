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
    sb.symmetryMode = ES_SYM_RADIAL;
    sb.symmetryCx = 256.0f;
    sb.symmetryCy = 192.0f;
    sb.symmetryRadialCount = 6;
    sb.stabilization = 0.5f;

    const auto sbBytes = encodeStrokeBegin(sb);
    ASSERT_EQ(sbBytes[0], 5u); // STROKE_BEGIN v5 : réponse à l'inclinaison après les styles de début et de fin de trait
    {
        // Les journaux v3 (sans styles) restent lisibles : styles Legacy, comportement d'origine.
        std::vector<std::uint8_t> v3(sbBytes.begin(), sbBytes.end() - 6);
        v3[0] = 3;
        StrokeBeginPayload old{};
        ASSERT_TRUE(decodeStrokeBegin(v3, old));
        EXPECT_EQ(old.params.startStyle, EdgeStyle::Legacy);
        EXPECT_EQ(old.params.endStyle, EdgeStyle::Legacy);
        EXPECT_FLOAT_EQ(old.stabilization, 0.5f);
    }
    {
        // Les journaux v2 (sans niveau de stabilisation ni styles) restent lisibles.
        std::vector<std::uint8_t> v2(sbBytes.begin(), sbBytes.end() - 10);
        v2[0] = 2;
        StrokeBeginPayload old{};
        ASSERT_TRUE(decodeStrokeBegin(v2, old));
        EXPECT_FLOAT_EQ(old.stabilization, 0.0f);
        EXPECT_EQ(old.symmetryRadialCount, 6);
    }
    StrokeBeginPayload sbOut{};
    ASSERT_TRUE(decodeStrokeBegin(sbBytes, sbOut));
    EXPECT_FLOAT_EQ(sbOut.stabilization, 0.5f);
    EXPECT_EQ(sbOut.params.startStyle, EdgeStyle::Soft);   // Brush : Soft / Tapered
    EXPECT_EQ(sbOut.params.endStyle, EdgeStyle::Tapered);
    EXPECT_EQ(sbOut.layerId, sb.layerId);
    EXPECT_EQ(sbOut.preset, sb.preset);
    EXPECT_EQ(sbOut.color, sb.color);
    EXPECT_FLOAT_EQ(sbOut.opacity, sb.opacity);
    EXPECT_EQ(sbOut.seed, sb.seed);
    EXPECT_FLOAT_EQ(sbOut.params.baseRadius, sb.params.baseRadius);
    EXPECT_FLOAT_EQ(sbOut.params.hardness, sb.params.hardness);
    EXPECT_EQ(sbOut.params.erase, sb.params.erase);
    EXPECT_EQ(sbOut.symmetryMode, sb.symmetryMode);
    EXPECT_FLOAT_EQ(sbOut.symmetryCx, sb.symmetryCx);
    EXPECT_FLOAT_EQ(sbOut.symmetryCy, sb.symmetryCy);
    EXPECT_EQ(sbOut.symmetryRadialCount, sb.symmetryRadialCount);

    // Rétrocompatibilité v1 : STROKE_BEGIN de 75 octets avec octet version = 1.
    std::vector<std::uint8_t> sbV1(sbBytes.begin(), sbBytes.begin() + 75);
    sbV1[0] = 1u;
    StrokeBeginPayload sbV1Out{};
    ASSERT_TRUE(decodeStrokeBegin(sbV1, sbV1Out));
    EXPECT_EQ(sbV1Out.symmetryMode, 0u);
    EXPECT_EQ(sbV1Out.layerId, sb.layerId);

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

    LayerOpPayload loMove;
    loMove.op = LayerOpKind::Move;
    loMove.layerId = 4;
    loMove.index = 2;
    LayerOpPayload loMoveOut{};
    ASSERT_TRUE(decodeLayerOp(encodeLayerOp(loMove), loMoveOut));
    EXPECT_EQ(loMoveOut.op, LayerOpKind::Move);
    EXPECT_EQ(loMoveOut.layerId, 4u);
    EXPECT_EQ(loMoveOut.index, 2);

    LayerOpPayload loName;
    loName.op = LayerOpKind::SetName;
    loName.layerId = 5;
    loName.name = "Calque d'encrage";
    LayerOpPayload loNameOut{};
    ASSERT_TRUE(decodeLayerOp(encodeLayerOp(loName), loNameOut));
    EXPECT_EQ(loNameOut.op, LayerOpKind::SetName);
    EXPECT_EQ(loNameOut.layerId, 5u);
    EXPECT_EQ(loNameOut.name, "Calque d'encrage");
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
    // L'affichage ne relève que 2 tuiles par image : le reste passe par le travail de fond.
    es_render_full(e, kIdentityView);
    while (es_idle(e, 1000) == 1) {
    }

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
    EXPECT_EQ(es_history_state(e), 0);

    // Trait 1 sur la zone (40,40) -> (180,180).
    drawSimpleStroke(e, ES_BRUSH_PEN, 40.0f, 40.0f, 180.0f, 180.0f, 0xFF1155AAu, 14.0f, 0.9f, 1u, 0.0);
    const auto state1 = snapshotActive();
    EXPECT_NE(state1, state0);

    // Les relectures du trait 1 ne sont pas encore arrivées !
    es_mem_stats statsMid{};
    es_mem_stats_get(e, &statsMid);
    EXPECT_GT(statsMid.readback_pending, 0u);
    // Annulable avant même l'arrivée des relectures.
    EXPECT_EQ(es_history_state(e), ES_HISTORY_CAN_UNDO);

    // Enchaîne immédiatement le trait 2 sur la MÊME tuile avant que le trait 1 ne soit relu.
    drawSimpleStroke(e, ES_BRUSH_BRUSH, 60.0f, 160.0f, 190.0f, 50.0f, 0xFFDD4422u, 16.0f, 0.8f, 2u, 200.0);
    const auto state2 = snapshotActive();
    EXPECT_NE(state2, state1);

    // Annule le trait 2 -> doit retrouver exactement l'état d'après le trait 1.
    EXPECT_EQ(es_undo(e), 1);
    EXPECT_EQ(snapshotActive(), state1);
    EXPECT_EQ(es_history_state(e), ES_HISTORY_CAN_UNDO | ES_HISTORY_CAN_REDO);

    // Annule le trait 1 -> doit retrouver exactement l'état initial vide.
    EXPECT_EQ(es_undo(e), 1);
    EXPECT_EQ(snapshotActive(), state0);

    // Pile d'annulation vide.
    EXPECT_EQ(es_history_state(e), ES_HISTORY_CAN_REDO);
    EXPECT_EQ(es_undo(e), 0);

    // Rétablit le trait 1 puis le trait 2.
    EXPECT_EQ(es_redo(e), 1);
    EXPECT_EQ(snapshotActive(), state1);
    EXPECT_EQ(es_redo(e), 1);
    EXPECT_EQ(snapshotActive(), state2);
    EXPECT_EQ(es_history_state(e), ES_HISTORY_CAN_UNDO);
    EXPECT_EQ(es_redo(e), 0);
    EXPECT_LT(es_history_state(nullptr), 0);

    ASSERT_EQ(es_doc_close(e), ES_OK);
    es_engine_destroy(e);
}

// Instantané d'historique pris sur une tuile WARM (niveau 1) ou COLD (niveau 2) : le bloc stocké est repris tel
// quel, sans décompression ni recompression. L'annulation doit redonner exactement les pixels d'avant.
TEST(EngineTest, UndoExactWhenPreviousTileWasWarmOrCold) {
    for (int level = 1; level <= 2; ++level) {
        test::TempDir dir;
        test::FakeBackend backend(2);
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

        drawSimpleStroke(e, ES_BRUSH_PEN, 40.0f, 60.0f, 400.0f, 300.0f, 0xFF1155AAu, 14.0f, 0.9f, 1u, 0.0);
        es_render_full(e, kIdentityView);
        while (es_idle(e, 1000) == 1) {
        }
        es_trim(e, level);   // tuiles du magasin : HOT -> WARM (1), puis -> COLD (2)
        const auto state1 = snapshotActive();

        drawSimpleStroke(e, ES_BRUSH_BRUSH, 60.0f, 380.0f, 420.0f, 80.0f, 0xFFDD4422u, 16.0f, 0.8f, 2u, 500.0);
        es_render_full(e, kIdentityView);
        while (es_idle(e, 1000) == 1) {
        }
        EXPECT_NE(snapshotActive(), state1) << "niveau " << level;

        EXPECT_EQ(es_undo(e), 1) << "niveau " << level;
        EXPECT_EQ(snapshotActive(), state1) << "niveau " << level;
        EXPECT_EQ(es_redo(e), 1) << "niveau " << level;
        EXPECT_EQ(es_undo(e), 1) << "niveau " << level;
        EXPECT_EQ(snapshotActive(), state1) << "niveau " << level;

        ASSERT_EQ(es_doc_close(e), ES_OK);
        es_engine_destroy(e);
    }
}

// Profil d'appareil (évolution 17, phase 1) : seuls le rythme du travail de fond et la mémoire changent ; les
// pixels et l'historique sont identiques quel que soit le profil.
TEST(EngineTest, PerfProfilesChangeTimingOnlyNotPixelsOrHistory) {
    es_perf_profile modest{8u, 1u, 64u, 8u * 1024u * 1024u, 4u, 32u};
    es_perf_profile powerful{32u, 4u, 256u, 64u * 1024u * 1024u, 16u, 512u};
    const es_perf_profile* profiles[3] = {nullptr, &modest, &powerful};

    std::vector<std::vector<std::uint64_t>> finals;
    std::vector<std::vector<std::uint64_t>> afterUndo;
    std::vector<int> undoCounts;
    for (const es_perf_profile* prof : profiles) {
        test::TempDir dir;
        test::FakeBackend backend(2);
        const es_config cfg = makeConfig(512, 512);
        es_engine* e = es_engine_create(&cfg, &backend);
        ASSERT_NE(e, nullptr);
        if (prof != nullptr) {
            ASSERT_EQ(es_set_perf_profile(e, prof), ES_OK);
        }
        ASSERT_EQ(es_gl_init(e), ES_OK);
        ASSERT_EQ(es_doc_open(e, dir.path().c_str()), ES_OK);

        auto hashes = [&]() {
            std::vector<std::uint64_t> h;
            for (int ty = 0; ty < 2; ++ty) {
                for (int tx = 0; tx < 2; ++tx) {
                    h.push_back(fnv1a(backend.readActiveTile(tx, ty)));
                }
            }
            return h;
        };

        for (int i = 0; i < 6; ++i) {
            const float o = static_cast<float>(i) * 50.0f;
            drawSimpleStroke(e, (i % 2 == 0) ? ES_BRUSH_PEN : ES_BRUSH_BRUSH, 20.0f + o, 30.0f, 480.0f - o, 470.0f,
                             0xFF000000u | (0x1F3A5Bu * static_cast<std::uint32_t>(i + 1)), 10.0f + o * 0.05f,
                             0.9f, static_cast<std::uint64_t>(i + 1), 1000.0 * i);
            es_render_front(e, kIdentityView, nullptr, 0);
        }
        es_render_full(e, kIdentityView);
        finals.push_back(hashes());

        int undone = 0;
        while (es_undo(e) == 1) {
            ++undone;
        }
        undoCounts.push_back(undone);
        afterUndo.push_back(hashes());
        for (int i = 0; i < 3; ++i) {
            ASSERT_EQ(es_redo(e), 1);
        }
        const std::vector<std::uint64_t> redone = hashes();
        finals.back().insert(finals.back().end(), redone.begin(), redone.end());

        ASSERT_EQ(es_doc_close(e), ES_OK);
        es_engine_destroy(e);
    }
    for (std::size_t i = 1; i < finals.size(); ++i) {
        EXPECT_EQ(finals[i], finals[0]) << "profil " << i;
        EXPECT_EQ(afterUndo[i], afterUndo[0]) << "profil " << i;
        EXPECT_EQ(undoCounts[i], undoCounts[0]) << "profil " << i;
    }
    EXPECT_EQ(undoCounts[0], 6);
}

// Travailleur de compression (évolution 17, phase 3) : traits enchaînés avec latence de relecture, annulations et
// rétablissements entremêlés ; mêmes pixels qu'en compression sur place.
TEST(EngineTest, SnapshotWorkerGivesSameHistoryAsInlineCompression) {
    std::vector<std::vector<std::uint64_t>> runs;
    for (const std::uint32_t buffers : {0u, 2u, 8u}) {
        test::TempDir dir;
        test::FakeBackend backend(3);
        const es_config cfg = makeConfig(512, 512);
        es_engine* e = es_engine_create(&cfg, &backend);
        ASSERT_NE(e, nullptr);
        const es_perf_profile prof{8u, 2u, 96u, 8u * 1024u * 1024u, buffers, 0u};
        ASSERT_EQ(es_set_perf_profile(e, &prof), ES_OK);
        ASSERT_EQ(es_gl_init(e), ES_OK);
        ASSERT_EQ(es_doc_open(e, dir.path().c_str()), ES_OK);

        std::vector<std::uint64_t> trace;
        auto snap = [&]() {
            for (int ty = 0; ty < 2; ++ty) {
                for (int tx = 0; tx < 2; ++tx) {
                    trace.push_back(fnv1a(backend.readActiveTile(tx, ty)));
                }
            }
        };
        for (int i = 0; i < 10; ++i) {
            const float o = static_cast<float>(i) * 37.0f;
            drawSimpleStroke(e, (i % 3 == 0) ? ES_BRUSH_BRUSH : ES_BRUSH_PEN, 10.0f + o, 500.0f - o, 500.0f - o,
                             10.0f + o, 0xFF000000u | (0x2B4C6Du * static_cast<std::uint32_t>(i + 3)), 12.0f, 0.85f,
                             static_cast<std::uint64_t>(i + 7), 700.0 * i);
            es_render_front(e, kIdentityView, nullptr, 0);
            es_render_full(e, kIdentityView);
            if (i % 4 == 3) {
                EXPECT_EQ(es_undo(e), 1);
                snap();
                EXPECT_EQ(es_redo(e), 1);
            }
            (void)es_idle(e, 200);
        }
        snap();
        int undone = 0;
        while (es_undo(e) == 1) {
            ++undone;
            snap();
        }
        EXPECT_EQ(undone, 10) << "réserve " << buffers;
        trace.push_back(static_cast<std::uint64_t>(undone));
        runs.push_back(std::move(trace));

        ASSERT_EQ(es_doc_close(e), ES_OK);
        es_engine_destroy(e);
    }
    EXPECT_EQ(runs[1], runs[0]);
    EXPECT_EQ(runs[2], runs[0]);
}

// Destruction (sans es_doc_close) et fermeture pendant que le travailleur a du travail : ni plantage ni blocage.
TEST(EngineTest, SnapshotWorkerShutdownWhileBusy) {
    for (int closeFirst = 0; closeFirst < 2; ++closeFirst) {
        test::TempDir dir;
        test::FakeBackend backend(0);
        const es_config cfg = makeConfig(1024, 1024);
        es_engine* e = es_engine_create(&cfg, &backend);
        ASSERT_NE(e, nullptr);
        const es_perf_profile prof{8u, 2u, 96u, 8u * 1024u * 1024u, 4u, 0u};
        ASSERT_EQ(es_set_perf_profile(e, &prof), ES_OK);
        ASSERT_EQ(es_gl_init(e), ES_OK);
        ASSERT_EQ(es_doc_open(e, dir.path().c_str()), ES_OK);
        for (int i = 0; i < 4; ++i) {
            const float o = static_cast<float>(i) * 90.0f;
            drawSimpleStroke(e, ES_BRUSH_BRUSH, 20.0f, 20.0f + o, 1000.0f, 1000.0f - o, 0xFF336699u, 30.0f, 0.9f,
                             static_cast<std::uint64_t>(i + 1), 500.0 * i);
        }
        // Un ramassage partiel confie des tuiles au travailleur, puis on s'arrête aussitôt.
        es_render_full(e, kIdentityView);
        (void)es_idle(e, 1);
        if (closeFirst == 1) {
            EXPECT_EQ(es_doc_close(e), ES_OK);
        }
        es_engine_destroy(e);
    }
}

// --- Historique GPU (évolution 17, phase 4) -------------------------------------------------------------

namespace {

es_perf_profile gpuProfile(std::uint32_t gpuTiles) {
    return es_perf_profile{8u, 2u, 96u, 8u * 1024u * 1024u, 0u, gpuTiles};
}

std::vector<std::uint64_t> activeHashes(test::FakeBackend& backend, int tilesX, int tilesY) {
    std::vector<std::uint64_t> h;
    for (int ty = 0; ty < tilesY; ++ty) {
        for (int tx = 0; tx < tilesX; ++tx) {
            h.push_back(fnv1a(backend.readActiveTile(tx, ty)));
        }
    }
    return h;
}

// Scénario commun : traits, annulations et rétablissements entremêlés, nouveau calque, checkpoint, réouverture.
std::vector<std::uint64_t> runGpuHistoryScenario(std::uint32_t gpuTiles, int latency) {
    std::vector<std::uint64_t> trace;
    test::TempDir dir;
    const es_config cfg = makeConfig(512, 512);
    {
        test::FakeBackend backend(latency);
        es_engine* e = es_engine_create(&cfg, &backend);
        EXPECT_NE(e, nullptr);
        const es_perf_profile prof = gpuProfile(gpuTiles);
        EXPECT_EQ(es_set_perf_profile(e, &prof), ES_OK);
        EXPECT_EQ(es_gl_init(e), ES_OK);
        EXPECT_EQ(es_doc_open(e, dir.path().c_str()), ES_OK);
        auto snap = [&]() {
            const auto h = activeHashes(backend, 2, 2);
            trace.insert(trace.end(), h.begin(), h.end());
        };
        int stroke = 0;
        auto draw = [&]() {
            const float o = static_cast<float>(stroke % 7) * 55.0f;
            drawSimpleStroke(e, (stroke % 2 == 0) ? ES_BRUSH_PEN : ES_BRUSH_BRUSH, 15.0f + o, 480.0f - o,
                             470.0f - o * 0.5f, 25.0f + o, 0xFF000000u | (0x3A1F77u * static_cast<std::uint32_t>(stroke + 2)),
                             9.0f + static_cast<float>(stroke % 3) * 5.0f, 0.85f,
                             static_cast<std::uint64_t>(stroke + 11), 600.0 * stroke);
            ++stroke;
            es_render_front(e, kIdentityView, nullptr, 0);
            snap();
        };
        for (int i = 0; i < 6; ++i) draw();
        for (int i = 0; i < 3; ++i) {
            trace.push_back(static_cast<std::uint64_t>(es_undo(e)));
            snap();
        }
        trace.push_back(static_cast<std::uint64_t>(es_redo(e)));
        snap();
        draw();   // efface la pile de rétablissement
        (void)es_idle(e, 300);
        for (int i = 0; i < 2; ++i) {
            trace.push_back(static_cast<std::uint64_t>(es_undo(e)));
            snap();
            trace.push_back(static_cast<std::uint64_t>(es_redo(e)));
            snap();
        }
        // Un autre calque, puis retour au premier : la barrière resynchronise le magasin.
        const int lid = es_layer_add(e, 1);
        EXPECT_GT(lid, 0);
        EXPECT_EQ(es_layer_set_active(e, lid), ES_OK);
        draw();
        EXPECT_EQ(es_layer_set_active(e, 1), ES_OK);
        snap();
        draw();
        trace.push_back(static_cast<std::uint64_t>(es_undo(e)));
        snap();
        while (es_idle(e, 1000) == 1) {
        }
        EXPECT_EQ(es_doc_checkpoint(e), ES_OK);
        EXPECT_EQ(es_doc_close(e), ES_OK);
        es_engine_destroy(e);
    }
    {
        test::FakeBackend backend(latency);
        es_engine* e = es_engine_create(&cfg, &backend);
        EXPECT_NE(e, nullptr);
        EXPECT_EQ(es_gl_init(e), ES_OK);
        EXPECT_EQ(es_doc_open(e, dir.path().c_str()), ES_OK);
        const auto h = activeHashes(backend, 2, 2);
        trace.insert(trace.end(), h.begin(), h.end());
        int undone = 0;
        while (es_undo(e) == 1) {
            ++undone;
            const auto hu = activeHashes(backend, 2, 2);
            trace.insert(trace.end(), hu.begin(), hu.end());
        }
        trace.push_back(static_cast<std::uint64_t>(undone));
        EXPECT_EQ(es_doc_close(e), ES_OK);
        es_engine_destroy(e);
    }
    return trace;
}

} // namespace

// Historique GPU : exactement les mêmes pixels, le même historique et le même fichier que le chemin de référence,
// avec un atlas large (tout reste sur le GPU) et minuscule (repli, éviction).
TEST(EngineTest, GpuHistoryMatchesReferencePath) {
    for (const int latency : {0, 2}) {
        const auto reference = runGpuHistoryScenario(0u, latency);
        EXPECT_EQ(runGpuHistoryScenario(64u, latency), reference) << "atlas 64, latence " << latency;
        EXPECT_EQ(runGpuHistoryScenario(3u, latency), reference) << "atlas 3, latence " << latency;
    }
}

// Annuler / rétablir une étape gardée sur le GPU : un échange GPU, aucune relecture.
TEST(EngineTest, GpuUndoRedoSwapsWithoutReadback) {
    test::TempDir dir;
    test::FakeBackend backend(0);
    const es_config cfg = makeConfig(512, 512);
    es_engine* e = es_engine_create(&cfg, &backend);
    ASSERT_NE(e, nullptr);
    const es_perf_profile prof = gpuProfile(64u);
    ASSERT_EQ(es_set_perf_profile(e, &prof), ES_OK);
    ASSERT_EQ(es_gl_init(e), ES_OK);
    ASSERT_EQ(es_doc_open(e, dir.path().c_str()), ES_OK);

    drawSimpleStroke(e, ES_BRUSH_PEN, 20.0f, 20.0f, 490.0f, 490.0f, 0xFF224466u, 12.0f);
    const auto afterFirst = activeHashes(backend, 2, 2);
    const int readsBefore = backend.requestReadbackCalls();
    drawSimpleStroke(e, ES_BRUSH_BRUSH, 490.0f, 20.0f, 20.0f, 490.0f, 0xFFAA3311u, 16.0f, 0.8f, 7u, 900.0);
    const auto afterSecond = activeHashes(backend, 2, 2);
    EXPECT_EQ(backend.requestReadbackCalls(), readsBefore) << "le trait a été relu vers le CPU";
    EXPECT_GT(backend.gpuSnapshotCalls(), 0);

    EXPECT_EQ(es_undo(e), 1);
    EXPECT_EQ(activeHashes(backend, 2, 2), afterFirst);
    EXPECT_EQ(es_redo(e), 1);
    EXPECT_EQ(activeHashes(backend, 2, 2), afterSecond);
    EXPECT_EQ(es_undo(e), 1);
    EXPECT_EQ(activeHashes(backend, 2, 2), afterFirst);
    EXPECT_EQ(backend.requestReadbackCalls(), readsBefore) << "annuler / rétablir a relu vers le CPU";
    EXPECT_GT(backend.gpuSwapCalls(), 0);

    ASSERT_EQ(es_doc_close(e), ES_OK);
    es_engine_destroy(e);
}

// Perte du contexte GL entre deux traits : l'historique GPU passe sur le CPU et reste exact.
TEST(EngineTest, GpuHistorySurvivesGlRelease) {
    test::TempDir dir;
    test::FakeBackend backend(1);
    const es_config cfg = makeConfig(512, 512);
    es_engine* e = es_engine_create(&cfg, &backend);
    ASSERT_NE(e, nullptr);
    const es_perf_profile prof = gpuProfile(64u);
    ASSERT_EQ(es_set_perf_profile(e, &prof), ES_OK);
    ASSERT_EQ(es_gl_init(e), ES_OK);
    ASSERT_EQ(es_doc_open(e, dir.path().c_str()), ES_OK);

    std::vector<std::vector<std::uint64_t>> states;
    states.push_back(activeHashes(backend, 2, 2));
    for (int i = 0; i < 4; ++i) {
        const float o = static_cast<float>(i) * 90.0f;
        drawSimpleStroke(e, ES_BRUSH_BRUSH, 30.0f + o, 30.0f, 480.0f - o, 480.0f, 0xFF103070u + static_cast<std::uint32_t>(i),
                         14.0f, 0.9f, static_cast<std::uint64_t>(i + 3), 500.0 * i);
        states.push_back(activeHashes(backend, 2, 2));
    }
    es_gl_release(e);
    ASSERT_EQ(es_gl_init(e), ES_OK);
    EXPECT_EQ(activeHashes(backend, 2, 2), states.back());
    for (int i = 3; i >= 0; --i) {
        ASSERT_EQ(es_undo(e), 1);
        EXPECT_EQ(activeHashes(backend, 2, 2), states[static_cast<std::size_t>(i)]) << "étape " << i;
    }
    ASSERT_EQ(es_doc_close(e), ES_OK);
    es_engine_destroy(e);
}

// Plus de traits qu'un checkpoint n'en attend : le travail de fond évince l'atlas puis fait le checkpoint ;
// la réouverture redonne le même dessin et le même historique qu'en chemin de référence.
TEST(EngineTest, GpuHistoryIdleCheckpointMatchesReference) {
    auto run = [](std::uint32_t gpuTiles) {
        std::vector<std::uint64_t> trace;
        test::TempDir dir;
        const es_config cfg = makeConfig(256, 256);
        {
            test::FakeBackend backend(1);
            es_engine* e = es_engine_create(&cfg, &backend);
            const es_perf_profile prof = gpuProfile(gpuTiles);
            EXPECT_EQ(es_set_perf_profile(e, &prof), ES_OK);
            EXPECT_EQ(es_gl_init(e), ES_OK);
            EXPECT_EQ(es_doc_open(e, dir.path().c_str()), ES_OK);
            for (int i = 0; i < 60; ++i) {
                const float o = static_cast<float>(i % 9) * 25.0f;
                drawSimpleStroke(e, ES_BRUSH_PEN, 10.0f + o, 10.0f, 240.0f - o, 240.0f,
                                 0xFF000000u | (0x0B1D2Fu * static_cast<std::uint32_t>(i + 1)), 6.0f, 0.9f,
                                 static_cast<std::uint64_t>(i + 1), 300.0 * i);
                (void)es_idle(e, 500);
            }
            int guard = 0;
            while (es_idle(e, 1000) == 1 && guard < 100000) {
                ++guard;
            }
            EXPECT_LT(guard, 100000);
            EXPECT_EQ(es_doc_close(e), ES_OK);
            es_engine_destroy(e);
        }
        {
            test::FakeBackend backend(0);
            es_engine* e = es_engine_create(&cfg, &backend);
            EXPECT_EQ(es_gl_init(e), ES_OK);
            EXPECT_EQ(es_doc_open(e, dir.path().c_str()), ES_OK);
            trace.push_back(fnv1a(backend.readActiveTile(0, 0)));
            for (int i = 0; i < 5; ++i) {
                trace.push_back(static_cast<std::uint64_t>(es_undo(e)));
                trace.push_back(fnv1a(backend.readActiveTile(0, 0)));
            }
            EXPECT_EQ(es_doc_close(e), ES_OK);
            es_engine_destroy(e);
        }
        return trace;
    };
    EXPECT_EQ(run(16u), run(0u));
}

// Arrêt brutal (destruction sans es_doc_close) avec l'historique GPU actif : la reprise par le journal redonne le
// même dessin et le même historique qu'en chemin de référence ; idem en rattrapant le magasin en tâche de fond.
TEST(EngineTest, GpuHistoryBrutalShutdownRecoveryMatchesReference) {
    auto run = [](std::uint32_t gpuTiles, bool idleBetween) {
        std::vector<std::uint64_t> trace;
        test::TempDir dir;
        const es_config cfg = makeConfig(512, 512);
        {
            test::FakeBackend backend(1);
            es_engine* e = es_engine_create(&cfg, &backend);
            const es_perf_profile prof = gpuProfile(gpuTiles);
            EXPECT_EQ(es_set_perf_profile(e, &prof), ES_OK);
            EXPECT_EQ(es_gl_init(e), ES_OK);
            EXPECT_EQ(es_doc_open(e, dir.path().c_str()), ES_OK);
            for (int i = 0; i < 7; ++i) {
                const float o = static_cast<float>(i) * 60.0f;
                drawSimpleStroke(e, (i % 2 == 0) ? ES_BRUSH_PEN : ES_BRUSH_BRUSH, 20.0f + o, 40.0f, 490.0f - o, 470.0f,
                                 0xFF000000u | (0x51A2C3u * static_cast<std::uint32_t>(i + 1)), 11.0f, 0.9f,
                                 static_cast<std::uint64_t>(i + 21), 400.0 * i);
                if (i == 3 || i == 5) {
                    EXPECT_EQ(es_undo(e), 1);
                    EXPECT_EQ(es_undo(e), 1);
                    EXPECT_EQ(es_redo(e), 1);
                }
                if (idleBetween) {
                    (void)es_idle(e, 400);
                }
            }
            const auto h = activeHashes(backend, 2, 2);
            trace.insert(trace.end(), h.begin(), h.end());
            es_engine_destroy(e);   // sans fermeture : la reprise passera par le journal
        }
        {
            test::FakeBackend backend(0);
            es_engine* e = es_engine_create(&cfg, &backend);
            EXPECT_EQ(es_gl_init(e), ES_OK);
            EXPECT_EQ(es_doc_open(e, dir.path().c_str()), ES_OK);
            while (es_idle(e, 1000) == 1) {
            }
            const auto h = activeHashes(backend, 2, 2);
            trace.insert(trace.end(), h.begin(), h.end());
            int undone = 0;
            while (es_undo(e) == 1) {
                ++undone;
                const auto hu = activeHashes(backend, 2, 2);
                trace.insert(trace.end(), hu.begin(), hu.end());
            }
            trace.push_back(static_cast<std::uint64_t>(undone));
            EXPECT_EQ(es_doc_close(e), ES_OK);
            es_engine_destroy(e);
        }
        return trace;
    };
    for (const bool idle : {false, true}) {
        const auto reference = run(0u, idle);
        EXPECT_EQ(run(64u, idle), reference) << "tâche de fond " << idle;
        EXPECT_EQ(run(2u, idle), reference) << "atlas 2, tâche de fond " << idle;
    }
}

TEST(EngineTest, PerfProfileRulesAndLz4Bench) {
    test::TempDir dir;
    test::FakeBackend backend(0);
    const es_config cfg = makeConfig(256, 256);
    es_engine* e = es_engine_create(&cfg, &backend);
    ASSERT_NE(e, nullptr);

    EXPECT_EQ(es_set_perf_profile(e, nullptr), ES_ERR_ARGUMENT);
    EXPECT_LT(es_set_perf_profile(nullptr, nullptr), 0);
    // Hors bornes : ramené dans l'intervalle, sans erreur.
    const es_perf_profile wild{1000u, 0u, 1u, 1u, 0u, 0u};
    EXPECT_EQ(es_set_perf_profile(e, &wild), ES_OK);

    ASSERT_EQ(es_gl_init(e), ES_OK);
    ASSERT_EQ(es_doc_open(e, dir.path().c_str()), ES_OK);
    // Après l'init du rendu, le profil n'est plus modifiable.
    const es_perf_profile ok{8u, 2u, 96u, 8u * 1024u * 1024u, 0u, 0u};
    EXPECT_EQ(es_set_perf_profile(e, &ok), ES_ERR_STATE);

    // Le moteur fonctionne avec le profil borné.
    drawSimpleStroke(e, ES_BRUSH_PEN, 20.0f, 20.0f, 200.0f, 200.0f, 0xFF123456u);
    es_render_full(e, kIdentityView);
    while (es_idle(e, 1000) == 1) {
    }
    EXPECT_EQ(es_undo(e), 1);

    ASSERT_EQ(es_doc_close(e), ES_OK);
    es_engine_destroy(e);

    EXPECT_EQ(es_bench_lz4(0), 0);
    EXPECT_EQ(es_bench_lz4(-3), 0);
    EXPECT_GE(es_bench_lz4(2), 0);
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

TEST(EngineTest, ActiveLayerBlendModeEnablesFinalModeOnlyWhenNeeded) {
    test::TempDir dir;
    test::FakeBackend backend(0);
    const es_config cfg = makeConfig(256, 256);
    es_engine* e = es_engine_create(&cfg, &backend);
    ASSERT_NE(e, nullptr);
    ASSERT_EQ(es_gl_init(e), ES_OK);
    ASSERT_EQ(es_doc_open(e, dir.path().c_str()), ES_OK);

    // Calque du bas : rien avec quoi fusionner.
    ASSERT_EQ(es_layer_set_props(e, 1, 1.0f, ES_BLEND_MULTIPLY, 1, 0, 0), ES_OK);
    EXPECT_FALSE(backend.finalModeEnabled());

    const int upper = es_layer_add(e, 1);
    ASSERT_GT(upper, 1);
    ASSERT_EQ(es_layer_set_active(e, upper), ES_OK);
    EXPECT_FALSE(backend.finalModeEnabled());
    ASSERT_EQ(es_layer_set_props(e, upper, 1.0f, ES_BLEND_MULTIPLY, 1, 0, 0), ES_OK);
    EXPECT_TRUE(backend.finalModeEnabled());
    ASSERT_EQ(es_layer_set_props(e, upper, 1.0f, ES_BLEND_MULTIPLY, 0, 0, 0), ES_OK);
    EXPECT_FALSE(backend.finalModeEnabled());

    // Aperçu d'opacité parti de zéro : le mode final doit revenir avec le calque.
    ASSERT_EQ(es_layer_set_props(e, upper, 0.0f, ES_BLEND_MULTIPLY, 1, 0, 0), ES_OK);
    EXPECT_FALSE(backend.finalModeEnabled());
    ASSERT_EQ(es_layer_set_opacity_preview(e, upper, 0.5f), ES_OK);
    EXPECT_TRUE(backend.finalModeEnabled());

    ASSERT_EQ(es_doc_close(e), ES_OK);
    es_engine_destroy(e);
}

TEST(EngineTest, AllBlendModesAndMultiplyAboveActiveEnablesFinalMode) {
    test::TempDir dir;
    test::FakeBackend backend(0);
    const es_config cfg = makeConfig(256, 256);
    es_engine* e = es_engine_create(&cfg, &backend);
    ASSERT_NE(e, nullptr);
    ASSERT_EQ(es_gl_init(e), ES_OK);
    ASSERT_EQ(es_doc_open(e, dir.path().c_str()), ES_OK);

    // Calque 1 (bas) : trait gris moyen (0xFF808080) couvrant (80,80).
    drawSimpleStroke(e, ES_BRUSH_MARKER, 70.0f, 80.0f, 90.0f, 80.0f, 0xFF808080u, 18.0f, 1.0f, 1u, 0.0);
    const int layer2 = es_layer_add(e, 1);
    ASSERT_GT(layer2, 1);
    ASSERT_EQ(es_layer_set_active(e, layer2), ES_OK);
    // Calque 2 : trait bleu-orange (0xFFC04020) au même endroit.
    drawSimpleStroke(e, ES_BRUSH_MARKER, 70.0f, 80.0f, 90.0f, 80.0f, 0xFFC04020u, 18.0f, 1.0f, 2u, 200.0);

    const int layer3 = es_layer_add(e, 2);
    ASSERT_GT(layer3, 2);
    ASSERT_EQ(es_layer_set_active(e, layer3), ES_OK);

    // Vérifie chacun des 6 modes de fusion dans `below` au pixel (80, 80).
    // Base (128,128,128), Source (192,64,32) :
    // - Normal: (192, 64, 32)
    // - Multiply: (96, 32, 16)
    // - Screen: (224, 160, 144)
    // - Overlay (base ~0.502): ~ (192, 64, 32)
    // - Darken: (128, 64, 32)
    // - Lighten: (192, 128, 128)
    struct ExpectedBlend {
        int mode;
        std::uint8_t r, g, b;
    };
    const ExpectedBlend cases[] = {
        {ES_BLEND_NORMAL,   192, 64,  32},
        {ES_BLEND_MULTIPLY, 96,  32,  16},
        {ES_BLEND_SCREEN,   224, 160, 144},
        {ES_BLEND_OVERLAY,  192, 65,  33},
        {ES_BLEND_DARKEN,   128, 64,  32},
        {ES_BLEND_LIGHTEN,  192, 128, 128},
    };
    for (const auto& c : cases) {
        ASSERT_EQ(es_layer_set_props(e, layer2, 1.0f, c.mode, 1, 0, 0), ES_OK);
        const auto px = backend.readBelowPixel(80, 80);
        EXPECT_NEAR(px[0], c.r, 2) << "mode=" << c.mode;
        EXPECT_NEAR(px[1], c.g, 2) << "mode=" << c.mode;
        EXPECT_NEAR(px[2], c.b, 2) << "mode=" << c.mode;
        EXPECT_EQ(px[3], 255u) << "mode=" << c.mode;
    }

    // Repasse calque 2 en Multiply et active calque 1 : calque 2 est AU-DESSUS -> plus d'erreur, mode final !
    ASSERT_EQ(es_layer_set_props(e, layer2, 1.0f, ES_BLEND_MULTIPLY, 1, 0, 0), ES_OK);
    ASSERT_EQ(es_layer_set_active(e, 1), ES_OK);
    EXPECT_TRUE(backend.finalModeEnabled());

    const int beginBefore = backend.finalTileBeginCalls();
    const int applyBefore = backend.finalTileApplyCalls();
    const int endBefore = backend.finalTileEndCalls();

    es_render_full(e, kIdentityView);
    const auto beforeStrokeDisplay = backend.readDisplayPixel(80, 80);
    // Sur papier #F7F4EE, above_ (96, 32, 16) opaque s'affiche tel quel.
    EXPECT_NEAR(beforeStrokeDisplay[0], 96, 2);
    EXPECT_NEAR(beforeStrokeDisplay[1], 32, 2);
    EXPECT_NEAR(beforeStrokeDisplay[2], 16, 2);

    // Trait provisoire blanc sur calque 1 sous calque 2 (Multiply avec (192, 64, 32)) -> image finale = (192, 64, 32).
    const es_raw_sample s0 = makeRaw(70.0f, 80.0f, 400.0, 1.0f);
    ASSERT_EQ(es_stroke_begin(e, ES_BRUSH_MARKER, 18.0f, 0xFFFFFFFFu, 1.0f, 5u, kIdentityView, &s0), ES_OK);
    const es_raw_sample s1 = makeRaw(90.0f, 80.0f, 420.0, 1.0f);
    ASSERT_EQ(es_stroke_add(e, &s1, 1), ES_OK);
    const es_raw_sample s2 = makeRaw(110.0f, 80.0f, 440.0, 1.0f);
    ASSERT_EQ(es_stroke_add(e, &s2, 1), ES_OK);
    es_render_front(e, kIdentityView, nullptr, 0);

    EXPECT_GT(backend.finalTileBeginCalls(), beginBefore);
    EXPECT_GT(backend.finalTileApplyCalls(), applyBefore);
    EXPECT_GT(backend.finalTileEndCalls(), endBefore);

    const auto midStrokeDisplay = backend.readDisplayPixel(80, 80);
    EXPECT_NEAR(midStrokeDisplay[0], 192, 2);
    EXPECT_NEAR(midStrokeDisplay[1], 64, 2);
    EXPECT_NEAR(midStrokeDisplay[2], 32, 2);

    // Fin du trait : l'image finale reste exacte.
    ASSERT_EQ(es_stroke_end(e), ES_OK);
    es_render_full(e, kIdentityView);
    const auto endStrokeDisplay = backend.readDisplayPixel(80, 80);
    EXPECT_NEAR(endStrokeDisplay[0], 192, 2);
    EXPECT_NEAR(endStrokeDisplay[1], 64, 2);
    EXPECT_NEAR(endStrokeDisplay[2], 32, 2);

    // Un trait provisoire annulé en mode final restaure l'image finale précédente.
    const es_raw_sample c0 = makeRaw(200.0f, 200.0f, 500.0, 1.0f);
    ASSERT_EQ(es_stroke_begin(e, ES_BRUSH_MARKER, 12.0f, 0xFF0000FFu, 1.0f, 6u, kIdentityView, &c0), ES_OK);
    const es_raw_sample cMid = makeRaw(220.0f, 200.0f, 520.0, 1.0f);
    ASSERT_EQ(es_stroke_add(e, &cMid, 1), ES_OK);
    const es_raw_sample c2 = makeRaw(240.0f, 200.0f, 540.0, 1.0f);
    ASSERT_EQ(es_stroke_add(e, &c2, 1), ES_OK);
    es_render_front(e, kIdentityView, nullptr, 0);
    EXPECT_LT(backend.readDisplayPixel(205, 200)[0], 200u);
    ASSERT_EQ(es_stroke_cancel(e), ES_OK);
    es_render_full(e, kIdentityView);
    EXPECT_EQ(backend.readDisplayPixel(205, 200), (std::array<std::uint8_t, 4>{0xF7, 0xF4, 0xEE, 255}));

    // Repasser calque 2 en Normal désactive le mode final.
    ASSERT_EQ(es_layer_set_props(e, layer2, 1.0f, ES_BLEND_NORMAL, 1, 0, 0), ES_OK);
    EXPECT_FALSE(backend.finalModeEnabled());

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

TEST(EngineTest, AlphaLockPreservesAlphaOnActiveLayer) {
    test::TempDir dir;
    test::FakeBackend backend(0);
    const es_config cfg = makeConfig(256, 256);
    es_engine* e = es_engine_create(&cfg, &backend);
    ASSERT_NE(e, nullptr);
    ASSERT_EQ(es_gl_init(e), ES_OK);
    ASSERT_EQ(es_doc_open(e, dir.path().c_str()), ES_OK);

    // Trace un disque rouge à mi-opacité autour de (80, 80).
    drawSimpleStroke(e, ES_BRUSH_MARKER, 70.0f, 80.0f, 90.0f, 80.0f, 0xFFFF0000u, 14.0f, 0.5f, 1u, 0.0);
    const auto beforeTile = backend.readActiveTile(0, 0);
    const auto beforeCenter = backend.readActivePixel(80, 80);
    const auto beforeOutside = backend.readActivePixel(140, 80);
    ASSERT_GT(beforeCenter[3], 0u);
    ASSERT_LT(beforeCenter[3], 255u);
    ASSERT_EQ(beforeOutside[3], 0u);

    // Active le verrou alpha et peint en bleu en traversant le trait et le vide.
    ASSERT_EQ(es_layer_set_props(e, 1, 1.0f, ES_BLEND_NORMAL, 1, 1, 0), ES_OK);
    drawSimpleStroke(e, ES_BRUSH_MARKER, 60.0f, 80.0f, 150.0f, 80.0f, 0xFF0000FFu, 14.0f, 1.0f, 2u, 200.0);

    const auto afterTile = backend.readActiveTile(0, 0);
    // L'alpha de chaque pixel doit être strictement inchangé.
    for (std::size_t i = 3; i < afterTile.size(); i += 4) {
        EXPECT_EQ(afterTile[i], beforeTile[i]);
    }
    // Le centre peint change de couleur (bleu) tout en conservant son alpha.
    const auto afterCenter = backend.readActivePixel(80, 80);
    EXPECT_GT(afterCenter[2], afterCenter[0]);
    EXPECT_EQ(afterCenter[3], beforeCenter[3]);
    // Le vide traversé reste entièrement transparent.
    EXPECT_EQ(backend.readActivePixel(140, 80), (std::array<std::uint8_t, 4>{0, 0, 0, 0}));

    ASSERT_EQ(es_doc_close(e), ES_OK);
    es_engine_destroy(e);
}

TEST(EngineTest, ClippingMaskClipsCompositeAndActiveLayer) {
    test::TempDir dir;
    test::FakeBackend backend(0);
    const es_config cfg = makeConfig(256, 256);
    es_engine* e = es_engine_create(&cfg, &backend);
    ASSERT_NE(e, nullptr);
    ASSERT_EQ(es_gl_init(e), ES_OK);
    ASSERT_EQ(es_doc_open(e, dir.path().c_str()), ES_OK);

    // Calque 1 (base) : trait rouge opaque sur [40..100], transparent à 150.
    drawSimpleStroke(e, ES_BRUSH_MARKER, 40.0f, 80.0f, 100.0f, 80.0f, 0xFFFF0000u, 14.0f, 1.0f, 1u, 0.0);
    const int layer2 = es_layer_add(e, 1);
    ASSERT_GT(layer2, 1);
    ASSERT_EQ(es_layer_set_active(e, layer2), ES_OK);
    // Calque 2 : trait vert opaque de 40 à 180, écrêté sur le calque 1.
    drawSimpleStroke(e, ES_BRUSH_MARKER, 40.0f, 80.0f, 180.0f, 80.0f, 0xFF00FF00u, 14.0f, 1.0f, 2u, 200.0);
    ASSERT_EQ(es_layer_set_props(e, layer2, 1.0f, ES_BLEND_NORMAL, 1, 0, 1), ES_OK);

    // En tant que calque actif écrêté :
    EXPECT_TRUE(backend.activeClipped());
    es_render_full(e, kIdentityView);
    const auto insideClip = backend.readDisplayPixel(65, 80);
    const auto outsideClip = backend.readDisplayPixel(150, 80);
    // À (65, 80), la base est opaque -> le vert du calque 2 apparaît.
    EXPECT_EQ(insideClip, (std::array<std::uint8_t, 4>{0, 255, 0, 255}));
    // À (150, 80), la base est transparente -> rien ne s'affiche (couleur du papier #F7F4EE).
    EXPECT_EQ(outsideClip, (std::array<std::uint8_t, 4>{0xF7, 0xF4, 0xEE, 255}));

    // En tant que calque composite dans `below` (quand un calque 3 au-dessus est actif) :
    const int layer3 = es_layer_add(e, 2);
    ASSERT_EQ(es_layer_set_active(e, layer3), ES_OK);
    EXPECT_FALSE(backend.activeClipped());
    EXPECT_EQ(backend.readBelowPixel(65, 80), (std::array<std::uint8_t, 4>{0, 255, 0, 255}));
    EXPECT_EQ(backend.readBelowPixel(150, 80), (std::array<std::uint8_t, 4>{0, 0, 0, 0}));

    // En tant que calque écrêté AU-DESSUS du calque actif (calque 1 actif, mode final) :
    ASSERT_EQ(es_layer_set_active(e, 1), ES_OK);
    EXPECT_TRUE(backend.finalModeEnabled());
    es_render_full(e, kIdentityView);
    EXPECT_EQ(backend.readDisplayPixel(65, 80), (std::array<std::uint8_t, 4>{0, 255, 0, 255}));
    EXPECT_EQ(backend.readDisplayPixel(150, 80), (std::array<std::uint8_t, 4>{0xF7, 0xF4, 0xEE, 255}));

    ASSERT_EQ(es_doc_close(e), ES_OK);
    es_engine_destroy(e);
}

TEST(EngineTest, LayerCountGetMoveNameAndThumbnailAndPersistsAcrossReopen) {
    test::TempDir dir;
    {
        test::FakeBackend backend(0);
        const es_config cfg = makeConfig(512, 256);
        es_engine* e = es_engine_create(&cfg, &backend);
        ASSERT_NE(e, nullptr);
        ASSERT_EQ(es_gl_init(e), ES_OK);
        ASSERT_EQ(es_doc_open(e, dir.path().c_str()), ES_OK);

        EXPECT_EQ(es_layer_count(e), 1);
        ASSERT_EQ(es_layer_set_name(e, 1, "Croquis"), ES_OK);

        const int l2 = es_layer_add(e, 1);
        ASSERT_GT(l2, 1);
        ASSERT_EQ(es_layer_set_name(e, l2, "Couleur"), ES_OK);
        const int l3 = es_layer_add(e, 2);
        ASSERT_GT(l3, 2);
        ASSERT_EQ(es_layer_set_name(e, l3, "Lumière"), ES_OK);

        EXPECT_EQ(es_layer_count(e), 3);
        ASSERT_EQ(es_layer_move(e, l3, 0), ES_OK);

        es_layer_info info{};
        ASSERT_EQ(es_layer_get(e, 0, &info), ES_OK);
        EXPECT_EQ(info.id, l3);
        EXPECT_STREQ(info.name, "Lumière");
        ASSERT_EQ(es_layer_get(e, 1, &info), ES_OK);
        EXPECT_EQ(info.id, 1);
        EXPECT_STREQ(info.name, "Croquis");
        ASSERT_EQ(es_layer_get(e, 2, &info), ES_OK);
        EXPECT_EQ(info.id, l2);
        EXPECT_STREQ(info.name, "Couleur");

        // Dessine sur calque 1 puis extrait une miniature depuis le magasin (même après gl_release).
        ASSERT_EQ(es_layer_set_active(e, 1), ES_OK);
        drawSimpleStroke(e, ES_BRUSH_MARKER, 100.0f, 128.0f, 400.0f, 128.0f, 0xFFCC2211u, 16.0f, 1.0f, 9u, 0.0);
        es_gl_release(e);

        std::vector<std::uint8_t> thumb(64u * 64u * 4u, 0u);
        int tw = 0, th = 0;
        ASSERT_EQ(es_layer_thumbnail(e, 1, 64, thumb.data(), &tw, &th), ES_OK);
        EXPECT_EQ(tw, 64);
        EXPECT_EQ(th, 32);
        bool hasColored = false;
        for (int y = 0; y < th; ++y) {
            for (int x = 0; x < tw; ++x) {
                const std::size_t idx = (static_cast<std::size_t>(y) * tw + x) * 4u;
                if (thumb[idx + 3] > 0 && thumb[idx] > thumb[idx + 2]) {
                    hasColored = true;
                }
            }
        }
        EXPECT_TRUE(hasColored);

        ASSERT_EQ(es_doc_close(e), ES_OK);
        es_engine_destroy(e);
    }

    // Réouverture : les noms et l'ordre persistent via state.bin v2.
    {
        test::FakeBackend backend(0);
        const es_config cfg = makeConfig(512, 256);
        es_engine* e = es_engine_create(&cfg, &backend);
        ASSERT_EQ(es_doc_open(e, dir.path().c_str()), ES_OK);
        ASSERT_EQ(es_layer_count(e), 3);
        es_layer_info info{};
        ASSERT_EQ(es_layer_get(e, 0, &info), ES_OK);
        EXPECT_STREQ(info.name, "Lumière");
        ASSERT_EQ(es_layer_get(e, 1, &info), ES_OK);
        EXPECT_STREQ(info.name, "Croquis");
        ASSERT_EQ(es_layer_get(e, 2, &info), ES_OK);
        EXPECT_STREQ(info.name, "Couleur");
        ASSERT_EQ(es_doc_close(e), ES_OK);
        es_engine_destroy(e);
    }
}

TEST(EngineTest, SymmetryAllFourModesAndBrutalReplay) {
    const struct SymCase {
        int mode;
        int radialCount;
        std::vector<std::pair<int, int>> expectedPts;
    } symCases[] = {
        {ES_SYM_VERTICAL, 0, {{64, 64}, {192, 64}}},
        {ES_SYM_HORIZONTAL, 0, {{64, 64}, {64, 192}}},
        {ES_SYM_BOTH, 0, {{64, 64}, {192, 64}, {64, 192}, {192, 192}}},
        {ES_SYM_RADIAL, 6, {{64, 64}}}, // plus 5 copies tournées à 60° autour de (128,128)
    };

    for (const auto& sc : symCases) {
        test::TempDir dir;
        std::vector<std::uint8_t> crashTile;
        {
            test::FakeBackend backend(0);
            const es_config cfg = makeConfig(256, 256);
            es_engine* e = es_engine_create(&cfg, &backend);
            ASSERT_NE(e, nullptr);
            ASSERT_EQ(es_gl_init(e), ES_OK);
            ASSERT_EQ(es_doc_open(e, dir.path().c_str()), ES_OK);

            ASSERT_EQ(es_set_symmetry(e, sc.mode, 128.0f, 128.0f, sc.radialCount), ES_OK);

            // Vérifie aussi le rendu provisoire avant finish().
            const es_raw_sample s0 = makeRaw(64.0f, 64.0f, 0.0, 0.9f);
            ASSERT_EQ(es_stroke_begin(e, ES_BRUSH_MARKER, 8.0f, 0xFF11AA44u, 1.0f, 7u, kIdentityView, &s0), ES_OK);
            const es_raw_sample s1 = makeRaw(64.0f, 84.0f, 16.0, 0.9f);
            ASSERT_EQ(es_stroke_add(e, &s1, 1), ES_OK);
            es_render_front(e, kIdentityView, nullptr, 0);

            if (sc.mode == ES_SYM_RADIAL) {
                for (int k = 0; k < 6; ++k) {
                    const float theta = 2.0f * 3.14159265f * static_cast<float>(k) / 6.0f;
                    const float rx = 128.0f + (-64.0f) * std::cos(theta) - (-64.0f) * std::sin(theta);
                    const float ry = 128.0f + (-64.0f) * std::sin(theta) + (-64.0f) * std::cos(theta);
                    const auto px = backend.readDisplayPixel(
                        static_cast<int>(std::lround(rx)), static_cast<int>(std::lround(ry)));
                    EXPECT_GT(px[1], px[0]) << "branch=" << k;
                }
            } else {
                for (const auto& pt : sc.expectedPts) {
                    const auto px = backend.readDisplayPixel(pt.first, pt.second);
                    EXPECT_GT(px[1], px[0]) << "mode=" << sc.mode << " pt=" << pt.first << "," << pt.second;
                }
            }

            ASSERT_EQ(es_stroke_end(e), ES_OK);
            crashTile = backend.readActiveTile(0, 0);
            // Arrêt brutal sans checkpoint pour forcer le rejeu du journal.
            es_engine_destroy(e);
        }

        // Rejeu après arrêt brutal : les tuiles doivent être identiques bit pour bit.
        test::FakeBackend backendReplay(0);
        const es_config cfg = makeConfig(256, 256);
        es_engine* e2 = es_engine_create(&cfg, &backendReplay);
        ASSERT_EQ(es_gl_init(e2), ES_OK);
        ASSERT_EQ(es_doc_open(e2, dir.path().c_str()), ES_OK);
        EXPECT_EQ(fnv1a(backendReplay.readActiveTile(0, 0)), fnv1a(crashTile)) << "mode=" << sc.mode;
        ASSERT_EQ(es_doc_close(e2), ES_OK);
        es_engine_destroy(e2);
    }
}

TEST(EngineTest, QuickShapeStraightensLineAfterHoldAndReplaysIdentically) {
    test::TempDir dir;
    std::vector<std::uint8_t> liveTile;
    {
        test::FakeBackend backend(0);
        const es_config cfg = makeConfig(256, 256);
        es_engine* e = es_engine_create(&cfg, &backend);
        ASSERT_NE(e, nullptr);
        ASSERT_EQ(es_gl_init(e), ES_OK);
        ASSERT_EQ(es_doc_open(e, dir.path().c_str()), ES_OK);
        ASSERT_EQ(es_set_input_options(e, 0.0f, 1), ES_OK);

        // Trait presque droit de (20, 128) à (220, 128) avec léger arc/bruit de ±1 px.
        const es_raw_sample s0 = makeRaw(20.0f, 128.0f, 0.0, 0.8f);
        ASSERT_EQ(es_stroke_begin(e, ES_BRUSH_MARKER, 4.0f, 0xFF000000u, 1.0f, 11u, kIdentityView, &s0), ES_OK);
        std::vector<es_raw_sample> pts;
        for (int i = 1; i <= 20; ++i) {
            const float u = static_cast<float>(i) / 20.0f;
            const float x = 20.0f + u * 200.0f;
            const float y = 128.0f + 2.5f * std::sin(u * 3.14159265f); // déviation < 3,2 %
            pts.push_back(makeRaw(x, y, i * 10.0, 0.8f));
        }
        ASSERT_EQ(es_stroke_add(e, pts.data(), static_cast<int>(pts.size())), ES_OK);

        // Maintien immobile pendant 1 s (t = 200 + 1050 = 1250 ms).
        const es_raw_sample hold = makeRaw(220.0f, 128.0f, 1250.0, 0.8f);
        ASSERT_EQ(es_stroke_add(e, &hold, 1), ES_OK);
        ASSERT_EQ(es_stroke_end(e), ES_OK);

        // Sur la ligne droite (20, 128) -> (220, 128), le milieu (120, 128) doit être opaque.
        const auto midPx = backend.readActivePixel(120, 128);
        EXPECT_GT(midPx[3], 200u);
        // Au-dessus de la bosse initiale (120, 134), doit être transparent après redressement.
        const auto offPx = backend.readActivePixel(120, 135);
        EXPECT_EQ(offPx[3], 0u);

        liveTile = backend.readActiveTile(0, 0);
        // Arrêt brutal : rejoue STROKE_CANCEL + nouveau STROKE_BEGIN + STROKE_SAMPLES(QuickShape) + STROKE_END.
        es_engine_destroy(e);
    }

    test::FakeBackend backendReplay(0);
    const es_config cfg = makeConfig(256, 256);
    es_engine* e2 = es_engine_create(&cfg, &backendReplay);
    ASSERT_EQ(es_gl_init(e2), ES_OK);
    ASSERT_EQ(es_doc_open(e2, dir.path().c_str()), ES_OK);
    EXPECT_EQ(fnv1a(backendReplay.readActiveTile(0, 0)), fnv1a(liveTile));
    ASSERT_EQ(es_doc_close(e2), ES_OK);
    es_engine_destroy(e2);
}

TEST(EngineTest, QuickShapeFollowsFingerThenConstrainsAndReplaysFinalShape) {
    test::TempDir dir;
    std::vector<std::uint8_t> liveTile;
    {
        test::FakeBackend backend(0);
        const es_config cfg = makeConfig(256, 256);
        es_engine* e = es_engine_create(&cfg, &backend);
        ASSERT_NE(e, nullptr);
        ASSERT_EQ(es_gl_init(e), ES_OK);
        ASSERT_EQ(es_doc_open(e, dir.path().c_str()), ES_OK);
        ASSERT_EQ(es_set_input_options(e, 0.0f, 1), ES_OK);
        ASSERT_EQ(es_set_stabilization(e, 0.0f), ES_OK);
        EXPECT_EQ(es_set_stabilization(e, 1.5f), ES_ERR_ARGUMENT);
        EXPECT_EQ(es_stroke_constrain(e, 1), ES_ERR_STATE); // aucun trait en cours

        const es_raw_sample s0 = makeRaw(20.0f, 100.0f, 0.0, 0.8f);
        ASSERT_EQ(es_stroke_begin(e, ES_BRUSH_MARKER, 4.0f, 0xFF000000u, 1.0f, 11u, kIdentityView, &s0), ES_OK);
        std::vector<es_raw_sample> pts;
        for (int i = 1; i <= 20; ++i) {
            const float u = static_cast<float>(i) / 20.0f;
            pts.push_back(makeRaw(20.0f + u * 200.0f, 100.0f + 2.0f * std::sin(u * 3.14159265f), i * 10.0, 0.8f));
        }
        ASSERT_EQ(es_stroke_add(e, pts.data(), static_cast<int>(pts.size())), ES_OK);
        // Maintien : la ligne est redressée, puis le doigt descend : l'extrémité le suit.
        // (le doigt reste posé : la dalle continue d'envoyer des événements avec ±0,4 px de tremblement)
        for (int i = 1; i <= 130; ++i) {
            const es_raw_sample hold = makeRaw(220.0f + 0.4f * ((i % 2) ? 1.0f : -1.0f), 100.0f, 200.0 + i * 8.33, 0.8f);
            ASSERT_EQ(es_stroke_add(e, &hold, 1), ES_OK);
        }
        for (int i = 1; i <= 5; ++i) {
            const es_raw_sample drag = makeRaw(220.0f, 100.0f + 6.0f * i, 1350.0 + i * 8.33, 0.8f);
            ASSERT_EQ(es_stroke_add(e, &drag, 1), ES_OK);
        }
        // Second doigt : pas de 15° (atan(30/200) = 8,5° -> 15°).
        ASSERT_EQ(es_stroke_constrain(e, 1), ES_OK);
        ASSERT_EQ(es_stroke_end(e), ES_OK);
        // Forme finale : (20,100) -> 15° ; milieu à y = 100 + 100 tan 15° = 126,8 ; rien sur l'ancienne droite ni sur 8,5°.
        EXPECT_GT(backend.readActivePixel(120, 127)[3], 100u);
        EXPECT_EQ(backend.readActivePixel(120, 100)[3], 0u);
        EXPECT_EQ(backend.readActivePixel(120, 115)[3], 0u);
        liveTile = backend.readActiveTile(0, 0);
        es_engine_destroy(e);
    }
    test::FakeBackend backendReplay(0);
    const es_config cfg = makeConfig(256, 256);
    es_engine* e2 = es_engine_create(&cfg, &backendReplay);
    ASSERT_EQ(es_gl_init(e2), ES_OK);
    ASSERT_EQ(es_doc_open(e2, dir.path().c_str()), ES_OK);
    EXPECT_EQ(fnv1a(backendReplay.readActiveTile(0, 0)), fnv1a(liveTile));
    ASSERT_EQ(es_doc_close(e2), ES_OK);
    es_engine_destroy(e2);
}

TEST(EngineTest, LiveFrontRenderReachesFingerBeforeStrokeEnd) {
    test::TempDir dir;
    test::FakeBackend backend(0);
    const es_config cfg = makeConfig(256, 256);
    es_engine* e = es_engine_create(&cfg, &backend);
    ASSERT_NE(e, nullptr);
    ASSERT_EQ(es_gl_init(e), ES_OK);
    ASSERT_EQ(es_doc_open(e, dir.path().c_str()), ES_OK);
    ASSERT_EQ(es_set_input_options(e, 0.0f, 0), ES_OK);
    ASSERT_EQ(es_set_stabilization(e, 0.0f), ES_OK);
    es_render_full(e, kIdentityView); // initialise l'affichage de test (papier partout)

    const es_raw_sample s0 = makeRaw(20.0f, 128.0f, 0.0, 0.8f);
    ASSERT_EQ(es_stroke_begin(e, ES_BRUSH_MARKER, 5.0f, 0xFF000000u, 1.0f, 3u, kIdentityView, &s0), ES_OK);
    // Trait rapide (~0,6 px/ms), aucune prédiction : le trait affiché doit aller jusqu'au doigt.
    for (int i = 1; i <= 30; ++i) {
        const float x = 20.0f + 5.0f * static_cast<float>(i);
        const es_raw_sample s = makeRaw(x, 128.0f, i * 8.33, 0.8f);
        ASSERT_EQ(es_stroke_add(e, &s, 1), ES_OK);
        es_render_front(e, kIdentityView, nullptr, 0);
        if (i >= 5) {
            // Plus loin point encré à l'écran (tampons déjà posés ou queue vive d'écran), avant es_stroke_end.
            float front = 0.0f;
            for (int px = 0; px < 256; ++px) {
                if (backend.readDisplayPixel(px, 128)[0] < 120u) {
                    front = std::max(front, static_cast<float>(px));
                }
            }
            for (const Dab& d : backend.lastScreenOnlyDabs()) {
                front = std::max(front, d.x);
            }
            EXPECT_GE(front, x - 4.5f) << "i=" << i; // zone morte (1,5 px) + 2 px + pas de tampon
        }
    }
    ASSERT_EQ(es_stroke_end(e), ES_OK);
    es_engine_destroy(e);
}

TEST(EngineTest, QuickShapeStateAndLiveEditUpdateDisplayBeforeEnd) {
    test::TempDir dir;
    test::FakeBackend backend(0);
    const es_config cfg = makeConfig(256, 256);
    es_engine* e = es_engine_create(&cfg, &backend);
    ASSERT_NE(e, nullptr);
    ASSERT_EQ(es_gl_init(e), ES_OK);
    ASSERT_EQ(es_doc_open(e, dir.path().c_str()), ES_OK);
    ASSERT_EQ(es_set_input_options(e, 0.0f, 1), ES_OK);
    ASSERT_EQ(es_set_stabilization(e, 0.0f), ES_OK);
    EXPECT_EQ(es_stroke_shape_state(e), 0);
    EXPECT_EQ(es_stroke_shape_state(nullptr), 0);

    // 1. Gribouillis : jamais de forme, même après 1,3 s d'immobilité.
    {
        const es_raw_sample g0 = makeRaw(40.0f, 60.0f, 0.0, 0.8f);
        ASSERT_EQ(es_stroke_begin(e, ES_BRUSH_MARKER, 4.0f, 0xFF000000u, 1.0f, 8u, kIdentityView, &g0), ES_OK);
        for (int i = 1; i <= 24; ++i) {
            const float x = 40.0f + 8.0f * static_cast<float>(i % 6);
            const float y = 60.0f + 11.0f * static_cast<float>((i * 7) % 5);
            const es_raw_sample g = makeRaw(x, y, i * 10.0, 0.8f);
            ASSERT_EQ(es_stroke_add(e, &g, 1), ES_OK);
        }
        for (int i = 1; i <= 130; ++i) {
            const es_raw_sample h = makeRaw(40.0f, 60.0f, 240.0 + i * 8.33, 0.8f);
            ASSERT_EQ(es_stroke_add(e, &h, 1), ES_OK);
        }
        EXPECT_EQ(es_stroke_shape_state(e), 0);
        ASSERT_EQ(es_stroke_cancel(e), ES_OK);
        EXPECT_EQ(es_stroke_shape_state(e), 0);
    }

    // 2. Ligne : pas de forme avant 1 s, forme active dès 1 s.
    const es_raw_sample s0 = makeRaw(20.0f, 128.0f, 0.0, 0.8f);
    ASSERT_EQ(es_stroke_begin(e, ES_BRUSH_MARKER, 4.0f, 0xFF000000u, 1.0f, 9u, kIdentityView, &s0), ES_OK);
    for (int i = 1; i <= 20; ++i) {
        const float u = static_cast<float>(i) / 20.0f;
        const es_raw_sample s = makeRaw(20.0f + u * 200.0f, 128.0f + 2.5f * std::sin(u * 3.14159265f), i * 10.0, 0.8f);
        ASSERT_EQ(es_stroke_add(e, &s, 1), ES_OK);
    }
    for (int i = 1; i <= 100; ++i) { // jusqu'à t = 200 + 833 = 1033 ms de tremblement ±0,4 px
        const es_raw_sample h = makeRaw(220.0f + 0.4f * ((i % 2) ? 1.0f : -1.0f), 128.0f, 200.0 + i * 8.33, 0.8f);
        ASSERT_EQ(es_stroke_add(e, &h, 1), ES_OK);
        if (i <= 40) {
            EXPECT_EQ(es_stroke_shape_state(e), 0) << "i=" << i; // < 0,5 s d'immobilité
        }
    }
    for (int i = 101; i <= 140; ++i) {
        const es_raw_sample h = makeRaw(220.0f + 0.4f * ((i % 2) ? 1.0f : -1.0f), 128.0f, 200.0 + i * 8.33, 0.8f);
        ASSERT_EQ(es_stroke_add(e, &h, 1), ES_OK);
    }
    ASSERT_EQ(es_stroke_shape_state(e), 1);
    es_render_full(e, kIdentityView); // initialise l'affichage de test (papier partout)
    es_render_front(e, kIdentityView, nullptr, 0);
    EXPECT_LT(backend.readDisplayPixel(120, 128)[0], 120u);  // ligne droite affichée
    EXPECT_GT(backend.readDisplayPixel(120, 150)[0], 200u);  // rien à l'endroit futur

    // 3. Le doigt descend, l'extrémité suit : l'écran change avant le lever.
    for (int i = 1; i <= 8; ++i) {
        const es_raw_sample d = makeRaw(220.0f, 128.0f + 5.0f * static_cast<float>(i), 1400.0 + i * 8.33, 0.8f);
        ASSERT_EQ(es_stroke_add(e, &d, 1), ES_OK);
        es_render_front(e, kIdentityView, nullptr, 0);
    }
    EXPECT_EQ(es_stroke_shape_state(e), 1);
    // Ligne (20,128) -> (220,168) : milieu à y = 148 ; l'ancienne droite à y = 128 est effacée.
    EXPECT_LT(backend.readDisplayPixel(120, 148)[0], 120u);
    EXPECT_GT(backend.readDisplayPixel(120, 128)[0], 200u);
    ASSERT_EQ(es_stroke_end(e), ES_OK);
    EXPECT_EQ(es_stroke_shape_state(e), 0);
    es_engine_destroy(e);
}

TEST(EngineTest, SmudgeMovesColorAndCancelRestoresExactTiles) {
    test::TempDir dir;
    test::FakeBackend backend(0);
    const es_config cfg = makeConfig(256, 256);
    es_engine* e = es_engine_create(&cfg, &backend);
    ASSERT_NE(e, nullptr);
    ASSERT_EQ(es_gl_init(e), ES_OK);
    ASSERT_EQ(es_doc_open(e, dir.path().c_str()), ES_OK);

    // Peint une tache bleue à gauche (40..68, 128), totalement transparente à (86, 128).
    drawSimpleStroke(e, ES_BRUSH_MARKER, 40.0f, 128.0f, 68.0f, 128.0f, 0xFF0000FFu, 14.0f, 1.0f, 1u, 0.0);
    const auto beforeTile = backend.readActiveTile(0, 0);
    ASSERT_EQ(backend.readActivePixel(86, 128)[3], 0u);

    // 1. Trait d'estompe annulé : déplace temporairement la couleur puis l'annulation restaure les tuiles exactes.
    {
        const es_raw_sample s0 = makeRaw(55.0f, 128.0f, 200.0, 0.9f);
        ASSERT_EQ(es_stroke_begin(e, ES_BRUSH_SMUDGE, 16.0f, 0xFF000000u, 1.0f, 2u, kIdentityView, &s0), ES_OK);
        std::vector<es_raw_sample> pts;
        for (int i = 1; i <= 20; ++i) {
            pts.push_back(makeRaw(55.0f + i * 3.0f, 128.0f, 200.0 + i * 10.0, 0.9f));
        }
        ASSERT_EQ(es_stroke_add(e, pts.data(), static_cast<int>(pts.size())), ES_OK);
        EXPECT_GT(backend.stampDirectCalls(), 0);
        // De la couleur bleue a été entraînée vers (86, 128).
        EXPECT_GT(backend.readActivePixel(86, 128)[2], 0u);

        ASSERT_EQ(es_stroke_cancel(e), ES_OK);
        EXPECT_EQ(fnv1a(backend.readActiveTile(0, 0)), fnv1a(beforeTile));
    }

    // 2. Trait d'estompe validé : persiste dans le magasin et peut être annulé par Undo.
    {
        const es_raw_sample s0 = makeRaw(55.0f, 128.0f, 500.0, 0.9f);
        ASSERT_EQ(es_stroke_begin(e, ES_BRUSH_SMUDGE, 16.0f, 0xFF000000u, 1.0f, 3u, kIdentityView, &s0), ES_OK);
        std::vector<es_raw_sample> pts;
        for (int i = 1; i <= 20; ++i) {
            pts.push_back(makeRaw(55.0f + i * 3.0f, 128.0f, 500.0 + i * 10.0, 0.9f));
        }
        ASSERT_EQ(es_stroke_add(e, pts.data(), static_cast<int>(pts.size())), ES_OK);
        ASSERT_EQ(es_stroke_end(e), ES_OK);
        EXPECT_GT(backend.readActivePixel(86, 128)[2], 0u);

        EXPECT_EQ(es_undo(e), 1);
        EXPECT_EQ(fnv1a(backend.readActiveTile(0, 0)), fnv1a(beforeTile));
    }

    ASSERT_EQ(es_doc_close(e), ES_OK);
    es_engine_destroy(e);
}

TEST(EngineTest, SmudgePickupControlsTransferAndReplays) {
    auto run = [](float pickup) {
        test::TempDir dir;
        test::FakeBackend backend(0);
        const es_config cfg = makeConfig(256, 256);
        es_engine* e = es_engine_create(&cfg, &backend);
        EXPECT_NE(e, nullptr);
        EXPECT_EQ(es_gl_init(e), ES_OK);
        EXPECT_EQ(es_doc_open(e, dir.path().c_str()), ES_OK);
        drawSimpleStroke(e, ES_BRUSH_MARKER, 40.f, 128.f, 68.f, 128.f, 0xFF0000FFu, 14.f, 1.f, 1u, 0.0);
        const auto first = makeRaw(55.f, 128.f, 500.0, 0.9f);
        EXPECT_EQ(es_stroke_begin_wet(e, ES_BRUSH_SMUDGE, 16.f, 0xFF000000u, 1.f,
                                      3u, kIdentityView, &first, nullptr, pickup), ES_OK);
        for (int i = 1; i <= 20; ++i) {
            const auto next = makeRaw(55.f + i * 3.f, 128.f, 500.0 + i * 10.0, 0.9f);
            EXPECT_EQ(es_stroke_add(e, &next, 1), ES_OK);
        }
        EXPECT_EQ(es_stroke_end(e), ES_OK);
        const auto tile = backend.readActiveTile(0, 0);
        const auto blue = backend.readActivePixel(86, 128)[2];
        EXPECT_EQ(es_undo(e), 1);
        EXPECT_EQ(es_redo(e), 1);
        EXPECT_EQ(backend.readActiveTile(0, 0), tile);
        EXPECT_EQ(es_doc_close(e), ES_OK);
        es_engine_destroy(e);
        return blue;
    };
    EXPECT_LT(run(0.25f), run(0.95f));
}

TEST(EngineTest, PresentOptionsReappliedAfterGlInitAndNewBrushesAccepted) {
    test::TempDir dir;
    test::FakeBackend backend(0);
    const es_config cfg = makeConfig(256, 256);
    es_engine* e = es_engine_create(&cfg, &backend);
    ASSERT_NE(e, nullptr);

    ASSERT_EQ(es_set_present_options(e, 0xFFEDE8D8u, 0.08f, 1, ES_GRID_DOTS, 32.0f, 0x44112233u), ES_OK);
    ASSERT_EQ(es_gl_init(e), ES_OK);
    EXPECT_EQ(backend.presentOptions().paperColor, 0xFFEDE8D8u);
    EXPECT_FLOAT_EQ(backend.presentOptions().paperGrain, 0.08f);
    EXPECT_TRUE(backend.presentOptions().grayscale);
    EXPECT_EQ(backend.presentOptions().grid, GridType::Dots);
    EXPECT_FLOAT_EQ(backend.presentOptions().gridSpacing, 32.0f);
    EXPECT_EQ(backend.presentOptions().gridColor, 0x44112233u);

    ASSERT_EQ(es_doc_open(e, dir.path().c_str()), ES_OK);
    drawSimpleStroke(e, ES_BRUSH_SOFT, 20.0f, 40.0f, 80.0f, 40.0f, 0xFF336699u, 10.0f, 1.0f, 1u, 0.0);
    drawSimpleStroke(e, ES_BRUSH_WATERCOLOR, 20.0f, 80.0f, 80.0f, 80.0f, 0xFFDDCC11u, 10.0f, 1.0f, 2u, 200.0);

    // Corde tirée : avec 20 dp (= 30 px), un déplacement de 10 px n'avance pas le trait au-delà du point de départ.
    ASSERT_EQ(es_set_input_options(e, 20.0f, 0), ES_OK);
    const es_raw_sample sp0 = makeRaw(150.0f, 150.0f, 400.0, 0.8f);
    ASSERT_EQ(es_stroke_begin(e, ES_BRUSH_MARKER, 4.0f, 0xFF000000u, 1.0f, 3u, kIdentityView, &sp0), ES_OK);
    const es_raw_sample sp1 = makeRaw(162.0f, 150.0f, 416.0, 0.8f);
    ASSERT_EQ(es_stroke_add(e, &sp1, 1), ES_OK);
    ASSERT_EQ(es_stroke_end(e), ES_OK);
    EXPECT_EQ(backend.readActivePixel(162, 150)[3], 0u);

    // Cycle release -> init : les options d'affichage doivent être ré-appliquées.
    es_gl_release(e);
    const int callsBefore = backend.setPresentOptionsCalls();
    ASSERT_EQ(es_gl_init(e), ES_OK);
    EXPECT_GT(backend.setPresentOptionsCalls(), callsBefore);
    EXPECT_TRUE(backend.presentOptions().grayscale);
    EXPECT_EQ(backend.presentOptions().grid, GridType::Dots);

    ASSERT_EQ(es_doc_close(e), ES_OK);
    es_engine_destroy(e);
}

TEST(EngineTest, RenderFrontPredictionWithStabilizationPreservesReplayParity) {
    test::TempDir dir;
    const es_config cfg = makeConfig(256, 256);
    test::FakeBackend backend(0);
    es_engine* e = es_engine_create(&cfg, &backend);
    ASSERT_NE(e, nullptr);
    ASSERT_EQ(es_doc_open(e, dir.path().c_str()), ES_OK);
    ASSERT_EQ(es_gl_init(e), ES_OK);
    ASSERT_EQ(es_set_stabilization(e, 0.6f), ES_OK);

    const es_raw_sample s0 = makeRaw(20.0f, 30.0f, 0.0, -1.0f);
    ASSERT_EQ(es_stroke_begin(e, ES_BRUSH_PENCIL, 6.0f, 0xFF1E1E20u, 0.95f, 42u, kIdentityView, &s0), ES_OK);
    bool sawPreview = false;
    for (int i = 1; i <= 15; ++i) {
        const double t = static_cast<double>(i) * 8.0;
        const es_raw_sample s = makeRaw(20.0f + static_cast<float>(i) * 9.0f,
                                        30.0f + static_cast<float>(i) * 4.0f,
                                        t, -1.0f);
        ASSERT_EQ(es_stroke_add(e, &s, 1), ES_OK);
        const es_raw_sample pred[2] = {
            makeRaw(s.sx + 8.0f, s.sy + 3.0f, t + 6.0, -1.0f),
            makeRaw(s.sx + 18.0f, s.sy + 7.0f, t + 14.0, -1.0f),
        };
        float tip[2] = {};
        const int tipAvailable = es_render_front_with_tip(e, kIdentityView, pred, 2, tip);
        if (!backend.lastScreenOnlyDabs().empty()) {
            EXPECT_EQ(tipAvailable, 1);
            EXPECT_FLOAT_EQ(tip[0], backend.lastScreenOnlyDabs().back().x);
            EXPECT_FLOAT_EQ(tip[1], backend.lastScreenOnlyDabs().back().y);
            sawPreview = true;
        }
    }
    EXPECT_TRUE(sawPreview);
    ASSERT_EQ(es_stroke_end(e), ES_OK);
    float inactiveTip[2] = {};
    EXPECT_EQ(es_render_front_with_tip(e, kIdentityView, nullptr, 0, inactiveTip), 0);
    ASSERT_EQ(es_doc_checkpoint(e), ES_OK);

    const std::vector<std::uint8_t> liveTile = backend.readActiveTile(0, 0);
    ASSERT_EQ(es_doc_close(e), ES_OK);
    es_engine_destroy(e);

    // Rejeu depuis le disque : les pixels doivent être strictement identiques malgré renderFront + prédiction.
    test::FakeBackend replayBackend(0);
    es_engine* e2 = es_engine_create(&cfg, &replayBackend);
    ASSERT_NE(e2, nullptr);
    ASSERT_EQ(es_doc_open(e2, dir.path().c_str()), ES_OK);
    ASSERT_EQ(es_gl_init(e2), ES_OK);
    EXPECT_EQ(replayBackend.readActiveTile(0, 0), liveTile);
    ASSERT_EQ(es_doc_close(e2), ES_OK);
    es_engine_destroy(e2);
}

TEST(EngineTest, RenderFrontFallsBackToLiveTailWhenPredictionProducesNothing) {
    test::TempDir dir;
    const es_config cfg = makeConfig(256, 256);
    test::FakeBackend backend(0);
    es_engine* e = es_engine_create(&cfg, &backend);
    ASSERT_NE(e, nullptr);
    ASSERT_EQ(es_doc_open(e, dir.path().c_str()), ES_OK);
    ASSERT_EQ(es_gl_init(e), ES_OK);

    const es_raw_sample s0 = makeRaw(20.0f, 30.0f, 0.0, -1.0f);
    ASSERT_EQ(es_stroke_begin(e, ES_BRUSH_PENCIL, 6.0f, 0xFF1E1E20u, 0.95f, 42u, kIdentityView, &s0), ES_OK);
    const es_raw_sample pts[3] = {
        makeRaw(40.0f, 30.0f, 8.0, -1.0f),
        makeRaw(60.0f, 30.0f, 16.0, -1.0f),
        makeRaw(80.0f, 30.0f, 24.0, -1.0f),
    };
    ASSERT_EQ(es_stroke_add(e, pts, 3), ES_OK);

    // Sans prédiction : la queue vive produit des tampons écran jusqu'au doigt.
    es_render_front(e, kIdentityView, nullptr, 0);
    const int tailWithoutPred = backend.lastScreenOnlyCount();
    ASSERT_GT(tailWithoutPred, 0);

    // Avec un échantillon prédit ignoré par InputStage (horodatage dépassé) : la queue vive doit rester dessinée.
    const es_raw_sample stalePred = makeRaw(85.0f, 30.0f, 20.0, -1.0f);
    es_render_front(e, kIdentityView, &stalePred, 1);
    EXPECT_GE(backend.lastScreenOnlyCount(), tailWithoutPred);

    ASSERT_EQ(es_stroke_end(e), ES_OK);
    ASSERT_EQ(es_doc_close(e), ES_OK);
    es_engine_destroy(e);
}

} // namespace

struct EngineTileableTestAccess {
    static CanvasRect computeBounds(const Engine& eng, const Dab* dabs, int n, int mode) {
        return eng.computeDabBoundsForMode(dabs, n, mode);
    }
    static void touchedTiles(const std::vector<Dab>& dabs, std::uint32_t w, std::uint32_t h,
                             std::vector<std::uint32_t>& out, int mode) {
        Engine::collectTouchedTiles(dabs, w, h, out, mode);
    }
};

namespace {

class TileModeTrackingBackend final : public test::FakeBackend {
public:
    using test::FakeBackend::FakeBackend;
    void setTileableMode(int mode) noexcept override {
        lastMode = mode;
        test::FakeBackend::setTileablePreview(mode != 0);
    }
    int tileableMode() const noexcept override { return lastMode; }
    int lastMode = 0;
};

TEST(EngineTest, TileableModesWrapDabBoundsAndTilesPerAxis) {
    test::TempDir dir;
    const es_config cfg = makeConfig(300, 200);
    TileModeTrackingBackend backend(0);
    Engine eng(cfg, &backend);
    ASSERT_EQ(eng.glInit(), ES_OK);
    ASSERT_EQ(eng.openDocument(dir.path().c_str()), ES_OK);

    // 1) Dab négatif en X mais dans [0, H) en Y : x = [-15..-5], y = [95..105].
    const Dab leftOut{-10.0f, 100.0f, 5.0f, 1.0f, 0.0f, 1.0f};
    EXPECT_TRUE(EngineTileableTestAccess::computeBounds(eng, &leftOut, 1, 0).empty());
    EXPECT_FALSE(EngineTileableTestAccess::computeBounds(eng, &leftOut, 1, 1).empty());
    EXPECT_FALSE(EngineTileableTestAccess::computeBounds(eng, &leftOut, 1, 2).empty());
    EXPECT_TRUE(EngineTileableTestAccess::computeBounds(eng, &leftOut, 1, 3).empty());

    // 2) Dab négatif en Y mais dans [0, W) en X : x = [95..105], y = [-15..-5].
    const Dab topOut{100.0f, -10.0f, 5.0f, 1.0f, 0.0f, 1.0f};
    EXPECT_TRUE(EngineTileableTestAccess::computeBounds(eng, &topOut, 1, 0).empty());
    EXPECT_FALSE(EngineTileableTestAccess::computeBounds(eng, &topOut, 1, 1).empty());
    EXPECT_TRUE(EngineTileableTestAccess::computeBounds(eng, &topOut, 1, 2).empty());
    EXPECT_FALSE(EngineTileableTestAccess::computeBounds(eng, &topOut, 1, 3).empty());

    // 3) Tuiles touchées pour leftOut en mode 2 (X seul -> tuile tx=1, ty=0 sur toile 300x200) vs mode 3 (vide).
    std::vector<std::uint32_t> tilesX, tilesY;
    EngineTileableTestAccess::touchedTiles({leftOut}, 300, 200, tilesX, 2);
    EngineTileableTestAccess::touchedTiles({leftOut}, 300, 200, tilesY, 3);
    ASSERT_EQ(tilesX.size(), 1u);
    EXPECT_EQ(tilesX[0], (0u << 16) | 1u);
    EXPECT_TRUE(tilesY.empty());

    // 4) Mode transmis au backend en direct et au rejeu.
    ASSERT_EQ(eng.setTileablePreview(2), ES_OK);
    const es_raw_sample s0 = makeRaw(20.0f, 30.0f, 0.0, 0.8f);
    ASSERT_EQ(eng.beginStroke(ES_BRUSH_PEN, 6.0f, 0xFF000000u, 1.0f, 1u, kIdentityView, &s0), ES_OK);
    EXPECT_EQ(backend.lastMode, 2);
    ASSERT_EQ(eng.endStroke(), ES_OK);
    ASSERT_EQ(eng.closeDocument(), ES_OK);

    TileModeTrackingBackend replayBackend(0);
    Engine eng2(cfg, &replayBackend);
    ASSERT_EQ(eng2.glInit(), ES_OK);
    ASSERT_EQ(eng2.openDocument(dir.path().c_str()), ES_OK);
    EXPECT_EQ(replayBackend.lastMode, 0);   // restauré après le rejeu du trait
    ASSERT_EQ(eng2.closeDocument(), ES_OK);
}

// Identifiant du sommet de l'historique : ce que l'appli compare pour ne défaire que sa propre étape (ColorDrop).
struct TopStepDoc {
    test::TempDir dir;
    test::FakeBackend backend;
    es_engine* e = nullptr;

    explicit TopStepDoc(int latency = 0, std::uint32_t gpuTiles = 0u) : backend(latency) {
        const es_config cfg = makeConfig(512, 512);
        e = es_engine_create(&cfg, &backend);
        const es_perf_profile prof = gpuProfile(gpuTiles);
        EXPECT_EQ(es_set_perf_profile(e, &prof), ES_OK);
        EXPECT_EQ(es_gl_init(e), ES_OK);
        EXPECT_EQ(es_doc_open(e, dir.path().c_str()), ES_OK);
    }
    ~TopStepDoc() {
        es_doc_close(e);
        es_engine_destroy(e);
    }
    std::int64_t top() { return es_history_top_id(e); }
    int fill(float x, float y, std::uint32_t argb = 0xFF2266AAu, int gapPx = 0) {
        return es_fill(e, x, y, argb, 0.1f, gapPx, 0);
    }
};

TEST(HistoryTopTest, EmptyHistoryIsZeroAndUndoRevealsThePreviousStep) {
    TopStepDoc d;
    EXPECT_EQ(d.top(), 0);
    ASSERT_EQ(d.fill(100, 100), ES_OK);
    const std::int64_t first = d.top();
    EXPECT_GT(first, 0);
    ASSERT_EQ(d.fill(100, 100, 0xFFAA0000u), ES_OK);
    EXPECT_NE(d.top(), first);
    ASSERT_EQ(es_undo(d.e), 1);
    EXPECT_EQ(d.top(), first);
    ASSERT_EQ(es_undo(d.e), 1);
    EXPECT_EQ(d.top(), 0);
}

// Le contrat utile à l'appli, quel que soit le choix du moteur d'empiler ou non une étape sans effet : si le sommet
// change, un seul undo ramène à l'ancien sommet ; sinon rien n'a été ajouté.
void expectTopTracksSteps(TopStepDoc& d, int (*op)(TopStepDoc&)) {
    const std::int64_t before = d.top();
    ASSERT_EQ(op(d), ES_OK);
    if (d.top() != before) {
        ASSERT_EQ(es_undo(d.e), 1);
        EXPECT_EQ(d.top(), before);
    }
}

TEST(HistoryTopTest, SameColorAgainIsItsOwnStep) {
    TopStepDoc d;
    ASSERT_EQ(d.fill(100, 100), ES_OK);
    const std::int64_t first = d.top();
    ASSERT_EQ(d.fill(100, 100), ES_OK);
    EXPECT_NE(d.top(), first);
    ASSERT_EQ(es_undo(d.e), 1);
    EXPECT_EQ(d.top(), first);
}

TEST(HistoryTopTest, GapAndOutsideSelectionKeepTheTopWhenNothingIsAdded) {
    TopStepDoc d;
    drawSimpleStroke(d.e, ES_BRUSH_PEN, 100.0f, 20.0f, 100.0f, 490.0f, 0xFF000000u, 4.0f);
    drawSimpleStroke(d.e, ES_BRUSH_PEN, 110.0f, 20.0f, 110.0f, 490.0f, 0xFF000000u, 4.0f);
    expectTopTracksSteps(d, [](TopStepDoc& doc) { return doc.fill(105, 250, 0xFF2266AAu, 32); });

    const float square[8] = {300, 300, 400, 300, 400, 400, 300, 400};
    ASSERT_EQ(es_selection_lasso(d.e, square, 4, 0), ES_OK);
    // Mur à x = 200 : la zone partie de la graine ne touche pas la sélection, rien n'est écrit.
    drawSimpleStroke(d.e, ES_BRUSH_PEN, 200.0f, -60.0f, 200.0f, 570.0f, 0xFF000000u, 12.0f);
    const std::int64_t before = d.top();
    ASSERT_EQ(d.fill(30, 30), ES_OK);
    EXPECT_EQ(d.top(), before);
}

TEST(HistoryTopTest, FillHiddenByLayerOrGroupMaskStillChangesTheTop) {
    TopStepDoc d;
    ASSERT_EQ(es_layer_mask_add(d.e, 1, ES_MASK_HIDE_ALL), ES_OK);
    std::int64_t before = d.top();
    ASSERT_EQ(d.fill(100, 100), ES_OK);
    EXPECT_NE(d.top(), before);

    const int group = es_group_add(d.e, 0, -1);
    ASSERT_GT(group, 0);
    ASSERT_EQ(es_layer_reparent(d.e, 1, group, -1), ES_OK);
    ASSERT_EQ(es_layer_mask_add(d.e, group, ES_MASK_HIDE_ALL), ES_OK);
    before = d.top();
    ASSERT_EQ(d.fill(100, 100, 0xFFAA0000u), ES_OK);
    EXPECT_NE(d.top(), before);
}

// Étape encore en relecture ou gardée sur le GPU : déjà au sommet, avec le même identifiant une fois rangée.
TEST(HistoryTopTest, PendingAndGpuStepsKeepTheirIdWithoutForcingReadbacks) {
    for (const std::uint32_t gpuTiles : {0u, 64u}) {
        TopStepDoc d(3, gpuTiles);
        drawSimpleStroke(d.e, ES_BRUSH_PEN, 20.0f, 20.0f, 490.0f, 490.0f, 0xFF224466u, 12.0f);
        const int reads = d.backend.requestReadbackCalls();
        const std::int64_t first = d.top();
        EXPECT_GT(first, 0) << "atlas " << gpuTiles;
        drawSimpleStroke(d.e, ES_BRUSH_PEN, 490.0f, 20.0f, 20.0f, 490.0f, 0xFFAA3311u, 12.0f);
        const std::int64_t second = d.top();
        EXPECT_NE(second, first);
        if (gpuTiles == 0u) {
            EXPECT_GT(d.backend.requestReadbackCalls(), reads);
        }
        const int readsAfter = d.backend.requestReadbackCalls();
        EXPECT_EQ(d.top(), second);
        EXPECT_EQ(d.backend.requestReadbackCalls(), readsAfter);
        ASSERT_EQ(es_undo(d.e), 1);
        EXPECT_EQ(d.top(), first) << "atlas " << gpuTiles;
    }
}

} // namespace
} // namespace esquisse
