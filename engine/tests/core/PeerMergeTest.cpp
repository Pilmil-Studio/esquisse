#include <gtest/gtest.h>

#include <filesystem>
#include <memory>
#include <string>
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

struct Doc {
    CpuRenderBackend backend;
    std::unique_ptr<Engine> engine;

    Doc(const std::string& dir, std::uint32_t w = 512, std::uint32_t h = 384) {
        es_config cfg{};
        cfg.canvas_w = w;
        cfg.canvas_h = h;
        cfg.budget_bytes = 24u * 1024u * 1024u;
        engine = std::make_unique<Engine>(cfg, &backend);
        EXPECT_EQ(engine->glInit(), ES_OK);
        EXPECT_EQ(engine->openDocument(dir.c_str()), ES_OK);
    }
    Engine* operator->() { return engine.get(); }

    void stroke(float x, float y, std::uint32_t color, std::uint64_t seed) {
        const es_raw_sample a = raw(x, y, 0.0);
        const es_raw_sample b = raw(x + 60.f, y, 40.0);
        ASSERT_EQ(engine->beginStroke(ES_BRUSH_PEN, 6.f, color, 1.f, seed, kView, &a), ES_OK);
        ASSERT_EQ(engine->addStrokeSamples(&b, 1), ES_OK);
        ASSERT_EQ(engine->endStroke(), ES_OK);
    }

    std::vector<std::uint8_t> thumb(int layerId = 0) {
        std::vector<std::uint8_t> px(512u * 512u * 4u);
        int w = 0, h = 0;
        const int rc = layerId == 0 ? engine->renderThumbnail(512, px.data(), &w, &h)
                                    : engine->layerThumbnail(layerId, 512, px.data(), &w, &h);
        EXPECT_GE(rc, 0);
        px.resize(static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 4u);
        return px;
    }

    std::vector<es_layer_info> layers() {
        std::vector<es_layer_info> out(static_cast<std::size_t>(engine->layerCount()));
        for (std::size_t i = 0; i < out.size(); ++i) {
            EXPECT_EQ(engine->getLayerInfo(static_cast<int>(i), &out[i]), ES_OK);
        }
        return out;
    }
};

/// Deux copies du même dessin : un trait sur le calque 1.
struct Pair {
    test::TempDir root;
    std::string mine = root.file("mine");
    std::string peer = root.file("peer");

    Pair() {
        {
            Doc d(mine);
            d.stroke(20.f, 40.f, 0xFF112233u, 1u);
            EXPECT_EQ(d->closeDocument(), ES_OK);
        }
        std::filesystem::copy(mine, peer, std::filesystem::copy_options::recursive);
    }
};

TEST(PeerMergeTest, BothSidesAddALayerWithTheSameIdAndKeepBoth) {
    Pair p;
    std::vector<std::uint8_t> peerPixels;
    {
        Doc d(p.peer);
        ASSERT_EQ(d->addLayer(1), 2);
        ASSERT_EQ(d->setActiveLayer(2), ES_OK);
        d.stroke(20.f, 200.f, 0xFFFF0000u, 2u);
        peerPixels = d.thumb(2);
        ASSERT_EQ(d->closeDocument(), ES_OK);
    }
    Doc d(p.mine);
    ASSERT_EQ(d->addLayer(1), 2);
        ASSERT_EQ(d->setActiveLayer(2), ES_OK);
    d.stroke(20.f, 300.f, 0xFF00FF00u, 3u);
    const auto minePixels = d.thumb(2);

    es_peer_merge_report report{};
    ASSERT_EQ(d->mergePeerDocument(p.peer.c_str(), "Lou", &report), ES_OK);
    EXPECT_EQ(report.added, 1);
    EXPECT_EQ(report.versions, 0);
    EXPECT_EQ(report.conflicts, 0);
    ASSERT_EQ(d->layerCount(), 3);
    const auto layers = d.layers();
    EXPECT_EQ(layers[2].id, 3);
    EXPECT_EQ(layers[2].visible, 1);
    EXPECT_STREQ(layers[2].name, "Lou");
    EXPECT_EQ(d.thumb(2), minePixels);
    EXPECT_EQ(d.thumb(3), peerPixels);

    ASSERT_EQ(d->undo(), 1);
    EXPECT_EQ(d->layerCount(), 2);
}

