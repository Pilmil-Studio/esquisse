// Sélection depuis l'alpha d'un calque (es_selection_from_layer_alpha) : multi-îlots, trous, masque, mode et reprise.
#include <gtest/gtest.h>

#include <cstdint>
#include <memory>
#include <vector>

#include "../doc/test_temp_dir.hpp"
#include "core/Engine.hpp"
#include "esquisse_engine.h"
#include "render_cpu/CpuRenderBackend.hpp"
#include "tiles/TileConstants.hpp"

namespace esquisse {
namespace {

constexpr int kW = 512;
constexpr int kH = 512;

es_config makeCfg(std::uint32_t w = kW, std::uint32_t h = kH) {
    es_config cfg{};
    cfg.budget_bytes = 64u * 1024u * 1024u;
    cfg.canvas_w = w;
    cfg.canvas_h = h;
    cfg.dp_per_px = 1.5f;
    return cfg;
}

std::vector<std::uint8_t> makeRgba(int w, int h, std::uint8_t r, std::uint8_t g, std::uint8_t b, std::uint8_t a) {
    std::vector<std::uint8_t> px(static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 4u);
    for (std::size_t i = 0; i < px.size(); i += 4u) {
        px[i] = r;
        px[i + 1u] = g;
        px[i + 2u] = b;
        px[i + 3u] = a;
    }
    return px;
}

void fillRect(std::vector<std::uint8_t>& px, int imgW, int x0, int y0, int x1, int y1,
              std::uint8_t r, std::uint8_t g, std::uint8_t b, std::uint8_t a) {
    for (int y = y0; y < y1; ++y) {
        for (int x = x0; x < x1; ++x) {
            const std::size_t i = (static_cast<std::size_t>(y) * static_cast<std::size_t>(imgW) +
                                   static_cast<std::size_t>(x)) * 4u;
            px[i] = r;
            px[i + 1u] = g;
            px[i + 2u] = b;
            px[i + 3u] = a;
        }
    }
}

struct AlphaDoc {
    test::TempDir dir;
    CpuRenderBackend backend;
    es_config cfg = makeCfg();
    std::unique_ptr<Engine> eng;

    void open() {
        eng = std::make_unique<Engine>(cfg, &backend);
        ASSERT_EQ(eng->glInit(), ES_OK);
        ASSERT_EQ(eng->openDocument(dir.path().c_str()), ES_OK);
    }

    int importLayer(const std::vector<std::uint8_t>& rgba, int w, int h, int x = 0, int y = 0) {
        return eng->importImage(rgba.data(), w, h, ES_IMPORT_NORMAL, x, y);
    }

