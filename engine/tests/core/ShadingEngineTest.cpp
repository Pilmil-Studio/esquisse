#include <gtest/gtest.h>

#include <cmath>
#include <cstdint>
#include <initializer_list>
#include <vector>

#include "../doc/test_temp_dir.hpp"
#include "FakeBackend.hpp"
#include "core/Engine.hpp"
#include "esquisse_engine.h"

namespace esquisse {
namespace {

constexpr float kIdentity[9] = {1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f};

std::uint64_t hashOf(const std::vector<std::uint8_t>& data) noexcept {
    std::uint64_t h = 14695981039346656037ULL;
    for (std::uint8_t b : data) {
        h ^= b;
        h *= 1099511628211ULL;
    }
    return h;
}

es_config config() {
    es_config cfg{};
    cfg.budget_bytes = 32u * 1024u * 1024u;
    cfg.canvas_w = 256;
    cfg.canvas_h = 256;
    cfg.dp_per_px = 1.5f;
    return cfg;
}

es_raw_sample raw(float x, float y, double tMs) {
    es_raw_sample s{};
    s.sx = x;
    s.sy = y;
    s.t_ms = tMs;
    s.pressure = 0.8f;
    s.touch_major = -1.0f;
    s.tilt = 0.0f;        // doigt : aucune inclinaison réelle
    s.orientation = 0.0f;
    return s;
}

// Trait courbe au doigt, livré en plusieurs lots (comme les images d'affichage).
void drawFingerStroke(es_engine* e, int brush) {
    const es_raw_sample first = raw(30.0f, 150.0f, 0.0);
    ASSERT_EQ(es_stroke_begin(e, brush, 9.0f, 0xFF202020u, 1.0f, 77u, kIdentity, &first), ES_OK);
    for (int batch = 0; batch < 6; ++batch) {
        std::vector<es_raw_sample> pts;
        for (int k = 1; k <= 8; ++k) {
            const int i = batch * 8 + k;
            const float u = static_cast<float>(i) / 48.0f;
            pts.push_back(raw(30.0f + 190.0f * u, 150.0f - 70.0f * std::sin(u * 3.14159265f), 10.0 * i));
        }
        ASSERT_EQ(es_stroke_add(e, pts.data(), static_cast<int>(pts.size())), ES_OK);
    }
    ASSERT_EQ(es_stroke_end(e), ES_OK);
}

std::vector<std::uint8_t> drawAndRead(const test::TempDir& dir, bool shading) {
    test::FakeBackend backend(0);
    const es_config cfg = config();
    es_engine* e = es_engine_create(&cfg, &backend);
    EXPECT_NE(e, nullptr);
    EXPECT_EQ(es_gl_init(e), ES_OK);
    EXPECT_EQ(es_doc_open(e, dir.path().c_str()), ES_OK);
    EXPECT_EQ(es_set_shading(e, shading ? 1 : 0, 1.05f), ES_OK);
    drawFingerStroke(e, ES_BRUSH_PENCIL);
    const auto tile = backend.readActiveTile(0, 0);
    es_engine_destroy(e); // arrêt brutal : la réouverture rejoue le journal
    return tile;
}

} // namespace

TEST(ShadingEngineTest, ShadingChangesTheStrokeAndRejectsBadAngles) {
    test::TempDir dirOn;
    test::TempDir dirOff;
    const auto on = drawAndRead(dirOn, true);
    const auto off = drawAndRead(dirOff, false);
    EXPECT_NE(hashOf(on), hashOf(off));

    test::FakeBackend backend(0);
    const es_config cfg = config();
    es_engine* e = es_engine_create(&cfg, &backend);
    ASSERT_NE(e, nullptr);
    EXPECT_EQ(es_set_shading(e, 1, 0.0f), ES_ERR_ARGUMENT);
    EXPECT_EQ(es_set_shading(e, 1, 3.0f), ES_ERR_ARGUMENT);
    EXPECT_EQ(es_set_shading(nullptr, 1, 1.0f), ES_ERR_ARGUMENT);
    es_engine_destroy(e);
}

TEST(ShadingEngineTest, ReplayInShadingModeMatchesLiveRenderPixelForPixel) {
    for (int brush : std::initializer_list<int>{ES_BRUSH_PENCIL, ES_BRUSH_SOFT}) {
        test::TempDir dir;
        std::vector<std::uint8_t> liveTile;
        {
            test::FakeBackend backend(0);
            const es_config cfg = config();
            es_engine* e = es_engine_create(&cfg, &backend);
            ASSERT_NE(e, nullptr);
            ASSERT_EQ(es_gl_init(e), ES_OK);
            ASSERT_EQ(es_doc_open(e, dir.path().c_str()), ES_OK);
            ASSERT_EQ(es_set_shading(e, 1, 1.05f), ES_OK);
            drawFingerStroke(e, brush);
            liveTile = backend.readActiveTile(0, 0);
            es_engine_destroy(e);
        }
        // Le trait existe bien (sinon la comparaison ne prouve rien).
        std::uint64_t ink = 0;
        for (std::size_t i = 3; i < liveTile.size(); i += 4) {
            ink += liveTile[i];
        }
        EXPECT_GT(ink, 0u) << "brush=" << brush;

        // Réouverture SANS le mode ombrage : le rejeu ne doit dépendre que du journal.
        test::FakeBackend backendReplay(0);
        const es_config cfg = config();
        es_engine* e2 = es_engine_create(&cfg, &backendReplay);
        ASSERT_NE(e2, nullptr);
        ASSERT_EQ(es_gl_init(e2), ES_OK);
        ASSERT_EQ(es_doc_open(e2, dir.path().c_str()), ES_OK);
        EXPECT_EQ(hashOf(backendReplay.readActiveTile(0, 0)), hashOf(liveTile)) << "brush=" << brush;
        ASSERT_EQ(es_doc_close(e2), ES_OK);
        es_engine_destroy(e2);
    }
}

} // namespace esquisse
