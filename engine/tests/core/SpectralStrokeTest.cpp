// Mélange pigmentaire spectral (piste 1) : identité, puis drapeau de trait. Données fabriquées.
#include <gtest/gtest.h>

#include <cstdint>
#include <cstdlib>

#include "FxDoc.hpp"
#include "core/RecordCodec.hpp"
#include "esquisse_engine.h"
#include "innovations/PigmentPhysics.hpp"

namespace esquisse::test {
namespace {

TEST(SpectralMixTest, MixingAColourWithItselfLeavesItUnchanged) {
    for (std::uint32_t r = 0; r <= 255; r += 51) {
        for (std::uint32_t g = 0; g <= 255; g += 51) {
            for (std::uint32_t b = 0; b <= 255; b += 51) {
                const std::uint32_t c = 0xFF000000u | (r << 16) | (g << 8) | b;
                for (float t : {0.0f, 0.3f, 0.5f, 1.0f}) ASSERT_EQ(SpectralMix::mixRgba(c, c, t), c) << r << ',' << g << ',' << b;
            }
        }
    }
}

TEST(SpectralMixTest, EndsAreTheTwoColoursAndGreysStayNeutral) {
    EXPECT_EQ(SpectralMix::mixRgba(0xFFC83214u, 0xFF1450C8u, 0.0f), 0xFFC83214u);
    EXPECT_EQ(SpectralMix::mixRgba(0xFFC83214u, 0xFF1450C8u, 1.0f), 0xFF1450C8u);
    const std::uint32_t grey = SpectralMix::mixRgba(0xFF000000u, 0xFFFFFFFFu, 0.5f);
    EXPECT_LE(std::abs(static_cast<int>((grey >> 16) & 0xFF) - static_cast<int>(grey & 0xFF)), 1);
    EXPECT_LE(std::abs(static_cast<int>((grey >> 8) & 0xFF) - static_cast<int>(grey & 0xFF)), 1);
    // Rouge et blanc : un rose, pas un orange.
    const std::uint32_t pink = SpectralMix::mixRgba(0xFFFF0000u, 0xFFFFFFFFu, 0.5f);
    EXPECT_LT(std::abs(static_cast<int>((pink >> 8) & 0xFF) - static_cast<int>(pink & 0xFF)), 40);
}

es_brush_dynamics spectralDynamics(bool on) {
    es_brush_dynamics d = fxTipDynamics(-1);
    d.hue_jitter = d.sat_jitter = d.light_jitter = d.opacity_jitter = d.contour_noise = -1.0f;
    d.dual_tip_scale = d.dual_tip_strength = d.pressure_gamma = -1.0f;
    d.spectral_mix = on ? 1 : 0;
    return d;
}

FxImage blueOverYellow(FxDoc& doc, bool spectral) {
    const es_brush_dynamics d = spectralDynamics(spectral);
    EXPECT_EQ(doc.stroke(ES_BRUSH_MARKER, 0xFFFFDD00u, 30.0f, 270.0f, 100.0f, 30.0f, 3), ES_OK);
    EXPECT_EQ(doc.stroke(ES_BRUSH_MARKER, 0xFF0044DDu, 30.0f, 270.0f, 100.0f, 20.0f, 4, 0.0, 0.5f, nullptr, 0.0f, &d),
              ES_OK);
    return doc.compose();
}

TEST(SpectralStrokeEngineTest, BlueOverYellowTurnsGreenAndReplays) {
    FxDoc plain, doc;
    const FxImage a = blueOverYellow(plain, false);
    const FxImage b = blueOverYellow(doc, true);
    const std::size_t at = (b.size() / 200u) * 100u + 150u * 4u;
    EXPECT_GT(b[at + 1], b[at]);
    EXPECT_GT(b[at + 1], b[at + 2]);
    EXPECT_NE(a, b);
    doc.restart(false);
    EXPECT_EQ(doc.compose(), b);
    StrokeBeginPayload p;
    p.params.spectralMix = true;
    StrokeBeginPayload q;
    ASSERT_TRUE(decodeStrokeBegin(encodeStrokeBegin(p), q));
    EXPECT_TRUE(q.params.spectralMix);
}

}  // namespace
}  // namespace esquisse::test