TEST(PeerMergeTest, LayersCreatedAfterTheSplitKeepBothWithFreshIds) {
    Pair p;
    {
        Doc d(p.peer);
        d.stroke(100.f, 100.f, 0xFF0000FFu, 4u);   // diverge avant l'ajout : les deux « calque 2 » sont distincts
        ASSERT_EQ(d->addLayer(1), 2);
        ASSERT_EQ(d->setActiveLayer(2), ES_OK);
        d.stroke(20.f, 200.f, 0xFFFF0000u, 2u);
        ASSERT_EQ(d->closeDocument(), ES_OK);
    }
    Doc d(p.mine);
    d.stroke(300.f, 100.f, 0xFF00FFFFu, 5u);
    ASSERT_EQ(d->addLayer(1), 2);
        ASSERT_EQ(d->setActiveLayer(2), ES_OK);
    d.stroke(20.f, 300.f, 0xFF00FF00u, 3u);
    const auto mineSecond = d.thumb(2);
    es_peer_merge_report report{};
    ASSERT_EQ(d->mergePeerDocument(p.peer.c_str(), "Lou", &report), ES_OK);
    EXPECT_EQ(report.added, 1);
    EXPECT_EQ(report.conflicts, 1);   // le calque 1, dessiné des deux côtés
    ASSERT_EQ(d->layerCount(), 4);
    EXPECT_EQ(d.thumb(2), mineSecond);
}

TEST(PeerMergeTest, SharedLayerChangesArriveHiddenAndNothingLocalIsTouched) {
    Pair p;
    std::vector<std::uint8_t> peerPixels;
    {
        Doc d(p.peer);
        d.stroke(100.f, 100.f, 0xFFFF0000u, 2u);
        peerPixels = d.thumb(1);
        ASSERT_EQ(d->closeDocument(), ES_OK);
    }
    {
        Doc d(p.mine);
        const auto before = d.thumb();
        es_peer_merge_report report{};
        ASSERT_EQ(d->mergePeerDocument(p.peer.c_str(), "Lou", &report), ES_OK);
        EXPECT_EQ(report.versions, 1);
        EXPECT_EQ(report.conflicts, 0);
        EXPECT_EQ(d.thumb(), before);
        ASSERT_EQ(d->layerCount(), 2);
        EXPECT_EQ(d.layers()[1].visible, 0);
        EXPECT_EQ(d.thumb(2), peerPixels);
        ASSERT_EQ(d->undo(), 1);

        d.stroke(200.f, 100.f, 0xFF00FF00u, 3u);
        const auto mineNow = d.thumb(1);
        ASSERT_EQ(d->mergePeerDocument(p.peer.c_str(), "Lou", &report), ES_OK);
        EXPECT_EQ(report.versions, 0);
        EXPECT_EQ(report.conflicts, 1);
        EXPECT_EQ(d.thumb(1), mineNow);
        EXPECT_EQ(d.thumb(d.layers()[1].id), peerPixels);
    }
}

TEST(PeerMergeTest, ThePeerUndoNeverUndoesLocalWork) {
    Pair p;
    {
        Doc d(p.peer);
        d.stroke(100.f, 100.f, 0xFFFF0000u, 2u);
        ASSERT_EQ(d->undo(), 1);
        ASSERT_EQ(d->undo(), 1);
        ASSERT_EQ(d->closeDocument(), ES_OK);
    }
    Doc d(p.mine);
    d.stroke(200.f, 100.f, 0xFF00FF00u, 3u);
    const auto mine = d.thumb(1);
    es_peer_merge_report report{};
    ASSERT_EQ(d->mergePeerDocument(p.peer.c_str(), "Lou", &report), ES_OK);
    EXPECT_EQ(report.conflicts, 1);
    EXPECT_EQ(d.thumb(1), mine);
}

TEST(PeerMergeTest, RemovalByThePeerIsReportedNotApplied) {
    Pair p;
    {
        Doc d(p.mine);
        ASSERT_EQ(d->addLayer(1), 2);
        d.stroke(20.f, 200.f, 0xFFFF0000u, 2u);
        ASSERT_EQ(d->closeDocument(), ES_OK);
    }
    std::filesystem::remove_all(p.peer);
    std::filesystem::copy(p.mine, p.peer, std::filesystem::copy_options::recursive);
    {
        Doc d(p.peer);
        ASSERT_EQ(d->removeLayer(2), ES_OK);
        ASSERT_EQ(d->closeDocument(), ES_OK);
    }
    Doc d(p.mine);
    es_peer_merge_report report{};
    ASSERT_EQ(d->mergePeerDocument(p.peer.c_str(), "Lou", &report), ES_OK);
    EXPECT_EQ(report.removed_by_peer, 1);
    EXPECT_EQ(report.added + report.versions + report.conflicts, 0);
    EXPECT_EQ(d->layerCount(), 2);
}

