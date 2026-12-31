// Remplissage « sous le trait » (piste 9). Données fabriquées.
#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>

#include "FxDoc.hpp"
#include "core/RecordCodec.hpp"
#include "esquisse_engine.h"

namespace esquisse::test {
namespace {

// Clarté (canal rouge) la plus forte en colonne 150 entre les deux traits : le papier qui perce fait un liseré.
int lightestBetween(const FxImage& img) {
    const std::size_t row = img.size() / 200u;
    int worst = 0;
    for (std::size_t y = 60; y <= 140; ++y) worst = std::max<int>(worst, img[row * y + 150u * 4u]);
    return worst;
}

FxImage filled(FxDoc& doc, int under) {
    EXPECT_EQ(doc.stroke(ES_BRUSH_PEN, 0xFF000000u, 20.0f, 280.0f, 60.3f, 6.0f, 3), ES_OK);
    EXPECT_EQ(doc.stroke(ES_BRUSH_PEN, 0xFF000000u, 20.0f, 280.0f, 140.3f, 6.0f, 4), ES_OK);
    EXPECT_EQ(es_set_fill_under(doc.e(), under), ES_OK);
    EXPECT_EQ(es_fill(doc.e(), 150.0f, 100.0f, 0xFF00C000u, 0.02f, 0, 0), ES_OK);
    return doc.compose();
}

TEST(FillUnderRecordTest, WrittenOnlyWhenUsed) {
    FillPayload p;
    p.layerId = 1;
    EXPECT_EQ(encodeFill(p)[0], 2u);
    p.underPx = 2;
    const auto bytes = encodeFill(p);
    EXPECT_EQ(bytes[0], 5u);
    FillPayload q;
    ASSERT_TRUE(decodeFill(bytes, q));
    EXPECT_EQ(q.underPx, 2);
    EXPECT_TRUE(q.selection.whole);
}

TEST(FillUnderEngineTest, ClosesTheFringeUnderTheLineAndReplays) {
    FxDoc bare, under;
    const FxImage a = filled(bare, 0);
    const FxImage b = filled(under, 3);
    EXPECT_GT(lightestBetween(a), 40);
    EXPECT_LE(lightestBetween(b), 8);
    // Le cœur du trait n'est pas repeint.
    const std::size_t core = (b.size() / 200u) * 60u + 150u * 4u;
    EXPECT_EQ(b[core + 1], a[core + 1]);
    under.restart(false);
    EXPECT_EQ(under.compose(), b);
}

}  // namespace
}  // namespace esquisse::test
