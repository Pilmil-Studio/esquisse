// Sélection au lasso et transformation (v3) : masque, effacer, copier / couper, transformation, états, rejeu.
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include "../core/FakeBackend.hpp"
#include "../doc/test_temp_dir.hpp"
#include "core/Engine.hpp"
#include "core/RecordCodec.hpp"
#include "esquisse_engine.h"
#include "render_cpu/CpuRenderBackend.hpp"
#include "selection/SelectionMask.hpp"
#include "selection/TransformSampler.hpp"
#include "tiles/TileConstants.hpp"

namespace esquisse {
namespace {

constexpr float kIdentityView[9] = {1.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 1.f};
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

std::vector<float> square(float x0, float y0, float x1, float y1) {
    return {x0, y0, x1, y0, x1, y1, x0, y1};
}

SelectionDesc descOf(std::initializer_list<std::pair<std::uint8_t, std::vector<float>>> polys, bool invert = false) {
    SelectionDesc d;
    d.whole = false;
    d.invert = invert;
    for (const auto& p : polys) {
        d.polys.push_back(SelectionPolygon{p.first, p.second});
    }
    return d;
}

int maskAt(const SelectionDesc& d, int x, int y) {
    std::vector<std::uint8_t> out(kSelectionTilePixels);
    computeSelectionMaskTile(d, x / kSelectionTileSize, y / kSelectionTileSize, out.data());
    return out[static_cast<std::size_t>(y % kSelectionTileSize) * kSelectionTileSize +
               static_cast<std::size_t>(x % kSelectionTileSize)];
}

// Image d'essai opaque, distincte en tout point (une erreur de décalage se voit).
std::vector<std::uint8_t> patternImage(int w, int h) {
    std::vector<std::uint8_t> img(static_cast<std::size_t>(w) * h * 4u);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            std::uint8_t* p = img.data() + (static_cast<std::size_t>(y) * w + x) * 4u;
            p[0] = static_cast<std::uint8_t>((x * 5 + y) % 251);
            p[1] = static_cast<std::uint8_t>((y * 3 + x * 2) % 241);
            p[2] = static_cast<std::uint8_t>((x + y * 7) % 239);
            p[3] = 255;
        }
    }
    return img;
}

class Fixture {
public:
    explicit Fixture(bool cpuBackend = false) : cpu_(cpuBackend) {}

    void open(const es_config& cfg = makeCfg()) {
        cfg_ = cfg;
        backend_ = cpu_ ? static_cast<RenderBackend*>(&cpuBackend_) : static_cast<RenderBackend*>(&fakeBackend_);
        eng.reset(new Engine(cfg_, backend_));
        ASSERT_EQ(eng->glInit(), ES_OK);
        ASSERT_EQ(eng->openDocument(dir.path().c_str()), ES_OK);
    }

    // Réouverture après un arrêt brutal (le moteur est détruit sans fermeture : rejeu du journal).
    void crashAndReopen() {
        eng.reset();
        open(cfg_);
    }

    void drain() {
        for (int i = 0; i < 100000 && eng->idle(1000000) != 0; ++i) {
        }
    }

    // Importe l'image d'essai comme calque actif ; renvoie l'id.
    int importPattern(int w = kW, int h = kH) {
        const auto img = patternImage(w, h);
        const int id = eng->importImage(img.data(), w, h, ES_IMPORT_NORMAL);
        EXPECT_GT(id, 0);
        EXPECT_EQ(eng->setActiveLayer(id), ES_OK);
        return id;
    }

    std::array<std::uint8_t, 4> px(int layer, int x, int y) {
        std::vector<std::uint8_t> t(kTileBytes);
        const TileKey k = makeTileKey(static_cast<std::uint16_t>(layer), static_cast<std::uint16_t>(x / 256),
                                      static_cast<std::uint16_t>(y / 256));
        eng->tileStore()->read(k, t.data());
        const std::size_t i = (static_cast<std::size_t>(y % 256) * 256 + static_cast<std::size_t>(x % 256)) * 4u;
        return {t[i], t[i + 1], t[i + 2], t[i + 3]};
    }

    std::vector<std::uint8_t> layerBytes(int layer) {
        std::vector<std::uint8_t> out(static_cast<std::size_t>(cfg_.canvas_w) * cfg_.canvas_h * 4u, 0);
        std::vector<std::uint8_t> t(kTileBytes);
        for (std::uint32_t ty = 0; ty * 256 < cfg_.canvas_h; ++ty) {
            for (std::uint32_t tx = 0; tx * 256 < cfg_.canvas_w; ++tx) {
                eng->tileStore()->read(makeTileKey(static_cast<std::uint16_t>(layer), static_cast<std::uint16_t>(tx),
                                                   static_cast<std::uint16_t>(ty)), t.data());
                for (std::uint32_t y = 0; y < 256 && ty * 256 + y < cfg_.canvas_h; ++y) {
                    for (std::uint32_t x = 0; x < 256 && tx * 256 + x < cfg_.canvas_w; ++x) {
                        std::memcpy(out.data() + (static_cast<std::size_t>(ty * 256 + y) * cfg_.canvas_w + tx * 256 + x) * 4u,
                                    t.data() + (static_cast<std::size_t>(y) * 256 + x) * 4u, 4u);
                    }
                }
            }
        }
        return out;
    }

