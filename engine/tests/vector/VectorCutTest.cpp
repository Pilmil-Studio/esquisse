#include <gtest/gtest.h>

#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <string>
#include <unistd.h>
#include <vector>

#include "core/Engine.hpp"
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
    esquisse::Engine e(cfg, &cpu);
    ASSERT_EQ(e.glInit(), ES_OK);
    ASSERT_EQ(e.openDocument(dir.c_str()), ES_OK);
    const int vec = e.vectorLayerAdd(0, -1);
    es_vector_path_header h{};
    h.struct_size = sizeof(h);
    h.stroke_argb = 0xFF000000u;
    h.stroke_width = 6.0f;
    h.opacity = 1.0f;
    const es_vector_node nodes[2] = {{40, 50, 40, 50, 40, 50, 6}, {460, 470, 460, 470, 460, 470, 6}};
    ASSERT_EQ(e.vectorPathAdd(vec, &h, nodes, 2), ES_OK);
    e.trim(2);   // toutes les tuiles passent sur disque
    // L'écriture est faite par un fil en arrière-plan : sans l'attendre, la lecture pourrait encore venir de la file.
    ASSERT_EQ(e.tilesPack().flush(), esquisse::DocStatus::Ok);
    std::filesystem::resize_file(dir / "tiles.pack", 0);
    const int count = e.nodeCount();
    const int steps = e.historyCount();
    EXPECT_EQ(e.shadingPass(vec, -1.0f, 0.0f, 32, 0x80000000u), ES_ERR_IO);
    EXPECT_EQ(e.nodeCount(), count);
    EXPECT_EQ(e.historyCount(), steps);
    std::filesystem::remove_all(dir);
}

