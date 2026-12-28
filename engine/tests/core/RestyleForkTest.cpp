#include <gtest/gtest.h>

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

struct Doc {
    CpuRenderBackend backend;
    std::unique_ptr<Engine> engine;

    explicit Doc(const std::string& dir) {
        es_config cfg{};
        cfg.canvas_w = 512;
        cfg.canvas_h = 384;
        cfg.budget_bytes = 24u * 1024u * 1024u;
        engine = std::make_unique<Engine>(cfg, &backend);
        EXPECT_EQ(engine->glInit(), ES_OK);
        EXPECT_EQ(engine->openDocument(dir.c_str()), ES_OK);
    }
    Engine* operator->() { return engine.get(); }

    void stroke(float y, std::uint32_t color) {
        es_raw_sample a{};
        a.sx = 40.f;
        a.sy = y;
        a.pressure = 0.8f;
        a.touch_major = -1.f;
        es_raw_sample b = a;
        b.sx = 200.f;
        b.t_ms = 40.0;
        ASSERT_EQ(engine->beginStroke(ES_BRUSH_PEN, 8.f, color, 1.f, 7u, kView, &a), ES_OK);
        ASSERT_EQ(engine->addStrokeSamples(&b, 1), ES_OK);
        ASSERT_EQ(engine->endStroke(), ES_OK);
    }

    std::vector<std::uint8_t> thumb() {
        std::vector<std::uint8_t> px(512u * 512u * 4u);
        int w = 0, h = 0;
        EXPECT_GE(engine->renderThumbnail(512, px.data(), &w, &h), 0);
        px.resize(static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 4u);
        return px;
    }
};

TEST(RestyleForkTest, VariantMatchesDrawingItThatWayAndLeavesTheOriginalAlone) {
    test::TempDir original, expected, out;
    std::vector<std::uint8_t> wanted;
    {
        Doc d(expected.path());
        d.stroke(100.f, 0xFF0000FFu);
        d.stroke(110.f, 0xFF00FF00u);
        ASSERT_GE(d->fill(300.f, 300.f, 0xFFFF0000u, 0.1f, 0, false), 0);
        wanted = d.thumb();
    }
    Doc d(original.path());
    d.stroke(100.f, 0xFF112233u);
    d.stroke(110.f, 0xFF00FF00u);
    ASSERT_GE(d->fill(300.f, 300.f, 0xFFFF0000u, 0.1f, 0, false), 0);
    const auto before = d.thumb();
    const auto journal = JournalReader::readFrom(original.file("journal.bin"), 0).records;

    const std::string variant = out.file("variant");
    EXPECT_EQ(d->historyRestyleFork(1, 0xFF0000FFu, 0.f, -1.f, variant.c_str()), 1);   // le remplissage
    EXPECT_EQ(d.thumb(), before);
    EXPECT_EQ(JournalReader::readFrom(original.file("journal.bin"), 0).records, journal);

    Doc restyled(variant);
    EXPECT_EQ(restyled.thumb(), wanted);
    es_provenance_summary summary{};
    summary.struct_size = sizeof(summary);
    ASSERT_EQ(restyled->getProvenanceSummary(&summary), ES_OK);
    EXPECT_EQ(summary.selective_undo_count, 1u);
}

TEST(RestyleForkTest, RefusesStepsThatAreNotStrokesAndEmptyRequests) {
    test::TempDir original, out;
    Doc d(original.path());
    d.stroke(100.f, 0xFF112233u);
    ASSERT_EQ(d->addLayer(1), 2);
    const std::string variant = out.file("variant");
    EXPECT_EQ(d->historyRestyleFork(2, 0xFF0000FFu, 0.f, -1.f, variant.c_str()), ES_ERR_ARGUMENT);
    EXPECT_EQ(d->historyRestyleFork(1, 0u, 0.f, -1.f, variant.c_str()), ES_ERR_ARGUMENT);
    EXPECT_EQ(d->historyRestyleFork(9, 0xFF0000FFu, 0.f, -1.f, variant.c_str()), ES_ERR_ARGUMENT);
}

TEST(RestyleForkTest, AVariantOfTheRestyledVariantStillDeclaresTheRewrite) {
    test::TempDir original, out;
    Doc d(original.path());
    d.stroke(100.f, 0xFF112233u);
    const std::string first = out.file("first");
    const std::string second = out.file("second");
    ASSERT_EQ(d->historyRestyleFork(1, 0xFF0000FFu, 0.f, -1.f, first.c_str()), 0);
    {
        Doc v(first);
        ASSERT_EQ(v->historyFork(1, second.c_str()), ES_OK);
    }
    Doc v(second);
    es_provenance_summary summary{};
    summary.struct_size = sizeof(summary);
    ASSERT_EQ(v->getProvenanceSummary(&summary), ES_OK);
    EXPECT_EQ(summary.selective_undo_count, 1u);
}

// Un lecteur tronque le journal au premier type inconnu : la retouche n'ajoute aucun type au-delà de 29. Cela ne vaut
// que pour les lecteurs qui connaissent les types 28 et 29 (pas la v1.3.1).
TEST(RestyleForkTest, ARestyledJournalHoldsNoRecordTypeUnknownToReleasedReaders) {
    test::TempDir original, out;
    Doc d(original.path());
    d.stroke(100.f, 0xFF112233u);
    const std::string variant = out.file("variant");
    ASSERT_EQ(d->historyRestyleFork(1, 0xFF0000FFu, 0.f, -1.f, variant.c_str()), 0);
    const auto journal = JournalReader::readFrom(variant + "/journal.bin", 0);
    ASSERT_EQ(journal.status, DocStatus::Ok);
    for (const auto& record : journal.records) {
        EXPECT_LE(static_cast<int>(record.type), static_cast<int>(RecordType::PROVENANCE_SESSION));
    }
}

TEST(RestyleForkTest, RefusesWhenAFlattenedCopyOfSeveralLayersHoldsTheOldStroke) {
    test::TempDir original, out;
    Doc d(original.path());
    d.stroke(60.f, 0xFF445566u);
    ASSERT_EQ(d->addLayer(1), 2);
    ASSERT_EQ(d->setActiveLayer(2), ES_OK);
    d.stroke(100.f, 0xFF112233u);
    const int step = d->historyCount();
    const std::int32_t ids[2] = {1, 2};
    ASSERT_GT(d->copyLayerGroup(ids, 2, "copie", 1.f, ES_BLEND_NORMAL), 0);
    const std::string variant = out.file("variant");
    EXPECT_EQ(d->historyRestyleFork(step, 0xFF0000FFu, 0.f, -1.f, variant.c_str()), ES_ERR_UNSUPPORTED);
}

} // namespace
} // namespace esquisse
