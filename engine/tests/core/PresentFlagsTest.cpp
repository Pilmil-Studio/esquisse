// Le paramètre d'affichage de es_set_present_options est un champ de bits (noir et blanc, négatif).
#include <gtest/gtest.h>

#include "esquisse_engine.h"

#include "FakeBackend.hpp"

namespace esquisse {
namespace {

TEST(PresentFlagsTest, GrayscaleAndNegativeAreIndependentBits) {
    test::FakeBackend backend(0);
    es_config cfg{};
    cfg.budget_bytes = 16u * 1024u * 1024u;
    cfg.canvas_w = 256;
    cfg.canvas_h = 256;
    cfg.dp_per_px = 1.0f;
    es_engine* e = es_engine_create(&cfg, &backend);
    ASSERT_NE(e, nullptr);
    ASSERT_EQ(es_gl_init(e), ES_OK);
    for (int flags = 0; flags < 4; ++flags) {
        ASSERT_EQ(es_set_present_options(e, 0xFFF7F4EEu, 0.0f, flags, ES_GRID_NONE, 64.0f, 0u), ES_OK);
        EXPECT_EQ(backend.presentOptions().grayscale, (flags & ES_PRESENT_GRAYSCALE) != 0) << flags;
        EXPECT_EQ(backend.presentOptions().negative, (flags & ES_PRESENT_NEGATIVE) != 0) << flags;
    }
    es_engine_destroy(e);
}

}  // namespace
}  // namespace esquisse
