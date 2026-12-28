#include <gtest/gtest.h>
#include "innovations/JournalWorkflow.hpp"
#include "core/RecordCodec.hpp"

namespace esquisse {
namespace {

TEST(JournalWorkflowTest, LivingJournalRestylesAndRemovesStrokeDeterministically) {
    std::vector<JournalRecord> recs = {
        {RecordType::STROKE_BEGIN, 1, {0x10, 0x20, 0x30, 0xFF}},
        {RecordType::STROKE_SAMPLES, 2, {1, 2}},
        {RecordType::STROKE_END, 3, {}},
        {RecordType::STROKE_BEGIN, 4, {0xAA, 0xBB, 0xCC, 0xFF}},
        {RecordType::STROKE_END, 5, {}},
    };
    auto restyled = JournalLivingOps::restyleStrokeBegin(recs, 1, {0x55, 0x66, 0x77, 0xFF});
    ASSERT_TRUE(restyled.applied);
    EXPECT_EQ(restyled.replayFromSeq, 1u);
    EXPECT_EQ(restyled.records[0].payload[0], 0x55);

    auto removed = JournalLivingOps::removeStepBySeq(restyled.records, 1);
    ASSERT_TRUE(removed.applied);
    ASSERT_EQ(removed.records.size(), 2u);
    EXPECT_EQ(removed.records[0].seq, 4u);

    JournalBranchRef ref{"variante-encre", 4, 5};
    JournalBranchRef decoded;
    EXPECT_TRUE(JournalLivingOps::decodeBranchRef(JournalLivingOps::encodeBranchRef(ref), decoded));
    EXPECT_EQ(decoded.name, "variante-encre");
    EXPECT_EQ(decoded.forkSeq, 4u);
}

TEST(JournalWorkflowTest, WorkshopCameraPlansFixedFrameAndPalette) {
    StrokeBeginPayload red;
    red.layerId = 7;
    red.color = 0xFFCC2211u;
    StrokeBeginPayload eraser = red;
    eraser.color = 0xFF00FF00u;
    eraser.params.erase = true;
    FillPayload fill;
    fill.layerId = 7;
    fill.argb = 0xFF1144AAu;
    std::vector<JournalRecord> recs = {
        {RecordType::STROKE_BEGIN, 1, encodeStrokeBegin(red)},
        {RecordType::STROKE_END, 2, {}},
        {RecordType::STROKE_BEGIN, 3, encodeStrokeBegin(eraser)},
        {RecordType::STROKE_END, 4, {}},
        {RecordType::FILL, 5, encodeFill(fill)},
        {RecordType::FILL, 6, {0x77}},
    };
    auto plan = WorkshopCamera::planFixedFrame(1200, 1920, recs, 3);
    EXPECT_EQ(plan.frameWidth, 1200);
    EXPECT_EQ(plan.frameHeight, 1920);
    ASSERT_EQ(plan.keyframeSeqs.size(), 3u);
    // Les couleurs peintes, lues par le codec du journal : ni la gomme, ni un enregistrement illisible.
    EXPECT_EQ(plan.paletteArgb, (std::vector<std::uint32_t>{0xFFCC2211u, 0xFF1144AAu}));
}

TEST(JournalWorkflowTest, RemovingUnfinishedStrokeKeepsTheRestOfTheDrawing) {
    // Arrêt brutal pendant le trait 1 : pas de STROKE_END, le trait suivant commence directement.
    std::vector<JournalRecord> recs = {
        {RecordType::STROKE_BEGIN, 1, {1}},
        {RecordType::STROKE_SAMPLES, 2, {1}},
        {RecordType::STROKE_BEGIN, 3, {1}},
        {RecordType::STROKE_END, 4, {}},
        {RecordType::FILL, 5, {1}},
    };
    auto removed = JournalLivingOps::removeStepBySeq(recs, 1);
    ASSERT_TRUE(removed.applied);
    ASSERT_EQ(removed.records.size(), 3u);
    EXPECT_EQ(removed.records.front().seq, 3u);
}

TEST(JournalWorkflowTest, DecodersRejectOversizedLengths) {
    std::vector<std::uint8_t> branch = {'E', 'S', 'Q', 'B', 'R', '1', 0xFF, 0xFF, 0xFF, 0xFF, 'a'};
    JournalBranchRef ref;
    EXPECT_FALSE(JournalLivingOps::decodeBranchRef(branch, ref));

    auto patch = TandemSession::encodeDeltaPatch(1, 1, {{RecordType::FILL, 3, {9, 8}}});
    // Longueur de charge utile démesurée, somme de contrôle recalculée : seul le contrôle de borne peut refuser.
    const std::size_t lenOff = 8 + 4 + 8 + 4 + 1 + 8;
    for (std::size_t i = 0; i < 4; ++i) patch[lenOff + i] = 0xFF;
    std::uint32_t h = 2166136261u;
    for (std::size_t i = 0; i + 4 < patch.size(); ++i) h = (h ^ patch[i]) * 16777619u;
    for (std::size_t i = 0; i < 4; ++i) patch[patch.size() - 4 + i] = static_cast<std::uint8_t>(h >> (8 * i));
    TandemPatch out;
    EXPECT_FALSE(TandemSession::decodeDeltaPatch(patch, out));
}

TEST(JournalWorkflowTest, TandemDeltaPatchRoundtripDeduplicatesAndDetectsCorruption) {
    std::vector<JournalRecord> local = {
        {RecordType::STROKE_BEGIN, 1, {1}},
        {RecordType::STROKE_END, 2, {}},
    };
    std::vector<JournalRecord> delta = {
        {RecordType::STROKE_END, 2, {}},
        {RecordType::FILL, 3, {9, 8, 7, 255}},
    };
    auto encoded = TandemSession::encodeDeltaPatch(42, 1, delta);
    TandemPatch patch;
    ASSERT_TRUE(TandemSession::decodeDeltaPatch(encoded, patch));
    EXPECT_EQ(patch.peerId, 42u);
    auto merged = TandemSession::mergePatches(local, patch);
    ASSERT_EQ(merged.size(), 3u);
    EXPECT_EQ(merged[2].seq, 3u);

    encoded[10] ^= 0xFFu;
    EXPECT_FALSE(TandemSession::decodeDeltaPatch(encoded, patch));
}

TEST(JournalWorkflowTest, OrganicSymmetryIsDeterministicWithinJitterBounds) {
    auto v0 = OrganicSymmetry::branchVariation(0, 12345u, 0.15f, 0.10f, 0.20f);
    auto v0Again = OrganicSymmetry::branchVariation(0, 12345u, 0.15f, 0.10f, 0.20f);
    auto v1 = OrganicSymmetry::branchVariation(1, 12345u, 0.15f, 0.10f, 0.20f);
    EXPECT_FLOAT_EQ(v0.pressureMult, v0Again.pressureMult);
    EXPECT_NE(v0.pressureMult, v1.pressureMult);
    EXPECT_GE(v1.pressureMult, 0.85f);
    EXPECT_LE(v1.pressureMult, 1.15f);
}

} // namespace
} // namespace esquisse
