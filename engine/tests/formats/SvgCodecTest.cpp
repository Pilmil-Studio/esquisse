#include <gtest/gtest.h>

#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <future>
#include <memory>
#include <thread>
#include <sstream>
#include <string>
#include <vector>

#include "esquisse_engine.h"
#include "formats/SvgCodec.hpp"
#include "render_cpu/CpuRenderBackend.hpp"

namespace {

std::filesystem::path makeTempDir(const char* tag) {
    const auto p = std::filesystem::temp_directory_path() /
                   (std::string("esq_svg_") + tag + "_" + std::to_string(static_cast<long long>(::getpid())));
    std::filesystem::remove_all(p);
    std::filesystem::create_directories(p);
    return p;
}

std::string readFile(const std::filesystem::path& p) {
    std::ifstream in(p, std::ios::binary);
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

const float kIdentity[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};

TEST(SvgCodecTest, HybridExportIncludesVectorAndJournalAndRasterFallback) {
    const auto dir = makeTempDir("hybrid");
    const auto svgPath = dir / "out.svg";
    es_config cfg{32u * 1024u * 1024u, 512u, 512u, 1.0f};
    esquisse::CpuRenderBackend cpu;
    es_engine* e = es_engine_create(&cfg, &cpu);
    ASSERT_EQ(es_doc_open(e, dir.c_str()), ES_OK);
    ASSERT_EQ(es_gl_init(e), ES_OK);

    // Calque 1 (pixel) : trait stylo pur éligible Option A.
    es_raw_sample s0{20, 40, 0.0, 0.5f, -1.0f, 0.0f, 0.0f};
    ASSERT_EQ(es_stroke_begin(e, ES_BRUSH_PEN, 5.0f, 0xFF00AA00u, 1.0f, 7ull, kIdentity, &s0), ES_OK);
    es_raw_sample s1{180, 90, 50.0, 0.5f, -1.0f, 0.0f, 0.0f};
    ASSERT_EQ(es_stroke_add(e, &s1, 1), ES_OK);
    ASSERT_EQ(es_stroke_end(e), ES_OK);

    // Calque 2 (pixel) : remplissage raster -> repli PNG base64.
    const int fillLayer = es_layer_add(e, 1);
    ASSERT_GT(fillLayer, 0);
    ASSERT_EQ(es_layer_set_active(e, fillLayer), ES_OK);
    ASSERT_EQ(es_fill(e, 100.0f, 100.0f, 0xFF0000FFu, 0.15f, 0, 0), ES_OK);

    // Calque 3 (vectoriel, Option B) : chemin explicite.
    const int vecLayer = es_vector_layer_add(e, 0, -1);
    ASSERT_GT(vecLayer, 0);
    es_vector_path_header h{};
    h.struct_size = sizeof(h);
    h.stroke_argb = 0xFFFF0000u;
    h.fill_argb = 0xFF00FFFFu;
    h.stroke_width = 4.0f;
    h.opacity = 1.0f;
    h.closed = 1;
    h.node_count = 3;
    es_vector_node tri[3] = {
        {100, 100, 100, 100, 100, 100, 4},
        {200, 100, 200, 100, 200, 100, 4},
        {150, 220, 150, 220, 150, 220, 4},
    };
    ASSERT_EQ(es_vector_path_add(e, vecLayer, &h, tri, 3), ES_OK);

    const int flags = ES_SVG_EXPORT_WITH_PAPER | ES_SVG_EXPORT_VECTORIZE_JOURNAL | ES_SVG_EXPORT_EMBED_RASTER;
    ASSERT_EQ(es_export_svg(e, svgPath.c_str(), flags), ES_OK);
    const std::string svg = readFile(svgPath);
    EXPECT_NE(svg.find("<svg "), std::string::npos);
    EXPECT_NE(svg.find("data-esquisse-kind=\"vector\""), std::string::npos);
    EXPECT_NE(svg.find("<path "), std::string::npos);
    EXPECT_NE(svg.find("data:image/png;base64,"), std::string::npos);

    // Relecture de l'export via parseur SVG.
    esquisse::formats::SvgImportResult reimp;
    ASSERT_TRUE(esquisse::formats::importSvgFile(svgPath.string(), 512, 512, reimp).ok);
    EXPECT_GE(reimp.paths.size(), 2u);

    ASSERT_EQ(es_doc_close(e), ES_OK);
    es_engine_destroy(e);
    std::filesystem::remove_all(dir);
}

TEST(SvgCodecTest, ImportHandlesShapesTransformsAndBlocksXxe) {
    const std::string sample = R"svg(<?xml version="1.0"?>
<!DOCTYPE svg [ <!ENTITY xxe SYSTEM "file:///etc/passwd"> ]>
<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 200 100">
  <g transform="translate(10, 5)">
    <rect x="0" y="0" width="40" height="30" rx="5" fill="#ff0000" stroke="black" stroke-width="2"/>
    <circle cx="90" cy="40" r="20" style="fill: rgb(0, 128, 255); stroke: none"/>
    <path d="M120 10 L150 10 Q170 40 150 70 Z" fill="green"/>
    <line x1="10" y1="80" x2="180" y2="80" stroke="#00f" stroke-width="3"/>
  </g>
</svg>)svg";
    esquisse::formats::SvgImportResult res;
    ASSERT_TRUE(esquisse::formats::parseSvgBuffer(sample.data(), sample.size(), 400, 200, res).ok);
    ASSERT_EQ(res.paths.size(), 4u);
    EXPECT_EQ(res.paths[1].fill_argb, 0xFF0080FFu);
    EXPECT_EQ(res.paths[1].stroke_argb, 0u);

    // Entrée sans racine <svg> rejetée proprement.
    const std::string bad = "<html><body>not svg</body></html>";
    EXPECT_FALSE(esquisse::formats::parseSvgBuffer(bad.data(), bad.size(), 200, 200, res).ok);

    // Importer comme document natif .svg via es_import_document.
    const auto dir = makeTempDir("doc_import");
    const auto srcSvg = dir / "art.svg";
    const auto destDoc = dir / "doc";
    {
        std::ofstream out(srcSvg, std::ios::binary);
        out << sample;
    }
    char warn[256] = {};
    ASSERT_EQ(es_import_document(srcSvg.c_str(), destDoc.c_str(), 512, warn, sizeof(warn)), ES_OK);

    es_config cfg{16u * 1024u * 1024u, 512u, 512u, 1.0f};
    esquisse::CpuRenderBackend cpu;
    es_engine* e = es_engine_create(&cfg, &cpu);
    ASSERT_EQ(es_doc_open(e, destDoc.c_str()), ES_OK);
    EXPECT_EQ(es_node_count(e), 1);
    es_node_info info{};
    info.struct_size = sizeof(info);
    ASSERT_EQ(es_node_get(e, 0, &info), ES_OK);
    EXPECT_EQ(info.kind, ES_NODE_VECTOR);
    EXPECT_EQ(es_vector_path_count(e, info.id), 4);
    ASSERT_EQ(es_doc_close(e), ES_OK);
    es_engine_destroy(e);
    std::filesystem::remove_all(dir);
}

TEST(SvgCodecTest, OptionAExportDropsStrokesClearedByLayerClear) {
    const auto dir = makeTempDir("option_a_clear");
    const auto svgPath = dir / "cleared.svg";
    es_config cfg{16u * 1024u * 1024u, 512u, 512u, 1.0f};
    esquisse::CpuRenderBackend cpu;
    es_engine* e = es_engine_create(&cfg, &cpu);
    ASSERT_EQ(es_doc_open(e, dir.c_str()), ES_OK);
    ASSERT_EQ(es_gl_init(e), ES_OK);

    // Premier trait rouge qui sera effacé par Clear.
    es_raw_sample s0{20, 40, 0.0, 0.5f, -1.0f, 0.0f, 0.0f};
    ASSERT_EQ(es_stroke_begin(e, ES_BRUSH_PEN, 6.0f, 0xFFFF0000u, 1.0f, 1ull, kIdentity, &s0), ES_OK);
    es_raw_sample s1{200, 40, 40.0, 0.5f, -1.0f, 0.0f, 0.0f};
    ASSERT_EQ(es_stroke_add(e, &s1, 1), ES_OK);
    ASSERT_EQ(es_stroke_end(e), ES_OK);

    ASSERT_EQ(es_layer_clear(e, 1), ES_OK);

    // Second trait vert qui doit être présent seul dans l'export SVG Option A.
    es_raw_sample g0{20, 120, 0.0, 0.5f, -1.0f, 0.0f, 0.0f};
    ASSERT_EQ(es_stroke_begin(e, ES_BRUSH_PEN, 6.0f, 0xFF00AA00u, 1.0f, 2ull, kIdentity, &g0), ES_OK);
    es_raw_sample g1{200, 120, 40.0, 0.5f, -1.0f, 0.0f, 0.0f};
    ASSERT_EQ(es_stroke_add(e, &g1, 1), ES_OK);
    ASSERT_EQ(es_stroke_end(e), ES_OK);

    const int flags = ES_SVG_EXPORT_VECTORIZE_JOURNAL | ES_SVG_EXPORT_EMBED_RASTER;
    ASSERT_EQ(es_export_svg(e, svgPath.c_str(), flags), ES_OK);
    const std::string svg = readFile(svgPath);
    EXPECT_EQ(svg.find("#ff0000"), std::string::npos);
    EXPECT_NE(svg.find("#00aa00"), std::string::npos);

    ASSERT_EQ(es_doc_close(e), ES_OK);
    es_engine_destroy(e);
    std::filesystem::remove_all(dir);
}

// Analyse dans un fil à part : une boucle infinie échoue au bout du délai au lieu de bloquer la suite.
bool parsesWithin(const std::string& svg, int seconds, esquisse::formats::SvgImportResult* out = nullptr) {
    auto text = std::make_shared<std::string>(svg);
    auto res = std::make_shared<esquisse::formats::SvgImportResult>();
    auto done = std::make_shared<std::promise<void>>();
    auto future = done->get_future();
    std::thread([text, res, done] {
        (void)esquisse::formats::parseSvgBuffer(text->data(), text->size(), 256, 256, *res);
        done->set_value();
    }).detach();
    if (future.wait_for(std::chrono::seconds(seconds)) != std::future_status::ready) return false;
    if (out != nullptr) *out = *res;
    return true;
}

TEST(SvgCodecTest, StraySlashInTagDoesNotHang) {
    for (const char* tag : {"<path / d=\"M0 0L9 9\"/>", "<path /=\"1\" d=\"M0 0L9 9\"/>",
                            "<path d=\"M0 0L9 9\" / >", "<path //// d=\"M0 0L9 9\"/>", "<path a/b d=\"M0 0L9 9\">"}) {
        esquisse::formats::SvgImportResult res;
        ASSERT_TRUE(parsesWithin("<svg viewBox=\"0 0 10 10\">" + std::string(tag) + "</svg>", 5, &res)) << tag;
        EXPECT_EQ(res.paths.size(), 1u) << tag;
    }
    EXPECT_TRUE(parsesWithin("<svg /", 5));
    EXPECT_TRUE(parsesWithin("<svg / x", 5));
}

TEST(SvgCodecTest, ManyAmpersandsDecodeInLinearTime) {
    const std::string svg = "<svg viewBox=\"0 0 10 10\" id=\"" + std::string(4u * 1024u * 1024u, '&') + "\"/>";
    EXPECT_TRUE(parsesWithin(svg, 10));
}

TEST(SvgCodecTest, OverflowingGeometryIsDropped) {
    const std::string svg = R"svg(<svg viewBox="0 0 100 100">
<g transform="scale(1e30)"><g transform="scale(1e30)"><path d="M1 1L2 2" stroke="red"/></g></g>
<path d="M0 0L3e38 3e38l3e38 3e38" stroke="red"/>
<rect x="1" y="1" width="5" height="5"/>
</svg>)svg";
    esquisse::formats::SvgImportResult res;
    ASSERT_TRUE(esquisse::formats::parseSvgBuffer(svg.data(), svg.size(), 256, 256, res).ok);
    ASSERT_EQ(res.paths.size(), 1u);
    for (const auto& n : res.paths[0].nodes) {
        EXPECT_TRUE(std::isfinite(n.x) && std::isfinite(n.y));
    }
}

