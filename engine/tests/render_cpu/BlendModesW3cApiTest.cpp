// Évolution 19, étape 1 : contrat C des modes de fusion (valeurs acceptées sur un calque).
#include <gtest/gtest.h>

#include "../core/FakeBackend.hpp"
#include "../doc/test_temp_dir.hpp"
#include "esquisse_engine.h"

namespace esquisse {

// Contrat C : 0 à 16 acceptés sur un calque ; Transmettre (32) et les valeurs hors bornes refusés.
TEST(BlendModesW3cApiTest, LayerSetPropsAcceptsZeroToSixteenAndRejectsPassThrough) {
    test::TempDir dir;
    test::FakeBackend backend(0);
    es_config cfg{};
    cfg.budget_bytes = 32u * 1024u * 1024u;
    cfg.canvas_w = 256;
    cfg.canvas_h = 256;
    cfg.dp_per_px = 1.5f;
    es_engine* e = es_engine_create(&cfg, &backend);
    ASSERT_NE(e, nullptr);
    ASSERT_EQ(es_gl_init(e), ES_OK);
    ASSERT_EQ(es_doc_open(e, dir.path().c_str()), ES_OK);

    for (int mode = ES_BLEND_NORMAL; mode <= ES_BLEND_LUMINOSITY; ++mode) {
        EXPECT_EQ(es_layer_set_props(e, 1, 1.0f, mode, 1, 0, 0), ES_OK) << "mode " << mode;
        es_layer_info info{};
        ASSERT_EQ(es_layer_get(e, 0, &info), ES_OK);
        EXPECT_EQ(info.blend_mode, mode);
    }
    for (const int bad : {static_cast<int>(ES_BLEND_PASS_THROUGH), ES_BLEND_LUMINOSITY + 1, -1, 31, 33}) {
        EXPECT_EQ(es_layer_set_props(e, 1, 1.0f, bad, 1, 0, 0), ES_ERR_ARGUMENT) << "mode " << bad;
    }

    ASSERT_EQ(es_doc_close(e), ES_OK);
    es_engine_destroy(e);
}

} // namespace esquisse
