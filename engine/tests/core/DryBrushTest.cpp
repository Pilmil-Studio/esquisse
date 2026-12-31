// Brosses à accumulation sèche (piste 10). Données fabriquées.
#include <gtest/gtest.h>

#include <vector>

#include "FxDoc.hpp"
#include "brush/StrokeBuilder.hpp"
#include "core/RecordCodec.hpp"
#include "esquisse_engine.h"

namespace esquisse::test {
namespace {

std::vector<Dab> line(bool dry, float msPerStep) {
    std::vector<BrushSample> s;
    for (int i = 0; i < 20; ++i) {
        BrushSample b{};
        b.x = 20.0f + 10.0f * static_cast<float>(i);
        b.y = 50.0f;
        b.t = msPerStep * static_cast<float>(i);
        b.pressure = 0.8f;
        s.push_back(b);
    }
    BrushParams p;
    p.dryAccumulation = dry;
    p.startStyle = p.endStyle = EdgeStyle::Round;   // attaque indépendante de la vitesse
    return buildStroke(p, 5, s.data(), static_cast<int>(s.size()));
}

TEST(DryBrushBuilderTest, ASlowHandDepositsMoreThanAFastOne) {
    const auto plain = line(false, 8.0f);
    const auto fast = line(true, 4.0f);
    const auto slow = line(true, 200.0f);
    ASSERT_EQ(plain.size(), slow.size());
    const std::size_t mid = plain.size() / 2;
    EXPECT_LT(fast[mid].flow, slow[mid].flow);
    EXPECT_LT(slow[mid].flow, plain[mid].flow + 1e-6f);
    EXPECT_EQ(slow[mid].radius, plain[mid].radius);
}

es_brush_dynamics dryDynamics(bool on) {
    es_brush_dynamics d = fxTipDynamics(-1);
    d.hue_jitter = d.sat_jitter = d.light_jitter = d.opacity_jitter = d.contour_noise = -1.0f;
    d.dual_tip_scale = d.dual_tip_strength = d.pressure_gamma = -1.0f;
    d.dry_accumulation = on ? 1 : 0;
    return d;
}

TEST(DryBrushEngineTest, PassesBuildUpOnTheGrainAndReplay) {
    const es_brush_dynamics d = dryDynamics(true);
    FxDoc doc;
    const auto pass = [&](std::uint64_t seed) {
        EXPECT_EQ(doc.stroke(ES_BRUSH_PENCIL, 0xFF000000u, 30.0f, 270.0f, 100.0f, 30.0f, seed, 0.0, 1.0f, nullptr, 0.0f, &d),
                  ES_OK);
        return doc.compose();
    };
    const auto ink = [](const FxImage& img) {
        long sum = 0;
        for (std::size_t i = 0; i < img.size(); i += 4) sum += 255 - img[i];
        return sum;
    };
    const FxImage once = pass(3);
    const FxImage twice = pass(4);
    EXPECT_GT(ink(twice), ink(once) * 11 / 10);
    doc.restart(false);
    EXPECT_EQ(doc.compose(), twice);
    StrokeBeginPayload p;
    p.params.dryAccumulation = true;
    StrokeBeginPayload q;
    ASSERT_TRUE(decodeStrokeBegin(encodeStrokeBegin(p), q));
    EXPECT_TRUE(q.params.dryAccumulation);
}

}  // namespace
}  // namespace esquisse::test