TEST(SvgCodecTest, TotalNodeCountIsBounded) {
    std::string d = "M0 0";
    for (int i = 0; i < 4000; ++i) d += "h1";
    std::string svg = "<svg viewBox=\"0 0 10 10\">";
    for (int i = 0; i < 100; ++i) svg += "<path d=\"" + d + "\"/>";
    svg += "</svg>";
    esquisse::formats::SvgImportResult res;
    const auto st = esquisse::formats::parseSvgBuffer(svg.data(), svg.size(), 256, 256, res);
    EXPECT_EQ(st.error, esquisse::formats::FormatError::LimitExceeded);
}

TEST(SvgCodecTest, DefinitionsAreNotDrawn) {
    const std::string svg = R"svg(<svg viewBox="0 0 100 100">
<defs><rect width="5" height="5"/><g><circle r="3"/></g></defs>
<clipPath id="c"><rect width="5" height="5"/></clipPath>
<symbol id="s"><rect width="5" height="5"/></symbol>
<rect width="7" height="7"/>
</svg>)svg";
    esquisse::formats::SvgImportResult res;
    ASSERT_TRUE(esquisse::formats::parseSvgBuffer(svg.data(), svg.size(), 256, 256, res).ok);
    EXPECT_EQ(res.paths.size(), 1u);
}

