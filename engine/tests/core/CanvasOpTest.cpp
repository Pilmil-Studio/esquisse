// Opérations sur la toile : rogner, redimensionner, pivoter, retourner (Jalon 4/5). Données fabriquées uniquement.
#include <gtest/gtest.h>

#include <cstdint>
#include <vector>

#include "FxDoc.hpp"
#include "esquisse_engine.h"

namespace esquisse::test {
namespace {

constexpr int kW = 300;   // deux tuiles de large, deux de haut : les opérations traversent les bords de tuile
constexpr int kH = 260;

enum { kFlipH = 0, kFlipV = 1, kRotCw = 2, kRotCcw = 3 };

// Image de référence : indépendante du moteur (même convention que es_canvas_transform).
struct Img {
    int w = 0;
    int h = 0;
    FxImage px;
};

Img fromDoc(const FxDoc& doc) {
    Img i;
    doc.size(i.w, i.h);
    i.px = doc.compose();
    return i;
}

const std::uint8_t* at(const Img& i, int x, int y) {
    return &i.px[(static_cast<std::size_t>(y) * i.w + x) * 4u];
}

Img make(int w, int h) {
    Img i;
    i.w = w;
    i.h = h;
    i.px.assign(static_cast<std::size_t>(w) * h * 4u, 0);
    return i;
}

void put(Img& dst, int dx, int dy, const std::uint8_t* p) {
    std::copy(p, p + 4, &dst.px[(static_cast<std::size_t>(dy) * dst.w + dx) * 4u]);
}

Img rotCw(const Img& s) {
    Img d = make(s.h, s.w);
    for (int y = 0; y < d.h; ++y) {
        for (int x = 0; x < d.w; ++x) {
            put(d, x, y, at(s, y, s.h - 1 - x));
        }
    }
    return d;
}
Img rotCcw(const Img& s) {
    Img d = make(s.h, s.w);
    for (int y = 0; y < d.h; ++y) {
        for (int x = 0; x < d.w; ++x) {
            put(d, x, y, at(s, s.w - 1 - y, x));
        }
    }
    return d;
}
Img flipH(const Img& s) {
    Img d = make(s.w, s.h);
    for (int y = 0; y < d.h; ++y) {
        for (int x = 0; x < d.w; ++x) {
            put(d, x, y, at(s, s.w - 1 - x, y));
        }
    }
    return d;
}
Img flipV(const Img& s) {
    Img d = make(s.w, s.h);
    for (int y = 0; y < d.h; ++y) {
        for (int x = 0; x < d.w; ++x) {
            put(d, x, y, at(s, x, s.h - 1 - y));
        }
    }
    return d;
}

// Fenêtre (ox, oy) de la source ; hors de la source = papier (calque transparent sur le papier).
Img window(const Img& s, int ox, int oy, int w, int h) {
    Img d = make(w, h);
    const std::uint8_t paper[4] = {0xF7, 0xF4, 0xEE, 0xFF};
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const int sx = x + ox;
            const int sy = y + oy;
            const bool inside = sx >= 0 && sy >= 0 && sx < s.w && sy < s.h;
            put(d, x, y, inside ? at(s, sx, sy) : paper);
        }
    }
    return d;
}

::testing::AssertionResult same(const Img& a, const FxDoc& doc) {
    const Img b = fromDoc(doc);
    if (a.w != b.w || a.h != b.h) {
        return ::testing::AssertionFailure() << "taille " << b.w << "x" << b.h << ", attendu " << a.w << "x" << a.h;
    }
    for (std::size_t i = 0; i < a.px.size(); ++i) {
        if (a.px[i] != b.px[i]) {
            const std::size_t p = i / 4u;
            return ::testing::AssertionFailure() << "premier écart au pixel (" << p % a.w << ", " << p / a.w
                                                  << ") canal " << i % 4u << " : " << int(b.px[i]) << " au lieu de "
                                                  << int(a.px[i]);
        }
    }
    return ::testing::AssertionSuccess();
}

