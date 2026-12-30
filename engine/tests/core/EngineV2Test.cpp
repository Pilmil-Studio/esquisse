#include <gtest/gtest.h>

#include <fstream>
#include <fcntl.h>
#include <unistd.h>
#include <iterator>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <malloc.h>
#include <string>
#include <thread>
#include <vector>

#include "../doc/test_temp_dir.hpp"
#include "FakeBackend.hpp"
#include "core/Effects.hpp"
#include "core/Engine.hpp"
#include "core/RecordCodec.hpp"
#include "selection/GuidedFlats.hpp"
#include "selection/FlatIndexAsset.hpp"
#include "doc/doc_state.hpp"
#include "esquisse_engine.h"
#include "formats/OraCodec.hpp"
#include "formats/PngCodec.hpp"
#include "render_cpu/CpuRenderBackend.hpp"
#include "tiles/TileConstants.hpp"

namespace esquisse {
namespace {

#if !defined(__SANITIZE_ADDRESS__)
#if defined(__has_feature)
#if __has_feature(address_sanitizer)
#define ESQUISSE_HAS_ASAN 1
#endif
#endif
#else
#define ESQUISSE_HAS_ASAN 1
#endif

constexpr float kIdentityView[9] = {
    1.0f, 0.0f, 0.0f,
    0.0f, 1.0f, 0.0f,
    0.0f, 0.0f, 1.0f
};

std::uint64_t fnv1a(const std::vector<std::uint8_t>& data) noexcept {
    std::uint64_t h = 14695981039346656037ULL;
    for (std::uint8_t b : data) {
        h ^= b;
        h *= 1099511628211ULL;
    }
    return h;
}

es_config makeCfg(std::uint32_t w, std::uint32_t h, std::uint32_t budget = 32u * 1024u * 1024u) {
    es_config cfg{};
    cfg.budget_bytes = budget;
    cfg.canvas_w = w;
    cfg.canvas_h = h;
    cfg.dp_per_px = 1.5f;
    return cfg;
}

es_raw_sample makeRaw(float x, float y, double tMs, float pressure = 0.8f) {
    es_raw_sample s{};
    s.sx = x;
    s.sy = y;
    s.t_ms = tMs;
    s.pressure = pressure;
    s.touch_major = -1.0f;
    s.tilt = 0.0f;
    s.orientation = 0.0f;
    return s;
}

void drawLineStroke(es_engine* e, int brush, float x0, float y0, float x1, float y1,
                    std::uint32_t color, float radius = 6.0f, float opacity = 1.0f,
                    std::uint64_t seed = 1u, double tBase = 0.0) {
    const es_raw_sample s0 = makeRaw(x0, y0, tBase, 0.8f);
    ASSERT_EQ(es_stroke_begin(e, brush, radius, color, opacity, seed, kIdentityView, &s0), ES_OK);
    std::vector<es_raw_sample> pts;
    const int steps = 8;
    for (int i = 1; i <= steps; ++i) {
        const float u = static_cast<float>(i) / static_cast<float>(steps);
        pts.push_back(makeRaw(x0 + (x1 - x0) * u, y0 + (y1 - y0) * u, tBase + i * 12.0, 0.8f));
    }
    ASSERT_EQ(es_stroke_add(e, pts.data(), static_cast<int>(pts.size())), ES_OK);
    ASSERT_EQ(es_stroke_end(e), ES_OK);
}

std::string formatsScriptPath(const char* filename) {
    std::filesystem::path p(__FILE__);
    return (p.parent_path().parent_path() / "formats" / filename).string();
}

void drawPixelCircle(std::vector<std::uint8_t>& rgba, int w, int h,
                     int cx, int cy, int r, int thickness,
                     std::uint8_t cr, std::uint8_t cg, std::uint8_t cb, std::uint8_t ca,
                     int gapX0 = -1, int gapX1 = -1, int gapYMax = -1) {
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const double d = std::hypot(static_cast<double>(x - cx), static_cast<double>(y - cy));
            if (std::abs(d - static_cast<double>(r)) <= static_cast<double>(thickness) * 0.5) {
                if (gapX0 >= 0 && x >= gapX0 && x <= gapX1 && y <= gapYMax) {
                    continue;
                }
                const std::size_t idx = (static_cast<std::size_t>(y) * w + x) * 4u;
                rgba[idx + 0u] = cr;
                rgba[idx + 1u] = cg;
                rgba[idx + 2u] = cb;
                rgba[idx + 3u] = ca;
            }
        }
    }
}

TEST(RecordCodecV2Test, RoundTripsFillAndImportPayloads) {
    FillPayload fp;
    fp.layerId = 3;
    fp.cx = 123.5f;
    fp.cy = 45.25f;
    fp.argb = 0xFF2288EEu;
    fp.tolerance = 0.35f;
    fp.gapPx = 4;
    fp.referenceAll = true;
    const auto fBytes = encodeFill(fp);
    FillPayload fpOut{};
    ASSERT_TRUE(decodeFill(fBytes, fpOut));
    EXPECT_EQ(fpOut.layerId, fp.layerId);
    EXPECT_FLOAT_EQ(fpOut.cx, fp.cx);
    EXPECT_FLOAT_EQ(fpOut.cy, fp.cy);
    EXPECT_EQ(fpOut.argb, fp.argb);
    EXPECT_FLOAT_EQ(fpOut.tolerance, fp.tolerance);
    EXPECT_EQ(fpOut.gapPx, fp.gapPx);
    EXPECT_EQ(fpOut.referenceAll, fp.referenceAll);

    ImportPayload imp;
    imp.layerId = 9;
    imp.insertIndex = 2;
    imp.mode = ES_IMPORT_EXTRACT_LINE;
    imp.assetPath = "assets/import_42.png";
    const auto iBytes = encodeImport(imp);
    ImportPayload impOut{};
    ASSERT_TRUE(decodeImport(iBytes, impOut));
    EXPECT_EQ(impOut.layerId, imp.layerId);
    EXPECT_EQ(impOut.insertIndex, imp.insertIndex);
    EXPECT_EQ(impOut.mode, imp.mode);
    EXPECT_EQ(impOut.assetPath, imp.assetPath);
}

// 1. Pipette et loupe sur des pixels connus (avec modes de fusion et papier).
TEST(EngineV2Test, PipetteAndLoupeWithBlendModesAndPaper) {
    test::TempDir dir;
    test::FakeBackend backend(0);
    const es_config cfg = makeCfg(256, 256);
    es_engine* e = es_engine_create(&cfg, &backend);
    ASSERT_NE(e, nullptr);
    ASSERT_EQ(es_gl_init(e), ES_OK);
    ASSERT_EQ(es_doc_open(e, dir.path().c_str()), ES_OK);

    // Papier personnalisé #F0E0D0.
    ASSERT_EQ(es_set_present_options(e, 0xFFF0E0D0u, 0.0f, 0, ES_GRID_NONE, 64.0f, 0x33000000u), ES_OK);

    // Calque 1 (bas) : remplissage uni (200, 100, 50) sur la moitié gauche via import.
    std::vector<std::uint8_t> img1(256u * 256u * 4u, 0u);
    for (int y = 0; y < 256; ++y) {
        for (int x = 0; x < 160; ++x) {
            const std::size_t idx = (static_cast<std::size_t>(y) * 256 + x) * 4u;
            img1[idx + 0u] = 200;
            img1[idx + 1u] = 100;
            img1[idx + 2u] = 50;
            img1[idx + 3u] = 255;
        }
    }
    const int lBase = es_import_image(e, img1.data(), 256, 256, ES_IMPORT_NORMAL);
    ASSERT_GT(lBase, 1);

    // Calque 2 (haut) : carré bleu (128, 255, 255) en mode Produit à 100% sur [40..120).
    std::vector<std::uint8_t> img2(256u * 256u * 4u, 0u);
    for (int y = 40; y < 120; ++y) {
        for (int x = 40; x < 120; ++x) {
            const std::size_t idx = (static_cast<std::size_t>(y) * 256 + x) * 4u;
            img2[idx + 0u] = 128;
            img2[idx + 1u] = 255;
            img2[idx + 2u] = 255;
            img2[idx + 3u] = 255;
        }
    }
    ASSERT_EQ(es_layer_set_active(e, lBase), ES_OK);
    const int lTop = es_import_image(e, img2.data(), 256, 256, ES_IMPORT_NORMAL);
    ASSERT_GT(lTop, lBase);
    ASSERT_EQ(es_layer_set_props(e, lTop, 1.0f, ES_BLEND_MULTIPLY, 1, 0, 0), ES_OK);

    // Zone papier vide en (200, 200).
    std::uint32_t cPaper = 0;
    ASSERT_EQ(es_pick_color(e, 200.5f, 200.5f, &cPaper), ES_OK);
    EXPECT_EQ(cPaper, 0xFFF0E0D0u);

    // Zone base seule en (20, 20) -> (200, 100, 50).
    std::uint32_t cBase = 0;
    ASSERT_EQ(es_pick_color(e, 20.5f, 20.5f, &cBase), ES_OK);
    EXPECT_EQ(cBase, 0xFFC86432u);

    // Zone Produit en (60, 60) -> (200 * 128 / 255 ≈ 100, 100, 50).
    std::uint32_t cMult = 0;
    ASSERT_EQ(es_pick_color(e, 60.5f, 60.5f, &cMult), ES_OK);
    EXPECT_EQ((cMult >> 24) & 0xFFu, 0xFFu);
    EXPECT_NEAR((cMult >> 16) & 0xFFu, 100, 1);
    EXPECT_EQ((cMult >> 8) & 0xFFu, 100u);
    EXPECT_EQ(cMult & 0xFFu, 50u);

    // Loupe chevauchant le bord gauche (x = -2, y = 18, w = 4, h = 4) :
    // x < 0 => workspaceColor (#262628), x >= 0 => (200, 100, 50).
    std::vector<std::uint8_t> patch(4u * 4u * 4u, 0u);
    ASSERT_EQ(es_read_composite_patch(e, -2, 18, 4, 4, patch.data()), ES_OK);
    EXPECT_EQ(patch[0], 0x26u);
    EXPECT_EQ(patch[1], 0x26u);
    EXPECT_EQ(patch[2], 0x28u);
    EXPECT_EQ(patch[3], 0xFFu);
    // Colonne px=2 (cx=0) => couleur de base.
    EXPECT_EQ(patch[2 * 4 + 0], 200u);
    EXPECT_EQ(patch[2 * 4 + 1], 100u);
    EXPECT_EQ(patch[2 * 4 + 2], 50u);
    EXPECT_EQ(patch[2 * 4 + 3], 255u);

    ASSERT_EQ(es_doc_close(e), ES_OK);
    es_engine_destroy(e);
}

// 2. Remplissage : cercle fermé, trou de 3 px (fermé par gap_px=4, pas par gap_px=1), tolérance, undo, rejeu.
TEST(EngineV2Test, FloodFillClosedGapClosingToleranceUndoAndReplay) {
    // A. Cercle fermé, annulation exacte et rejeu après arrêt brutal.
    {
        test::TempDir dir;
        std::vector<std::uint8_t> filledTile;
        {
            test::FakeBackend backend(0);
            const es_config cfg = makeCfg(256, 256);
            es_engine* e = es_engine_create(&cfg, &backend);
            ASSERT_NE(e, nullptr);
            ASSERT_EQ(es_gl_init(e), ES_OK);
            ASSERT_EQ(es_doc_open(e, dir.path().c_str()), ES_OK);

            // Importer un cercle noir fermé de rayon 50 centré en (128, 128).
            std::vector<std::uint8_t> circle(256u * 256u * 4u, 0u);
            drawPixelCircle(circle, 256, 256, 128, 128, 50, 3, 0, 0, 0, 255);
            const int lid = es_import_image(e, circle.data(), 256, 256, ES_IMPORT_NORMAL);
            ASSERT_GT(lid, 1);
            ASSERT_EQ(es_layer_set_active(e, lid), ES_OK);
            const auto beforeTile = backend.readActiveTile(0, 0);

            ASSERT_EQ(es_fill(e, 128.0f, 128.0f, 0xFF33AA44u, 0.1f, 0, 0), ES_OK);
            // Intérieur rempli, extérieur intact.
            EXPECT_EQ(backend.readActivePixel(128, 128), (std::array<std::uint8_t, 4>{0x33, 0xAA, 0x44, 255}));
            EXPECT_EQ(backend.readActivePixel(20, 20), (std::array<std::uint8_t, 4>{0, 0, 0, 0}));

            // Annulation exacte.
            EXPECT_EQ(es_undo(e), 1);
            EXPECT_EQ(fnv1a(backend.readActiveTile(0, 0)), fnv1a(beforeTile));

            // Rétablir puis arrêt brutal pour tester le rejeu de FILL.
            EXPECT_EQ(es_redo(e), 1);
            filledTile = backend.readActiveTile(0, 0);
            es_engine_destroy(e);
        }

        test::FakeBackend backendReplay(0);
        const es_config cfg = makeCfg(256, 256);
        es_engine* e2 = es_engine_create(&cfg, &backendReplay);
        ASSERT_EQ(es_gl_init(e2), ES_OK);
        ASSERT_EQ(es_doc_open(e2, dir.path().c_str()), ES_OK);
        EXPECT_EQ(fnv1a(backendReplay.readActiveTile(0, 0)), fnv1a(filledTile));
        ASSERT_EQ(es_doc_close(e2), ES_OK);
        es_engine_destroy(e2);
    }

    // B. Cercle avec un trou de 3 px : gap_px=1 fuit, gap_px=4 ferme le trou et sans liseré.
    {
        test::TempDir dir;
        test::FakeBackend backend(0);
        const es_config cfg = makeCfg(256, 256);
        es_engine* e = es_engine_create(&cfg, &backend);
        ASSERT_EQ(es_gl_init(e), ES_OK);
        ASSERT_EQ(es_doc_open(e, dir.path().c_str()), ES_OK);

        // Cercle centré en (128, 128), rayon 40, épaisseur 3, avec un trou de 3 px en haut (x = 127..129).
        std::vector<std::uint8_t> gapped(256u * 256u * 4u, 0u);
        drawPixelCircle(gapped, 256, 256, 128, 128, 40, 3, 0, 0, 0, 255, 127, 129, 100);
        const int lid = es_import_image(e, gapped.data(), 256, 256, ES_IMPORT_NORMAL);
        ASSERT_EQ(es_layer_set_active(e, lid), ES_OK);

        // gap_px = 1 : la diffusion s'échappe à l'extérieur (20, 20).
        ASSERT_EQ(es_fill(e, 128.0f, 128.0f, 0xFFFF0000u, 0.05f, 1, 0), ES_OK);
        EXPECT_EQ(backend.readActivePixel(20, 20), (std::array<std::uint8_t, 4>{255, 0, 0, 255}));

        // Annuler pour retrouver le cercle vierge.
        EXPECT_EQ(es_undo(e), 1);
        ASSERT_EQ(backend.readActivePixel(20, 20)[3], 0u);

        // gap_px = 4 : le trou de 3 px est fermé, l'intérieur est rempli sans liseré près du bord.
        ASSERT_EQ(es_fill(e, 128.0f, 128.0f, 0xFF0000FFu, 0.05f, 4, 0), ES_OK);
        EXPECT_EQ(backend.readActivePixel(128, 128), (std::array<std::uint8_t, 4>{0, 0, 255, 255}));
        EXPECT_EQ(backend.readActivePixel(128, 92), (std::array<std::uint8_t, 4>{0, 0, 255, 255}));
        EXPECT_EQ(backend.readActivePixel(20, 20), (std::array<std::uint8_t, 4>{0, 0, 0, 0}));

        ASSERT_EQ(es_doc_close(e), ES_OK);
        es_engine_destroy(e);
    }

    // C. Tolérance sur dégradé / écart de couleur.
    {
        test::TempDir dir;
        test::FakeBackend backend(0);
        const es_config cfg = makeCfg(256, 256);
        es_engine* e = es_engine_create(&cfg, &backend);
        ASSERT_EQ(es_gl_init(e), ES_OK);
        ASSERT_EQ(es_doc_open(e, dir.path().c_str()), ES_OK);

        std::vector<std::uint8_t> img(256u * 256u * 4u, 0u);
        for (int y = 0; y < 256; ++y) {
            for (int x = 0; x < 256; ++x) {
                const std::size_t idx = (static_cast<std::size_t>(y) * 256 + x) * 4u;
                // Moitié gauche : gris 100 ; moitié droite : gris 140 (écart 40/255 ≈ 0,157).
                const std::uint8_t v = (x < 128) ? 100u : 140u;
                img[idx + 0u] = v;
                img[idx + 1u] = v;
                img[idx + 2u] = v;
                img[idx + 3u] = 255u;
            }
        }
        const int lid = es_import_image(e, img.data(), 256, 256, ES_IMPORT_NORMAL);
        ASSERT_EQ(es_layer_set_active(e, lid), ES_OK);

        // Tolérance 0.05 (< 0.157) : seul le côté gauche est rempli.
        ASSERT_EQ(es_fill(e, 50.0f, 50.0f, 0xFF102030u, 0.05f, 0, 0), ES_OK);
        EXPECT_EQ(backend.readActivePixel(50, 50), (std::array<std::uint8_t, 4>{0x10, 0x20, 0x30, 255}));
        EXPECT_EQ(backend.readActivePixel(200, 50), (std::array<std::uint8_t, 4>{140, 140, 140, 255}));

        EXPECT_EQ(es_undo(e), 1);

        // Tolérance 0.25 (> 0.157) : les deux côtés sont remplis.
        ASSERT_EQ(es_fill(e, 50.0f, 50.0f, 0xFF102030u, 0.25f, 0, 0), ES_OK);
        EXPECT_EQ(backend.readActivePixel(200, 50), (std::array<std::uint8_t, 4>{0x10, 0x20, 0x30, 255}));

        ASSERT_EQ(es_doc_close(e), ES_OK);
        es_engine_destroy(e);
    }

    // D. Verrou alpha et référence composée (reference_all = 1).
    {
        test::TempDir dir;
        test::FakeBackend backend(0);
        const es_config cfg = makeCfg(256, 256);
        es_engine* e = es_engine_create(&cfg, &backend);
        ASSERT_EQ(es_gl_init(e), ES_OK);
        ASSERT_EQ(es_doc_open(e, dir.path().c_str()), ES_OK);

        // Calque 1 (bas, couleur) : actif.
        // Calque 2 (haut, encrage) : cercle fermé noir.
        std::vector<std::uint8_t> circle(256u * 256u * 4u, 0u);
        drawPixelCircle(circle, 256, 256, 128, 128, 45, 3, 0, 0, 0, 255);
        const int inkLayer = es_import_image(e, circle.data(), 256, 256, ES_IMPORT_NORMAL);
        ASSERT_GT(inkLayer, 1);

        // Remplissage sur le calque 1 avec référence composée (reference_all = 1).
        ASSERT_EQ(es_fill(e, 128.0f, 128.0f, 0xFFDD4422u, 0.1f, 0, 1), ES_OK);
        EXPECT_EQ(backend.readActivePixel(128, 128), (std::array<std::uint8_t, 4>{0xDD, 0x44, 0x22, 255}));
        EXPECT_EQ(backend.readActivePixel(20, 20), (std::array<std::uint8_t, 4>{0, 0, 0, 0}));

        // Avec alpha_lock=1 sur le calque 1, remplir l'extérieur transparent ne dépose rien,
        // et remplir l'intérieur recolorie uniquement les pixels déjà opaques.
        ASSERT_EQ(es_layer_set_props(e, 1, 1.0f, ES_BLEND_NORMAL, 1, 1, 0), ES_OK);
        ASSERT_EQ(es_fill(e, 20.0f, 20.0f, 0xFF00FF00u, 0.0f, 0, 0), ES_OK);
        EXPECT_EQ(backend.readActivePixel(20, 20)[3], 0u);
        ASSERT_EQ(es_fill(e, 128.0f, 128.0f, 0xFF2288EEu, 0.0f, 0, 0), ES_OK);
        EXPECT_EQ(backend.readActivePixel(128, 128), (std::array<std::uint8_t, 4>{0x22, 0x88, 0xEE, 255}));

        ASSERT_EQ(es_doc_close(e), ES_OK);
        es_engine_destroy(e);
    }
}