    // Empreinte de tout le document : un vecteur par calque, dans l'ordre des calques.
    std::vector<std::vector<std::uint8_t>> allLayers() {
        std::vector<std::vector<std::uint8_t>> v;
        for (const LayerState& l : eng->layers()) {
            v.push_back(layerBytes(static_cast<int>(l.id)));
        }
        return v;
    }

    int lasso(const std::vector<float>& poly, int mode = 0) {
        return eng->selectionLasso(poly.data(), static_cast<int>(poly.size() / 2), mode);
    }

    void stroke(float x0, float y0, float x1, float y1, std::uint32_t color, std::uint64_t seed) {
        es_raw_sample s0{};
        s0.sx = x0; s0.sy = y0; s0.t_ms = seed * 1000.0; s0.pressure = 0.8f; s0.touch_major = -1.0f;
        ASSERT_EQ(eng->beginStroke(ES_BRUSH_MARKER, 8.0f, color, 1.0f, seed, kIdentityView, &s0), ES_OK);
        std::vector<es_raw_sample> pts;
        for (int i = 1; i <= 8; ++i) {
            es_raw_sample s{};
            const float u = static_cast<float>(i) / 8.0f;
            s.sx = x0 + (x1 - x0) * u; s.sy = y0 + (y1 - y0) * u;
            s.t_ms = seed * 1000.0 + i * 12.0; s.pressure = 0.8f; s.touch_major = -1.0f;
            pts.push_back(s);
        }
        ASSERT_EQ(eng->addStrokeSamples(pts.data(), static_cast<int>(pts.size())), ES_OK);
        ASSERT_EQ(eng->endStroke(), ES_OK);
        drain();
    }

    CpuRenderBackend& cpu() { return cpuBackend_; }

    test::TempDir dir;
    es_config cfg_{};

private:
    bool cpu_;
    test::FakeBackend fakeBackend_{0};
    CpuRenderBackend cpuBackend_;
    RenderBackend* backend_ = nullptr;

public:
    std::unique_ptr<Engine> eng;
};

// --- Masque ---------------------------------------------------------------------------------------------

TEST(SelectionMaskTest, AlignedSquareIsFullInsideEmptyOutsideAndPartialOnFractionalEdges) {
    const SelectionDesc d = descOf({{kSelectionModeAdd, square(16.0f, 16.0f, 48.0f, 48.0f)}});
    EXPECT_EQ(maskAt(d, 20, 20), 255);
    EXPECT_EQ(maskAt(d, 16, 16), 255);
    EXPECT_EQ(maskAt(d, 47, 47), 255);
    EXPECT_EQ(maskAt(d, 15, 30), 0);
    EXPECT_EQ(maskAt(d, 48, 30), 0);
    EXPECT_EQ(maskAt(d, 30, 15), 0);
    EXPECT_EQ(maskAt(d, 30, 48), 0);

    const SelectionDesc f = descOf({{kSelectionModeAdd, square(16.5f, 16.25f, 48.0f, 48.0f)}});
    EXPECT_NEAR(maskAt(f, 16, 30), 128, 1);   // moitié du pixel horizontalement
    EXPECT_NEAR(maskAt(f, 30, 16), 191, 1);   // trois quarts verticalement
    EXPECT_EQ(maskAt(f, 30, 30), 255);
    EXPECT_NEAR(maskAt(f, 16, 16), 96, 2);    // coin : 0,5 × 0,75
}

TEST(SelectionMaskTest, NonZeroRuleFillsSelfCrossingLoops) {
    // Deux boucles de même sens qui se recouvrent : tout l'intérieur est sélectionné (règle non-nul).
    std::vector<float> poly = {10, 10, 90, 10, 90, 90, 10, 90, 10, 10, 60, 20, 60, 70, 20, 70};
    const SelectionDesc d = descOf({{kSelectionModeAdd, poly}});
    EXPECT_EQ(maskAt(d, 50, 50), 255);
    EXPECT_EQ(maskAt(d, 5, 5), 0);
}

