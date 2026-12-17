// Masques de fusion 8 bits (évolution 19, étapes 5 et 6 ; section 7.1 de la spec). Données fabriquées uniquement.
#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

#include "../doc/test_temp_dir.hpp"
#include "FakeBackend.hpp"
#include "core/RecordCodec.hpp"
#include "doc/doc_state.hpp"
#include "doc/journal.hpp"
#include "doc/tile_pack.hpp"
#include "tiles/CompressedArena.hpp"
#include "esquisse_engine.h"
#include "render_cpu/CpuRenderBackend.hpp"

namespace esquisse {
namespace {

constexpr int kW = 300;   // deux tuiles de large
constexpr int kH = 128;
constexpr std::size_t kBand = static_cast<std::size_t>(kW) * kH * 4u;
constexpr std::uint32_t kPaper = 0xF7F4EEFFu;
const float kIdentity[9] = {1.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 1.f};

using Image = std::vector<std::uint8_t>;

Image rect(int x0, int y0, int x1, int y1, std::uint32_t rgb, std::uint8_t alpha = 255) {
    Image out(kBand, 0);
    for (int y = y0; y < y1; ++y) {
        for (int x = x0; x < x1; ++x) {
            std::uint8_t* p = &out[(static_cast<std::size_t>(y) * kW + static_cast<std::size_t>(x)) * 4u];
            p[0] = static_cast<std::uint8_t>((rgb >> 16) & 0xFFu);
            p[1] = static_cast<std::uint8_t>(((rgb >> 8) & 0xFFu) ^ (x & 31));
            p[2] = static_cast<std::uint8_t>((rgb & 0xFFu) ^ (y & 31));
            p[3] = alpha;
        }
    }
    return out;
}

std::uint32_t pixel(const Image& img, int x, int y) {
    const std::uint8_t* p = &img[(static_cast<std::size_t>(y) * kW + static_cast<std::size_t>(x)) * 4u];
    return (std::uint32_t{p[0]} << 24) | (std::uint32_t{p[1]} << 16) | (std::uint32_t{p[2]} << 8) | p[3];
}

int maxDifference(const Image& a, const Image& b) {
    int worst = 0;
    for (std::size_t i = 0; i < a.size() && i < b.size(); ++i) {
        worst = std::max(worst, std::abs(static_cast<int>(a[i]) - static_cast<int>(b[i])));
    }
    return worst;
}

class Doc {
public:
    Doc() { start(); }
    ~Doc() { stop(true); }
    Doc(const Doc&) = delete;
    Doc& operator=(const Doc&) = delete;

    es_engine* e() const { return engine_; }
    const std::string& path() const { return dir_.path(); }

    void stop(bool close) {
        if (engine_ == nullptr) {
            return;
        }
        if (close) {
            EXPECT_EQ(es_doc_close(engine_), ES_OK);
        }
        es_engine_destroy(engine_);
        engine_ = nullptr;
    }
    void start() {
        es_config cfg{};
        cfg.budget_bytes = 32u * 1024u * 1024u;
        cfg.canvas_w = kW;
        cfg.canvas_h = kH;
        cfg.dp_per_px = 1.5f;
        backend_ = std::make_unique<CpuRenderBackend>();
        engine_ = es_engine_create(&cfg, backend_.get());
        EXPECT_EQ(es_gl_init(engine_), ES_OK);
        EXPECT_EQ(es_doc_open(engine_, dir_.path().c_str()), ES_OK);
        EXPECT_EQ(es_set_present_options(engine_, 0xFFF7F4EEu, 0.0f, 0, ES_GRID_NONE, 64.0f, 0u), ES_OK);
    }
    // close = false : arrêt brutal, la reprise rejoue le journal.
    void restart(bool close) {
        stop(close);
        start();
    }