// 3. Extraction du trait sur une image synthétique (fond clair -> transparent).
TEST(EngineV2Test, ImportExtractLineConvertsLightBackgroundToTransparentAndReplays) {
    test::TempDir dir;
    std::vector<std::uint8_t> liveTile;
    int importedId = 0;
    {
        test::FakeBackend backend(0);
        const es_config cfg = makeCfg(256, 256);
        es_engine* e = es_engine_create(&cfg, &backend);
        ASSERT_EQ(es_gl_init(e), ES_OK);
        ASSERT_EQ(es_doc_open(e, dir.path().c_str()), ES_OK);

        // Image 128×128 : fond papier clair (245, 240, 230) et trait bleu foncé (20, 30, 80) au centre.
        std::vector<std::uint8_t> sketch(128u * 128u * 4u);
        for (int y = 0; y < 128; ++y) {
            for (int x = 0; x < 128; ++x) {
                const std::size_t idx = (static_cast<std::size_t>(y) * 128 + x) * 4u;
                if (x >= 48 && x < 80 && y >= 48 && y < 80) {
                    sketch[idx + 0u] = 20;
                    sketch[idx + 1u] = 30;
                    sketch[idx + 2u] = 80;
                    sketch[idx + 3u] = 255;
                } else {
                    sketch[idx + 0u] = 245;
                    sketch[idx + 1u] = 240;
                    sketch[idx + 2u] = 230;
                    sketch[idx + 3u] = 255;
                }
            }
        }

        importedId = es_import_image(e, sketch.data(), 128, 128, ES_IMPORT_EXTRACT_LINE);
        ASSERT_GT(importedId, 1);
        ASSERT_EQ(es_layer_set_active(e, importedId), ES_OK);

        // Le fond clair devient transparent.
        EXPECT_EQ(backend.readActivePixel(20, 20)[3], 0u);
        // Le trait au centre (128, 128) est opaque/semi-opaque et conserve sa dominante bleue assombrie.
        const auto linePx = backend.readActivePixel(128, 128);
        EXPECT_GT(linePx[3], 200u);
        EXPECT_GT(linePx[2], linePx[0]);

        liveTile = backend.readActiveTile(0, 0);
        // Arrêt brutal : le rejeu lit l'asset PNG depuis assets/.
        es_engine_destroy(e);
    }

    test::FakeBackend backendReplay(0);
    const es_config cfg = makeCfg(256, 256);
    es_engine* e2 = es_engine_create(&cfg, &backendReplay);
    ASSERT_EQ(es_gl_init(e2), ES_OK);
    ASSERT_EQ(es_doc_open(e2, dir.path().c_str()), ES_OK);
    ASSERT_EQ(es_layer_set_active(e2, importedId), ES_OK);
    EXPECT_EQ(fnv1a(backendReplay.readActiveTile(0, 0)), fnv1a(liveTile));
    ASSERT_EQ(es_doc_close(e2), ES_OK);
    es_engine_destroy(e2);
}

// 4. Export ORA -> es_import_document -> mêmes pixels + réduction et avertissements.
TEST(EngineV2Test, ExportOraThenImportDocumentPreservesPixelsAndDownscalesWithWarnings) {
    test::TempDir srcDir;
    test::TempDir exportDir;
    test::TempDir importDir;
    test::TempDir smallImportDir;

    test::FakeBackend backend(0);
    const es_config cfg = makeCfg(320, 280);
    es_engine* e = es_engine_create(&cfg, &backend);
    ASSERT_EQ(es_gl_init(e), ES_OK);
    ASSERT_EQ(es_doc_open(e, srcDir.path().c_str()), ES_OK);

    // Calque 1 : fond opaque crème, trait rouge.
    ASSERT_EQ(es_layer_set_name(e, 1, "Base"), ES_OK);
    ASSERT_EQ(es_fill(e, 10.0f, 10.0f, 0xFFF0E6D2u, 0.0f, 0, 0), ES_OK);
    drawLineStroke(e, ES_BRUSH_MARKER, 40.0f, 40.0f, 200.0f, 40.0f, 0xFFCC2211u, 10.0f, 1.0f, 1u, 0.0);

    // Calque 2 : Multiply à 75%.
    const int l2 = es_layer_add(e, 1);
    ASSERT_GT(l2, 1);
    ASSERT_EQ(es_layer_set_name(e, l2, "Ombre"), ES_OK);
    ASSERT_EQ(es_layer_set_active(e, l2), ES_OK);
    drawLineStroke(e, ES_BRUSH_MARKER, 80.0f, 20.0f, 80.0f, 200.0f, 0xFF3388CCu, 12.0f, 1.0f, 2u, 100.0);
    ASSERT_EQ(es_layer_set_props(e, l2, 0.75f, ES_BLEND_MULTIPLY, 1, 0, 0), ES_OK);

    std::uint32_t expectedCenter = 0;
    std::uint32_t expectedCorner = 0;
    ASSERT_EQ(es_pick_color(e, 80.5f, 40.5f, &expectedCenter), ES_OK);
    ASSERT_EQ(es_pick_color(e, 10.5f, 10.5f, &expectedCorner), ES_OK);

    const std::string oraPath = exportDir.file("doc.ora");
    ASSERT_EQ(es_export_ora(e, oraPath.c_str()), ES_OK);
    ASSERT_EQ(es_doc_close(e), ES_OK);
    es_engine_destroy(e);

    // Import à taille réelle.
    char warnings[1024]{};
    ASSERT_EQ(es_import_document(oraPath.c_str(), importDir.path().c_str(), 1024, warnings, sizeof(warnings)), ES_OK);
    EXPECT_EQ(warnings[0], '\0');

    test::FakeBackend backendImp(0);
    es_engine* eImp = es_engine_create(&cfg, &backendImp);
    ASSERT_EQ(es_gl_init(eImp), ES_OK);
    ASSERT_EQ(es_doc_open(eImp, importDir.path().c_str()), ES_OK);
    EXPECT_EQ(es_layer_count(eImp), 2);
    es_layer_info info{};
    ASSERT_EQ(es_layer_get(eImp, 1, &info), ES_OK);
    EXPECT_STREQ(info.name, "Ombre");
    EXPECT_EQ(info.blend_mode, ES_BLEND_MULTIPLY);
    EXPECT_NEAR(info.opacity, 0.75f, 1e-3f);

    std::uint32_t actualCenter = 0;
    std::uint32_t actualCorner = 0;
    ASSERT_EQ(es_pick_color(eImp, 80.5f, 40.5f, &actualCenter), ES_OK);
    ASSERT_EQ(es_pick_color(eImp, 10.5f, 10.5f, &actualCorner), ES_OK);
    EXPECT_EQ(actualCenter, expectedCenter);
    EXPECT_EQ(actualCorner, expectedCorner);

    ASSERT_EQ(es_doc_close(eImp), ES_OK);
    es_engine_destroy(eImp);

    // Import réduit (canvas_max_side = 160 < 320) : génère un avertissement et crée un document 160×140.
    char smallWarnings[1024]{};
    ASSERT_EQ(es_import_document(oraPath.c_str(), smallImportDir.path().c_str(), 160,
                                 smallWarnings, sizeof(smallWarnings)), ES_OK);
    EXPECT_NE(std::string(smallWarnings).find("160x140"), std::string::npos);

    DocState smallState;
    ASSERT_EQ(loadDocState(smallImportDir.path(), smallState), DocStatus::Ok);
    EXPECT_EQ(smallState.canvas_width, 160u);
    EXPECT_EQ(smallState.canvas_height, 140u);

    // Export ORA d'un calque écrêté (aplatissement de l'écrêtage dans le calque) -> import -> mêmes pixels.
    {
        test::TempDir clipSrcDir, clipOutDir, clipImpDir;
        test::FakeBackend bClip(0);
        const es_config cCfg = makeCfg(256, 256);
        es_engine* ec = es_engine_create(&cCfg, &bClip);
        ASSERT_EQ(es_gl_init(ec), ES_OK);
        ASSERT_EQ(es_doc_open(ec, clipSrcDir.path().c_str()), ES_OK);

        // Calque 1 (base) : rectangle rouge [40..100).
        std::vector<std::uint8_t> baseImg(256u * 256u * 4u, 0u);
        for (int y = 40; y < 100; ++y) {
            for (int x = 40; x < 100; ++x) {
                const std::size_t idx = (static_cast<std::size_t>(y) * 256 + x) * 4u;
                baseImg[idx + 0u] = 255;
                baseImg[idx + 3u] = 255;
            }
        }
        const int bId = es_import_image(ec, baseImg.data(), 256, 256, ES_IMPORT_NORMAL);
        ASSERT_GT(bId, 1);

        // Calque 2 (écrêté sur bId) : rectangle vert [40..180).
        std::vector<std::uint8_t> topImg(256u * 256u * 4u, 0u);
        for (int y = 40; y < 100; ++y) {
            for (int x = 40; x < 180; ++x) {
                const std::size_t idx = (static_cast<std::size_t>(y) * 256 + x) * 4u;
                topImg[idx + 1u] = 255;
                topImg[idx + 3u] = 255;
            }
        }
        ASSERT_EQ(es_layer_set_active(ec, bId), ES_OK);
        const int tId = es_import_image(ec, topImg.data(), 256, 256, ES_IMPORT_NORMAL);
        ASSERT_GT(tId, bId);
        ASSERT_EQ(es_layer_set_props(ec, tId, 1.0f, ES_BLEND_NORMAL, 1, 0, 1), ES_OK);

        const std::string clipOra = clipOutDir.file("clipped.ora");
        ASSERT_EQ(es_export_ora(ec, clipOra.c_str()), ES_OK);
        ASSERT_EQ(es_doc_close(ec), ES_OK);
        es_engine_destroy(ec);

        ASSERT_EQ(es_import_document(clipOra.c_str(), clipImpDir.path().c_str(), 512, nullptr, 0), ES_OK);
        test::FakeBackend bClipImp(0);
        es_engine* ec2 = es_engine_create(&cCfg, &bClipImp);
        ASSERT_EQ(es_gl_init(ec2), ES_OK);
        ASSERT_EQ(es_doc_open(ec2, clipImpDir.path().c_str()), ES_OK);
        std::uint32_t inside = 0, outside = 0;
        ASSERT_EQ(es_pick_color(ec2, 60.5f, 60.5f, &inside), ES_OK);
        ASSERT_EQ(es_pick_color(ec2, 150.5f, 60.5f, &outside), ES_OK);
        EXPECT_EQ(inside, 0xFF00FF00u);
        EXPECT_EQ(outside, 0xFFF7F4EEu);
        ASSERT_EQ(es_doc_close(ec2), ES_OK);
        es_engine_destroy(ec2);
    }

    // Import PSD (via make_psd_fixture.py).
    if (std::system("python3 --version >/dev/null 2>&1") == 0) {
        test::TempDir psdFixtureDir;
        test::TempDir psdDocDir;
        const std::string cmd = "python3 -I \"" + formatsScriptPath("make_psd_fixture.py") + "\" \"" +
                                psdFixtureDir.path() + "\"";
        ASSERT_EQ(std::system(cmd.c_str()), 0);
        char psdWarn[1024]{};
        ASSERT_EQ(es_import_document(psdFixtureDir.file("two_layers.psd").c_str(),
                                     psdDocDir.path().c_str(), 512, psdWarn, sizeof(psdWarn)), ES_OK);
        EXPECT_EQ(psdWarn[0], '\0');

        DocState psdState;
        ASSERT_EQ(loadDocState(psdDocDir.path(), psdState), DocStatus::Ok);
        EXPECT_EQ(psdState.canvas_width, 64u);
        EXPECT_EQ(psdState.canvas_height, 48u);
        ASSERT_EQ(psdState.layers.size(), 2u);
        EXPECT_TRUE(std::any_of(psdState.layers.begin(), psdState.layers.end(), [](const LayerState& layer) {
            return (layer.group_flags & kNodeFlagHasMask) != 0;
        }));
    }
}

// 5. PNG, JPEG et ORA produits par es_export_* vérifiés avec verify_with_pillow.py.
TEST(EngineV2Test, ExportPngJpgOraVerifiedWithPillow) {
    if (std::system("python3 -c \"import PIL\" >/dev/null 2>&1") != 0) {
        GTEST_SKIP() << "python3 ou Pillow indisponible";
    }

    test::TempDir outDir;
    const std::string pngPath = outDir.file("out.png");
    const std::string jpgPath = outDir.file("out.jpg");
    const std::string oraPath = outDir.file("out.ora");

    // A. Scène 300×270 pour PNG et JPEG.
    {
        test::TempDir docDir;
        test::FakeBackend backend(0);
        const es_config cfg = makeCfg(300, 270);
        es_engine* e = es_engine_create(&cfg, &backend);
        ASSERT_EQ(es_gl_init(e), ES_OK);
        ASSERT_EQ(es_doc_open(e, docDir.path().c_str()), ES_OK);

        std::vector<std::uint8_t> img(300u * 270u * 4u, 0u);
        for (int y = 0; y < 270; ++y) {
            for (int x = 0; x < 300; ++x) {
                const std::size_t idx = (static_cast<std::size_t>(y) * 300 + x) * 4u;
                if (x >= 20 && x < 80 && y >= 20 && y < 80) {
                    img[idx + 0u] = 220;
                    img[idx + 1u] = 40;
                    img[idx + 2u] = 30;
                    img[idx + 3u] = 255;
                } else if (x >= 120 && x < 200 && y >= 120 && y < 200) {
                    img[idx + 0u] = 20;
                    img[idx + 1u] = 40;
                    img[idx + 2u] = 220;
                    img[idx + 3u] = 128;
                }
            }
        }
        ASSERT_GT(es_import_image(e, img.data(), 300, 270, ES_IMPORT_NORMAL), 1);
        ASSERT_EQ(es_export_png(e, pngPath.c_str(), 0), ES_OK);
        ASSERT_EQ(es_export_jpg(e, jpgPath.c_str(), 92), ES_OK);
        ASSERT_EQ(es_doc_close(e), ES_OK);
        es_engine_destroy(e);
    }

    // B. Scène 320×280 à 2 calques pour ORA.
    {
        test::TempDir docDir;
        test::FakeBackend backend(0);
        const es_config cfg = makeCfg(320, 280);
        es_engine* e = es_engine_create(&cfg, &backend);
        ASSERT_EQ(es_gl_init(e), ES_OK);
        ASSERT_EQ(es_doc_open(e, docDir.path().c_str()), ES_OK);

        ASSERT_EQ(es_layer_set_name(e, 1, "Papier"), ES_OK);
        ASSERT_EQ(es_fill(e, 10.0f, 10.0f, 0xFFF0E6D2u, 0.0f, 0, 0), ES_OK);

        std::vector<std::uint8_t> wash(320u * 280u * 4u, 0u);
        for (int y = 30; y < 180; ++y) {
            for (int x = 30; x < 180; ++x) {
                const std::size_t idx = (static_cast<std::size_t>(y) * 320 + x) * 4u;
                wash[idx + 0u] = 100;
                wash[idx + 1u] = 150;
                wash[idx + 2u] = 200;
                wash[idx + 3u] = 255;
            }
        }
        const int l2 = es_import_image(e, wash.data(), 320, 280, ES_IMPORT_NORMAL);
        ASSERT_GT(l2, 1);
        ASSERT_EQ(es_layer_set_name(e, l2, "Lavis"), ES_OK);
        ASSERT_EQ(es_layer_set_props(e, l2, 0.75f, ES_BLEND_MULTIPLY, 1, 0, 0), ES_OK);
        ASSERT_EQ(es_export_ora(e, oraPath.c_str()), ES_OK);
        ASSERT_EQ(es_doc_close(e), ES_OK);
        es_engine_destroy(e);
    }

    const std::string cmd = "python3 -I \"" + formatsScriptPath("verify_with_pillow.py") + "\" \"" +
                            pngPath + "\" \"" + jpgPath + "\" \"" + oraPath + "\"";
    EXPECT_EQ(std::system(cmd.c_str()), 0);
}

// 6. es_export_band cohérent avec es_render_thumbnail.
TEST(EngineV2Test, ExportBandMatchesRenderThumbnail) {
    test::TempDir dir;
    test::FakeBackend backend(0);
    const es_config cfg = makeCfg(512, 256);
    es_engine* e = es_engine_create(&cfg, &backend);
    ASSERT_EQ(es_gl_init(e), ES_OK);
    ASSERT_EQ(es_doc_open(e, dir.path().c_str()), ES_OK);

    drawLineStroke(e, ES_BRUSH_MARKER, 20.0f, 30.0f, 480.0f, 220.0f, 0xFFCC3311u, 14.0f, 1.0f, 1u, 0.0);
    const int l2 = es_layer_add(e, 1);
    ASSERT_EQ(es_layer_set_active(e, l2), ES_OK);
    drawLineStroke(e, ES_BRUSH_MARKER, 480.0f, 30.0f, 20.0f, 220.0f, 0xFF1166CCu, 14.0f, 0.8f, 2u, 150.0);

    std::vector<std::uint8_t> thumb(128u * 128u * 4u, 0u);
    int tw = 0, th = 0;
    ASSERT_EQ(es_render_thumbnail(e, 128, thumb.data(), &tw, &th), ES_OK);
    ASSERT_EQ(tw, 128);
    ASSERT_EQ(th, 64);

    // Exporter en 2 bandes de 32 lignes à l'échelle 128/512 = 0.25.
    std::vector<std::uint8_t> stitched(static_cast<std::size_t>(tw) * th * 4u, 0u);
    ASSERT_EQ(es_export_band(e, 0.25f, 0, 32, stitched.data()), ES_OK);
    ASSERT_EQ(es_export_band(e, 0.25f, 32, 32, stitched.data() + 32u * tw * 4u), ES_OK);

    EXPECT_EQ(std::memcmp(thumb.data(), stitched.data(), static_cast<std::size_t>(tw) * th * 4u), 0);

    // La miniature par tranches (budget nul : une tuile par appel) donne la même image.
    std::vector<std::uint8_t> stepped(stitched.size(), 0u);
    int rc = es_thumbnail_step(e, 128, 1, 0, stepped.data(), &tw, &th);
    int calls = 1;
    for (; rc == 1; ++calls) {
        rc = es_thumbnail_step(e, 128, 0, 0, stepped.data(), &tw, &th);
    }
    ASSERT_EQ(rc, ES_OK);
    EXPECT_EQ(calls, 2);   // 512 × 256 : deux tuiles
    EXPECT_EQ(std::memcmp(thumb.data(), stepped.data(), stepped.size()), 0);
    // Sans reprise à zéro après une image finie, rien à poursuivre.
    EXPECT_EQ(es_thumbnail_step(e, 128, 0, 0, stepped.data(), &tw, &th), ES_ERR_STATE);

    ASSERT_EQ(es_doc_close(e), ES_OK);
    es_engine_destroy(e);
}