TEST(PeerMergeTest, MergedDocumentReplaysAndDeclaresThePeerContent) {
    Pair p;
    {
        Doc d(p.peer);
        ASSERT_EQ(d->addLayer(1), 2);
        d.stroke(20.f, 200.f, 0xFFFF0000u, 2u);
        ASSERT_EQ(d->closeDocument(), ES_OK);
    }
    const std::string fork = p.root.file("replay");
    std::vector<std::uint8_t> merged;
    {
        Doc d(p.mine);
        es_peer_merge_report report{};
        ASSERT_EQ(d->mergePeerDocument(p.peer.c_str(), "Lou", &report), ES_OK);
        merged = d.thumb();
        es_provenance_summary summary{};
        summary.struct_size = sizeof(summary);
        ASSERT_EQ(d->getProvenanceSummary(&summary), ES_OK);
        EXPECT_EQ(summary.import_record_count, 1u);
        EXPECT_EQ(summary.fork_layer_count, 0u);
        ASSERT_EQ(d->historyFork(d->historyCount(), fork.c_str()), ES_OK);
    }
    Doc replayed(fork);
    EXPECT_EQ(replayed.thumb(), merged);
}

TEST(PeerMergeTest, UnrelatedDrawingsAndDifferentCanvasSizesAreRefused) {
    Pair p;
    test::TempDir other;
    {
        Doc d(other.path());
        d.stroke(20.f, 40.f, 0xFF445566u, 99u);
        ASSERT_EQ(d->closeDocument(), ES_OK);
    }
    Doc d(p.mine);
    es_peer_merge_report report{};
    EXPECT_EQ(d->mergePeerDocument(other.path().c_str(), "Lou", &report), ES_ERR_ARGUMENT);
    EXPECT_EQ(d->layerCount(), 1);
    ASSERT_EQ(d->canvasCrop(0, 0, 300, 300), ES_OK);
    EXPECT_EQ(d->mergePeerDocument(p.peer.c_str(), "Lou", &report), ES_ERR_UNSUPPORTED);
    EXPECT_EQ(d->layerCount(), 1);
}

TEST(PeerMergeTest, ALongReceivedLayerNameStaysReadableFromTheJournal) {
    Pair p;
    std::string name;
    for (int i = 0; i < 2048; ++i) name += "\xC3\xA9";   // 4096 octets
    {
        Doc d(p.peer);
        ASSERT_EQ(d->setLayerName(1, name.c_str()), ES_OK);
        d.stroke(100.f, 100.f, 0xFFFF0000u, 2u);
        ASSERT_EQ(d->closeDocument(), ES_OK);
    }
    Doc d(p.mine);
    es_peer_merge_report report{};
    ASSERT_EQ(d->mergePeerDocument(p.peer.c_str(), "Lou", &report), ES_OK);
    ASSERT_EQ(report.versions, 1);
    const auto merged = d.thumb();
    const std::string replay = p.root.file("replay");
    ASSERT_EQ(d->historyFork(d->historyCount(), replay.c_str()), ES_OK);
    Doc replayed(replay);
    EXPECT_EQ(replayed.thumb(), merged);
}

TEST(PeerMergeTest, AHiddenVersionNeverBecomesTheBaseOfAClippedLayer) {
    Pair p;
    {
        Doc d(p.mine);
        ASSERT_EQ(d->addLayer(1), 2);
        ASSERT_EQ(d->setActiveLayer(2), ES_OK);
        ASSERT_EQ(d->setLayerProps(2, 1.f, ES_BLEND_NORMAL, true, false, true), ES_OK);
        d.stroke(20.f, 40.f, 0xFF00FF00u, 3u);   // visible seulement là où la base a des pixels
        ASSERT_EQ(d->closeDocument(), ES_OK);
    }
    std::filesystem::remove_all(p.peer);
    std::filesystem::copy(p.mine, p.peer, std::filesystem::copy_options::recursive);
    {
        Doc d(p.peer);
        ASSERT_EQ(d->setActiveLayer(1), ES_OK);
        d.stroke(300.f, 300.f, 0xFFFF0000u, 4u);
        ASSERT_EQ(d->closeDocument(), ES_OK);
    }
    Doc d(p.mine);
    const auto before = d.thumb();
    es_peer_merge_report report{};
    ASSERT_EQ(d->mergePeerDocument(p.peer.c_str(), "Lou", &report), ES_OK);
    ASSERT_EQ(report.versions, 1);
    EXPECT_EQ(d.thumb(), before);
}

TEST(PeerMergeTest, DifferentImportedImagesDoNotMakeDrawingsRelated) {
    test::TempDir root;
    const std::string mine = root.file("mine");
    const std::string peer = root.file("peer");
    const auto import = [](const std::string& dir, std::uint8_t red) {
        Doc d(dir);
        std::vector<std::uint8_t> rgba(32u * 32u * 4u, 255u);
        for (std::size_t i = 0; i < rgba.size(); i += 4) rgba[i] = red;
        EXPECT_GE(d->importImage(rgba.data(), 32, 32, 0), 0);
        EXPECT_EQ(d->closeDocument(), ES_OK);
    };
    import(mine, 10);
    import(peer, 200);
    Doc d(mine);
    es_peer_merge_report report{};
    EXPECT_EQ(d->mergePeerDocument(peer.c_str(), "Lou", &report), ES_ERR_ARGUMENT);
}

} // namespace
} // namespace esquisse
