// Travail de fond (es_idle), relève bornée pendant le dessin et écritures asynchrones (tâche P1).
#include <gtest/gtest.h>

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <future>
#include <random>
#include <vector>

#include "../doc/test_temp_dir.hpp"
#include "FakeBackend.hpp"
#include "core/Engine.hpp"
#include "esquisse_engine.h"

namespace esquisse {
namespace {

constexpr float kView[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};

es_config perfConfig() {
    es_config cfg{};
    cfg.budget_bytes = 32u * 1024u * 1024u;
    cfg.canvas_w = 768;
    cfg.canvas_h = 768;
    cfg.dp_per_px = 1.5f;
    return cfg;
}

es_raw_sample rawAt(float x, float y, double t) {
    es_raw_sample s{};
    s.sx = x;
    s.sy = y;
    s.t_ms = t;
    s.pressure = 0.7f;
    s.touch_major = -1.0f;
    return s;
}

// Trait large en diagonale : touche une dizaine de tuiles.
void bigStroke(Engine& e, int i) {
    const float o = 40.0f + static_cast<float>((i * 53) % 120);
    const es_raw_sample first = rawAt(o, o, i * 1000.0);
    ASSERT_EQ(e.beginStroke(ES_BRUSH_PEN, 40.0f, 0xFF000000u | (0x3355u * (i + 1)), 0.9f, 100u + i, kView, &first), ES_OK);
    std::vector<es_raw_sample> pts;
    for (int k = 1; k <= 12; ++k) {
        pts.push_back(rawAt(o + k * 45.0f, o + k * 40.0f, i * 1000.0 + k * 10.0));
    }
    ASSERT_EQ(e.addStrokeSamples(pts.data(), static_cast<int>(pts.size())), ES_OK);
    ASSERT_EQ(e.endStroke(), ES_OK);
}

std::vector<std::uint64_t> activeHashes(test::FakeBackend& b) {
    std::vector<std::uint64_t> h;
    for (int ty = 0; ty < 3; ++ty) {
        for (int tx = 0; tx < 3; ++tx) {
            std::uint64_t x = 14695981039346656037ULL;
            for (std::uint8_t v : b.readActiveTile(tx, ty)) {
                x = (x ^ v) * 1099511628211ULL;
            }
            h.push_back(x);
        }
    }
    return h;
}

TEST(EnginePerfTest, IdleFinishesInSeveralCallsAndMatchesFullDrain) {
    const es_config cfg = perfConfig();
    std::vector<std::vector<std::uint64_t>> results;
    int sliceCalls = 0;
    for (int mode = 0; mode < 2; ++mode) {
        test::TempDir dir;
        test::FakeBackend backend(0);
        Engine e(cfg, &backend);
        ASSERT_EQ(e.glInit(), ES_OK);
        ASSERT_EQ(e.openDocument(dir.path().c_str()), ES_OK);
        for (int i = 0; i < 4; ++i) {
            bigStroke(e, i);
        }
        ASSERT_GT(e.readbackQueueSize(), 8u);
        if (mode == 0) {
            while (e.idle(1) == 1) {
                ++sliceCalls;
                ASSERT_LT(sliceCalls, 10000);
            }
        } else {
            ASSERT_EQ(e.idle(60 * 1000 * 1000), 0);
        }
        EXPECT_EQ(e.readbackQueueSize(), 0u);
        for (int i = 0; i < 4; ++i) {
            ASSERT_EQ(e.undo(), 1);
        }
        results.push_back(activeHashes(backend));
    }
    EXPECT_GT(sliceCalls, 1);
    EXPECT_EQ(results[0], results[1]);
}

TEST(EnginePerfTest, AtMostTwoTilesReadBackPerFrameDuringStroke) {
    const es_config cfg = perfConfig();
    test::TempDir dir;
    test::FakeBackend backend(0);
    Engine e(cfg, &backend);
    ASSERT_EQ(e.glInit(), ES_OK);
    ASSERT_EQ(e.openDocument(dir.path().c_str()), ES_OK);
    bigStroke(e, 0);
    bigStroke(e, 1);
    std::size_t before = e.readbackQueueSize();
    ASSERT_GT(before, 6u);

    const es_raw_sample first = rawAt(300, 300, 9000);
    ASSERT_EQ(e.beginStroke(ES_BRUSH_PEN, 10.0f, 0xFF112233u, 1.0f, 5u, kView, &first), ES_OK);
    std::size_t sizeNow = e.readbackQueueSize();
    EXPECT_LE(before - sizeNow, Engine::kMaxReadbackTilesPerFrame);
    for (int f = 0; f < 6; ++f) {
        before = e.readbackQueueSize();
        const es_raw_sample p = rawAt(300.0f + f * 5, 300.0f, 9010.0 + f * 16);
        ASSERT_EQ(e.addStrokeSamples(&p, 1), ES_OK);
        e.renderFront(kView, nullptr, 0);
        sizeNow = e.readbackQueueSize();
        // add + front = deux appels, deux tuiles au plus chacun.
        EXPECT_LE(before - sizeNow, 2 * Engine::kMaxReadbackTilesPerFrame);
        // Sous le seuil haut, rien n'est rangé pendant le trait : le thread GL reste au trait.
        if (before <= Engine::kReadbackHighWater) {
            EXPECT_EQ(sizeNow, before);
        }
    }
    ASSERT_EQ(e.endStroke(), ES_OK);
    while (e.idle(1000) == 1) {
    }
    EXPECT_EQ(e.readbackQueueSize(), 0u);
}

// Le thread d'écriture est bloqué : si le thread de rendu écrivait lui-même, les fichiers grossiraient.
TEST(EnginePerfTest, NoSynchronousPackWriteWhileStroking) {
    const es_config cfg = perfConfig();
    test::TempDir dir;
    test::FakeBackend backend(0);
    Engine e(cfg, &backend);
    ASSERT_EQ(e.glInit(), ES_OK);
    ASSERT_EQ(e.openDocument(dir.path().c_str()), ES_OK);

    std::promise<void> release;
    std::shared_future<void> gate = release.get_future().share();
    e.ioWorker().post([gate]() { gate.wait(); });

    for (int i = 0; i < 6; ++i) {
        bigStroke(e, i);
        e.renderFront(kView, nullptr, 0);
    }
    while (e.idle(1000) == 1) {
    }
    e.trim(2);  // force l'envoi de l'historique et des tuiles vers les fichiers
    EXPECT_GT(e.undoPack().pendingCount() + e.tilesPack().pendingCount(), 0u);
    EXPECT_EQ(std::filesystem::file_size(dir.path() + "/undo.pack"), 0u);
    EXPECT_EQ(std::filesystem::file_size(dir.path() + "/tiles.pack"), 0u);

    release.set_value();
    EXPECT_EQ(e.checkpoint(), ES_OK);
    EXPECT_GT(std::filesystem::file_size(dir.path() + "/tiles.pack"), 0u);
}

// Arrêt brutal avec des écritures encore en file : l'état du disque à cet instant se rouvre exactement.
TEST(EnginePerfTest, CrashWithQueuedAsyncWritesRecoversExactly) {
    const es_config cfg = perfConfig();
    test::TempDir dir;
    test::TempDir crashCopy;
    test::TempDir refDir;
    test::FakeBackend backend(0);
    {
        Engine e(cfg, &backend);
        ASSERT_EQ(e.glInit(), ES_OK);
        ASSERT_EQ(e.openDocument(dir.path().c_str()), ES_OK);
        for (int i = 0; i < 5; ++i) {
            bigStroke(e, i);
        }
        ASSERT_EQ(e.checkpoint(), ES_OK);

        std::promise<void> release;
        std::shared_future<void> gate = release.get_future().share();
        e.ioWorker().post([gate]() { gate.wait(); });
        for (int i = 5; i < 9; ++i) {
            bigStroke(e, i);
        }
        while (e.idle(1000) == 1) {
        }
        e.trim(2);
        ASSERT_GT(e.undoPack().pendingCount() + e.tilesPack().pendingCount(), 0u);
        // Le disque tel qu'un arrêt brutal le laisserait : les écritures en file sont perdues.
        for (const auto& f : std::filesystem::directory_iterator(dir.path())) {
            std::filesystem::copy_file(f.path(), crashCopy.path() + "/" + f.path().filename().string(),
                                       std::filesystem::copy_options::overwrite_existing);
        }
        release.set_value();
    }

    test::FakeBackend refBackend(0);
    Engine ref(cfg, &refBackend);
    ASSERT_EQ(ref.glInit(), ES_OK);
    ASSERT_EQ(ref.openDocument(refDir.path().c_str()), ES_OK);
    for (int i = 0; i < 9; ++i) {
        bigStroke(ref, i);
    }

    test::FakeBackend recBackend(0);
    Engine rec(cfg, &recBackend);
    ASSERT_EQ(rec.glInit(), ES_OK);
    ASSERT_EQ(rec.openDocument(crashCopy.path().c_str()), ES_OK);
    EXPECT_EQ(activeHashes(recBackend), activeHashes(refBackend));
}

} // namespace
} // namespace esquisse