// La miniature en direct n'attend jamais le GPU : elle est différée jusqu'à ce que le travail de fond ait tout rangé.
TEST(EngineV2Test, ThumbnailStepDefersWhileReadbacksArePending) {
    test::TempDir dir;
    test::FakeBackend backend(1000);
    const es_config cfg = makeCfg(512, 256);
    es_engine* e = es_engine_create(&cfg, &backend);
    ASSERT_EQ(es_gl_init(e), ES_OK);
    ASSERT_EQ(es_doc_open(e, dir.path().c_str()), ES_OK);
    drawLineStroke(e, ES_BRUSH_MARKER, 20.0f, 30.0f, 480.0f, 220.0f, 0xFFCC3311u, 14.0f, 1.0f, 1u, 0.0);

    std::vector<std::uint8_t> out(128u * 128u * 4u, 0u);
    int tw = 0, th = 0;
    EXPECT_EQ(es_thumbnail_step(e, 128, 1, 1000000, out.data(), &tw, &th), ES_ERR_STATE);

    backend.setReadbackLatency(0);
    int rc = ES_ERR_STATE;
    for (int i = 0; i < 2000 && rc != ES_OK; ++i) {
        es_idle(e, 100000);
        rc = es_thumbnail_step(e, 128, 1, 1000000, out.data(), &tw, &th);
    }
    ASSERT_EQ(rc, ES_OK);
    std::vector<std::uint8_t> full(out.size(), 0u);
    ASSERT_EQ(es_render_thumbnail(e, 128, full.data(), &tw, &th), ES_OK);
    EXPECT_EQ(std::memcmp(full.data(), out.data(), static_cast<std::size_t>(tw) * th * 4u), 0);

    ASSERT_EQ(es_doc_close(e), ES_OK);
    es_engine_destroy(e);
}

// Une reprise avec un côté plus petit écrirait l'image du côté de départ dans le tampon réduit : refusée.
TEST(EngineV2Test, ThumbnailStepRefusesAnotherSizeWithoutRestart) {
    test::TempDir dir;
    test::FakeBackend backend(0);
    const es_config cfg = makeCfg(512, 512);
    es_engine* e = es_engine_create(&cfg, &backend);
    ASSERT_EQ(es_gl_init(e), ES_OK);
    ASSERT_EQ(es_doc_open(e, dir.path().c_str()), ES_OK);

    // Tampon témoin à la taille du côté de départ : un débordement du côté réduit se lit sans corrompre la mémoire.
    std::vector<std::uint8_t> out(192u * 192u * 4u, 0xABu);
    int tw = 0, th = 0;
    ASSERT_EQ(es_thumbnail_step(e, 192, 1, 0, out.data(), &tw, &th), 1);
    int rc = 1;
    while (rc == 1) {
        rc = es_thumbnail_step(e, 96, 0, 0, out.data(), &tw, &th);
    }
    EXPECT_EQ(rc, ES_ERR_STATE);
    EXPECT_TRUE(std::all_of(out.begin(), out.end(), [](std::uint8_t v) { return v == 0xABu; }));

    ASSERT_EQ(es_doc_close(e), ES_OK);
    es_engine_destroy(e);
}

TEST(EngineV2Test, LinkedRasterReferencesPersistAndResolveToTheOriginal) {
    test::TempDir dir;
    test::FakeBackend backend(0);
    esquisse::Engine engine(makeCfg(256, 256), &backend);
    ASSERT_EQ(engine.openDocument(dir.path().c_str()), ES_OK);
    ASSERT_EQ(engine.addLinkedRasterLayer(42, 1), ES_ERR_ARGUMENT);
    const int linked = engine.addLinkedRasterLayer(1, 1);
    ASSERT_GT(linked, 1);
    const int secondLink = engine.addLinkedRasterLayer(linked, 2);
    ASSERT_GT(secondLink, linked);
    EXPECT_EQ(engine.linkedRasterSource(secondLink), 1);
    EXPECT_EQ(engine.mergeLayerDown(linked), ES_ERR_STATE);
    const int group = engine.groupAdd(0, 0);
    ASSERT_GT(group, 0);
    ASSERT_EQ(engine.reparentLayer(1, group, 0), ES_OK);
    EXPECT_EQ(engine.removeGroup(group), ES_ERR_STATE);
    EXPECT_EQ(engine.flattenGroup(group), ES_ERR_STATE);
    EXPECT_EQ(engine.removeLayer(1), ES_ERR_STATE);
    ASSERT_EQ(engine.closeDocument(), ES_OK);
    ASSERT_EQ(engine.openDocument(dir.path().c_str()), ES_OK);
    EXPECT_EQ(engine.linkedRasterSource(linked), 1);
    EXPECT_EQ(engine.linkedRasterSource(secondLink), 1);
    ASSERT_EQ(engine.closeDocument(), ES_OK);
}

void expectNoDanglingLink(const esquisse::Engine& engine) {
    for (const auto& layer : engine.layers()) {
        if (layer.linked_raster_id == 0) continue;
        EXPECT_TRUE(std::any_of(engine.layers().begin(), engine.layers().end(), [&](const auto& other) {
            return other.id == layer.linked_raster_id;
        })) << "calque " << layer.id << " lié à un calque absent";
    }
}

TEST(EngineV2Test, CreatingALinkIsUndoable) {
    test::TempDir notebook;
    const auto sourceDir = notebook.file("source");
    const auto dir = notebook.file("target");
    std::filesystem::create_directory(sourceDir);
    std::filesystem::create_directory(dir);
    test::FakeBackend backend(0);
    esquisse::Engine engine(makeCfg(256, 256), &backend);
    ASSERT_EQ(engine.openDocument(sourceDir.c_str()), ES_OK);
    ASSERT_EQ(engine.closeDocument(), ES_OK);
    ASSERT_EQ(engine.openDocument(dir.c_str()), ES_OK);
    const int linked = engine.addLinkedRasterLayer(1, 1);
    ASSERT_GT(linked, 0);
    EXPECT_EQ(engine.undo(), 1);
    EXPECT_EQ(engine.layerCount(), 1);
    EXPECT_EQ(engine.redo(), 1);
    EXPECT_EQ(engine.linkedRasterSource(linked), 1);
    const int external = engine.addSheetRasterLink("source", 1, 2);
    ASSERT_GT(external, 0);
    EXPECT_EQ(engine.undo(), 1);
    EXPECT_EQ(engine.layerCount(), 2);
    EXPECT_EQ(engine.redo(), 1);
    std::string sheet;
    bool readable = false;
    EXPECT_EQ(engine.sheetRasterLink(external, sheet, readable), 1);
    // Annuler ne retire jamais le dernier calque.
    ASSERT_EQ(engine.removeLayer(linked), ES_OK);
    ASSERT_EQ(engine.removeLayer(1), ES_OK);
    EXPECT_EQ(engine.undo(), 1);
    EXPECT_EQ(engine.layerCount(), 1);
    EXPECT_EQ(engine.redo(), 0);
    ASSERT_EQ(engine.closeDocument(), ES_OK);
}

TEST(EngineV2Test, UndoingTheSourceCreationNeverLeavesADanglingLink) {
    test::TempDir dir;
    test::FakeBackend backend(0);
    esquisse::Engine engine(makeCfg(256, 256), &backend);
    ASSERT_EQ(engine.openDocument(dir.path().c_str()), ES_OK);
    const std::uint8_t pixel[] = {255, 0, 0, 255};
    const int source = engine.importImage(pixel, 1, 1, ES_IMPORT_NORMAL, 5, 6);
    ASSERT_GT(source, 0);
    ASSERT_GT(engine.addLinkedRasterLayer(source, 2), 0);
    while (engine.undo() == 1) expectNoDanglingLink(engine);
    while (engine.redo() == 1) expectNoDanglingLink(engine);
    while (engine.undo() == 1) expectNoDanglingLink(engine);
    ASSERT_EQ(engine.closeDocument(), ES_OK);
    ASSERT_EQ(engine.openDocument(dir.path().c_str()), ES_OK);
    ASSERT_EQ(engine.closeDocument(), ES_OK);
}

TEST(EngineV2Test, RemovingASourceScrubsItsLinksFromTheHistory) {
    test::TempDir dir;
    test::FakeBackend backend(0);
    esquisse::Engine engine(makeCfg(256, 256), &backend);
    ASSERT_EQ(engine.openDocument(dir.path().c_str()), ES_OK);
    const int source = engine.addLayer(1);
    const int linked = engine.addLinkedRasterLayer(source, 2);
    const int group = engine.groupAdd(0, 0);
    ASSERT_EQ(engine.reparentLayer(linked, group, 0), ES_OK);
    ASSERT_EQ(engine.removeGroup(group), ES_OK);
    ASSERT_EQ(engine.removeLayer(source), ES_OK);
    while (engine.undo() == 1) expectNoDanglingLink(engine);
    while (engine.redo() == 1) expectNoDanglingLink(engine);
    ASSERT_EQ(engine.closeDocument(), ES_OK);
    ASSERT_EQ(engine.openDocument(dir.path().c_str()), ES_OK);

    // Même chose pour un lien annulé, dont la source est ensuite supprimée.
    const int other = engine.addLayer(1);
    ASSERT_GT(engine.addLinkedRasterLayer(other, 2), 0);
    ASSERT_EQ(engine.undo(), 1);
    ASSERT_EQ(engine.removeLayer(other), ES_OK);
    EXPECT_EQ(engine.redo(), 0);
    expectNoDanglingLink(engine);
    ASSERT_EQ(engine.closeDocument(), ES_OK);
}

TEST(EngineV2Test, UndoingADetachedLinkKeepsItsPixelsAndSurvivesACrash) {
    test::TempDir root;
    const auto dir = root.file("doc");
    const auto copy = root.file("crash");
    std::filesystem::create_directory(dir);
    test::FakeBackend backend(0);
    esquisse::Engine engine(makeCfg(256, 256), &backend);
    ASSERT_EQ(engine.openDocument(dir.c_str()), ES_OK);
    ASSERT_EQ(engine.fill(15.f, 15.f, 0xFFFF0000u, 0.f, 0, false), ES_OK);
    ASSERT_EQ(engine.checkpoint(), ES_OK);
    const int linked = engine.addLinkedRasterLayer(1, 1);
    ASSERT_EQ(engine.detachLinkedRasterLayer(linked), ES_OK);
    ASSERT_EQ(engine.undo(), 1);
    EXPECT_EQ(engine.layerCount(), 1);
    ASSERT_EQ(engine.redo(), 1);
    ASSERT_EQ(engine.setLayerVisibility({{1, false}}), ES_OK);
    std::array<std::uint8_t, 256 * 4> row{};
    ASSERT_EQ(engine.exportBand(1.f, 15, 1, row.data()), ES_OK);
    EXPECT_EQ(row[15 * 4], 255);
    ASSERT_EQ(engine.undo(), 1);
    std::filesystem::copy(dir, copy, std::filesystem::copy_options::recursive);
    ASSERT_EQ(engine.closeDocument(), ES_OK);

    test::FakeBackend replayBackend(0);
    esquisse::Engine replayed(makeCfg(256, 256), &replayBackend);
    ASSERT_EQ(replayed.openDocument(copy.c_str()), ES_OK);
    EXPECT_EQ(replayed.layerCount(), 1);
    expectNoDanglingLink(replayed);
    ASSERT_EQ(replayed.closeDocument(), ES_OK);
}

TEST(EngineV2Test, ProjectedLayersRefuseEveryPixelWrite) {
    test::TempDir dir;
    test::FakeBackend backend(0);
    esquisse::Engine engine(makeCfg(256, 256), &backend);
    ASSERT_EQ(engine.glInit(), ES_OK);
    ASSERT_EQ(engine.openDocument(dir.path().c_str()), ES_OK);
    ASSERT_EQ(engine.fill(15.f, 15.f, 0xFFFF0000u, 0.f, 0, false), ES_OK);
    const int linked = engine.addLinkedRasterLayer(1, 1);
    const int moved = engine.addLayer(2);
    ASSERT_EQ(engine.setLayerRasterAffine(moved, {1.f, 0.f, 0.f, 1.f, 20.f, 0.f}), ES_OK);
    ASSERT_EQ(engine.selectionAll(), ES_OK);
    const std::vector<std::uint8_t> font(64, 0);
    const float path[] = {10.f, 10.f, 40.f, 40.f};
    es_adjust hue{120.f, 0.f, 0.f, 0.f, 0.f};
    es_adjust_v2 hueV2{};
    hueV2 = esquisse::makeDefaultAdjustV2();
    hueV2.hue_deg = 90.f;
    for (const int id : {linked, moved}) {
        SCOPED_TRACE(id);
        ASSERT_EQ(engine.setActiveLayer(id), ES_OK);
        EXPECT_EQ(engine.fill(15.f, 15.f, 0xFF0000FFu, 0.f, 0, false), ES_ERR_UNSUPPORTED);
        EXPECT_EQ(engine.fillGradient(0.f, 0.f, 100.f, 100.f, 0xFF000000u, 0xFFFFFFFFu, 0), ES_ERR_UNSUPPORTED);
        EXPECT_EQ(engine.fillPattern(0, 1.f, 0.f, 0xFF000000u), ES_ERR_UNSUPPORTED);
        EXPECT_EQ(engine.renderText(font.data(), font.size(), "a", 10.f, 10.f, 12.f, 0xFF000000u, 0, 0.f),
                  ES_ERR_UNSUPPORTED);
        EXPECT_EQ(engine.liquifyBeginSession(), ES_ERR_UNSUPPORTED);
        EXPECT_EQ(engine.liquifyStroke(0, 16.f, 0.5f, path, 2), ES_ERR_UNSUPPORTED);
        EXPECT_EQ(engine.adjustCommit(hue), ES_ERR_UNSUPPORTED);
        EXPECT_EQ(engine.adjustPreview(&hueV2), ES_ERR_UNSUPPORTED);
        EXPECT_EQ(engine.adjustV2Commit(&hueV2), ES_ERR_UNSUPPORTED);
        EXPECT_EQ(engine.selectionErase(), ES_ERR_UNSUPPORTED);
        EXPECT_EQ(engine.selectionToNewLayer(false), ES_ERR_UNSUPPORTED);
        EXPECT_EQ(engine.selectionToNewLayer(true), ES_ERR_UNSUPPORTED);
        EXPECT_EQ(engine.transformBegin(), ES_ERR_UNSUPPORTED);
        EXPECT_EQ(engine.clearLayer(id), ES_ERR_UNSUPPORTED);
        EXPECT_EQ(engine.flipLayer(id, true), ES_ERR_UNSUPPORTED);
        ASSERT_EQ(engine.maskAdd(id, 0), ES_OK);
        EXPECT_EQ(engine.maskRemove(id, true), ES_ERR_UNSUPPORTED);
        EXPECT_EQ(engine.maskRemove(id, false), ES_OK);
    }
    ASSERT_EQ(engine.closeDocument(), ES_OK);
}

TEST(EngineV2Test, MergingNeverDropsProjectedPixels) {
    test::TempDir dir;
    test::FakeBackend backend(0);
    esquisse::Engine engine(makeCfg(512, 256), &backend);
    ASSERT_EQ(engine.openDocument(dir.path().c_str()), ES_OK);
    const std::uint8_t pixel[] = {255, 0, 0, 255};
    const int source = engine.importImage(pixel, 1, 1, ES_IMPORT_NORMAL, 5, 6);
    ASSERT_EQ(engine.setLayerRasterAffine(source, {1.f, 0.f, 0.f, 1.f, 300.f, 0.f}), ES_OK);
    // Calque transformé, en source comme en destination : refus plutôt que perte.
    EXPECT_EQ(engine.mergeLayerDown(source), ES_ERR_UNSUPPORTED);
    ASSERT_EQ(engine.addLayer(2), source + 1);
    EXPECT_EQ(engine.mergeLayerDown(source + 1), ES_ERR_UNSUPPORTED);

    // Aplatir un groupe compose la projection avant de vider les tuiles lues.
    const int group = engine.groupAdd(0, 0);
    ASSERT_EQ(engine.reparentLayer(source, group, 0), ES_OK);
    std::array<std::uint8_t, 512 * 4> before{}, after{};
    ASSERT_EQ(engine.exportBand(1.f, 6, 1, before.data()), ES_OK);
    ASSERT_EQ(before[305 * 4 + 1], 0);
    ASSERT_GT(engine.flattenGroup(group), 0);
    ASSERT_EQ(engine.exportBand(1.f, 6, 1, after.data()), ES_OK);
    EXPECT_EQ(after, before);
    ASSERT_EQ(engine.undo(), 1);
    ASSERT_EQ(engine.exportBand(1.f, 6, 1, after.data()), ES_OK);
    EXPECT_EQ(after, before);

    // Idem en fusionnant le groupe sur le calque du dessous.
    ASSERT_EQ(engine.moveLayer(group, 1), ES_OK);
    ASSERT_EQ(engine.exportBand(1.f, 6, 1, before.data()), ES_OK);
    ASSERT_EQ(engine.mergeLayerDown(group), ES_OK);
    ASSERT_EQ(engine.exportBand(1.f, 6, 1, after.data()), ES_OK);
    EXPECT_EQ(after, before);
    ASSERT_EQ(engine.closeDocument(), ES_OK);
}

TEST(EngineV2Test, EditingASourceRefreshesItsLinkedDisplay) {
    test::TempDir dir;
    test::FakeBackend backend(0);
    esquisse::Engine engine(makeCfg(512, 256), &backend);
    ASSERT_EQ(engine.glInit(), ES_OK);
    ASSERT_EQ(engine.openDocument(dir.path().c_str()), ES_OK);
    const int linked = engine.addLinkedRasterLayer(1, 1);
    ASSERT_EQ(engine.setLayerRasterAffine(linked, {1.f, 0.f, 0.f, 1.f, 256.f, 0.f}), ES_OK);
    ASSERT_EQ(engine.setActiveLayer(1), ES_OK);
    const auto shown = [&] {
        engine.renderFull(kIdentityView);
        return static_cast<int>(backend.readAbovePixel(256 + 40, 40)[3]);
    };
    EXPECT_EQ(shown(), 0);

    const es_raw_sample first = makeRaw(40.f, 40.f, 0.0, 1.f);
    ASSERT_EQ(engine.beginStroke(ES_BRUSH_PEN, 12.f, 0xFF000000u, 1.f, 1u, kIdentityView, &first), ES_OK);
    const es_raw_sample second = makeRaw(60.f, 40.f, 30.0, 1.f);
    ASSERT_EQ(engine.addStrokeSamples(&second, 1), ES_OK);
    ASSERT_EQ(engine.endStroke(), ES_OK);
    EXPECT_GT(shown(), 0) << "trait";
    ASSERT_EQ(engine.undo(), 1);
    EXPECT_EQ(shown(), 0) << "annulation";
    ASSERT_EQ(engine.redo(), 1);
    EXPECT_GT(shown(), 0) << "rétablissement";
    ASSERT_EQ(engine.clearLayer(1), ES_OK);
    EXPECT_EQ(shown(), 0) << "effacement";
    ASSERT_EQ(engine.fill(40.f, 40.f, 0xFF0000FFu, 0.f, 0, false), ES_OK);
    EXPECT_GT(shown(), 0) << "remplissage";
    ASSERT_EQ(engine.closeDocument(), ES_OK);
}

