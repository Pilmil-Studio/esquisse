// Couleur par trait, pression, inclinaison, vitesse et grain de la seconde pointe (#50). Données fabriquées.
#include <gtest/gtest.h>

#include <cstdint>
#include <set>
#include <vector>

#include "FxDoc.hpp"
#include "brush/BrushParams.hpp"
#include "brush/StrokeBuilder.hpp"
#include "core/RecordCodec.hpp"
#include "esquisse_engine.h"

namespace esquisse::test {
namespace {

std::uint64_t hashOf(const std::vector<std::uint8_t>& b) {
    std::uint64_t h = 14695981039346656037ULL;
    for (auto c : b) h = (h ^ c) * 1099511628211ULL;
    return h;
}

// Empreintes relevées sur main avant ces réglages : un journal qui n'en use pas reste identique octet pour octet.
TEST(ColourDynamicsRecordTest, UnusedSettingsLeaveTheJournalByteIdentical) {
    StrokeBeginPayload p;
    p.layerId = 3;
    p.seed = 7;
    EXPECT_EQ(encodeStrokeBegin(p).size(), 98u);
    EXPECT_EQ(hashOf(encodeStrokeBegin(p)), 0x24ba91f978c14c1fULL);
    p.params.hueJitter = 0.25f;
    p.params.dualTipShape = 2;
    p.params.dualTipStrength = 0.5f;
    EXPECT_EQ(encodeStrokeBegin(p).size(), 157u);
    EXPECT_EQ(hashOf(encodeStrokeBegin(p)), 0xfbde1e3bfbb0ba03ULL);
    p.timestampMs = 5.0;
    p.smudgeStrength = 0.3f;
    EXPECT_EQ(encodeStrokeBegin(p).size(), 170u);
    EXPECT_EQ(hashOf(encodeStrokeBegin(p)), 0x3a8cf44956c21843ULL);
}

TEST(ColourDynamicsRecordTest, NewSettingsSurviveTheJournal) {
    StrokeBeginPayload p;
    p.params.strokeColour = {0.1f, 0.2f, 0.3f};
    p.params.pressureColour = {-0.4f, 0.5f, -0.6f};
    p.params.tiltColour = {0.7f, -0.8f, 0.9f};
    p.params.speedColour = {-1.0f, 1.0f, 0.25f};
    p.params.dualGrain = 0.5f;
    p.params.dualGrainScale = 2.0f;
    StrokeBeginPayload q;
    ASSERT_TRUE(decodeStrokeBegin(encodeStrokeBegin(p), q));
    EXPECT_EQ(q.params.strokeColour, p.params.strokeColour);
    EXPECT_EQ(q.params.pressureColour, p.params.pressureColour);
    EXPECT_EQ(q.params.tiltColour, p.params.tiltColour);
    EXPECT_EQ(q.params.speedColour, p.params.speedColour);
    EXPECT_EQ(q.params.dualGrain, p.params.dualGrain);
    EXPECT_EQ(q.params.dualGrainScale, p.params.dualGrainScale);
}

// Pression croissante, inclinaison croissante, puis accélération.
std::vector<BrushSample> ramp() {
    std::vector<BrushSample> s;
    float x = 20.0f, t = 0.0f;
    for (int i = 0; i < 30; ++i) {
        BrushSample b{};
        const float u = static_cast<float>(i) / 29.0f;
        b.x = x;
        b.y = 50.0f;
        b.t = t;
        b.pressure = 0.1f + 0.9f * u;
        b.tilt = 1.4f * u;
        s.push_back(b);
        x += 2.0f + 20.0f * u;
        t += 12.0f;
    }
    return s;
}

std::vector<Dab> dabsFor(const BrushParams& p, std::uint64_t seed = 5) {
    const auto s = ramp();
    return buildStroke(p, seed, s.data(), static_cast<int>(s.size()));
}

int light(const Dab& d) { return static_cast<std::int8_t>(d.colourJitter[2]); }

TEST(ColourDynamicsBuilderTest, PerStrokeVariationIsConstantInsideAStrokeAndDiffersBetweenStrokes) {
    BrushParams p;
    p.strokeColour = {0.0f, 0.0f, 0.5f};
    std::set<int> across;
    for (std::uint64_t seed = 1; seed <= 8; ++seed) {
        const auto dabs = dabsFor(p, seed);
        ASSERT_GT(dabs.size(), 10u);
        for (const Dab& d : dabs) EXPECT_EQ(light(d), light(dabs.front()));
        across.insert(light(dabs.front()));
    }
    EXPECT_GT(across.size(), 5u);
}

TEST(ColourDynamicsBuilderTest, PressureTiltAndSpeedEachDriveTheColour) {
    for (int source = 0; source < 3; ++source) {
        SCOPED_TRACE(source);
        BrushParams p;
        (source == 0 ? p.pressureColour : source == 1 ? p.tiltColour : p.speedColour) = {0.0f, 0.0f, 0.8f};
        const auto up = dabsFor(p);
        ASSERT_GT(up.size(), 10u);
        EXPECT_LT(light(up.front()), 40);
        EXPECT_GT(light(up.back()), 80);
        (source == 0 ? p.pressureColour : source == 1 ? p.tiltColour : p.speedColour) = {0.0f, 0.0f, -0.8f};
        EXPECT_LT(light(dabsFor(p).back()), -80);
    }
}

TEST(ColourDynamicsBuilderTest, ColourSettingsDoNotMoveTheDabs) {
    BrushParams plain;
    plain.scatter = 0.4f;
    plain.angleJitter = 0.5f;
    BrushParams coloured = plain;
    coloured.strokeColour = {0.3f, 0.3f, 0.3f};
    coloured.pressureColour = {0.3f, 0.0f, 0.0f};
    const auto a = dabsFor(plain);
    const auto b = dabsFor(coloured);
    ASSERT_EQ(a.size(), b.size());
    for (std::size_t i = 0; i < a.size(); ++i) {
        EXPECT_EQ(a[i].x, b[i].x);
        EXPECT_EQ(a[i].radius, b[i].radius);
        EXPECT_EQ(a[i].flow, b[i].flow);
        EXPECT_EQ(a[i].angle, b[i].angle);
    }
}

es_brush_dynamics neutralDynamics() {
    es_brush_dynamics d = fxTipDynamics(-1);
    d.hue_jitter = d.sat_jitter = d.light_jitter = d.opacity_jitter = d.contour_noise = -1.0f;
    d.dual_tip_scale = d.dual_tip_strength = d.pressure_gamma = -1.0f;
    return d;
}

FxImage paint(FxDoc& doc, const es_brush_dynamics& d, std::uint64_t seed = 11) {
    EXPECT_EQ(doc.stroke(ES_BRUSH_MARKER, 0xFF3070B0u, 30.0f, 270.0f, 100.0f, 24.0f, seed, 0.0, 1.0f, nullptr, 0.0f, &d),
              ES_OK);
    return doc.compose();
}

TEST(ColourDynamicsEngineTest, PerStrokeColourChangesThePixelsAndReplays) {
    es_brush_dynamics d = neutralDynamics();
    FxDoc plain;
    const FxImage base = paint(plain, d);
    d.stroke_color[2] = 0.6f;
    FxDoc doc;
    const FxImage painted = paint(doc, d);
    EXPECT_NE(painted, base);
    doc.restart(false);
    EXPECT_EQ(doc.compose(), painted);
}

TEST(ColourDynamicsEngineTest, AShorterStructFromAnOlderCallerIsAccepted) {
    es_brush_dynamics d = neutralDynamics();
    d.stroke_color[2] = 0.6f;                              // au-delà de la taille annoncée : ignoré
    d.struct_size = offsetof(es_brush_dynamics, stroke_color);
    FxDoc a, b;
    EXPECT_EQ(paint(a, d), paint(b, neutralDynamics()));
}

TEST(ColourDynamicsEngineTest, DualTipGrainAddsTextureOnlyWhenAsked) {
    es_brush_dynamics d = neutralDynamics();
    d.dual_tip_shape = 0;
    d.dual_tip_scale = 1.0f;
    d.dual_tip_strength = 0.9f;
    FxDoc smooth, off, grainy;
    const FxImage reference = paint(smooth, d);
    d.dual_grain_scale = 1.0f;
    EXPECT_EQ(paint(off, d), reference);
    d.dual_grain = 1.0f;
    const FxImage textured = paint(grainy, d);
    EXPECT_NE(textured, reference);
    grainy.restart(false);
    EXPECT_EQ(grainy.compose(), textured);
}

}  // namespace
}  // namespace esquisse::test
