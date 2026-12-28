// Gomme « mie de pain » : les sommets du grain partent d'abord, à la fusion (piste 5). Données fabriquées.
#include <gtest/gtest.h>

#include <cstdint>
#include <vector>

#include "FxDoc.hpp"
#include "brush/BrushParams.hpp"
#include "core/RecordCodec.hpp"
#include "esquisse_engine.h"
#include "render_cpu/CpuRenderBackend.hpp"
#include "tiles/TileConstants.hpp"
#include "render_cpu/PixelMath.hpp"

namespace esquisse::test {
namespace {

TEST(GrainLiftMathTest, PeaksLeaveBeforeValleysWithoutAJump) {
    EXPECT_GT(pixel_math::grainLift(0.95f, 0.35f), pixel_math::grainLift(0.05f, 0.35f) + 0.2f);
    EXPECT_EQ(pixel_math::grainLift(1.0f, 0.0f), 0.0f);
    // Continue en g comme en pression : CPU et GPU n'arrondissent pas au même endroit.
    for (int p = 0; p <= 100; ++p) {
        for (int g = 1; g <= 1000; ++g) {
            const float a = pixel_math::grainLift((g - 1) / 1000.0f, p / 100.0f);
            const float b = pixel_math::grainLift(g / 1000.0f, p / 100.0f);
            ASSERT_LT(std::abs(a - b), 0.02f) << p << ' ' << g;
        }
    }
}

TEST(GrainLiftRecordTest, OnlyTheKneadedEraserAsksForIt) {
    EXPECT_TRUE(presetParams(BrushPreset::KneadedEraser).grainLift);
    EXPECT_FALSE(presetParams(BrushPreset::Eraser).grainLift);
    StrokeBeginPayload p;
    p.params = presetParams(BrushPreset::KneadedEraser);
    StrokeBeginPayload q;
    ASSERT_TRUE(decodeStrokeBegin(encodeStrokeBegin(p), q));
    EXPECT_TRUE(q.params.grainLift);
}

TEST(GrainLiftEngineTest, ErasingLeavesGrainAnchoredToTheSheetAndReplays) {
    FxDoc doc;
    ASSERT_EQ(doc.stroke(ES_BRUSH_MARKER, 0xFF000000u, 20.0f, 280.0f, 100.0f, 40.0f, 3), ES_OK);
    const FxImage before = doc.compose();
    ASSERT_EQ(doc.stroke(ES_BRUSH_KNEADED_ERASER, 0xFF000000u, 40.0f, 260.0f, 100.0f, 24.0f, 4), ES_OK);
    const FxImage after = doc.compose();
    // Au cœur de la zone gommée, des pixels voisins restent nettement différents (grain).
    const std::size_t row = before.size() / 200u;
    int lightest = 0, darkest = 255;
    for (int x = 100; x < 200; ++x) {
        const int v = after[row * 100u + static_cast<std::size_t>(x) * 4u];
        lightest = std::max(lightest, v);
        darkest = std::min(darkest, v);
    }
    EXPECT_GT(lightest - darkest, 60);
    doc.restart(false);
    EXPECT_EQ(doc.compose(), after);
}

// La pointe prédite (tampons à l'écran seulement) montre le même grain que la fusion.
TEST(GrainLiftRenderTest, ThePredictedTipShowsTheGrain) {
    CpuRenderBackend rb;
    ASSERT_TRUE(rb.init(64, 64));
    std::vector<std::uint8_t> black(kTileBytes, 0);
    for (std::size_t i = 3; i < black.size(); i += 4) black[i] = 255;
    rb.uploadActiveTile(0, 0, black.data());
    StrokeStyle style{};
    style.erase = true;
    style.grainLift = true;
    style.hardness = 1.0f;
    rb.beginStroke(style);
    Dab predicted{32.0f, 32.0f, 24.0f, 0.4f, 0.0f};
    const float identity[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    rb.present(identity, CanvasRect{}, &predicted, 1);
    int lightest = 0, darkest = 255;
    for (int x = 20; x < 44; ++x) {
        const int v = rb.screen()[(32u * 64u + static_cast<std::size_t>(x)) * 4u];
        lightest = std::max(lightest, v);
        darkest = std::min(darkest, v);
    }
    EXPECT_GT(lightest - darkest, 25);   // 0 sans grain
}

}  // namespace
}  // namespace esquisse::test
