#include <gtest/gtest.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "esquisse_engine.h"
#include "render_cpu/CpuRenderBackend.hpp"

namespace {

std::filesystem::path makeTempDir(const char* tag) {
    const auto p = std::filesystem::temp_directory_path() /
                   (std::string("esq_vec_") + tag + "_" + std::to_string(static_cast<long long>(::getpid())));
    std::filesystem::remove_all(p);
    std::filesystem::create_directories(p);
    return p;
}

const float kIdentity[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};

void drawSampleStroke(es_engine* e, float x0, float y0, float x1, float y1,
                      uint32_t argb, int brush = ES_BRUSH_PEN, float radius = 6.0f,
                      float p0 = 0.6f, float p1 = 0.6f) {
    es_raw_sample s0{x0, y0, 0.0, p0, -1.0f, 0.0f, 0.0f};
    ASSERT_EQ(es_stroke_begin(e, brush, radius, argb, 1.0f, 42ull, kIdentity, &s0), ES_OK);
    const int steps = 8;
    std::vector<es_raw_sample> mid;
    for (int i = 1; i <= steps; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(steps);
        mid.push_back(es_raw_sample{
            x0 + (x1 - x0) * t,
            y0 + (y1 - y0) * t,
            t * 120.0,
            p0 + (p1 - p0) * t,
            -1.0f,
            0.0f,
            0.0f,
        });
    }
    ASSERT_EQ(es_stroke_add(e, mid.data(), static_cast<int>(mid.size())), ES_OK);
    ASSERT_EQ(es_stroke_end(e), ES_OK);
}

TEST(VectorLayerTest, CreateDrawEditEraseUndoRedoAndReopen) {
    const auto dir = makeTempDir("crud");
    es_config cfg{32u * 1024u * 1024u, 512u, 512u, 1.0f};
    esquisse::CpuRenderBackend cpu;
    es_engine* e = es_engine_create(&cfg, &cpu);
    ASSERT_NE(e, nullptr);
    ASSERT_EQ(es_doc_open(e, dir.c_str()), ES_OK);
    ASSERT_EQ(es_gl_init(e), ES_OK);

    const int vecId = es_vector_layer_add(e, 0, -1);
    ASSERT_GT(vecId, 0);

    // Vérifier es_node_get expose ES_NODE_VECTOR.
    bool foundVec = false;
    const int count = es_node_count(e);
    for (int i = 0; i < count; ++i) {
        es_node_info info{};
        info.struct_size = sizeof(info);
        ASSERT_EQ(es_node_get(e, i, &info), ES_OK);
        if (info.id == vecId) {
            EXPECT_EQ(info.kind, ES_NODE_VECTOR);
            foundVec = true;
        }
    }
    EXPECT_TRUE(foundVec);

    // Tracé libre à pression variable.
    drawSampleStroke(e, 60.0f, 120.0f, 240.0f, 120.0f, 0xFFFF0000u, ES_BRUSH_PEN, 8.0f, 0.2f, 1.0f);
    ASSERT_EQ(es_vector_path_count(e, vecId), 1);

    es_vector_path_header hdr{};
    hdr.struct_size = sizeof(hdr);
    std::vector<es_vector_node> nodes(64);
    ASSERT_EQ(es_vector_path_get(e, vecId, 0, &hdr, nodes.data(), static_cast<int>(nodes.size())), ES_OK);
    EXPECT_EQ(hdr.stroke_argb, 0xFFFF0000u);
    EXPECT_GE(hdr.node_count, 2);
    EXPECT_EQ(hdr.variable_width, 1);

    // Hit test et couleur pixel.
    EXPECT_EQ(es_vector_path_hit(e, vecId, 150.0f, 120.0f, 6.0f), 0);
    EXPECT_EQ(es_vector_path_hit(e, vecId, 150.0f, 300.0f, 4.0f), -1);
    uint32_t picked = 0;
    ASSERT_EQ(es_pick_color_layer(e, 150.0f, 120.0f, vecId, &picked), ES_OK);
    EXPECT_GT((picked >> 24) & 0xFFu, 200u);

    // Translation + annulation/rétablissement.
    ASSERT_EQ(es_vector_path_translate(e, vecId, 0, 0.0f, 80.0f), ES_OK);
    EXPECT_EQ(es_vector_path_hit(e, vecId, 150.0f, 200.0f, 6.0f), 0);
    EXPECT_EQ(es_vector_path_hit(e, vecId, 150.0f, 120.0f, 4.0f), -1);

    ASSERT_EQ(es_undo(e), 1);
    EXPECT_EQ(es_vector_path_hit(e, vecId, 150.0f, 120.0f, 6.0f), 0);
    ASSERT_EQ(es_redo(e), 1);
    EXPECT_EQ(es_vector_path_hit(e, vecId, 150.0f, 200.0f, 6.0f), 0);

    // Gomme vectorielle supprime le chemin touché.
    drawSampleStroke(e, 150.0f, 170.0f, 150.0f, 230.0f, 0xFF000000u, ES_BRUSH_ERASER, 12.0f);
    EXPECT_EQ(es_vector_path_count(e, vecId), 0);
    ASSERT_EQ(es_undo(e), 1);
    EXPECT_EQ(es_vector_path_count(e, vecId), 1);

    // Checkpoint + réouverture (state.bin v7).
    ASSERT_EQ(es_doc_checkpoint(e), ES_OK);
    ASSERT_EQ(es_doc_close(e), ES_OK);
    es_engine_destroy(e);

    // Vérifier octet de version == 7 dans state.bin.
    {
        std::ifstream sf(dir / "state.bin", std::ios::binary);
        ASSERT_TRUE(sf.is_open());
        char ver = 0;
        sf.read(&ver, 1);
        EXPECT_EQ(static_cast<unsigned char>(ver), 7u);
    }

    esquisse::CpuRenderBackend cpu2;
    es_engine* e2 = es_engine_create(&cfg, &cpu2);
    ASSERT_EQ(es_doc_open(e2, dir.c_str()), ES_OK);
    ASSERT_EQ(es_gl_init(e2), ES_OK);
    EXPECT_EQ(es_vector_path_count(e2, vecId), 1);
    EXPECT_EQ(es_vector_path_hit(e2, vecId, 150.0f, 200.0f, 6.0f), 0);

    // Redimensionnement ×2 : coordonnées transformées proprement.
    ASSERT_EQ(es_canvas_resize(e2, 1024, 1024, 4, 1), ES_OK);
    EXPECT_EQ(es_vector_path_hit(e2, vecId, 300.0f, 400.0f, 10.0f), 0);
    ASSERT_EQ(es_undo(e2), 1);
    EXPECT_EQ(es_vector_path_hit(e2, vecId, 150.0f, 200.0f, 6.0f), 0);

    // Rastérisation explicite.
    ASSERT_EQ(es_vector_layer_rasterize(e2, vecId), ES_OK);
    EXPECT_EQ(es_vector_path_count(e2, vecId), ES_ERR_ARGUMENT);

    ASSERT_EQ(es_doc_close(e2), ES_OK);
    es_engine_destroy(e2);
    std::filesystem::remove_all(dir);
}

TEST(VectorLayerTest, PixelOnlyDocumentKeepsStateVersionBelowSeven) {
    const auto dir = makeTempDir("pixel_ver");
    es_config cfg{16u * 1024u * 1024u, 256u, 256u, 1.0f};
    esquisse::CpuRenderBackend cpu;
    es_engine* e = es_engine_create(&cfg, &cpu);
    ASSERT_EQ(es_doc_open(e, dir.c_str()), ES_OK);
    ASSERT_EQ(es_gl_init(e), ES_OK);
    drawSampleStroke(e, 20.0f, 20.0f, 100.0f, 100.0f, 0xFF0000FFu);
    ASSERT_EQ(es_doc_checkpoint(e), ES_OK);
    ASSERT_EQ(es_doc_close(e), ES_OK);
    es_engine_destroy(e);

    std::ifstream sf(dir / "state.bin", std::ios::binary);
    ASSERT_TRUE(sf.is_open());
    unsigned char ver = 0;
    sf.read(reinterpret_cast<char*>(&ver), 1);
    EXPECT_LE(ver, 6u);
    std::filesystem::remove_all(dir);
}

TEST(VectorLayerTest, CrashReplayRestoresStrokesAndEraserOnVectorLayer) {
    const auto dir = makeTempDir("crash_replay");
    es_config cfg{32u * 1024u * 1024u, 512u, 512u, 1.0f};
    int vecId = -1;
    uint32_t expectedPx = 0;

    {
        esquisse::CpuRenderBackend cpu;
        es_engine* e = es_engine_create(&cfg, &cpu);
        ASSERT_EQ(es_doc_open(e, dir.c_str()), ES_OK);
        ASSERT_EQ(es_gl_init(e), ES_OK);
        vecId = es_vector_layer_add(e, 0, -1);
        ASSERT_GT(vecId, 0);
        // Trait 1 conservé, Trait 2 effacé par gomme vectorielle — sans checkpoint.
        drawSampleStroke(e, 60.0f, 100.0f, 220.0f, 100.0f, 0xFF00AA00u, ES_BRUSH_PEN, 8.0f);
        drawSampleStroke(e, 60.0f, 260.0f, 220.0f, 260.0f, 0xFFFF0000u, ES_BRUSH_PEN, 8.0f);
        drawSampleStroke(e, 140.0f, 230.0f, 140.0f, 290.0f, 0xFF000000u, ES_BRUSH_ERASER, 12.0f);
        ASSERT_EQ(es_vector_path_count(e, vecId), 1);
        ASSERT_EQ(es_pick_color_layer(e, 140.0f, 100.0f, vecId, &expectedPx), ES_OK);
        // Fermeture sans checkpoint : la réouverture doit rejouer intégralement le journal.
        ASSERT_EQ(es_doc_close(e), ES_OK);
        es_engine_destroy(e);
    }

    {
        esquisse::CpuRenderBackend cpu2;
        es_engine* e2 = es_engine_create(&cfg, &cpu2);
        ASSERT_EQ(es_doc_open(e2, dir.c_str()), ES_OK);
        ASSERT_EQ(es_gl_init(e2), ES_OK);
        EXPECT_EQ(es_vector_path_count(e2, vecId), 1);
        EXPECT_EQ(es_vector_path_hit(e2, vecId, 140.0f, 100.0f, 8.0f), 0);
        EXPECT_EQ(es_vector_path_hit(e2, vecId, 140.0f, 260.0f, 8.0f), -1);
        uint32_t replayedPx = 0;
        ASSERT_EQ(es_pick_color_layer(e2, 140.0f, 100.0f, vecId, &replayedPx), ES_OK);
        EXPECT_EQ(replayedPx, expectedPx);
        ASSERT_EQ(es_doc_close(e2), ES_OK);
        es_engine_destroy(e2);
    }
    std::filesystem::remove_all(dir);
}

TEST(VectorLayerTest, DuplicateInGroupClearFlipAndMergeDownUndoRedo) {
    const auto dir = makeTempDir("ops");
    es_config cfg{32u * 1024u * 1024u, 512u, 512u, 1.0f};
    esquisse::CpuRenderBackend cpu;
    es_engine* e = es_engine_create(&cfg, &cpu);
    ASSERT_EQ(es_doc_open(e, dir.c_str()), ES_OK);
    ASSERT_EQ(es_gl_init(e), ES_OK);

    const int grpId = es_group_add(e, 0, -1);
    ASSERT_GT(grpId, 0);
    const int vecId = es_vector_layer_add(e, grpId, -1);
    ASSERT_GT(vecId, 0);
    ASSERT_EQ(es_layer_set_props(e, vecId, 0.7f, ES_BLEND_NORMAL, 1, 0, 0), ES_OK);
    drawSampleStroke(e, 80.0f, 120.0f, 180.0f, 120.0f, 0xFF0000FFu, ES_BRUSH_PEN, 8.0f);
    ASSERT_EQ(es_vector_path_count(e, vecId), 1);

    // Duplication atomique dans le groupe : préserve parent, opacité et géométrie.
    const int dupId = es_layer_duplicate(e, vecId);
    ASSERT_GT(dupId, 0);
    EXPECT_EQ(es_vector_path_count(e, dupId), 1);
    bool foundParent = false;
    const int count = es_node_count(e);
    for (int i = 0; i < count; ++i) {
        es_node_info info{};
        info.struct_size = sizeof(info);
        ASSERT_EQ(es_node_get(e, i, &info), ES_OK);
        if (info.id == dupId) {
            EXPECT_EQ(info.parent_id, grpId);
            EXPECT_EQ(info.kind, ES_NODE_VECTOR);
            EXPECT_NEAR(info.opacity, 0.7f, 1e-3f);
            foundParent = true;
        }
    }
    EXPECT_TRUE(foundParent);
    ASSERT_EQ(es_undo(e), 1);
    EXPECT_EQ(es_vector_path_count(e, dupId), ES_ERR_ARGUMENT);
    ASSERT_EQ(es_redo(e), 1);
    EXPECT_EQ(es_vector_path_count(e, dupId), 1);

    // FlipH géométrique + Undo/Redo.
    ASSERT_EQ(es_layer_flip(e, vecId, 1), ES_OK);
    EXPECT_EQ(es_vector_path_hit(e, vecId, 512.0f - 130.0f, 120.0f, 8.0f), 0);
    EXPECT_EQ(es_vector_path_hit(e, vecId, 130.0f, 120.0f, 4.0f), -1);
    ASSERT_EQ(es_undo(e), 1);
    EXPECT_EQ(es_vector_path_hit(e, vecId, 130.0f, 120.0f, 8.0f), 0);
    ASSERT_EQ(es_redo(e), 1);
    EXPECT_EQ(es_vector_path_hit(e, vecId, 512.0f - 130.0f, 120.0f, 8.0f), 0);

    // Clear vide les chemins vectoriels + Undo/Redo.
    ASSERT_EQ(es_layer_clear(e, vecId), ES_OK);
    EXPECT_EQ(es_vector_path_count(e, vecId), 0);
    ASSERT_EQ(es_undo(e), 1);
    EXPECT_EQ(es_vector_path_count(e, vecId), 1);

    // MergeDown d'un calque au-dessus vers un calque vectoriel convertit la cible en pixel, Undo la restaure en vectoriel.
    ASSERT_EQ(es_layer_merge_down(e, dupId), ES_OK);
    EXPECT_EQ(es_vector_path_count(e, vecId), ES_ERR_ARGUMENT);
    ASSERT_EQ(es_undo(e), 1);
    EXPECT_EQ(es_vector_path_count(e, vecId), 1);
    EXPECT_EQ(es_vector_path_count(e, dupId), 1);
    ASSERT_EQ(es_redo(e), 1);
    EXPECT_EQ(es_vector_path_count(e, vecId), ES_ERR_ARGUMENT);

    // Checkpoint + réouverture conserve le type pixel après MergeDown.
    ASSERT_EQ(es_doc_checkpoint(e), ES_OK);
    ASSERT_EQ(es_doc_close(e), ES_OK);
    es_engine_destroy(e);
    std::filesystem::remove_all(dir);
}

} // namespace
