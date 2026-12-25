#include "core/Engine.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

#include "doc/journal.hpp"
#include "doc/provenance_chain.hpp"
#include "doc/sha256.hpp"
#include "formats/OraCodec.hpp"
#include "formats/PerceptualHash.hpp"
#include "formats/PngCodec.hpp"
#include "render_cpu/CpuRenderBackend.hpp"

namespace esquisse {

namespace {

namespace fs = std::filesystem;

void appendJsonEscaped(std::string& out, const std::string& s) {
    static constexpr char kHex[] = "0123456789abcdef";
    out.push_back('"');
    for (unsigned char c : s) {
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\b': out += "\\b"; break;
        case '\f': out += "\\f"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (c < 0x20) {
                out += "\\u00";
                out.push_back(kHex[(c >> 4) & 0x0f]);
                out.push_back(kHex[c & 0x0f]);
            } else {
                out.push_back(static_cast<char>(c));
            }
            break;
        }
    }
    out.push_back('"');
}

int formatErrorToEsCode(formats::FormatError err) noexcept {
    switch (err) {
    case formats::FormatError::IoError: return ES_ERR_IO;
    case formats::FormatError::InvalidArgument: return ES_ERR_ARGUMENT;
    case formats::FormatError::Unsupported: return ES_ERR_UNSUPPORTED;
    case formats::FormatError::MemoryLimit: return ES_ERR_MEMORY;
    case formats::FormatError::LimitExceeded:
    case formats::FormatError::Corrupted:
    default:
        return ES_ERR_CORRUPTED;
    }
}

void copySafeSubdir(const fs::path& srcRoot, const fs::path& dstRoot, const char* name) {
    std::error_code ec;
    const fs::path src = srcRoot / name;
    if (!fs::is_directory(src, ec)) {
        return;
    }
    const fs::path dst = dstRoot / name;
    fs::create_directories(dst, ec);
    for (const auto& entry : fs::recursive_directory_iterator(src, fs::directory_options::skip_permission_denied, ec)) {
        if (ec) break;
        const fs::path rel = fs::relative(entry.path(), src, ec);
        if (ec) continue;
        const std::string relStr = rel.generic_string();
        if (relStr.empty() || relStr.front() == '/' || relStr.find("..") != std::string::npos) {
            continue;
        }
        const fs::path target = dst / rel;
        if (entry.is_directory(ec)) {
            fs::create_directories(target, ec);
        } else if (entry.is_regular_file(ec)) {
            fs::create_directories(target.parent_path(), ec);
            fs::copy_file(entry.path(), target, fs::copy_options::overwrite_existing, ec);
        }
    }
}

fs::path createUniqueWorkDir(const char* baseDir) {
    std::error_code ec;
    fs::path base = (baseDir != nullptr && baseDir[0] != '\0') ? fs::path(baseDir) : fs::temp_directory_path(ec);
    fs::create_directories(base, ec);
    const auto now = std::chrono::steady_clock::now().time_since_epoch().count();
    for (int attempt = 0; attempt < 64; ++attempt) {
        fs::path candidate = base / ("esq_replay_" + std::to_string(now) + "_" + std::to_string(attempt));
        if (fs::create_directory(candidate, ec) && !ec) {
            return candidate;
        }
    }
    return {};
}

struct ScopedTempDir {
    fs::path path;
    ~ScopedTempDir() {
        if (!path.empty()) {
            std::error_code ec;
            fs::remove_all(path, ec);
        }
    }
};

} // namespace