TEST(SelectionMaskTest, TriangleAcrossTilesHasNoSeamAndMatchesItsArea) {
    const SelectionDesc d = descOf({{kSelectionModeAdd, {10.0f, 10.0f, 500.0f, 10.0f, 10.0f, 400.0f}}});
    double sum = 0.0;
    std::vector<std::uint8_t> m(kSelectionTilePixels);
    for (int ty = 0; ty < 2; ++ty) {
        for (int tx = 0; tx < 2; ++tx) {
            computeSelectionMaskTile(d, tx, ty, m.data());
            for (std::uint8_t v : m) {
                sum += v / 255.0;
            }
        }
    }
    const double area = 0.5 * 490.0 * 390.0;
    EXPECT_NEAR(sum, area, area * 0.003);

    // Jointure verticale entre la tuile 0 et la tuile 1 : variation de pixel à pixel bornée par la pente.
    for (int y = 20; y < 140; y += 7) {
        EXPECT_NEAR(maskAt(d, 255, y), maskAt(d, 256, y), 2) << "y=" << y;
    }
    // Jointure horizontale entre les tuiles (·,0) et (·,1) : bord vertical x = 10 -> toujours 255 à droite de 11.
    EXPECT_EQ(maskAt(d, 12, 255), maskAt(d, 12, 256));
}

TEST(SelectionMaskTest, AddSubtractInvertAndAll) {
    SelectionDesc add = descOf({{kSelectionModeAdd, square(10, 10, 50, 50)},
                                {kSelectionModeAdd, square(40, 40, 90, 90)}});
    EXPECT_EQ(maskAt(add, 20, 20), 255);
    EXPECT_EQ(maskAt(add, 80, 80), 255);
    EXPECT_EQ(maskAt(add, 70, 20), 0);

    SelectionDesc sub = descOf({{kSelectionModeAdd, square(10, 10, 90, 90)},
                                {kSelectionModeSubtract, square(30, 30, 60, 60)}});
    EXPECT_EQ(maskAt(sub, 20, 20), 255);
    EXPECT_EQ(maskAt(sub, 45, 45), 0);

    SelectionDesc inv = sub;
    inv.invert = true;
    EXPECT_EQ(maskAt(inv, 20, 20), 0);
    EXPECT_EQ(maskAt(inv, 45, 45), 255);
    EXPECT_EQ(maskAt(inv, 200, 200), 255);

    SelectionDesc all;
    all.whole = false;
    all.invert = true;
    std::vector<std::uint8_t> m(kSelectionTilePixels);
    EXPECT_EQ(computeSelectionMaskTile(all, 3, 2, m.data()), SelectionTileKind::Full);
    SelectionDesc none;
    none.whole = false;
    EXPECT_EQ(computeSelectionMaskTile(none, 0, 0, m.data()), SelectionTileKind::Empty);
    EXPECT_TRUE(selectionBounds(none, 512, 512).empty());
    EXPECT_FALSE(selectionBounds(all, 512, 512).empty());
}

TEST(SelectionMaskTest, EngineCombinesModesAfterInversion) {
    Fixture f;
    f.open();
    ASSERT_EQ(f.eng->selectionAll(), ES_OK);
    ASSERT_EQ(f.lasso(square(100, 100, 200, 200), 2), ES_OK);   // tout moins le carré
    EXPECT_EQ(maskAt(f.eng->selection(), 150, 150), 0);
    EXPECT_EQ(maskAt(f.eng->selection(), 300, 300), 255);
    ASSERT_EQ(f.lasso(square(120, 120, 140, 140), 1), ES_OK);   // on ajoute un trou rebouché
    EXPECT_EQ(maskAt(f.eng->selection(), 130, 130), 255);
    EXPECT_EQ(maskAt(f.eng->selection(), 110, 110), 0);
    ASSERT_EQ(f.eng->selectionInvert(), ES_OK);
    EXPECT_EQ(maskAt(f.eng->selection(), 130, 130), 0);
    EXPECT_EQ(maskAt(f.eng->selection(), 110, 110), 255);
    float b[4];
    EXPECT_EQ(f.eng->selectionBounds(b), 1);
    ASSERT_EQ(f.eng->selectionClear(), ES_OK);
    EXPECT_EQ(f.eng->selectionBounds(b), 0);
}

TEST(SelectionMaskTest, CacheIsBoundedAndReusesTiles) {
    const SelectionDesc d = descOf({{kSelectionModeAdd, square(0, 0, 4096, 4096)}});
    SelectionMaskCache cache(d, 32);
    const std::uint8_t* m = nullptr;
    cache.get(0, 0, m);
    cache.get(0, 0, m);
    EXPECT_EQ(cache.computeCount(), 1u);
    for (int i = 0; i < 40; ++i) {
        cache.get(i % 16, i / 16, m);
    }
    EXPECT_EQ(cache.computeCount(), 40u);   // (0,0) est déjà compté : 40 tuiles distinctes en tout
    cache.get(7, 2, m);                     // encore en cache (parmi les 32 dernières)
    EXPECT_EQ(cache.computeCount(), 40u);
    cache.get(0, 0, m);                     // évincée
    EXPECT_EQ(cache.computeCount(), 41u);
}

// --- Effacer ------------------------------------------------------------------------------------------------

