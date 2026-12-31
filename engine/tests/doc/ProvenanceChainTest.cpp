// Chaîne de provenance (specs/evolutions/20) : SHA-256, récurrence, persistance, manifeste et reçus d'horodatage.
// Toutes les données sont fabriquées.
#include <gtest/gtest.h>

#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "core/RecordCodec.hpp"
#include "doc/doc_state.hpp"
#include "doc/journal.hpp"
#include "doc/posix_io.hpp"
#include "doc/provenance_chain.hpp"
#include "test_temp_dir.hpp"

namespace esquisse {
namespace {

namespace fs = std::filesystem;
using Bytes = std::vector<std::uint8_t>;

constexpr std::int64_t kNoon = 1'766'664'000;   // 2025-12-25T12:00:00Z

ProvenanceGenesisPayload genesisPayload(std::int64_t utc = kNoon) {
    ProvenanceGenesisPayload g;
    for (std::size_t i = 0; i < g.documentId.size(); ++i) {
        g.documentId[i] = static_cast<std::uint8_t>(i * 17);
    }
    g.canvasW = 640;
    g.canvasH = 480;
    g.createdUtcEpochS = utc;
    return g;
}

JournalRecord genesisRecord(std::int64_t utc = kNoon) {
    return {RecordType::PROVENANCE_GENESIS, 1, encodeProvenanceGenesis(genesisPayload(utc))};
}

Bytes sessionPayload(std::uint32_t index, std::uint8_t event, std::uint64_t activeMs, std::int64_t wall) {
    ProvenanceSessionPayload s;
    s.sessionIndex = index;
    s.event = event;
    s.activeSessionMs = activeMs;
    s.wallUtcEpochS = wall;
    s.engineVersion = "1.5.0";
    s.platform = "test-x86_64";
    return encodeProvenanceSession(s);
}

ProvenanceChain chainOf(const std::vector<JournalRecord>& records) {
    ProvenanceChain c;
    for (const JournalRecord& r : records) {
        c.advance(r.type, r.seq, r.payload.data(), r.payload.size());
    }
    return c;
}

Bytes strokeBegin(std::uint8_t flags) {
    StrokeBeginPayload p{};
    p.layerId = 1;
    p.inputSourceFlags = flags;
    return encodeStrokeBegin(p);
}

Bytes strokeSamples(std::size_t n) {
    return encodeStrokeSamples(std::vector<StrokeSample>(n, StrokeSample{1.f, 2.f, 3.f, 0.5f, 0.1f, 0.f}));
}

Bytes strokeEnd(std::uint32_t ms, std::uint16_t mean, std::uint32_t m2, std::uint32_t speed, std::uint32_t pause) {
    StrokeEndPayload e;
    e.monoDurationMs = ms;
    e.pressureMeanMilli = mean;
    e.pressureM2Scaled = m2;
    e.speedMeanPxS = speed;
    e.interStrokePauseMs = pause;
    return encodeStrokeEnd(e);
}

// Suite d'opérations variées, reproductible.
std::vector<JournalRecord> makeOperations(std::size_t operations) {
    std::vector<JournalRecord> out{genesisRecord()};
    const auto add = [&out](RecordType type, Bytes payload) {
        out.push_back({type, out.back().seq + 1, std::move(payload)});
    };
    add(RecordType::PROVENANCE_SESSION, sessionPayload(1, kProvenanceSessionOpen, 0, kNoon));
    for (std::size_t i = 0; i < operations; ++i) {
        switch (i % 10) {
        case 3: add(RecordType::UNDO, encodeEmptyRecordPayload()); break;
        case 4: add(RecordType::REDO, encodeEmptyRecordPayload()); break;
        case 5: add(RecordType::FILL, Bytes(26, static_cast<std::uint8_t>(i))); break;
        case 6: add(RecordType::TRANSFORM, Bytes(40, static_cast<std::uint8_t>(i))); break;
        case 7: add(RecordType::LAYER_OP, Bytes(10, static_cast<std::uint8_t>(i))); break;
        case 8: add(i % 20 == 8 ? RecordType::IMPORT : RecordType::TEXT_LAYER, Bytes(i % 40)); break;
        case 9:
            add(RecordType::STROKE_BEGIN, strokeBegin(kInputHardwarePressure | 2u));
            add(RecordType::STROKE_SAMPLES, strokeSamples(4));
            add(RecordType::STROKE_CANCEL, encodeEmptyRecordPayload());
            break;
        default:
            add(RecordType::STROKE_BEGIN, strokeBegin(static_cast<std::uint8_t>((i % 32) << 3 | i % 5)));
            add(RecordType::STROKE_SAMPLES, strokeSamples(1 + i % 60));
            add(RecordType::STROKE_END, strokeEnd(static_cast<std::uint32_t>(10 + i), 500, 400,
                                                  static_cast<std::uint32_t>(i * 3), static_cast<std::uint32_t>(i)));
            break;
        }
    }
    return out;
}

void appendAll(JournalWriter& w, const std::vector<JournalRecord>& records, std::size_t from, std::size_t to) {
    for (std::size_t i = from; i < to; ++i) {
        ASSERT_EQ(w.append(records[i].type, records[i].seq, records[i].payload), DocStatus::Ok);
    }
}

ProvenanceChain fullRehash(const std::string& path) {
    ProvenanceChain c;
    const JournalReadResult r = JournalReader::forEach(path, [&](const JournalRecord& rec) {
        c.advance(rec.type, rec.seq, rec.payload.data(), rec.payload.size());
    });
    EXPECT_EQ(r.status, DocStatus::Ok);
    return c;
}

Bytes readAll(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    return Bytes(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
}

// --- SHA-256 ------------------------------------------------------------------------------------

TEST(ProvenanceSha256Test, NistVectors) {
    EXPECT_EQ(Sha256::toHex(Sha256::hash("")), "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    EXPECT_EQ(Sha256::toHex(Sha256::hash("abc")), "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    EXPECT_EQ(Sha256::toHex(Sha256::hash("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq")),
              "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
    EXPECT_EQ(Sha256::toHex(Sha256::hash("abcdefghbcdefghicdefghijdefghijkefghijklfghijklmghijklmn"
                                         "hijklmnoijklmnopjklmnopqklmnopqrlmnopqrsmnopqrstnopqrstu")),
              "cf5b16a778af8380036ce59e7b0492370b249b11e8f07a51afac45037afee9d1");
    // Un million de « a », par blocs non alignés sur 64 octets.
    Sha256 sha;
    const std::string chunk(997, 'a');
    for (std::size_t left = 1'000'000; left > 0;) {
        const std::size_t n = std::min(left, chunk.size());
        sha.update(chunk.data(), n);
        left -= n;
    }
    EXPECT_EQ(Sha256::toHex(sha.finalize()), "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
}

// --- Récurrence ---------------------------------------------------------------------------------

TEST(ProvenanceChainTest, RecurrenceMatchesTheSpecification) {
    // H_1 et H_2 recalculés octet par octet, sans passer par ProvenanceChain.
    const JournalRecord g = genesisRecord();
    const ProvenanceGenesisPayload p = genesisPayload();
    ASSERT_EQ(g.payload.size(), 66u);
    Sha256 h1;
    h1.update("ESQUISSE-CHAIN-V1-GENESIS\0", 26);
    h1.update(p.documentId.data(), 16);
    h1.updateU32Le(640);
    h1.updateU32Le(480);
    h1.updateU8(0);
    h1.update(p.initialStateHash.data(), 32);
    h1.updateU8(28);
    h1.updateU64Le(1);
    h1.updateU32Le(66);
    h1.update(g.payload.data(), g.payload.size());
    const Digest256 expected1 = h1.finalize();

    ProvenanceChain c;
    ASSERT_TRUE(c.advance(g.type, g.seq, g.payload.data(), g.payload.size()));
    EXPECT_TRUE(c.active);
    EXPECT_EQ(c.chainHead(), expected1);

    const Bytes undo = encodeEmptyRecordPayload();
    Sha256 h2;
    h2.update("ESQUISSE-CHAIN-V1-RECORD\0", 25);
    h2.update(expected1.data(), 32);
    h2.updateU8(5);
    h2.updateU64Le(2);
    h2.updateU32Le(1);
    h2.update(undo.data(), 1);
    ASSERT_TRUE(c.advance(RecordType::UNDO, 2, undo.data(), undo.size()));
    EXPECT_EQ(c.chainHead(), h2.finalize());
    EXPECT_EQ(c.lastSeq(), 2u);
    EXPECT_EQ(c.recordCount(), 2u);

    // Un enregistrement déjà couvert est ignoré.
    const Digest256 head = c.chainHead();
    EXPECT_FALSE(c.advance(RecordType::UNDO, 2, undo.data(), undo.size()));
    EXPECT_EQ(c.chainHead(), head);
}

TEST(ProvenanceChainTest, OnlyAGenesisInFirstPositionStartsAChain) {
    const JournalRecord g = genesisRecord();
    ProvenanceChain c;
    EXPECT_FALSE(c.advance(RecordType::UNDO, 1, nullptr, 0));
    EXPECT_FALSE(c.advance(g.type, 2, g.payload.data(), g.payload.size()));
    EXPECT_FALSE(c.advance(g.type, 1, g.payload.data(), g.payload.size() - 1));
    EXPECT_FALSE(c.active);
}

TEST(ProvenanceChainTest, AnyAlterationChangesTheHead) {
    const std::vector<JournalRecord> records = makeOperations(40);
    const Digest256 head = chainOf(records).chainHead();
    for (std::size_t i = 0; i < records.size(); ++i) {
        std::vector<JournalRecord> altered = records;
        if (!altered[i].payload.empty()) {
            altered[i].payload.back() ^= 1u;
            EXPECT_NE(chainOf(altered).chainHead(), head) << "bit modifié, enregistrement " << i;
        }
        altered = records;
        altered.erase(altered.begin() + static_cast<std::ptrdiff_t>(i));
        EXPECT_NE(chainOf(altered).chainHead(), head) << "enregistrement supprimé " << i;
    }
}

TEST(ProvenanceChainTest, IncrementalWriterMatchesFullRehashOver500Operations) {
    test::TempDir dir;
    const std::string path = dir.file("journal.bin");
    const std::vector<JournalRecord> records = makeOperations(500);
    JournalWriter w;
    ASSERT_EQ(w.open(path), DocStatus::Ok);
    w.setProvenanceChain(ProvenanceChain{});
    ProvenanceChain reference;
    for (std::size_t i = 0; i < records.size(); ++i) {
        appendAll(w, records, i, i + 1);
        reference.advance(records[i].type, records[i].seq, records[i].payload.data(), records[i].payload.size());
        if (i % 97 == 0) {
            ASSERT_EQ(w.sync(), DocStatus::Ok);
            ASSERT_EQ(w.provenanceChain(), reference) << i;
        }
    }
    ASSERT_EQ(w.sync(), DocStatus::Ok);
    EXPECT_EQ(w.provenanceChain(), reference);
    EXPECT_EQ(fullRehash(path), reference);
    EXPECT_EQ(reference.recordCount(), records.size());

    Digest256 fileSha{};
    ASSERT_EQ(w.computeFileSha256(fileSha), DocStatus::Ok);
    const Bytes file = readAll(path);
    EXPECT_EQ(fileSha, Sha256::hash(file.data(), file.size()));
}

TEST(ProvenanceChainTest, RingWrapsOverflowsAndKeepsOrderWithOversizedRecords) {
    test::TempDir dir;
    const std::string path = dir.file("journal.bin");
    JournalWriter w;
    ASSERT_EQ(w.open(path), DocStatus::Ok);
    w.setProvenanceChain(ProvenanceChain{});
    std::vector<JournalRecord> records{genesisRecord()};
    // Aucun STROKE_END : rien ne réveille le thread de fond, sauf le tampon à moitié plein. Des tailles autour de la
    // capacité exercent le retour au début, le débordement et le hachage sur place.
    const std::size_t sizes[] = {1, 7, 8, 30'000, 65'519, 65'520, 65'521, 200'000, 0, 24'005, 40'000, 40'000, 3};
    for (int round = 0; round < 6; ++round) {
        for (const std::size_t n : sizes) {
            records.push_back({RecordType::FORK_LAYER, records.back().seq + 1,
                               Bytes(n, static_cast<std::uint8_t>(records.size()))});
        }
    }
    appendAll(w, records, 0, records.size());
    EXPECT_EQ(w.provenanceChain(), chainOf(records));
    w.close();
    EXPECT_EQ(w.provenanceChain(), chainOf(records));
}

TEST(ProvenanceChainTest, SyncIsAnnouncedOnlyOnceTheChainIsUpToDate) {
    test::TempDir dir;
    JournalWriter w;
    ASSERT_EQ(w.open(dir.file("journal.bin")), DocStatus::Ok);
    w.setProvenanceChain(ProvenanceChain{});
    std::uint64_t seen = 0;
    w.setSyncFnForTesting([&](int) {
        seen = w.provenanceChain().lastSeq();
        return true;
    });
    const std::vector<JournalRecord> records = makeOperations(5);
    appendAll(w, records, 0, records.size());
    ASSERT_EQ(w.sync(), DocStatus::Ok);
    EXPECT_EQ(seen, records.back().seq);
}

TEST(ProvenanceChainTest, ResumesExactlyAfterATornRecord) {
    test::TempDir dir;
    const std::string path = dir.file("journal.bin");
    const std::vector<JournalRecord> records = makeOperations(60);
    const std::size_t checkpointAt = records.size() / 2;
    ProvenanceChain saved;
    {
        JournalWriter w;
        ASSERT_EQ(w.open(path), DocStatus::Ok);
        w.setProvenanceChain(ProvenanceChain{});
        appendAll(w, records, 0, checkpointAt);
        ASSERT_EQ(w.sync(), DocStatus::Ok);
        Bytes block;
        w.provenanceChain().serialize(block);
        ASSERT_TRUE(saved.deserialize(block.data(), block.size()));
        appendAll(w, records, checkpointAt, records.size());
    }
    // Coupures à plusieurs endroits du dernier enregistrement.
    const auto whole = fs::file_size(path);
    const std::size_t last = 17 + records.back().payload.size();
    for (const std::size_t cut : {std::size_t{1}, std::size_t{4}, last / 2, last - 1}) {
        const std::string torn = dir.file("torn.bin");
        fs::copy_file(path, torn, fs::copy_options::overwrite_existing);
        fs::resize_file(torn, whole - cut);

        const JournalReadResult pending = JournalReader::readAfter(torn, saved.lastSeq());
        ASSERT_TRUE(pending.stopped_on_corruption);
        ProvenanceChain resumed = saved;
        for (const JournalRecord& r : pending.records) {
            ASSERT_TRUE(resumed.advance(r.type, r.seq, r.payload.data(), r.payload.size()));
        }
        JournalWriter w;
        ASSERT_EQ(w.openAt(torn, pending.valid_end_offset), DocStatus::Ok);
        w.setProvenanceChain(resumed);
        EXPECT_EQ(w.provenanceChain(), chainOf({records.begin(), records.end() - 1}));
        ASSERT_EQ(w.append(records.back().type, records.back().seq, records.back().payload), DocStatus::Ok);
        ASSERT_EQ(w.sync(), DocStatus::Ok);
        EXPECT_EQ(w.provenanceChain(), chainOf(records));
        EXPECT_EQ(fullRehash(torn), chainOf(records));
    }
}

// --- state.bin ----------------------------------------------------------------------------------

DocState sampleState() {
    DocState s;
    s.canvas_width = 640;
    s.canvas_height = 480;
    s.layers = {LayerState{1u, 0, 1.0f, 0, true, false, false, "fond"}};
    s.seq = 12;
    return s;
}

TEST(ProvenanceStateTest, OlderVersionsStayUnchainedAndUnchanged) {
    const fs::path fixtures = fs::path(__FILE__).parent_path() / "fixtures";
    for (const char* name : {"doc_v1", "doc_v2", "doc_v3_masque"}) {
        const Bytes bytes = readAll((fixtures / name / "state.bin").string());
        DocState s;
        ASSERT_EQ(deserializeDocState(bytes.data(), bytes.size(), s), DocStatus::Ok) << name;
        EXPECT_FALSE(s.provenance.active) << name;
    }
    // Versions 2, 4, 5 et 6 telles qu'écrites aujourd'hui sans chaîne.
    DocState v2 = sampleState();
    DocState v4 = v2;
    v4.layers[0].group_flags = kNodeFlagHasMask;
    DocState v5 = v2;
    v5.wet_tiles.push_back(WetTileEntry{1, 0.5f, 0xFF112233u, 3, 0.0, false});
    DocState v6 = v2;
    v6.next_layer_id = 9;
    const std::pair<const DocState*, int> cases[] = {{&v2, 2}, {&v4, 4}, {&v5, 5}, {&v6, 6}};
    for (const auto& [state, version] : cases) {
        const Bytes bytes = serializeDocState(*state);
        EXPECT_EQ(bytes[0], version);
        DocState back;
        ASSERT_EQ(deserializeDocState(bytes.data(), bytes.size(), back), DocStatus::Ok);
        EXPECT_EQ(back, *state);
        EXPECT_FALSE(back.provenance.active);
        EXPECT_EQ(serializeDocState(back), bytes);
    }
}

TEST(ProvenanceStateTest, VectorDocumentWithoutChainStaysInVersion7) {
    DocState st;
    st.canvas_width = 64;
    st.canvas_height = 64;
    LayerState layer{1u, 0, 1.0f, 0, true, false, false, ""};
    layer.kind = kNodeVector;
    layer.has_vector = true;
    st.layers = {layer};
    const std::vector<std::uint8_t> bytes = serializeDocState(st);
    ASSERT_FALSE(bytes.empty());
    EXPECT_EQ(bytes[0], kDocStateVersionWithVector);
    DocState back;
    ASSERT_EQ(deserializeDocState(bytes.data(), bytes.size(), back), DocStatus::Ok);
    EXPECT_FALSE(back.provenance.active);
    EXPECT_TRUE(back.layers[0].isVector());
    EXPECT_EQ(serializeDocState(back), bytes);
}

TEST(ProvenanceStateTest, Version8RoundTripsWithEveryOptionalBlock) {
    DocState plain = sampleState();
    plain.provenance = chainOf(makeOperations(120));
    DocState full = plain;
    full.next_layer_id = 9;
    full.has_clone_source = true;
    full.wet_tiles.push_back(WetTileEntry{1, 0.5f, 0xFF112233u, 3, 1234.5, true});
    full.undo_history.resize(1);
    full.undo_history[0].canvas_text_metas.emplace_back(4u, TextLayerMeta{});
    for (const DocState* s : {&plain, &full}) {
        const Bytes bytes = serializeDocState(*s);
        EXPECT_EQ(bytes[0], kDocStateVersionWithProvenance);
        DocState back;
        ASSERT_EQ(deserializeDocState(bytes.data(), bytes.size(), back), DocStatus::Ok);
        EXPECT_EQ(back, *s);
        EXPECT_EQ(back.provenance.stats(), s->provenance.stats());
        EXPECT_EQ(deserializeDocState(bytes.data(), bytes.size(), back, kDocStateVersionWithAdjustFull),
                  DocStatus::UnsupportedVersion);
    }
}

TEST(ProvenanceStateTest, DamagedBlocksAreRefusedWithoutTouchingTheChain) {
    const ProvenanceChain chain = chainOf(makeOperations(60));
    Bytes block;
    chain.serialize(block);
    ProvenanceChain out;
    for (std::size_t len = 0; len < block.size(); ++len) {
        EXPECT_FALSE(out.deserialize(block.data(), len)) << len;
    }
    EXPECT_FALSE(out.active);
    Bytes longer = block;
    longer.push_back(0);
    EXPECT_FALSE(out.deserialize(longer.data(), longer.size()));
    // Un octet altéré : accepté ou refusé, jamais de lecture hors bornes (vérifié sous ASan).
    for (std::size_t i = 0; i < block.size(); ++i) {
        Bytes altered = block;
        altered[i] ^= 0xFFu;
        ProvenanceChain c;
        if (c.deserialize(altered.data(), altered.size())) {
            EXPECT_LE(c.stats().disclosures.importRecordSeqs.size(), ProvenanceDisclosures::kMaxImportSeqs);
            (void)c.buildCanonicalManifestJson({});
        }
    }
}

// --- Compteurs ----------------------------------------------------------------------------------

TEST(ProvenanceStatsTest, CountsStrokesSamplesAndKinematics) {
    std::vector<JournalRecord> r{genesisRecord()};
    const auto add = [&r](RecordType t, Bytes p) { r.push_back({t, r.back().seq + 1, std::move(p)}); };
    const std::uint8_t stylus = 2u | kInputHardwarePressure | kInputHardwareTilt | kInputOsVerified;
    add(RecordType::STROKE_BEGIN, strokeBegin(stylus));
    add(RecordType::STROKE_SAMPLES, strokeSamples(10));
    add(RecordType::STROKE_END, strokeEnd(100, 400, 0, 300, 0));
    add(RecordType::STROKE_BEGIN, strokeBegin(stylus));
    add(RecordType::STROKE_SAMPLES, strokeSamples(10));
    add(RecordType::STROKE_END, strokeEnd(200, 600, 0, 500, 620));
    add(RecordType::STROKE_BEGIN, strokeBegin(1u | kInputAccessibility | kInputObscured));
    add(RecordType::STROKE_SAMPLES, strokeSamples(5));
    add(RecordType::STROKE_END, encodeEmptyRecordPayload());   // version 2 : aucun agrégat
    add(RecordType::STROKE_BEGIN, strokeBegin(0));             // version 5 : source inconnue
    add(RecordType::STROKE_CANCEL, encodeEmptyRecordPayload());
    add(RecordType::STROKE_END, encodeEmptyRecordPayload());   // sans trait ouvert : ignoré
    add(RecordType::GRADIENT, {});
    add(RecordType::ADJUST_LAYER, {});
    add(RecordType::TEXT, {});
    add(RecordType::SELECTIVE_UNDO, {});
    add(RecordType::FORK_LAYER, {});
    add(RecordType::IMPORT, {});
    const ProvenanceChain c = chainOf(r);
    const ProvenanceStats& s = c.stats();
    EXPECT_EQ(s.strokeCount, 3u);
    EXPECT_EQ(s.cancelledStrokeCount, 1u);
    EXPECT_EQ(s.cancelledRateBps(), 2500u);
    EXPECT_EQ(s.totalSampleCount, 25u);
    EXPECT_EQ(s.samplesWithHardwarePressure, 20u);
    EXPECT_EQ(s.samplesWithTilt, 20u);
    EXPECT_EQ(s.strokesByInput, (std::array<std::uint64_t, 5>{0, 1, 2, 0, 0}));
    EXPECT_EQ(s.inputIntegrity.osVerifiedEventCount, 2u);
    EXPECT_EQ(s.inputIntegrity.accessibilityGeneratedCount, 1u);
    EXPECT_EQ(s.inputIntegrity.obscuredWindowCount, 1u);
    EXPECT_EQ(s.kinematics.pressureSampleCount, 20u);
    EXPECT_EQ(s.kinematics.pressureMeanMilli(), 500u);
    EXPECT_EQ(s.kinematics.pressureStddevMilli(), 100u);
    EXPECT_EQ(s.kinematics.speedMeanPxS(), 400u);
    EXPECT_EQ(s.kinematics.speedStddevPxS(), 100u);
    EXPECT_EQ(s.activeDrawDurationMs, 300u);
    EXPECT_EQ(s.fillCount, 1u);
    EXPECT_EQ(s.adjustCount, 1u);
    EXPECT_EQ(s.disclosures.textRecordCount, 1u);
    EXPECT_EQ(s.disclosures.selectiveUndoCount, 1u);
    EXPECT_EQ(s.disclosures.forkLayerCount, 1u);
    EXPECT_EQ(s.disclosures.importRecordSeqs, std::vector<std::uint64_t>{r.back().seq});
}

TEST(ProvenanceStatsTest, VectorCuttingEraserKeepsItsInputSource) {
    StrokeBeginPayload p{};
    p.layerId = 1;
    p.vectorCut = true;
    p.inputSourceFlags = 2u | kInputHardwarePressure | kInputHardwareTilt;
    std::vector<JournalRecord> r{genesisRecord()};
    const auto add = [&r](RecordType t, Bytes b) { r.push_back({t, r.back().seq + 1, std::move(b)}); };
    add(RecordType::STROKE_BEGIN, encodeStrokeBegin(p));
    add(RecordType::STROKE_SAMPLES, strokeSamples(10));
    add(RecordType::STROKE_END, strokeEnd(100, 400, 0, 300, 0));
    const ProvenanceStats s = chainOf(r).stats();
    EXPECT_EQ(s.strokesByInput, (std::array<std::uint64_t, 5>{0, 0, 1, 0, 0}));
    EXPECT_EQ(s.samplesWithHardwarePressure, 10u);
    EXPECT_EQ(s.samplesWithTilt, 10u);
}

TEST(ProvenanceStatsTest, PauseHistogramIsMonotonicAndCoversU32) {
    std::size_t previous = 0;
    for (std::uint64_t v = 1; v <= 0xFFFFFFFFull; v += 1 + v / 50) {
        const auto ms = static_cast<std::uint32_t>(v);
        const std::size_t b = PauseHistogram::bucketOf(ms);
        ASSERT_LT(b, PauseHistogram::kBuckets);
        ASSERT_GE(b, previous);
        previous = b;
        const std::uint64_t mid = PauseHistogram::bucketMid(b);
        ASSERT_LE(8 * (mid > v ? mid - v : v - mid), v) << v;   // écart <= 12,5 %
    }
    EXPECT_EQ(PauseHistogram::bucketOf(0xFFFFFFFFu), PauseHistogram::kBuckets - 1);
    PauseHistogram h;
    EXPECT_EQ(h.quantile(50), 0u);
    for (int i = 0; i < 80; ++i) h.add(600);
    for (int i = 0; i < 20; ++i) h.add(2400);
    h.add(0);
    EXPECT_EQ(h.quantile(50), 576u);     // seau [512, 640)
    EXPECT_EQ(h.quantile(90), 2304u);    // seau [2048, 2560)
}

TEST(ProvenanceStatsTest, ImportListIsBoundedButTheTotalIsNot) {
    std::vector<JournalRecord> r{genesisRecord()};
    for (int i = 0; i < 1500; ++i) {
        r.push_back({RecordType::IMPORT, r.back().seq + 1, {}});
    }
    const ProvenanceChain c = chainOf(r);
    EXPECT_EQ(c.stats().disclosures.importRecordSeqs.size(), 1024u);
    EXPECT_EQ(c.stats().disclosures.importRecordCount, 1500u);
    Bytes block;
    c.serialize(block);
    ASSERT_LE(block.size(), kMaxProvenanceBlockBytes);
    ProvenanceChain back;
    ASSERT_TRUE(back.deserialize(block.data(), block.size()));
    EXPECT_EQ(back, c);
}

// --- Horloges -----------------------------------------------------------------------------------

TEST(ProvenanceClockTest, WallClockJumpsNeverAffectOrderOrDurations) {
    const auto run = [](std::int64_t openWall, std::int64_t closeWall, std::int64_t secondWall) {
        std::vector<JournalRecord> r{genesisRecord()};
        const auto add = [&r](RecordType t, Bytes p) { r.push_back({t, r.back().seq + 1, std::move(p)}); };
        add(RecordType::PROVENANCE_SESSION, sessionPayload(1, kProvenanceSessionOpen, 0, openWall));
        add(RecordType::STROKE_BEGIN, strokeBegin(1));
        add(RecordType::STROKE_SAMPLES, strokeSamples(3));
        add(RecordType::STROKE_END, strokeEnd(400, 0, 0, 0, 0));
        add(RecordType::PROVENANCE_SESSION, sessionPayload(1, kProvenanceSessionClose, 5000, closeWall));
        // Seconde session après un redémarrage : la base monotone repart de zéro, et l'arrêt est brutal (pas de
        // fermeture) : le temps des traits reste compté.
        add(RecordType::PROVENANCE_SESSION, sessionPayload(2, kProvenanceSessionOpen, 0, secondWall));
        add(RecordType::STROKE_BEGIN, strokeBegin(1));
        add(RecordType::STROKE_END, strokeEnd(250, 0, 0, 0, 0));
        return chainOf(r);
    };
    const std::int64_t tenYears = 10LL * 365 * 86400;
    const ProvenanceChain normal = run(kNoon, kNoon + 60, kNoon + 3600);
    const ProvenanceChain jumped = run(kNoon, kNoon - tenYears, kNoon - 2 * tenYears);
    EXPECT_EQ(normal.stats().activeDrawDurationMs, 5250u);
    EXPECT_EQ(jumped.stats(), normal.stats());
    EXPECT_EQ(jumped.lastSeq(), normal.lastSeq());
    EXPECT_EQ(normal.stats().sessionCount, 2u);
}

TEST(ProvenanceClockTest, LocalTimeZoneAndDaylightSavingHaveNoInfluence) {
    const char* old = std::getenv("TZ");
    const std::string saved = old != nullptr ? old : "";
    ProvenanceManifestInputs in;
    in.sealedUtcEpochS = kNoon - 1;   // antérieur à la création : date reproduite telle quelle
    std::string manifest;
    Digest256 head{};
    for (const char* tz : {"UTC", "CET-1CEST,M3.5.0,M10.5.0/3", "PST8PDT", "<+14>-14"}) {
        ::setenv("TZ", tz, 1);
        ::tzset();
        const ProvenanceChain c = chainOf(makeOperations(30));
        const std::string json = c.buildCanonicalManifestJson(in);
        if (manifest.empty()) {
            manifest = json;
            head = c.chainHead();
        }
        EXPECT_EQ(json, manifest) << tz;
        EXPECT_EQ(c.chainHead(), head) << tz;
    }
    old != nullptr ? ::setenv("TZ", saved.c_str(), 1) : ::unsetenv("TZ");
    ::tzset();
    EXPECT_NE(manifest.find("\"created_utc\":\"2025-12-25T12:00:00Z\",\"sealed_utc\":\"2025-12-25T11:59:59Z\""),
              std::string::npos);
}

TEST(ProvenanceClockTest, FormatsUtcDates) {
    EXPECT_EQ(formatUtcIso8601(0), "1970-01-01T00:00:00Z");
    EXPECT_EQ(formatUtcIso8601(-1), "1969-12-31T23:59:59Z");
    EXPECT_EQ(formatUtcIso8601(951'782'400), "2000-02-29T00:00:00Z");
    EXPECT_EQ(formatUtcIso8601(INT64_MIN), "0000-01-01T00:00:00Z");
    EXPECT_EQ(formatUtcIso8601(INT64_MAX), "9999-12-31T23:59:59Z");
}

// --- Manifeste ----------------------------------------------------------------------------------

// Texte hors chaînes : ce qui reste ne doit contenir que la structure, des entiers et des booléens.
std::string outsideStrings(const std::string& json) {
    std::string out;
    bool in = false;
    for (std::size_t i = 0; i < json.size(); ++i) {
        if (in && json[i] == '\\') {
            ++i;
        } else if (json[i] == '"') {
            in = !in;
        } else if (!in) {
            out.push_back(json[i]);
        }
    }
    EXPECT_FALSE(in);
    return out;
}

bool contains(const std::string& s, const std::string& what) { return s.find(what) != std::string::npos; }

TEST(ProvenanceManifestTest, IsCanonicalIntegerOnlyAndComplete) {
    ProvenanceManifestInputs in;
    in.engineVersion = "1.5.0";
    in.platform = "test-x86_64";
    in.canvasWidth = 640;
    in.canvasHeight = 480;
    in.paperTintArgb = 0xFFF7F4EEu;
    in.paperGrainMilli = 30;
    in.phash64 = 0x0123456789ABCDEFull;
    in.dhash64 = 0xFull;
    const ProvenanceChain c = chainOf(makeOperations(100));
    const std::string json = c.buildCanonicalManifestJson(in);
    EXPECT_EQ(json, c.buildCanonicalManifestJson(in));

    std::string bare = outsideStrings(json);
    for (const char* word : {"true", "false"}) {
        for (std::size_t at; (at = bare.find(word)) != std::string::npos;) bare.erase(at, std::strlen(word));
    }
    EXPECT_EQ(bare.find_first_not_of("{}[]:,0123456789"), std::string::npos) << bare;

    for (const char* key : {"\"schema\":\"fr.pilmil.esquisse.proof.v1\"", "\"genesis_mode\":\"blank\"",
                            "\"c2pa_aligned\":{\"spec_reference\":\"C2PA-v2.2-semantic\"", "\"digital_source_type\":",
                            "\"soft_binding\":", "\"input_integrity\":", "\"kinematics\":", "\"declarative_utc\":",
                            "\"paper_tint_argb\":\"fff7f4ee\"",
                            "\"iscc_style_visual_id\":\"ESQ-SB1:0123456789abcdef:000000000000000f\"",
                            "\"excluded_chunks\":[\"esQp\",\"iTXt:XML:com.adobe.xmp\"]"}) {
        EXPECT_TRUE(contains(json, key)) << key;
    }
    EXPECT_TRUE(contains(json, Sha256::toHex(c.chainHead())));
    EXPECT_FALSE(contains(json, "ora_entries_sha256"));
    EXPECT_TRUE(contains(json, "digitalsourcetype/composite\""));   // la suite contient des imports
    EXPECT_TRUE(contains(chainOf({genesisRecord()}).buildCanonicalManifestJson(in), "digitalsourcetype/digitalArt\""));

    in.artifactFormat = "ora";
    in.hasOraEntries = true;
    const std::string ora = c.buildCanonicalManifestJson(in);
    EXPECT_TRUE(contains(ora, "\"ora_entries_sha256\":"));
    EXPECT_TRUE(contains(ora, "\"excluded_chunks\":[\"META-INF/esquisse-proof.json\"]"));
}

TEST(ProvenanceManifestTest, EscapesStringsAndReplacesInvalidUtf8) {
    ProvenanceManifestInputs in;
    in.engineVersion = "a\"b\\c\n\x01";
    in.platform = "é\xFF\xC3";
    const std::string json = chainOf({genesisRecord()}).buildCanonicalManifestJson(in);
    EXPECT_TRUE(contains(json, "\"engine_version\":\"a\\\"b\\\\c\\u000a\\u0001\""));
    EXPECT_TRUE(contains(json, "\"platform\":\"é\xEF\xBF\xBD\xEF\xBF\xBD\""));
}

TEST(ProvenanceManifestTest, DocumentIdIsARandomUuidV4) {
    const auto a = generateDocumentId();
    EXPECT_NE(a, generateDocumentId());
    const std::string s = formatUuidV4(a);
    ASSERT_EQ(s.size(), 36u);
    EXPECT_EQ(s[14], '4');
    EXPECT_NE(std::string("89ab").find(s[19]), std::string::npos);
}

// --- Horodatage externe -------------------------------------------------------------------------

Bytes tlv(std::uint8_t tag, const Bytes& content) {
    Bytes out{tag};
    if (content.size() < 128) {
        out.push_back(static_cast<std::uint8_t>(content.size()));
    } else {
        out.push_back(0x82);
        out.push_back(static_cast<std::uint8_t>(content.size() >> 8));
        out.push_back(static_cast<std::uint8_t>(content.size() & 0xFF));
    }
    out.insert(out.end(), content.begin(), content.end());
    return out;
}

Bytes cat(std::initializer_list<Bytes> parts) {
    Bytes out;
    for (const Bytes& p : parts) out.insert(out.end(), p.begin(), p.end());
    return out;
}

Bytes ascii(const std::string& s) { return Bytes(s.begin(), s.end()); }

const Bytes kOidSha256{0x60, 0x86, 0x48, 0x01, 0x65, 0x03, 0x04, 0x02, 0x01};
const Bytes kOidSha512{0x60, 0x86, 0x48, 0x01, 0x65, 0x03, 0x04, 0x02, 0x03};

Bytes makeTsr(const Digest256& d, const std::string& genTime, std::uint8_t status = 0,
              const Bytes& hashOid = kOidSha256) {
    const Bytes imprint = tlv(0x30, cat({tlv(0x30, cat({tlv(0x06, hashOid), {0x05, 0x00}})),
                                         tlv(0x04, Bytes(d.begin(), d.end()))}));
    const Bytes tst = tlv(0x30, cat({{0x02, 0x01, 0x01}, tlv(0x06, {0x2A, 0x03, 0x04}), imprint,
                                     tlv(0x02, {0x12, 0x34}), tlv(0x18, ascii(genTime))}));
    const Bytes encap = tlv(0x30, cat({tlv(0x06, {0x2A, 0x86, 0x48, 0x86, 0xF7, 0x0D, 0x01, 0x09, 0x10, 0x01, 0x04}),
                                       tlv(0xA0, tlv(0x04, tst))}));
    const Bytes algorithms = tlv(0x31, tlv(0x30, tlv(0x06, kOidSha256)));
    const Bytes fakeCertificates = tlv(0xA0, Bytes(300, 0x5A));
    const Bytes signedData = tlv(0x30, cat({{0x02, 0x01, 0x03}, algorithms, encap, fakeCertificates}));
    const Bytes contentInfo = tlv(0x30, cat({tlv(0x06, {0x2A, 0x86, 0x48, 0x86, 0xF7, 0x0D, 0x01, 0x07, 0x02}),
                                             tlv(0xA0, signedData)}));
    return tlv(0x30, cat({tlv(0x30, tlv(0x02, {status})), contentInfo}));
}

Bytes makeOts(const Digest256& d, std::uint8_t version = 1, std::uint8_t op = 0x08) {
    return cat({ascii(std::string("\x00OpenTimestamps\x00\x00Proof\x00\xbf\x89\xe2\xe8\x84\xe8\x92\x94", 31)),
                {version, op}, Bytes(d.begin(), d.end()),
                {0xF0, 0x04, 1, 2, 3, 4, 0x08, 0x00, 0x83, 0xDF, 0xE3, 0x0D, 0x2E, 0xF9, 0x0C, 0x8E, 0x01, 0x78}});
}

TimestampReceipt inspect(const Bytes& b, const Digest256& d) {
    // Copie exacte sur le tas : ASan voit tout octet lu au-delà.
    const std::unique_ptr<std::uint8_t[]> tight(new std::uint8_t[b.size() + (b.empty() ? 1 : 0)]);
    std::copy(b.begin(), b.end(), tight.get());
    return inspectTimestampReceipt(tight.get(), b.size(), d);
}

TEST(ProvenanceTimestampTest, BuildsAStrictDerRequest) {
    const Digest256 d = Sha256::hash("abc");
    const std::uint8_t nonce[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    const Bytes expected = tlv(0x30, cat({{0x02, 0x01, 0x01},
                                          tlv(0x30, cat({tlv(0x30, cat({tlv(0x06, kOidSha256), {0x05, 0x00}})),
                                                         tlv(0x04, Bytes(d.begin(), d.end()))})),
                                          tlv(0x02, Bytes(nonce, nonce + 8)), {0x01, 0x01, 0xFF}}));
    EXPECT_EQ(buildRfc3161Tsq(d, nonce), expected);

    // Entiers DER minimaux et positifs.
    const auto nonceOf = [&](std::initializer_list<std::uint8_t> bytes) {
        std::uint8_t n[8];
        std::copy(bytes.begin(), bytes.end(), n);
        const Bytes q = buildRfc3161Tsq(d, n);
        EXPECT_EQ(q[1], q.size() - 2);
        const std::size_t at = 2 + 3 + 2 + 49;
        return Bytes(q.begin() + static_cast<std::ptrdiff_t>(at), q.end() - 3);
    };
    EXPECT_EQ(nonceOf({0, 0, 0, 0, 0, 0, 0, 0}), (Bytes{0x02, 1, 0}));
    EXPECT_EQ(nonceOf({0, 0, 0, 0, 0, 0, 0, 0x80}), (Bytes{0x02, 2, 0, 0x80}));
    EXPECT_EQ(nonceOf({0xFF, 1, 2, 3, 4, 5, 6, 7}), (Bytes{0x02, 9, 0, 0xFF, 1, 2, 3, 4, 5, 6, 7}));
}

TEST(ProvenanceTimestampTest, AcceptsAWellFormedTsr) {
    const Digest256 d = Sha256::hash("preuve");
    for (const std::uint8_t granted : {0, 1}) {
        const TimestampReceipt r = inspect(makeTsr(d, "20261225050012Z", granted), d);
        EXPECT_EQ(r.kind, ReceiptKind::Rfc3161);
        EXPECT_EQ(r.status, ReceiptStatus::Valid);
        EXPECT_TRUE(r.hasGenTime);
        EXPECT_EQ(r.genTimeUtc, "2026-12-25T05:00:12Z");
        EXPECT_EQ(r.genTimeEpochS, 1'798'174'812);
    }
    EXPECT_EQ(inspect(makeTsr(d, "20240229235959.123Z"), d).genTimeUtc, "2024-02-29T23:59:59Z");
}

TEST(ProvenanceTimestampTest, RejectsBadTsr) {
    const Digest256 d = Sha256::hash("preuve");
    const Digest256 other = Sha256::hash("autre");
    const TimestampReceipt mismatch = inspect(makeTsr(other, "20261225050012Z"), d);
    EXPECT_EQ(mismatch.status, ReceiptStatus::DigestMismatch);
    EXPECT_FALSE(mismatch.hasGenTime);
    EXPECT_EQ(inspect(makeTsr(d, "20261225050012Z", 2), d).status, ReceiptStatus::Refused);
    EXPECT_EQ(inspect(makeTsr(d, "20261225050012Z", 0, kOidSha512), d).status, ReceiptStatus::UnsupportedAlgorithm);
    for (const char* time : {"20261325050012Z", "20260229050012Z", "20261225250012Z", "20261225050012+0100",
                             "20261225050012.Z", "2026122505Z", ""}) {
        EXPECT_EQ(inspect(makeTsr(d, time), d).status, ReceiptStatus::Malformed) << time;
    }
    const Bytes good = makeTsr(d, "20261225050012Z");
    for (std::size_t len = 1; len < good.size(); ++len) {
        EXPECT_EQ(inspect(Bytes(good.begin(), good.begin() + static_cast<std::ptrdiff_t>(len)), d).status,
                  ReceiptStatus::Malformed) << len;
    }
    EXPECT_EQ(inspect(cat({good, {0}}), d).status, ReceiptStatus::Malformed);
    EXPECT_EQ(inspect({0x30, 0x80, 0x00, 0x00}, d).status, ReceiptStatus::Malformed);              // indéfinie
    EXPECT_EQ(inspect({0x30, 0x84, 0xFF, 0xFF, 0xFF, 0xFF, 0x00}, d).status, ReceiptStatus::Malformed);
    EXPECT_EQ(inspect({0x30, 0x85, 1, 1, 1, 1, 1}, d).status, ReceiptStatus::Malformed);
    // Chaque octet altéré tour à tour : jamais de lecture hors bornes (ASan), jamais une autre empreinte acceptée.
    for (std::size_t i = 0; i < good.size(); ++i) {
        for (const std::uint8_t x : {0x01, 0x80, 0xFF}) {
            Bytes altered = good;
            altered[i] ^= x;
            (void)inspect(altered, d);
            EXPECT_NE(inspect(altered, other).status, ReceiptStatus::Valid);
        }
    }
}

TEST(ProvenanceTimestampTest, InspectsOts) {
    const Digest256 d = Sha256::hash("preuve");
    const Bytes good = makeOts(d);
    const TimestampReceipt r = inspect(good, d);
    EXPECT_EQ(r.kind, ReceiptKind::OpenTimestamps);
    EXPECT_EQ(r.status, ReceiptStatus::Valid);
    EXPECT_FALSE(r.hasGenTime);
    EXPECT_EQ(inspect(good, Sha256::hash("autre")).status, ReceiptStatus::DigestMismatch);
    EXPECT_EQ(inspect(makeOts(d, 2), d).status, ReceiptStatus::UnsupportedVersion);
    EXPECT_EQ(inspect(makeOts(d, 1, 0x02), d).status, ReceiptStatus::UnsupportedAlgorithm);
    for (std::size_t len = 1; len <= 31 + 2 + 32; ++len) {
        EXPECT_EQ(inspect(Bytes(good.begin(), good.begin() + static_cast<std::ptrdiff_t>(len)), d).status,
                  ReceiptStatus::Malformed) << len;
    }
    EXPECT_EQ(inspect(ascii("n'importe quoi"), d).status, ReceiptStatus::UnknownFormat);
    EXPECT_EQ(inspect({}, d).status, ReceiptStatus::UnknownFormat);
    EXPECT_EQ(inspectTimestampReceipt(nullptr, 10, d).status, ReceiptStatus::UnknownFormat);
}

} // namespace
} // namespace esquisse