TEST(EngineV2Test, LinkedRasterCompositeReadsUpdatedSourcePixels) {
    test::TempDir dir;
    test::FakeBackend backend(0);
    esquisse::Engine engine(makeCfg(256, 256), &backend);
    ASSERT_EQ(engine.glInit(), ES_OK);
    ASSERT_EQ(engine.openDocument(dir.path().c_str()), ES_OK);
    ASSERT_EQ(engine.fill(15.f, 15.f, 0xFFFF0000u, 0.f, 0, false), ES_OK);
    const int linked = engine.addLinkedRasterLayer(1, 1);
    ASSERT_GT(linked, 0);
    ASSERT_EQ(engine.setLayerVisibility({{1, false}}), ES_OK);
    ASSERT_EQ(engine.setActiveLayer(linked), ES_OK);
    EXPECT_EQ(backend.readAbovePixel(15, 15)[1], 0);
    std::array<std::uint8_t, 256 * 4> row{};
    ASSERT_EQ(engine.exportBand(1.f, 15, 1, row.data()), ES_OK);
    EXPECT_EQ(row[15 * 4 + 2], 0);

    ASSERT_EQ(engine.setActiveLayer(1), ES_OK);
    ASSERT_EQ(engine.fill(15.f, 15.f, 0xFF0000FFu, 0.f, 0, false), ES_OK);
    ASSERT_EQ(engine.exportBand(1.f, 15, 1, row.data()), ES_OK);
    EXPECT_EQ(row[15 * 4], 0);
    EXPECT_EQ(row[15 * 4 + 2], 255);
    ASSERT_EQ(engine.detachLinkedRasterLayer(linked), ES_OK);
    EXPECT_EQ(engine.linkedRasterSource(linked), 0);
    ASSERT_EQ(engine.fill(15.f, 15.f, 0xFF00FF00u, 0.f, 0, false), ES_OK);
    ASSERT_EQ(engine.exportBand(1.f, 15, 1, row.data()), ES_OK);
    EXPECT_EQ(row[15 * 4 + 1], 0);
    EXPECT_EQ(row[15 * 4 + 2], 255);
    ASSERT_EQ(engine.closeDocument(), ES_OK);
    ASSERT_EQ(engine.openDocument(dir.path().c_str()), ES_OK);
    EXPECT_EQ(engine.linkedRasterSource(linked), 0);
    const int linkedAgain = engine.addLinkedRasterLayer(linked, 2);
    ASSERT_GT(linkedAgain, linked);
    std::vector<std::uint8_t> frame(64u * 64u * 4u);
    int width = 0;
    int height = 0;
    ASSERT_EQ(engine.renderAnimationFrame(linkedAgain, -1, 64, frame.data(), &width, &height), ES_OK);
    ASSERT_EQ(width, 64);
    ASSERT_EQ(height, 64);
    EXPECT_EQ(frame[2], 255);
    EXPECT_EQ(frame[0], 0);
    std::fill(frame.begin(), frame.end(), 0);
    ASSERT_EQ(engine.layerThumbnail(linkedAgain, 64, frame.data(), &width, &height), ES_OK);
    EXPECT_EQ(frame[0], 0);
    EXPECT_EQ(frame[2], 255);
    EXPECT_EQ(frame[3], 255);
    const std::int32_t ids[] = {linked, linkedAgain};
    const std::string gifPath = dir.file("linked.gif");
    ASSERT_EQ(engine.exportAnimationGif(gifPath.c_str(), 64, ids, 2, -1, 12, nullptr), ES_OK);
    std::ifstream gif(gifPath, std::ios::binary);
    char signature[6]{};
    ASSERT_TRUE(gif.read(signature, sizeof(signature)));
    EXPECT_EQ(std::string(signature, sizeof(signature)), "GIF89a");
    ASSERT_EQ(engine.closeDocument(), ES_OK);
}

TEST(EngineV2Test, DetachingTransformedSourcePreservesItsAppearance) {
    test::TempDir dir;
    test::FakeBackend backend(0);
    esquisse::Engine engine(makeCfg(256, 256), &backend);
    ASSERT_EQ(engine.openDocument(dir.path().c_str()), ES_OK);
    ASSERT_EQ(engine.fill(15.f, 15.f, 0xFF0000FFu, 0.f, 0, false), ES_OK);
    const int linked = engine.addLinkedRasterLayer(1, 1);
    ASSERT_GT(linked, 0);
    ASSERT_EQ(engine.setLayerVisibility({{1, false}}), ES_OK);
    ASSERT_EQ(engine.setLayerRasterAffine(1, {1.f, 0.f, 0.f, 1.f, 20.f, 0.f}), ES_OK);
    std::array<std::uint8_t, 256 * 4> before{}, after{};
    ASSERT_EQ(engine.exportBand(1.f, 15, 1, before.data()), ES_OK);
    ASSERT_EQ(engine.detachLinkedRasterLayer(linked), ES_OK);
    ASSERT_EQ(engine.exportBand(1.f, 15, 1, after.data()), ES_OK);
    EXPECT_EQ(after, before);
    EXPECT_EQ(after[30 * 4], 0);
    EXPECT_GT(after[0], 0);
    ASSERT_EQ(engine.closeDocument(), ES_OK);
}

TEST(EngineV2Test, RasterAffineCompositeReadsTheOriginalTilesAtEveryEdit) {
    test::TempDir dir;
    test::FakeBackend backend(0);
    esquisse::Engine engine(makeCfg(512, 256), &backend);
    ASSERT_EQ(engine.glInit(), ES_OK);
    ASSERT_EQ(engine.openDocument(dir.path().c_str()), ES_OK);
    const std::uint8_t pixel[] = {255, 0, 0, 255};
    const int id = engine.importImage(pixel, 1, 1, ES_IMPORT_NORMAL, 5, 6);
    ASSERT_GT(id, 0);
    ASSERT_EQ(engine.setActiveLayer(id), ES_OK);
    std::array<float, 6> matrix{1.f, 0.f, 0.f, 1.f, 256.f, 0.f};
    ASSERT_EQ(engine.setLayerRasterAffine(id, matrix), ES_OK);

    EXPECT_TRUE(backend.finalModeEnabled());
    EXPECT_EQ(backend.readAbovePixel(261, 6)[1], 0);
    EXPECT_GT(backend.readAbovePixel(5, 6)[1], 0);
    ASSERT_EQ(engine.setActiveLayer(1), ES_OK);
    EXPECT_EQ(backend.readAbovePixel(261, 6)[3], 255);

    std::array<std::uint8_t, 512 * 4> row{};
    ASSERT_EQ(engine.exportBand(1.f, 6, 1, row.data()), ES_OK);
    EXPECT_EQ(row[261 * 4 + 1], 0);
    EXPECT_GT(row[5 * 4 + 1], 0);
    matrix[4] = 270.f;
    ASSERT_EQ(engine.setLayerRasterAffine(id, matrix), ES_OK);
    ASSERT_EQ(engine.exportBand(1.f, 6, 1, row.data()), ES_OK);
    EXPECT_EQ(row[275 * 4 + 1], 0);
    EXPECT_GT(row[261 * 4 + 1], 0);
    ASSERT_EQ(engine.closeDocument(), ES_OK);
}

TEST(EngineV2Test, RasterAffineParametersCanBeReeditedAfterReopen) {
    test::TempDir dir;
    test::FakeBackend backend(0);
    esquisse::Engine engine(makeCfg(256, 256), &backend);
    ASSERT_EQ(engine.openDocument(dir.path().c_str()), ES_OK);
    const std::array<float, 6> initial{1.f, 0.f, 0.f, 1.f, 12.f, 8.f};
    ASSERT_EQ(engine.setLayerRasterAffine(1, initial), ES_OK);
    ASSERT_EQ(engine.closeDocument(), ES_OK);
    ASSERT_EQ(engine.openDocument(dir.path().c_str()), ES_OK);

    std::array<float, 6> current{};
    ASSERT_EQ(engine.layerRasterAffine(1, current), ES_OK);
    EXPECT_EQ(current, initial);
    EXPECT_EQ(engine.setLayerRasterAffine(1, {}), ES_ERR_ARGUMENT);
    current[4] = 24.f;
    EXPECT_EQ(engine.setLayerRasterAffine(1, current), ES_OK);
    std::array<float, 6> updated{};
    ASSERT_EQ(engine.layerRasterAffine(1, updated), ES_OK);
    EXPECT_EQ(updated, current);
    ASSERT_EQ(engine.closeDocument(), ES_OK);
}

TEST(EngineV2Test, DuplicatingProjectedLayerKeepsLinkAndTransform) {
    test::TempDir notebook;
    const auto sourceDir = notebook.file("source");
    const auto targetDir = notebook.file("target");
    std::filesystem::create_directory(sourceDir);
    std::filesystem::create_directory(targetDir);
    const auto cfg = makeCfg(256, 256);
    test::FakeBackend sourceBackend(0);
    esquisse::Engine source(cfg, &sourceBackend);
    ASSERT_EQ(source.openDocument(sourceDir.c_str()), ES_OK);
    ASSERT_EQ(source.closeDocument(), ES_OK);

    test::FakeBackend targetBackend(0);
    esquisse::Engine target(cfg, &targetBackend);
    ASSERT_EQ(target.openDocument(targetDir.c_str()), ES_OK);
    const int linked = target.addSheetRasterLink("source", 1, 1);
    ASSERT_GT(linked, 1);
    const int copy = target.duplicateLayer(linked);
    ASSERT_GT(copy, linked);
    std::string sheet;
    bool readable = false;
    EXPECT_EQ(target.sheetRasterLink(copy, sheet, readable), 1);
    EXPECT_EQ(sheet, "source");

    const std::array<float, 6> moved{1.0f, 0.0f, 0.0f, 1.0f, 12.0f, 8.0f};
    ASSERT_EQ(target.setLayerRasterAffine(1, moved), ES_OK);
    const int second = target.duplicateLayer(1);
    ASSERT_GT(second, copy);
    std::array<float, 6> kept{};
    ASSERT_EQ(target.layerRasterAffine(second, kept), ES_OK);
    EXPECT_EQ(kept, moved);
}

TEST(EngineV2Test, SheetInspectionListsLinkableLayersAndDependencies) {
    test::TempDir notebook;
    const auto sourceDir = notebook.file("source");
    const auto targetDir = notebook.file("target");
    std::filesystem::create_directory(sourceDir);
    std::filesystem::create_directory(targetDir);
    const auto cfg = makeCfg(256, 256);
    test::FakeBackend sourceBackend(0);
    esquisse::Engine source(cfg, &sourceBackend);
    ASSERT_EQ(source.openDocument(sourceDir.c_str()), ES_OK);
    ASSERT_EQ(source.setLayerName(1, "Encre"), ES_OK);
    ASSERT_GT(source.addLinkedRasterLayer(1, 1), 1);
    ASSERT_EQ(source.closeDocument(), ES_OK);

    std::array<es_linkable_layer, 4> layers{};
    ASSERT_EQ(es_sheet_linkable_layers(sourceDir.c_str(), layers.data(), 4), 1);
    EXPECT_EQ(layers[0].id, 1);
    EXPECT_EQ(layers[0].rank, 1);
    EXPECT_STREQ(layers[0].name, "Encre");
    std::array<char, 64> sheets{};
    EXPECT_EQ(es_sheet_dependencies(sourceDir.c_str(), sheets.data(), 64), 0);
    EXPECT_EQ(es_sheet_dependencies(notebook.file("absent").c_str(), sheets.data(), 64), ES_ERR_IO);

    test::FakeBackend targetBackend(0);
    esquisse::Engine target(cfg, &targetBackend);
    ASSERT_EQ(target.openDocument(targetDir.c_str()), ES_OK);
    const int linked = target.addSheetRasterLink("source", 1, 1);
    ASSERT_GT(linked, 1);
    std::string sheet;
    bool readable = false;
    EXPECT_EQ(target.sheetRasterLink(linked, sheet, readable), 1);
    EXPECT_EQ(sheet, "source");
    EXPECT_TRUE(readable);
    EXPECT_EQ(target.sheetRasterLink(1, sheet, readable), 0);
    ASSERT_EQ(target.checkpoint(), ES_OK);
    ASSERT_EQ(es_sheet_dependencies(targetDir.c_str(), sheets.data(), 64), 1);
    EXPECT_STREQ(sheets.data(), "source");
    ASSERT_EQ(es_sheet_linkable_layers(targetDir.c_str(), layers.data(), 4), 1);
    EXPECT_EQ(layers[0].id, 1);

    ASSERT_EQ(target.closeDocument(), ES_OK);

    const auto awayDir = notebook.file("away");
    std::filesystem::rename(sourceDir, awayDir);
    ASSERT_EQ(target.openDocument(targetDir.c_str()), ES_OK);
    EXPECT_EQ(target.sheetRasterLink(linked, sheet, readable), 1);
    EXPECT_FALSE(readable);
    EXPECT_EQ(target.detachLinkedRasterLayer(linked), ES_ERR_IO);
    ASSERT_EQ(target.closeDocument(), ES_OK);

    std::filesystem::rename(awayDir, sourceDir);
    ASSERT_EQ(target.openDocument(targetDir.c_str()), ES_OK);
    ASSERT_EQ(target.detachLinkedRasterLayer(linked), ES_OK);
    ASSERT_EQ(target.checkpoint(), ES_OK);
    EXPECT_EQ(es_sheet_dependencies(targetDir.c_str(), sheets.data(), 64), 0);
    EXPECT_EQ(target.undo(), 0);  // les opérations de calque n'entrent pas dans la pile d'annulation
    ASSERT_EQ(target.closeDocument(), ES_OK);
}

TEST(EngineV2Test, SheetLinkReadsNewSourceAfterReopening) {
    test::TempDir notebook;
    const auto sourceDir = notebook.file("source");
    const auto targetDir = notebook.file("target");
    std::filesystem::create_directory(sourceDir);
    std::filesystem::create_directory(targetDir);
    const auto cfg = makeCfg(256, 256);
    test::FakeBackend sourceBackend(0);
    esquisse::Engine source(cfg, &sourceBackend);
    ASSERT_EQ(source.openDocument(sourceDir.c_str()), ES_OK);
    ASSERT_EQ(source.fill(20.f, 20.f, 0xFFFF0000u, 0.f, 0, false), ES_OK);
    ASSERT_EQ(source.closeDocument(), ES_OK);

    test::FakeBackend targetBackend(0);
    esquisse::Engine target(cfg, &targetBackend);
    ASSERT_EQ(target.openDocument(targetDir.c_str()), ES_OK);
    EXPECT_EQ(target.addSheetRasterLink("../source", 1, 1), ES_ERR_ARGUMENT);
    EXPECT_EQ(target.addSheetRasterLink("target", 1, 1), ES_ERR_ARGUMENT);
    const int linked = target.addSheetRasterLink("source", 1, 1);
    ASSERT_GT(linked, 1);
    std::array<std::uint8_t, 256 * 4> row{};
    ASSERT_EQ(target.exportBand(1.f, 20, 1, row.data()), ES_OK);
    EXPECT_EQ(row[20 * 4], 255);
    ASSERT_EQ(target.closeDocument(), ES_OK);

    ASSERT_EQ(source.openDocument(sourceDir.c_str()), ES_OK);
    ASSERT_EQ(source.fill(20.f, 20.f, 0xFF0000FFu, 0.f, 0, false), ES_OK);
    ASSERT_EQ(source.closeDocument(), ES_OK);
    ASSERT_EQ(target.openDocument(targetDir.c_str()), ES_OK);
    ASSERT_EQ(target.exportBand(1.f, 20, 1, row.data()), ES_OK);
    EXPECT_EQ(row[20 * 4], 0);
    EXPECT_EQ(row[20 * 4 + 2], 255);
    ASSERT_EQ(target.detachLinkedRasterLayer(linked), ES_OK);
    ASSERT_EQ(target.closeDocument(), ES_OK);
    ASSERT_EQ(source.openDocument(sourceDir.c_str()), ES_OK);
    ASSERT_EQ(source.fill(20.f, 20.f, 0xFF00FF00u, 0.f, 0, false), ES_OK);
    ASSERT_EQ(source.closeDocument(), ES_OK);
    ASSERT_EQ(target.openDocument(targetDir.c_str()), ES_OK);
    ASSERT_EQ(target.exportBand(1.f, 20, 1, row.data()), ES_OK);
    EXPECT_EQ(row[20 * 4 + 1], 0);
    EXPECT_EQ(row[20 * 4 + 2], 255);
    const auto forkDir = notebook.file("variant");
    ASSERT_GT(target.historyCount(), 1);
    ASSERT_EQ(target.historyFork(target.historyCount(), forkDir.c_str()), ES_OK);
    ASSERT_EQ(target.closeDocument(), ES_OK);
    ASSERT_EQ(target.openDocument(forkDir.c_str()), ES_OK);
    ASSERT_EQ(target.exportBand(1.f, 20, 1, row.data()), ES_OK);
    EXPECT_EQ(row[20 * 4 + 1], 0);
    EXPECT_EQ(row[20 * 4 + 2], 255);
    ASSERT_EQ(target.closeDocument(), ES_OK);
}

