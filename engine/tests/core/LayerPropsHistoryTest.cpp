// Réglages de calque (opacité, mode, visibilité, verrou, écrêtage) : annulables, et compatibles avec les lecteurs
// publiés (P3.1). Données fabriquées uniquement.
#include <gtest/gtest.h>

#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

#include "../doc/test_temp_dir.hpp"
#include "doc/doc_state.hpp"
#include "doc/journal.hpp"
#include "esquisse_engine.h"
#include "render_cpu/CpuRenderBackend.hpp"

namespace esquisse {
namespace {

constexpr int kW = 128;
constexpr int kH = 128;
const float kIdentity[9] = {1.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 1.f};
using Image = std::vector<std::uint8_t>;

class Doc {
public:
    Doc() { start(); }
    ~Doc() { stop(true); }
    es_engine* e() const { return engine_; }
    std::string journalPath() const { return dir_.path() + "/journal.bin"; }
    std::vector<std::uint8_t> state() const {
        std::ifstream in(dir_.path() + "/" + kStateFileName, std::ios::binary);
        return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    }

    void stop(bool close) {
        if (engine_ == nullptr) return;
        if (close) EXPECT_EQ(es_doc_close(engine_), ES_OK);
        es_engine_destroy(engine_);
        engine_ = nullptr;
    }
    void start() {
        es_config cfg{};
        cfg.budget_bytes = 32u * 1024u * 1024u;
        cfg.canvas_w = kW;
        cfg.canvas_h = kH;
        cfg.dp_per_px = 1.5f;
        backend_ = std::make_unique<CpuRenderBackend>();
        engine_ = es_engine_create(&cfg, backend_.get());
        ASSERT_EQ(es_gl_init(engine_), ES_OK);
        ASSERT_EQ(es_doc_open(engine_, dir_.path().c_str()), ES_OK);
    }

