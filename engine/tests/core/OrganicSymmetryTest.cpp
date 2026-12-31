// Symétrie organique (piste 15). Données fabriquées.
#include <gtest/gtest.h>

#include "FxDoc.hpp"
#include "core/RecordCodec.hpp"
#include "esquisse_engine.h"

namespace esquisse::test {
namespace {

TEST(OrganicSymmetryRecordTest, TheAmountIsWrittenOnlyWithASymmetry) {
    StrokeBeginPayload p;
    p.symmetryMode = ES_SYM_VERTICAL;
    p.symmetryOrganic = 0.5f;
    const auto bytes = encodeStrokeBegin(p);
    EXPECT_EQ(bytes[0], 11u);
    StrokeBeginPayload q;
    ASSERT_TRUE(decodeStrokeBegin(bytes, q));
    EXPECT_EQ(q.symmetryOrganic, 0.5f);
}

FxImage mirrored(FxDoc& doc, float organic) {
    EXPECT_EQ(es_set_symmetry(doc.e(), ES_SYM_VERTICAL, 150.0f, 100.0f, 0), ES_OK);
    EXPECT_EQ(es_set_symmetry_organic(doc.e(), organic), ES_OK);
    EXPECT_EQ(doc.stroke(ES_BRUSH_MARKER, 0xFF102030u, 30.0f, 110.0f, 100.0f, 16.0f, 7), ES_OK);
    return doc.compose();
}

TEST(OrganicSymmetryEngineTest, OnlyTheMirroredBranchesVaryAndTheyReplay) {
    FxDoc exact, organic;
    const FxImage a = mirrored(exact, 0.0f);
    const FxImage b = mirrored(organic, 1.0f);
    ASSERT_EQ(a.size(), b.size());
    const std::size_t row = a.size() / 200u;   // toile de 200 lignes
    bool leftSame = true, rightSame = true;
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (a[i] != b[i]) ((i % row) < row / 2 ? leftSame : rightSame) = false;
    }
    EXPECT_TRUE(leftSame);     // le trait sous le doigt reste celui du doigt
    EXPECT_FALSE(rightSame);
    organic.restart(false);    // rejeu sans le réglage de session : la graine et la mesure viennent du journal
    EXPECT_EQ(organic.compose(), b);
}

}  // namespace
}  // namespace esquisse::test