TEST(SvgCodecTest, NonFiniteRgbComponentsAreRejected) {
    const std::string svg = "<svg viewBox=\"0 0 10 10\"><rect width=\"5\" height=\"5\" fill=\"rgb(nan,200,inf)\"/></svg>";
    esquisse::formats::SvgImportResult res;
    ASSERT_TRUE(esquisse::formats::parseSvgBuffer(svg.data(), svg.size(), 256, 256, res).ok);
    ASSERT_EQ(res.paths.size(), 1u);
    EXPECT_EQ(res.paths[0].fill_argb, 0xFF000000u);   // couleur illisible : la valeur héritée reste
}

TEST(SvgCodecTest, OverflowingArcStaysDefined) {
    const std::string svg = "<svg viewBox=\"0 0 10 10\"><path d=\"M3e38 0A1 1 0 0 1 -3e38 0\"/>"
                            "<path d=\"M0 0A1e38 1e-3 45 1 1 3e38 -3e38\"/><rect width=\"5\" height=\"5\"/></svg>";
    esquisse::formats::SvgImportResult res;
    ASSERT_TRUE(esquisse::formats::parseSvgBuffer(svg.data(), svg.size(), 256, 256, res).ok);
    EXPECT_EQ(res.paths.size(), 1u);
}

void penStroke(es_engine* e, float y, uint32_t argb) {
    es_raw_sample s0{20, y, 0.0, 0.5f, -1.0f, 0.0f, 0.0f};
    ASSERT_EQ(es_stroke_begin(e, ES_BRUSH_PEN, 6.0f, argb, 1.0f, 3ull, kIdentity, &s0), ES_OK);
    es_raw_sample s1{200, y, 40.0, 0.5f, -1.0f, 0.0f, 0.0f};
    ASSERT_EQ(es_stroke_add(e, &s1, 1), ES_OK);
    ASSERT_EQ(es_stroke_end(e), ES_OK);
}