    void stroke(float y) {
        es_raw_sample first{8.f, y, 0.0, 1.0f, -1.f, 0.f, 0.f};
        ASSERT_EQ(es_stroke_begin(engine_, ES_BRUSH_PEN, 12.f, 0xFF204080u, 1.f, 1u, kIdentity, &first), ES_OK);
        std::vector<es_raw_sample> pts;
        for (int i = 1; i < 8; ++i) pts.push_back(es_raw_sample{8.f + 14.f * i, y, 16.0 * i, 1.0f, -1.f, 0.f, 0.f});
        ASSERT_EQ(es_stroke_add(engine_, pts.data(), static_cast<int>(pts.size())), ES_OK);
        ASSERT_EQ(es_stroke_end(engine_), ES_OK);
    }
    es_layer_info layer() const {
        es_layer_info info{};
        EXPECT_EQ(es_layer_get(engine_, 0, &info), ES_OK);
        return info;
    }
    int set(float opacity, int mode = ES_BLEND_NORMAL, int visible = 1, int alphaLock = 0, int clip = 0) {
        return es_layer_set_props(engine_, 1, opacity, mode, visible, alphaLock, clip);
    }
    Image compose() const {
        Image out(static_cast<std::size_t>(kW) * kH * 4u);
        EXPECT_EQ(es_export_band(engine_, 1.0f, 0, kH, out.data()), ES_OK);
        return out;
    }
    std::vector<JournalRecord> journal() const { return JournalReader::readFrom(journalPath(), 0).records; }
    // Journal réécrit, document rouvert sans point de reprise : tout est rejoué.
    void rewriteJournal(const std::vector<JournalRecord>& records) {
        ASSERT_EQ(std::remove(journalPath().c_str()), 0);
        JournalWriter writer;
        ASSERT_EQ(writer.open(journalPath()), DocStatus::Ok);
        for (const auto& r : records) ASSERT_EQ(writer.append(r.type, r.seq, r.payload), DocStatus::Ok);
        ASSERT_EQ(writer.sync(), DocStatus::Ok);
        writer.close();
    }

private:
    test::TempDir dir_;
    std::unique_ptr<CpuRenderBackend> backend_;
    es_engine* engine_ = nullptr;
};

// Ce que lit une appli publiée : elle ignore un STROKE_SAMPLES reçu hors de tout trait.
std::vector<JournalRecord> asOldReader(const std::vector<JournalRecord>& records) {
    std::vector<JournalRecord> out;
    bool inStroke = false;
    for (const auto& r : records) {
        if (r.type == RecordType::STROKE_BEGIN) inStroke = true;
        if (r.type == RecordType::STROKE_SAMPLES && !inStroke) continue;
        if (r.type != RecordType::STROKE_BEGIN && r.type != RecordType::STROKE_SAMPLES) inStroke = false;
        out.push_back(r);
    }
    return out;
}

TEST(LayerPropsHistoryTest, UndoRestoresTheSettingAndKeepsTheStroke) {
    Doc doc;
    doc.stroke(40.f);
    const Image drawn = doc.compose();
    ASSERT_EQ(doc.set(0.25f), ES_OK);
    const Image faded = doc.compose();
    ASSERT_NE(faded, drawn);

    ASSERT_EQ(es_undo(doc.e()), 1);
    EXPECT_FLOAT_EQ(doc.layer().opacity, 1.f);
    EXPECT_EQ(doc.compose(), drawn);
    ASSERT_EQ(es_redo(doc.e()), 1);
    EXPECT_FLOAT_EQ(doc.layer().opacity, 0.25f);
    EXPECT_EQ(doc.compose(), faded);
}

TEST(LayerPropsHistoryTest, EverySettingIsOneStepAndAnUnchangedValueIsNone) {
    Doc doc;
    ASSERT_EQ(doc.set(1.f, ES_BLEND_MULTIPLY), ES_OK);
    ASSERT_EQ(doc.set(1.f, ES_BLEND_MULTIPLY, 0), ES_OK);
    ASSERT_EQ(doc.set(1.f, ES_BLEND_MULTIPLY, 0, 1), ES_OK);
    ASSERT_EQ(doc.set(1.f, ES_BLEND_MULTIPLY, 0, 1, 1), ES_OK);
    ASSERT_EQ(doc.set(1.f, ES_BLEND_MULTIPLY, 0, 1, 1), ES_OK);   // rien ne change

    ASSERT_EQ(es_undo(doc.e()), 1);
    EXPECT_EQ(doc.layer().clip, 0);
    EXPECT_EQ(doc.layer().alpha_lock, 1);
    ASSERT_EQ(es_undo(doc.e()), 1);
    EXPECT_EQ(doc.layer().alpha_lock, 0);
    EXPECT_EQ(doc.layer().visible, 0);
    ASSERT_EQ(es_undo(doc.e()), 1);
    EXPECT_EQ(doc.layer().visible, 1);
    ASSERT_EQ(es_undo(doc.e()), 1);
    EXPECT_EQ(doc.layer().blend_mode, ES_BLEND_NORMAL);
    EXPECT_EQ(es_undo(doc.e()), 0);
}

TEST(LayerPropsHistoryTest, PreviewThenCommitIsOneStep) {
    Doc doc;
    doc.stroke(40.f);
    for (float v : {0.9f, 0.7f, 0.5f}) ASSERT_EQ(es_layer_set_opacity_preview(doc.e(), 1, v), ES_OK);
    ASSERT_EQ(doc.set(0.5f), ES_OK);
    ASSERT_EQ(es_undo(doc.e()), 1);
    EXPECT_FLOAT_EQ(doc.layer().opacity, 1.f);
    const Image drawn = doc.compose();
    ASSERT_EQ(es_undo(doc.e()), 1);   // le trait
    EXPECT_NE(doc.compose(), drawn);
}

TEST(LayerPropsHistoryTest, HistorySurvivesKillAndCheckpoint) {
    for (const bool close : {false, true}) {
        Doc doc;
        doc.stroke(40.f);
        ASSERT_EQ(doc.set(0.25f, ES_BLEND_SCREEN), ES_OK);
        ASSERT_EQ(doc.set(0.25f, ES_BLEND_SCREEN, 0), ES_OK);
        ASSERT_EQ(es_undo(doc.e()), 1);
        doc.stop(close);
        doc.start();
        EXPECT_EQ(doc.layer().visible, 1) << close;
        EXPECT_FLOAT_EQ(doc.layer().opacity, 0.25f);
        ASSERT_EQ(es_undo(doc.e()), 1) << close;
        EXPECT_FLOAT_EQ(doc.layer().opacity, 1.f);
        EXPECT_EQ(doc.layer().blend_mode, ES_BLEND_NORMAL);
        ASSERT_EQ(es_redo(doc.e()), 1);
        EXPECT_EQ(doc.layer().blend_mode, ES_BLEND_SCREEN);
        ASSERT_EQ(es_undo(doc.e()), 1);
        ASSERT_EQ(es_undo(doc.e()), 1);   // le trait
        EXPECT_EQ(es_undo(doc.e()), 0);
    }
}

TEST(LayerPropsHistoryTest, AnOldReaderReplaysTheSamePicture) {
    Doc doc;
    doc.stroke(30.f);
    ASSERT_EQ(doc.set(0.5f), ES_OK);
    doc.stroke(60.f);
    ASSERT_EQ(es_undo(doc.e()), 1);   // le second trait
    ASSERT_EQ(es_undo(doc.e()), 1);   // l'opacité
    ASSERT_EQ(es_undo(doc.e()), 1);   // le premier trait
    ASSERT_EQ(es_redo(doc.e()), 1);
    ASSERT_EQ(es_redo(doc.e()), 1);
    ASSERT_EQ(es_redo(doc.e()), 1);
    ASSERT_EQ(es_undo(doc.e()), 1);
    ASSERT_EQ(doc.set(0.8f, ES_BLEND_MULTIPLY), ES_OK);   // vide la pile de rétablissement
    EXPECT_EQ(es_redo(doc.e()), 0);
    ASSERT_EQ(es_undo(doc.e()), 1);
    ASSERT_EQ(es_undo(doc.e()), 1);
    const Image direct = doc.compose();
    const float opacity = doc.layer().opacity;

    // Rien au-delà du type 26 (v1.3.1 tronque), hors provenance déjà écrite par les dessins neufs.
    for (const auto& r : doc.journal()) {
        if (r.type != RecordType::PROVENANCE_GENESIS && r.type != RecordType::PROVENANCE_SESSION) {
            EXPECT_LE(static_cast<int>(r.type), 26);
        }
    }
    const std::vector<JournalRecord> records = doc.journal();
    for (const bool old : {false, true}) {
        Doc replay;
        replay.stop(false);
        replay.rewriteJournal(old ? asOldReader(records) : records);
        replay.start();
        EXPECT_EQ(replay.compose(), direct) << "ancien lecteur " << old;
        EXPECT_FLOAT_EQ(replay.layer().opacity, opacity);
    }
}

// Journal écrit avant ce correctif : le réglage n'est pas une étape, « Annuler » garde son sens d'alors.
TEST(LayerPropsHistoryTest, AnOldJournalReplaysAsBefore) {
    Doc doc;
    doc.stroke(40.f);
    ASSERT_EQ(doc.set(0.25f), ES_OK);
    const std::vector<JournalRecord> old = asOldReader(doc.journal());
    Doc replay;
    replay.stop(false);
    replay.rewriteJournal(old);
    replay.start();
    ASSERT_EQ(es_undo(replay.e()), 1);
    EXPECT_FLOAT_EQ(replay.layer().opacity, 0.25f);
    EXPECT_EQ(es_undo(replay.e()), 0);
}

// Une appli publiée reprend un dessin récent puis annule : son UNDO vise un trait, jamais le réglage.
TEST(LayerPropsHistoryTest, AnUndoWrittenByAnOldAppTargetsTheStroke) {
    Doc doc;
    doc.stroke(40.f);
    ASSERT_EQ(doc.set(0.25f), ES_OK);
    std::vector<JournalRecord> records = doc.journal();
    records.push_back(JournalRecord{RecordType::UNDO, records.back().seq + 1u, {2u}});
    Doc replay;
    replay.stop(false);
    replay.rewriteJournal(records);
    replay.start();
    EXPECT_FLOAT_EQ(replay.layer().opacity, 0.25f);
    const Image blank = replay.compose();
    Doc empty;
    EXPECT_EQ(blank, empty.compose());
}

}  // namespace
}  // namespace esquisse

