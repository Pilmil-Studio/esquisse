// Finition de pointe à la levée (piste 21). Données fabriquées.
#include <gtest/gtest.h>

#include <cstddef>
#include <vector>

#include "FxDoc.hpp"
#include "brush/StrokeBuilder.hpp"
#include "core/RecordCodec.hpp"
#include "esquisse_engine.h"

namespace esquisse::test {
namespace {

// Geste de 280 px à 1,25 px/ms ; `hold` : le doigt reste immobile 200 ms avant de se lever.
std::vector<BrushSample> flick(bool hold) {
    std::vector<BrushSample> s;
    for (int i = 0; i < 29; ++i) {
        BrushSample b{};
        b.x = 20.0f + 10.0f * static_cast<float>(i);
        b.y = 50.0f;
        b.t = 8.0f * static_cast<float>(i);
        b.pressure = 0.8f;
        s.push_back(b);
    }
    if (hold) {
        BrushSample b = s.back();
        b.t += 200.0f;
        s.push_back(b);
    }
    return s;
}

std::vector<Dab> dabsFor(const BrushParams& p, const std::vector<BrushSample>& s) {
    return buildStroke(p, 5, s.data(), static_cast<int>(s.size()));
}

BrushParams round(float lift) {
    BrushParams p;
    p.baseRadius = 12.0f;
    p.startStyle = p.endStyle = EdgeStyle::Round;
    p.liftTaper = lift;
    return p;
}

TEST(LiftOffBuilderTest, FastReleaseThinsOnlyTheLastMillimetres) {
    const auto s = flick(false);
    const auto plain = dabsFor(round(0.0f), s);
    const auto lifted = dabsFor(round(1.0f), s);
    ASSERT_EQ(plain.size(), lifted.size());
    EXPECT_LT(lifted.back().radius, plain.back().radius * 0.3f);
    // Borné : ni plus de 6 rayons, ni ce qui a été tracé plus de 80 ms avant la levée.
    for (std::size_t i = 0; i < plain.size(); ++i) {
        EXPECT_EQ(lifted[i].x, plain[i].x);
        if (plain[i].x < s.back().x - 6.0f * 12.0f - 4.0f) {   // à un pas de tampon près
            EXPECT_EQ(lifted[i].radius, plain[i].radius) << i;
        }
    }
}

TEST(LiftOffBuilderTest, AStoppedFingerKeepsItsRoundEnd) {
    const auto s = flick(true);
    const auto plain = dabsFor(round(0.0f), s);
    const auto lifted = dabsFor(round(1.0f), s);
    ASSERT_EQ(plain.size(), lifted.size());
    for (std::size_t i = 0; i < plain.size(); ++i) EXPECT_EQ(lifted[i].radius, plain[i].radius) << i;
}

TEST(LiftOffRecordTest, TheSettingIsWrittenOnlyWhenUsed) {
    StrokeBeginPayload p;
    p.layerId = 3;
    EXPECT_EQ(encodeStrokeBegin(p).size(), 98u);
    EXPECT_EQ(encodeStrokeBegin(p)[0], 5u);
    p.params.liftTaper = 0.5f;
    const auto bytes = encodeStrokeBegin(p);
    EXPECT_EQ(bytes[0], 11u);
    StrokeBeginPayload q;
    ASSERT_TRUE(decodeStrokeBegin(bytes, q));
    EXPECT_EQ(q.params.liftTaper, 0.5f);
    EXPECT_TRUE(q.selection.whole);
    EXPECT_FALSE(q.targetMask);
    auto cut = bytes;
    cut.resize(cut.size() - 1);
    EXPECT_FALSE(decodeStrokeBegin(cut, q));
}

es_brush_dynamics studioDynamics() {
    es_brush_dynamics d = fxTipDynamics(-1);
    d.hue_jitter = d.sat_jitter = d.light_jitter = d.opacity_jitter = d.contour_noise = -1.0f;
    d.dual_tip_scale = d.dual_tip_strength = d.pressure_gamma = -1.0f;
    return d;
}

TEST(LiftOffEngineTest, ChangesTheEndAndReplaysPixelForPixel) {
    es_brush_dynamics d = studioDynamics();
    const auto paint = [&](FxDoc& doc) {
        EXPECT_EQ(doc.stroke(ES_BRUSH_MARKER, 0xFF102030u, 30.0f, 270.0f, 100.0f, 24.0f, 7, 0.0, 1.0f, nullptr, 0.0f, &d),
                  ES_OK);
        return doc.compose();
    };
    FxDoc plain;
    const FxImage base = paint(plain);
    d.lift_taper = 1.0f;
    FxDoc doc;
    const FxImage lifted = paint(doc);
    EXPECT_NE(lifted, base);
    doc.restart(false);
    EXPECT_EQ(doc.compose(), lifted);
}

}  // namespace
}  // namespace esquisse::test
