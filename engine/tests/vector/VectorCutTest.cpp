#include <gtest/gtest.h>

#include <climits>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <string>
#include <unistd.h>
#include <vector>

#include "core/RecordCodec.hpp"
#include "esquisse_engine.h"
#include "innovations/PcStudioTools.hpp"
#include "render_cpu/CpuRenderBackend.hpp"
#include "vector/VectorCut.hpp"
#include "vector/VectorRasterizer.hpp"

namespace {

using esquisse::VectorLayerData;
using esquisse::VectorNode;
using esquisse::VectorPath;

VectorNode corner(float x, float y) { return VectorNode{x, y, x, y, x, y, 4.0f}; }

VectorPath line(float x0, float y0, float x1, float y1) {
    VectorPath p;
    p.nodes = {corner(x0, y0), corner(x1, y1)};
    return p;
}

TEST(VectorCutTest, EraserSplitsStraightLineAtItsEdges) {
    std::vector<VectorPath> pieces;
    ASSERT_TRUE(esquisse::cutPathByEraser(line(0, 0, 100, 0), {{50.0f, -20.0f}, {50.0f, 20.0f}}, 5.0f, pieces));
    ASSERT_EQ(pieces.size(), 2u);
    // Rayon 5 + demi-largeur 2 : le bout restant s'arrête à 7 px de l'axe de la gomme.
    EXPECT_NEAR(pieces[0].nodes.back().x, 43.0f, 0.1f);
    EXPECT_NEAR(pieces[1].nodes.front().x, 57.0f, 0.1f);
    EXPECT_NEAR(pieces[1].nodes.back().x, 100.0f, 0.01f);
    EXPECT_FALSE(esquisse::cutPathByEraser(line(0, 0, 100, 0), {{50.0f, 40.0f}}, 5.0f, pieces));
}

TEST(VectorCutTest, EraserOpensAClosedShapeIntoOnePiece) {
    VectorPath square;
    square.nodes = {corner(0, 0), corner(100, 0), corner(100, 100), corner(0, 100)};
    square.closed = true;
    square.fill_argb = 0xFFFF0000u;
    std::vector<VectorPath> pieces;
    ASSERT_TRUE(esquisse::cutPathByEraser(square, {{100.0f, 50.0f}}, 4.0f, pieces));
    ASSERT_EQ(pieces.size(), 1u);
    EXPECT_FALSE(pieces[0].closed);
    EXPECT_EQ(pieces[0].fill_argb, 0u);
    EXPECT_NEAR(pieces[0].nodes.front().y, 56.0f, 0.1f);
    EXPECT_NEAR(pieces[0].nodes.back().y, 44.0f, 0.1f);
}

TEST(VectorCutTest, IntersectionEraserRemovesOnlyTheTouchedSpan) {
    VectorLayerData layer;
    layer.paths = {line(0, 50, 200, 50), line(50, 0, 50, 100), line(150, 0, 150, 100)};
    esquisse::VectorPathCut cut;
    ASSERT_EQ(esquisse::IntersectionErase::Cut, esquisse::eraseBetweenIntersections(layer, 100.0f, 50.0f, 3.0f, cut));
    EXPECT_EQ(cut.pathIndex, 0);
    ASSERT_EQ(cut.pieces.size(), 2u);
    EXPECT_NEAR(cut.pieces[0].nodes.back().x, 50.0f, 0.05f);
    EXPECT_NEAR(cut.pieces[1].nodes.front().x, 150.0f, 0.05f);
    // Bout dépassant : seul le morceau après la dernière intersection disparaît.
    ASSERT_EQ(esquisse::IntersectionErase::Cut, esquisse::eraseBetweenIntersections(layer, 180.0f, 50.0f, 3.0f, cut));
    ASSERT_EQ(cut.pieces.size(), 1u);
    EXPECT_NEAR(cut.pieces[0].nodes.back().x, 150.0f, 0.05f);
    EXPECT_EQ(esquisse::IntersectionErase::Miss, esquisse::eraseBetweenIntersections(layer, 100.0f, 90.0f, 3.0f, cut));
}

TEST(VectorCutTest, IntersectionEraserRemovesAnIsolatedPathAndCutsCurves) {
    VectorLayerData layer;
    layer.paths = {line(0, 0, 100, 0)};
    esquisse::VectorPathCut cut;
    ASSERT_EQ(esquisse::IntersectionErase::Cut, esquisse::eraseBetweenIntersections(layer, 40.0f, 0.0f, 3.0f, cut));
    EXPECT_TRUE(cut.pieces.empty());

    VectorPath arc;
    arc.nodes = {VectorNode{0, 0, 0, 0, 0, 100, 4}, VectorNode{100, 0, 100, 100, 100, 0, 4}};
    layer.paths = {arc, line(50, 0, 50, 200)};
    ASSERT_EQ(esquisse::IntersectionErase::Cut, esquisse::eraseBetweenIntersections(layer, 90.0f, 45.0f, 8.0f, cut));
    ASSERT_EQ(cut.pieces.size(), 1u);
    // La moitié conservée reste une courbe de Bézier et finit à l'intersection (t = 0,5).
    EXPECT_NEAR(cut.pieces[0].nodes.back().x, 50.0f, 0.1f);
    EXPECT_NEAR(cut.pieces[0].nodes.back().y, 75.0f, 0.1f);
    EXPECT_NEAR(cut.pieces[0].nodes.front().out_y, 50.0f, 0.2f);
}

TEST(VectorCutTest, SplitRecordRoundTrips) {
    esquisse::VectorOpRecord rec{};
    rec.op = 8u;
    rec.layerId = 3u;
    rec.pathIndex = 1;
    rec.pieces = {line(0, 0, 10, 0), line(20, 0, 30, 0)};
    esquisse::VectorOpRecord out{};
    ASSERT_TRUE(esquisse::decodeVectorOp(esquisse::encodeVectorOp(rec), out));
    EXPECT_EQ(out.pieces.size(), 2u);
    EXPECT_TRUE(out.pieces[1] == rec.pieces[1]);
}

TEST(VectorCutTest, StrokeBeginKeepsItsBytesUnlessItCutsVectors) {
    esquisse::StrokeBeginPayload payload{};
    payload.layerId = 2u;
    const auto plain = esquisse::encodeStrokeBegin(payload);
    payload.vectorCut = true;
    const auto cutting = esquisse::encodeStrokeBegin(payload);
    esquisse::StrokeBeginPayload out{};
    ASSERT_TRUE(esquisse::decodeStrokeBegin(plain, out));
    EXPECT_FALSE(out.vectorCut);
    ASSERT_TRUE(esquisse::decodeStrokeBegin(cutting, out));
    EXPECT_TRUE(out.vectorCut);
    EXPECT_NE(plain.front(), cutting.front());
}

std::filesystem::path tempDir(const char* tag) {
    const auto p = std::filesystem::temp_directory_path() /
                   (std::string("esq_cut_") + tag + "_" + std::to_string(static_cast<long long>(::getpid())));
    std::filesystem::remove_all(p);
    std::filesystem::create_directories(p);
    return p;
}

uint32_t alphaAt(es_engine* e, int layer, float x, float y) {
    uint32_t argb = 0;
    EXPECT_EQ(es_pick_color_layer(e, x, y, layer, &argb), ES_OK);
    return argb >> 24;
}

void addLine(es_engine* e, int layer, float x0, float y0, float x1, float y1) {
    es_vector_path_header h{};
    h.struct_size = sizeof(h);
    h.stroke_argb = 0xFF000000u;
    h.stroke_width = 6.0f;
    h.opacity = 1.0f;
    const es_vector_node nodes[2] = {{x0, y0, x0, y0, x0, y0, 6.0f}, {x1, y1, x1, y1, x1, y1, 6.0f}};
    ASSERT_EQ(es_vector_path_add(e, layer, &h, nodes, 2), ES_OK);
}

TEST(VectorCutTest, EngineIntersectionEraseIsUndoableAndReplayed) {
    const auto dir = tempDir("engine");
    es_config cfg{32u * 1024u * 1024u, 512u, 512u, 1.0f};
    esquisse::CpuRenderBackend cpu;
    es_engine* e = es_engine_create(&cfg, &cpu);
    ASSERT_EQ(es_doc_open(e, dir.c_str()), ES_OK);
    ASSERT_EQ(es_gl_init(e), ES_OK);
    const int vec = es_vector_layer_add(e, 0, -1);
    addLine(e, vec, 40, 200, 460, 200);
    addLine(e, vec, 250, 100, 250, 300);
    EXPECT_EQ(es_vector_erase_intersection(e, vec, 400.0f, 400.0f, 8.0f), 0);
    ASSERT_EQ(es_vector_erase_intersection(e, vec, 400.0f, 200.0f, 8.0f), 1);
    EXPECT_EQ(es_vector_path_count(e, vec), 2);
    EXPECT_EQ(alphaAt(e, vec, 400, 200), 0u);
    EXPECT_GT(alphaAt(e, vec, 100, 200), 200u);
    ASSERT_EQ(es_undo(e), 1);
    EXPECT_GT(alphaAt(e, vec, 400, 200), 200u);
    ASSERT_EQ(es_redo(e), 1);
    EXPECT_EQ(alphaAt(e, vec, 400, 200), 0u);
    es_engine_destroy(e);

    esquisse::CpuRenderBackend cpu2;
    es_engine* again = es_engine_create(&cfg, &cpu2);
    ASSERT_EQ(es_doc_open(again, dir.c_str()), ES_OK);
    ASSERT_EQ(es_gl_init(again), ES_OK);
    EXPECT_EQ(es_vector_path_count(again, vec), 2);
    EXPECT_EQ(alphaAt(again, vec, 400, 200), 0u);
    es_engine_destroy(again);
    std::filesystem::remove_all(dir);
}

VectorPath zigzag(int nodes) {
    VectorPath p;
    for (int i = 0; i < nodes; ++i) p.nodes.push_back(corner(20.0f * static_cast<float>(i), i % 2 == 0 ? 0.0f : 200.0f));
    return p;
}

TEST(VectorCutTest, PiecesDoNotKeepTheCapacityOfTheWholePath) {
    std::vector<VectorPath> pieces;
    ASSERT_TRUE(esquisse::cutPathByEraser(zigzag(512), {{-10.0f, 100.0f}, {11000.0f, 100.0f}}, 4.0f, pieces));
    ASSERT_GT(pieces.size(), 500u);
    for (const VectorPath& piece : pieces) EXPECT_LE(piece.nodes.capacity(), 8u);
}

TEST(VectorCutTest, CuttingAFullClosedContourSplitsItInsteadOfTruncating) {
    const std::size_t count = esquisse::kMaxVectorNodesPerPath;
    VectorPath ring;
    ring.closed = true;
    const float radius = 20.0f * static_cast<float>(count) / 6.2831853f;
    for (std::size_t i = 0; i < count; ++i) {
        const float a = 6.2831853f * static_cast<float>(i) / static_cast<float>(count);
        ring.nodes.push_back(corner(radius * std::cos(a), radius * std::sin(a)));
    }
    const float midX = 0.5f * (ring.nodes[0].x + ring.nodes[1].x);
    const float midY = 0.5f * (ring.nodes[0].y + ring.nodes[1].y);
    std::vector<VectorPath> pieces;
    ASSERT_TRUE(esquisse::cutPathByEraser(ring, {{midX, midY}}, 2.0f, pieces));
    std::size_t segments = 0;
    for (std::size_t i = 0; i < pieces.size(); ++i) {
        EXPECT_LE(pieces[i].nodes.size(), count);
        segments += pieces[i].nodes.size() - 1u;
        if (i == 0u) continue;
        EXPECT_FLOAT_EQ(pieces[i].nodes.front().x, pieces[i - 1].nodes.back().x);
        EXPECT_FLOAT_EQ(pieces[i].nodes.front().y, pieces[i - 1].nodes.back().y);
    }
    EXPECT_EQ(segments, count + 1u);   // le segment entamé compte pour ses deux bouts
}

TEST(VectorCutTest, RedoAfterAnEmptyEraserStrokeReplaysLikeLive) {
    const auto dir = tempDir("redo");
    es_config cfg{32u * 1024u * 1024u, 512u, 512u, 1.0f};
    const float identity[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    const auto stroke = [&](es_engine* e, int brush, float y) {
        es_raw_sample from{100.0f, y, 0.0, 0.6f, -1.0f, 0.0f, 0.0f};
        const es_raw_sample to{300.0f, y, 100.0, 0.6f, -1.0f, 0.0f, 0.0f};
        ASSERT_EQ(es_stroke_begin(e, brush, 8.0f, 0xFF000000u, 1.0f, 7ull, identity, &from), ES_OK);
        ASSERT_EQ(es_stroke_add(e, &to, 1), ES_OK);
        ASSERT_EQ(es_stroke_end(e), ES_OK);
    };
    esquisse::CpuRenderBackend cpu;
    es_engine* e = es_engine_create(&cfg, &cpu);
    ASSERT_EQ(es_doc_open(e, dir.c_str()), ES_OK);
    ASSERT_EQ(es_gl_init(e), ES_OK);
    const int vec = es_vector_layer_add(e, 0, -1);
    stroke(e, ES_BRUSH_PEN, 100.0f);
    ASSERT_EQ(es_undo(e), 1);
    stroke(e, ES_BRUSH_ERASER, 400.0f);
    ASSERT_EQ(es_redo(e), 1);
    ASSERT_EQ(es_vector_path_count(e, vec), 1);
    const uint32_t live = alphaAt(e, vec, 200.0f, 100.0f);
    ASSERT_GT(live, 0u);
    es_engine_destroy(e);

    esquisse::CpuRenderBackend cpu2;
    es_engine* again = es_engine_create(&cfg, &cpu2);
    ASSERT_EQ(es_doc_open(again, dir.c_str()), ES_OK);
    ASSERT_EQ(es_gl_init(again), ES_OK);
    EXPECT_EQ(es_vector_path_count(again, vec), 1);
    EXPECT_EQ(alphaAt(again, vec, 200.0f, 100.0f), live);
    es_engine_destroy(again);
    std::filesystem::remove_all(dir);
}

TEST(ShadingPassTest, OutOfRangeStepsAreRejectedByTheDecoder) {
    esquisse::LayerOpPayload op{};
    op.op = esquisse::LayerOpKind::ShadePass;
    op.layerId = 1u;
    op.newLayerId = 2u;
    op.shadeDistance = 96u;
    op.shadeArgb = 0x80000000u;
    op.shadeStepX = -65536;
    op.shadeStepY = 65536;
    esquisse::LayerOpPayload out{};
    EXPECT_TRUE(esquisse::decodeLayerOp(esquisse::encodeLayerOp(op), out));
    for (const std::int32_t bad : {65537, -65537, 1 << 24, INT32_MIN}) {
        op.shadeStepX = bad;
        op.shadeStepY = 0;
        EXPECT_FALSE(esquisse::decodeLayerOp(esquisse::encodeLayerOp(op), out)) << bad;
        op.shadeStepX = 0;
        op.shadeStepY = bad;
        EXPECT_FALSE(esquisse::decodeLayerOp(esquisse::encodeLayerOp(op), out)) << bad;
    }
}

TEST(ShadingPassTest, AReadFailureLeavesTheDocumentUntouched) {
    const auto dir = tempDir("shade_io");
    es_config cfg{32u * 1024u * 1024u, 512u, 512u, 1.0f};
    esquisse::CpuRenderBackend cpu;
    es_engine* e = es_engine_create(&cfg, &cpu);
    ASSERT_EQ(es_doc_open(e, dir.c_str()), ES_OK);
    ASSERT_EQ(es_gl_init(e), ES_OK);
    const int vec = es_vector_layer_add(e, 0, -1);
    addLine(e, vec, 40, 50, 460, 470);
    es_trim(e, 2);   // toutes les tuiles passent sur disque
    std::filesystem::resize_file(dir / "tiles.pack", 0);
    const int nodes = es_node_count(e);
    const int steps = es_history_count(e);
    EXPECT_EQ(es_shading_pass(e, vec, -1.0f, 0.0f, 32, 0x80000000u), ES_ERR_IO);
    EXPECT_EQ(es_node_count(e), nodes);
    EXPECT_EQ(es_history_count(e), steps);
    es_engine_destroy(e);
    std::filesystem::remove_all(dir);
}

TEST(VectorCutTest, CutsAreBoundedInPiecesAndComparisons) {
    std::vector<VectorPath> pieces;
    EXPECT_FALSE(esquisse::cutPathByEraser(zigzag(64), {{-10.0f, 100.0f}, {1400.0f, 100.0f}}, 4.0f, pieces, 8u));
    EXPECT_TRUE(pieces.empty());

    VectorLayerData layer;
    layer.paths = {zigzag(64), line(-10.0f, 100.0f, 1400.0f, 100.0f)};
    esquisse::VectorPathCut cut;
    EXPECT_EQ(esquisse::IntersectionErase::TooComplex,
              esquisse::eraseBetweenIntersections(layer, 10.0f, 100.0f, 3.0f, cut, 50u));
    EXPECT_TRUE(cut.pieces.empty());
    EXPECT_EQ(esquisse::IntersectionErase::Cut,
              esquisse::eraseBetweenIntersections(layer, 10.0f, 100.0f, 3.0f, cut));
}

/// Un long premier segment suivi de 4 094 segments minuscules : le nombre de points ne doit pas réduire la finesse
/// de la découpe sur le premier.
VectorPath manyNodesAfter(VectorNode from, VectorNode to) {
    VectorPath p;
    p.nodes = {from, to};
    for (int i = 0; i < 4095; ++i) {
        const float y = to.y + 0.25f * static_cast<float>(i);
        if (i > 0) p.nodes.push_back(corner(to.x, y));
    }
    return p;
}

TEST(VectorCutTest, EraserDoesNotPassThroughALongSegmentOfADensePath) {
    const VectorPath p = manyNodesAfter(corner(0.0f, 100.0f), corner(1024.0f, 100.0f));
    std::vector<VectorPath> pieces;
    ASSERT_TRUE(esquisse::cutPathByEraser(p, {{560.0f, 80.0f}, {560.0f, 120.0f}}, 5.0f, pieces));
    ASSERT_EQ(pieces.size(), 2u);
    EXPECT_NEAR(pieces[0].nodes.back().x, 553.0f, 0.1f);
    EXPECT_NEAR(pieces[1].nodes.front().x, 567.0f, 0.1f);
    // Un simple appui, entre deux échantillons d'un pas grossier.
    ASSERT_TRUE(esquisse::cutPathByEraser(p, {{700.0f, 101.0f}}, 1.0f, pieces));
    EXPECT_EQ(pieces.size(), 2u);
}

TEST(VectorCutTest, IntersectionEraserFollowsALongCurveOfADensePath) {
    VectorPath p = manyNodesAfter(VectorNode{0, 0, 0, 0, 0, 1000, 1}, VectorNode{1000, 0, 1000, 1000, 1000, 0, 1});
    p.stroke_width = 1.0f;
    VectorLayerData layer;
    layer.paths = {p};
    // Point de la courbe au paramètre 3/32 : au milieu d'une corde quand le segment n'a que seize pas.
    const float t = 3.0f / 32.0f;
    const float x = 1000.0f * t * t * (3.0f - 2.0f * t);
    const float y = 3000.0f * t * (1.0f - t);
    esquisse::VectorPathCut cut;
    EXPECT_EQ(esquisse::IntersectionErase::Cut, esquisse::eraseBetweenIntersections(layer, x, y, 0.2f, cut));
}

TEST(ShadingPassTest, TileShadowFallsAwayFromTheLight) {
    std::vector<std::uint8_t> alpha(9u * 256u * 256u, 0u);
    // Trait vertical en x = 100 dans la tuile centrale.
    for (int y = 0; y < 256; ++y) alpha[4u * 65536u + static_cast<std::size_t>(y) * 256u + 100u] = 255u;
    std::vector<std::uint8_t> out(256u * 256u * 4u);
    // Lumière venant de la gauche : l'ombre est à droite du trait.
    const esquisse::ShadingAssist::Params params{-65536, 0, 10, 0x80000000u};
    ASSERT_TRUE(esquisse::ShadingAssist::shadeTile(alpha.data(), 256, 256, params, out.data()));
    EXPECT_EQ(out[(50 * 256 + 101) * 4 + 3], 128);
    EXPECT_GT(out[(50 * 256 + 105) * 4 + 3], 0);
    EXPECT_EQ(out[(50 * 256 + 111) * 4 + 3], 0);
    EXPECT_EQ(out[(50 * 256 + 99) * 4 + 3], 0);
}

TEST(ShadingPassTest, AddsAMultiplyLayerAcrossTileEdgesAndReplaysIt) {
    const auto dir = tempDir("shade");
    es_config cfg{32u * 1024u * 1024u, 512u, 512u, 1.0f};
    esquisse::CpuRenderBackend cpu;
    es_engine* e = es_engine_create(&cfg, &cpu);
    ASSERT_EQ(es_doc_open(e, dir.c_str()), ES_OK);
    ASSERT_EQ(es_gl_init(e), ES_OK);
    const int vec = es_vector_layer_add(e, 0, -1);
    addLine(e, vec, 250, 100, 250, 400);
    const int shadow = es_shading_pass(e, vec, -1.0f, 0.0f, 32, 0x80000000u);
    ASSERT_GT(shadow, 0);
    EXPECT_GT(alphaAt(e, shadow, 262, 300), 0u);   // au-delà de la frontière de tuile (256)
    EXPECT_EQ(alphaAt(e, shadow, 230, 300), 0u);
    ASSERT_EQ(es_undo(e), 1);
    ASSERT_EQ(es_redo(e), 1);
    EXPECT_GT(alphaAt(e, shadow, 262, 300), 0u);
    EXPECT_EQ(es_shading_pass(e, vec, 0.0f, 0.0f, 32, 0x80000000u), ES_ERR_ARGUMENT);
    es_engine_destroy(e);

    esquisse::CpuRenderBackend cpu2;
    es_engine* again = es_engine_create(&cfg, &cpu2);
    ASSERT_EQ(es_doc_open(again, dir.c_str()), ES_OK);
    ASSERT_EQ(es_gl_init(again), ES_OK);
    EXPECT_GT(alphaAt(again, shadow, 262, 300), 0u);
    es_engine_destroy(again);
    std::filesystem::remove_all(dir);
}

} // namespace