namespace esquisse {
namespace {

// Un calque supprimé emporte ses étapes de réglage : « Annuler » passe à la précédente.
TEST(LayerPropsHistoryTest, RemovingTheLayerDropsItsSettingSteps) {
    Doc doc;
    doc.stroke(40.f);
    const int second = es_layer_add(doc.e(), 1);
    ASSERT_GT(second, 0);
    ASSERT_EQ(es_layer_set_props(doc.e(), second, 0.5f, ES_BLEND_NORMAL, 1, 0, 0), ES_OK);
    ASSERT_EQ(es_layer_remove(doc.e(), second), ES_OK);
    ASSERT_EQ(es_undo(doc.e()), 1);   // le trait
    EXPECT_EQ(es_undo(doc.e()), 0);
}

}  // namespace
}  // namespace esquisse

namespace esquisse {
namespace {

// Une variante créée juste après un réglage, ou après son annulation, garde la même pile d'annulation.
TEST(LayerPropsHistoryTest, AForkKeepsTheSettingStep) {
    for (const bool undone : {false, true}) {
        test::TempDir dest;   // détruit après le document qui l'occupe
        Doc doc;
        doc.stroke(40.f);
        ASSERT_EQ(doc.set(0.25f), ES_OK);
        if (undone) ASSERT_EQ(es_undo(doc.e()), 1);
        ASSERT_EQ(es_history_fork(doc.e(), es_history_count(doc.e()), dest.path().c_str()), ES_OK);
        ASSERT_EQ(es_doc_close(doc.e()), ES_OK);
        ASSERT_EQ(es_doc_open(doc.e(), dest.path().c_str()), ES_OK);
        if (undone) {
            EXPECT_FLOAT_EQ(doc.layer().opacity, 1.f);
            // Une variante part d'un point de reprise, qui ne garde pas le rétablissement (comme pour un trait).
            EXPECT_EQ(es_redo(doc.e()), 0);
            ASSERT_EQ(es_undo(doc.e()), 1);   // le trait, pas le réglage déjà annulé
            EXPECT_FLOAT_EQ(doc.layer().opacity, 1.f);
        } else {
            ASSERT_EQ(es_undo(doc.e()), 1);
            EXPECT_FLOAT_EQ(doc.layer().opacity, 1.f);
        }
    }
}

}  // namespace
}  // namespace esquisse

