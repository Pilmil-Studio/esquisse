// Authenticité (specs/evolutions/20) côté moteur : genèse, sessions, reprise, variantes, imports et API C.
#include <gtest/gtest.h>

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

#include "../doc/test_temp_dir.hpp"
#include "core/Engine.hpp"
#include "doc/journal.hpp"
#include "esquisse_engine.h"
#include "render_cpu/CpuRenderBackend.hpp"

namespace esquisse {
namespace {

namespace fs = std::filesystem;

constexpr float kView[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
constexpr int kW = 300;
constexpr int kH = 200;
constexpr std::int64_t kNoon = 1'766'664'000;

struct Doc {
    CpuRenderBackend backend;
    std::unique_ptr<Engine> e;

    explicit Doc(const std::string& dir, bool gl = true) {
        es_config cfg{};
        cfg.canvas_w = kW;
        cfg.canvas_h = kH;
        cfg.budget_bytes = 24u * 1024u * 1024u;
        cfg.dp_per_px = 1.0f;
        e = std::make_unique<Engine>(cfg, &backend);
        if (gl) {
            EXPECT_EQ(e->glInit(), ES_OK);
        }
        EXPECT_EQ(e->openDocument(dir.c_str()), ES_OK);
    }
    Engine* operator->() { return e.get(); }
};

es_raw_sample raw(float x, float y, double t, float pressure) {
    es_raw_sample s{};
    s.sx = x;
    s.sy = y;
    s.t_ms = t;
    s.pressure = pressure;
    s.touch_major = -1.0f;
    return s;
}

void beginAndMove(Engine& e, int i) {
    const float y = 20.0f + static_cast<float>((i * 23) % 150);
    const es_raw_sample first = raw(20.0f, y, 0.0, 0.6f);
    ASSERT_EQ(e.beginStroke(ES_BRUSH_PEN, 4.0f, 0xFF203040u, 1.0f, static_cast<std::uint64_t>(i + 1), kView, &first),
              ES_OK);
    std::vector<es_raw_sample> pts;
    for (int k = 1; k <= 8; ++k) {
        pts.push_back(raw(20.0f + 20.0f * static_cast<float>(k), y + static_cast<float>(k % 3), k * 10.0, 0.6f));
    }
    ASSERT_EQ(e.addStrokeSamples(pts.data(), static_cast<int>(pts.size())), ES_OK);
}

void stroke(Engine& e, int i) {
    beginAndMove(e, i);
    ASSERT_EQ(e.endStroke(), ES_OK);
}

std::vector<std::uint8_t> pixels(Engine& e) {
    std::vector<std::uint8_t> out(static_cast<std::size_t>(kW) * kH * 4u);
    EXPECT_EQ(e.exportBand(1.0f, 0, kH, out.data()), ES_OK);
    return out;
}

es_provenance_summary summary(Engine& e) {
    es_provenance_summary s{};
    s.struct_size = sizeof(s);
    EXPECT_EQ(e.getProvenanceSummary(&s), ES_OK);
    return s;
}

std::vector<JournalRecord> journalOf(const std::string& dir) {
    return JournalReader::readFrom(dir + "/journal.bin", 0).records;
}

ProvenanceChain rehash(const std::string& dir) {
    ProvenanceChain c;
    for (const JournalRecord& r : journalOf(dir)) {
        c.advance(r.type, r.seq, r.payload.data(), r.payload.size());
    }
    return c;
}

es_provenance_manifest_params manifestParams() {
    es_provenance_manifest_params p{};
    p.struct_size = sizeof(p);
    p.engine_version = "1.5.0";
    p.platform = "test-x86_64";
    p.with_paper = 1;
    p.artifact_format = "png";
    p.sealed_utc_epoch_s = kNoon;
    return p;
}

void copyDir(const std::string& from, const std::string& to) {
    fs::copy(from, to, fs::copy_options::recursive | fs::copy_options::overwrite_existing);
}

void copyFixture(const char* name, const std::string& to) {
    copyDir((fs::path(__FILE__).parent_path().parent_path() / "doc" / "fixtures" / name).string(), to);
}

std::uint8_t stateVersion(const std::string& dir) {
    std::ifstream f(dir + "/state.bin", std::ios::binary);
    return static_cast<std::uint8_t>(f.get());
}

TEST(ProvenanceEngineTest, NewDocumentStartsWithAGenesisThatIsNotAStep) {
    test::TempDir dir;
    Doc d(dir.path());
    EXPECT_EQ(d->historyCount(), 0);
    const std::vector<JournalRecord> records = journalOf(dir.path());
    ASSERT_EQ(records.size(), 1u);
    EXPECT_EQ(records[0].type, RecordType::PROVENANCE_GENESIS);
    EXPECT_EQ(records[0].seq, 1u);
    const es_provenance_summary s = summary(*d.e);
    EXPECT_EQ(s.state, ES_PROVENANCE_CHAINED);
    EXPECT_EQ(s.genesis_mode, ES_GENESIS_BLANK);
    EXPECT_EQ(s.last_seq, 1u);
    EXPECT_EQ(std::strlen(s.document_id), 36u);
    EXPECT_EQ(stateVersion(dir.path()), kDocStateVersionWithProvenance);

    ASSERT_NO_FATAL_FAILURE(stroke(*d.e, 0));
    EXPECT_EQ(d->historyCount(), 1);
    ASSERT_EQ(d->closeDocument(), ES_OK);

    Doc again(dir.path());
    EXPECT_STREQ(summary(*again.e).document_id, s.document_id);
    EXPECT_EQ(again->provenanceChain(), rehash(dir.path()));
}

TEST(ProvenanceEngineTest, LinkedLayerKeepsTheChainAcrossReopening) {
    test::TempDir dir;
    Doc d(dir.path());
    ASSERT_NO_FATAL_FAILURE(stroke(*d.e, 0));
    const int linked = d->addLinkedRasterLayer(1, 1);
    ASSERT_GT(linked, 0);
    ASSERT_EQ(d->closeDocument(), ES_OK);
    EXPECT_EQ(stateVersion(dir.path()), kDocStateVersionWithRasterLinks);

    Doc again(dir.path());
    EXPECT_EQ(summary(*again.e).state, ES_PROVENANCE_CHAINED);
    EXPECT_EQ(again->linkedRasterSource(linked), 1);
    EXPECT_EQ(again->provenanceChain(), rehash(dir.path()));
}

TEST(ProvenanceEngineTest, SealedOraKeepsLinkedLayerPixels) {
    test::TempDir dir;
    Doc d(dir.path());
    ASSERT_EQ(d->fill(15.f, 15.f, 0xFFFF0000u, 0.f, 0, false), ES_OK);
    const int linked = d->addLinkedRasterLayer(1, 1);
    ASSERT_GT(linked, 0);
    ASSERT_EQ(d->setLayerVisibility({{1, false}}), ES_OK);
    ASSERT_EQ(d->setLayerProps(1, 1.f, ES_BLEND_NORMAL, false, false, false), ES_OK);
    es_provenance_export_params params{};
    params.struct_size = sizeof(params);
    params.engine_version = "1.5.0";
    params.platform = "test-x86_64";
    params.with_paper = 1;
    params.sealed_utc_epoch_s = kNoon;
    params.sign_fn = [](const std::uint8_t*, std::size_t, std::uint8_t* out, std::size_t capacity,
                        std::size_t* length, void*) -> int {
        const char envelope[] = "{}";
        *length = sizeof(envelope) - 1;
        if (capacity < *length) return ES_ERR_LIMIT;
        std::memcpy(out, envelope, *length);
        return ES_OK;
    };
    const std::string ora = dir.file("sealed.ora");
    ASSERT_EQ(d->exportOraWithProvenance(ora.c_str(), &params), ES_OK);

    test::TempDir imported;
    char warnings[256];
    ASSERT_EQ(Engine::importDocument(ora.c_str(), imported.path().c_str(), 4096, warnings, sizeof(warnings)), ES_OK);
    Doc copy(imported.path());
    std::uint32_t argb = 0;
    es_layer_info top{};
    ASSERT_EQ(copy->getLayerInfo(copy->layerCount() - 1, &top), ES_OK);
    ASSERT_EQ(copy->pickColorLayer(15.f, 15.f, static_cast<int>(top.id), &argb), ES_OK);
    EXPECT_EQ(argb, 0xFFFF0000u);
}

TEST(ProvenanceEngineTest, InterruptedCreationIsRestarted) {
    test::TempDir dir;
    { Doc d(dir.path()); }
    // Arrêt brutal entre la genèse et state.bin.
    ASSERT_TRUE(fs::remove(dir.file("state.bin")));
    Doc d(dir.path());
    EXPECT_EQ(journalOf(dir.path()).size(), 1u);
    EXPECT_EQ(summary(*d.e).state, ES_PROVENANCE_CHAINED);
    EXPECT_EQ(d->provenanceChain(), rehash(dir.path()));
}

TEST(ProvenanceEngineTest, LegacyDocumentStaysUsableAndUnchained) {
    for (const char* name : {"doc_v1", "doc_v2", "doc_v3_masque"}) {
        test::TempDir dir;
        copyFixture(name, dir.path());
        Doc d(dir.path());
        const std::size_t before = journalOf(dir.path()).size();
        EXPECT_EQ(summary(*d.e).state, ES_PROVENANCE_LEGACY_UNCHAINED) << name;
        EXPECT_EQ(d->recordProvenanceSession(ES_PROVENANCE_SESSION_OPEN, 0, kNoon, "1.5.0", "test"), ES_OK);
        EXPECT_EQ(journalOf(dir.path()).size(), before) << "aucune session dans un ancien journal";
        ASSERT_EQ(d->setNextStrokeInputMeta(ES_INPUT_SOURCE_STYLUS, 0, 0), ES_OK);
        ASSERT_NO_FATAL_FAILURE(stroke(*d.e, 1));
        std::string manifest;
        const es_provenance_manifest_params p = manifestParams();
        EXPECT_EQ(d->prepareProvenanceManifest(&p, manifest), ES_ERR_UNSUPPORTED);
        ASSERT_EQ(d->closeDocument(), ES_OK);
        // Rien qu'une version antérieure de l'appli ne sache relire.
        EXPECT_LT(stateVersion(dir.path()), kDocStateVersionWithProvenance);
        for (const JournalRecord& r : journalOf(dir.path())) {
            EXPECT_LT(static_cast<int>(r.type), 27);
            if (r.type == RecordType::STROKE_BEGIN) {
                EXPECT_LT(r.payload[0], 9);
            } else if (r.type == RecordType::STROKE_END) {
                EXPECT_EQ(r.payload.size(), 1u);
            }
        }
        Doc again(dir.path());
        EXPECT_EQ(summary(*again.e).state, ES_PROVENANCE_LEGACY_UNCHAINED) << name;
    }
}

TEST(ProvenanceEngineTest, SessionAndInputMetadataFeedTheCounters) {
    test::TempDir dir;
    Doc d(dir.path());
    EXPECT_EQ(d->recordProvenanceSession(ES_PROVENANCE_SESSION_CLOSE, 0, kNoon, nullptr, nullptr), ES_ERR_STATE);
    ASSERT_EQ(d->recordProvenanceSession(ES_PROVENANCE_SESSION_OPEN, 0, kNoon, "1.5.0", "test-x86_64"), ES_OK);
    const std::uint8_t stylus = ES_INPUT_SOURCE_STYLUS | ES_INPUT_HARDWARE_PRESSURE | ES_INPUT_HARDWARE_TILT |
                                ES_INPUT_OS_VERIFIED;
    ASSERT_EQ(d->setNextStrokeInputMeta(stylus, 0, 0), ES_OK);
    beginAndMove(*d.e, 0);
    EXPECT_EQ(d->recordProvenanceSession(ES_PROVENANCE_SESSION_CLOSE, 1, kNoon, nullptr, nullptr), ES_ERR_STATE);
    ASSERT_EQ(d->setNextStrokeInputMeta(0, 80, 0), ES_OK);   // durée connue au lever
    ASSERT_EQ(d->endStroke(), ES_OK);
    ASSERT_EQ(d->setNextStrokeInputMeta(ES_INPUT_SOURCE_FINGER | ES_INPUT_ACCESSIBILITY | ES_INPUT_OBSCURED, 120, 600),
              ES_OK);
    ASSERT_NO_FATAL_FAILURE(stroke(*d.e, 1));
    ASSERT_NO_FATAL_FAILURE(stroke(*d.e, 2));   // les métadonnées ne valent que pour un trait
    ASSERT_EQ(d->recordProvenanceSession(ES_PROVENANCE_SESSION_CLOSE, 90'000, kNoon + 90, nullptr, nullptr), ES_OK);

    const es_provenance_summary s = summary(*d.e);
    EXPECT_EQ(s.session_count, 1u);
    EXPECT_EQ(s.stroke_count, 3u);
    EXPECT_EQ(s.active_draw_duration_ms, 90'000u);
    EXPECT_EQ(s.strokes_by_input[ES_INPUT_SOURCE_UNKNOWN], 1u);
    EXPECT_EQ(s.strokes_by_input[ES_INPUT_SOURCE_FINGER], 1u);
    EXPECT_EQ(s.strokes_by_input[ES_INPUT_SOURCE_STYLUS], 1u);
    EXPECT_EQ(s.os_verified_event_count, 1u);
    EXPECT_EQ(s.accessibility_generated_count, 1u);
    EXPECT_EQ(s.obscured_window_count, 1u);
    EXPECT_GT(s.samples_with_hardware_pressure, 0u);
    EXPECT_LT(s.samples_with_hardware_pressure, s.total_sample_count);
    EXPECT_EQ(d->historyCount(), 3);

    // Agrégats du premier trait, comparés à un calcul indépendant sur les échantillons journalisés.
    const std::vector<JournalRecord> records = journalOf(dir.path());
    std::vector<StrokeSample> all;
    StrokeEndPayload end;
    for (const JournalRecord& r : records) {
        if (r.type == RecordType::STROKE_SAMPLES) {
            std::vector<StrokeSample> chunk;
            ASSERT_TRUE(decodeStrokeSamples(r.payload, chunk));
            all.insert(all.end(), chunk.begin(), chunk.end());
        } else if (r.type == RecordType::STROKE_END) {
            ASSERT_TRUE(decodeStrokeEnd(r.payload, end));
            break;
        }
    }
    ASSERT_GT(all.size(), 2u);
    double sum = 0.0;
    double sq = 0.0;
    double length = 0.0;
    for (std::size_t i = 0; i < all.size(); ++i) {
        sum += all[i].pressure * 1000.0;
        sq += all[i].pressure * 1000.0 * all[i].pressure * 1000.0;
        if (i > 0) length += std::hypot(all[i].x - all[i - 1].x, all[i].y - all[i - 1].y);
    }
    const double n = static_cast<double>(all.size());
    const double speed = length / (all.back().t - all.front().t) * 1000.0;
    EXPECT_EQ(end.monoDurationMs, 80u);
    EXPECT_NEAR(end.pressureMeanMilli, sum / n, 1.0);
    EXPECT_NEAR(end.pressureM2Scaled, sq / n - sum / n * sum / n, 3.0 + 0.02 * end.pressureM2Scaled);
    EXPECT_NEAR(end.speedMeanPxS, speed, 0.02 * speed + 2.0);
    EXPECT_EQ(s.pressure_mean_milli, end.pressureMeanMilli);
    EXPECT_GT(s.speed_mean_px_s, 0u);
    EXPECT_GT(s.pause_p90_ms, 0u);
}

TEST(ProvenanceEngineTest, SessionsAreInvisibleToReplayPreviewAndTimelapse) {
    test::TempDir with;
    test::TempDir without;
    Doc a(with.path());
    Doc b(without.path());
    for (int i = 0; i < 6; ++i) {
        ASSERT_EQ(a->recordProvenanceSession(ES_PROVENANCE_SESSION_OPEN, 0, kNoon, "1.5.0", "test"), ES_OK);
        ASSERT_NO_FATAL_FAILURE(stroke(*a.e, i));
        ASSERT_NO_FATAL_FAILURE(stroke(*b.e, i));
        ASSERT_EQ(a->recordProvenanceSession(ES_PROVENANCE_SESSION_CLOSE, 10, kNoon, nullptr, nullptr), ES_OK);
    }
    // Retrait sélectif, session intercalée, puis annulation : l'aperçu doit reconnaître les deux étapes voisines.
    for (Doc* d : {&a, &b}) {
        ASSERT_GE((*d)->historySelectiveUndo(2), 0);
        ASSERT_EQ((*d)->recordProvenanceSession(ES_PROVENANCE_SESSION_OPEN, 0, kNoon, "", ""), ES_OK);
        ASSERT_GE((*d)->undo(), 0);
        EXPECT_EQ((*d)->historyCount(), 8);
    }
    EXPECT_EQ(pixels(*a.e), pixels(*b.e));
    EXPECT_EQ(a->historyCanSelectiveUndo(2), b->historyCanSelectiveUndo(2));
    EXPECT_EQ(a->historyMarkers(nullptr, 0), b->historyMarkers(nullptr, 0));
    std::vector<std::uint8_t> pa(64 * 64 * 4), pb(64 * 64 * 4), ref(64 * 64 * 4);
    int w = 0;
    int h = 0;
    for (int step = 0; step <= 8; ++step) {
        ASSERT_EQ(a->historyPreview(step, 64, pa.data(), &w, &h), ES_OK);
        ASSERT_EQ(b->historyPreview(step, 64, pb.data(), &w, &h), ES_OK);
        ASSERT_EQ(a->historyPreviewReference(step, 64, ref.data(), &w, &h), ES_OK);
        EXPECT_EQ(pa, pb) << step;
        EXPECT_EQ(pa, ref) << step;
    }
    const auto frames = [&](Doc& d) {
        std::vector<std::vector<std::uint8_t>> out;
        EXPECT_EQ(d->timelapseOpen(64, 1), ES_OK);
        while (d->timelapseNext(pa.data(), &w, &h) == 1) out.push_back(pa);
        d->timelapseClose();
        return out;
    };
    EXPECT_EQ(frames(a), frames(b));
}

TEST(ProvenanceEngineTest, ResumesAfterACrashWithTheSameHeadAsAFullRehash) {
    test::TempDir dir;
    test::TempDir crashed;
    std::vector<std::uint8_t> expected;
    {
        Doc d(dir.path());
        ASSERT_EQ(d->recordProvenanceSession(ES_PROVENANCE_SESSION_OPEN, 0, kNoon, "1.5.0", "test"), ES_OK);
        for (int i = 0; i < 4; ++i) ASSERT_NO_FATAL_FAILURE(stroke(*d.e, i));
        ASSERT_EQ(d->checkpoint(), ES_OK);
        ASSERT_NO_FATAL_FAILURE(stroke(*d.e, 4));
        ASSERT_GE(d->undo(), 0);
        ASSERT_NO_FATAL_FAILURE(stroke(*d.e, 5));
        expected = pixels(*d.e);
        ASSERT_NO_FATAL_FAILURE(beginAndMove(*d.e, 6));   // trait ouvert au moment de l'arrêt
        copyDir(dir.path(), crashed.path());
    }
    const std::string journal = crashed.file("journal.bin");
    fs::resize_file(journal, fs::file_size(journal) - 5);

    // Avec rendu, puis sans (rejeu différé jusqu'à glInit).
    for (const bool gl : {true, false}) {
        test::TempDir copy;
        copyDir(crashed.path(), copy.path());
        Doc d(copy.path(), gl);
        EXPECT_EQ(d->provenanceChain(), rehash(copy.path()));
        ASSERT_EQ(d->recordProvenanceSession(ES_PROVENANCE_SESSION_OPEN, 0, kNoon, "1.5.0", "test"), ES_OK);
        if (!gl) {
            ASSERT_EQ(d->glInit(), ES_OK);
        }
        EXPECT_EQ(pixels(*d.e), expected);
        ASSERT_NO_FATAL_FAILURE(stroke(*d.e, 7));
        const std::vector<std::uint8_t> after = pixels(*d.e);
        const ProvenanceChain chain = d->provenanceChain();
        ASSERT_EQ(d->closeDocument(), ES_OK);
        EXPECT_EQ(chain, rehash(copy.path()));
        Doc again(copy.path());
        EXPECT_EQ(again->provenanceChain(), chain);
        EXPECT_EQ(pixels(*again.e), after);
        std::string manifest;
        const es_provenance_manifest_params p = manifestParams();
        EXPECT_EQ(again->prepareProvenanceManifest(&p, manifest), ES_OK);
    }
}

TEST(ProvenanceEngineTest, JournalBehindABlankStateRecoversItsChain) {
    // Restauration d'archive de l'appli : state.bin vierge (version 2, seq 0) devant un journal complet.
    test::TempDir dir;
    std::vector<std::uint8_t> expected;
    {
        Doc d(dir.path());
        for (int i = 0; i < 3; ++i) ASSERT_NO_FATAL_FAILURE(stroke(*d.e, i));
        expected = pixels(*d.e);
        ASSERT_EQ(d->closeDocument(), ES_OK);
    }
    DocState blank;
    blank.canvas_width = kW;
    blank.canvas_height = kH;
    blank.layers = {LayerState{1u, 0, 1.0f, ES_BLEND_NORMAL, true, false, false, ""}};
    ASSERT_EQ(saveDocStateAtomic(dir.path(), blank), DocStatus::Ok);
    ASSERT_EQ(stateVersion(dir.path()), kDocStateVersion);
    Doc d(dir.path());
    EXPECT_EQ(pixels(*d.e), expected);
    EXPECT_EQ(summary(*d.e).state, ES_PROVENANCE_CHAINED);
    EXPECT_EQ(d->provenanceChain(), rehash(dir.path()));
}

TEST(ProvenanceEngineTest, VariantsAreLinkedToTheirParent) {
    test::TempDir parent;
    test::TempDir fork;
    Doc d(parent.path());
    for (int i = 0; i < 4; ++i) ASSERT_NO_FATAL_FAILURE(stroke(*d.e, i));
    ASSERT_EQ(d->historyFork(2, fork.path().c_str()), ES_OK);
    Doc v(fork.path());
    EXPECT_EQ(v->historyCount(), 2);
    const ProvenanceChain chain = v->provenanceChain();
    EXPECT_EQ(chain.genesisMode(), GenesisMode::ForkedVariant);
    EXPECT_EQ(chain, rehash(fork.path()));
    EXPECT_NE(chain.documentId(), d->provenanceChain().documentId());
    ProvenanceChain atFork;
    for (const JournalRecord& r : journalOf(parent.path())) {
        if (atFork.stats().strokeCount == 2) break;
        atFork.advance(r.type, r.seq, r.payload.data(), r.payload.size());
    }
    EXPECT_EQ(chain.initialStateHash(), atFork.chainHead());

    // Parent sans chaîne : la variante en a une, avec une empreinte de parent nulle.
    test::TempDir legacy;
    test::TempDir legacyFork;
    copyFixture("doc_v2", legacy.path());
    Doc old(legacy.path());
    const int steps = old->historyCount();
    ASSERT_EQ(old->historyFork(steps, legacyFork.path().c_str()), ES_OK);
    Doc lv(legacyFork.path());
    EXPECT_EQ(lv->historyCount(), steps);
    EXPECT_EQ(summary(*lv.e).state, ES_PROVENANCE_CHAINED);
    EXPECT_EQ(lv->provenanceChain().initialStateHash(), Digest256{});
    EXPECT_EQ(lv->provenanceChain(), rehash(legacyFork.path()));
}

TEST(ProvenanceEngineTest, ImportedDocumentsSealTheirInitialState) {
    test::TempDir dir;
    Doc d(dir.path());
    ASSERT_NO_FATAL_FAILURE(stroke(*d.e, 0));
    const std::string ora = dir.file("a.ora");
    const std::string psd = dir.file("a.psd");
    const std::string ora2 = dir.file("b.ora");
    ASSERT_EQ(d->exportOra(ora.c_str()), ES_OK);
    ASSERT_EQ(d->exportPsd(psd.c_str()), ES_OK);
    ASSERT_NO_FATAL_FAILURE(stroke(*d.e, 1));
    ASSERT_EQ(d->exportOra(ora2.c_str()), ES_OK);

    const auto importOf = [](const std::string& path, const test::TempDir& to) {
        char warnings[256];
        EXPECT_EQ(Engine::importDocument(path.c_str(), to.path().c_str(), 4096, warnings, sizeof(warnings)), ES_OK);
        Doc doc(to.path());
        EXPECT_EQ(doc->historyCount(), 0);
        EXPECT_EQ(doc->provenanceChain(), rehash(to.path()));
        std::string manifest;
        const es_provenance_manifest_params p = manifestParams();
        EXPECT_EQ(doc->prepareProvenanceManifest(&p, manifest), ES_OK);
        EXPECT_NE(manifest.find("digitalsourcetype/composite\""), std::string::npos);
        return doc->provenanceChain();
    };
    test::TempDir t1, t2, t3, t4;
    const ProvenanceChain c1 = importOf(ora, t1);
    const ProvenanceChain c2 = importOf(ora, t2);
    EXPECT_EQ(c1.genesisMode(), GenesisMode::ImportedOra);
    EXPECT_NE(c1.initialStateHash(), Digest256{});
    EXPECT_EQ(c1.initialStateHash(), c2.initialStateHash());
    EXPECT_NE(c1.documentId(), c2.documentId());
    EXPECT_NE(c1.initialStateHash(), importOf(ora2, t3).initialStateHash());
    EXPECT_EQ(importOf(psd, t4).genesisMode(), GenesisMode::ImportedPsd);
}

TEST(ProvenanceEngineTest, SvgImportIsDisclosedButHandDrawnVectorsAreNot) {
    test::TempDir dir;
    Doc d(dir.path());
    const std::string svg = dir.file("source.svg");
    std::ofstream(svg) << R"(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 64 64"><path d="M4 4L60 60" stroke="#000"/></svg>)";
    ASSERT_GT(d->vectorLayerAdd(0, -1), 0);
    EXPECT_EQ(d->provenanceChain().stats().disclosures.importRecordCount, 0u);

    ASSERT_GT(d->importSvgLayer(svg.c_str()), 0);
    const std::uint64_t importSeq = journalOf(dir.path()).back().seq;
    EXPECT_EQ(d->provenanceChain().stats().disclosures.importRecordSeqs, std::vector<std::uint64_t>{importSeq});
    es_provenance_manifest_params p = manifestParams();
    std::string m;
    ASSERT_EQ(d->prepareProvenanceManifest(&p, m), ES_OK);
    EXPECT_NE(m.find("digitalsourcetype/composite"), std::string::npos) << m;
}

TEST(ProvenanceEngineTest, ManifestDisclosesImportsAndRefusesAnAlteredJournal) {
    test::TempDir dir;
    Doc d(dir.path());
    ASSERT_NO_FATAL_FAILURE(stroke(*d.e, 0));
    const std::vector<std::uint8_t> image(16 * 16 * 4, 200);
    ASSERT_GT(d->importImage(image.data(), 16, 16, ES_IMPORT_NORMAL), 0);
    const std::uint64_t importSeq = journalOf(dir.path()).back().seq;
    es_provenance_manifest_params p = manifestParams();
    std::string m;
    ASSERT_EQ(d->prepareProvenanceManifest(&p, m), ES_OK);
    const std::string path = "assets/import_" + std::to_string(importSeq) + ".png";
    std::ifstream f(dir.file(path), std::ios::binary);
    const std::string content((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    EXPECT_NE(m.find("\"import_record_seqs\":[" + std::to_string(importSeq) + "]"), std::string::npos);
    EXPECT_NE(m.find("\"path\":\"" + path + "\",\"record_seq\":" + std::to_string(importSeq) +
                     ",\"resolved\":true,\"sha256\":\"" + Sha256::toHex(Sha256::hash(content)) + "\""),
              std::string::npos) << m;

    // Fichier disparu : signalé, jamais passé sous silence.
    ASSERT_TRUE(fs::remove(dir.file(path)));
    ASSERT_EQ(d->prepareProvenanceManifest(&p, m), ES_OK);
    EXPECT_NE(m.find("\"resolved\":false,\"sha256\":\"\""), std::string::npos);

    p.artifact_format = "bmp";
    EXPECT_EQ(d->prepareProvenanceManifest(&p, m), ES_ERR_ARGUMENT);
    p.artifact_format = "png";
    // Journal réécrit derrière le moteur, CRC compris : la chaîne ne le recouvre plus.
    std::vector<JournalRecord> records = journalOf(dir.path());
    records[1].payload[5] ^= 1u;
    fs::resize_file(dir.file("journal.bin"), 0);
    {
        JournalWriter w;
        ASSERT_EQ(w.open(dir.file("journal.bin")), DocStatus::Ok);
        for (const JournalRecord& r : records) ASSERT_EQ(w.append(r.type, r.seq, r.payload), DocStatus::Ok);
    }
    EXPECT_EQ(d->prepareProvenanceManifest(&p, m), ES_ERR_CORRUPTED);
}

TEST(ProvenanceEngineTest, StrokeRecordVersionsRoundTrip) {
    for (const bool masked : {false, true}) {
        for (const bool extended : {false, true}) {
            StrokeBeginPayload in{};
            in.layerId = 3;
            in.targetMask = masked;
            if (extended) {
                in.params.bitmapTipId = 12;
                in.hasWetSamplePos = true;
                in.wetSampleX = 4.0f;
            }
            const std::vector<std::uint8_t> old = encodeStrokeBegin(in);
            EXPECT_EQ(old[0], masked ? 7 : 5);
            in.inputSourceFlags = 0xEAu;
            const std::vector<std::uint8_t> v9 = encodeStrokeBegin(in);
            EXPECT_EQ(v9[0], 9);
            EXPECT_EQ(v9[98], 0xEAu);
            StrokeBeginPayload out{};
            ASSERT_TRUE(decodeStrokeBegin(v9, out));
            EXPECT_EQ(out.inputSourceFlags, 0xEAu);
            EXPECT_EQ(out.targetMask, masked);
            EXPECT_EQ(out.params.bitmapTipId, in.params.bitmapTipId);
            EXPECT_EQ(out.hasWetSamplePos, extended);
            ASSERT_TRUE(decodeStrokeBegin(old, out));
            EXPECT_EQ(out.inputSourceFlags, 0u);
        }
    }
    StrokeEndPayload end;
    EXPECT_EQ(encodeStrokeEnd(end), encodeEmptyRecordPayload());
    end.pressureMeanMilli = 777;
    end.interStrokePauseMs = 0x01020304u;
    const std::vector<std::uint8_t> v3 = encodeStrokeEnd(end);
    EXPECT_EQ(v3.size(), 19u);
    StrokeEndPayload back;
    ASSERT_TRUE(decodeStrokeEnd(v3, back));
    EXPECT_EQ(back.pressureMeanMilli, 777u);
    EXPECT_EQ(back.interStrokePauseMs, 0x01020304u);
    EXPECT_FALSE(decodeStrokeEnd({v3.begin(), v3.end() - 1}, back));
    EXPECT_FALSE(decodeStrokeEnd({}, back));
    ASSERT_TRUE(decodeStrokeEnd({1}, back));
    EXPECT_TRUE(back.isEmpty());
}

TEST(ProvenanceEngineTest, CApiGuardsAndBuffers) {
    es_provenance_summary s{};
    s.struct_size = sizeof(s);
    es_provenance_manifest_params p = manifestParams();
    std::size_t len = 123;
    EXPECT_EQ(es_provenance_set_stroke_input_meta(nullptr, 0, 0, 0), ES_ERR_ARGUMENT);
    EXPECT_EQ(es_provenance_record_session(nullptr, 1, 0, 0, nullptr, nullptr), ES_ERR_ARGUMENT);
    EXPECT_EQ(es_provenance_get_summary(nullptr, &s), ES_ERR_ARGUMENT);
    EXPECT_EQ(es_provenance_prepare_manifest(nullptr, &p, nullptr, 0, &len), ES_ERR_ARGUMENT);

    test::TempDir dir;
    CpuRenderBackend backend;
    es_config cfg{};
    cfg.canvas_w = kW;
    cfg.canvas_h = kH;
    cfg.budget_bytes = 24u * 1024u * 1024u;
    cfg.dp_per_px = 1.0f;
    es_engine* e = es_engine_create(&cfg, static_cast<RenderBackend*>(&backend));
    ASSERT_NE(e, nullptr);
    EXPECT_EQ(es_provenance_get_summary(e, &s), ES_ERR_STATE);
    EXPECT_EQ(es_provenance_record_session(e, 1, 0, 0, nullptr, nullptr), ES_ERR_STATE);
    EXPECT_EQ(es_provenance_set_stroke_input_meta(e, 1, 0, 0), ES_ERR_STATE);
    EXPECT_EQ(es_provenance_prepare_manifest(e, &p, nullptr, 0, &len), ES_ERR_STATE);
    ASSERT_EQ(es_gl_init(e), ES_OK);
    ASSERT_EQ(es_doc_open(e, dir.path().c_str()), ES_OK);

    EXPECT_EQ(es_provenance_record_session(e, 3, 0, 0, nullptr, nullptr), ES_ERR_ARGUMENT);
    EXPECT_EQ(es_provenance_record_session(e, 1, 0, 0, std::string(256, 'x').c_str(), nullptr), ES_ERR_ARGUMENT);
    EXPECT_EQ(es_provenance_record_session(e, 1, 0, kNoon, "1.5.0", "test"), ES_OK);
    EXPECT_EQ(es_provenance_get_summary(e, nullptr), ES_ERR_ARGUMENT);
    es_provenance_summary small{};
    small.struct_size = 8;
    EXPECT_EQ(es_provenance_get_summary(e, &small), ES_ERR_ARGUMENT);
    ASSERT_EQ(es_provenance_get_summary(e, &s), ES_OK);
    EXPECT_EQ(s.session_count, 1u);
    EXPECT_EQ(es_history_count(e), 0);

    EXPECT_EQ(es_provenance_prepare_manifest(e, nullptr, nullptr, 0, &len), ES_ERR_ARGUMENT);
    EXPECT_EQ(es_provenance_prepare_manifest(e, &p, nullptr, 0, nullptr), ES_ERR_ARGUMENT);
    p.engine_version = nullptr;   // reprise de la session
    ASSERT_EQ(es_provenance_prepare_manifest(e, &p, nullptr, 0, &len), ES_OK);
    ASSERT_GT(len, 1000u);
    std::vector<std::uint8_t> out(len, 0xAA);
    std::size_t needed = 0;
    EXPECT_EQ(es_provenance_prepare_manifest(e, &p, out.data(), len - 1, &needed), ES_ERR_ARGUMENT);
    EXPECT_EQ(needed, len);
    EXPECT_EQ(out[0], 0xAA);
    ASSERT_EQ(es_provenance_prepare_manifest(e, &p, out.data(), out.size(), &needed), ES_OK);
    const std::string manifest(out.begin(), out.end());
    EXPECT_NE(manifest.find("\"engine_version\":\"1.5.0\""), std::string::npos);
    EXPECT_EQ(manifest.back(), '}');
    es_engine_destroy(e);

    const std::uint8_t digest[32] = {1, 2, 3};
    const std::uint8_t nonce[8] = {9, 8, 7, 6, 5, 4, 3, 2};
    std::uint8_t tsq[69];
    EXPECT_EQ(es_provenance_build_tsq(nullptr, nonce, tsq, sizeof(tsq), &len), ES_ERR_ARGUMENT);
    EXPECT_EQ(es_provenance_build_tsq(digest, nullptr, tsq, sizeof(tsq), &len), ES_ERR_ARGUMENT);
    EXPECT_EQ(es_provenance_build_tsq(digest, nonce, tsq, sizeof(tsq), nullptr), ES_ERR_ARGUMENT);
    EXPECT_EQ(es_provenance_build_tsq(digest, nonce, tsq, 10, &len), ES_ERR_ARGUMENT);
    ASSERT_EQ(es_provenance_build_tsq(digest, nonce, tsq, sizeof(tsq), &len), ES_OK);
    EXPECT_EQ(len, 69u);

    es_provenance_receipt_info info{};
    EXPECT_EQ(es_provenance_inspect_receipt(tsq, len, digest, &info), ES_ERR_ARGUMENT);   // struct_size absent
    info.struct_size = sizeof(info);
    EXPECT_EQ(es_provenance_inspect_receipt(nullptr, len, digest, &info), ES_ERR_ARGUMENT);
    EXPECT_EQ(es_provenance_inspect_receipt(tsq, len, nullptr, &info), ES_ERR_ARGUMENT);
    EXPECT_EQ(es_provenance_inspect_receipt(tsq, len, digest, nullptr), ES_ERR_ARGUMENT);
    // Une requête n'est pas un reçu.
    EXPECT_EQ(es_provenance_inspect_receipt(tsq, len, digest, &info), ES_ERR_CORRUPTED);
    EXPECT_EQ(info.kind, ES_RECEIPT_RFC3161);
    EXPECT_EQ(info.status, ES_RECEIPT_STATUS_MALFORMED);
}

} // namespace
} // namespace esquisse