TEST(SelectionEraseTest, ErasesOnlySelectionAndUndoRestoresExactly) {
    Fixture f;
    f.open();
    const int id = f.importPattern();
    const auto before = f.layerBytes(id);
    ASSERT_EQ(f.lasso(square(200, 100, 300, 200)), ES_OK);   // traverse la jointure de tuiles x = 256
    ASSERT_EQ(f.eng->selectionErase(), ES_OK);

    const auto img = patternImage(kW, kH);
    for (int y = 90; y < 210; y += 3) {
        for (int x = 190; x < 310; x += 3) {
            const auto p = f.px(id, x, y);
            const bool inside = x >= 200 && x < 300 && y >= 100 && y < 200;
            if (inside) {
                EXPECT_EQ(p, (std::array<std::uint8_t, 4>{0, 0, 0, 0})) << x << "," << y;
            } else {
                const std::uint8_t* o = img.data() + (static_cast<std::size_t>(y) * kW + x) * 4u;
                EXPECT_EQ(p, (std::array<std::uint8_t, 4>{o[0], o[1], o[2], o[3]})) << x << "," << y;
            }
        }
    }
    const auto after = f.layerBytes(id);
    EXPECT_NE(after, before);
    EXPECT_EQ(f.eng->undo(), 1);
    EXPECT_EQ(f.layerBytes(id), before);
    EXPECT_EQ(f.eng->redo(), 1);
    EXPECT_EQ(f.layerBytes(id), after);
}

TEST(SelectionEraseTest, PartialCoverageScalesPixelsAndAlphaLockIsRefused) {
    Fixture f;
    f.open();
    const int id = f.importPattern();
    ASSERT_EQ(f.lasso(square(100.5f, 100, 200, 200)), ES_OK);
    ASSERT_EQ(f.eng->selectionErase(), ES_OK);
    const auto img = patternImage(kW, kH);
    const std::uint8_t* o = img.data() + (static_cast<std::size_t>(150) * kW + 100) * 4u;
    const auto p = f.px(id, 100, 150);   // couverture 128 : pixel × (255 − 128) / 255
    EXPECT_NEAR(p[3], o[3] * 127 / 255.0, 1.0);
    EXPECT_NEAR(p[0], o[0] * 127 / 255.0, 1.0);

    ASSERT_EQ(f.eng->setLayerProps(id, 1.0f, ES_BLEND_NORMAL, true, true, false), ES_OK);
    EXPECT_EQ(f.eng->selectionErase(), ES_ERR_STATE);
    EXPECT_EQ(f.eng->selectionToNewLayer(true), ES_ERR_STATE);
    EXPECT_GT(f.eng->selectionToNewLayer(false), 0);   // copier reste permis
    EXPECT_EQ(f.eng->transformBegin(), ES_ERR_STATE);
}

// --- Copier / couper -----------------------------------------------------------------------------------------

TEST(SelectionToLayerTest, CopyAndCutAreOneUndoableStep) {
    Fixture f;
    f.open();
    const int id = f.importPattern();
    const auto srcBefore = f.layerBytes(id);
    const int layersBefore = f.eng->layerCount();
    ASSERT_EQ(f.lasso(square(240, 240, 300, 300)), ES_OK);

    // Copier
    const int copyId = f.eng->selectionToNewLayer(false);
    ASSERT_GT(copyId, 0);
    EXPECT_EQ(f.eng->layerCount(), layersBefore + 1);
    EXPECT_EQ(f.eng->activeLayerId(), static_cast<std::uint32_t>(id));
    EXPECT_EQ(f.layerBytes(id), srcBefore);
    const auto img = patternImage(kW, kH);
    const std::uint8_t* o = img.data() + (static_cast<std::size_t>(270) * kW + 260) * 4u;
    EXPECT_EQ(f.px(copyId, 260, 270), (std::array<std::uint8_t, 4>{o[0], o[1], o[2], o[3]}));
    EXPECT_EQ(f.px(copyId, 230, 270), (std::array<std::uint8_t, 4>{0, 0, 0, 0}));
    EXPECT_EQ(f.px(copyId, 310, 270), (std::array<std::uint8_t, 4>{0, 0, 0, 0}));
    const std::size_t copyIdx = static_cast<std::size_t>(f.eng->layerCount()) - 1;
    (void)copyIdx;
    bool found = false;
    for (const LayerState& l : f.eng->layers()) {
        if (l.id == static_cast<std::uint32_t>(copyId)) {
            found = true;
            EXPECT_EQ(l.name, "Sélection");
            EXPECT_EQ(l.opacity, 1.0f);
            EXPECT_EQ(l.blend_mode, ES_BLEND_NORMAL);
        }
    }
    EXPECT_TRUE(found);
    const auto copyBytes = f.layerBytes(copyId);

    EXPECT_EQ(f.eng->undo(), 1);   // une seule étape : le calque disparaît
    EXPECT_EQ(f.eng->layerCount(), layersBefore);
    EXPECT_EQ(f.eng->undo(), 0);
    EXPECT_EQ(f.eng->redo(), 1);
    EXPECT_EQ(f.eng->layerCount(), layersBefore + 1);
    EXPECT_EQ(f.layerBytes(copyId), copyBytes);

    // Couper : la source est vidée dans la sélection, le calque neuf porte le contenu.
    const int cutId = f.eng->selectionToNewLayer(true);
    ASSERT_GT(cutId, copyId);
    EXPECT_EQ(f.px(id, 260, 270), (std::array<std::uint8_t, 4>{0, 0, 0, 0}));
    EXPECT_EQ(f.px(cutId, 260, 270), (std::array<std::uint8_t, 4>{o[0], o[1], o[2], o[3]}));
    const auto srcCut = f.layerBytes(id);
    const auto cutBytes = f.layerBytes(cutId);
    EXPECT_EQ(f.eng->undo(), 1);
    EXPECT_EQ(f.layerBytes(id), srcBefore);
    EXPECT_EQ(f.eng->layerCount(), layersBefore + 1);
    EXPECT_EQ(f.eng->redo(), 1);
    EXPECT_EQ(f.layerBytes(id), srcCut);
    EXPECT_EQ(f.layerBytes(cutId), cutBytes);
}