// --- Rogner ----------------------------------------------------------------------------------------------------------

TEST(CanvasCropTest, CropIsPixelExactAcrossTileBorders) {
    FxDoc doc(kW, kH);
    doc.patternLayer();
    const Img before = fromDoc(doc);
    ASSERT_EQ(es_canvas_crop(doc.e(), 200, 190, 90, 60), ES_OK);   // franchit x = 256 et y = 256
    EXPECT_TRUE(same(window(before, 200, 190, 90, 60), doc));
}

TEST(CanvasCropTest, CropPastTheEdgesLeavesPaperAndAcceptsNegativeOrigin) {
    FxDoc doc(kW, kH);
    doc.patternLayer();
    const Img before = fromDoc(doc);
    ASSERT_EQ(es_canvas_crop(doc.e(), -20, -10, 80, 60), ES_OK);
    EXPECT_TRUE(same(window(before, -20, -10, 80, 60), doc));
}

TEST(CanvasCropTest, FullCanvasCropIsANoOpWithoutHistoryStep) {
    FxDoc doc(kW, kH);
    doc.patternLayer();
    const Img before = fromDoc(doc);
    const int state = es_history_state(doc.e());
    ASSERT_EQ(es_canvas_crop(doc.e(), 0, 0, kW, kH), ES_OK);
    EXPECT_TRUE(same(before, doc));
    EXPECT_EQ(es_history_state(doc.e()), state);
}

TEST(CanvasCropTest, RefusesEmptyOrOversizedWindows) {
    FxDoc doc(kW, kH);
    doc.patternLayer();
    EXPECT_EQ(es_canvas_crop(doc.e(), 0, 0, 0, 10), ES_ERR_ARGUMENT);
    EXPECT_EQ(es_canvas_crop(doc.e(), 0, 0, 10, -3), ES_ERR_ARGUMENT);
    EXPECT_EQ(es_canvas_crop(doc.e(), 0, 0, 4097, 10), ES_ERR_ARGUMENT);
    EXPECT_EQ(es_canvas_crop(doc.e(), 1 << 21, 0, 10, 10), ES_ERR_ARGUMENT);
    EXPECT_EQ(doc.width(), kW);
    EXPECT_EQ(doc.height(), kH);
}

// --- Pivoter et retourner --------------------------------------------------------------------------------------------

TEST(CanvasTransformTest, EachOperationMatchesTheReference) {
    FxDoc doc(kW, kH);
    doc.patternLayer();
    Img img = fromDoc(doc);

    ASSERT_EQ(es_canvas_transform(doc.e(), kRotCw), ES_OK);
    img = rotCw(img);
    EXPECT_TRUE(same(img, doc)) << "rotation horaire";
    ASSERT_EQ(es_canvas_transform(doc.e(), kRotCcw), ES_OK);
    img = rotCcw(img);
    EXPECT_TRUE(same(img, doc)) << "rotation antihoraire";
    ASSERT_EQ(es_canvas_transform(doc.e(), kFlipH), ES_OK);
    img = flipH(img);
    EXPECT_TRUE(same(img, doc)) << "miroir horizontal";
    ASSERT_EQ(es_canvas_transform(doc.e(), kFlipV), ES_OK);
    img = flipV(img);
    EXPECT_TRUE(same(img, doc)) << "miroir vertical";
}

TEST(CanvasTransformTest, FourQuarterTurnsAreTheIdentity) {
    FxDoc doc(kW, kH);
    doc.patternLayer();
    const Img before = fromDoc(doc);
    for (int i = 0; i < 4; ++i) {
        ASSERT_EQ(es_canvas_transform(doc.e(), kRotCw), ES_OK);
        EXPECT_EQ(doc.width(), i % 2 == 0 ? kH : kW);
    }
    EXPECT_TRUE(same(before, doc));
    for (int i = 0; i < 4; ++i) {
        ASSERT_EQ(es_canvas_transform(doc.e(), kRotCcw), ES_OK);
    }
    EXPECT_TRUE(same(before, doc));
}

