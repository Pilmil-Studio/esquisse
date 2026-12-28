// Mélange humide qui évolue pendant le geste (specs/evolutions/22). Données fabriquées.
#include <gtest/gtest.h>

#include <cstddef>

#include "FxDoc.hpp"
#include "core/RecordCodec.hpp"
#include "esquisse_engine.h"

namespace esquisse::test {
namespace {

constexpr int kW = 1024;

es_brush_dynamics wetDynamics(bool evolve) {
    es_brush_dynamics d = fxTipDynamics(-1);
    d.hue_jitter = d.sat_jitter = d.light_jitter = d.opacity_jitter = d.contour_noise = -1.0f;
    d.dual_tip_scale = d.dual_tip_strength = d.pressure_gamma = -1.0f;
    d.wet_evolve = evolve ? 1 : 0;
    return d;
}

// Rouge humide à droite, puis un trait bleu parti d'une zone sèche à gauche.
FxImage paint(FxDoc& doc, bool evolve) {
    const es_brush_dynamics d = wetDynamics(evolve);
    EXPECT_EQ(doc.stroke(ES_BRUSH_MARKER, 0xFFD02020u, 600.0f, 900.0f, 100.0f, 30.0f, 3, 0.0, 1.0f, nullptr, 0.9f),
              ES_OK);
    EXPECT_EQ(doc.stroke(ES_BRUSH_MARKER, 0xFF2040D0u, 40.0f, 900.0f, 100.0f, 20.0f, 4, 500.0, 0.8f, nullptr, 0.9f, &d),
              ES_OK);
    return doc.compose();
}

TEST(WetEvolveRecordTest, TheWetTilesTravelWithTheStroke) {
    StrokeBeginPayload p;
    EXPECT_EQ(encodeStrokeBegin(p)[0], 5u);
    p.wetMap = {{2, 0, 230}, {3, 0, 12}};
    StrokeBeginPayload q;
    ASSERT_TRUE(decodeStrokeBegin(encodeStrokeBegin(p), q));
    ASSERT_EQ(q.wetMap.size(), 2u);
    EXPECT_EQ(q.wetMap[1].tx, 3);
    EXPECT_EQ(q.wetMap[1].wetness, 12);
}

TEST(WetEvolveEngineTest, AStrokeStartedOnDryPaperPicksUpOnTheWayAndReplays) {
    FxDoc fixed(kW), moving(kW);
    const FxImage a = paint(fixed, false);
    const FxImage b = paint(moving, true);
    ASSERT_EQ(a.size(), b.size());
    bool dryPartSame = true, wetPartSame = true;
    for (std::size_t i = 0; i < a.size(); ++i) {
        const std::size_t x = (i / 4u) % kW;
        if (a[i] != b[i]) (x < 450 ? dryPartSame : wetPartSame) = false;
    }
    EXPECT_TRUE(dryPartSame);
    EXPECT_FALSE(wetPartSame);
    ASSERT_EQ(es_undo(moving.e()), 1);
    ASSERT_EQ(es_redo(moving.e()), 1);
    EXPECT_EQ(moving.compose(), b);
    moving.restart(false);
    EXPECT_EQ(moving.compose(), b);
}

}  // namespace
}  // namespace esquisse::test