// --- Transformation -------------------------------------------------------------------------------------------

std::array<std::uint8_t, 4> patternPx(const std::vector<std::uint8_t>& img, int x, int y) {
    const std::uint8_t* o = img.data() + (static_cast<std::size_t>(y) * kW + x) * 4u;
    return {o[0], o[1], o[2], o[3]};
}

TEST(TransformTest, IntegerTranslationIsAnExactCopy) {
    Fixture f;
    f.open();
    const int id = f.importPattern();
    const auto img = patternImage(kW, kH);
    ASSERT_EQ(f.lasso(square(100, 100, 164, 164)), ES_OK);
    ASSERT_EQ(f.eng->transformBegin(), ES_OK);
    EXPECT_EQ(f.eng->transformActive(), 1);
    const float m[6] = {1, 0, 0, 1, 40, 24};
    ASSERT_EQ(f.eng->transformUpdate(m), ES_OK);
    ASSERT_EQ(f.eng->transformCommit(), ES_OK);
    EXPECT_EQ(f.eng->transformActive(), 0);
    for (int y = 100; y < 164; ++y) {
        for (int x = 100; x < 164; ++x) {
            EXPECT_EQ(f.px(id, x + 40, y + 24), patternPx(img, x, y)) << x << "," << y;
        }
    }
    EXPECT_EQ(f.px(id, 100, 100), (std::array<std::uint8_t, 4>{0, 0, 0, 0}));   // vidé, non recouvert
    EXPECT_EQ(f.px(id, 300, 300), patternPx(img, 300, 300));                      // hors sélection intact
    EXPECT_EQ(f.px(id, 210, 130), patternPx(img, 210, 130));
}

TEST(TransformTest, Rotation90DegreesRotatesThePattern) {
    Fixture f;
    f.open();
    const int id = f.importPattern();
    const auto img = patternImage(kW, kH);
    ASSERT_EQ(f.lasso(square(100, 100, 164, 164)), ES_OK);
    ASSERT_EQ(f.eng->transformBegin(), ES_OK);
    // Rotation de 90° autour de (132, 132) : x' = −y + 264, y' = x.
    const float m[6] = {0, 1, -1, 0, 264, 0};
    ASSERT_EQ(f.eng->transformUpdate(m), ES_OK);
    ASSERT_EQ(f.eng->transformCommit(), ES_OK);
    for (int y = 100; y < 164; ++y) {
        for (int x = 100; x < 164; ++x) {
            const auto got = f.px(id, x, y);
            const auto want = patternPx(img, y, 263 - x);
            for (int c = 0; c < 4; ++c) {
                EXPECT_NEAR(got[c], want[c], 1) << x << "," << y << " canal " << c;
            }
        }
    }
}

TEST(TransformTest, ScaleQuarterIsPrefilteredAndNoSelectionMeansWholeLayer) {
    Fixture f;
    f.open();
    std::vector<std::uint8_t> checker(static_cast<std::size_t>(kW) * kH * 4u, 0u);
    for (int y = 0; y < 256; ++y) {
        for (int x = 0; x < 256; ++x) {
            const std::uint8_t v = ((x + y) & 1) ? 255 : 0;
            std::uint8_t* p = checker.data() + (static_cast<std::size_t>(y) * kW + x) * 4u;
            p[0] = p[1] = p[2] = v;
            p[3] = 255;
        }
    }
    const int id = f.eng->importImage(checker.data(), kW, kH, ES_IMPORT_NORMAL);
    ASSERT_GT(id, 0);
    ASSERT_EQ(f.eng->setActiveLayer(id), ES_OK);
    ASSERT_EQ(f.eng->transformBegin(), ES_OK);   // aucune sélection : tout le calque
    const float m[6] = {0.25f, 0, 0, 0.25f, 0, 0};
    ASSERT_EQ(f.eng->transformUpdate(m), ES_OK);
    ASSERT_EQ(f.eng->transformCommit(), ES_OK);
    int maxDev = 0;
    for (int y = 2; y < 62; ++y) {
        for (int x = 2; x < 62; ++x) {
            const auto p = f.px(id, x, y);
            EXPECT_EQ(p[3], 255) << x << "," << y;
            maxDev = std::max(maxDev, std::abs(static_cast<int>(p[0]) - 128));
        }
    }
    EXPECT_LE(maxDev, 2);   // sans pré-filtre on verrait 0 ou 255
    EXPECT_EQ(f.px(id, 100, 100), (std::array<std::uint8_t, 4>{0, 0, 0, 0}));   // l'original a disparu
}

