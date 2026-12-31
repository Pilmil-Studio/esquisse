#include "innovations/JournalWorkflow.hpp"

#include "core/RecordCodec.hpp"

#include <algorithm>
#include <cstring>
#include <unordered_set>

namespace esquisse {

namespace {

void writeU32(std::vector<std::uint8_t>& out, std::uint32_t v) {
    out.push_back(static_cast<std::uint8_t>(v & 0xFFu));
    out.push_back(static_cast<std::uint8_t>((v >> 8) & 0xFFu));
    out.push_back(static_cast<std::uint8_t>((v >> 16) & 0xFFu));
    out.push_back(static_cast<std::uint8_t>((v >> 24) & 0xFFu));
}

void writeU64(std::vector<std::uint8_t>& out, std::uint64_t v) {
    for (int i = 0; i < 8; ++i) {
        out.push_back(static_cast<std::uint8_t>((v >> (i * 8)) & 0xFFu));
    }
}

bool readU32(const std::vector<std::uint8_t>& in, std::size_t& off, std::uint32_t& out) {
    if (off + 4 > in.size()) return false;
    out = static_cast<std::uint32_t>(in[off]) |
          (static_cast<std::uint32_t>(in[off + 1]) << 8) |
          (static_cast<std::uint32_t>(in[off + 2]) << 16) |
          (static_cast<std::uint32_t>(in[off + 3]) << 24);
    off += 4;
    return true;
}

bool readU64(const std::vector<std::uint8_t>& in, std::size_t& off, std::uint64_t& out) {
    if (off + 8 > in.size()) return false;
    out = 0;
    for (int i = 0; i < 8; ++i) {
        out |= static_cast<std::uint64_t>(in[off + i]) << (i * 8);
    }
    off += 8;
    return true;
}

float hashUnit(std::uint64_t seed) {
    seed ^= seed >> 33;
    seed *= 0xff51afd7ed558ccduLL;
    seed ^= seed >> 33;
    seed *= 0xc4ceb9fe1a85ec53uLL;
    seed ^= seed >> 33;
    return static_cast<float>(seed & 0xFFFFFFu) / static_cast<float>(0xFFFFFFu);
}

} // namespace

LivingStrokeEditResult JournalLivingOps::restyleStrokeBegin(const std::vector<JournalRecord>& records,
                                                            std::uint64_t targetSeq,
                                                            const std::vector<std::uint8_t>& newPayload) {
    LivingStrokeEditResult res;
    res.records = records;
    for (auto& rec : res.records) {
        if (rec.seq == targetSeq && rec.type == RecordType::STROKE_BEGIN) {
            rec.payload = newPayload;
            res.applied = true;
            res.replayFromSeq = targetSeq;
            return res;
        }
    }
    return res;
}

LivingStrokeEditResult JournalLivingOps::removeStepBySeq(const std::vector<JournalRecord>& records,
                                                         std::uint64_t targetBeginSeq) {
    LivingStrokeEditResult res;
    bool skipping = false;
    for (const auto& rec : records) {
        if (!skipping && rec.seq == targetBeginSeq && rec.type == RecordType::STROKE_BEGIN) {
            skipping = true;
            res.applied = true;
            res.replayFromSeq = targetBeginSeq;
            continue;
        }
        if (skipping) {
            if (rec.type == RecordType::STROKE_SAMPLES) continue;
            skipping = false;
            if (rec.type == RecordType::STROKE_END || rec.type == RecordType::STROKE_CANCEL) continue;
            // Trait inachevé (arrêt pendant le tracé) : l'enregistrement suivant n'en fait pas partie.
        }
        res.records.push_back(rec);
    }
    return res;
}

std::vector<std::uint8_t> JournalLivingOps::encodeBranchRef(const JournalBranchRef& ref) {
    std::vector<std::uint8_t> out = {'E', 'S', 'Q', 'B', 'R', '1'};
    writeU32(out, static_cast<std::uint32_t>(ref.name.size()));
    out.insert(out.end(), ref.name.begin(), ref.name.end());
    writeU64(out, ref.forkSeq);
    writeU64(out, ref.headSeq);
    return out;
}

bool JournalLivingOps::decodeBranchRef(const std::vector<std::uint8_t>& bytes, JournalBranchRef& out) {
    if (bytes.size() < 6 || std::memcmp(bytes.data(), "ESQBR1", 6) != 0) return false;
    std::size_t off = 6;
    std::uint32_t len = 0;
    if (!readU32(bytes, off, len) || len > bytes.size() - off) return false;
    out.name.assign(reinterpret_cast<const char*>(bytes.data() + off), len);
    off += len;
    return readU64(bytes, off, out.forkSeq) && readU64(bytes, off, out.headSeq);
}

WorkshopCameraPlan WorkshopCamera::planFixedFrame(int canvasW, int canvasH,
                                                  const std::vector<JournalRecord>& records,
                                                  int maxKeyframes) {
    WorkshopCameraPlan plan;
    plan.frameWidth = std::max(1, canvasW);
    plan.frameHeight = std::max(1, canvasH);

    std::vector<std::uint64_t> stepEndSeqs;
    std::unordered_set<std::uint32_t> seenColors;
    for (const auto& r : records) {
        if (r.type == RecordType::STROKE_END || r.type == RecordType::FILL) {
            stepEndSeqs.push_back(r.seq);
        }
        if (plan.paletteArgb.size() >= 8) continue;
        std::uint32_t argb = 0;
        if (r.type == RecordType::STROKE_BEGIN) {
            StrokeBeginPayload stroke;
            if (!decodeStrokeBegin(r.payload, stroke) || stroke.params.erase || stroke.targetMask) continue;
            argb = stroke.color;
        } else if (r.type == RecordType::FILL) {
            FillPayload fill;
            if (!decodeFill(r.payload, fill) || fill.targetMask) continue;
            argb = fill.argb;
        } else {
            continue;
        }
        if (seenColors.insert(argb).second) plan.paletteArgb.push_back(argb);
    }

    if (!stepEndSeqs.empty() && maxKeyframes > 0) {
        int count = std::min<int>(maxKeyframes, static_cast<int>(stepEndSeqs.size()));
        for (int i = 0; i < count; ++i) {
            std::size_t idx = (count == 1)
                ? (stepEndSeqs.size() - 1)
                : (static_cast<std::size_t>(i) * (stepEndSeqs.size() - 1)) / static_cast<std::size_t>(count - 1);
            plan.keyframeSeqs.push_back(stepEndSeqs[idx]);
        }
    }
    return plan;
}

BranchVariation OrganicSymmetry::branchVariation(int branchIndex, std::uint64_t strokeSeed,
                                                 float pressureJitter, float widthJitter, float grainJitter) {
    auto jittered = [&](std::uint64_t salt, float jitter) -> float {
        float j = std::max(0.0f, std::min(0.5f, jitter));
        float u = hashUnit(strokeSeed ^ (static_cast<std::uint64_t>(branchIndex + 1) * salt));
        return 1.0f + (u * 2.0f - 1.0f) * j;
    };
    return {
        jittered(0x9e3779b97f4a7c15uLL, pressureJitter),
        jittered(0xbf58476d1ce4e5b9uLL, widthJitter),
        jittered(0x94d049bb133111ebuLL, grainJitter),
    };
}

} // namespace esquisse