int inspectPngProvenanceJson(const char* path, std::string& outJson) {
    if (path == nullptr || path[0] == '\0') {
        return ES_ERR_ARGUMENT;
    }
    const formats::PngProvenanceInspection info = formats::inspectPngProvenance(path);
    if (!info.status.ok) {
        return formatErrorToEsCode(info.status.error);
    }
    outJson.clear();
    outJson += "{\"format\":\"png\"";
    outJson += ",\"width\":" + std::to_string(info.width);
    outJson += ",\"height\":" + std::to_string(info.height);
    outJson += ",\"channels\":" + std::to_string(info.channels);
    outJson += ",\"canonical_pixels_sha256\":\"" + Sha256::toHex(info.canonicalPixelsSha256) + "\"";
    outJson += ",\"artifact_sha256\":\"" + Sha256::toHex(info.artifactSha256) + "\"";
    outJson += ",\"phash_64\":\"" + formats::formatHex64(info.phash64) + "\"";
    outJson += ",\"dhash_64\":\"" + formats::formatHex64(info.dhash64) + "\"";
    outJson += ",\"iscc_style_visual_id\":";
    appendJsonEscaped(outJson, info.isccStyleVisualId);
    outJson += std::string(",\"has_proof\":") + (info.hasEsQp ? "true" : "false");
    outJson += ",\"proof_json\":";
    appendJsonEscaped(outJson, info.hasEsQp ? info.esQpJson : std::string{});
    outJson += std::string(",\"has_xmp\":") + (info.hasXmp ? "true" : "false");
    outJson += ",\"xmp_xml\":";
    appendJsonEscaped(outJson, info.hasXmp ? info.xmpXml : std::string{});
    outJson.push_back('}');
    return ES_OK;
}

int inspectOraProvenanceJson(const char* path, std::string& outJson) {
    if (path == nullptr || path[0] == '\0') {
        return ES_ERR_ARGUMENT;
    }
    const formats::OraProvenanceInspection info = formats::inspectOraProvenance(path);
    if (!info.status.ok) {
        return formatErrorToEsCode(info.status.error);
    }
    outJson.clear();
    outJson += "{\"format\":\"ora\"";
    outJson += ",\"width\":" + std::to_string(info.width);
    outJson += ",\"height\":" + std::to_string(info.height);
    outJson += ",\"canonical_pixels_sha256\":\"" + Sha256::toHex(info.canonicalPixelsSha256) + "\"";
    outJson += ",\"ora_entries_sha256\":\"" + Sha256::toHex(info.oraEntriesSha256) + "\"";
    outJson += ",\"phash_64\":\"" + formats::formatHex64(info.phash64) + "\"";
    outJson += ",\"dhash_64\":\"" + formats::formatHex64(info.dhash64) + "\"";
    outJson += ",\"iscc_style_visual_id\":";
    appendJsonEscaped(outJson, info.isccStyleVisualId);
    outJson += std::string(",\"has_proof\":") + (info.hasProof ? "true" : "false");
    outJson += ",\"proof_json\":";
    appendJsonEscaped(outJson, info.hasProof ? info.proofJson : std::string{});
    outJson += ",\"has_xmp\":false,\"xmp_xml\":\"\"}";
    return ES_OK;
}