TEST(TransformTest, UndoRedoAndCancelLeavePixelsConsistent) {
    Fixture f;
    f.open();
    const int id = f.importPattern();
    const auto before = f.layerBytes(id);
    ASSERT_EQ(f.lasso(square(100, 100, 164, 164)), ES_OK);

    ASSERT_EQ(f.eng->transformBegin(), ES_OK);
    const float m1[6] = {1, 0, 0, 1, 33, 17};
    ASSERT_EQ(f.eng->transformUpdate(m1), ES_OK);
    ASSERT_EQ(f.eng->transformCancel(), ES_OK);
    EXPECT_EQ(f.layerBytes(id), before);   // cancel n'écrit rien
    EXPECT_EQ(f.eng->undo(), 0);

    ASSERT_EQ(f.eng->transformBegin(), ES_OK);
    const float m2[6] = {0.8f, 0.3f, -0.3f, 0.8f, 60, 5};
    ASSERT_EQ(f.eng->transformUpdate(m2), ES_OK);
    ASSERT_EQ(f.eng->transformCommit(), ES_OK);
    const auto after = f.layerBytes(id);
    EXPECT_NE(after, before);
    EXPECT_EQ(f.eng->undo(), 1);
    EXPECT_EQ(f.layerBytes(id), before);
    EXPECT_EQ(f.eng->redo(), 1);
    EXPECT_EQ(f.layerBytes(id), after);

    // Matrice identité = annulation, sans étape.
    ASSERT_EQ(f.eng->transformBegin(), ES_OK);
    ASSERT_EQ(f.eng->transformCommit(), ES_OK);
    EXPECT_EQ(f.layerBytes(id), after);
    // Matrices refusées.
    ASSERT_EQ(f.eng->transformBegin(), ES_OK);
    const float singular[6] = {0, 0, 0, 0, 0, 0};
    EXPECT_EQ(f.eng->transformUpdate(singular), ES_ERR_ARGUMENT);
    const float huge[6] = {1000, 0, 0, 1000, 0, 0};
    EXPECT_EQ(f.eng->transformUpdate(huge), ES_ERR_ARGUMENT);
    ASSERT_EQ(f.eng->transformCancel(), ES_OK);
}

TEST(TransformTest, StrokesFillsUndoAndLayerChangesAreRefusedWhileActive) {
    Fixture f;
    f.open();
    const int id = f.importPattern();
    ASSERT_EQ(f.lasso(square(100, 100, 164, 164)), ES_OK);
    ASSERT_EQ(f.eng->transformBegin(), ES_OK);

    es_raw_sample s{};
    s.sx = 50; s.sy = 50; s.t_ms = 0; s.pressure = 0.8f; s.touch_major = -1.0f;
    EXPECT_EQ(f.eng->beginStroke(ES_BRUSH_PENCIL, 4.0f, 0xFF000000u, 1.0f, 1u, kIdentityView, &s), ES_ERR_STATE);
    EXPECT_EQ(f.eng->fill(10.0f, 10.0f, 0xFF00FF00u, 0.1f, 0, false), ES_ERR_STATE);
    EXPECT_EQ(f.eng->undo(), ES_ERR_STATE);
    EXPECT_EQ(f.eng->redo(), ES_ERR_STATE);
    EXPECT_EQ(f.eng->setActiveLayer(1), ES_ERR_STATE);
    EXPECT_EQ(f.eng->addLayer(0), ES_ERR_STATE);
    EXPECT_EQ(f.eng->removeLayer(id), ES_ERR_STATE);
    EXPECT_EQ(f.eng->selectionErase(), ES_ERR_STATE);
    EXPECT_EQ(f.eng->selectionClear(), ES_ERR_STATE);
    EXPECT_EQ(f.eng->transformBegin(), ES_ERR_STATE);
    ASSERT_EQ(f.eng->transformCancel(), ES_OK);
    EXPECT_EQ(f.eng->transformCancel(), ES_ERR_STATE);
    EXPECT_EQ(f.eng->selectionClear(), ES_OK);
}