TEST(EngineV2Test, GuidedFlatsUsesInkAndSelection) {
    test::TempDir dir;
    test::FakeBackend backend(0);
    esquisse::Engine engine(makeCfg(256, 256), &backend);
    ASSERT_EQ(engine.openDocument(dir.path().c_str()), ES_OK);
    const float ink[] = {14, 10, 15, 10, 15, 14, 14, 14};
    ASSERT_EQ(engine.selectionLasso(ink, 4, 0), ES_OK);
    ASSERT_EQ(engine.fill(14.5f, 11.5f, 0xFF000000u, 0.f, 0, false), ES_OK);
    const float box[] = {10, 10, 20, 10, 20, 14, 10, 14};
    ASSERT_EQ(engine.selectionLasso(box, 4, 0), ES_OK);

    esquisse::CanvasRect region{};
    std::vector<std::uint8_t> labels;
    const std::vector<esquisse::FlatSeed> seeds{{11, 11, 1}, {18, 11, 2}};
    EXPECT_EQ(engine.prepareGuidedFlats(1, seeds, 64, region, labels), ES_ERR_MEMORY);
    ASSERT_EQ(engine.prepareGuidedFlats(1, seeds, 1024 * 1024, region, labels), ES_OK);
    ASSERT_EQ(labels.size(), 40u);
    EXPECT_EQ(region.x0, 10);
    EXPECT_EQ(labels[3], 1);
    EXPECT_EQ(labels[4], 0);
    EXPECT_EQ(labels[5], 2);
    std::array<std::uint32_t, 256> palette{};
    palette[1] = 0xFFFF0000u;
    palette[2] = 0xFF0000FFu;
    const int flats = engine.generateGuidedFlats(1, seeds, palette, 1024 * 1024);
    ASSERT_GT(flats, 1);
    ASSERT_EQ(engine.layerCount(), 2);
    ASSERT_GT(engine.undo(), 0);
    EXPECT_EQ(engine.layerCount(), 1);
    ASSERT_GT(engine.redo(), 0);
    EXPECT_EQ(engine.layerCount(), 2);
    ASSERT_EQ(engine.closeDocument(), ES_OK);
    ASSERT_EQ(engine.openDocument(dir.path().c_str()), ES_OK);
    ASSERT_EQ(engine.layerCount(), 2);
    esquisse::DocState savedState;
    ASSERT_EQ(esquisse::loadDocState(dir.path(), savedState), esquisse::DocStatus::Ok);
    ASSERT_EQ(savedState.layers.size(), 2u);
    EXPECT_GT(savedState.layers[1].flat_index_seq, 0u);
    std::filesystem::path indexAsset;
    for (const auto& asset : std::filesystem::directory_iterator(dir.file("assets"))) {
        if (asset.path().extension() == ".indices") indexAsset = asset.path();
    }
    ASSERT_FALSE(indexAsset.empty());
    const int fd = ::open(indexAsset.c_str(), O_RDONLY | O_CLOEXEC);
    ASSERT_GE(fd, 0);
    esquisse::FlatIndexHeader header;
    EXPECT_TRUE(esquisse::readFlatIndexHeader(fd, header));
    EXPECT_EQ(header.x, 10u);
    EXPECT_EQ(header.y, 10u);
    EXPECT_EQ(header.palette, palette);
    std::array<std::uint8_t, 3> saved{};
    EXPECT_TRUE(esquisse::readFlatIndexSpan(fd, header, 0, 3, saved.size(), saved.data()));
    EXPECT_EQ(saved, (std::array<std::uint8_t, 3>{1, 0, 2}));
    EXPECT_FALSE(esquisse::readFlatIndexSpan(fd, header, 0, 9, saved.size(), saved.data()));
    ::close(fd);
    std::array<std::uint8_t, 256 * 4> row{};
    ASSERT_EQ(engine.exportBand(1.f, 11, 1, row.data()), ES_OK);
    EXPECT_EQ(row[11 * 4], 255);
    EXPECT_EQ(row[11 * 4 + 2], 0);
    EXPECT_EQ(row[18 * 4], 0);
    EXPECT_EQ(row[18 * 4 + 2], 255);
    ASSERT_EQ(engine.recolorFlat(flats, 1, palette[1], 0xFF00FF00u), ES_OK);
    ASSERT_EQ(engine.exportBand(1.f, 11, 1, row.data()), ES_OK);
    EXPECT_EQ(row[11 * 4 + 1], 255);
    EXPECT_EQ(row[18 * 4 + 2], 255);
    ASSERT_GT(engine.undo(), 0);
    ASSERT_EQ(engine.exportBand(1.f, 11, 1, row.data()), ES_OK);
    EXPECT_EQ(row[11 * 4], 255);
    ASSERT_GT(engine.redo(), 0);
    ASSERT_EQ(engine.closeDocument(), ES_OK);
    ASSERT_EQ(engine.openDocument(dir.path().c_str()), ES_OK);
    ASSERT_EQ(engine.exportBand(1.f, 11, 1, row.data()), ES_OK);
    EXPECT_EQ(row[11 * 4 + 1], 255);
    ASSERT_EQ(engine.setActiveLayer(1), ES_OK);
    const float gap[] = {14, 11, 15, 11, 15, 12, 14, 12};
    ASSERT_EQ(engine.selectionLasso(gap, 4, 0), ES_OK);
    ASSERT_EQ(engine.selectionErase(), ES_OK);
    ASSERT_EQ(engine.selectionLasso(box, 4, 0), ES_OK);
    const std::vector<esquisse::FlatSeed> oneSeed{{11, 11, 1}};
    ASSERT_EQ(engine.prepareGuidedFlats(1, oneSeed, 1024 * 1024, region, labels), ES_OK);
    EXPECT_EQ(labels[8], 1);
    ASSERT_EQ(engine.prepareGuidedFlats(1, oneSeed, 1024 * 1024, region, labels, 1), ES_OK);
    EXPECT_EQ(labels[8], 0);
    ASSERT_EQ(engine.closeDocument(), ES_OK);
}

TEST(EngineV2Test, NamedSelectionRoundTripsAfterReopening) {
    test::TempDir dir;
    test::FakeBackend backend(0);
    const auto cfg = makeCfg(256, 256);
    es_engine* e = es_engine_create(&cfg, &backend);
    ASSERT_EQ(es_doc_open(e, dir.path().c_str()), ES_OK);
    const float polygon[] = {12, 16, 42, 16, 42, 64, 12, 64};
    ASSERT_EQ(es_selection_lasso(e, polygon, 4, 0), ES_OK);
    const int size = es_selection_save_named(e, nullptr, 0);
    ASSERT_GT(size, 0);
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
    ASSERT_EQ(es_selection_save_named(e, bytes.data(), size), size);
    ASSERT_EQ(es_doc_close(e), ES_OK);
    ASSERT_EQ(es_doc_open(e, dir.path().c_str()), ES_OK);
    ASSERT_EQ(es_selection_restore_named(e, bytes.data(), size), ES_OK);
    float bounds[4]{};
    ASSERT_EQ(es_selection_bounds(e, bounds), 1);
    EXPECT_FLOAT_EQ(bounds[0], 12.f);
    EXPECT_FLOAT_EQ(bounds[3], 48.f);

    ASSERT_EQ(es_doc_close(e), ES_OK);
    es_engine_destroy(e);
}

TEST(EngineV2Test, VisibilityBatchPersistsAfterReopening) {
    test::TempDir dir;
    test::FakeBackend backend(0);
    const auto cfg = makeCfg(256, 256);
    es_engine* e = es_engine_create(&cfg, &backend);
    ASSERT_EQ(es_doc_open(e, dir.path().c_str()), ES_OK);
    const int second = es_layer_add(e, 1);
    ASSERT_GT(second, 1);
    const std::uint32_t ids[] = {1, static_cast<std::uint32_t>(second)};
    const std::uint8_t visible[] = {0, 0};
    ASSERT_EQ(es_layer_set_visibility(e, ids, visible, 2), ES_OK);
    ASSERT_EQ(es_doc_close(e), ES_OK);
    ASSERT_EQ(es_doc_open(e, dir.path().c_str()), ES_OK);

    for (int index = 0; index < 2; ++index) {
        es_layer_info info{};
        ASSERT_EQ(es_layer_get(e, index, &info), ES_OK);
        EXPECT_EQ(info.visible, 0);
    }
    ASSERT_EQ(es_doc_close(e), ES_OK);
    es_engine_destroy(e);
}

TEST(EngineV2Test, PngRegionExportsTransparentCompositeWithRequestedDimensions) {
    test::TempDir dir;
    test::TempDir out;
    test::FakeBackend backend(0);
    const auto cfg = makeCfg(512, 512);
    es_engine* e = es_engine_create(&cfg, &backend);
    ASSERT_EQ(es_doc_open(e, dir.path().c_str()), ES_OK);

    const auto path = out.file("zone.png");
    EXPECT_EQ(es_export_png_region(e, path.c_str(), 511, 255, 513, 257), ES_ERR_ARGUMENT);
    ASSERT_EQ(es_export_png_region(e, path.c_str(), 255, 255, 257, 258), ES_OK);
    std::ifstream png(path, std::ios::binary);
    std::array<unsigned char, 26> header{};
    ASSERT_TRUE(png.read(reinterpret_cast<char*>(header.data()), header.size()));
    EXPECT_EQ(header[19], 2);
    EXPECT_EQ(header[23], 3);
    EXPECT_EQ(header[25], 6);
    const auto resized = out.file("resized.png");
    ASSERT_EQ(es_export_png_region_scaled(e, resized.c_str(), 255, 255, 257, 258, 8, 5), ES_OK);
    std::ifstream resizedPng(resized, std::ios::binary);
    ASSERT_TRUE(resizedPng.read(reinterpret_cast<char*>(header.data()), header.size()));
    EXPECT_EQ(header[19], 8);
    EXPECT_EQ(header[23], 5);
    EXPECT_EQ(header[25], 6);

    ASSERT_EQ(es_doc_close(e), ES_OK);
    es_engine_destroy(e);
}

TEST(EngineV2Test, PaperGrainChangesOpaqueBandsWithoutChangingTransparentExport) {
    test::TempDir dir;
    test::TempDir out;
    test::FakeBackend backend(0);
    const es_config cfg = makeCfg(256, 256);
    es_engine* e = es_engine_create(&cfg, &backend);
    ASSERT_EQ(es_doc_open(e, dir.path().c_str()), ES_OK);

    const auto flatPath = out.file("flat.png");
    const auto grainPath = out.file("grain.png");
    std::vector<std::uint8_t> flat(256u * 16u * 4u);
    std::vector<std::uint8_t> grain(flat.size());
    ASSERT_EQ(es_set_present_options(e, 0xFFEEDDCBu, 0.f, 0, ES_GRID_NONE, 0.f, 0), ES_OK);
    ASSERT_EQ(es_export_band(e, 1.f, 0, 16, flat.data()), ES_OK);
    ASSERT_EQ(es_export_png(e, flatPath.c_str(), 0), ES_OK);
    ASSERT_EQ(es_set_present_options(e, 0xFFEEDDCBu, 0.1f, 0, ES_GRID_NONE, 0.f, 0), ES_OK);
    ASSERT_EQ(es_export_band(e, 1.f, 0, 16, grain.data()), ES_OK);
    ASSERT_EQ(es_export_png(e, grainPath.c_str(), 0), ES_OK);
    EXPECT_NE(flat, grain);
    std::ifstream flatFile(flatPath, std::ios::binary);
    std::ifstream grainFile(grainPath, std::ios::binary);
    ASSERT_TRUE(flatFile);
    ASSERT_TRUE(grainFile);
    const auto end = std::istreambuf_iterator<char>();
    EXPECT_TRUE(std::equal(std::istreambuf_iterator<char>(flatFile), end,
                           std::istreambuf_iterator<char>(grainFile), end));

    ASSERT_EQ(es_doc_close(e), ES_OK);
    es_engine_destroy(e);
}

// 7. Frise : fork à l'étape k = document identique à celui obtenu en s'arrêtant à k.
TEST(EngineV2Test, HistoryCountPreviewAndForkMatchStoppingAtStepK) {
    test::TempDir dirRef;
    test::TempDir dirFull;
    test::TempDir dirFork;

    const es_config cfg = makeCfg(256, 256);
    std::vector<std::uint8_t> refThumb(64u * 64u * 4u, 0u);
    int refW = 0, refH = 0;

    // Document de référence arrêté à l'étape k = 4 (2 traits + 1 ajout + 1 sélection de calque).
    {
        CpuRenderBackend backend;
        es_engine* eRef = es_engine_create(&cfg, &backend);
        ASSERT_EQ(es_gl_init(eRef), ES_OK);
        ASSERT_EQ(es_doc_open(eRef, dirRef.path().c_str()), ES_OK);
        drawLineStroke(eRef, ES_BRUSH_MARKER, 20.0f, 30.0f, 220.0f, 30.0f, 0xFFCC2211u, 8.0f, 1.0f, 10u, 0.0);
        const int l2 = es_layer_add(eRef, 1);
        ASSERT_GT(l2, 1);
        ASSERT_EQ(es_layer_set_active(eRef, l2), ES_OK);
        drawLineStroke(eRef, ES_BRUSH_MARKER, 20.0f, 80.0f, 220.0f, 80.0f, 0xFF1144CCu, 8.0f, 1.0f, 20u, 150.0);
        EXPECT_EQ(es_history_count(eRef), 4);
        ASSERT_EQ(es_render_thumbnail(eRef, 64, refThumb.data(), &refW, &refH), ES_OK);
        ASSERT_EQ(es_doc_close(eRef), ES_OK);
        es_engine_destroy(eRef);
    }

    // Document complet continuant au-delà de k = 4 (ajout d'un remplissage et d'un trait).
    {
        CpuRenderBackend backend;
        es_engine* eFull = es_engine_create(&cfg, &backend);
        ASSERT_EQ(es_gl_init(eFull), ES_OK);
        ASSERT_EQ(es_doc_open(eFull, dirFull.path().c_str()), ES_OK);
        drawLineStroke(eFull, ES_BRUSH_MARKER, 20.0f, 30.0f, 220.0f, 30.0f, 0xFFCC2211u, 8.0f, 1.0f, 10u, 0.0);
        const int l2 = es_layer_add(eFull, 1);
        ASSERT_EQ(es_layer_set_active(eFull, l2), ES_OK);
        drawLineStroke(eFull, ES_BRUSH_MARKER, 20.0f, 80.0f, 220.0f, 80.0f, 0xFF1144CCu, 8.0f, 1.0f, 20u, 150.0);
        ASSERT_EQ(es_fill(eFull, 10.0f, 10.0f, 0xFF22AA55u, 0.0f, 0, 0), ES_OK);
        drawLineStroke(eFull, ES_BRUSH_PEN, 40.0f, 140.0f, 200.0f, 200.0f, 0xFF000000u, 6.0f, 1.0f, 30u, 300.0);

        EXPECT_EQ(es_history_count(eFull), 6);

        // Aperçu à l'étape 4 == miniature de référence.
        std::vector<std::uint8_t> prevThumb(64u * 64u * 4u, 0u);
        int pw = 0, ph = 0;
        ASSERT_EQ(es_history_preview(eFull, 4, 64, prevThumb.data(), &pw, &ph), ES_OK);
        EXPECT_EQ(pw, refW);
        EXPECT_EQ(ph, refH);
        EXPECT_EQ(prevThumb, refThumb);

        // Fork à l'étape 4 dans dirFork.
        ASSERT_EQ(es_history_fork(eFull, 4, dirFork.path().c_str()), ES_OK);
        ASSERT_EQ(es_doc_close(eFull), ES_OK);
        es_engine_destroy(eFull);
    }

    // Ouvrir dirFork et dirRef et vérifier qu'ils sont identiques (tuiles, calques, miniature, compteur).
    test::FakeBackend bRef(0);
    test::FakeBackend bFork(0);
    es_engine* eA = es_engine_create(&cfg, &bRef);
    es_engine* eB = es_engine_create(&cfg, &bFork);
    ASSERT_EQ(es_gl_init(eA), ES_OK);
    ASSERT_EQ(es_gl_init(eB), ES_OK);
    ASSERT_EQ(es_doc_open(eA, dirRef.path().c_str()), ES_OK);
    ASSERT_EQ(es_doc_open(eB, dirFork.path().c_str()), ES_OK);

    EXPECT_EQ(es_history_count(eB), 4);
    EXPECT_EQ(es_layer_count(eB), es_layer_count(eA));
    std::vector<std::uint8_t> thumbA(64u * 64u * 4u, 0u);
    std::vector<std::uint8_t> thumbB(64u * 64u * 4u, 0u);
    int wa = 0, ha = 0, wb = 0, hb = 0;
    ASSERT_EQ(es_render_thumbnail(eA, 64, thumbA.data(), &wa, &ha), ES_OK);
    ASSERT_EQ(es_render_thumbnail(eB, 64, thumbB.data(), &wb, &hb), ES_OK);
    EXPECT_EQ(thumbA, thumbB);

    for (int i = 0; i < es_layer_count(eA); ++i) {
        es_layer_info ia{}, ib{};
        ASSERT_EQ(es_layer_get(eA, i, &ia), ES_OK);
        ASSERT_EQ(es_layer_get(eB, i, &ib), ES_OK);
        EXPECT_EQ(ia.id, ib.id);
        ASSERT_EQ(es_layer_set_active(eA, ia.id), ES_OK);
        ASSERT_EQ(es_layer_set_active(eB, ib.id), ES_OK);
        EXPECT_EQ(fnv1a(bRef.readActiveTile(0, 0)), fnv1a(bFork.readActiveTile(0, 0)));
    }

    ASSERT_EQ(es_doc_close(eA), ES_OK);
    ASSERT_EQ(es_doc_close(eB), ES_OK);
    es_engine_destroy(eA);
    es_engine_destroy(eB);
}

// 8. Timelapse : nombre d'images attendu, dernière image = miniature finale.
TEST(EngineV2Test, TimelapseExpectedFrameCountAndFinalFrameMatchesThumbnail) {
    test::TempDir dir;
    CpuRenderBackend backend;
    const es_config cfg = makeCfg(256, 256);
    es_engine* e = es_engine_create(&cfg, &backend);
    ASSERT_EQ(es_gl_init(e), ES_OK);
    ASSERT_EQ(es_doc_open(e, dir.path().c_str()), ES_OK);

    // 5 étapes au total (4 traits + 1 remplissage).
    drawLineStroke(e, ES_BRUSH_MARKER, 20.0f, 30.0f, 200.0f, 30.0f, 0xFFCC2211u, 8.0f, 1.0f, 1u, 0.0);
    drawLineStroke(e, ES_BRUSH_MARKER, 20.0f, 70.0f, 200.0f, 70.0f, 0xFF22AA44u, 8.0f, 1.0f, 2u, 150.0);
    drawLineStroke(e, ES_BRUSH_MARKER, 20.0f, 110.0f, 200.0f, 110.0f, 0xFF1155CCu, 8.0f, 1.0f, 3u, 300.0);
    drawLineStroke(e, ES_BRUSH_MARKER, 20.0f, 150.0f, 200.0f, 150.0f, 0xFFAA22CCu, 8.0f, 1.0f, 4u, 450.0);
    ASSERT_EQ(es_fill(e, 10.0f, 200.0f, 0xFFEEE0C0u, 0.0f, 0, 0), ES_OK);

    ASSERT_EQ(es_history_count(e), 5);

    std::vector<std::uint8_t> finalThumb(64u * 64u * 4u, 0u);
    int fw = 0, fh = 0;
    ASSERT_EQ(es_render_thumbnail(e, 64, finalThumb.data(), &fw, &fh), ES_OK);

    // strokes_per_frame = 2 sur 5 étapes => étapes 2, 4, puis finale (5) => 3 images.
    ASSERT_EQ(es_timelapse_open(e, 64, 2), ES_OK);
    std::vector<std::vector<std::uint8_t>> frames;
    while (true) {
        std::vector<std::uint8_t> frame(64u * 64u * 4u, 0u);
        int w = 0, h = 0;
        const int rc = es_timelapse_next(e, frame.data(), &w, &h);
        ASSERT_GE(rc, 0);
        if (rc == 0) {
            break;
        }
        EXPECT_EQ(w, fw);
        EXPECT_EQ(h, fh);
        frames.push_back(std::move(frame));
    }
    es_timelapse_close(e);

    ASSERT_EQ(frames.size(), 3u);
    EXPECT_EQ(frames.back(), finalThumb);

    ASSERT_EQ(es_doc_close(e), ES_OK);
    es_engine_destroy(e);
}