struct ExportFixture {
    std::filesystem::path dir;
    es_config cfg{16u * 1024u * 1024u, 256u, 256u, 1.0f};
    esquisse::CpuRenderBackend cpu;
    es_engine* e = nullptr;

    explicit ExportFixture(const char* tag) : dir(makeTempDir(tag)) {
        e = es_engine_create(&cfg, &cpu);
        EXPECT_EQ(es_doc_open(e, dir.c_str()), ES_OK);
        EXPECT_EQ(es_gl_init(e), ES_OK);
    }
    ~ExportFixture() {
        es_doc_close(e);
        es_engine_destroy(e);
        std::filesystem::remove_all(dir);
    }
    std::string exportSvg() {
        const auto p = dir / "out.svg";
        EXPECT_EQ(es_export_svg(e, p.c_str(), ES_SVG_EXPORT_VECTORIZE_JOURNAL | ES_SVG_EXPORT_EMBED_RASTER), ES_OK);
        return readFile(p);
    }
};

TEST(SvgCodecTest, MergedPixelLayerExportsAsRaster) {
    ExportFixture f("merge_export");
    penStroke(f.e, 40, 0xFFFF0000u);
    const int top = es_layer_add(f.e, 1);
    ASSERT_GT(top, 0);
    ASSERT_EQ(es_layer_set_active(f.e, top), ES_OK);
    penStroke(f.e, 120, 0xFF00AA00u);
    ASSERT_EQ(es_layer_merge_down(f.e, top), ES_OK);
    EXPECT_NE(f.exportSvg().find("data:image/png"), std::string::npos);
}