    int layer(const Image& img) {
        const int id = es_import_image(e(), img.data(), kW, kH, ES_IMPORT_NORMAL);
        EXPECT_GT(id, 0);
        EXPECT_EQ(es_layer_set_active(e(), id), ES_OK);
        return id;
    }
    Image compose() const {
        Image out(kBand);
        EXPECT_EQ(es_export_band(e(), 1.0f, 0, kH, out.data()), ES_OK);
        return out;
    }
    Image screen() {
        es_render_full(e(), kIdentity);
        return backend_->screen();
    }
    es_mask_info mask(int id) const {
        es_mask_info info{};
        info.struct_size = sizeof(info);
        EXPECT_EQ(es_layer_mask_info(e(), id, &info), ES_OK);
        return info;
    }
    // Masque en pleine taille, un octet par pixel.
    std::vector<std::uint8_t> maskValues(int id) const {
        std::vector<std::uint8_t> out(static_cast<std::size_t>(kW) * kW);
        int w = 0, h = 0;
        EXPECT_EQ(es_layer_mask_thumbnail(e(), id, kW, out.data(), &w, &h), ES_OK);
        EXPECT_EQ(w, kW);
        EXPECT_EQ(h, kH);
        out.resize(static_cast<std::size_t>(kW) * kH);
        return out;
    }
    int maskAt(int id, int x, int y) const { return maskValues(id)[static_cast<std::size_t>(y) * kW + x]; }
    std::uint32_t maskTiles() const {
        es_mem_stats st{};
        es_mem_stats_get(e(), &st);
        return st.mask_tiles;
    }

private:
    test::TempDir dir_;
    std::unique_ptr<CpuRenderBackend> backend_;
    es_engine* engine_ = nullptr;
};

// Trait horizontal épais, appui maximal.
int stroke(es_engine* e, int brush, std::uint32_t color, float x0, float x1, float y, float radius = 14.f,
           float opacity = 1.f) {
    es_raw_sample first{x0, y, 0.0, 1.0f, -1.f, 0.f, 0.f};
    int rc = es_stroke_begin(e, brush, radius, color, opacity, 7u, kIdentity, &first);
    if (rc != ES_OK) {
        return rc;
    }
    std::vector<es_raw_sample> samples;
    const int steps = 24;
    for (int i = 1; i <= steps; ++i) {
        const float t = static_cast<float>(i) / steps;
        samples.push_back(es_raw_sample{x0 + (x1 - x0) * t, y, i * 16.0, 1.0f, -1.f, 0.f, 0.f});
    }
    rc = es_stroke_add(e, samples.data(), static_cast<int>(samples.size()));
    if (rc != ES_OK) {
        return rc;
    }
    es_render_front(e, kIdentity, nullptr, 0);
    return es_stroke_end(e);
}

void select(es_engine* e, float x0, float y0, float x1, float y1) {
    const float lasso[] = {x0, y0, x1, y0, x1, y1, x0, y1};
    EXPECT_EQ(es_selection_lasso(e, lasso, 4, 0), ES_OK);
}

// Calque rouge opaque sur presque toute la toile.
int redLayer(Doc& doc) { return doc.layer(rect(0, 0, 300, 128, 0xC83C28)); }

// --- Création, allocation paresseuse, suppression --------------------------------------------------------------

TEST(MaskTest, AddingAMaskAllocatesNothingAndHideAllHidesTheLayer) {
    Doc doc;
    const int id = redLayer(doc);
    const Image plain = doc.compose();
    es_mask_info info = doc.mask(id);
    EXPECT_EQ(info.present, 0);
    EXPECT_EQ(es_layer_has_mask(doc.e(), id), 0);

    ASSERT_EQ(es_layer_mask_add(doc.e(), id, ES_MASK_REVEAL_ALL), ES_OK);
    info = doc.mask(id);
    EXPECT_EQ(info.present, 1);
    EXPECT_EQ(info.enabled, 1);
    EXPECT_EQ(info.default_value, 255);
    EXPECT_EQ(info.tiles, 0u);
    EXPECT_EQ(doc.maskTiles(), 0u);
    EXPECT_EQ(es_layer_has_mask(doc.e(), id), 1);
    EXPECT_EQ(doc.compose(), plain);
    EXPECT_EQ(es_layer_mask_add(doc.e(), id, ES_MASK_HIDE_ALL), ES_ERR_STATE);
    EXPECT_EQ(es_layer_mask_add(doc.e(), 999, ES_MASK_HIDE_ALL), ES_ERR_ARGUMENT);

    ASSERT_EQ(es_layer_mask_remove(doc.e(), id, 0), ES_OK);
    EXPECT_EQ(es_layer_mask_remove(doc.e(), id, 0), ES_ERR_STATE);
    ASSERT_EQ(es_layer_mask_add(doc.e(), id, ES_MASK_HIDE_ALL), ES_OK);
    EXPECT_EQ(doc.mask(id).default_value, 0);
    EXPECT_EQ(doc.maskTiles(), 0u);
    EXPECT_EQ(pixel(doc.compose(), 30, 20), kPaper);
    EXPECT_EQ(maxDifference(doc.screen(), doc.compose()), 0);
    ASSERT_EQ(es_undo(doc.e()), 1);
    EXPECT_EQ(es_layer_has_mask(doc.e(), id), 0);
    EXPECT_EQ(doc.compose(), plain);
    ASSERT_EQ(es_redo(doc.e()), 1);
    EXPECT_EQ(pixel(doc.compose(), 30, 20), kPaper);
    EXPECT_EQ(es_layer_mask_add(doc.e(), 1, ES_MASK_FROM_SELECTION), ES_ERR_STATE);   // sans sélection
}

// --- Cible Masque : pinceau -----------------------------------------------------------------------------------

TEST(MaskTest, BlackHidesWhiteRevealsGrayHalfAndEraserReveals) {
    Doc doc;
    const int id = redLayer(doc);
    const Image plain = doc.compose();
    EXPECT_EQ(es_edit_target_get(doc.e()), ES_TARGET_PIXELS);
    EXPECT_EQ(es_edit_target_set(doc.e(), ES_TARGET_MASK), ES_ERR_STATE);
    ASSERT_EQ(es_layer_mask_add(doc.e(), id, ES_MASK_REVEAL_ALL), ES_OK);
    ASSERT_EQ(es_edit_target_set(doc.e(), ES_TARGET_MASK), ES_OK);
    EXPECT_EQ(es_edit_target_get(doc.e()), ES_TARGET_MASK);

    ASSERT_EQ(stroke(doc.e(), ES_BRUSH_PEN, 0x000000u, 40.f, 200.f, 64.f), ES_OK);
    const Image hidden = doc.compose();
    EXPECT_EQ(doc.maskAt(id, 100, 64), 0);
    EXPECT_EQ(doc.maskAt(id, 100, 10), 255);
    EXPECT_EQ(pixel(hidden, 100, 64), kPaper);
    EXPECT_EQ(pixel(hidden, 100, 10), pixel(plain, 100, 10));
    EXPECT_GT(doc.mask(id).tiles, 0u);
    EXPECT_EQ(doc.maskTiles(), doc.mask(id).tiles);
    EXPECT_LE(maxDifference(doc.screen(), hidden), 1);

    ASSERT_EQ(es_undo(doc.e()), 1);
    EXPECT_EQ(doc.compose(), plain);
    EXPECT_EQ(doc.maskTiles(), 0u);
    ASSERT_EQ(es_redo(doc.e()), 1);
    EXPECT_EQ(doc.compose(), hidden);

    // Gris moyen : luminance Rec. 709 de (128, 128, 128).
    ASSERT_EQ(stroke(doc.e(), ES_BRUSH_PEN, 0x808080u, 40.f, 200.f, 64.f), ES_OK);
    EXPECT_EQ(doc.maskAt(id, 100, 64), 128);
    // Vert pur : 0,7152 × 255 = 182.
    ASSERT_EQ(stroke(doc.e(), ES_BRUSH_PEN, 0x00FF00u, 40.f, 200.f, 64.f), ES_OK);
    EXPECT_EQ(doc.maskAt(id, 100, 64), 182);
    ASSERT_EQ(stroke(doc.e(), ES_BRUSH_PEN, 0xFFFFFFu, 40.f, 100.f, 64.f), ES_OK);
    EXPECT_EQ(doc.maskAt(id, 70, 64), 255);
    // La gomme révèle, quelle que soit la couleur.
    ASSERT_EQ(stroke(doc.e(), ES_BRUSH_ERASER, 0x000000u, 120.f, 200.f, 64.f), ES_OK);
    EXPECT_EQ(doc.maskAt(id, 160, 64), 255);
    EXPECT_LE(maxDifference(doc.screen(), doc.compose()), 1);

    // Les pixels du calque n'ont pas changé.
    ASSERT_EQ(es_layer_mask_set_enabled(doc.e(), id, 0), ES_OK);
    EXPECT_EQ(doc.compose(), plain);
    EXPECT_EQ(doc.mask(id).enabled, 0);
    ASSERT_EQ(es_undo(doc.e()), 1);
    EXPECT_EQ(doc.mask(id).enabled, 1);
    ASSERT_EQ(es_redo(doc.e()), 1);
    EXPECT_EQ(doc.compose(), plain);
}

TEST(MaskTest, SmudgeIsRefusedAndTheTargetFollowsTheActiveLayerAndTheMask) {
    Doc doc;
    const int id = redLayer(doc);
    ASSERT_EQ(es_layer_mask_add(doc.e(), id, ES_MASK_REVEAL_ALL), ES_OK);
    ASSERT_EQ(es_edit_target_set(doc.e(), ES_TARGET_MASK), ES_OK);
    const int steps = es_history_count(doc.e());
    EXPECT_EQ(stroke(doc.e(), ES_BRUSH_SMUDGE, 0x000000u, 40.f, 100.f, 64.f), ES_ERR_UNSUPPORTED);
    EXPECT_EQ(es_history_count(doc.e()), steps);
    EXPECT_EQ(es_edit_target_set(doc.e(), 7), ES_ERR_ARGUMENT);

    ASSERT_EQ(es_layer_set_active(doc.e(), 1), ES_OK);
    EXPECT_EQ(es_edit_target_get(doc.e()), ES_TARGET_PIXELS);
    ASSERT_EQ(es_layer_set_active(doc.e(), id), ES_OK);
    EXPECT_EQ(es_edit_target_get(doc.e()), ES_TARGET_PIXELS);

    ASSERT_EQ(es_edit_target_set(doc.e(), ES_TARGET_MASK), ES_OK);
    ASSERT_EQ(es_layer_mask_remove(doc.e(), id, 0), ES_OK);
    EXPECT_EQ(es_edit_target_get(doc.e()), ES_TARGET_PIXELS);
    ASSERT_EQ(es_undo(doc.e()), 1);
    EXPECT_EQ(es_edit_target_get(doc.e()), ES_TARGET_PIXELS);

    ASSERT_EQ(es_edit_target_set(doc.e(), ES_TARGET_MASK), ES_OK);
    es_raw_sample first{40.f, 64.f, 0.0, 1.0f, -1.f, 0.f, 0.f};
    ASSERT_EQ(es_stroke_begin(doc.e(), ES_BRUSH_PEN, 10.f, 0u, 1.f, 1u, kIdentity, &first), ES_OK);
    EXPECT_EQ(es_edit_target_set(doc.e(), ES_TARGET_PIXELS), ES_ERR_STATE);
    ASSERT_EQ(es_stroke_cancel(doc.e()), ES_OK);
    EXPECT_EQ(doc.maskTiles(), 0u);
}

// --- Remplissage, effacement, inversion, libération ------------------------------------------------------------

TEST(MaskTest, FillSelectionEraseAndInvertAndTilesReturningToDefaultAreFreed) {
    Doc doc;
    const int id = redLayer(doc);
    const Image plain = doc.compose();
    // Le verrou alpha ne s'applique pas au masque.
    ASSERT_EQ(es_layer_set_props(doc.e(), id, 1.f, ES_BLEND_NORMAL, 1, 1, 0), ES_OK);
    ASSERT_EQ(es_layer_mask_add(doc.e(), id, ES_MASK_REVEAL_ALL), ES_OK);
    ASSERT_EQ(es_edit_target_set(doc.e(), ES_TARGET_MASK), ES_OK);

    ASSERT_EQ(es_fill(doc.e(), 20.f, 20.f, 0xFF000000u, 0.f, 0, 0), ES_OK);
    EXPECT_EQ(doc.maskTiles(), 2u);
    EXPECT_EQ(doc.maskAt(id, 299, 127), 0);
    EXPECT_EQ(pixel(doc.compose(), 20, 20), kPaper);
    ASSERT_EQ(es_fill(doc.e(), 20.f, 20.f, 0xFFFFFFFFu, 0.f, 0, 0), ES_OK);
    EXPECT_EQ(doc.maskTiles(), 0u);   // redevenues égales à mask_default
    EXPECT_EQ(doc.compose(), plain);
    ASSERT_EQ(es_undo(doc.e()), 1);
    EXPECT_EQ(doc.maskTiles(), 2u);
    ASSERT_EQ(es_redo(doc.e()), 1);
    EXPECT_EQ(doc.maskTiles(), 0u);

    select(doc.e(), 10.f, 10.f, 50.f, 50.f);
    ASSERT_EQ(es_selection_erase(doc.e()), ES_OK);   // niveau 0 dans la sélection
    EXPECT_EQ(doc.maskAt(id, 30, 30), 0);
    EXPECT_EQ(doc.maskAt(id, 60, 30), 255);
    EXPECT_EQ(doc.maskTiles(), 1u);
    const Image erased = doc.compose();
    EXPECT_EQ(pixel(erased, 30, 30), kPaper);
    ASSERT_EQ(es_fill(doc.e(), 30.f, 30.f, 0xFF404040u, 0.f, 0, 0), ES_OK);   // limité à la sélection
    EXPECT_EQ(doc.maskAt(id, 30, 30), 0x40);
    EXPECT_EQ(doc.maskAt(id, 60, 30), 255);
    ASSERT_EQ(es_undo(doc.e()), 1);
    EXPECT_EQ(doc.compose(), erased);
    ASSERT_EQ(es_selection_clear(doc.e()), ES_OK);

    ASSERT_EQ(es_layer_mask_invert(doc.e(), id), ES_OK);
    EXPECT_EQ(doc.mask(id).default_value, 0);
    EXPECT_EQ(doc.mask(id).tiles, 1u);   // la tuile absente reste absente
    EXPECT_EQ(doc.maskAt(id, 30, 30), 255);
    EXPECT_EQ(doc.maskAt(id, 60, 30), 0);
    EXPECT_EQ(doc.maskAt(id, 290, 30), 0);
    EXPECT_LE(maxDifference(doc.screen(), doc.compose()), 1);
    ASSERT_EQ(es_undo(doc.e()), 1);
    EXPECT_EQ(doc.compose(), erased);
    ASSERT_EQ(es_redo(doc.e()), 1);
    EXPECT_EQ(doc.maskAt(id, 290, 30), 0);
}

// --- Sélection, application, contrat hérité --------------------------------------------------------------------

TEST(MaskTest, FromSelectionApplyAndTheLegacySetMaskCall) {
    Doc doc;
    const int id = redLayer(doc);
    const Image plain = doc.compose();
    EXPECT_EQ(es_layer_set_mask(doc.e(), id, 1), ES_ERR_STATE);
    select(doc.e(), 10.f, 10.f, 100.f, 100.f);
    ASSERT_EQ(es_layer_set_mask(doc.e(), id, 1), ES_OK);
    const Image masked = doc.compose();
    EXPECT_EQ(pixel(masked, 30, 30), pixel(plain, 30, 30));
    EXPECT_EQ(pixel(masked, 280, 30), kPaper);
    EXPECT_EQ(doc.maskAt(id, 30, 30), 255);
    EXPECT_EQ(doc.maskAt(id, 280, 30), 0);
    EXPECT_EQ(es_layer_has_mask(doc.e(), id), 1);

    // Un masque existant est remplacé.
    select(doc.e(), 200.f, 10.f, 290.f, 100.f);
    ASSERT_EQ(es_layer_set_mask(doc.e(), id, 1), ES_OK);
    EXPECT_EQ(doc.maskAt(id, 30, 30), 0);
    EXPECT_EQ(doc.maskAt(id, 250, 30), 255);
    ASSERT_EQ(es_undo(doc.e()), 1);
    EXPECT_EQ(doc.compose(), masked);

    // Appliquer : mêmes pixels composés, plus de masque.
    ASSERT_EQ(es_layer_mask_remove(doc.e(), id, 1), ES_OK);
    EXPECT_EQ(es_layer_has_mask(doc.e(), id), 0);
    EXPECT_EQ(doc.maskTiles(), 0u);
    EXPECT_EQ(doc.compose(), masked);
    EXPECT_EQ(maxDifference(doc.screen(), masked), 0);
    ASSERT_EQ(es_undo(doc.e()), 1);
    EXPECT_EQ(es_layer_has_mask(doc.e(), id), 1);
    EXPECT_EQ(doc.compose(), masked);
    ASSERT_EQ(es_redo(doc.e()), 1);
    EXPECT_EQ(doc.compose(), masked);
    ASSERT_EQ(es_undo(doc.e()), 1);

    ASSERT_EQ(es_layer_set_mask(doc.e(), id, 0), ES_OK);
    EXPECT_EQ(doc.compose(), plain);
    EXPECT_EQ(es_layer_set_mask(doc.e(), id, 0), ES_OK);   // sans masque : sans effet
    ASSERT_EQ(es_selection_set_veil(doc.e(), 0.5f), ES_OK);
}

// --- Duplication, fusion, transformation liée, écrêtage --------------------------------------------------------

TEST(MaskTest, DuplicateCopiesTheMaskAndMergeDownBakesBothMasks) {
    Doc doc;
    const int lower = doc.layer(rect(0, 0, 200, 128, 0x2878C8));
    select(doc.e(), 0.f, 0.f, 150.f, 128.f);
    ASSERT_EQ(es_layer_set_mask(doc.e(), lower, 1), ES_OK);
    const int upper = doc.layer(rect(50, 0, 300, 128, 0x64B450, 200));
    select(doc.e(), 100.f, 20.f, 260.f, 90.f);
    ASSERT_EQ(es_layer_set_mask(doc.e(), upper, 1), ES_OK);
    ASSERT_EQ(es_selection_clear(doc.e()), ES_OK);
    const Image two = doc.compose();

    const int copy = es_layer_duplicate(doc.e(), upper);
    ASSERT_GT(copy, 0);
    EXPECT_EQ(doc.maskValues(copy), doc.maskValues(upper));
    EXPECT_EQ(doc.mask(copy).default_value, doc.mask(upper).default_value);
    const Image three = doc.compose();
    ASSERT_EQ(es_undo(doc.e()), 1);
    EXPECT_EQ(es_layer_count(doc.e()), 3);
    EXPECT_EQ(doc.compose(), two);
    ASSERT_EQ(es_redo(doc.e()), 1);
    EXPECT_EQ(doc.compose(), three);
    ASSERT_EQ(es_undo(doc.e()), 1);
    const std::uint32_t tiles = doc.maskTiles();

    ASSERT_EQ(es_layer_merge_down(doc.e(), upper), ES_OK);
    EXPECT_EQ(es_layer_count(doc.e()), 2);
    EXPECT_EQ(es_layer_has_mask(doc.e(), lower), 0);
    EXPECT_EQ(doc.maskTiles(), 0u);
    EXPECT_LE(maxDifference(doc.compose(), two), 1);
    const Image merged = doc.compose();
    EXPECT_EQ(maxDifference(doc.screen(), merged), 0);
    ASSERT_EQ(es_undo(doc.e()), 1);
    EXPECT_EQ(es_layer_count(doc.e()), 3);
    EXPECT_EQ(es_layer_has_mask(doc.e(), lower), 1);
    EXPECT_EQ(es_layer_has_mask(doc.e(), upper), 1);
    EXPECT_EQ(doc.maskTiles(), tiles);
    EXPECT_EQ(doc.compose(), two);
    ASSERT_EQ(es_redo(doc.e()), 1);
    EXPECT_EQ(doc.compose(), merged);
}

TEST(MaskTest, TransformAndFlipMoveTheLinkedMaskInOneStep) {
    Doc doc;
    const int id = doc.layer(rect(20, 20, 120, 100, 0xC83C28));
    select(doc.e(), 20.f, 20.f, 70.f, 100.f);
    ASSERT_EQ(es_layer_set_mask(doc.e(), id, 1), ES_OK);
    ASSERT_EQ(es_selection_clear(doc.e()), ES_OK);
    const Image before = doc.compose();
    const std::vector<std::uint8_t> maskBefore = doc.maskValues(id);

    ASSERT_EQ(es_transform_begin(doc.e()), ES_OK);
    const float shift[6] = {1.f, 0.f, 0.f, 1.f, 150.f, 8.f};
    ASSERT_EQ(es_transform_update(doc.e(), shift), ES_OK);
    ASSERT_EQ(es_transform_commit(doc.e()), ES_OK);
    const Image moved = doc.compose();
    for (const int x : {25, 60, 69, 70, 100}) {
        EXPECT_EQ(pixel(moved, x + 150, 58), pixel(before, x, 50)) << x;
    }
    EXPECT_EQ(doc.maskAt(id, 180, 58), 255);
    EXPECT_EQ(doc.maskAt(id, 250, 58), 0);   // zone masquée, déplacée avec le contenu
    EXPECT_EQ(doc.maskAt(id, 30, 30), 255);  // hors de l'ancien masque : mask_default
    EXPECT_LE(maxDifference(doc.screen(), moved), 1);
    ASSERT_EQ(es_undo(doc.e()), 1);
    EXPECT_EQ(doc.compose(), before);
    EXPECT_EQ(doc.maskValues(id), maskBefore);
    ASSERT_EQ(es_redo(doc.e()), 1);
    EXPECT_EQ(doc.compose(), moved);
    ASSERT_EQ(es_undo(doc.e()), 1);

    ASSERT_EQ(es_layer_flip(doc.e(), id, 1), ES_OK);
    const Image flipped = doc.compose();
    for (const int x : {25, 60, 69, 70, 100}) {
        EXPECT_EQ(pixel(flipped, kW - 1 - x, 50) >> 24, pixel(before, x, 50) >> 24) << x;
        EXPECT_EQ(doc.maskAt(id, kW - 1 - x, 50), maskBefore[50u * kW + static_cast<unsigned>(x)]) << x;
    }
    ASSERT_EQ(es_undo(doc.e()), 1);
    EXPECT_EQ(doc.compose(), before);
    EXPECT_EQ(doc.maskValues(id), maskBefore);
    ASSERT_EQ(es_layer_flip(doc.e(), id, 0), ES_OK);
    EXPECT_EQ(doc.maskAt(id, 25, kH - 1 - 50), maskBefore[50u * kW + 25u]);
}

TEST(MaskTest, AMaskOnTheClippingBaseAlsoMasksTheClippedLayer) {
    Doc doc;
    const int base = doc.layer(rect(0, 0, 200, 128, 0x2878C8));
    const int clipped = doc.layer(rect(0, 0, 300, 128, 0x64B450));
    ASSERT_EQ(es_layer_set_props(doc.e(), clipped, 1.f, ES_BLEND_NORMAL, 1, 0, 1), ES_OK);
    const Image before = doc.compose();
    select(doc.e(), 0.f, 0.f, 100.f, 128.f);
    ASSERT_EQ(es_layer_set_mask(doc.e(), base, 1), ES_OK);
    ASSERT_EQ(es_selection_clear(doc.e()), ES_OK);
    const Image masked = doc.compose();
    EXPECT_EQ(pixel(masked, 50, 60), pixel(before, 50, 60));
    EXPECT_EQ(pixel(masked, 150, 60), kPaper);
    EXPECT_LE(maxDifference(doc.screen(), masked), 1);
    // Fusion du calque écrêté sur sa base : même apparence.
    ASSERT_EQ(es_layer_merge_down(doc.e(), clipped), ES_OK);
    EXPECT_LE(maxDifference(doc.compose(), masked), 1);
    ASSERT_EQ(es_undo(doc.e()), 1);
    EXPECT_EQ(doc.compose(), masked);
}

// --- Masque de groupe -------------------------------------------------------------------------------------------

TEST(MaskTest, GroupMaskIsPaintedThroughTheTargetNodeAndSurvivesFlatten) {
    Doc doc;
    const int low = doc.layer(rect(0, 0, 300, 128, 0x2878C8));
    const int top = doc.layer(rect(0, 0, 300, 128, 0x64B450, 160));
    const int group = es_group_wrap(doc.e(), &top, 1);
    ASSERT_GT(group, 0);
    ASSERT_EQ(es_layer_set_props(doc.e(), group, 1.f, ES_BLEND_NORMAL, 1, 0, 0), ES_OK);
    const Image before = doc.compose();
    ASSERT_EQ(es_layer_mask_add(doc.e(), group, ES_MASK_REVEAL_ALL), ES_OK);
    EXPECT_EQ(es_layer_mask_remove(doc.e(), group, 1), ES_ERR_UNSUPPORTED);
    EXPECT_EQ(es_edit_target_set(doc.e(), ES_TARGET_MASK), ES_ERR_STATE);   // le calque actif n'a pas de masque
    EXPECT_EQ(es_edit_target_set_node(doc.e(), 999), ES_ERR_ARGUMENT);
    ASSERT_EQ(es_edit_target_set_node(doc.e(), group), ES_OK);
    ASSERT_EQ(es_edit_target_set(doc.e(), ES_TARGET_MASK), ES_OK);
    ASSERT_EQ(stroke(doc.e(), ES_BRUSH_PEN, 0x000000u, 40.f, 260.f, 64.f), ES_OK);
    const Image painted = doc.compose();
    EXPECT_EQ(doc.maskAt(group, 100, 64), 0);
    EXPECT_EQ(es_layer_has_mask(doc.e(), top), 0);
    EXPECT_NE(pixel(painted, 100, 64), pixel(before, 100, 64));
    EXPECT_EQ(pixel(painted, 100, 10), pixel(before, 100, 10));
    // Le calque actif est dans le groupe : l'affichage applique quand même le masque.
    EXPECT_LE(maxDifference(doc.screen(), painted), 2);
    ASSERT_EQ(es_layer_set_active(doc.e(), low), ES_OK);
    EXPECT_LE(maxDifference(doc.screen(), painted), 2);

    const int flat = es_group_flatten(doc.e(), group);
    ASSERT_GT(flat, 0);
    EXPECT_EQ(es_layer_has_mask(doc.e(), flat), 1);
    EXPECT_EQ(doc.maskAt(flat, 100, 64), 0);
    EXPECT_LE(maxDifference(doc.compose(), painted), 1);
    ASSERT_EQ(es_undo(doc.e()), 1);
    EXPECT_EQ(doc.compose(), painted);
    EXPECT_EQ(doc.maskAt(group, 100, 64), 0);
    ASSERT_EQ(es_redo(doc.e()), 1);
    EXPECT_LE(maxDifference(doc.compose(), painted), 1);
    ASSERT_EQ(es_undo(doc.e()), 1);

    const std::uint32_t tiles = doc.maskTiles();
    ASSERT_EQ(es_group_ungroup(doc.e(), group), ES_OK);
    EXPECT_EQ(doc.maskTiles(), 0u);
    EXPECT_EQ(doc.compose(), before);
    ASSERT_EQ(es_undo(doc.e()), 1);
    EXPECT_EQ(doc.maskTiles(), tiles);
    EXPECT_EQ(doc.compose(), painted);
}

// --- Journal et historique persisté ------------------------------------------------------------------------------

TEST(MaskTest, ExchangeFormatsKeepNestedGroupsAndPsdKeepsEditableMasks) {
    Doc doc;
    const int child = redLayer(doc);
    ASSERT_EQ(es_layer_set_name(doc.e(), child, "Encre"), ES_OK);
    ASSERT_EQ(es_layer_set_props(doc.e(), child, 1.f, ES_BLEND_DIFFERENCE, 1, 0, 0), ES_OK);
    const int inner = es_group_wrap(doc.e(), &child, 1);
    ASSERT_GT(inner, 0);
    const int outer = es_group_wrap(doc.e(), &inner, 1);
    ASSERT_GT(outer, 0);
    ASSERT_EQ(es_layer_set_name(doc.e(), inner, "Dessin"), ES_OK);
    ASSERT_EQ(es_layer_set_name(doc.e(), outer, "Page"), ES_OK);
    ASSERT_EQ(es_group_set_expanded(doc.e(), inner, 0), ES_OK);

    ASSERT_EQ(es_layer_mask_add(doc.e(), outer, ES_MASK_REVEAL_ALL), ES_OK);
    ASSERT_EQ(es_edit_target_set_node(doc.e(), outer), ES_OK);
    ASSERT_EQ(es_edit_target_set(doc.e(), ES_TARGET_MASK), ES_OK);
    select(doc.e(), 230.f, 10.f, 280.f, 50.f);
    ASSERT_EQ(es_selection_erase(doc.e()), ES_OK);
    ASSERT_EQ(es_selection_clear(doc.e()), ES_OK);
    ASSERT_EQ(es_layer_mask_add(doc.e(), child, ES_MASK_HIDE_ALL), ES_OK);
    ASSERT_EQ(es_layer_mask_set_enabled(doc.e(), child, 0), ES_OK);

    esquisse::test::TempDir files;
    const std::string psd = files.file("dessin.psd");
    const std::string ora = files.file("dessin.ora");
    ASSERT_EQ(es_export_psd(doc.e(), psd.c_str()), ES_OK);
    ASSERT_EQ(es_export_ora(doc.e(), ora.c_str()), ES_OK);

    for (const bool isPsd : {true, false}) {
        for (const int maxSide : {300, 150}) {
            if (!isPsd && maxSide == 150) continue;
            SCOPED_TRACE(isPsd);
            SCOPED_TRACE(maxSide);
            esquisse::test::TempDir imported;
            const std::string& path = isPsd ? psd : ora;
            ASSERT_EQ(es_import_document(path.c_str(), imported.path().c_str(), maxSide, nullptr, 0), ES_OK);
            DocState state;
            ASSERT_EQ(loadDocState(imported.path(), state), DocStatus::Ok);
            ASSERT_EQ(state.layers.size(), 4u);
            const auto& root = state.layers[1];
            const auto& group = state.layers[2];
            const auto& ink = state.layers[3];
            ASSERT_TRUE(root.isGroup());
            ASSERT_TRUE(group.isGroup());
            EXPECT_EQ(root.name, "Page");
            EXPECT_EQ(group.name, "Dessin");
            EXPECT_EQ(group.parent_id, root.id);
            EXPECT_EQ(ink.name, "Encre");
            EXPECT_EQ(ink.parent_id, group.id);
            EXPECT_EQ(ink.blend_mode, ES_BLEND_DIFFERENCE);
            if (isPsd) {
                EXPECT_NE(group.group_flags & kNodeFlagCollapsed, 0);
                EXPECT_NE(root.group_flags & kNodeFlagMaskEnabled, 0);
                EXPECT_NE(ink.group_flags & kNodeFlagHasMask, 0);
                EXPECT_EQ(ink.group_flags & kNodeFlagMaskEnabled, 0);
                EXPECT_EQ(ink.mask_default, 0);
                TilePack pack;
                ASSERT_EQ(pack.open(imported.file(state.pack_filename)), DocStatus::Ok);
                const int scale = kW / maxSide;
                for (const int originalX : {242, 272}) {
                    const int x = originalX / scale;
                    const int y = 30 / scale;
                    const TileKey key = makeTileKey(static_cast<std::uint16_t>(root.id), x / 256, y / 256)
                                        | kLayerMask8Plane;
                    const auto tile = state.tile_index.find(key);
                    ASSERT_NE(tile, state.tile_index.end());
                    std::vector<std::uint8_t> block, pixels(kMaskTileBytes);
                    ASSERT_TRUE(pack.get(tile->second, block));
                    ASSERT_TRUE(CompressedArena::decompressPayload(block, pixels.data(), pixels.size()));
                    EXPECT_EQ(pixels[static_cast<std::size_t>(y) * 256u + x % 256], 0);
                    EXPECT_EQ(pixels[x % 256], 255);
                }
            } else {
                EXPECT_EQ(root.group_flags & kNodeFlagHasMask, 0);
                EXPECT_EQ(ink.group_flags & kNodeFlagHasMask, 0);
            }
        }
    }
}

TEST(MaskTest, JournalReplayAndCheckpointKeepEveryMaskOperation) {
    Doc doc;
    const int id = redLayer(doc);
    const Image plain = doc.compose();
    ASSERT_EQ(es_doc_checkpoint(doc.e()), ES_OK);
    ASSERT_EQ(es_layer_mask_add(doc.e(), id, ES_MASK_REVEAL_ALL), ES_OK);
    ASSERT_EQ(es_edit_target_set(doc.e(), ES_TARGET_MASK), ES_OK);
    ASSERT_EQ(stroke(doc.e(), ES_BRUSH_PEN, 0x000000u, 40.f, 260.f, 40.f), ES_OK);
    ASSERT_EQ(es_fill(doc.e(), 20.f, 100.f, 0xFF808080u, 0.f, 0, 0), ES_OK);
    select(doc.e(), 100.f, 80.f, 200.f, 120.f);
    ASSERT_EQ(es_selection_erase(doc.e()), ES_OK);
    ASSERT_EQ(es_selection_clear(doc.e()), ES_OK);
    ASSERT_EQ(es_layer_mask_invert(doc.e(), id), ES_OK);
    ASSERT_EQ(es_transform_begin(doc.e()), ES_OK);
    const float shift[6] = {1.f, 0.f, 0.f, 1.f, 13.f, -7.f};
    ASSERT_EQ(es_transform_update(doc.e(), shift), ES_OK);
    ASSERT_EQ(es_transform_commit(doc.e()), ES_OK);
    const int copy = es_layer_duplicate(doc.e(), id);
    ASSERT_GT(copy, 0);
    ASSERT_EQ(es_layer_mask_set_enabled(doc.e(), copy, 0), ES_OK);
    const Image expected = doc.compose();
    const std::vector<std::uint8_t> mask = doc.maskValues(id);
    const std::uint32_t tiles = doc.maskTiles();

    doc.restart(false);   // arrêt brutal : tout le journal depuis le checkpoint est rejoué
    EXPECT_EQ(doc.compose(), expected);
    EXPECT_EQ(doc.maskValues(id), mask);
    EXPECT_EQ(doc.maskTiles(), tiles);
    EXPECT_EQ(doc.mask(copy).enabled, 0);
    EXPECT_EQ(es_edit_target_get(doc.e()), ES_TARGET_PIXELS);
    EXPECT_EQ(maxDifference(doc.screen(), expected), 0);

    doc.restart(true);
    EXPECT_EQ(doc.compose(), expected);
    EXPECT_EQ(doc.maskTiles(), tiles);
}

TEST(MaskTest, MaskStepsStayUndoableAfterCloseAndReopen) {
    Doc doc;
    const int id = redLayer(doc);
    const Image plain = doc.compose();
    ASSERT_EQ(es_layer_mask_add(doc.e(), id, ES_MASK_HIDE_ALL), ES_OK);
    const Image hidden = doc.compose();
    ASSERT_EQ(es_edit_target_set(doc.e(), ES_TARGET_MASK), ES_OK);
    ASSERT_EQ(stroke(doc.e(), ES_BRUSH_PEN, 0xFFFFFFu, 40.f, 260.f, 64.f), ES_OK);
    const Image revealed = doc.compose();
    ASSERT_EQ(es_layer_mask_set_enabled(doc.e(), id, 0), ES_OK);
    doc.restart(true);
    EXPECT_EQ(doc.compose(), plain);
    ASSERT_EQ(es_undo(doc.e()), 1);
    EXPECT_EQ(doc.compose(), revealed);
    ASSERT_EQ(es_undo(doc.e()), 1);
    EXPECT_EQ(doc.compose(), hidden);
    EXPECT_EQ(doc.maskTiles(), 0u);
    ASSERT_EQ(es_undo(doc.e()), 1);
    EXPECT_EQ(es_layer_has_mask(doc.e(), id), 0);
    EXPECT_EQ(doc.compose(), plain);
}

TEST(MaskTest, ReplayAppliesAMaskBeforeTheFollowingPixelStroke) {
    Doc doc;
    const int id = redLayer(doc);
    ASSERT_EQ(es_doc_checkpoint(doc.e()), ES_OK);
    select(doc.e(), 0.f, 0.f, 150.f, 128.f);
    ASSERT_EQ(es_layer_set_mask(doc.e(), id, 1), ES_OK);
    ASSERT_EQ(es_selection_clear(doc.e()), ES_OK);
    ASSERT_EQ(es_layer_flip(doc.e(), id, 1), ES_OK);
    ASSERT_EQ(es_layer_mask_remove(doc.e(), id, 1), ES_OK);
    ASSERT_EQ(stroke(doc.e(), ES_BRUSH_PEN, 0x2878C8u, 40.f, 260.f, 64.f), ES_OK);
    const Image expected = doc.compose();
    EXPECT_EQ(pixel(expected, 20, 20), kPaper);
    EXPECT_NE(pixel(expected, 280, 20), kPaper);
    doc.restart(false);
    EXPECT_EQ(doc.compose(), expected);
    EXPECT_EQ(es_layer_has_mask(doc.e(), id), 0);
    EXPECT_EQ(maxDifference(doc.screen(), expected), 0);
}

// Journal d'avant les masques 8 bits : LAYER_OP SetMask (7) et TRANSFORM sans with_mask.
TEST(MaskTest, OldJournalRecordsReplayAsAnEightBitMaskThatTheOldTransformLeavesInPlace) {
    Doc doc;
    const int id = redLayer(doc);
    const Image plain = doc.compose();
    ASSERT_EQ(es_doc_checkpoint(doc.e()), ES_OK);
    doc.stop(false);

    SelectionDesc selection;
    selection.whole = false;
    SelectionPolygon polygon;
    polygon.xy = {10.f, 10.f, 150.f, 10.f, 150.f, 100.f, 10.f, 100.f};
    selection.polys.push_back(polygon);
    {
        JournalWriter journal;
        ASSERT_EQ(journal.open(doc.path() + "/journal.bin"), DocStatus::Ok);
        LayerOpPayload op{};
        op.op = LayerOpKind::SetMask;
        op.layerId = static_cast<std::uint32_t>(id);
        op.mask = selection;
        ASSERT_EQ(journal.append(RecordType::LAYER_OP, 1000, encodeLayerOp(op)), DocStatus::Ok);
        TransformRecord tr;
        tr.layerId = static_cast<std::uint32_t>(id);
        tr.m[4] = 40.f;
        const std::vector<std::uint8_t> bytes = encodeTransform(tr);
        EXPECT_EQ(bytes[0], kSelectionRecordVersion);
        ASSERT_EQ(journal.append(RecordType::TRANSFORM, 1001, bytes), DocStatus::Ok);
        journal.close();
    }
    doc.start();
    EXPECT_EQ(es_layer_has_mask(doc.e(), id), 1);
    EXPECT_EQ(doc.maskAt(id, 100, 50), 255);
    EXPECT_EQ(doc.maskAt(id, 160, 50), 0);
    EXPECT_EQ(pixel(doc.compose(), 160, 50), kPaper);
    ASSERT_EQ(es_undo(doc.e()), 1);   // transformation
    ASSERT_EQ(es_undo(doc.e()), 1);   // masque
    EXPECT_EQ(es_layer_has_mask(doc.e(), id), 0);
    EXPECT_EQ(doc.compose(), plain);
}

TEST(MaskTest, NewRecordFieldsRoundTripAndTruncatedPayloadsAreRefused) {
    StrokeBeginPayload begin;
    begin.layerId = 3;
    begin.targetMask = true;
    begin.params.mixRatio = 0.f;
    FillPayload fill;
    fill.layerId = 3;
    fill.targetMask = true;
    SelectionEraseRecord erase;
    erase.layerId = 3;
    erase.targetMask = true;
    TransformRecord transform;
    transform.withMask = true;
    LayerOpPayload add{};
    add.op = LayerOpKind::MaskAdd;
    add.layerId = 3;
    add.maskMode = ES_MASK_HIDE_ALL;
    LayerOpPayload duplicate{};
    duplicate.op = LayerOpKind::Duplicate;
    duplicate.layerId = 3;
    duplicate.ids = {7, 8};

    StrokeBeginPayload beginOut;
    ASSERT_TRUE(decodeStrokeBegin(encodeStrokeBegin(begin), beginOut));
    EXPECT_TRUE(beginOut.targetMask);
    FillPayload fillOut;
    ASSERT_TRUE(decodeFill(encodeFill(fill), fillOut));
    EXPECT_TRUE(fillOut.targetMask);
    SelectionEraseRecord eraseOut;
    ASSERT_TRUE(decodeSelectionErase(encodeSelectionErase(erase), eraseOut));
    EXPECT_TRUE(eraseOut.targetMask);
    TransformRecord transformOut;
    ASSERT_TRUE(decodeTransform(encodeTransform(transform), transformOut));
    EXPECT_TRUE(transformOut.withMask);
    LayerOpPayload opOut{};
    ASSERT_TRUE(decodeLayerOp(encodeLayerOp(add), opOut));
    EXPECT_EQ(opOut.maskMode, ES_MASK_HIDE_ALL);
    ASSERT_TRUE(decodeLayerOp(encodeLayerOp(duplicate), opOut));
    EXPECT_EQ(opOut.ids, duplicate.ids);

    for (const std::vector<std::uint8_t>& full :
         {encodeStrokeBegin(begin), encodeFill(fill), encodeSelectionErase(erase), encodeTransform(transform),
          encodeLayerOp(add), encodeLayerOp(duplicate)}) {
        const std::vector<std::uint8_t> cut(full.begin(), full.end() - 1);
        EXPECT_FALSE(decodeStrokeBegin(cut, beginOut) && beginOut.targetMask);
        EXPECT_FALSE(decodeFill(cut, fillOut) && fillOut.targetMask);
        EXPECT_FALSE(decodeSelectionErase(cut, eraseOut) && eraseOut.targetMask);
    }
}

// --- Sélection, frise et historique GPU -------------------------------------------------------------------------

TEST(MaskTest, TransformingASelectionMovesTheMaskInsideItAndLeavesDefaultBehind) {
    Doc doc;
    const int id = redLayer(doc);
    select(doc.e(), 20.f, 20.f, 60.f, 60.f);
    ASSERT_EQ(es_layer_mask_add(doc.e(), id, ES_MASK_REVEAL_ALL), ES_OK);
    ASSERT_EQ(es_edit_target_set(doc.e(), ES_TARGET_MASK), ES_OK);
    ASSERT_EQ(es_selection_erase(doc.e()), ES_OK);
    const std::vector<std::uint8_t> before = doc.maskValues(id);

    ASSERT_EQ(es_transform_begin(doc.e()), ES_OK);
    const float shift[6] = {1.f, 0.f, 0.f, 1.f, 100.f, 0.f};
    ASSERT_EQ(es_transform_update(doc.e(), shift), ES_OK);
    ASSERT_EQ(es_transform_commit(doc.e()), ES_OK);
    EXPECT_EQ(doc.maskAt(id, 40, 40), 255);    // zone quittée : mask_default
    EXPECT_EQ(doc.maskAt(id, 140, 40), 0);
    EXPECT_EQ(doc.maskAt(id, 200, 40), 255);   // hors de la sélection : inchangé
    ASSERT_EQ(es_undo(doc.e()), 1);
    EXPECT_EQ(doc.maskValues(id), before);
}

TEST(MaskTest, HistoryPreviewRestoresMasksInBothDirections) {
    Doc doc;
    const int id = redLayer(doc);
    ASSERT_EQ(es_layer_mask_add(doc.e(), id, ES_MASK_REVEAL_ALL), ES_OK);
    ASSERT_EQ(es_edit_target_set(doc.e(), ES_TARGET_MASK), ES_OK);
    ASSERT_EQ(stroke(doc.e(), ES_BRUSH_PEN, 0x000000u, 40.f, 260.f, 40.f), ES_OK);
    ASSERT_EQ(es_fill(doc.e(), 20.f, 100.f, 0xFF000000u, 0.f, 0, 0), ES_OK);
    ASSERT_EQ(es_layer_mask_invert(doc.e(), id), ES_OK);
    ASSERT_EQ(es_undo(doc.e()), 1);
    ASSERT_EQ(es_layer_mask_remove(doc.e(), id, 1), ES_OK);

    const int count = es_history_count(doc.e());
    ASSERT_GT(count, 4);
    auto preview = [&](int step) {
        std::vector<std::uint8_t> out(static_cast<std::size_t>(kW) * kW * 4u, 0);
        int w = 0, h = 0;
        EXPECT_EQ(es_history_preview(doc.e(), step, kW, out.data(), &w, &h), ES_OK) << step;
        out.resize(static_cast<std::size_t>(w) * h * 4u);
        return out;
    };
    std::vector<std::vector<std::uint8_t>> forward;
    for (int step = 1; step <= count; ++step) {
        forward.push_back(preview(step));
    }
    for (int step = count; step >= 1; --step) {
        EXPECT_EQ(preview(step), forward[static_cast<std::size_t>(step - 1)]) << step;
    }
    std::vector<std::uint8_t> now(static_cast<std::size_t>(kW) * kW * 4u, 0);
    int w = 0, h = 0;
    ASSERT_EQ(es_render_thumbnail(doc.e(), kW, now.data(), &w, &h), ES_OK);
    now.resize(static_cast<std::size_t>(w) * h * 4u);
    EXPECT_EQ(forward.back(), now);
    es_history_preview_end(doc.e());
}

TEST(MaskTest, MaskStrokesDoNotDisturbTheGpuHistory) {
    test::TempDir dir;
    test::FakeBackend backend(1);
    es_config cfg{};
    cfg.budget_bytes = 32u * 1024u * 1024u;
    cfg.canvas_w = kW;
    cfg.canvas_h = kH;
    cfg.dp_per_px = 1.5f;
    es_engine* e = es_engine_create(&cfg, &backend);
    es_perf_profile profile{8u, 2u, 96u, 8u * 1024u * 1024u, 0u, 64u};
    ASSERT_EQ(es_set_perf_profile(e, &profile), ES_OK);
    ASSERT_EQ(es_gl_init(e), ES_OK);
    ASSERT_EQ(es_doc_open(e, dir.path().c_str()), ES_OK);
    auto compose = [&] {
        Image out(kBand);
        EXPECT_EQ(es_export_band(e, 1.f, 0, kH, out.data()), ES_OK);
        return out;
    };
    const Image blank = compose();
    ASSERT_EQ(es_layer_mask_add(e, 1, ES_MASK_REVEAL_ALL), ES_OK);
    ASSERT_EQ(stroke(e, ES_BRUSH_PEN, 0x2878C8u, 20.f, 280.f, 64.f), ES_OK);   // historique sur le GPU
    ASSERT_EQ(es_edit_target_set(e, ES_TARGET_MASK), ES_OK);
    ASSERT_EQ(stroke(e, ES_BRUSH_PEN, 0x000000u, 100.f, 200.f, 64.f), ES_OK);
    const Image masked = compose();
    ASSERT_EQ(es_edit_target_set(e, ES_TARGET_PIXELS), ES_OK);
    ASSERT_EQ(stroke(e, ES_BRUSH_PEN, 0x64B450u, 20.f, 280.f, 20.f), ES_OK);
    const Image last = compose();
    ASSERT_EQ(es_undo(e), 1);
    EXPECT_EQ(compose(), masked);
    ASSERT_EQ(es_undo(e), 1);
    ASSERT_EQ(es_undo(e), 1);
    EXPECT_EQ(compose(), blank);
    ASSERT_EQ(es_redo(e), 1);
    ASSERT_EQ(es_redo(e), 1);
    ASSERT_EQ(es_redo(e), 1);
    EXPECT_EQ(compose(), last);
    ASSERT_EQ(es_doc_close(e), ES_OK);
    es_engine_destroy(e);
}

// --- Rendu qui affiche lui-même le masque ----------------------------------------------------------------------

class MaskAwareBackend : public test::FakeBackend {
public:
    using test::FakeBackend::FakeBackend;
    bool setActiveTarget(ActiveTarget target) override {
        targets.push_back(target);
        return true;
    }
    bool uploadMaskedLayerTile(int, int, const std::uint8_t*) override {
        ++maskedUploads;
        return true;
    }
    std::vector<ActiveTarget> targets;
    int maskedUploads = 0;
};

TEST(MaskTest, ABackendWithALiveMaskTargetGivesTheSameMask) {
    auto run = [](RenderBackend& backend, std::vector<std::uint8_t>& mask) {
        test::TempDir dir;
        es_config cfg{};
        cfg.budget_bytes = 32u * 1024u * 1024u;
        cfg.canvas_w = kW;
        cfg.canvas_h = kH;
        cfg.dp_per_px = 1.5f;
        es_engine* e = es_engine_create(&cfg, &backend);
        ASSERT_EQ(es_gl_init(e), ES_OK);
        ASSERT_EQ(es_doc_open(e, dir.path().c_str()), ES_OK);
        const Image red = rect(0, 0, 300, 128, 0xC83C28);
        const int id = es_import_image(e, red.data(), kW, kH, ES_IMPORT_NORMAL);
        ASSERT_EQ(es_layer_set_active(e, id), ES_OK);
        ASSERT_EQ(es_layer_mask_add(e, id, ES_MASK_REVEAL_ALL), ES_OK);
        ASSERT_EQ(es_edit_target_set(e, ES_TARGET_MASK), ES_OK);
        ASSERT_EQ(stroke(e, ES_BRUSH_PEN, 0x000000u, 40.f, 280.f, 64.f), ES_OK);
        ASSERT_EQ(stroke(e, ES_BRUSH_PEN, 0x808080u, 40.f, 100.f, 64.f), ES_OK);
        mask.assign(static_cast<std::size_t>(kW) * kW, 0);
        int w = 0, h = 0;
        ASSERT_EQ(es_layer_mask_thumbnail(e, id, kW, mask.data(), &w, &h), ES_OK);
        // Une autre opération rend la texture active aux pixels ; l'annulation retrouve le masque d'avant.
        ASSERT_EQ(es_undo(e), 1);
        ASSERT_EQ(es_undo(e), 1);
        std::vector<std::uint8_t> blank(mask.size(), 0);
        ASSERT_EQ(es_layer_mask_thumbnail(e, id, kW, blank.data(), &w, &h), ES_OK);
        EXPECT_EQ(blank[64u * kW + 200u], 255);
        ASSERT_EQ(es_doc_close(e), ES_OK);
        es_engine_destroy(e);
    };
    MaskAwareBackend live(2);
    test::FakeBackend deferred(2);
    std::vector<std::uint8_t> liveMask, deferredMask;
    run(live, liveMask);
    run(deferred, deferredMask);
    ASSERT_FALSE(liveMask.empty());
    EXPECT_EQ(liveMask, deferredMask);
    EXPECT_EQ(liveMask[64u * kW + 200u], 0);
    ASSERT_GE(live.targets.size(), 2u);
    EXPECT_TRUE(live.targets.front() == ActiveTarget::Mask);
    EXPECT_TRUE(live.targets.back() == ActiveTarget::Pixels);
    EXPECT_GT(live.maskedUploads, 0);
}

} // namespace
} // namespace esquisse
