// Une variante (es_history_fork) est un document à part : dessin, pile de calques et annulation ne se partagent pas.
#include <gtest/gtest.h>

#include <cstdint>
#include <vector>

#include "../doc/test_temp_dir.hpp"
#include "core/Engine.hpp"
#include "esquisse_engine.h"
#include "render_cpu/CpuRenderBackend.hpp"

namespace esquisse {
namespace {

constexpr float kView[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};

int dot(Engine& e, float x, float y, std::uint64_t seed) {
    es_raw_sample s{};
    s.sx = x;
    s.sy = y;
    s.pressure = 0.8f;
    s.touch_major = -1.0f;
    int rc = e.beginStroke(ES_BRUSH_PEN, 8.0f, 0xFF223344u, 1.0f, seed, kView, &s);
    if (rc != ES_OK) return rc;
    es_raw_sample next = s;
    next.sx = x + 40.f;
    next.t_ms = 10.0;
    rc = e.addStrokeSamples(&next, 1);
    return rc != ES_OK ? rc : e.endStroke();
}

std::vector<std::uint8_t> composed(Engine& e) {
    std::vector<std::uint8_t> rgba(256u * 256u * 4u);
    int w = 0, h = 0;
    EXPECT_EQ(e.renderThumbnail(256, rgba.data(), &w, &h), ES_OK);
    rgba.resize(static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 4u);
    return rgba;
}

es_config config() {
    es_config cfg{};
    cfg.canvas_w = 256;
    cfg.canvas_h = 256;
    cfg.budget_bytes = 48u * 1024u * 1024u;
    return cfg;
}

TEST(VariantIndependenceTest, DrawingLayersAndUndoStayInTheirOwnVersion) {
    test::TempDir originalDir;
    test::TempDir variantDir;
    CpuRenderBackend originalBackend;
    CpuRenderBackend variantBackend;
    Engine original(config(), &originalBackend);
    ASSERT_EQ(original.glInit(), ES_OK);
    ASSERT_EQ(original.openDocument(originalDir.path().c_str()), ES_OK);
    ASSERT_EQ(dot(original, 40.f, 40.f, 1u), ES_OK);
    ASSERT_EQ(original.historyFork(original.historyCount(), variantDir.path().c_str()), ES_OK);

    Engine variant(config(), &variantBackend);
    ASSERT_EQ(variant.glInit(), ES_OK);
    ASSERT_EQ(variant.openDocument(variantDir.path().c_str()), ES_OK);
    const auto fork = composed(original);
    ASSERT_EQ(composed(variant), fork);
    const int originalLayers = original.layerCount();
    const int originalSteps = original.historyCount();

    ASSERT_GT(variant.addLayer(variant.layerCount()), 0);
    ASSERT_EQ(dot(variant, 40.f, 120.f, 2u), ES_OK);
    EXPECT_EQ(composed(original), fork);
    EXPECT_EQ(original.layerCount(), originalLayers);
    EXPECT_EQ(original.historyCount(), originalSteps);

    const auto edited = composed(variant);
    ASSERT_EQ(original.undo(), 1);
    EXPECT_EQ(composed(variant), edited);
    ASSERT_EQ(variant.closeDocument(), ES_OK);
    ASSERT_EQ(original.closeDocument(), ES_OK);
}

}  // namespace
}  // namespace esquisse
