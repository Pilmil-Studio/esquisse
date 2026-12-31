#include <gtest/gtest.h>

#include <cmath>
#include <vector>

#include "../doc/test_temp_dir.hpp"
#include "core/Engine.hpp"
#include "esquisse_engine.h"
#include "input/Calibration.hpp"
#include "render_cpu/CpuRenderBackend.hpp"

namespace esquisse {
namespace {

constexpr float kDp = 1.5f;

// Droite à 60 dp/s pendant 5 s, échantillonnée à 120 Hz, avec un tremblement sinusoïdal (amplitude en px).
std::vector<RawSample> line(float amplitudePx, float pressure = -1.0f, double hz = 6.0) {
    std::vector<RawSample> v;
    for (int i = 0; i <= 600; ++i) {
        const double t = i * (1000.0 / 120.0);
        const float x = 100.0f + static_cast<float>(t) * 0.06f * kDp;
        const float y = 300.0f + amplitudePx * static_cast<float>(std::sin(2.0 * M_PI * hz * t / 1000.0));
        v.push_back({x, y, t, pressure, -1.0f, 0.0f, 0.0f});
    }
    return v;
}

// Gribouillis : la vitesse (ou la pression au stylet) oscille entre deux valeurs connues.
std::vector<RawSample> varied(bool stylus) {
    std::vector<RawSample> v;
    float x = 100.0f;
    for (int i = 0; i <= 600; ++i) {
        const double t = i * (1000.0 / 120.0);
        const bool fast = (i / 100) % 2 == 1;
        x += (fast ? 1.0f : 0.1f) * kDp * static_cast<float>(1000.0 / 120.0);   // 1 ou 0,1 dp/ms
        const float p = stylus ? (fast ? 0.7f : 0.2f) : -1.0f;
        v.push_back({x, 300.0f, t, p, -1.0f, 0.0f, 0.0f});
    }
    return v;
}

TEST(CalibrationTest, SteadyLineNeedsNoSmoothing) {
    const CalibrationResult r = calibrateInput(line(0.0f), {}, kDp);
    ASSERT_TRUE(r.hasStabilization);
    EXPECT_EQ(r.stabilizationPct, 0);
    EXPECT_FALSE(r.hasPressure);
    EXPECT_FALSE(r.hasSpeed);
}

TEST(CalibrationTest, TremorAboveTheDeadZoneRaisesSmoothing) {
    const CalibrationResult r = calibrateInput(line(3.0f), {}, kDp);
    ASSERT_TRUE(r.hasStabilization);
    EXPECT_GT(r.stabilizationPct, 0);
    EXPECT_LE(r.stabilizationPct, kCalibMaxStabilizationPct);
    EXPECT_GT(r.residualRawDp, 1.0f);
    EXPECT_LE(r.residualChosenDp, 1.0f);
}

// Les zigzags marqués passent pour des sommets, préservés à tout niveau : le réglage en place n'est pas touché.
TEST(CalibrationTest, UnreachableTargetLeavesSmoothingAlone) {
    const CalibrationResult r = calibrateInput(line(8.0f, -1.0f, 8.0), {}, kDp);
    EXPECT_FALSE(r.hasStabilization);
    EXPECT_GT(r.residualRawDp, 1.0f);
}

TEST(CalibrationTest, StylusPressureBoundsFollowTheGesture) {
    const CalibrationResult r = calibrateInput(line(0.0f, 0.5f), varied(true), kDp);
    ASSERT_TRUE(r.hasPressure);
    EXPECT_FALSE(r.hasSpeed);
    EXPECT_FLOAT_EQ(r.pressureMin, 0.2f);
    EXPECT_FLOAT_EQ(r.pressureMax, 0.7f);
}

TEST(CalibrationTest, FingerSpeedRangeFollowsTheGesture) {
    const CalibrationResult r = calibrateInput({}, varied(false), kDp);
    EXPECT_FALSE(r.hasStabilization);
    ASSERT_TRUE(r.hasSpeed);
    EXPECT_NEAR(r.speedMinDpPerMs, 0.1f, 0.02f);
    EXPECT_NEAR(r.speedMinDpPerMs + r.speedRangeDpPerMs, 1.0f, 0.02f);
}

TEST(CalibrationTest, ShortOrUniformGesturesGiveNothing) {
    std::vector<RawSample> brief = line(0.0f);
    brief.resize(60);
    EXPECT_LT(calibrateInput(brief, brief, kDp).residualRawDp, 0.0f);
    EXPECT_FALSE(calibrateInput({}, line(0.0f), kDp).hasSpeed);
    EXPECT_FALSE(calibrateInput({}, line(0.0f, 0.5f), kDp).hasPressure);
}

TEST(CalibrationTest, CApiRejectsBadArguments) {
    es_calibration out{};
    EXPECT_EQ(es_calibrate_input(nullptr, 3, nullptr, 0, kDp, &out), ES_ERR_ARGUMENT);
    EXPECT_EQ(es_calibrate_input(nullptr, 0, nullptr, 0, 0.0f, &out), ES_ERR_ARGUMENT);
    EXPECT_EQ(es_calibrate_input(nullptr, 0, nullptr, 0, kDp, &out), ES_OK);
    EXPECT_EQ(out.has_stabilization, 0);
}

// La plage de vitesse calibrée change la pression simulée des traits suivants ; (0, 0) rend les valeurs par défaut.
TEST(CalibrationTest, SimSpeedChangesSimulatedPressureOnly) {
    const auto pressures = [](float minSpeed, float range) {
        test::TempDir dir;
        es_config cfg{};
        cfg.canvas_w = 512;
        cfg.canvas_h = 384;
        cfg.budget_bytes = 24u * 1024u * 1024u;
        cfg.dp_per_px = kDp;
        CpuRenderBackend backend;
        Engine e(cfg, &backend);
        constexpr float view[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
        EXPECT_EQ(e.glInit(), ES_OK);
        EXPECT_EQ(e.openDocument(dir.path().c_str()), ES_OK);
        EXPECT_EQ(e.setSimSpeed(minSpeed, range), ES_OK);
        const es_raw_sample first{10.f, 100.f, 0.0, -1.f, -1.f, 0.f, 0.f};
        EXPECT_EQ(e.beginStroke(ES_BRUSH_PEN, 8.f, 0xFF000000u, 1.f, 1u, view, &first), ES_OK);
        for (int i = 1; i <= 60; ++i) {
            const es_raw_sample s{10.f + i * 6.f, 100.f, i * 8.0, -1.f, -1.f, 0.f, 0.f};
            EXPECT_EQ(e.addStrokeSamples(&s, 1), ES_OK);
        }
        EXPECT_EQ(e.endStroke(), ES_OK);
        EXPECT_EQ(e.closeDocument(), ES_OK);
        std::vector<std::uint8_t> bytes;
        for (const auto& r : JournalReader::readFrom(dir.file("journal.bin"), 0).records) {
            if (r.type == RecordType::STROKE_SAMPLES) {
                bytes.insert(bytes.end(), r.payload.begin(), r.payload.end());
            }
        }
        return bytes;
    };
    const auto defaults = pressures(0.f, 0.f);
    ASSERT_FALSE(defaults.empty());
    EXPECT_EQ(defaults, pressures(0.f, 0.f));
    EXPECT_NE(defaults, pressures(0.2f, 3.0f));
}

}  // namespace
}  // namespace esquisse