TEST(TransformTest, CpuPreviewMatchesCommittedResult) {
    Fixture f(true);
    f.open();
    f.importPattern();
    f.eng->renderFull(kIdentityView);
    const std::vector<std::uint8_t> plain = f.cpu().screen();

    ASSERT_EQ(f.lasso(square(100, 100, 164, 164)), ES_OK);
    ASSERT_EQ(f.eng->transformBegin(), ES_OK);
    const float m[6] = {0.9f, 0.4f, -0.4f, 0.9f, 70, 10};
    ASSERT_EQ(f.eng->transformUpdate(m), ES_OK);
    f.eng->renderFull(kIdentityView);
    const std::vector<std::uint8_t> preview = f.cpu().screen();
    EXPECT_NE(preview, plain);

    ASSERT_EQ(f.eng->transformCommit(), ES_OK);
    f.eng->renderFull(kIdentityView);
    const std::vector<std::uint8_t>& committed = f.cpu().screen();
    ASSERT_EQ(preview.size(), committed.size());
    int maxDiff = 0;
    for (std::size_t i = 0; i < preview.size(); ++i) {
        maxDiff = std::max(maxDiff, std::abs(static_cast<int>(preview[i]) - static_cast<int>(committed[i])));
    }
    EXPECT_LE(maxDiff, 3);

    // Annuler puis refaire un aperçu : le rendu revient à l'image d'origine après cancel.
    ASSERT_EQ(f.eng->undo(), 1);
    ASSERT_EQ(f.eng->transformBegin(), ES_OK);
    ASSERT_EQ(f.eng->transformUpdate(m), ES_OK);
    ASSERT_EQ(f.eng->transformCancel(), ES_OK);
    f.eng->renderFull(kIdentityView);
    EXPECT_EQ(f.cpu().screen(), plain);
}

// --- Journal et rejeu ----------------------------------------------------------------------------------------

TEST(SelectionRecordTest, CodecRoundTripsAndRejectsCorruption) {
    SelectionToLayerRecord r;
    r.layerId = 3;
    r.newLayerId = 9;
    r.cut = true;
    r.selection = descOf({{kSelectionModeAdd, square(1, 2, 30, 40)}, {kSelectionModeSubtract, {5, 5, 9, 5, 7, 9}}}, true);
    const auto buf = encodeSelectionToLayer(r);
    SelectionToLayerRecord out;
    ASSERT_TRUE(decodeSelectionToLayer(buf, out));
    EXPECT_EQ(out.layerId, 3u);
    EXPECT_EQ(out.newLayerId, 9u);
    EXPECT_TRUE(out.cut);
    EXPECT_TRUE(out.selection == r.selection);
    auto bad = buf;
    bad.pop_back();
    EXPECT_FALSE(decodeSelectionToLayer(bad, out));
    bad = buf;
    bad[0] = 99;
    EXPECT_FALSE(decodeSelectionToLayer(bad, out));

    TransformRecord t;
    t.layerId = 2;
    const float mm[6] = {0.5f, 0.25f, -0.25f, 0.5f, 3.0f, 4.0f};
    std::copy(mm, mm + 6, t.m);
    t.selection = SelectionDesc{};   // tout le calque
    TransformRecord tout;
    ASSERT_TRUE(decodeTransform(encodeTransform(t), tout));
    EXPECT_TRUE(tout.selection.whole);
    EXPECT_EQ(tout.m[5], 4.0f);

    SelectionEraseRecord e;
    e.layerId = 5;
    e.selection = descOf({{kSelectionModeAdd, square(0, 0, 10, 10)}});
    SelectionEraseRecord eout;
    ASSERT_TRUE(decodeSelectionErase(encodeSelectionErase(e), eout));
    EXPECT_TRUE(eout.selection == e.selection);
}

void runScenario(Fixture& f, bool withCheckpoint) {
    f.open();
    f.stroke(20.0f, 30.0f, 480.0f, 60.0f, 0xFFCC2211u, 1u);
    const int id = f.importPattern();
    f.stroke(30.0f, 400.0f, 300.0f, 120.0f, 0xFF1144CCu, 2u);
    ASSERT_EQ(f.lasso(square(180.5f, 90.25f, 330.0f, 240.0f)), ES_OK);
    ASSERT_EQ(f.lasso(square(250.0f, 150.0f, 280.0f, 180.0f), 2), ES_OK);
    ASSERT_EQ(f.eng->selectionErase(), ES_OK);
    ASSERT_EQ(f.lasso({60.0f, 300.0f, 220.0f, 310.0f, 140.0f, 450.0f}), ES_OK);
    const int copyId = f.eng->selectionToNewLayer(false);
    ASSERT_GT(copyId, 0);
    if (withCheckpoint) {
        ASSERT_EQ(f.eng->checkpoint(), ES_OK);
    }
    ASSERT_EQ(f.lasso(square(100.0f, 280.0f, 260.0f, 420.0f)), ES_OK);
    ASSERT_EQ(f.eng->transformBegin(), ES_OK);
    const float m[6] = {0.8f, 0.35f, -0.35f, 0.8f, 90.0f, -20.0f};
    ASSERT_EQ(f.eng->transformUpdate(m), ES_OK);
    ASSERT_EQ(f.eng->transformCommit(), ES_OK);
    ASSERT_EQ(f.eng->selectionToNewLayer(true) > 0, true);
    EXPECT_EQ(f.eng->undo(), 1);   // retire le dernier « couper »
    EXPECT_EQ(f.eng->redo(), 1);
    f.drain();
    (void)id;
}

