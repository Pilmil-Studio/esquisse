// Expérimentations A/B (es_set_experiments) et optimisations associées. Les durées affichées valent pour l'hôte :
// elles comparent deux réglages entre eux, pas la SM-T510.
#include <gtest/gtest.h>

#include <chrono>
#include <cstdio>
#include <fstream>
#include <iterator>

#include "FxDoc.hpp"
#include "core/Engine.hpp"

namespace esquisse {
namespace {

using test::FxDoc;
using test::FxImage;
using test::kFxIdentity;

double elapsedUs(std::chrono::steady_clock::time_point from) {
    return std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - from).count();
}

void drawBands(FxDoc& doc, std::uint32_t color, std::uint64_t seed) {
    for (int i = 0; i < 8; ++i) {
        ASSERT_EQ(doc.stroke(ES_BRUSH_PENCIL, color, 40.0f, 980.0f, 60.0f + 128.0f * static_cast<float>(i), 14.0f,
                             seed + static_cast<std::uint64_t>(i)),
                  ES_OK);
    }
}

TEST(ExperimentsTest, InactiveLayerCompressionKeepsPixelsAndOnlyRunsWhenAsked) {
    FxDoc doc(1024, 1024);
    drawBands(doc, 0xFF202020u, 1);
    const int top = es_layer_add(doc.e(), 1);
    ASSERT_GT(top, 0);
    ASSERT_EQ(es_layer_set_active(doc.e(), top), ES_OK);
    drawBands(doc, 0xFF3060C0u, 100);
    const auto idleUntilDone = [&] {
        int slices = 0;
        while (es_idle(doc.e(), 100000) == 1 && slices < 1000) {
            ++slices;
        }
    };
    idleUntilDone();
    auto t = std::chrono::steady_clock::now();
    const FxImage before = doc.compose();
    const double composeHotUs = elapsedUs(t);
    es_mem_stats off{};
    es_mem_stats_get(doc.e(), &off);
    idleUntilDone();
    es_mem_stats still{};
    es_mem_stats_get(doc.e(), &still);
    EXPECT_EQ(still.tiles_hot, off.tiles_hot) << "sans le réglage, rien n'est compressé";

    ASSERT_EQ(es_set_experiments(doc.e(), ES_EXPERIMENT_LZ4_INACTIVE), ES_OK);
    t = std::chrono::steady_clock::now();
    idleUntilDone();
    const double compressUs = elapsedUs(t);
    es_mem_stats on{};
    es_mem_stats_get(doc.e(), &on);
    EXPECT_LT(on.tiles_hot, off.tiles_hot);
    EXPECT_GT(on.tiles_warm, off.tiles_warm);

    t = std::chrono::steady_clock::now();
    EXPECT_EQ(doc.compose(), before);
    const double composeWarmUs = elapsedUs(t);
    std::printf("[mesure] LZ4 calques inactifs : tuiles HOT %u -> %u, emplacements de 256 Ko %u -> %u, arène %u -> %u "
                "octets, compression %.0f us, aplatissement %.0f us avant et %.0f us après\n",
                off.tiles_hot, on.tiles_hot, off.pool_used, on.pool_used, off.arena_bytes, on.arena_bytes, compressUs,
                composeHotUs, composeWarmUs);
    // Retour sur le calque compressé : le trait suivant le réchauffe sans rien perdre.
    ASSERT_EQ(es_layer_set_active(doc.e(), 1), ES_OK);
    EXPECT_EQ(doc.compose(), before);
}

struct LodRun {
    FxImage during;
    FxImage lifted;
    FxImage document;
    double frontUs = 0.0;
};

LodRun runLodStroke(std::uint32_t flags) {
    FxDoc doc(512, 512);
    EXPECT_EQ(es_set_present_options(doc.e(), 0xFFF7F4EEu, 0.5f, 0, ES_GRID_NONE, 64.0f, 0u), ES_OK);
    EXPECT_EQ(es_set_experiments(doc.e(), flags), ES_OK);
    es_render_full(doc.e(), kFxIdentity);
    es_raw_sample s{30.0f, 40.0f, 0.0, 0.8f, -1.f, 0.f, 0.f};
    EXPECT_EQ(es_stroke_begin(doc.e(), ES_BRUSH_PEN, 20.0f, 0xFF101010u, 1.0f, 5u, kFxIdentity, &s), ES_OK);
    LodRun run;
    for (int i = 1; i <= 60; ++i) {
        s.sx = 30.0f + 7.0f * static_cast<float>(i);
        s.sy = 40.0f + 7.0f * static_cast<float>(i);
        s.t_ms = 8.0 * i;
        EXPECT_EQ(es_stroke_add(doc.e(), &s, 1), ES_OK);
        const auto t = std::chrono::steady_clock::now();
        es_render_front(doc.e(), kFxIdentity, nullptr, 0);
        run.frontUs += elapsedUs(t);
    }
    run.during = doc.backend().screen();
    EXPECT_EQ(es_stroke_end(doc.e()), ES_OK);
    es_render_front(doc.e(), kFxIdentity, nullptr, 0);
    run.lifted = doc.backend().screen();
    run.document = doc.compose();
    return run;
}

TEST(ExperimentsTest, GestureLodOnlyChangesTheScreenUntilTheLift) {
    const LodRun full = runLodStroke(0u);
    const LodRun light = runLodStroke(ES_EXPERIMENT_LOD_GESTURE);
    EXPECT_NE(light.during, full.during) << "l'aperçu allégé doit omettre le grain";
    EXPECT_EQ(light.lifted, full.lifted) << "au lever, l'écran revient en pleine qualité";
    EXPECT_EQ(light.document, full.document) << "les pixels du document ne changent jamais";
    std::printf("[mesure] LOD pendant le geste (rendu CPU) : 60 images avant %.0f us, avec %.0f us\n", full.frontUs,
                light.frontUs);
}

// Case « timelapse incrémental par tuiles sales » : chaque image rejouée par tuiles sales est identique à une
// recomposition complète à la même étape.
TEST(ExperimentsTest, IncrementalTimelapseFramesMatchFullRecomposition) {
    FxDoc doc(1024, 1024);
    drawBands(doc, 0xFF202020u, 7);
    std::vector<std::uint8_t> buf(128u * 128u * 4u);
    int w = 0;
    int h = 0;
    std::vector<FxImage> incremental;
    ASSERT_EQ(es_timelapse_open(doc.e(), 128, 1), ES_OK);
    while (es_timelapse_next(doc.e(), buf.data(), &w, &h) == 1) {
        incremental.push_back(buf);
    }
    es_timelapse_close(doc.e());
    const std::uint64_t incrementalNs = Engine::lastGlobalTimelapseStats().composeNs;
    ASSERT_EQ(incremental.size(), 8u);

    std::uint64_t fullNs = 0;
    for (int step = 0; step < 8; ++step) {
        ASSERT_EQ(es_timelapse_open_range(doc.e(), 128, 1, step, -1), ES_OK);
        ASSERT_EQ(es_timelapse_next(doc.e(), buf.data(), &w, &h), 1);
        EXPECT_EQ(buf, incremental[static_cast<std::size_t>(step)]) << "étape " << step;
        es_timelapse_close(doc.e());
        fullNs += Engine::lastGlobalTimelapseStats().composeNs;
    }
    EXPECT_LT(incrementalNs, fullNs);
    std::printf("[mesure] timelapse 1024x1024, 8 images, composition : par tuiles sales %.0f us, complète %.0f us\n",
                static_cast<double>(incrementalNs) / 1000.0, static_cast<double>(fullNs) / 1000.0);
}

TEST(ExperimentsTest, PsdExportProjectsEachLinkedTileRowOncePerChannel) {
    test::TempDir dir;
    test::TempDir out;
    CpuRenderBackend backend;
    es_config cfg{};
    cfg.budget_bytes = 32u * 1024u * 1024u;
    cfg.canvas_w = 512;
    cfg.canvas_h = 512;
    cfg.dp_per_px = 1.5f;
    Engine engine(cfg, &backend);
    es_layer_info info{};
    ASSERT_EQ(engine.glInit(), ES_OK);
    ASSERT_EQ(engine.openDocument(dir.path().c_str()), ES_OK);
    es_raw_sample s{30.0f, 40.0f, 0.0, 0.8f, -1.f, 0.f, 0.f};
    ASSERT_EQ(engine.beginStroke(ES_BRUSH_PEN, 20.0f, 0xFF101010u, 1.0f, 5u, kFxIdentity, &s), ES_OK);
    s.sx = s.sy = 470.0f;
    s.t_ms = 100.0;
    ASSERT_EQ(engine.addStrokeSamples(&s, 1), ES_OK);
    ASSERT_EQ(engine.endStroke(), ES_OK);
    ASSERT_GT(engine.addLinkedRasterLayer(1, 1), 0);
    const std::uint64_t before = engine.rasterProjectionCount();
    const std::string psd = out.path() + "/lie.psd";
    const auto t = std::chrono::steady_clock::now();
    ASSERT_EQ(engine.exportPsd(psd.c_str()), ES_OK);
    const double us = elapsedUs(t);
    const std::uint64_t projected = engine.rasterProjectionCount() - before;
    std::printf("[mesure] export PSD 512x512, un calque lié : %llu projections de tuile, %.0f us\n",
                static_cast<unsigned long long>(projected), us);
    // 4 tuiles x 4 canaux pour le calque, 4 tuiles x 3 canaux pour l'image composite.
    EXPECT_EQ(projected, 28u);
    // Même fichier qu'avec un calque détaché (tuiles lues directement) : les caches ne changent aucun octet.
    const auto bytes = [](const std::string& path) {
        std::ifstream in(path, std::ios::binary);
        return std::vector<char>(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    };
    const int linked = engine.getLayerInfo(1, &info) == ES_OK ? static_cast<int>(info.id) : 0;
    ASSERT_EQ(engine.detachLinkedRasterLayer(linked), ES_OK);
    const std::string flat = out.path() + "/detache.psd";
    ASSERT_EQ(engine.exportPsd(flat.c_str()), ES_OK);
    EXPECT_EQ(bytes(psd), bytes(flat));
    ASSERT_EQ(engine.closeDocument(), ES_OK);
}

} // namespace
} // namespace esquisse