TEST(CanvasTransformTest, TwoMirrorsAreTheIdentity) {
    FxDoc doc(kW, kH);
    doc.patternLayer();
    const Img before = fromDoc(doc);
    ASSERT_EQ(es_canvas_transform(doc.e(), kFlipH), ES_OK);
    ASSERT_NE(fxHash(doc.compose()), fxHash(before.px));
    ASSERT_EQ(es_canvas_transform(doc.e(), kFlipH), ES_OK);
    EXPECT_TRUE(same(before, doc));
    ASSERT_EQ(es_canvas_transform(doc.e(), kFlipV), ES_OK);
    ASSERT_EQ(es_canvas_transform(doc.e(), kFlipV), ES_OK);
    EXPECT_TRUE(same(before, doc));
}

TEST(CanvasTransformTest, RefusesUnknownOperations) {
    FxDoc doc(kW, kH);
    doc.patternLayer();
    EXPECT_EQ(es_canvas_transform(doc.e(), 4), ES_ERR_ARGUMENT);
    EXPECT_EQ(es_canvas_transform(doc.e(), -1), ES_ERR_ARGUMENT);
}

TEST(CanvasTransformTest, MasksFollowTheirLayers) {
    FxDoc doc(kW, kH);
    const int id = doc.patternLayer();
    const float lasso[] = {20, 30, 180, 30, 180, 120, 20, 120};
    ASSERT_EQ(es_selection_lasso(doc.e(), lasso, 4, 0), ES_OK);
    ASSERT_EQ(es_layer_mask_add(doc.e(), id, ES_MASK_FROM_SELECTION), ES_OK);
    ASSERT_EQ(es_selection_clear(doc.e()), ES_OK);
    const Img before = fromDoc(doc);
    // Le masque cache bien une partie du calque : le papier apparaît hors du rectangle.
    ASSERT_EQ(at(before, 250, 200)[0], 0xF7);

    ASSERT_EQ(es_canvas_transform(doc.e(), kRotCw), ES_OK);
    EXPECT_TRUE(same(rotCw(before), doc));
    ASSERT_EQ(es_canvas_crop(doc.e(), 5, 7, 120, 90), ES_OK);
    EXPECT_TRUE(same(window(rotCw(before), 5, 7, 120, 90), doc));
}

// --- Redimensionner --------------------------------------------------------------------------------------------------

TEST(CanvasResizeTest, WithoutResamplingContentKeepsItsScaleAndFollowsTheAnchor) {
    FxDoc doc(kW, kH);
    doc.patternLayer();
    const Img before = fromDoc(doc);

    // Ancrage au centre (4) : décalage (dst - src) / 2 sur chaque axe.
    ASSERT_EQ(es_canvas_resize(doc.e(), 400, 320, 4, 0), ES_OK);
    EXPECT_TRUE(same(window(before, -50, -30, 400, 320), doc));
    ASSERT_EQ(es_undo(doc.e()), 1);
    EXPECT_TRUE(same(before, doc));

    // Ancrage en haut à gauche (0) : le contenu ne bouge pas.
    ASSERT_EQ(es_canvas_resize(doc.e(), 400, 320, 0, 0), ES_OK);
    EXPECT_TRUE(same(window(before, 0, 0, 400, 320), doc));
    ASSERT_EQ(es_undo(doc.e()), 1);

    // Ancrage en bas à droite (8) en réduisant : on garde le coin bas droit.
    ASSERT_EQ(es_canvas_resize(doc.e(), 200, 150, 8, 0), ES_OK);
    EXPECT_TRUE(same(window(before, kW - 200, kH - 150, 200, 150), doc));
}