// 9. Pic mémoire de l'export PNG d'une toile 4096×4096 borné (< 4 Mo en plus du moteur).
TEST(EngineV2Test, ExportPng4096x4096PeakMemoryUnder4MB) {
    test::TempDir dir;
    test::TempDir outDir;
    test::FakeBackend backend(0);
    const es_config cfg = makeCfg(4096, 4096, 16u * 1024u * 1024u);
    es_engine* e = es_engine_create(&cfg, &backend);
    ASSERT_NE(e, nullptr);
    ASSERT_EQ(es_doc_open(e, dir.path().c_str()), ES_OK);

    // Deux calques avec remplissage et écrêtage, sans backend GL initialisé.
    ASSERT_EQ(es_fill(e, 100.0f, 100.0f, 0xFF336699u, 0.0f, 0, 0), ES_OK);
    const int l2 = es_layer_add(e, 1);
    ASSERT_GT(l2, 1);
    ASSERT_EQ(es_layer_set_active(e, l2), ES_OK);
    ASSERT_EQ(es_fill(e, 100.0f, 100.0f, 0x80CC4422u, 0.0f, 0, 0), ES_OK);
    ASSERT_EQ(es_layer_set_props(e, l2, 0.8f, ES_BLEND_MULTIPLY, 1, 0, 1), ES_OK);

    const std::string pngPath = outDir.file("big_4096.png");

#if defined(__GLIBC__) && !defined(ESQUISSE_HAS_ASAN)
    const struct mallinfo2 before = mallinfo2();
    const std::size_t liveBefore = before.uordblks + before.hblkhd;
    std::atomic<bool> running{true};
    std::atomic<std::size_t> peakDelta{0};
    std::thread sampler([&]() {
        while (running.load(std::memory_order_relaxed)) {
            const struct mallinfo2 mi = mallinfo2();
            const std::size_t live = mi.uordblks + mi.hblkhd;
            if (live > liveBefore) {
                const std::size_t d = live - liveBefore;
                std::size_t prev = peakDelta.load(std::memory_order_relaxed);
                while (d > prev && !peakDelta.compare_exchange_weak(prev, d)) {
                }
            }
            std::this_thread::sleep_for(std::chrono::microseconds(200));
        }
    });
#endif

    const int rc = es_export_png(e, pngPath.c_str(), 1);

#if defined(__GLIBC__) && !defined(ESQUISSE_HAS_ASAN)
    running.store(false, std::memory_order_relaxed);
    sampler.join();
    EXPECT_LT(peakDelta.load(), 4u * 1024u * 1024u)
        << "Pic mémoire export PNG 4096x4096 = " << peakDelta.load() << " octets";
#endif

    ASSERT_EQ(rc, ES_OK);
    std::error_code ec;
    EXPECT_GT(std::filesystem::file_size(pngPath, ec), 1024u);

    ASSERT_EQ(es_doc_close(e), ES_OK);
    es_engine_destroy(e);
}

TEST(EngineV2Test, AnimationOnionSkinAndGifExport) {
    esquisse::test::TempDir dir;
    es_config cfg{};
    cfg.canvas_w = 256;
    cfg.canvas_h = 256;
    cfg.budget_bytes = 16u * 1024u * 1024u;
    CpuRenderBackend backend;
    Engine e(cfg, &backend);
    ASSERT_EQ(e.glInit(), ES_OK);
    ASSERT_EQ(e.openDocument(dir.path().c_str()), ES_OK);

    // Calque 1 = fond partagé ; calque 2 = image 1 ; calque 3 = image 2.
    const int bgId = 1;
    const int f1 = e.addLayer(1);
    const int f2 = e.addLayer(2);
    ASSERT_GT(f1, 0);
    ASSERT_GT(f2, 0);

    // Remplir le calque 2 en bleu pur.
    ASSERT_EQ(e.setActiveLayer(static_cast<std::uint32_t>(f1)), ES_OK);
    ASSERT_EQ(e.fill(10.f, 10.f, 0xFF0000FFu, 0.1f, 0, false), ES_OK);

    // Remplir le calque 3 en noir.
    ASSERT_EQ(e.setActiveLayer(static_cast<std::uint32_t>(f2)), ES_OK);
    ASSERT_EQ(e.fill(10.f, 10.f, 0xFF000000u, 0.1f, 0, false), ES_OK);

    // Activer le mode animation sur f2 avec pelure précédente sur f1 (rouge 30 %).
    es_animation_options opt{};
    opt.animation_mode = 1;
    opt.active_frame_layer = f2;
    opt.prev_frame_layer = f1;
    opt.next_frame_layer = -1;
    opt.onion_prev_alpha = 0.30f;
    opt.onion_next_alpha = 0.15f;
    opt.bg_layer_id = bgId;
    ASSERT_EQ(e.setAnimationOptions(opt), ES_OK);

    std::vector<std::uint8_t> thumb(64u * 64u * 4u);
    int w = 0, h = 0;
    ASSERT_EQ(e.renderThumbnail(64, thumb.data(), &w, &h), ES_OK);
    EXPECT_EQ(w, 64);
    EXPECT_EQ(h, 64);

    // Export GIF animé de 2 images à 12 ips.
    const std::string gifPath = dir.path() + "/anim.gif";
    const std::int32_t frames[2] = {f1, f2};
    ASSERT_EQ(e.exportAnimationGif(gifPath.c_str(), 64, frames, 2, bgId, 12), ES_OK);
    std::error_code ec;
    EXPECT_GT(std::filesystem::file_size(gifPath, ec), 100u);

    // Vérifier l'en-tête GIF89a.
    std::FILE* fp = std::fopen(gifPath.c_str(), "rb");
    ASSERT_NE(fp, nullptr);
    char hdr[6]{};
    ASSERT_EQ(std::fread(hdr, 1, 6, fp), 6u);
    std::fclose(fp);
    EXPECT_EQ(std::string(hdr, 6), "GIF89a");

    const std::int32_t holds[2] = {1, 11};
    ASSERT_EQ(e.exportAnimationGif(gifPath.c_str(), 64, frames, 2, bgId, 12, holds), ES_OK);
    std::ifstream gif(gifPath, std::ios::binary);
    const std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(gif)), std::istreambuf_iterator<char>());
    const std::array<std::uint8_t, 8> first{0x21, 0xF9, 0x04, 0, 8, 0, 0, 0};
    const std::array<std::uint8_t, 8> second{0x21, 0xF9, 0x04, 0, 92, 0, 0, 0};
    const auto firstControl = std::search(bytes.begin(), bytes.end(), first.begin(), first.end());
    ASSERT_NE(firstControl, bytes.end());
    EXPECT_NE(std::search(firstControl + first.size(), bytes.end(), second.begin(), second.end()), bytes.end());
    const std::int32_t invalidHolds[2] = {0, 1};
    EXPECT_EQ(e.exportAnimationGif(gifPath.c_str(), 64, frames, 2, bgId, 12, invalidHolds), ES_ERR_ARGUMENT);

    ASSERT_EQ(e.closeDocument(), ES_OK);
}

TEST(EngineV2Test, AnimationGroupFrameAndOnionSkinLeaveOtherFramesOut) {
    esquisse::test::TempDir dir;
    es_config cfg{};
    cfg.canvas_w = 256;
    cfg.canvas_h = 256;
    cfg.budget_bytes = 16u * 1024u * 1024u;
    CpuRenderBackend backend;
    Engine e(cfg, &backend);
    ASSERT_EQ(e.glInit(), ES_OK);
    ASSERT_EQ(e.openDocument(dir.path().c_str()), ES_OK);

    const std::int32_t blue = 1;
    ASSERT_EQ(e.fill(10.f, 10.f, 0xFF0000FFu, 0.1f, 0, false), ES_OK);
    const std::int32_t inner = e.groupWrap(&blue, 1);
    ASSERT_GT(inner, 0);
    const std::int32_t group = e.groupWrap(&inner, 1);
    ASSERT_GT(group, 0);
    const std::int32_t green = e.addLayer(1);
    ASSERT_GT(green, 0);
    ASSERT_EQ(e.setActiveLayer(static_cast<std::uint32_t>(green)), ES_OK);
    ASSERT_EQ(e.fill(10.f, 10.f, 0xFF00FF00u, 0.1f, 0, false), ES_OK);
    const std::int32_t blank = e.addLayer(1);
    ASSERT_GT(blank, 0);
    ASSERT_EQ(e.setLayerProps(green, 1.0f, ES_BLEND_MULTIPLY, true, false, false), ES_OK);
    ASSERT_EQ(e.setActiveLayer(static_cast<std::uint32_t>(blank)), ES_OK);

    es_animation_options opt{};
    opt.animation_mode = 1;
    opt.active_frame_layer = blank;
    opt.prev_frame_layer = group;
    opt.next_frame_layer = -1;
    opt.bg_layer_id = -1;
    opt.onion_prev_alpha = 1.0f;
    ASSERT_EQ(e.setAnimationOptions(opt), ES_OK);
    std::array<std::uint8_t, 4> pixel{};
    int w = 0, h = 0;
    ASSERT_EQ(e.renderAnimationFrame(group, -1, 1, pixel.data(), &w, &h), ES_OK);
    EXPECT_EQ(pixel, (std::array<std::uint8_t, 4>{0, 0, 255, 255}));
    ASSERT_EQ(e.renderThumbnail(1, pixel.data(), &w, &h), ES_OK);
    EXPECT_EQ(pixel, (std::array<std::uint8_t, 4>{217, 68, 68, 255}));
    e.renderFull(kIdentityView);
    ASSERT_GE(backend.screen().size(), 4u);
    EXPECT_TRUE(std::equal(pixel.begin(), pixel.end(), backend.screen().begin()));

    opt.next_frame_layer = green;
    opt.onion_next_alpha = 0.6f;
    ASSERT_EQ(e.setAnimationOptions(opt), ES_OK);
    ASSERT_EQ(e.renderThumbnail(1, pixel.data(), &w, &h), ES_OK);
    e.renderFull(kIdentityView);
    for (std::size_t channel = 0; channel < pixel.size(); ++channel) {
        EXPECT_NEAR(pixel[channel], backend.screen()[channel], 2);
    }

    ASSERT_EQ(e.closeDocument(), ES_OK);
}

TEST(EngineV2Test, LayerDuplicateMergeClearFlipAndReplay) {
    esquisse::test::TempDir dir;
    es_config cfg{};
    cfg.canvas_w = 300;   // volontairement non multiple de 256
    cfg.canvas_h = 300;
    cfg.budget_bytes = 16u * 1024u * 1024u;
    CpuRenderBackend backend;
    Engine e(cfg, &backend);
    ASSERT_EQ(e.glInit(), ES_OK);
    ASSERT_EQ(e.openDocument(dir.path().c_str()), ES_OK);

    // Remplir le calque 1 en rouge, dupliquer, vider, retourner.
    ASSERT_EQ(e.fill(10.f, 10.f, 0xFFFF0000u, 0.1f, 0, false), ES_OK);
    const int dupId = e.duplicateLayer(1);
    ASSERT_GT(dupId, 1);

    // Retourner horizontalement puis verticalement sur le duplicata.
    ASSERT_EQ(e.flipLayer(dupId, true), ES_OK);
    ASSERT_EQ(e.flipLayer(dupId, false), ES_OK);

    // Fusionner vers le bas (dupId -> 1).
    ASSERT_EQ(e.mergeLayerDown(dupId), ES_OK);
    EXPECT_EQ(e.layerCount(), 1);

    // Annuler la fusion rétablit le calque 2.
    ASSERT_EQ(e.undo(), 1);
    EXPECT_EQ(e.layerCount(), 2);

    // Vider le duplicata puis re-fusionner.
    ASSERT_EQ(e.clearLayer(dupId), ES_OK);
    ASSERT_EQ(e.mergeLayerDown(dupId), ES_OK);
    EXPECT_EQ(e.layerCount(), 1);

    std::vector<std::uint8_t> snap(64u * 64u * 4u);
    int w = 0, h = 0;
    ASSERT_EQ(e.renderThumbnail(64, snap.data(), &w, &h), ES_OK);
    ASSERT_EQ(e.closeDocument(), ES_OK);

    // Rejeu complet depuis journal.bin.
    Engine e2(cfg, &backend);
    ASSERT_EQ(e2.glInit(), ES_OK);
    ASSERT_EQ(e2.openDocument(dir.path().c_str()), ES_OK);
    std::vector<std::uint8_t> replayed(snap.size());
    ASSERT_EQ(e2.renderThumbnail(64, replayed.data(), &w, &h), ES_OK);
    EXPECT_EQ(replayed, snap);
    ASSERT_EQ(e2.closeDocument(), ES_OK);
}

TEST(EngineV2Test, RasterLayerMaskSurvivesCheckpointAndUndo) {
    test::TempDir dir;
    test::TempDir fork;
    test::FakeBackend backend(0);
    const es_config cfg = makeCfg(300, 128);
    es_engine* e = es_engine_create(&cfg, &backend);
    ASSERT_EQ(es_doc_open(e, dir.path().c_str()), ES_OK);
    ASSERT_EQ(es_set_present_options(e, 0xFFEEDDCBu, 0.f, 0, ES_GRID_NONE, 0.f, 0), ES_OK);
    ASSERT_EQ(es_fill(e, 20.f, 20.f, 0xFF224466u, 0.f, 0, 0), ES_OK);
    const float lasso[] = {5.f, 5.f, 100.f, 5.f, 100.f, 100.f, 5.f, 100.f};
    ASSERT_EQ(es_selection_lasso(e, lasso, 4, 0), ES_OK);
    ASSERT_EQ(es_layer_set_mask(e, 1, 1), ES_OK);
    EXPECT_EQ(es_layer_has_mask(e, 1), 1);

    std::vector<std::uint8_t> pixels(300u * 16u * 4u);
    const auto checkColor = [&](int x, std::uint8_t r) {
        EXPECT_EQ(pixels[(300u * 10u + static_cast<unsigned>(x)) * 4u], r);
    };
    ASSERT_EQ(es_export_band(e, 1.f, 0, 16, pixels.data()), ES_OK);
    checkColor(30, 0x22);
    checkColor(280, 0xEE);
    ASSERT_EQ(es_history_fork(e, es_history_count(e), fork.path().c_str()), ES_OK);
    ASSERT_EQ(es_doc_close(e), ES_OK);
    ASSERT_EQ(es_doc_open(e, fork.path().c_str()), ES_OK);
    ASSERT_EQ(es_export_band(e, 1.f, 0, 16, pixels.data()), ES_OK);
    checkColor(280, 0xEE);
    ASSERT_EQ(es_doc_close(e), ES_OK);
    ASSERT_EQ(es_doc_open(e, dir.path().c_str()), ES_OK);
    EXPECT_EQ(es_layer_has_mask(e, 1), 1);
    ASSERT_EQ(es_export_band(e, 1.f, 0, 16, pixels.data()), ES_OK);
    checkColor(280, 0xEE);

    ASSERT_EQ(es_undo(e), 1);
    EXPECT_EQ(es_layer_has_mask(e, 1), 0);
    ASSERT_EQ(es_export_band(e, 1.f, 0, 16, pixels.data()), ES_OK);
    checkColor(280, 0x22);
    ASSERT_EQ(es_redo(e), 1);
    EXPECT_EQ(es_layer_has_mask(e, 1), 1);
    ASSERT_EQ(es_layer_set_mask(e, 1, 0), ES_OK);
    ASSERT_EQ(es_export_band(e, 1.f, 0, 16, pixels.data()), ES_OK);
    checkColor(280, 0x22);

    ASSERT_EQ(es_doc_close(e), ES_OK);
    es_engine_destroy(e);
}

TEST(EngineV2Test, ExportPsdRoundTrip) {
    esquisse::test::TempDir dir;
    es_config cfg{};
    cfg.canvas_w = 256;
    cfg.canvas_h = 256;
    cfg.budget_bytes = 16u * 1024u * 1024u;
    CpuRenderBackend backend;
    Engine e(cfg, &backend);
    ASSERT_EQ(e.glInit(), ES_OK);
    ASSERT_EQ(e.openDocument(dir.path().c_str()), ES_OK);

    ASSERT_EQ(e.fill(10.f, 10.f, 0xFFFF0000u, 0.1f, 0, false), ES_OK);
    const int l2 = e.addLayer(1);
    ASSERT_GT(l2, 0);
    ASSERT_EQ(e.setLayerName(static_cast<std::uint32_t>(l2), "Ombre"), ES_OK);
    ASSERT_EQ(e.setLayerProps(static_cast<std::uint32_t>(l2), 0.5f, ES_BLEND_MULTIPLY, true, false, true), ES_OK);
    ASSERT_EQ(e.fill(20.f, 20.f, 0xFF0000FFu, 0.1f, 0, false), ES_OK);

    const std::string psdPath = dir.path() + "/out.psd";
    ASSERT_EQ(e.exportPsd(psdPath.c_str()), ES_OK);
    ASSERT_EQ(e.closeDocument(), ES_OK);

    // Réimportation via Engine::importDocument (PsdReader).
    esquisse::test::TempDir dir2;
    char warn[256]{};
    ASSERT_EQ(Engine::importDocument(psdPath.c_str(), dir2.path().c_str(), 1024, warn, sizeof(warn)), ES_OK);
    Engine e2(cfg, &backend);
    ASSERT_EQ(e2.glInit(), ES_OK);
    ASSERT_EQ(e2.openDocument(dir2.path().c_str()), ES_OK);
    EXPECT_EQ(e2.layerCount(), 2);
    ASSERT_EQ(e2.closeDocument(), ES_OK);
}

TEST(EngineV2Test, AdjustColorAndGaussianBlurReplay) {
    esquisse::test::TempDir dir;
    es_config cfg{};
    cfg.canvas_w = 512;
    cfg.canvas_h = 512;
    cfg.budget_bytes = 16u * 1024u * 1024u;
    CpuRenderBackend backend;
    Engine e(cfg, &backend);
    ASSERT_EQ(e.glInit(), ES_OK);
    ASSERT_EQ(e.openDocument(dir.path().c_str()), ES_OK);

    // Remplir en rouge pur, puis teinte +120° -> vert pur, puis flou gaussien.
    ASSERT_EQ(e.fill(10.f, 10.f, 0xFFFF0000u, 0.1f, 0, false), ES_OK);
    es_adjust hueShift{120.f, 0.f, 0.f, 0.f, 0.f};
    ASSERT_EQ(e.adjustCommit(hueShift), ES_OK);

    std::uint32_t picked = 0;
    ASSERT_EQ(e.pickColor(10.f, 10.f, &picked), ES_OK);
    const int r = static_cast<int>((picked >> 16) & 0xFFu);
    const int g = static_cast<int>((picked >> 8) & 0xFFu);
    const int b = static_cast<int>(picked & 0xFFu);
    EXPECT_LE(r, 2);
    EXPECT_GE(g, 250);
    EXPECT_LE(b, 2);

    es_adjust blur{0.f, -100.f, 0.f, 0.f, 6.f};
    ASSERT_EQ(e.adjustCommit(blur), ES_OK);

    std::vector<std::uint8_t> snap(64u * 64u * 4u);
    int w = 0, h = 0;
    ASSERT_EQ(e.renderThumbnail(64, snap.data(), &w, &h), ES_OK);
    ASSERT_EQ(e.closeDocument(), ES_OK);

    Engine e2(cfg, &backend);
    ASSERT_EQ(e2.glInit(), ES_OK);
    ASSERT_EQ(e2.openDocument(dir.path().c_str()), ES_OK);
    std::vector<std::uint8_t> replayed(snap.size());
    ASSERT_EQ(e2.renderThumbnail(64, replayed.data(), &w, &h), ES_OK);
    EXPECT_EQ(replayed, snap);
    ASSERT_EQ(e2.closeDocument(), ES_OK);
}