int replayVerifyProvenance(const es_provenance_replay_params* params, es_provenance_replay_result* out) {
    if (params == nullptr || out == nullptr ||
        params->struct_size < sizeof(*params) || out->struct_size < sizeof(*out) ||
        params->journal_path == nullptr || params->journal_path[0] == '\0') {
        return ES_ERR_ARGUMENT;
    }
    const std::uint32_t outSize = out->struct_size;
    *out = es_provenance_replay_result{};
    out->struct_size = outSize;
    out->max_channel_diff = -1;
    out->phash_distance = -1;
    out->dhash_distance = -1;

    const JournalReadResult jr = JournalReader::readFrom(params->journal_path, 0);
    if (jr.status != DocStatus::Ok) {
        out->verdict = (jr.status == DocStatus::IoError) ? ES_REPLAY_ERR_IO : ES_REPLAY_ERR_INVALID_JOURNAL;
        return ES_OK;
    }
    if (jr.stopped_on_corruption || jr.records.empty()) {
        out->verdict = ES_REPLAY_ERR_INVALID_JOURNAL;
        return ES_OK;
    }
    if (jr.records.front().type != RecordType::PROVENANCE_GENESIS || jr.records.front().seq != 1u) {
        out->verdict = ES_REPLAY_ERR_INVALID_JOURNAL;
        return ES_OK;
    }

    ProvenanceGenesisPayload genesis{};
    if (!decodeProvenanceGenesis(jr.records.front().payload.data(), jr.records.front().payload.size(), genesis)) {
        out->verdict = ES_REPLAY_ERR_INVALID_JOURNAL;
        return ES_OK;
    }

    ProvenanceChain rebuilt;
    for (std::size_t i = 0; i < jr.records.size(); ++i) {
        const JournalRecord& rec = jr.records[i];
        if (rec.seq != static_cast<std::uint64_t>(i + 1u)) {
            out->verdict = ES_REPLAY_ERR_INVALID_JOURNAL;
            return ES_OK;
        }
        rebuilt.advance(rec.type, rec.seq, rec.payload.data(), rec.payload.size());
    }
    if (!rebuilt.active) {
        out->verdict = ES_REPLAY_ERR_INVALID_JOURNAL;
        return ES_OK;
    }

    const std::uint32_t cw = params->canvas_w != 0 ? params->canvas_w : genesis.canvasW;
    const std::uint32_t ch = params->canvas_h != 0 ? params->canvas_h : genesis.canvasH;
    if (cw == 0 || ch == 0 || cw != genesis.canvasW || ch != genesis.canvasH) {
        out->verdict = ES_REPLAY_ERR_INVALID_JOURNAL;
        return ES_OK;
    }

    out->canvas_w = cw;
    out->canvas_h = ch;
    out->replayed_last_seq = rebuilt.lastSeq();
    out->replayed_record_count = rebuilt.recordCount();
    out->replayed_stroke_count = rebuilt.stats().strokeCount;
    out->replayed_total_sample_count = rebuilt.stats().totalSampleCount;
    std::memcpy(out->replayed_chain_head_sha256, rebuilt.chainHead().data(), 32u);

    if (params->has_expected_chain_head != 0) {
        Digest256 expectedHead{};
        std::memcpy(expectedHead.data(), params->expected_chain_head_sha256, 32u);
        if (!Sha256::constantTimeEqual(expectedHead, rebuilt.chainHead())) {
            out->verdict = ES_REPLAY_ERR_CHAIN_MISMATCH;
            return ES_OK;
        }
    }
    if (params->has_expected_counts != 0) {
        if (out->replayed_stroke_count != params->expected_stroke_count ||
            out->replayed_total_sample_count != params->expected_total_sample_count ||
            out->replayed_last_seq != params->expected_last_seq) {
            out->verdict = ES_REPLAY_ERR_STATS_MISMATCH;
            return ES_OK;
        }
    }

    ScopedTempDir workDir{createUniqueWorkDir(params->temp_work_dir)};
    if (workDir.path.empty()) {
        out->verdict = ES_REPLAY_ERR_IO;
        return ES_OK;
    }
    if (params->assets_dir != nullptr && params->assets_dir[0] != '\0') {
        const fs::path assetsRoot(params->assets_dir);
        copySafeSubdir(assetsRoot, workDir.path, "imports");
        copySafeSubdir(assetsRoot, workDir.path, "fonts");
        copySafeSubdir(assetsRoot, workDir.path, "tips");
    }

    es_config cfg{};
    cfg.canvas_w = cw;
    cfg.canvas_h = ch;
    cfg.budget_bytes = 64u * 1024u * 1024u;
    cfg.dp_per_px = 1.0f;

    CpuRenderBackend backend;
    Engine engine(cfg, &backend);
    if (engine.glInit() != ES_OK) {
        out->verdict = ES_REPLAY_ERR_UNSUPPORTED;
        return ES_OK;
    }
    if (engine.openDocument(workDir.path.string().c_str()) != ES_OK) {
        out->verdict = ES_REPLAY_ERR_IO;
        return ES_OK;
    }
    engine.setPresentOptions(params->paper_tint_argb, params->paper_grain, false, 0, 0.0f, 0u);
    if (engine.replayJournalRecords(jr.records) != ES_OK) {
        engine.closeDocument();
        out->verdict = ES_REPLAY_ERR_INVALID_JOURNAL;
        return ES_OK;
    }

    const bool withPaper = params->with_paper != 0;
    formats::PngStreamReader refReader;
    formats::FileByteSource refSource(params->reference_png_path != nullptr ? params->reference_png_path : "");
    bool refReady = false;
    std::vector<std::uint8_t> refRowRgba;
    int maxChannelDiff = 0;
    if (params->reference_png_path != nullptr && params->reference_png_path[0] != '\0' && refSource.isOpen()) {
        if (refReader.begin(refSource).ok &&
            refReader.width() == static_cast<int>(cw) &&
            refReader.height() == static_cast<int>(ch)) {
            refReady = true;
            refRowRgba.resize(static_cast<std::size_t>(cw) * 4u);
        }
    }

    formats::PngProvenanceDigest digest{};
    const int digestRc = engine.computeProvenanceDigest(
        withPaper, digest,
        refReady ? std::function<void(int, const std::uint8_t*, int)>(
                       [&](int, const std::uint8_t* row, int) {
                           if (!refReady) return;
                           if (!refReader.readRow(refRowRgba.data()).ok) {
                               refReady = false;
                               return;
                           }
                           const int channels = withPaper ? 3 : 4;
                           for (std::uint32_t x = 0; x < cw; ++x) {
                               for (int c = 0; c < channels; ++c) {
                                   const int a = row[static_cast<std::size_t>(x) * channels + c];
                                   const int b = refRowRgba[static_cast<std::size_t>(x) * 4u + c];
                                   maxChannelDiff = std::max(maxChannelDiff, std::abs(a - b));
                               }
                           }
                       })
                 : std::function<void(int, const std::uint8_t*, int)>{});
    engine.closeDocument();
    if (digestRc != ES_OK) {
        out->verdict = ES_REPLAY_ERR_UNSUPPORTED;
        return ES_OK;
    }
    if (refReady) {
        refReader.finish();
        out->max_channel_diff = maxChannelDiff;
    }

    std::memcpy(out->replayed_pixels_sha256, digest.canonicalPixelsSha256.data(), 32u);
    out->replayed_phash_64 = digest.phash64;
    out->replayed_dhash_64 = digest.dhash64;
    if (params->has_expected_phash != 0) {
        out->phash_distance = formats::hammingDistance64(params->expected_phash_64, digest.phash64);
        out->dhash_distance = formats::hammingDistance64(params->expected_dhash_64, digest.dhash64);
    }

    if (params->has_expected_pixels_sha256 != 0) {
        Digest256 expectedPx{};
        std::memcpy(expectedPx.data(), params->expected_pixels_sha256, 32u);
        if (Sha256::constantTimeEqual(expectedPx, digest.canonicalPixelsSha256)) {
            out->verdict = ES_REPLAY_VERIFIED_FULL;
            return ES_OK;
        }
        if (refReady && maxChannelDiff <= 1) {
            out->verdict = ES_REPLAY_VERIFIED_TOLERANCE;
            return ES_OK;
        }
        const int maxPh = params->max_phash_dist > 0 ? params->max_phash_dist : 2;
        const int maxDh = params->max_dhash_dist > 0 ? params->max_dhash_dist : 2;
        if (!refReady && params->has_expected_phash != 0 &&
            out->phash_distance <= maxPh && out->dhash_distance <= maxDh) {
            out->verdict = ES_REPLAY_VERIFIED_TOLERANCE;
            return ES_OK;
        }
        out->verdict = ES_REPLAY_ERR_PIXELS_MISMATCH;
        return ES_OK;
    }

    out->verdict = ES_REPLAY_VERIFIED_FULL;
    return ES_OK;
}

} // namespace esquisse