TEST(CanvasResizeTest, ResamplingKeepsSolidColoursAndChangesTheSize) {
    FxDoc doc(kW, kH);
    FxImage solid(static_cast<std::size_t>(kW) * kH * 4u);
    for (std::size_t i = 0; i < solid.size(); i += 4) {
        solid[i] = 200; solid[i + 1] = 60; solid[i + 2] = 40; solid[i + 3] = 255;
    }
    doc.layer(solid, kW, kH);
    for (const auto& dims : {std::pair<int, int>{150, 130}, std::pair<int, int>{450, 390}}) {
        ASSERT_EQ(es_canvas_resize(doc.e(), dims.first, dims.second, 4, 1), ES_OK);
        const Img now = fromDoc(doc);
        ASSERT_EQ(now.w, dims.first);
        ASSERT_EQ(now.h, dims.second);
        int worst = 0;
        for (int y = 0; y < now.h; ++y) {
            for (int x = 0; x < now.w; ++x) {
                const std::uint8_t* p = at(now, x, y);
                worst = std::max({worst, std::abs(p[0] - 200), std::abs(p[1] - 60), std::abs(p[2] - 40),
                                  std::abs(p[3] - 255)});
            }
        }
        EXPECT_LE(worst, 1) << dims.first << "x" << dims.second;
        ASSERT_EQ(es_undo(doc.e()), 1);
        EXPECT_EQ(doc.width(), kW);
    }
}

TEST(CanvasResizeTest, ResamplingToTheSameSizeIsANoOp) {
    FxDoc doc(kW, kH);
    doc.patternLayer();
    const Img before = fromDoc(doc);
    ASSERT_EQ(es_canvas_resize(doc.e(), kW, kH, 4, 1), ES_OK);
    ASSERT_EQ(es_canvas_resize(doc.e(), kW, kH, 4, 0), ES_OK);
    EXPECT_TRUE(same(before, doc));
}

TEST(CanvasResizeTest, HalvingAPatternStaysCloseToTheAverage) {
    FxDoc doc(kW, kH);
    doc.patternLayer();
    const Img before = fromDoc(doc);
    ASSERT_EQ(es_canvas_resize(doc.e(), kW / 2, kH / 2, 4, 1), ES_OK);
    const Img now = fromDoc(doc);
    ASSERT_EQ(now.w, kW / 2);
    ASSERT_EQ(now.h, kH / 2);
    // Moyenne globale conservée à quelques niveaux près (réduction pré-filtrée).
    auto mean = [](const Img& i, int c) {
        double s = 0.0;
        for (std::size_t k = static_cast<std::size_t>(c); k < i.px.size(); k += 4) {
            s += i.px[k];
        }
        return s / (static_cast<double>(i.px.size()) / 4.0);
    };
    for (int c = 0; c < 3; ++c) {
        EXPECT_NEAR(mean(now, c), mean(before, c), 3.0) << "canal " << c;
    }
}

TEST(CanvasResizeTest, RefusesBadArgumentsAndCanvasesBeyondTheBudget) {
    FxDoc doc(kW, kH);   // budget 32 Mo : une toile qui grandit ne peut pas dépasser 16 Mo
    doc.patternLayer();
    const Img before = fromDoc(doc);
    const int state = es_history_state(doc.e());
    EXPECT_EQ(es_canvas_resize(doc.e(), 0, 100, 4, 0), ES_ERR_ARGUMENT);
    EXPECT_EQ(es_canvas_resize(doc.e(), 100, 5000, 4, 0), ES_ERR_ARGUMENT);
    EXPECT_EQ(es_canvas_resize(doc.e(), 100, 100, 9, 0), ES_ERR_ARGUMENT);
    EXPECT_EQ(es_canvas_resize(doc.e(), 100, 100, -1, 0), ES_ERR_ARGUMENT);
    EXPECT_EQ(es_canvas_resize(doc.e(), 100, 100, 4, 2), ES_ERR_ARGUMENT);
    EXPECT_EQ(es_canvas_resize(doc.e(), 4096, 4096, 4, 0), ES_ERR_MEMORY);
    EXPECT_EQ(es_canvas_resize(doc.e(), 3000, 2000, 4, 1), ES_ERR_MEMORY);
    EXPECT_EQ(es_canvas_crop(doc.e(), 0, 0, 4096, 4096), ES_ERR_MEMORY);
    // Les refus ne laissent aucune trace : toile, pixels et historique inchangés.
    EXPECT_TRUE(same(before, doc));
    EXPECT_EQ(es_history_state(doc.e()), state);
}