TEST(SvgCodecTest, RasterizedVectorLayerExportsAsRaster) {
    ExportFixture f("rasterized_export");
    const int vec = es_vector_layer_add(f.e, 0, -1);
    ASSERT_GT(vec, 0);
    es_vector_path_header h{};
    h.struct_size = sizeof(h);
    h.stroke_argb = 0xFFFF0000u;
    h.stroke_width = 4.0f;
    h.opacity = 1.0f;
    const es_vector_node line[2] = {{10, 200, 10, 200, 10, 200, 4}, {200, 200, 200, 200, 200, 200, 4}};
    ASSERT_EQ(es_vector_path_add(f.e, vec, &h, line, 2), ES_OK);
    ASSERT_EQ(es_vector_layer_rasterize(f.e, vec), ES_OK);
    penStroke(f.e, 40, 0xFF00AA00u);
    EXPECT_NE(f.exportSvg().find("data:image/png"), std::string::npos);
}

TEST(SvgCodecTest, ContentOutsideJournaledStrokesExportsAsRaster) {
    ExportFixture f("foreign_export");
    penStroke(f.e, 40, 0xFFFF0000u);
    // Comme après un import ORA/PSD : des pixels présents sans trait correspondant dans le journal.
    ASSERT_EQ(es_doc_checkpoint(f.e), ES_OK);
    ASSERT_EQ(es_doc_close(f.e), ES_OK);
    std::filesystem::remove(f.dir / "journal.bin");
    ASSERT_EQ(es_doc_open(f.e, f.dir.c_str()), ES_OK);
    ASSERT_EQ(es_gl_init(f.e), ES_OK);
    penStroke(f.e, 200, 0xFF00AA00u);
    EXPECT_NE(f.exportSvg().find("data:image/png"), std::string::npos);
}

TEST(SvgCodecTest, FullyMaskedContentIsNotExported) {
    ExportFixture f("masked_export");
    penStroke(f.e, 40, 0xFFFF0000u);
    const int vec = es_vector_layer_add(f.e, 0, -1);
    ASSERT_GT(vec, 0);
    ASSERT_EQ(es_layer_set_active(f.e, vec), ES_OK);
    penStroke(f.e, 120, 0xFF00AA00u);
    ASSERT_EQ(es_layer_mask_add(f.e, 1, ES_MASK_HIDE_ALL), ES_OK);
    ASSERT_EQ(es_layer_mask_add(f.e, vec, ES_MASK_HIDE_ALL), ES_OK);
    const std::string svg = f.exportSvg();
    EXPECT_EQ(svg.find("#ff0000"), std::string::npos);
    EXPECT_EQ(svg.find("#00aa00"), std::string::npos);
}

} // namespace