TEST(VectorCutTest, CutsAreBoundedInPiecesAndComparisons) {
    std::vector<VectorPath> pieces;
    const esquisse::EraserStroke along({{-10.0f, 100.0f}, {1400.0f, 100.0f}});
    EXPECT_EQ(esquisse::EraserCut::TooComplex, along.cut(zigzag(64), 4.0f, pieces, 8u));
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

// --- Propriétés de la gomme : le résultat ne dépend ni du nombre de points, ni des longueurs de segments ----------

using Polyline = std::vector<std::pair<float, float>>;

/// [count] points également répartis de a à b.
Polyline dense(float ax, float ay, float bx, float by, int count) {
    Polyline out;
    for (int i = 0; i < count; ++i) {
        const float t = count == 1 ? 0.0f : static_cast<float>(i) / static_cast<float>(count - 1);
        out.emplace_back(ax + (bx - ax) * t, ay + (by - ay) * t);
    }
    return out;
}

/// Trait horizontal de 0 à [length] en [segments] morceaux ; [uneven] : un long segment puis tous les autres courts.
VectorPath horizontal(float length, int segments, bool uneven) {
    VectorPath p;
    p.nodes.push_back(corner(0.0f, 100.0f));
    for (int i = 1; i <= segments; ++i) {
        const float x = !uneven || segments == 1
                            ? length * static_cast<float>(i) / static_cast<float>(segments)
                            : 0.75f * length + 0.25f * length * static_cast<float>(i - 1) / static_cast<float>(segments - 1);
        p.nodes.push_back(corner(x, 100.0f));
    }
    return p;
}

TEST(EraserPropertyTest, AnyDensityOfEraserAndPathPointsCutsAtTheSamePlaces) {
    const float length = 4096.0f;
    const float reach = 7.0f;   // rayon 5 + demi-largeur 2
    std::vector<VectorPath> pieces;
    for (const int segments : {1, 2, 64, 4095}) {
        for (const bool uneven : {false, true}) {
            const VectorPath path = horizontal(length, segments, uneven);
            for (const int points : {2, 3, 500, 2048, 4096, 20000}) {
                SCOPED_TRACE(testing::Message() << segments << " segments, " << points << " points, " << uneven);
                // Le long du trait.
                const esquisse::EraserStroke along(dense(48.0f, 100.0f, 4048.0f, 100.0f, points));
                ASSERT_EQ(esquisse::EraserCut::Cut, along.cut(path, 5.0f, pieces));
                ASSERT_EQ(pieces.size(), 2u);
                EXPECT_NEAR(pieces.front().nodes.back().x, 48.0f - reach, 0.2f);
                EXPECT_NEAR(pieces.back().nodes.front().x, 4048.0f + reach, 0.2f);
                // En travers.
                for (const float x : {17.3f, 560.0f, 3071.9f}) {
                    const esquisse::EraserStroke across(dense(x, 80.0f, x, 120.0f, points));
                    ASSERT_EQ(esquisse::EraserCut::Cut, across.cut(path, 5.0f, pieces));
                    ASSERT_EQ(pieces.size(), 2u) << x;
                    EXPECT_NEAR(pieces.front().nodes.back().x, x - reach, 0.2f);
                    EXPECT_NEAR(pieces.back().nodes.front().x, x + reach, 0.2f);
                }
            }
        }
    }
}

TEST(EraserPropertyTest, AStylusHeldStillWithManySamplesStillCuts) {
    Polyline still;
    for (int i = 0; i < 50000; ++i) still.emplace_back(560.0f + 0.01f * static_cast<float>(i % 7), 100.0f);
    std::vector<VectorPath> pieces;
    ASSERT_EQ(esquisse::EraserCut::Cut,
              esquisse::EraserStroke(still).cut(horizontal(1024.0f, 1, false), 5.0f, pieces));
    EXPECT_EQ(pieces.size(), 2u);
}

/// Courbes et gommes tirées au hasard, comparées à la force brute : rien ne reste sous la gomme, rien ne part hors
/// d'elle.
TEST(EraserPropertyTest, RandomCurvesMatchABruteForceOracle) {
    std::uint32_t seed = 2463534242u;
    const auto random = [&seed](float lo, float hi) {
        seed ^= seed << 13;
        seed ^= seed >> 17;
        seed ^= seed << 5;
        return lo + (hi - lo) * static_cast<float>(seed % 10000u) / 10000.0f;
    };
    const auto distance = [](float px, float py, const Polyline& line) {
        float best = 1e12f;
        for (std::size_t i = 0; i < line.size(); ++i) {
            const auto [ax, ay] = line[i];
            const auto [bx, by] = line[std::min(i + 1, line.size() - 1)];
            const float dx = bx - ax, dy = by - ay;
            const float l = dx * dx + dy * dy;
            const float t = l > 0.0f ? std::clamp(((px - ax) * dx + (py - ay) * dy) / l, 0.0f, 1.0f) : 0.0f;
            best = std::min(best, std::hypot(ax + dx * t - px, ay + dy * t - py));
        }
        return best;
    };
    const auto points = [](const VectorPath& p, int perSegment) {
        Polyline out;
        for (std::size_t i = 0; i + 1 < p.nodes.size(); ++i) {
            const VectorNode& a = p.nodes[i];
            const VectorNode& b = p.nodes[i + 1];
            for (int k = 0; k <= perSegment; ++k) {
                const float t = static_cast<float>(k) / static_cast<float>(perSegment), u = 1.0f - t;
                out.emplace_back(u * u * u * a.x + 3 * u * u * t * a.out_x + 3 * u * t * t * b.in_x + t * t * t * b.x,
                                 u * u * u * a.y + 3 * u * u * t * a.out_y + 3 * u * t * t * b.in_y + t * t * t * b.y);
            }
        }
        return out;
    };
    for (int trial = 0; trial < 40; ++trial) {
        SCOPED_TRACE(trial);
        VectorPath path;
        const int nodes = 2 + trial % 6;
        for (int i = 0; i < nodes; ++i) {
            const float x = random(0, 600), y = random(0, 600);
            path.nodes.push_back(VectorNode{x, y, x + random(-150, 150), y + random(-150, 150),
                                            x + random(-150, 150), y + random(-150, 150), 4});
        }
        Polyline eraser;
        const int corners = 1 + trial % 4;
        float x = random(100, 500), y = random(100, 500);
        for (int i = 0; i < corners; ++i) {
            const float nx = random(0, 600), ny = random(0, 600);
            const Polyline part = dense(x, y, nx, ny, 2 + trial * 37 % 900);
            eraser.insert(eraser.end(), part.begin(), part.end());
            x = nx;
            y = ny;
        }
        const float radius = random(1, 20);
        std::vector<VectorPath> pieces;
        const esquisse::EraserCut outcome = esquisse::EraserStroke(eraser).cut(path, radius, pieces);
        ASSERT_NE(outcome, esquisse::EraserCut::TooComplex);
        if (outcome == esquisse::EraserCut::Untouched) pieces = {path};
        std::vector<Polyline> kept;
        for (const VectorPath& piece : pieces) kept.push_back(points(piece, 2000));
        for (const auto& [px, py] : points(path, 400)) {
            const float d = distance(px, py, eraser);
            const float reach = radius + 2.0f;
            if (std::fabs(d - reach) < 1.0f) continue;   // bord : arrondi d'échantillonnage
            float left = 1e12f;
            for (const Polyline& piece : kept) left = std::min(left, distance(px, py, piece));
            if (d > reach) {
                ASSERT_LT(left, 0.5f) << "effacé hors de la gomme : " << px << ", " << py;
            } else {
                // Un autre brin de la courbe, hors gomme, peut passer tout près.
                ASSERT_TRUE(left > 0.5f || d > reach - 1.5f) << "resté sous la gomme : " << px << ", " << py;
            }
        }
    }
}

TEST(EraserPropertyTest, ExhaustingTheBudgetIsReportedNeverSilent) {
    std::vector<VectorPath> pieces;
    const esquisse::EraserStroke across(dense(560.0f, 80.0f, 560.0f, 120.0f, 100));
    const VectorPath path = horizontal(1024.0f, 1, false);
    for (const std::size_t budget : {0u, 1u, 5u}) {
        EXPECT_EQ(esquisse::EraserCut::TooComplex, across.cut(path, 5.0f, pieces, 8192u, budget)) << budget;
        EXPECT_TRUE(pieces.empty());
    }
    EXPECT_EQ(esquisse::EraserCut::Cut, across.cut(path, 5.0f, pieces));
}

/// Cas dégénéré réel : un trait replié 4 095 fois sur lui-même juste au bord d'une gomme qui repasse sans cesse.
TEST(EraserPropertyTest, TheEngineReportsPathsItCouldNotCut) {
    const auto dir = tempDir("skipped");
    es_config cfg{32u * 1024u * 1024u, 512u, 512u, 1.0f};
    const float identity[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    esquisse::CpuRenderBackend cpu;
    es_engine* e = es_engine_create(&cfg, &cpu);
    ASSERT_EQ(es_doc_open(e, dir.c_str()), ES_OK);
    ASSERT_EQ(es_gl_init(e), ES_OK);
    const int vec = es_vector_layer_add(e, 0, -1);
    addLine(e, vec, 40, 40, 460, 40);
    es_vector_path_header h{};
    h.struct_size = sizeof(h);
    h.stroke_argb = 0xFF000000u;
    h.stroke_width = 1.0f;
    h.opacity = 1.0f;
    std::vector<es_vector_node> nodes;
    for (int i = 0; i < 4096; ++i) {
        const float x = i % 2 == 0 ? 50.0f : 450.0f;
        const float y = i % 2 == 0 ? 150.0f : 350.0f;
        nodes.push_back({x, y, x, y, x, y, 1});
    }
    ASSERT_EQ(es_vector_path_add(e, vec, &h, nodes.data(), static_cast<int>(nodes.size())), ES_OK);

    // Gomme parallèle au trait, à 8,3 px (rayon 6,8 + demi-largeur 0,5 + 1) : elle le frôle partout sans le couvrir.
    const float nx = -0.4472136f * 8.3f, ny = 0.8944272f * 8.3f;
    const auto at = [&](float t, double ms) {
        return es_raw_sample{50.0f + 400.0f * t + nx, 150.0f + 200.0f * t + ny, ms, 1.0f, -1.0f, 0.0f, 0.0f};
    };
    es_raw_sample first = at(0.0f, 0.0);
    ASSERT_EQ(es_stroke_begin(e, ES_BRUSH_ERASER, 8.0f, 0xFF000000u, 1.0f, 7ull, identity, &first), ES_OK);
    std::vector<es_raw_sample> samples;
    for (int i = 1; i <= 4000; ++i) {
        const int phase = i % 800;
        samples.push_back(at(static_cast<float>(phase < 400 ? phase : 800 - phase) / 400.0f, i));
    }
    ASSERT_EQ(es_stroke_add(e, samples.data(), static_cast<int>(samples.size())), ES_OK);
    ASSERT_EQ(es_stroke_end(e), ES_OK);
    EXPECT_EQ(es_vector_eraser_skipped(e), 1);
    EXPECT_EQ(es_vector_path_count(e, vec), 2);

    // Le trait suivant, quel qu'il soit, repart de zéro : pas de second avertissement.
    es_raw_sample pen{100.0f, 480.0f, 0.0, 1.0f, -1.0f, 0.0f, 0.0f};
    ASSERT_EQ(es_stroke_begin(e, ES_BRUSH_PEN, 4.0f, 0xFF000000u, 1.0f, 9ull, identity, &pen), ES_OK);
    ASSERT_EQ(es_stroke_end(e), ES_OK);
    EXPECT_EQ(es_vector_eraser_skipped(e), 0);
    ASSERT_EQ(es_undo(e), 1);

    // Un coup ordinaire ensuite : coupe faite, plus rien à signaler.
    es_raw_sample from{250.0f, 20.0f, 0.0, 1.0f, -1.0f, 0.0f, 0.0f};
    const es_raw_sample to{250.0f, 60.0f, 50.0, 1.0f, -1.0f, 0.0f, 0.0f};
    ASSERT_EQ(es_stroke_begin(e, ES_BRUSH_ERASER, 8.0f, 0xFF000000u, 1.0f, 8ull, identity, &from), ES_OK);
    ASSERT_EQ(es_stroke_add(e, &to, 1), ES_OK);
    ASSERT_EQ(es_stroke_end(e), ES_OK);
    EXPECT_EQ(es_vector_eraser_skipped(e), 0);
    EXPECT_EQ(es_vector_path_count(e, vec), 3);
    es_engine_destroy(e);
    std::filesystem::remove_all(dir);
}

// --- Différentiel : la coupe exacte contre une référence sans index ni aplatissement ---------------------------------

using Intervals = std::vector<std::pair<double, double>>;

struct Rng {
    std::uint32_t state = 88675123u;
    float operator()(float lo, float hi) {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        return lo + (hi - lo) * static_cast<float>(state % 100000u) / 100000.0f;
    }
};

/// Distance (moins la portée) du point u du chemin à la gomme, segment par segment, en double.
double referenceGap(const VectorPath& p, const Polyline& eraser, double radius, double u) {
    const auto k = std::min(static_cast<std::size_t>(u), p.nodes.size() - 2u);
    const VectorNode& a = p.nodes[k];
    const VectorNode& b = p.nodes[k + 1u];
    const double t = u - static_cast<double>(k), m = 1.0 - t;
    const auto bezier = [&](double p0, double p1, double p2, double p3) {
        return m * m * m * p0 + 3 * m * m * t * p1 + 3 * m * t * t * p2 + t * t * t * p3;
    };
    const double x = bezier(a.x, a.out_x, b.in_x, b.x), y = bezier(a.y, a.out_y, b.in_y, b.y);
    const double width = p.variable_width ? a.width + (b.width - a.width) * t : p.stroke_width;
    double best = 1e18;
    for (std::size_t i = 0; i < eraser.size(); ++i) {
        const double ax = eraser[i].first, ay = eraser[i].second;
        const double dx = eraser[std::min(i + 1, eraser.size() - 1)].first - ax;
        const double dy = eraser[std::min(i + 1, eraser.size() - 1)].second - ay;
        const double l = dx * dx + dy * dy;
        const double s = l > 0 ? std::clamp(((x - ax) * dx + (y - ay) * dy) / l, 0.0, 1.0) : 0.0;
        best = std::min(best, std::hypot(ax + dx * s - x, ay + dy * s - y));
    }
    return best - (radius + 0.5 * width);
}

VectorPath randomPath(Rng& random, int nodes, bool variable) {
    VectorPath p;
    p.variable_width = variable;
    for (int i = 0; i < nodes; ++i) {
        const float x = random(0, 600), y = random(0, 600);
        const bool straight = random(0, 1) < 0.3f;
        const float ix = straight ? 0 : random(-200, 200), iy = straight ? 0 : random(-200, 200);
        const float ox = straight ? 0 : random(-200, 200), oy = straight ? 0 : random(-200, 200);
        p.nodes.push_back(VectorNode{x, y, x + ix, y + iy, x + ox, y + oy, random(1, 30)});
    }
    return p;
}

/// Zigzags, traversées et retours, dont des déplacements de quelques centièmes de pixel.
Polyline randomEraser(Rng& random) {
    Polyline out{{random(0, 600), random(0, 600)}};
    const int moves = 1 + static_cast<int>(random(0, 60));
    for (int i = 0; i < moves; ++i) {
        const float step = random(0, 1) < 0.5f ? 0.2f : 120.0f;
        out.emplace_back(out.back().first + random(-step, step), out.back().second + random(-step, step));
    }
    return out;
}

Polyline subdivide(const Polyline& line, Rng& random) {
    Polyline out{line.front()};
    for (std::size_t i = 1; i < line.size(); ++i) {
        const int parts = 1 + static_cast<int>(random(0, 8));
        for (int k = 1; k < parts; ++k) {
            const float t = static_cast<float>(k) / static_cast<float>(parts);
            out.emplace_back(line[i - 1].first + (line[i].first - line[i - 1].first) * t,
                             line[i - 1].second + (line[i].second - line[i - 1].second) * t);
        }
        out.push_back(line[i]);
    }
    return out;
}

/// Positions des bouts gommés : insensibles à la façon dont les paramètres sont comptés.
std::vector<std::pair<float, float>> ends(const std::vector<VectorPath>& pieces) {
    std::vector<std::pair<float, float>> out;
    for (const VectorPath& p : pieces) {
        out.emplace_back(p.nodes.front().x, p.nodes.front().y);
        out.emplace_back(p.nodes.back().x, p.nodes.back().y);
    }
    std::sort(out.begin(), out.end());
    return out;
}

void expectSameIntervals(const Intervals& a, const Intervals& b, double tolerance) {
    ASSERT_EQ(a.size(), b.size());
    for (std::size_t i = 0; i < a.size(); ++i) {
        EXPECT_NEAR(a[i].first, b[i].first, tolerance) << i;
        EXPECT_NEAR(a[i].second, b[i].second, tolerance) << i;
    }
}

TEST(EraserDifferentialTest, MatchesTheReferenceWhateverTheDirectionAndSplittingOfTheGesture) {
    Rng random;
    int cutting = 0;
    for (int trial = 0; trial < 400; ++trial) {
        SCOPED_TRACE(trial);
        const VectorPath path = randomPath(random, 2 + trial % 5, trial % 3 == 0);
        const Polyline eraser = randomEraser(random);
        const float radius = random(1, 20);
        Intervals erased;
        ASSERT_TRUE(esquisse::EraserStroke(eraser).erasedIntervals(path, radius, erased));
        cutting += erased.empty() ? 0 : 1;
        // Référence : à plus de 0,1 px du bord, gommé si et seulement si un intervalle le dit.
        const double end = static_cast<double>(path.nodes.size() - 1);
        for (int k = 0; k <= 1500; ++k) {
            const double u = end * k / 1500.0;
            const double gap = referenceGap(path, eraser, radius, u);
            if (std::fabs(gap) < 0.1) continue;
            const bool inside = std::any_of(erased.begin(), erased.end(),
                                            [u](const auto& i) { return u >= i.first && u <= i.second; });
            ASSERT_EQ(gap < 0, inside) << "u=" << u << " écart=" << gap;
        }
        // Bords : chaque extrémité d'intervalle est sur le contour de la gomme.
        for (const auto& [lo, hi] : erased) {
            if (lo > 1e-6) EXPECT_NEAR(referenceGap(path, eraser, radius, lo), 0.0, 0.1);
            if (hi < end - 1e-6) EXPECT_NEAR(referenceGap(path, eraser, radius, hi), 0.0, 0.1);
        }
        Intervals other;
        const Polyline backwards(eraser.rbegin(), eraser.rend());
        ASSERT_TRUE(esquisse::EraserStroke(backwards).erasedIntervals(path, radius, other));
        expectSameIntervals(erased, other, 1e-9);
        std::vector<VectorPath> pieces, resplit;
        esquisse::EraserStroke(eraser).cut(path, radius, pieces);
        esquisse::EraserStroke(subdivide(eraser, random)).cut(path, radius, resplit);
        const auto a = ends(pieces), b = ends(resplit);
        ASSERT_EQ(a.size(), b.size());
        for (std::size_t i = 0; i < a.size(); ++i) {
            EXPECT_NEAR(a[i].first, b[i].first, 0.1f);
            EXPECT_NEAR(a[i].second, b[i].second, 0.1f);
        }
        // Chemin parcouru à l'envers : mêmes bouts.
        VectorPath reversed = path;
        std::reverse(reversed.nodes.begin(), reversed.nodes.end());
        for (VectorNode& n : reversed.nodes) {
            std::swap(n.in_x, n.out_x);
            std::swap(n.in_y, n.out_y);
        }
        std::vector<VectorPath> mirrored;
        esquisse::EraserStroke(eraser).cut(reversed, radius, mirrored);
        const auto c = ends(mirrored);
        ASSERT_EQ(a.size(), c.size());
        for (std::size_t i = 0; i < a.size(); ++i) {
            EXPECT_NEAR(a[i].first, c[i].first, 0.1f);
            EXPECT_NEAR(a[i].second, c[i].second, 0.1f);
        }
    }
    EXPECT_GT(cutting, 150);   // le hasard doit surtout produire de vraies coupes
}

/// Cas de la relecture : de petits pas qui entrent dans le trait puis en sortent, dans les deux sens.
TEST(EraserDifferentialTest, TinyMovesIntoTheStrokeCountInBothDirections) {
    Polyline zig;
    for (int i = 0; i <= 100; ++i) {
        zig.emplace_back(500.0f + static_cast<float>(i), 107.1f);
        zig.emplace_back(500.0f + static_cast<float>(i), 106.9f);
    }
    const Polyline back(zig.rbegin(), zig.rend());
    const VectorPath path = horizontal(4096.0f, 1, false);
    for (const Polyline& gesture : {zig, back}) {
        std::vector<VectorPath> pieces;
        ASSERT_EQ(esquisse::EraserCut::Cut, esquisse::EraserStroke(gesture).cut(path, 5.0f, pieces));
        ASSERT_EQ(pieces.size(), 2u);
        EXPECT_NEAR(pieces.front().nodes.back().x, 498.82f, 0.05f);
        EXPECT_NEAR(pieces.back().nodes.front().x, 601.18f, 0.05f);
    }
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