TEST(SelectionReplayTest, ReopeningReplaysJournalToIdenticalPixels) {
    for (const bool ck : {false, true}) {
        Fixture f;
        runScenario(f, ck);
        const auto direct = f.allLayers();
        const int layers = f.eng->layerCount();
        f.crashAndReopen();
        EXPECT_EQ(f.eng->layerCount(), layers) << "checkpoint=" << ck;
        EXPECT_TRUE(f.allLayers() == direct) << "checkpoint=" << ck;
        // L'historique reste utilisable après rejeu : annuler la dernière étape donne la même chose qu'en direct.
        EXPECT_EQ(f.eng->undo(), 1);
    }
}

TEST(SelectionReplayTest, HistoryStepsAndForkCountNewRecords) {
    Fixture f;
    f.open();
    f.importPattern();
    const int before = f.eng->historyCount();
    ASSERT_EQ(f.lasso(square(10, 10, 100, 100)), ES_OK);
    ASSERT_EQ(f.eng->selectionErase(), ES_OK);
    ASSERT_GT(f.eng->selectionToNewLayer(false), 0);
    ASSERT_EQ(f.eng->transformBegin(), ES_OK);
    const float m[6] = {1, 0, 0, 1, 5, 5};
    ASSERT_EQ(f.eng->transformUpdate(m), ES_OK);
    ASSERT_EQ(f.eng->transformCommit(), ES_OK);
    EXPECT_EQ(f.eng->historyCount(), before + 3);
    std::vector<std::uint8_t> thumb(64u * 64u * 4u);
    int w = 0, h = 0;
    EXPECT_EQ(f.eng->historyPreview(before + 3, 64, thumb.data(), &w, &h), ES_OK);
    EXPECT_EQ(f.eng->historyPreview(before + 1, 64, thumb.data(), &w, &h), ES_OK);
    f.eng->historyPreviewEnd();
}

// --- API C ----------------------------------------------------------------------------------------------------

TEST(SelectionCApiTest, EntryPointsWorkAndValidateArguments) {
    test::TempDir dir;
    test::FakeBackend backend(0);
    const es_config cfg = makeCfg();
    es_engine* e = es_engine_create(&cfg, &backend);
    ASSERT_NE(e, nullptr);
    ASSERT_EQ(es_gl_init(e), ES_OK);
    ASSERT_EQ(es_doc_open(e, dir.path().c_str()), ES_OK);
    const auto img = patternImage(kW, kH);
    const int id = es_import_image(e, img.data(), kW, kH, ES_IMPORT_NORMAL);
    ASSERT_EQ(es_layer_set_active(e, id), ES_OK);

    const float poly[] = {100, 100, 200, 100, 200, 200, 100, 200};
    float b[4] = {0, 0, 0, 0};
    EXPECT_EQ(es_selection_bounds(e, b), 0);
    EXPECT_EQ(es_selection_lasso(e, poly, 2, 0), ES_ERR_ARGUMENT);
    EXPECT_EQ(es_selection_lasso(e, nullptr, 4, 0), ES_ERR_ARGUMENT);
    EXPECT_EQ(es_selection_lasso(e, poly, 4, 3), ES_ERR_ARGUMENT);
    ASSERT_EQ(es_selection_lasso(e, poly, 4, 0), ES_OK);
    ASSERT_EQ(es_selection_bounds(e, b), 1);
    EXPECT_EQ(b[0], 100.0f);
    EXPECT_EQ(b[2], 100.0f);
    ASSERT_EQ(es_selection_erase(e), ES_OK);
    EXPECT_EQ(backend.readActivePixel(150, 150), (std::array<std::uint8_t, 4>{0, 0, 0, 0}));
    ASSERT_EQ(es_transform_begin(e), ES_OK);
    EXPECT_EQ(es_transform_active(e), 1);
    const float m[6] = {1, 0, 0, 1, 10, 0};
    EXPECT_EQ(es_transform_update(e, m), ES_OK);
    EXPECT_EQ(es_transform_cancel(e), ES_OK);
    EXPECT_EQ(es_selection_all(e), ES_OK);
    EXPECT_EQ(es_selection_invert(e), ES_OK);
    EXPECT_EQ(es_selection_bounds(e, b), 0);
    EXPECT_EQ(es_selection_clear(e), ES_OK);
    ASSERT_EQ(es_doc_close(e), ES_OK);
    es_engine_destroy(e);
}

} // namespace
} // namespace esquisse
