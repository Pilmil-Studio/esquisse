#include <gtest/gtest.h>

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
#include "core/Engine.hpp"
#include "core/RecordCodec.hpp"
#include "doc/doc_state.hpp"
#include "esquisse_engine.h"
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
        EXPECT_NE(psdWarn[0], '\0'); // masque ignoré signalé

        DocState psdState;
        ASSERT_EQ(loadDocState(psdDocDir.path(), psdState), DocStatus::Ok);
        EXPECT_EQ(psdState.canvas_width, 64u);
        EXPECT_EQ(psdState.canvas_height, 48u);
        EXPECT_EQ(psdState.layers.size(), 2u);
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

} // namespace
} // namespace esquisse