namespace esquisse {
namespace {

// Le point de reprise ne garde pas le rétablissement : sa marque doit suffire à refaire l'étape après un arrêt brutal.
TEST(LayerPropsHistoryTest, ARedoAfterACheckpointStaysUndoableAfterAKill) {
    for (const int steps : {1, 2}) {
        Doc doc;
        doc.stroke(40.f);
        const Image drawn = doc.compose();
        ASSERT_EQ(doc.set(0.5f), ES_OK);
        if (steps == 2) ASSERT_EQ(doc.set(0.25f, ES_BLEND_SCREEN), ES_OK);
        for (int i = 0; i < steps; ++i) ASSERT_EQ(es_undo(doc.e()), 1);
        ASSERT_EQ(es_doc_checkpoint(doc.e()), ES_OK);
        for (int i = 0; i < steps; ++i) ASSERT_EQ(es_redo(doc.e()), 1);
        doc.stop(false);
        doc.start();
        EXPECT_FLOAT_EQ(doc.layer().opacity, steps == 2 ? 0.25f : 0.5f);
        if (steps == 2) {
            ASSERT_EQ(es_undo(doc.e()), 1);
            EXPECT_FLOAT_EQ(doc.layer().opacity, 0.5f);
            EXPECT_EQ(doc.layer().blend_mode, ES_BLEND_NORMAL);
        }
        ASSERT_EQ(es_undo(doc.e()), 1);
        EXPECT_FLOAT_EQ(doc.layer().opacity, 1.f) << steps;
        EXPECT_EQ(doc.compose(), drawn) << steps;
    }
}

// Une appli publiée garde son rétablissement après un réglage : son REDO doit encore retrouver le trait.
TEST(LayerPropsHistoryTest, ARedoWrittenByAnOldAppStillRestoresTheStroke) {
    Doc doc;
    doc.stroke(40.f);
    ASSERT_EQ(es_undo(doc.e()), 1);
    ASSERT_EQ(doc.set(0.5f), ES_OK);
    EXPECT_EQ(es_redo(doc.e()), 0);
    std::vector<JournalRecord> records = doc.journal();
    records.push_back(JournalRecord{RecordType::REDO, records.back().seq + 1u, {2u}});
    Image images[2];
    for (const bool old : {false, true}) {
        Doc replay;
        replay.stop(false);
        replay.rewriteJournal(old ? asOldReader(records) : records);
        replay.start();
        images[old ? 1 : 0] = replay.compose();
        EXPECT_FLOAT_EQ(replay.layer().opacity, 0.5f);
    }
    EXPECT_EQ(images[0], images[1]);
    Doc empty;
    EXPECT_NE(images[0], empty.compose());
}

// Sans REDO d'une ancienne appli, rouvrir ne rend pas le rétablissement abandonné par le réglage.
TEST(LayerPropsHistoryTest, ReopeningDoesNotBringBackAnAbandonedRedo) {
    Doc doc;
    doc.stroke(40.f);
    ASSERT_EQ(es_undo(doc.e()), 1);
    ASSERT_EQ(doc.set(0.5f), ES_OK);
    doc.stop(false);
    doc.start();
    EXPECT_EQ(es_history_state(doc.e()) & ES_HISTORY_CAN_REDO, 0);
    EXPECT_EQ(es_redo(doc.e()), 0);
}

// Une appli publiée ne compte pas les réglages dans sa limite de 200 étapes : son UNDO doit encore retrouver le trait.
TEST(LayerPropsHistoryTest, AnOldUndoStillFindsTheStrokeAtTheStepLimit) {
    for (const int settings : {199, 200, 201}) {
        Doc doc;
        doc.stroke(40.f);
        for (int i = 0; i < settings; ++i) ASSERT_EQ(doc.set(i % 2 == 0 ? 0.25f : 0.5f), ES_OK);
        std::vector<JournalRecord> records = doc.journal();
        records.push_back(JournalRecord{RecordType::UNDO, records.back().seq + 1u, {2u}});
        Image images[2];
        for (const bool old : {false, true}) {
            Doc replay;
            replay.stop(false);
            replay.rewriteJournal(old ? asOldReader(records) : records);
            replay.start();
            images[old ? 1 : 0] = replay.compose();
        }
        Doc empty;
        EXPECT_EQ(images[0], images[1]) << settings;
        EXPECT_EQ(images[0], empty.compose()) << settings;
    }
}

// Après le rejeu, l'historique exposé revient à la limite de 200 étapes, comme en direct.
TEST(LayerPropsHistoryTest, ReopeningKeepsTheStepLimit) {
    for (const int undone : {0, 1}) {
        Doc doc;
        doc.stroke(40.f);
        for (int i = 0; i < 200; ++i) ASSERT_EQ(doc.set(i % 2 == 0 ? 0.25f : 0.5f), ES_OK);
        for (int i = 0; i < undone; ++i) ASSERT_EQ(es_undo(doc.e()), 1);
        const Image before = doc.compose();
        doc.stop(false);
        doc.start();
        EXPECT_EQ(doc.compose(), before) << undone;
        for (int i = undone; i < 200; ++i) ASSERT_EQ(es_undo(doc.e()), 1) << undone;
        EXPECT_EQ(es_undo(doc.e()), 0) << undone;
    }
}

// Un trait évincé en direct le reste à la réouverture, même si un nouveau réglage a ensuite raccourci l'historique.
TEST(LayerPropsHistoryTest, ReopeningDoesNotBringBackAnEvictedStroke) {
    for (const bool fork : {false, true}) {
        test::TempDir dest;   // détruit après le document qui l'occupe
        Doc doc;
        doc.stroke(40.f);
        const Image drawn = doc.compose();
        for (int i = 0; i < 200; ++i) ASSERT_EQ(doc.set(i % 2 == 0 ? 0.25f : 0.5f), ES_OK);
        ASSERT_EQ(es_undo(doc.e()), 1);
        ASSERT_EQ(es_undo(doc.e()), 1);
        ASSERT_EQ(doc.set(0.75f), ES_OK);
        doc.stop(false);
        doc.start();
        if (fork) {
            ASSERT_EQ(es_history_fork(doc.e(), es_history_count(doc.e()), dest.path().c_str()), ES_OK);
            ASSERT_EQ(es_doc_close(doc.e()), ES_OK);
            ASSERT_EQ(es_doc_open(doc.e(), dest.path().c_str()), ES_OK);
        }
        for (int i = 0; i < 199; ++i) ASSERT_EQ(es_undo(doc.e()), 1) << fork;
        EXPECT_EQ(es_undo(doc.e()), 0) << fork;
        EXPECT_EQ(doc.compose(), drawn) << fork;
    }
}

// L'UNDO d'une ancienne appli annule bien le trait évincé, sans l'ajouter aux 200 rétablissements.
TEST(LayerPropsHistoryTest, AnOldUndoDoesNotGrowTheRedoStackPastTheLimit) {
    Doc doc;
    doc.stroke(40.f);
    for (int i = 0; i < 200; ++i) ASSERT_EQ(doc.set(i % 2 == 0 ? 0.25f : 0.5f), ES_OK);
    for (int i = 0; i < 200; ++i) ASSERT_EQ(es_undo(doc.e()), 1);
    std::vector<JournalRecord> records = doc.journal();
    records.push_back(JournalRecord{RecordType::UNDO, records.back().seq + 1u, {2u}});
    Doc replay;
    replay.stop(false);
    replay.rewriteJournal(records);
    replay.start();
    Doc empty;
    EXPECT_EQ(replay.compose(), empty.compose());
    for (int i = 0; i < 200; ++i) ASSERT_EQ(es_redo(replay.e()), 1);
    EXPECT_EQ(es_redo(replay.e()), 0);
}

// Annulé puis rétabli par une ancienne appli : le trait revient à l'image, pas dans l'historique d'où il était sorti.
TEST(LayerPropsHistoryTest, AnOldUndoRedoLeavesAnEvictedStrokeEvicted) {
    Doc doc;
    doc.stroke(40.f);
    const Image drawn = doc.compose();
    for (int i = 0; i < 200; ++i) ASSERT_EQ(doc.set(i % 2 == 0 ? 0.25f : 0.5f), ES_OK);
    std::vector<JournalRecord> records = doc.journal();
    records.push_back(JournalRecord{RecordType::UNDO, records.back().seq + 1u, {2u}});
    records.push_back(JournalRecord{RecordType::REDO, records.back().seq + 1u, {2u}});
    Doc replay;
    replay.stop(false);
    replay.rewriteJournal(records);
    replay.start();
    for (int i = 0; i < 200; ++i) ASSERT_EQ(es_undo(replay.e()), 1);
    EXPECT_EQ(es_undo(replay.e()), 0);
    EXPECT_EQ(replay.compose(), drawn);
}

TEST(LayerPropsHistoryTest, OnlyAHistoryWithASettingStepNeedsVersion14) {
    for (const bool withStep : {false, true}) {
        Doc doc;
        doc.stroke(40.f);
        if (withStep) ASSERT_EQ(doc.set(0.5f), ES_OK);
        ASSERT_EQ(es_doc_checkpoint(doc.e()), ES_OK);
        const std::vector<std::uint8_t> bytes = doc.state();
        ASSERT_FALSE(bytes.empty());
        EXPECT_EQ(bytes[0] == kDocStateVersionWithPropsHistory, withStep) << static_cast<int>(bytes[0]);
        DocState out;
        EXPECT_EQ(deserializeDocState(bytes.data(), bytes.size(), out, kDocStateVersionWithSheetLinks),
                  withStep ? DocStatus::UnsupportedVersion : DocStatus::Ok);
    }
}

}  // namespace
}  // namespace esquisse