    std::uint8_t readLayerAlpha(int layer, int x, int y) {
        std::vector<std::uint8_t> tile(kTileBytes);
        const TileKey k = makeTileKey(
            static_cast<std::uint16_t>(layer),
            static_cast<std::uint16_t>(x / 256),
            static_cast<std::uint16_t>(y / 256));
        eng->tileStore()->read(k, tile.data());
        const std::size_t i =
            (static_cast<std::size_t>(y % 256) * 256u + static_cast<std::size_t>(x % 256)) * 4u;
        return tile[i + 3u];
    }
};

TEST(LayerAlphaSelectionTest, EmptyLayerAndInvalidArgs) {
    AlphaDoc doc;
    doc.open();
    EXPECT_EQ(doc.eng->selectionFromLayerAlpha(0, 0), ES_ERR_STATE);
    EXPECT_EQ(doc.eng->selectionFromLayerAlpha(9999, 0), ES_ERR_ARGUMENT);
    EXPECT_EQ(doc.eng->selectionFromLayerAlpha(0, 3), ES_ERR_ARGUMENT);
    EXPECT_EQ(doc.eng->selectionFromLayerAlpha(0, -1), ES_ERR_ARGUMENT);
}

TEST(LayerAlphaSelectionTest, SingleRectangleAndBounds) {
    AlphaDoc doc;
    doc.open();
    auto img = makeRgba(60, 40, 20, 40, 200, 255);
    const int lid = doc.importLayer(img, 60, 40, 100, 120);
    ASSERT_GT(lid, 0);

    ASSERT_EQ(doc.eng->selectionFromLayerAlpha(lid, 0), ES_OK);
    float b[4]{};
    ASSERT_EQ(doc.eng->selectionBounds(b), 1);
    EXPECT_NEAR(b[0], 100.f, 0.5f);
    EXPECT_NEAR(b[1], 120.f, 0.5f);
    EXPECT_NEAR(b[2], 60.f, 0.5f);
    EXPECT_NEAR(b[3], 40.f, 0.5f);

    // Effacer sur un calque plein opaque ne doit vider que le rectangle sélectionné.
    auto white = makeRgba(kW, kH, 255, 255, 255, 255);
    const int target = doc.importLayer(white, kW, kH, 0, 0);
    ASSERT_GT(target, 0);
    ASSERT_EQ(doc.eng->setActiveLayer(target), ES_OK);
    ASSERT_EQ(doc.eng->selectionErase(), ES_OK);

    EXPECT_EQ(doc.readLayerAlpha(target, 130, 140), 0);
    EXPECT_EQ(doc.readLayerAlpha(target, 99, 140), 255);
    EXPECT_EQ(doc.readLayerAlpha(target, 161, 140), 255);
}

TEST(LayerAlphaSelectionTest, DisjointIslandsRemainSeparate) {
    AlphaDoc doc;
    doc.open();
    auto img = makeRgba(200, 100, 0, 0, 0, 0);
    fillRect(img, 200, 10, 10, 50, 50, 200, 30, 30, 255);
    fillRect(img, 200, 130, 30, 180, 90, 30, 200, 30, 255);
    const int lid = doc.importLayer(img, 200, 100, 40, 60);
    ASSERT_GT(lid, 0);

    ASSERT_EQ(doc.eng->selectionFromLayerAlpha(lid, 0), ES_OK);
    auto white = makeRgba(kW, kH, 255, 255, 255, 255);
    const int target = doc.importLayer(white, kW, kH, 0, 0);
    ASSERT_EQ(doc.eng->setActiveLayer(target), ES_OK);
    ASSERT_EQ(doc.eng->selectionErase(), ES_OK);

    // Les deux îlots sont effacés, mais l'espace entre eux reste intact.
    EXPECT_EQ(doc.readLayerAlpha(target, 70, 90), 0);
    EXPECT_EQ(doc.readLayerAlpha(target, 195, 120), 0);
    EXPECT_EQ(doc.readLayerAlpha(target, 130, 100), 255);
}

TEST(LayerAlphaSelectionTest, HollowRingKeepsHoleUnselected) {
    AlphaDoc doc;
    doc.open();
    auto img = makeRgba(120, 120, 0, 0, 0, 0);
    fillRect(img, 120, 10, 10, 110, 110, 10, 10, 10, 255);
    fillRect(img, 120, 40, 40, 80, 80, 0, 0, 0, 0);
    // Îlot interne au milieu du trou pour vérifier le tri par aire décroissante.
    fillRect(img, 120, 54, 54, 66, 66, 10, 10, 10, 255);
    const int lid = doc.importLayer(img, 120, 120, 20, 20);
    ASSERT_GT(lid, 0);

    ASSERT_EQ(doc.eng->selectionFromLayerAlpha(lid, 0), ES_OK);
    auto white = makeRgba(kW, kH, 255, 255, 255, 255);
    const int target = doc.importLayer(white, kW, kH, 0, 0);
    ASSERT_EQ(doc.eng->setActiveLayer(target), ES_OK);
    ASSERT_EQ(doc.eng->selectionErase(), ES_OK);

    EXPECT_EQ(doc.readLayerAlpha(target, 45, 45), 0);   // anneau extérieur sélectionné -> effacé
    EXPECT_EQ(doc.readLayerAlpha(target, 65, 65), 255); // trou non sélectionné -> conservé
    EXPECT_EQ(doc.readLayerAlpha(target, 80, 80), 0);   // îlot interne sélectionné -> effacé
    EXPECT_EQ(doc.readLayerAlpha(target, 10, 10), 255); // extérieur non sélectionné -> conservé
}

TEST(LayerAlphaSelectionTest, RespectsLayerMask) {
    AlphaDoc doc;
    doc.open();
    auto img = makeRgba(100, 100, 20, 20, 20, 255);
    const int lid = doc.importLayer(img, 100, 100, 50, 50);
    ASSERT_GT(lid, 0);

    // Masque la moitié gauche [50..100), garde la moitié droite [100..150).
    const float rightHalf[8] = {100.f, 50.f, 150.f, 50.f, 150.f, 150.f, 100.f, 150.f};
    ASSERT_EQ(doc.eng->selectionLasso(rightHalf, 4, 0), ES_OK);
    ASSERT_EQ(doc.eng->setLayerMask(lid, true), ES_OK);
    ASSERT_EQ(doc.eng->selectionClear(), ES_OK);

    ASSERT_EQ(doc.eng->selectionFromLayerAlpha(lid, 0), ES_OK);
    float b[4]{};
    ASSERT_EQ(doc.eng->selectionBounds(b), 1);
    EXPECT_NEAR(b[0], 100.f, 0.5f);
    EXPECT_NEAR(b[2], 50.f, 0.5f);
}

TEST(LayerAlphaSelectionTest, AddSubtractAndBrutalReopenReplay) {
    AlphaDoc doc;
    doc.open();
    std::vector<std::uint8_t> expected(kW * kH * 4u);

    auto left = makeRgba(40, 40, 255, 0, 0, 255);
    auto right = makeRgba(40, 40, 0, 255, 0, 255);
    const int l1 = doc.importLayer(left, 40, 40, 20, 20);
    const int l2 = doc.importLayer(right, 40, 40, 100, 20);
    auto white = makeRgba(kW, kH, 200, 200, 200, 255);
    const int target = doc.importLayer(white, kW, kH, 0, 0);
    ASSERT_GT(l1, 0);
    ASSERT_GT(l2, 0);
    ASSERT_GT(target, 0);

    ASSERT_EQ(doc.eng->selectionFromLayerAlpha(l1, 0), ES_OK);
    ASSERT_EQ(doc.eng->selectionFromLayerAlpha(l2, 1), ES_OK); // ajouter
    ASSERT_EQ(doc.eng->selectionFromLayerAlpha(l1, 2), ES_OK); // retirer l1

    ASSERT_EQ(doc.eng->setActiveLayer(target), ES_OK);
    ASSERT_EQ(doc.eng->setLayerVisibility({{static_cast<std::uint32_t>(l1), false}, {static_cast<std::uint32_t>(l2), false}}), ES_OK);
    ASSERT_EQ(doc.eng->selectionErase(), ES_OK);
    ASSERT_EQ(doc.eng->checkpoint(), ES_OK);

    // Second effacement uniquement journalisé après checkpoint.
    ASSERT_EQ(doc.eng->selectionFromLayerAlpha(l1, 0), ES_OK);
    ASSERT_EQ(doc.eng->selectionErase(), ES_OK);
    EXPECT_EQ(doc.readLayerAlpha(target, 120, 40), 0); // effacé avant checkpoint (l2)
    EXPECT_EQ(doc.readLayerAlpha(target, 40, 40), 0);  // effacé après checkpoint (l1)
    EXPECT_EQ(doc.readLayerAlpha(target, 80, 40), 255);
    ASSERT_EQ(doc.eng->readCompositePatch(0, 0, kW, kH, expected.data()), ES_OK);

    // Réouverture brutale sans closeDocument().
    doc.eng.reset();
    doc.open();
    std::vector<std::uint8_t> actual(kW * kH * 4u);
    ASSERT_EQ(doc.eng->readCompositePatch(0, 0, kW, kH, actual.data()), ES_OK);
    EXPECT_EQ(actual, expected);
    EXPECT_EQ(doc.readLayerAlpha(target, 120, 40), 0);
    EXPECT_EQ(doc.readLayerAlpha(target, 40, 40), 0);
    EXPECT_EQ(doc.readLayerAlpha(target, 80, 40), 255);
}

} // namespace
} // namespace esquisse
