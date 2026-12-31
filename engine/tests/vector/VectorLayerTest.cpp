#include <gtest/gtest.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "core/RecordCodec.hpp"
#include "doc/journal.hpp"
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

    // Gomme vectorielle : coupe le chemin touché en deux, sans le supprimer.
    drawSampleStroke(e, 150.0f, 170.0f, 150.0f, 230.0f, 0xFF000000u, ES_BRUSH_ERASER, 12.0f);
    EXPECT_EQ(es_vector_path_count(e, vecId), 2);
    EXPECT_EQ(es_vector_path_hit(e, vecId, 150.0f, 200.0f, 2.0f), -1);
    EXPECT_GE(es_vector_path_hit(e, vecId, 80.0f, 200.0f, 6.0f), 0);
    ASSERT_EQ(es_undo(e), 1);
    EXPECT_EQ(es_vector_path_count(e, vecId), 1);

    // Checkpoint + réouverture (state.bin v8 avec provenance active, contenu vectoriel v7 conservé).
    ASSERT_EQ(es_doc_checkpoint(e), ES_OK);
    ASSERT_EQ(es_doc_close(e), ES_OK);
    es_engine_destroy(e);

    // Vérifier octet de version == 8 dans state.bin (ou 7 sans chaîne de provenance).
    {
        std::ifstream sf(dir / "state.bin", std::ios::binary);
        ASSERT_TRUE(sf.is_open());
        char ver = 0;
        sf.read(&ver, 1);
        EXPECT_EQ(static_cast<unsigned char>(ver), 8u);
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

TEST(VectorLayerTest, PixelOnlyDocumentNeverWritesVectorStateVersion) {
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
    EXPECT_NE(ver, 7u);   // 8 avec une chaîne de provenance (tout nouveau document), 6 au plus sans
    EXPECT_EQ(ver, 8u);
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
        // Trait 1 conservé, trait 2 coupé en deux par la gomme vectorielle — sans checkpoint.
        drawSampleStroke(e, 60.0f, 100.0f, 220.0f, 100.0f, 0xFF00AA00u, ES_BRUSH_PEN, 8.0f);
        drawSampleStroke(e, 60.0f, 260.0f, 220.0f, 260.0f, 0xFFFF0000u, ES_BRUSH_PEN, 8.0f);
        drawSampleStroke(e, 140.0f, 230.0f, 140.0f, 290.0f, 0xFF000000u, ES_BRUSH_ERASER, 12.0f);
        ASSERT_EQ(es_vector_path_count(e, vecId), 3);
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
        EXPECT_EQ(es_vector_path_count(e2, vecId), 3);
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

struct VecFixture {
    std::filesystem::path dir;
    es_config cfg{32u * 1024u * 1024u, 256u, 256u, 1.0f};
    esquisse::CpuRenderBackend cpu;
    es_engine* e = nullptr;

    explicit VecFixture(const char* tag) : dir(makeTempDir(tag)) { open(); }
    ~VecFixture() {
        close();
        std::filesystem::remove_all(dir);
    }
    void open() {
        e = es_engine_create(&cfg, &cpu);
        EXPECT_EQ(es_doc_open(e, dir.c_str()), ES_OK);
        EXPECT_EQ(es_gl_init(e), ES_OK);
    }
    void close() {
        es_doc_close(e);
        es_engine_destroy(e);
        e = nullptr;
    }
    std::uint32_t pick(int layer, float x, float y) {
        std::uint32_t argb = 0;
        EXPECT_EQ(es_pick_color_layer(e, x, y, layer, &argb), ES_OK);
        return argb >> 24;
    }
};

es_vector_path_header redHeader() {
    es_vector_path_header h{};
    h.struct_size = sizeof(h);
    h.stroke_argb = 0xFFFF0000u;
    h.stroke_width = 8.0f;
    h.opacity = 1.0f;
    return h;
}

int addLine(es_engine* e, int layer, float x0, float y0, float x1, float y1) {
    const es_vector_path_header h = redHeader();
    const es_vector_node n[2] = {{x0, y0, x0, y0, x0, y0, 8}, {x1, y1, x1, y1, x1, y1, 8}};
    return es_vector_path_add(e, layer, &h, n, 2);
}

TEST(VectorLayerTest, CanvasResizeHistoryStaysConsistentAfterReopen) {
    VecFixture f("resize_reopen");
    const int vec = es_vector_layer_add(f.e, 0, -1);
    ASSERT_EQ(addLine(f.e, vec, 20, 60, 100, 60), ES_OK);
    ASSERT_EQ(es_canvas_resize(f.e, 512, 512, 4, 1), ES_OK);
    f.close();
    f.open();
    (void)es_undo(f.e);
    // Annulée ou non, l'étape laisse la géométrie et les tuiles d'accord.
    int w = 0, h = 0;
    ASSERT_EQ(es_canvas_size(f.e, &w, &h), ES_OK);
    const float k = w == 512 ? 2.0f : 1.0f;
    EXPECT_EQ(es_vector_path_hit(f.e, vec, 60 * k, 60 * k, 3.0f), 0);
    EXPECT_GT(f.pick(vec, 60 * k, 60 * k), 0u);
}

TEST(VectorLayerTest, GroupMergeDownOntoVectorLayerKeepsContent) {
    VecFixture f("group_merge");
    const int vec = es_vector_layer_add(f.e, 0, -1);
    ASSERT_EQ(addLine(f.e, vec, 20, 60, 200, 60), ES_OK);
    const int group = es_group_add(f.e, 0, -1);
    ASSERT_GT(group, 0);
    const int child = es_vector_layer_add(f.e, group, -1);
    ASSERT_EQ(addLine(f.e, child, 20, 160, 200, 160), ES_OK);
    ASSERT_EQ(es_layer_merge_down(f.e, group), ES_OK);
    // La cible devient un calque pixel : un chemin vectoriel ne peut plus effacer le contenu fusionné.
    EXPECT_EQ(es_vector_path_count(f.e, vec), ES_ERR_ARGUMENT);
    EXPECT_GT(f.pick(vec, 100, 160), 0u);
    ASSERT_EQ(es_undo(f.e), 1);
    EXPECT_EQ(es_vector_path_count(f.e, vec), 1);
    EXPECT_EQ(f.pick(vec, 100, 160), 0u);
    ASSERT_EQ(es_redo(f.e), 1);
    EXPECT_EQ(es_vector_path_count(f.e, vec), ES_ERR_ARGUMENT);
    EXPECT_GT(f.pick(vec, 100, 160), 0u);
}

TEST(VectorLayerTest, OutOfRangeCoordinatesAreRefusedAndDocumentReopens) {
    VecFixture f("range");
    const int vec = es_vector_layer_add(f.e, 0, -1);
    ASSERT_EQ(addLine(f.e, vec, 20, 60, 200, 60), ES_OK);
    EXPECT_EQ(addLine(f.e, vec, 0, 0, 3e38f, 0), ES_ERR_ARGUMENT);
    EXPECT_EQ(es_vector_path_translate(f.e, vec, 0, 3e38f, 0), ES_ERR_ARGUMENT);
    EXPECT_EQ(es_vector_path_translate(f.e, vec, 0, 3e38f, 0), ES_ERR_ARGUMENT);
    f.close();
    f.open();
    EXPECT_EQ(es_vector_path_count(f.e, vec), 1);
}

TEST(VectorLayerTest, UndoHistoryOfLargeVectorLayerIsBounded) {
    VecFixture f("undo_budget");
    std::string svg = "<svg viewBox=\"0 0 256 256\">";
    std::string d = "M0 0";
    for (int i = 0; i < 4000; ++i) d += "h0.01";
    for (int i = 0; i < 50; ++i) svg += "<path stroke=\"red\" fill=\"none\" d=\"" + d + "\"/>";
    svg += "</svg>";
    const auto src = f.dir / "big.svg";
    {
        std::ofstream out(src, std::ios::binary);
        out << svg;
    }
    const int vec = es_import_svg_layer(f.e, src.c_str());
    ASSERT_GT(vec, 0);
    // 200 000 nœuds de 28 octets : cinq copies remplissent déjà les 32 Mio réservés à l'historique vectoriel.
    for (int i = 0; i < 12; ++i) {
        ASSERT_EQ(es_vector_path_translate(f.e, vec, 0, 1.0f, 0.0f), ES_OK);
    }
    int undone = 0;
    while (es_undo(f.e) == 1) ++undone;
    EXPECT_GE(undone, 1);
    EXPECT_LE(undone, 6);
}

TEST(VectorLayerTest, SelectiveUndoIsRefusedOnVectorLayer) {
    VecFixture f("selective");
    const int vec = es_vector_layer_add(f.e, 0, -1);
    drawSampleStroke(f.e, 20.0f, 60.0f, 200.0f, 60.0f, 0xFFFF0000u);
    drawSampleStroke(f.e, 20.0f, 160.0f, 200.0f, 160.0f, 0xFF00FF00u);
    const int steps = es_history_count(f.e);
    ASSERT_GE(steps, 3);
    EXPECT_EQ(es_history_can_selective_undo(f.e, steps - 1), 0);
    EXPECT_NE(es_history_selective_undo(f.e, steps - 1), ES_OK);
    EXPECT_EQ(es_vector_path_count(f.e, vec), 2);
}

TEST(VectorLayerTest, JournalReplayWithoutCheckpointRestoresVectorOps) {
    VecFixture f("journal_only");
    const int vec = es_vector_layer_add(f.e, 0, -1);
    ASSERT_EQ(addLine(f.e, vec, 20, 60, 200, 60), ES_OK);
    drawSampleStroke(f.e, 20.0f, 160.0f, 200.0f, 160.0f, 0xFF00FF00u);
    ASSERT_EQ(es_vector_path_translate(f.e, vec, 0, 0.0f, 20.0f), ES_OK);
    ASSERT_EQ(es_undo(f.e), 1);
    ASSERT_EQ(es_redo(f.e), 1);
    // Copie prise document ouvert : comme après une appli tuée, seul le journal porte les opérations.
    const auto crash = makeTempDir("journal_only_copy");
    std::filesystem::copy(f.dir, crash, std::filesystem::copy_options::recursive |
                                            std::filesystem::copy_options::overwrite_existing);
    esquisse::CpuRenderBackend cpu;
    es_engine* e = es_engine_create(&f.cfg, &cpu);
    ASSERT_EQ(es_doc_open(e, crash.c_str()), ES_OK);
    ASSERT_EQ(es_gl_init(e), ES_OK);
    EXPECT_EQ(es_vector_path_count(e, vec), 2);
    EXPECT_EQ(es_vector_path_hit(e, vec, 100.0f, 80.0f, 3.0f), 0);
    ASSERT_EQ(es_doc_close(e), ES_OK);
    es_engine_destroy(e);
    std::filesystem::remove_all(crash);
}

// Calque vectoriel actif portant un chemin : une opération refusée ne change ni pixels, ni historique, ni journal.
struct RefusalFixture : VecFixture {
    int vec = 0;

    explicit RefusalFixture(const char* tag) : VecFixture(tag) {
        vec = es_vector_layer_add(e, 0, -1);
        EXPECT_GT(vec, 0);
        EXPECT_EQ(es_layer_set_active(e, vec), ES_OK);
        EXPECT_EQ(addLine(e, vec, 20, 60, 200, 60), ES_OK);
    }
    template <typename Op>
    void expectRefused(Op op) {
        const auto journal = std::filesystem::file_size(dir / "journal.bin");
        const int layers = es_node_count(e);
        EXPECT_EQ(op(), ES_ERR_UNSUPPORTED);
        EXPECT_EQ(std::filesystem::file_size(dir / "journal.bin"), journal);
        EXPECT_EQ(es_node_count(e), layers);
        EXPECT_EQ(es_vector_path_count(e, vec), 1);
        EXPECT_GT(pick(vec, 100, 60), 0u);
        EXPECT_EQ(pick(vec, 100, 200), 0u);
        // La dernière étape reste l'ajout du chemin.
        ASSERT_EQ(es_undo(e), 1);
        EXPECT_EQ(es_vector_path_count(e, vec), 0);
        ASSERT_EQ(es_redo(e), 1);
    }
};

TEST(VectorLayerTest, RefusesFill) {
    RefusalFixture f("refuse_fill");
    f.expectRefused([&] { return es_fill(f.e, 100, 200, 0xFF00FF00u, 0.1f, 0, 0); });
}

TEST(VectorLayerTest, RefusesGradientAndPattern) {
    RefusalFixture f("refuse_gradient");
    f.expectRefused([&] { return es_fill_gradient(f.e, 0, 0, 200, 200, 0xFF00FF00u, 0xFF0000FFu, 0); });
    f.expectRefused([&] { return es_fill_pattern(f.e, 0, 1.0f, 0.0f, 0xFF00FF00u); });
}

TEST(VectorLayerTest, RefusesAdjustments) {
    RefusalFixture f("refuse_adjust");
    es_adjust adj{};
    adj.hue_deg = 90.0f;
    f.expectRefused([&] { return es_adjust_commit(f.e, &adj); });
    es_adjust_v2 v2{};
    v2.struct_size = sizeof(v2);
    v2.lightness = 40.0f;
    f.expectRefused([&] { return es_adjust_preview(f.e, &v2); });
}

TEST(VectorLayerTest, RefusesTransformAndLiquify) {
    RefusalFixture f("refuse_transform");
    f.expectRefused([&] { return es_transform_begin(f.e); });
    f.expectRefused([&] { return es_liquify_begin_session(f.e); });
    const float xy[4] = {60, 60, 120, 90};
    f.expectRefused([&] { return es_liquify_stroke(f.e, 0, 40.0f, 0.8f, xy, 2); });
}

TEST(VectorLayerTest, RefusesSelectionEraseAndCutButAllowsCopy) {
    RefusalFixture f("refuse_selection");
    ASSERT_EQ(es_selection_all(f.e), ES_OK);
    f.expectRefused([&] { return es_selection_erase(f.e); });
    f.expectRefused([&] { return es_selection_to_new_layer(f.e, 1); });
    EXPECT_GT(es_selection_to_new_layer(f.e, 0), 0);
}

TEST(VectorLayerTest, RefusesSmudgeAndCloneStrokes) {
    RefusalFixture f("refuse_brush");
    ASSERT_EQ(es_clone_set_source(f.e, 100.0f, 60.0f, -1, 1), ES_OK);
    for (const int brush : {static_cast<int>(ES_BRUSH_SMUDGE), static_cast<int>(ES_BRUSH_CLONE)}) {
        const es_raw_sample s{100, 200, 0.0, 0.5f, -1.0f, 0.0f, 0.0f};
        f.expectRefused([&] { return es_stroke_begin(f.e, brush, 8.0f, 0xFF000000u, 1.0f, 1ull, kIdentity, &s); });
    }
}

TEST(VectorLayerTest, MaskStaysPaintableButCannotBeApplied) {
    RefusalFixture f("refuse_mask");
    ASSERT_EQ(es_layer_mask_add(f.e, f.vec, ES_MASK_REVEAL_ALL), ES_OK);
    EXPECT_EQ(es_layer_mask_remove(f.e, f.vec, 1), ES_ERR_UNSUPPORTED);
    ASSERT_EQ(es_edit_target_set(f.e, ES_TARGET_MASK), ES_OK);
    EXPECT_EQ(es_fill(f.e, 100, 200, 0xFF000000u, 0.1f, 0, 0), ES_OK);
    drawSampleStroke(f.e, 20.0f, 60.0f, 200.0f, 60.0f, 0xFF000000u, ES_BRUSH_PEN, 20.0f, 1.0f, 1.0f);
    es_mask_info info{};
    info.struct_size = sizeof(info);
    ASSERT_EQ(es_layer_mask_info(f.e, f.vec, &info), ES_OK);
    EXPECT_GT(info.tiles, 0u);
    EXPECT_EQ(es_vector_path_count(f.e, f.vec), 1);
    ASSERT_EQ(es_layer_mask_remove(f.e, f.vec, 0), ES_OK);
    EXPECT_GT(f.pick(f.vec, 100, 60), 0u);
}

TEST(VectorLayerTest, RefusalEndsOnceRasterized) {
    RefusalFixture f("refuse_end");
    ASSERT_EQ(es_vector_layer_rasterize(f.e, f.vec), ES_OK);
    EXPECT_EQ(es_fill(f.e, 100, 200, 0xFF00FF00u, 0.1f, 0, 0), ES_OK);
}

// Un journal écrit avant le refus peut porter une opération pixel sur un calque vectoriel : il doit encore s'ouvrir.
TEST(VectorLayerTest, ReplaysOldJournalWithPixelOpOnVectorLayer) {
    RefusalFixture f("old_journal");
    const auto copy = makeTempDir("old_journal_copy");
    std::filesystem::copy(f.dir, copy, std::filesystem::copy_options::recursive |
                                           std::filesystem::copy_options::overwrite_existing);
    {
        const auto path = (copy / "journal.bin").string();
        const auto read = esquisse::JournalReader::readFrom(path, 0);
        ASSERT_FALSE(read.records.empty());
        esquisse::FillPayload fp{};
        fp.layerId = static_cast<std::uint32_t>(f.vec);
        fp.cx = 100.0f;
        fp.cy = 200.0f;
        fp.argb = 0xFF00FF00u;
        esquisse::JournalWriter writer;
        ASSERT_EQ(writer.open(path), esquisse::DocStatus::Ok);
        ASSERT_EQ(writer.append(esquisse::RecordType::FILL, read.records.back().seq + 1u, esquisse::encodeFill(fp)),
                  esquisse::DocStatus::Ok);
    }
    esquisse::CpuRenderBackend cpu;
    es_engine* e = es_engine_create(&f.cfg, &cpu);
    ASSERT_EQ(es_doc_open(e, copy.c_str()), ES_OK);
    ASSERT_EQ(es_gl_init(e), ES_OK);
    EXPECT_EQ(es_vector_path_count(e, f.vec), 1);
    std::uint32_t argb = 0;
    ASSERT_EQ(es_pick_color_layer(e, 100.0f, 200.0f, f.vec, &argb), ES_OK);
    EXPECT_GT(argb >> 24, 0u);
    ASSERT_EQ(es_doc_close(e), ES_OK);
    es_engine_destroy(e);
    std::filesystem::remove_all(copy);
}

} // namespace
