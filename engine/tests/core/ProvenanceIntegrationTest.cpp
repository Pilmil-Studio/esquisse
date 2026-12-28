#include <gtest/gtest.h>

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

#include "../doc/test_temp_dir.hpp"
#include "core/Engine.hpp"
#include "doc/sha256.hpp"
#include "esquisse_engine.h"
#include "formats/PngCodec.hpp"
#include "render_cpu/CpuRenderBackend.hpp"

namespace esquisse {
namespace {

namespace fs = std::filesystem;

constexpr float kView[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
constexpr int kW = 160;
constexpr int kH = 120;

struct SignCtx {
    bool shouldFail = false;
    int failCode = ES_ERR_STATE;
    int calls = 0;
    std::string lastManifest;
    std::string envelope = "{\"envelope_version\":1,\"stub\":true}";
};

int stubSignFn(const uint8_t* manifest, size_t manifestLen,
               uint8_t* out, size_t cap, size_t* outLen, void* userData) {
    auto* ctx = static_cast<SignCtx*>(userData);
    ctx->calls++;
    ctx->lastManifest.assign(reinterpret_cast<const char*>(manifest), manifestLen);
    if (ctx->shouldFail) return ctx->failCode;
    *outLen = ctx->envelope.size();
    if (out == nullptr || cap < ctx->envelope.size()) return ES_ERR_ARGUMENT;
    std::memcpy(out, ctx->envelope.data(), ctx->envelope.size());
    return ES_OK;
}

void drawSimpleStroke(Engine& e) {
    es_raw_sample s0{};
    s0.sx = 20.0f; s0.sy = 30.0f; s0.t_ms = 0.0; s0.pressure = 0.7f; s0.touch_major = -1.0f;
    ASSERT_EQ(e.beginStroke(ES_BRUSH_PEN, 5.0f, 0xFF1E6B7Bu, 1.0f, 42u, kView, &s0), ES_OK);
    std::vector<es_raw_sample> pts;
    for (int i = 1; i <= 10; ++i) {
        es_raw_sample s{};
        s.sx = 20.0f + i * 10.0f;
        s.sy = 30.0f + i * 4.0f;
        s.t_ms = i * 12.0;
        s.pressure = 0.7f;
        s.touch_major = -1.0f;
        pts.push_back(s);
    }
    ASSERT_EQ(e.addStrokeSamples(pts.data(), static_cast<int>(pts.size())), ES_OK);
    ASSERT_EQ(e.endStroke(), ES_OK);
}

TEST(ProvenanceIntegrationTest, ExportPngAndOraWithProvenanceAndInspectRoundTrip) {
    test::TempDir tmp;
    const std::string docDir = tmp.file("doc");
    CpuRenderBackend backend;
    es_config cfg{};
    cfg.canvas_w = kW; cfg.canvas_h = kH; cfg.budget_bytes = 24u * 1024u * 1024u; cfg.dp_per_px = 1.0f;
    es_engine* e = es_engine_create(&cfg, &backend);
    ASSERT_NE(e, nullptr);
    ASSERT_EQ(es_gl_init(e), ES_OK);
    ASSERT_EQ(es_doc_open(e, docDir.c_str()), ES_OK);
    ASSERT_EQ(es_provenance_record_session(e, ES_PROVENANCE_SESSION_OPEN, 0, 1766664000, "1.5.0", "host-test"), ES_OK);
    es_provenance_set_stroke_input_meta(e, ES_INPUT_SOURCE_STYLUS | ES_INPUT_OS_VERIFIED, 0, 250);
    es_raw_sample s0{};
    s0.sx = 20.0f; s0.sy = 30.0f; s0.t_ms = 0.0; s0.pressure = 0.7f; s0.touch_major = -1.0f;
    ASSERT_EQ(es_stroke_begin(e, ES_BRUSH_PEN, 5.0f, 0xFF1E6B7Bu, 1.0f, 42u, kView, &s0), ES_OK);
    for (int i = 1; i <= 8; ++i) {
        es_raw_sample s{};
        s.sx = 20.0f + i * 10.0f;
        s.sy = 30.0f + i * 4.0f;
        s.t_ms = i * 12.0;
        s.pressure = 0.7f;
        s.touch_major = -1.0f;
        ASSERT_EQ(es_stroke_add(e, &s, 1), ES_OK);
    }
    ASSERT_EQ(es_stroke_end(e), ES_OK);

    // PNG avec papier + XMP
    SignCtx pngCtx;
    es_provenance_export_params p{};
    p.struct_size = sizeof(p);
    p.with_paper = 1;
    p.embed_xmp = 1;
    p.sealed_utc_epoch_s = 1766664100;
    p.sign_fn = stubSignFn;
    p.sign_user_data = &pngCtx;
    const std::string pngPath = tmp.file("out.png");
    ASSERT_EQ(es_export_png_with_provenance(e, pngPath.c_str(), &p), ES_OK);
    EXPECT_EQ(pngCtx.calls, 1);
    EXPECT_NE(pngCtx.lastManifest.find("digitalsourcetype/digitalArt"), std::string::npos);

    std::size_t jsonLen = 0;
    ASSERT_EQ(es_provenance_inspect_png(pngPath.c_str(), nullptr, 0, &jsonLen), ES_OK);
    std::string pngJson(jsonLen, '\0');
    ASSERT_EQ(es_provenance_inspect_png(pngPath.c_str(), reinterpret_cast<uint8_t*>(pngJson.data()), pngJson.size(), &jsonLen), ES_OK);
    EXPECT_NE(pngJson.find("\"has_proof\":true"), std::string::npos);
    EXPECT_NE(pngJson.find("\"has_xmp\":true"), std::string::npos);
    EXPECT_NE(pngJson.find("ESQ-SB1:"), std::string::npos);

    // ORA avec preuve
    SignCtx oraCtx;
    p.sign_user_data = &oraCtx;
    const std::string oraPath = tmp.file("out.ora");
    ASSERT_EQ(es_export_ora_with_provenance(e, oraPath.c_str(), &p), ES_OK);
    EXPECT_EQ(oraCtx.calls, 1);
    EXPECT_NE(oraCtx.lastManifest.find("\"ora_entries_sha256\""), std::string::npos);

    ASSERT_EQ(es_provenance_inspect_ora(oraPath.c_str(), nullptr, 0, &jsonLen), ES_OK);
    std::string oraJson(jsonLen, '\0');
    ASSERT_EQ(es_provenance_inspect_ora(oraPath.c_str(), reinterpret_cast<uint8_t*>(oraJson.data()), oraJson.size(), &jsonLen), ES_OK);
    EXPECT_NE(oraJson.find("\"has_proof\":true"), std::string::npos);
    EXPECT_NE(oraJson.find("\"ora_entries_sha256\""), std::string::npos);

    // Échec du callback -> fichier partiel supprimé
    SignCtx failCtx;
    failCtx.shouldFail = true;
    failCtx.failCode = ES_ERR_IO;
    p.sign_user_data = &failCtx;
    const std::string failPng = tmp.file("fail.png");
    EXPECT_EQ(es_export_png_with_provenance(e, failPng.c_str(), &p), ES_ERR_IO);
    EXPECT_FALSE(fs::exists(failPng));

    const std::string failOra = tmp.file("fail.ora");
    EXPECT_EQ(es_export_ora_with_provenance(e, failOra.c_str(), &p), ES_ERR_IO);
    EXPECT_FALSE(fs::exists(failOra));

    es_doc_close(e);
    es_engine_destroy(e);
}

TEST(ProvenanceIntegrationTest, ReplayVerifyMatchesExactAndDetectsTampering) {
    test::TempDir tmp;
    const std::string docDir = tmp.file("doc");
    CpuRenderBackend backend;
    es_config cfg{};
    cfg.canvas_w = kW; cfg.canvas_h = kH; cfg.budget_bytes = 24u * 1024u * 1024u; cfg.dp_per_px = 1.0f;
    Engine eng(cfg, &backend);
    ASSERT_EQ(eng.glInit(), ES_OK);
    ASSERT_EQ(eng.openDocument(docDir.c_str()), ES_OK);
    drawSimpleStroke(eng);
    formats::PngProvenanceDigest expectedDigest{};
    ASSERT_EQ(eng.computeProvenanceDigest(true, expectedDigest), ES_OK);
    es_provenance_summary sum{};
    sum.struct_size = sizeof(sum);
    ASSERT_EQ(eng.getProvenanceSummary(&sum), ES_OK);
    ASSERT_EQ(eng.closeDocument(), ES_OK);

    const std::string jPath = docDir + "/journal.bin";
    es_provenance_replay_params rp{};
    rp.struct_size = sizeof(rp);
    rp.journal_path = jPath.c_str();
    rp.with_paper = 1;
    rp.paper_tint_argb = 0xFFF7F4EEu;
    rp.paper_grain = 0.03f;
    rp.has_expected_chain_head = 1;
    std::memcpy(rp.expected_chain_head_sha256, sum.chain_head_sha256, 32u);
    rp.has_expected_pixels_sha256 = 1;
    std::memcpy(rp.expected_pixels_sha256, expectedDigest.canonicalPixelsSha256.data(), 32u);
    rp.has_expected_counts = 1;
    rp.expected_stroke_count = sum.stroke_count;
    rp.expected_total_sample_count = sum.total_sample_count;
    rp.expected_last_seq = sum.last_seq;

    es_provenance_replay_result rr{};
    rr.struct_size = sizeof(rr);
    ASSERT_EQ(es_provenance_replay_verify(&rp, &rr), ES_OK);
    EXPECT_EQ(rr.verdict, ES_REPLAY_VERIFIED_FULL);
    EXPECT_EQ(0, std::memcmp(rr.replayed_chain_head_sha256, sum.chain_head_sha256, 32u));
    EXPECT_EQ(0, std::memcmp(rr.replayed_pixels_sha256, expectedDigest.canonicalPixelsSha256.data(), 32u));

    // Pixel attendu altéré -> MISMATCH
    rp.expected_pixels_sha256[0] ^= 0xFFu;
    ASSERT_EQ(es_provenance_replay_verify(&rp, &rr), ES_OK);
    EXPECT_EQ(rr.verdict, ES_REPLAY_ERR_PIXELS_MISMATCH);
    rp.expected_pixels_sha256[0] ^= 0xFFu;

    // Chaîne attendue altérée -> CHAIN_MISMATCH
    rp.expected_chain_head_sha256[0] ^= 0xFFu;
    ASSERT_EQ(es_provenance_replay_verify(&rp, &rr), ES_OK);
    EXPECT_EQ(rr.verdict, ES_REPLAY_ERR_CHAIN_MISMATCH);

    // Journal corrompu -> INVALID_JOURNAL
    const std::string badJournal = tmp.file("bad_journal.bin");
    {
        std::ifstream in(jPath, std::ios::binary);
        std::vector<char> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        ASSERT_GT(bytes.size(), 16u);
        bytes[bytes.size() - 2] ^= 0x01;
        std::ofstream out(badJournal, std::ios::binary);
        out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    }
    rp.journal_path = badJournal.c_str();
    rp.has_expected_chain_head = 0;
    rp.has_expected_pixels_sha256 = 0;
    rp.has_expected_counts = 0;
    ASSERT_EQ(es_provenance_replay_verify(&rp, &rr), ES_OK);
    EXPECT_EQ(rr.verdict, ES_REPLAY_ERR_INVALID_JOURNAL);
}

TEST(ProvenanceIntegrationTest, ReplayOfAnHonestDrawingWithAnImportedImageSucceeds) {
    test::TempDir tmp;
    const std::string docDir = tmp.file("doc");
    CpuRenderBackend backend;
    es_config cfg{};
    cfg.canvas_w = kW; cfg.canvas_h = kH; cfg.budget_bytes = 24u * 1024u * 1024u; cfg.dp_per_px = 1.0f;
    Engine eng(cfg, &backend);
    ASSERT_EQ(eng.glInit(), ES_OK);
    ASSERT_EQ(eng.openDocument(docDir.c_str()), ES_OK);
    const std::vector<std::uint8_t> image(16 * 16 * 4, 200);
    ASSERT_GT(eng.importImage(image.data(), 16, 16, ES_IMPORT_NORMAL), 0);
    drawSimpleStroke(eng);
    formats::PngProvenanceDigest digest{};
    ASSERT_EQ(eng.computeProvenanceDigest(true, digest), ES_OK);
    ASSERT_EQ(eng.closeDocument(), ES_OK);

    const std::string jPath = docDir + "/journal.bin";
    es_provenance_replay_params rp{};
    rp.struct_size = sizeof(rp);
    rp.journal_path = jPath.c_str();
    rp.assets_dir = docDir.c_str();
    rp.with_paper = 1;
    rp.paper_tint_argb = 0xFFF7F4EEu;
    rp.paper_grain = 0.03f;
    rp.has_expected_pixels_sha256 = 1;
    std::memcpy(rp.expected_pixels_sha256, digest.canonicalPixelsSha256.data(), 32u);
    es_provenance_replay_result rr{};
    rr.struct_size = sizeof(rr);
    ASSERT_EQ(es_provenance_replay_verify(&rp, &rr), ES_OK);
    EXPECT_EQ(rr.verdict, ES_REPLAY_VERIFIED_FULL);
}

TEST(ProvenanceIntegrationTest, LegacyDocWithoutChainReturnsUnsupported) {
    test::TempDir tmp;
    const std::string docDir = tmp.file("legacy");
    const fs::path fixture = fs::path(__FILE__).parent_path().parent_path() / "doc" / "fixtures" / "doc_v2";
    fs::copy(fixture, docDir, fs::copy_options::recursive | fs::copy_options::overwrite_existing);

    CpuRenderBackend backend;
    es_config cfg{};
    cfg.canvas_w = kW; cfg.canvas_h = kH; cfg.budget_bytes = 24u * 1024u * 1024u; cfg.dp_per_px = 1.0f;
    es_engine* e = es_engine_create(&cfg, &backend);
    ASSERT_NE(e, nullptr);
    ASSERT_EQ(es_gl_init(e), ES_OK);
    ASSERT_EQ(es_doc_open(e, docDir.c_str()), ES_OK);

    SignCtx ctx;
    es_provenance_export_params p{};
    p.struct_size = sizeof(p);
    p.with_paper = 1;
    p.sign_fn = stubSignFn;
    p.sign_user_data = &ctx;

    const std::string pngPath = tmp.file("legacy.png");
    const std::string oraPath = tmp.file("legacy.ora");
    EXPECT_EQ(es_export_png_with_provenance(e, pngPath.c_str(), &p), ES_ERR_UNSUPPORTED);
    EXPECT_EQ(es_export_ora_with_provenance(e, oraPath.c_str(), &p), ES_ERR_UNSUPPORTED);
    EXPECT_EQ(ctx.calls, 0);
    EXPECT_FALSE(fs::exists(pngPath));
    EXPECT_FALSE(fs::exists(oraPath));

    es_doc_close(e);
    es_engine_destroy(e);
}

} // namespace
} // namespace esquisse
