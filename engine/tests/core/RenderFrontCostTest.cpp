// Coût de renderFront pendant un trait : indépendant de la longueur du trait (aperçu de la queue sans copie
// du constructeur) et sans nouvelle allocation des tampons scratch en régime établi.
#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <vector>

#include "../doc/test_temp_dir.hpp"
#include "core/Engine.hpp"
#include "esquisse_engine.h"
#include "render_cpu/CpuRenderBackend.hpp"

namespace esquisse {
namespace {

constexpr float kView[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};

es_config costConfig() {
    es_config cfg{};
    cfg.budget_bytes = 64u * 1024u * 1024u;
    cfg.canvas_w = 512;
    cfg.canvas_h = 512;
    cfg.dp_per_px = 1.5f;
    return cfg;
}

es_raw_sample rawAt(float x, float y, double t) {
    es_raw_sample s{};
    s.sx = x;
    s.sy = y;
    s.t_ms = t;
    s.pressure = 0.7f;
    s.touch_major = -1.0f;
    return s;
}

// Point k d'un trait en cercles de 200 px de rayon, pas d'environ 3 px, rayon légèrement variable à chaque tour.
es_raw_sample circlePoint(int k) {
    const float angle = static_cast<float>(k) * 0.015f;
    const float r = 200.0f + 4.0f * std::sin(static_cast<float>(k) * 0.0031f);
    return rawAt(256.0f + r * std::cos(angle), 256.0f + r * std::sin(angle), 1000.0 + k * 8.0);
}

// Avance jusqu'à `points` points puis renvoie le temps moyen (µs) de renderFront sur `frames` images
// (un point ajouté avant chaque image, hors mesure). `withPrediction` : deux points prédits par image.
double meanFrameMicros(int points, int frames, bool withPrediction, std::size_t* capacityDelta) {
    const es_config cfg = costConfig();
    test::TempDir dir;
    CpuRenderBackend backend;
    Engine e(cfg, &backend);
    EXPECT_EQ(e.glInit(), ES_OK);
    EXPECT_EQ(e.openDocument(dir.path().c_str()), ES_OK);

    const es_raw_sample first = circlePoint(0);
    EXPECT_EQ(e.beginStroke(ES_BRUSH_PEN, 6.0f, 0xFF102030u, 1.0f, 7u, kView, &first), ES_OK);
    int k = 1;
    for (; k < points; k += 10) {
        es_raw_sample batch[10];
        const int n = std::min(10, points - k);
        for (int j = 0; j < n; ++j) {
            batch[j] = circlePoint(k + j);
        }
        EXPECT_EQ(e.addStrokeSamples(batch, n), ES_OK);
        e.renderFront(kView, nullptr, 0);
    }

    auto frame = [&](int idx) {
        const es_raw_sample p = circlePoint(idx);
        EXPECT_EQ(e.addStrokeSamples(&p, 1), ES_OK);
        es_raw_sample pred[2] = {circlePoint(idx + 1), circlePoint(idx + 2)};
        const auto t0 = std::chrono::steady_clock::now();
        e.renderFront(kView, withPrediction ? pred : nullptr, withPrediction ? 2 : 0);
        return std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
    };

    k = points;
    for (int i = 0; i < 40; ++i) { // mise en régime : les tampons scratch atteignent leur taille
        frame(k++);
    }
    const std::size_t capBefore = e.previewScratchCapacity();
    double best = 1e30;
    for (int rep = 0; rep < 5; ++rep) {
        double sum = 0.0;
        for (int i = 0; i < frames; ++i) {
            sum += frame(k++);
        }
        best = std::min(best, sum / frames);
    }
    if (capacityDelta != nullptr) {
        *capacityDelta = e.previewScratchCapacity() - capBefore;
    }
    EXPECT_EQ(e.endStroke(), ES_OK);
    return best;
}

TEST(RenderFrontCost, ConstantWithoutPrediction) {
    std::size_t delta = 0;
    const double shortStroke = meanFrameMicros(50, 150, false, nullptr);
    const double longStroke = meanFrameMicros(5000, 150, false, &delta);
    RecordProperty("us_50_points", static_cast<int>(shortStroke));
    RecordProperty("us_5000_points", static_cast<int>(longStroke));
    std::printf("renderFront sans prediction : 50 points %.1f us, 5000 points %.1f us, rapport %.2f\n",
                shortStroke, longStroke, longStroke / shortStroke);
    // Seuil à 3 : l'ancienne copie complète du constructeur coûtait des centaines de µs sur 5 000 points (rapport
    // bien au-delà de 10) ; un seuil serré (1,5) échouait au hasard sur les machines partagées de la CI (41 vs 67 µs).
    EXPECT_LT(longStroke / shortStroke, 3.0);
    EXPECT_EQ(delta, 0u) << "les tampons scratch ont encore été agrandis en régime établi";
}

TEST(RenderFrontCost, ConstantWithPrediction) {
    std::size_t delta = 0;
    const double shortStroke = meanFrameMicros(50, 150, true, nullptr);
    const double longStroke = meanFrameMicros(5000, 150, true, &delta);
    std::printf("renderFront avec prediction : 50 points %.1f us, 5000 points %.1f us, rapport %.2f\n",
                shortStroke, longStroke, longStroke / shortStroke);
    // Seuil à 3 : l'ancienne copie complète du constructeur coûtait des centaines de µs sur 5 000 points (rapport
    // bien au-delà de 10) ; un seuil serré (1,5) échouait au hasard sur les machines partagées de la CI (41 vs 67 µs).
    EXPECT_LT(longStroke / shortStroke, 3.0);
    EXPECT_EQ(delta, 0u) << "les tampons scratch ont encore été agrandis en régime établi";
}

} // namespace
} // namespace esquisse