TEST(EngineV2Test, GradientAndPatternReplay) {
    esquisse::test::TempDir dir;
    es_config cfg{};
    cfg.canvas_w = 256;
    cfg.canvas_h = 256;
    cfg.budget_bytes = 16u * 1024u * 1024u;
    CpuRenderBackend backend;
    Engine e(cfg, &backend);
    ASSERT_EQ(e.glInit(), ES_OK);
    ASSERT_EQ(e.openDocument(dir.path().c_str()), ES_OK);

    ASSERT_EQ(e.fillGradient(0.f, 0.f, 255.f, 0.f, 0xFFFF0000u, 0xFF0000FFu, 0), ES_OK);
    ASSERT_EQ(e.fillPattern(0, 1.0f, 45.0f, 0x80000000u), ES_OK);

    std::vector<std::uint8_t> snap(64u * 64u * 4u);
    int w = 0, h = 0;
    ASSERT_EQ(e.renderThumbnail(64, snap.data(), &w, &h), ES_OK);
    ASSERT_EQ(e.closeDocument(), ES_OK);

    Engine e2(cfg, &backend);
    ASSERT_EQ(e2.glInit(), ES_OK);
    ASSERT_EQ(e2.openDocument(dir.path().c_str()), ES_OK);
    std::vector<std::uint8_t> replayed(snap.size());
    ASSERT_EQ(e2.renderThumbnail(64, replayed.data(), &w, &h), ES_OK);
    EXPECT_EQ(replayed, snap);
    ASSERT_EQ(e2.closeDocument(), ES_OK);
}