TEST(CanvasResizeTest, ShrinkingIsNeverRefusedEvenWithATinyBudget) {
    FxDoc doc(kW, kH, 2u * 1024u * 1024u);
    doc.patternLayer();
    ASSERT_EQ(es_canvas_resize(doc.e(), 100, 80, 4, 1), ES_OK);
    EXPECT_EQ(doc.width(), 100);
    EXPECT_EQ(es_canvas_resize(doc.e(), 1000, 1000, 4, 0), ES_ERR_MEMORY);
    EXPECT_EQ(doc.width(), 100);
}

// --- Annuler, rétablir, rejouer --------------------------------------------------------------------------------------

TEST(CanvasHistoryTest, UndoRedoRestoreSizesAndPixelsStepByStep) {
    FxDoc doc(kW, kH);
    doc.patternLayer();
    const Img s0 = fromDoc(doc);
    ASSERT_EQ(es_canvas_crop(doc.e(), 10, 20, 200, 150), ES_OK);
    const Img s1 = fromDoc(doc);
    ASSERT_EQ(es_canvas_transform(doc.e(), kRotCw), ES_OK);
    const Img s2 = fromDoc(doc);
    ASSERT_EQ(es_canvas_resize(doc.e(), 260, 300, 4, 0), ES_OK);
    const Img s3 = fromDoc(doc);
    ASSERT_EQ(s1.w, 200);
    ASSERT_EQ(s2.w, 150);
    ASSERT_EQ(s3.w, 260);

    ASSERT_EQ(es_undo(doc.e()), 1);
    EXPECT_TRUE(same(s2, doc));
    ASSERT_EQ(es_undo(doc.e()), 1);
    EXPECT_TRUE(same(s1, doc));
    ASSERT_EQ(es_undo(doc.e()), 1);
    EXPECT_TRUE(same(s0, doc));
    ASSERT_EQ(es_redo(doc.e()), 1);
    EXPECT_TRUE(same(s1, doc));
    ASSERT_EQ(es_redo(doc.e()), 1);
    EXPECT_TRUE(same(s2, doc));
    ASSERT_EQ(es_redo(doc.e()), 1);
    EXPECT_TRUE(same(s3, doc));
    EXPECT_EQ(es_redo(doc.e()), 0);
}

TEST(CanvasHistoryTest, UndoRestoresTilesOfEveryLayer) {
    FxDoc doc(kW, kH);
    doc.patternLayer();
    FxImage red(static_cast<std::size_t>(kW) * kH * 4u, 0);
    for (int y = 40; y < 140; ++y) {
        for (int x = 60; x < 280; ++x) {
            std::uint8_t* p = &red[(static_cast<std::size_t>(y) * kW + x) * 4u];
            p[0] = 220; p[1] = 20; p[2] = 30; p[3] = 200;
        }
    }
    doc.layer(red, kW, kH);
    const Img before = fromDoc(doc);
    ASSERT_EQ(es_canvas_resize(doc.e(), 140, 120, 4, 1), ES_OK);
    ASSERT_EQ(es_canvas_transform(doc.e(), kFlipH), ES_OK);
    ASSERT_EQ(es_undo(doc.e()), 1);
    ASSERT_EQ(es_undo(doc.e()), 1);
    EXPECT_TRUE(same(before, doc));
}