TEST(EngineV2Test, TransformMeshReplay) {
    esquisse::test::TempDir dir;
    es_config cfg{};
    cfg.canvas_w = 256;
    cfg.canvas_h = 256;
    cfg.budget_bytes = 16u * 1024u * 1024u;
    CpuRenderBackend backend;
    Engine e(cfg, &backend);
    ASSERT_EQ(e.glInit(), ES_OK);
    ASSERT_EQ(e.openDocument(dir.path().c_str()), ES_OK);

    es_layer_info base{};
    ASSERT_EQ(e.getLayerInfo(0, &base), ES_OK);
    const int clipped = e.addLayer(1);
    ASSERT_GE(clipped, 0);
    ASSERT_EQ(e.setActiveLayer(clipped), ES_OK);
    ASSERT_EQ(e.fill(0.f, 0.f, 0xFFCCB044u, 0.1f, 0, false), ES_OK);
    ASSERT_EQ(e.setLayerProps(clipped, 0.3f, ES_BLEND_NORMAL, true, false, true), ES_OK);
    ASSERT_EQ(e.setActiveLayer(base.id), ES_OK);

    // Sélectionner un carré [40..120] x [40..120], remplir, puis déformer en maillage 3×3.
    const float poly[8] = {40.f, 40.f, 120.f, 40.f, 120.f, 120.f, 40.f, 120.f};
    ASSERT_EQ(e.selectionLasso(poly, 4, 0), ES_OK);
    ASSERT_EQ(e.fillGradient(40.f, 40.f, 120.f, 120.f, 0xFF228844u, 0xFF663399u, 0), ES_OK);
    const auto original = backend.active();
    const float identity[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    e.renderFull(identity);
    const auto originalScreen = backend.screen();

    ASSERT_EQ(e.transformBegin(), ES_OK);
    float mesh[18];
    for (int j = 0; j < 3; ++j) {
        for (int i = 0; i < 3; ++i) {
            const int k = j * 3 + i;
            mesh[k * 2 + 0] = 57.f + i * 40.f;
            mesh[k * 2 + 1] = 40.f + j * 40.f;
        }
    }
    // Déplacer le point central (index 4) vers (117, 100)
    mesh[4 * 2 + 0] = 117.f;
    mesh[4 * 2 + 1] = 100.f;
    ASSERT_EQ(e.transformUpdateMesh(mesh), ES_OK);
    const auto preview = backend.active();
    EXPECT_NE(preview, original);
    e.renderFull(identity);
    const auto previewScreen = backend.screen();
    EXPECT_NE(previewScreen, originalScreen);
    ASSERT_EQ(e.transformCancel(), ES_OK);
    EXPECT_EQ(backend.active(), original);

    ASSERT_EQ(e.transformBegin(), ES_OK);
    ASSERT_EQ(e.transformUpdateMesh(mesh), ES_OK);
    ASSERT_EQ(e.transformCommit(), ES_OK);
    EXPECT_EQ(backend.active(), preview);
    e.renderFull(identity);
    EXPECT_EQ(backend.screen(), previewScreen);
    ASSERT_EQ(e.undo(), 1);
    EXPECT_EQ(backend.active(), original);
    ASSERT_EQ(e.redo(), 1);
    EXPECT_EQ(backend.active(), preview);

    std::vector<std::uint8_t> snap(64u * 64u * 4u);
    int w = 0, h = 0;
    ASSERT_EQ(e.renderThumbnail(64, snap.data(), &w, &h), ES_OK);
    ASSERT_EQ(e.closeDocument(), ES_OK);

    Engine e2(cfg, &backend);
    ASSERT_EQ(e2.glInit(), ES_OK);
    ASSERT_EQ(e2.openDocument(dir.path().c_str()), ES_OK);
    std::vector<std::uint8_t> replayed(snap.size());
    ASSERT_EQ(e2.renderThumbnail(64, replayed.data(), &w, &h), ES_OK);
    EXPECT_EQ(replayed, snap);
    ASSERT_EQ(e2.closeDocument(), ES_OK);
}

TEST(EngineV2Test, TextRenderAndReplay) {
    // Chemin relatif à ce fichier (engine/tests/core/) : le dépôt peut être cloné n'importe où (CI, autre poste).
    const std::string thisFile = __FILE__;
    const std::string repoRoot = thisFile.substr(0, thisFile.rfind("/engine/tests/core/"));
    const std::string fontPath = repoRoot + "/app/src/main/assets/fonts/sans.ttf";
    std::FILE* fp = std::fopen(fontPath.c_str(), "rb");
    ASSERT_NE(fp, nullptr);
    std::fseek(fp, 0, SEEK_END);
    const long fsize = std::ftell(fp);
    std::fseek(fp, 0, SEEK_SET);
    std::vector<std::uint8_t> ttf(static_cast<std::size_t>(fsize));
    ASSERT_EQ(std::fread(ttf.data(), 1, ttf.size(), fp), ttf.size());
    std::fclose(fp);

    esquisse::test::TempDir dir;
    CpuRenderBackend backend;
    es_config cfg{};
    cfg.canvas_w = 256;
    cfg.canvas_h = 256;
    cfg.budget_bytes = 16u * 1024u * 1024u;

    Engine e(cfg, &backend);
    ASSERT_EQ(e.glInit(), ES_OK);
    ASSERT_EQ(e.openDocument(dir.path().c_str()), ES_OK);
    ASSERT_EQ(e.renderText(ttf.data(), ttf.size(), "Esquisse\néà", 20.f, 40.f, 42.f,
                           0xFF112233u, 0, 5.f), ES_OK);

    std::vector<std::uint8_t> snap(64u * 64u * 4u);
    int w = 0, h = 0;
    ASSERT_EQ(e.renderThumbnail(64, snap.data(), &w, &h), ES_OK);
    bool hasInk = false;
    for (std::size_t i = 0; i < snap.size(); i += 4) {
        if (snap[i] != 255u || snap[i + 1] != 255u || snap[i + 2] != 255u) {
            hasInk = true;
            break;
        }
    }
    EXPECT_TRUE(hasInk);
    ASSERT_EQ(e.closeDocument(), ES_OK);

    Engine e2(cfg, &backend);
    ASSERT_EQ(e2.glInit(), ES_OK);
    ASSERT_EQ(e2.openDocument(dir.path().c_str()), ES_OK);
    std::vector<std::uint8_t> replayed(snap.size());
    ASSERT_EQ(e2.renderThumbnail(64, replayed.data(), &w, &h), ES_OK);
    EXPECT_EQ(replayed, snap);
    ASSERT_EQ(e2.closeDocument(), ES_OK);
}

TEST(EngineV2Test, PickColorLayer) {
    esquisse::test::TempDir dir;
    CpuRenderBackend backend;
    es_config cfg{};
    cfg.canvas_w = 128;
    cfg.canvas_h = 128;
    cfg.budget_bytes = 16u * 1024u * 1024u;
    Engine e(cfg, &backend);
    ASSERT_EQ(e.glInit(), ES_OK);
    ASSERT_EQ(e.openDocument(dir.path().c_str()), ES_OK);

    // Calque 1 : rouge ; Calque 2 : bleu semi-transparent (alpha 128).
    ASSERT_EQ(e.fill(64.f, 64.f, 0xFFFF0000u, 0.1f, 0, false), ES_OK);
    const int l2 = e.addLayer(1);
    ASSERT_GT(l2, 0);
    ASSERT_EQ(e.setActiveLayer(l2), ES_OK);
    ASSERT_EQ(e.fill(64.f, 64.f, 0x800000FFu, 0.1f, 0, false), ES_OK);

    std::uint32_t layerArg = 0;
    ASSERT_EQ(e.pickColorLayer(64.f, 64.f, 1, &layerArg), ES_OK);
    EXPECT_EQ(layerArg, 0xFFFF0000u);

    std::uint32_t activeArg = 0;
    ASSERT_EQ(e.pickColorLayer(64.f, 64.f, -1, &activeArg), ES_OK);
    EXPECT_EQ((activeArg >> 24) & 0xFFu, 0x80u);
    EXPECT_EQ(activeArg & 0xFFu, 0xFFu);
    ASSERT_EQ(e.closeDocument(), ES_OK);
}

TEST(EngineV2Test, HiddenFolderFiltersCanvasAndExportsWithoutChangingLayerVisibility) {
    test::TempDir dir;
    CpuRenderBackend backend;
    const es_config cfg = makeCfg(256, 256);
    es_engine* e = es_engine_create(&cfg, &backend);
    ASSERT_EQ(es_doc_open(e, dir.path().c_str()), ES_OK);
    ASSERT_EQ(es_gl_init(e), ES_OK);
    ASSERT_EQ(es_fill(e, 64.f, 64.f, 0xFF224466u, 0.f, 0, 0), ES_OK);

    const int base = es_layer_add(e, 1);
    ASSERT_GT(base, 1);
    ASSERT_EQ(es_layer_set_active(e, base), ES_OK);
    ASSERT_EQ(es_fill(e, 64.f, 64.f, 0xFFDD4411u, 0.f, 0, 0), ES_OK);
    const int hiddenChild = es_layer_add(e, 2);
    ASSERT_GT(hiddenChild, base);
    ASSERT_EQ(es_layer_set_props(e, hiddenChild, 1.f, ES_BLEND_NORMAL, 0, 0, 1), ES_OK);

    const int clipped = es_layer_add(e, 3);
    ASSERT_GT(clipped, hiddenChild);
    ASSERT_EQ(es_layer_set_active(e, clipped), ES_OK);
    ASSERT_EQ(es_fill(e, 64.f, 64.f, 0xFF55AA11u, 0.f, 0, 0), ES_OK);
    ASSERT_EQ(es_layer_set_props(e, clipped, 1.f, ES_BLEND_NORMAL, 1, 0, 1), ES_OK);

    const auto checkColor = [&](std::uint8_t r, std::uint8_t g, std::uint8_t b, int x = 64) {
        const std::array<std::uint8_t, 4> expected{r, g, b, 255};
        std::vector<std::uint8_t> band(256u * 4u);
        ASSERT_EQ(es_export_band(e, 1.f, 64, 1, band.data()), ES_OK);
        EXPECT_TRUE(std::equal(expected.begin(), expected.end(), band.begin() + x * 4));

        es_render_full(e, kIdentityView);
        const auto pixel = (64u * 256u + static_cast<unsigned>(x)) * 4u;
        ASSERT_GE(backend.screen().size(), pixel + 4u);
        EXPECT_TRUE(std::equal(expected.begin(), expected.end(), backend.screen().begin() + pixel));
    };

    checkColor(0x55, 0xAA, 0x11);
    const float lasso[] = {5.f, 5.f, 120.f, 5.f, 120.f, 120.f, 5.f, 120.f};
    ASSERT_EQ(es_selection_lasso(e, lasso, 4, 0), ES_OK);
    ASSERT_EQ(es_layer_set_mask(e, base, 1), ES_OK);
    ASSERT_EQ(es_selection_clear(e), ES_OK);
    checkColor(0x55, 0xAA, 0x11);
    checkColor(0x22, 0x44, 0x66, 200);

    const std::int32_t ids[] = {hiddenChild, base, 0xFFFF};
    const int history = es_history_count(e);
    ASSERT_GT(history, 0);
    ASSERT_EQ(es_layer_set_group_hidden(e, ids, 3), ES_OK);
    checkColor(0x22, 0x44, 0x66);
    EXPECT_EQ(es_history_count(e), history);
    ASSERT_EQ(es_layer_set_active(e, base), ES_OK);
    checkColor(0x22, 0x44, 0x66);

    es_layer_info info{};
    ASSERT_EQ(es_layer_get(e, 1, &info), ES_OK);
    EXPECT_EQ(info.visible, 1);
    ASSERT_EQ(es_layer_get(e, 2, &info), ES_OK);
    EXPECT_EQ(info.visible, 0);
    const int historyWithBaseActive = es_history_count(e);
    ASSERT_EQ(es_layer_set_group_hidden(e, nullptr, 0), ES_OK);
    EXPECT_EQ(es_history_count(e), historyWithBaseActive);
    checkColor(0x55, 0xAA, 0x11);
    checkColor(0x22, 0x44, 0x66, 200);
    EXPECT_EQ(es_layer_has_mask(e, base), 1);
    ASSERT_EQ(es_doc_close(e), ES_OK);
    es_engine_destroy(e);
}

TEST(EngineV2Test, GroupCompositeUsesLayerOrderAndLeavesOriginalsVisible) {
    test::TempDir dir;
    test::FakeBackend backend(0);
    const es_config cfg = makeCfg(256, 256);
    es_engine* e = es_engine_create(&cfg, &backend);
    ASSERT_EQ(es_doc_open(e, dir.path().c_str()), ES_OK);
    ASSERT_EQ(es_fill(e, 64.f, 64.f, 0xFF224466u, 0.f, 0, 0), ES_OK);
    const int top = es_layer_add(e, 1);
    ASSERT_GT(top, 1);
    ASSERT_EQ(es_layer_set_active(e, top), ES_OK);
    ASSERT_EQ(es_fill(e, 64.f, 64.f, 0xFFDD4411u, 0.f, 0, 0), ES_OK);
    ASSERT_EQ(es_layer_set_props(e, top, 0.4f, ES_BLEND_NORMAL, 1, 0, 0), ES_OK);
    std::vector<std::uint8_t> before(256u * 16u * 4u);
    std::vector<std::uint8_t> after(before.size());
    ASSERT_EQ(es_export_band(e, 1.f, 0, 16, before.data()), ES_OK);

    const std::int32_t ids[] = {top, 1};
    const int composite = es_layer_copy_group(e, ids, 2, "Composite");
    ASSERT_GT(composite, top);
    es_layer_info info{};
    ASSERT_EQ(es_layer_get(e, 2, &info), ES_OK);
    EXPECT_EQ(info.id, composite);
    EXPECT_EQ(info.visible, 0);
    ASSERT_EQ(es_export_band(e, 1.f, 0, 16, after.data()), ES_OK);
    EXPECT_EQ(before, after);
    ASSERT_EQ(es_undo(e), 1);
    EXPECT_EQ(es_layer_count(e), 2);
    ASSERT_EQ(es_redo(e), 1);
    EXPECT_EQ(es_layer_count(e), 3);

    ASSERT_EQ(es_layer_set_props(e, 1, 1.f, ES_BLEND_NORMAL, 0, 0, 0), ES_OK);
    ASSERT_EQ(es_layer_set_props(e, top, 0.4f, ES_BLEND_NORMAL, 0, 0, 0), ES_OK);
    ASSERT_EQ(es_layer_set_props(e, composite, 1.f, ES_BLEND_NORMAL, 1, 0, 0), ES_OK);
    ASSERT_EQ(es_export_band(e, 1.f, 0, 16, after.data()), ES_OK);
    EXPECT_EQ(before, after);
    ASSERT_EQ(es_doc_close(e), ES_OK);
    es_engine_destroy(e);
}

TEST(EngineV2Test, GroupCompositePreservesExternalClippingAndItsOwnProperties) {
    test::TempDir dir;
    test::FakeBackend backend(0);
    const es_config cfg = makeCfg(256, 256);
    es_engine* e = es_engine_create(&cfg, &backend);
    ASSERT_EQ(es_doc_open(e, dir.path().c_str()), ES_OK);
    ASSERT_EQ(es_fill(e, 64.f, 64.f, 0xFF224466u, 0.f, 0, 0), ES_OK);
    const int base = es_layer_add(e, 1);
    ASSERT_GT(base, 1);
    ASSERT_EQ(es_layer_set_active(e, base), ES_OK);
    ASSERT_EQ(es_fill(e, 64.f, 64.f, 0xFFAABBCCu, 0.f, 0, 0), ES_OK);
    const int clipped = es_layer_add(e, 2);
    ASSERT_GT(clipped, base);
    ASSERT_EQ(es_layer_set_active(e, clipped), ES_OK);
    ASSERT_EQ(es_fill(e, 64.f, 64.f, 0xFFEE7733u, 0.f, 0, 0), ES_OK);
    ASSERT_EQ(es_layer_set_props(e, clipped, 1.f, ES_BLEND_NORMAL, 1, 0, 1), ES_OK);
    const int unrelated = es_layer_add(e, 3);
    ASSERT_GT(unrelated, clipped);

    std::vector<std::uint8_t> before(256u * 16u * 4u);
    std::vector<std::uint8_t> after(before.size());
    ASSERT_EQ(es_export_band(e, 1.f, 0, 16, before.data()), ES_OK);
    EXPECT_EQ(before.front(), 0xEE);

    const std::int32_t ids[] = {1, base};
    EXPECT_EQ(es_layer_copy_group_with_props(e, ids, 2, "Composite", -0.5f, ES_BLEND_MULTIPLY), ES_ERR_ARGUMENT);
    EXPECT_EQ(es_layer_copy_group_with_props(e, ids, 2, "Composite", 0.5f, -1), ES_ERR_ARGUMENT);
    const int composite = es_layer_copy_group_with_props(e, ids, 2, "Composite", 0.5f, ES_BLEND_MULTIPLY);
    ASSERT_GT(composite, unrelated);

    const auto checkProperties = [&] {
        es_layer_info info{};
        ASSERT_EQ(es_layer_get(e, 2, &info), ES_OK);
        EXPECT_EQ(info.id, clipped);
        EXPECT_EQ(info.clip, 1);
        ASSERT_EQ(es_layer_get(e, 3, &info), ES_OK);
        EXPECT_EQ(info.id, composite);
        EXPECT_EQ(info.visible, 0);
        EXPECT_FLOAT_EQ(info.opacity, 0.5f);
        EXPECT_EQ(info.blend_mode, ES_BLEND_MULTIPLY);
        ASSERT_EQ(es_layer_get(e, 4, &info), ES_OK);
        EXPECT_EQ(info.id, unrelated);
        ASSERT_EQ(es_export_band(e, 1.f, 0, 16, after.data()), ES_OK);
        EXPECT_EQ(before, after);
    };
    checkProperties();
    ASSERT_EQ(es_undo(e), 1);
    ASSERT_EQ(es_redo(e), 1);
    checkProperties();
    ASSERT_EQ(es_doc_close(e), ES_OK);
    ASSERT_EQ(es_doc_open(e, dir.path().c_str()), ES_OK);
    checkProperties();
    ASSERT_EQ(es_doc_close(e), ES_OK);
    es_engine_destroy(e);
}

TEST(EngineV2Test, LiquifyReplayUndoAndMode4Reconstruct) {
    test::TempDir dir;
    const es_config cfg = makeCfg(256, 256);
    std::vector<std::uint8_t> solid(256u * 256u * 4u, 0u);
    for (int y = 60; y < 140; ++y) {
        for (int x = 60; x < 140; ++x) {
            const std::size_t i = (static_cast<std::size_t>(y) * 256u + static_cast<std::size_t>(x)) * 4u;
            solid[i + 0u] = 220;
            solid[i + 3u] = 255;
        }
    }

    auto readCanvas = [](es_engine* e) {
        std::vector<std::uint8_t> out(256u * 256u * 4u, 0u);
        EXPECT_EQ(es_export_band(e, 1.0f, 0, 256, out.data()), ES_OK);
        return out;
    };

    test::FakeBackend b1(0);
    es_engine* e = es_engine_create(&cfg, &b1);
    ASSERT_EQ(es_gl_init(e), ES_OK);
    ASSERT_EQ(es_doc_open(e, dir.path().c_str()), ES_OK);
    const int lid = es_import_image(e, solid.data(), 256, 256, ES_IMPORT_NORMAL);
    ASSERT_GT(lid, 0);
    ASSERT_EQ(es_layer_set_active(e, lid), ES_OK);
    const std::vector<std::uint8_t> original = readCanvas(e);

    // Hors session, mode 4 Reconstruct est un no-op sûr.
    const float reconPts[4] = {140.0f, 100.0f, 150.0f, 100.0f};
    EXPECT_EQ(es_liquify_stroke(e, 4, 24.0f, 0.9f, reconPts, 2), ES_OK);
    EXPECT_EQ(readCanvas(e), original);

    ASSERT_EQ(es_liquify_begin_session(e), ES_OK);
    // Pousse le bord droit du carré vers x = 160..170.
    const float pushPts[6] = {130.0f, 100.0f, 150.0f, 100.0f, 170.0f, 100.0f};
    ASSERT_EQ(es_liquify_stroke(e, 0, 26.0f, 1.0f, pushPts, 3), ES_OK);
    const std::vector<std::uint8_t> afterPush = readCanvas(e);
    EXPECT_NE(afterPush, original);

    // Mode 4 Reconstruct ramène les pixels poussés vers l'instantané de référence.
    const float rPts[4] = {155.0f, 100.0f, 165.0f, 100.0f};
    ASSERT_EQ(es_liquify_stroke(e, 4, 28.0f, 1.0f, rPts, 2), ES_OK);
    const std::vector<std::uint8_t> afterRecon = readCanvas(e);
    EXPECT_NE(afterRecon, afterPush);
    ASSERT_EQ(es_liquify_end_session(e), ES_OK);

    // Arrêt brutal : le rejeu du journal doit reproduire afterRecon, puis deux annulations rendent original.
    es_engine_destroy(e);
    test::FakeBackend b2(0);
    es_engine* e2 = es_engine_create(&cfg, &b2);
    ASSERT_EQ(es_gl_init(e2), ES_OK);
    ASSERT_EQ(es_doc_open(e2, dir.path().c_str()), ES_OK);
    EXPECT_EQ(readCanvas(e2), afterRecon);
    ASSERT_EQ(es_undo(e2), 1);
    EXPECT_EQ(readCanvas(e2), afterPush);
    ASSERT_EQ(es_undo(e2), 1);
    EXPECT_EQ(readCanvas(e2), original);
    ASSERT_EQ(es_doc_close(e2), ES_OK);
    es_engine_destroy(e2);
}

TEST(EngineV2Test, ExportJpgComposesPaperGrainAndGridSnapImportedPaperApi) {
    test::TempDir docFlat, docGrain, outDir;
    const es_config cfg = makeCfg(128, 128);

    auto exportWithGrain = [&](test::TempDir& dir, float grain, const std::string& jpgPath) {
        test::FakeBackend b(0);
        es_engine* e = es_engine_create(&cfg, &b);
        EXPECT_EQ(es_doc_open(e, dir.path().c_str()), ES_OK);
        EXPECT_EQ(es_set_present_options(e, 0xFFF7F4EEu, grain, 0, ES_GRID_NONE, 64.0f, 0u), ES_OK);

        // API de grille et de papier importé.
        EXPECT_EQ(es_set_grid_snap(e, 1, ES_GRID_SQUARES, 32.0f), ES_OK);
        EXPECT_EQ(es_set_grid_snap(e, 1, 99, 32.0f), ES_ERR_ARGUMENT);
        std::uint32_t argb = 0;
        float strength = -1.0f;
        char gid[32]{};
        int hasPaper = -1;
        EXPECT_EQ(es_doc_imported_paper(e, &argb, &strength, gid, sizeof(gid), &hasPaper), ES_OK);
        EXPECT_EQ(hasPaper, 0);

        EXPECT_EQ(es_export_jpg(e, jpgPath.c_str(), 95), ES_OK);
        EXPECT_EQ(es_doc_close(e), ES_OK);
        es_engine_destroy(e);
    };

    const std::string flatJpg = outDir.file("flat.jpg");
    const std::string grainJpg = outDir.file("grain.jpg");
    exportWithGrain(docFlat, 0.0f, flatJpg);
    exportWithGrain(docGrain, 0.6f, grainJpg);

    auto readBytes = [](const std::string& path) {
        std::ifstream f(path, std::ios::binary);
        return std::vector<std::uint8_t>(std::istreambuf_iterator<char>(f), {});
    };
    const std::vector<std::uint8_t> bFlat = readBytes(flatJpg);
    const std::vector<std::uint8_t> bGrain = readBytes(grainJpg);
    ASSERT_GT(bFlat.size(), 100u);
    ASSERT_GT(bGrain.size(), bFlat.size());
    EXPECT_NE(bGrain, bFlat);
}

TEST(EngineV2Test, GridSnapPsdClippingAndOraPaperRoundTripThroughEngine) {
    // 1. Aimantation grille bout-en-bout via es_set_grid_snap.
    {
        test::TempDir dir;
        CpuRenderBackend backend;
        const es_config cfg = makeCfg(256, 256);
        es_engine* e = es_engine_create(&cfg, &backend);
        ASSERT_EQ(es_gl_init(e), ES_OK);
        ASSERT_EQ(es_doc_open(e, dir.path().c_str()), ES_OK);
        ASSERT_EQ(es_set_grid_snap(e, 1, ES_GRID_SQUARES, 32.0f), ES_OK);

        // Trait horizontal légèrement incliné près de y = 64 : doit se caler sur la ligne y = 64.
        drawLineStroke(e, ES_BRUSH_MARKER, 20.0f, 67.0f, 180.0f, 75.0f, 0xFF112233u, 3.0f, 1.0f, 7u, 0.0);
        std::uint32_t onLine = 0;
        std::uint32_t offLine = 0;
        ASSERT_EQ(es_pick_color_layer(e, 120.5f, 64.5f, 1, &onLine), ES_OK);
        ASSERT_EQ(es_pick_color_layer(e, 120.5f, 73.5f, 1, &offLine), ES_OK);
        EXPECT_NE(onLine >> 24, 0u);
        EXPECT_EQ(offLine >> 24, 0u);
        ASSERT_EQ(es_doc_close(e), ES_OK);
        es_engine_destroy(e);
    }

    // 2. Écrêtage PSD conservé à l'import dans DocState / moteur.
    {
        test::TempDir srcDir, outDir, impDir;
        CpuRenderBackend backend;
        const es_config cfg = makeCfg(128, 128);
        es_engine* e = es_engine_create(&cfg, &backend);
        ASSERT_EQ(es_gl_init(e), ES_OK);
        ASSERT_EQ(es_doc_open(e, srcDir.path().c_str()), ES_OK);
        ASSERT_EQ(es_fill(e, 10.0f, 10.0f, 0xFFFF0000u, 0.0f, 0, 0), ES_OK);
        const int top = es_layer_add(e, 1);
        ASSERT_GT(top, 1);
        ASSERT_EQ(es_layer_set_props(e, top, 1.0f, ES_BLEND_NORMAL, 1, 0, 1), ES_OK);
        const std::string psdPath = outDir.file("clip.psd");
        ASSERT_EQ(es_export_psd(e, psdPath.c_str()), ES_OK);
        ASSERT_EQ(es_doc_close(e), ES_OK);
        es_engine_destroy(e);

        ASSERT_EQ(es_import_document(psdPath.c_str(), impDir.path().c_str(), 256, nullptr, 0), ES_OK);
        DocState st;
        ASSERT_EQ(loadDocState(impDir.path(), st), DocStatus::Ok);
        ASSERT_EQ(st.layers.size(), 2u);
        EXPECT_FALSE(st.layers[0].clip);
        EXPECT_TRUE(st.layers[1].clip);
    }

    // 3. Papier ORA (couleur, grainId, intensité) importé puis réexporté via le moteur.
    {
        test::TempDir outDir, impDir, reexpDir;
        const std::string oraIn = outDir.file("paper_in.ora");
        {
            formats::FileByteSink sink(oraIn);
            ASSERT_TRUE(sink.isOpen());
            formats::OraDocument doc;
            doc.canvasWidth = 64;
            doc.canvasHeight = 64;
            doc.paper.present = true;
            doc.paper.colorArgb = 0xFFAA8866u;
            doc.paper.grainStrength = 0.45f;
            doc.paper.grainId = "watercolor";
            struct EmptyTileSource final : formats::TileSource {
                int width() const override { return 64; }
                int height() const override { return 64; }
                bool readTile(int, int, std::uint8_t* out) override {
                    std::memset(out, 0, kTileBytes);
                    return true;
                }
            } emptySrc;
            formats::OraLayerExport layer;
            layer.name = "Bg";
            layer.source = &emptySrc;
            ASSERT_TRUE(formats::exportOra(doc, {layer}, sink, formats::OraExportOptions{true}).ok);
            ASSERT_TRUE(sink.close());
        }

        ASSERT_EQ(es_import_document(oraIn.c_str(), impDir.path().c_str(), 256, nullptr, 0), ES_OK);
        CpuRenderBackend backend;
        const es_config cfg = makeCfg(64, 64);
        es_engine* e = es_engine_create(&cfg, &backend);
        ASSERT_EQ(es_gl_init(e), ES_OK);
        ASSERT_EQ(es_doc_open(e, impDir.path().c_str()), ES_OK);

        std::uint32_t argb = 0;
        float strength = 0.0f;
        char gid[64]{};
        int hasPaper = 0;
        ASSERT_EQ(es_doc_imported_paper(e, &argb, &strength, gid, sizeof(gid), &hasPaper), ES_OK);
        EXPECT_EQ(hasPaper, 1);
        EXPECT_EQ(argb, 0xFFAA8866u);
        EXPECT_NEAR(strength, 0.45f, 1e-4f);
        EXPECT_STREQ(gid, "watercolor");

        ASSERT_EQ(es_set_present_options(e, argb, strength, 0, ES_GRID_NONE, 64.0f, 0u), ES_OK);
        const std::string oraOut = reexpDir.file("paper_out.ora");
        ASSERT_EQ(es_export_ora(e, oraOut.c_str()), ES_OK);
        ASSERT_EQ(es_doc_close(e), ES_OK);
        es_engine_destroy(e);

        struct NoopReceiver final : formats::OraLayerReceiver {
            formats::TileSink* beginLayer(const formats::OraLayerImport&) override { return nullptr; }
        } rec;
        formats::FileByteSource src(oraOut);
        ASSERT_TRUE(src.isOpen());
        formats::OraDocument readDoc;
        ASSERT_TRUE(formats::importOra(src, rec, &readDoc).ok);
        EXPECT_TRUE(readDoc.paper.present);
        EXPECT_EQ(readDoc.paper.colorArgb, 0xFFAA8866u);
        EXPECT_NEAR(readDoc.paper.grainStrength, 0.45f, 1e-4f);
        EXPECT_EQ(readDoc.paper.grainId, "watercolor");
    }
}

TEST(EngineV2Test, LayerClippedOnAProjectedBaseStaysVisible) {
    test::TempDir dir;
    test::FakeBackend backend(0);
    esquisse::Engine engine(makeCfg(256, 256), &backend);
    ASSERT_EQ(engine.glInit(), ES_OK);
    ASSERT_EQ(engine.openDocument(dir.path().c_str()), ES_OK);
    ASSERT_EQ(engine.fill(15.f, 15.f, 0xFFFF0000u, 0.f, 0, false), ES_OK);
    ASSERT_GT(engine.addLinkedRasterLayer(1, 1), 0);
    const int clipped = engine.addLayer(2);
    ASSERT_GT(clipped, 0);
    ASSERT_EQ(engine.setActiveLayer(clipped), ES_OK);
    ASSERT_EQ(engine.fill(15.f, 15.f, 0xFF00FF00u, 0.f, 0, false), ES_OK);
    ASSERT_EQ(engine.setLayerProps(clipped, 1.f, ES_BLEND_NORMAL, true, false, true), ES_OK);
    ASSERT_EQ(engine.setLayerVisibility({{1, false}}), ES_OK);
    EXPECT_TRUE(backend.activeClipped());
    EXPECT_EQ(backend.readClipBasePixel(15, 15)[3], 255);
    ASSERT_EQ(engine.closeDocument(), ES_OK);
}

TEST(EngineV2Test, LayeredExportsAndPipetteReadProjectedLayers) {
    test::TempDir root;
    const auto dir = root.file("doc");
    std::filesystem::create_directory(dir);
    test::FakeBackend backend(0);
    esquisse::Engine engine(makeCfg(256, 256), &backend);
    ASSERT_EQ(engine.openDocument(dir.c_str()), ES_OK);
    const std::uint8_t red[] = {255, 0, 0, 255};
    const int source = engine.importImage(red, 1, 1, ES_IMPORT_NORMAL, 5, 6);
    ASSERT_GT(source, 0);
    const int linked = engine.addLinkedRasterLayer(source, 2);
    ASSERT_GT(linked, 0);
    ASSERT_EQ(engine.setLayerRasterAffine(linked, {1.f, 0.f, 0.f, 1.f, 20.f, 0.f}), ES_OK);
    ASSERT_EQ(engine.setLayerVisibility({{source, false}}), ES_OK);
    std::uint32_t argb = 0;
    ASSERT_EQ(engine.pickColorLayer(25.f, 6.f, linked, &argb), ES_OK);
    EXPECT_EQ(argb, 0xFFFF0000u);
    ASSERT_EQ(engine.setLayerProps(source, 1.f, ES_BLEND_NORMAL, false, false, false), ES_OK);

    const std::string ora = root.file("out.ora");
    const std::string psd = root.file("out.psd");
    ASSERT_EQ(engine.exportOra(ora.c_str()), ES_OK);
    ASSERT_EQ(engine.exportPsd(psd.c_str()), ES_OK);
    ASSERT_EQ(engine.closeDocument(), ES_OK);

    int n = 0;
    for (const auto& file : {ora, psd}) {
        const auto imported = root.file("imported" + std::to_string(n++));
        std::filesystem::create_directory(imported);
        char warnings[256]{};
        ASSERT_EQ(esquisse::Engine::importDocument(file.c_str(), imported.c_str(), 256, warnings, sizeof(warnings)), ES_OK);
        test::FakeBackend other(0);
        esquisse::Engine reopened(makeCfg(256, 256), &other);
        ASSERT_EQ(reopened.openDocument(imported.c_str()), ES_OK);
        std::array<std::uint8_t, 256 * 4> row{};
        ASSERT_EQ(reopened.exportBand(1.f, 6, 1, row.data()), ES_OK);
        EXPECT_EQ(row[25 * 4], 255) << file;
        EXPECT_EQ(row[25 * 4 + 1], 0) << file;
        ASSERT_EQ(reopened.closeDocument(), ES_OK);
    }
}

void checkSvgClipping(bool grouped) {
    test::TempDir dir;
    test::FakeBackend backend(0);
    esquisse::Engine engine(makeCfg(256, 256), &backend);
    ASSERT_EQ(engine.openDocument(dir.path().c_str()), ES_OK);
    ASSERT_EQ(engine.fill(15.f, 15.f, 0xFFFF0000u, 0.f, 0, false), ES_OK);
    const std::uint8_t blue[] = {0, 0, 255, 255};
    ASSERT_GT(engine.importImage(blue, 1, 1, ES_IMPORT_NORMAL, 5, 6), 0);
    const int linked = engine.addLinkedRasterLayer(1, 2);
    ASSERT_GT(linked, 0);
    ASSERT_EQ(engine.setLayerProps(linked, 1.f, ES_BLEND_NORMAL, true, false, true), ES_OK);
    if (grouped) {
        const int group = engine.groupAdd(0, 1);
        ASSERT_GT(group, 0);
        ASSERT_EQ(engine.reparentLayer(2, group, 0), ES_OK);
        ASSERT_EQ(engine.setLayerProps(group, 1.f, ES_BLEND_NORMAL, true, false, false), ES_OK);
    }
    const std::string path = dir.file("out.svg");
    ASSERT_EQ(engine.exportSvg(path.c_str(), ES_SVG_EXPORT_EMBED_RASTER), ES_OK);

    std::ifstream file(path, std::ios::binary);
    const std::string svg((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    const std::size_t start = svg.rfind("base64,");
    ASSERT_NE(start, std::string::npos);
    const std::string alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::vector<std::uint8_t> png;
    std::uint32_t bits = 0;
    int count = 0;
    for (std::size_t i = start + 7; alphabet.find(svg[i]) != std::string::npos; ++i) {
        bits = (bits << 6) | static_cast<std::uint32_t>(alphabet.find(svg[i]));
        if ((count += 6) >= 8) png.push_back(static_cast<std::uint8_t>(bits >> (count -= 8)));
    }
    formats::MemoryByteSource source(png);
    formats::PngStreamReader reader;
    ASSERT_TRUE(reader.begin(source).ok);
    std::vector<std::uint8_t> row(static_cast<std::size_t>(reader.width()) * 4u);
    for (int y = 0; y <= 6; ++y) ASSERT_TRUE(reader.readRow(row.data()).ok);
    EXPECT_EQ(row[5 * 4 + 3], 255);
    EXPECT_EQ(row[20 * 4 + 3], 0);
    ASSERT_EQ(engine.closeDocument(), ES_OK);
}

TEST(EngineV2Test, SvgRasterFallbackAppliesClippingToLinkedCopies) {
    checkSvgClipping(false);
}

TEST(EngineV2Test, SvgRasterFallbackClipsOnAnIsolatedGroup) {
    checkSvgClipping(true);
}

TEST(EngineV2Test, CanvasOperationsRefuseLayersThatWouldStayBehind) {
    test::TempDir dir;
    test::FakeBackend backend(0);
    esquisse::Engine engine(makeCfg(256, 256), &backend);
    ASSERT_EQ(engine.openDocument(dir.path().c_str()), ES_OK);
    const int moved = engine.addLayer(1);
    ASSERT_EQ(engine.setLayerRasterAffine(moved, {1.f, 0.f, 0.f, 1.f, 20.f, 0.f}), ES_OK);
    EXPECT_EQ(engine.canvasCrop(0, 0, 128, 128), ES_ERR_UNSUPPORTED);
    EXPECT_EQ(engine.canvasResize(512, 512, 4, 0), ES_ERR_UNSUPPORTED);
    EXPECT_EQ(engine.canvasTransform(0), ES_ERR_UNSUPPORTED);
    ASSERT_EQ(engine.setLayerRasterAffine(moved, {1.f, 0.f, 0.f, 1.f, 0.f, 0.f}), ES_OK);
    EXPECT_EQ(engine.canvasCrop(0, 0, 128, 128), ES_OK);
    ASSERT_EQ(engine.closeDocument(), ES_OK);
}

} // namespace
} // namespace esquisse