TEST(CanvasHistoryTest, CheckpointReopenThenUndoRestoresTheOriginalSize) {
    FxDoc doc(kW, kH);
    doc.patternLayer();
    const Img before = fromDoc(doc);
    ASSERT_EQ(es_canvas_crop(doc.e(), 30, 25, 220, 190), ES_OK);
    ASSERT_EQ(es_canvas_transform(doc.e(), kRotCcw), ES_OK);
    const Img after = fromDoc(doc);
    ASSERT_EQ(es_doc_checkpoint(doc.e()), ES_OK);

    doc.restart(true);
    EXPECT_TRUE(same(after, doc));
    ASSERT_EQ(es_undo(doc.e()), 1);
    EXPECT_TRUE(same(window(before, 30, 25, 220, 190), doc));
    ASSERT_EQ(es_undo(doc.e()), 1);
    EXPECT_TRUE(same(before, doc));
    EXPECT_EQ(doc.width(), kW);
    EXPECT_EQ(doc.height(), kH);
    ASSERT_EQ(es_redo(doc.e()), 1);
    ASSERT_EQ(es_redo(doc.e()), 1);
    EXPECT_TRUE(same(after, doc));
}

TEST(CanvasHistoryTest, CrashReplayAfterCheckpointAppliesLaterCanvasOps) {
    FxDoc doc(kW, kH);
    doc.patternLayer();
    ASSERT_EQ(es_canvas_resize(doc.e(), 200, 180, 4, 1), ES_OK);
    ASSERT_EQ(es_doc_checkpoint(doc.e()), ES_OK);
    ASSERT_EQ(es_canvas_transform(doc.e(), kRotCw), ES_OK);
    ASSERT_EQ(es_canvas_crop(doc.e(), 10, 5, 100, 120), ES_OK);
    const Img expected = fromDoc(doc);

    doc.restart(false);   // le journal seul rejoue les deux opérations sur l'instantané
    EXPECT_TRUE(same(expected, doc));
}

TEST(CanvasHistoryTest, CrashReplayWithoutCheckpointRebuildsTheCanvas) {
    FxDoc doc(kW, kH);
    doc.patternLayer();
    ASSERT_EQ(es_canvas_crop(doc.e(), 15, 15, 180, 220), ES_OK);
    ASSERT_EQ(es_canvas_transform(doc.e(), kFlipV), ES_OK);
    ASSERT_EQ(es_canvas_resize(doc.e(), 250, 250, 2, 0), ES_OK);
    const Img expected = fromDoc(doc);
    doc.restart(false);
    EXPECT_TRUE(same(expected, doc));
}

TEST(CanvasSizeTest, ReportsTheDocumentSizeRatherThanTheRequestedOne) {
    FxDoc doc(kW, kH);
    int w = 0;
    int h = 0;
    ASSERT_EQ(es_canvas_size(doc.e(), &w, &h), ES_OK);
    EXPECT_EQ(w, kW);
    EXPECT_EQ(h, kH);
    EXPECT_EQ(es_canvas_size(doc.e(), nullptr, &h), ES_ERR_ARGUMENT);
    EXPECT_EQ(es_canvas_size(nullptr, &w, &h), ES_ERR_ARGUMENT);

    // Import ORA : la taille vient du fichier, même si l'hôte ouvre le document avec une autre toile.
    TempDir out;
    const std::string ora = out.path() + "/source.ora";
    ASSERT_EQ(es_export_ora(doc.e(), ora.c_str()), ES_OK);
    TempDir imported;
    ASSERT_EQ(es_import_document(ora.c_str(), imported.path().c_str(), 4096, nullptr, 0), ES_OK);
    es_config cfg{};
    cfg.budget_bytes = 32u * 1024u * 1024u;
    cfg.canvas_w = 2048;
    cfg.canvas_h = 2048;
    cfg.dp_per_px = 1.5f;
    CpuRenderBackend backend;
    es_engine* e = es_engine_create(&cfg, &backend);
    ASSERT_NE(e, nullptr);
    EXPECT_EQ(es_canvas_size(e, &w, &h), ES_ERR_STATE);
    ASSERT_EQ(es_doc_open(e, imported.path().c_str()), ES_OK);
    ASSERT_EQ(es_gl_init(e), ES_OK);
    ASSERT_EQ(es_canvas_size(e, &w, &h), ES_OK);
    EXPECT_EQ(w, kW);
    EXPECT_EQ(h, kH);
    EXPECT_EQ(es_doc_close(e), ES_OK);
    es_engine_destroy(e);
}

} // namespace
} // namespace esquisse::test
