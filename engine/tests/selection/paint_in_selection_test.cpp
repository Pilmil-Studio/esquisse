// Peindre dans la sélection (v3, partie C) : traits, gomme, estompe, aquarelle et remplissage limités à la couverture
// de la sélection active ; journal (STROKE_BEGIN v6, FILL v3) ; rejeu au pixel près, y compris après réouverture.
#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <vector>

#include "../core/FakeBackend.hpp"
#include "../doc/test_temp_dir.hpp"
#include "core/Engine.hpp"
#include "core/RecordCodec.hpp"
#include "esquisse_engine.h"
#include "render_cpu/CpuRenderBackend.hpp"
#include "selection/SelectionMask.hpp"
#include "tiles/TileConstants.hpp"

namespace esquisse {
namespace {

constexpr float kIdentityView[9] = {1.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 1.f};
constexpr int kW = 512;
constexpr int kH = 512;

es_config makeCfg() {
    es_config cfg{};
    cfg.budget_bytes = 64u * 1024u * 1024u;
    cfg.canvas_w = kW;
    cfg.canvas_h = kH;
    cfg.dp_per_px = 1.5f;
    return cfg;
}

std::vector<float> square(float x0, float y0, float x1, float y1) {
    return {x0, y0, x1, y0, x1, y1, x0, y1};
}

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
    void open() {
        cfg_ = makeCfg();
        eng.reset(new Engine(cfg_, &cpuBackend_));
        ASSERT_EQ(eng->glInit(), ES_OK);
        ASSERT_EQ(eng->openDocument(dir.path().c_str()), ES_OK);
    }

    void crashAndReopen() {
        eng.reset();
        open();
    }

    void drain() {
        for (int i = 0; i < 100000 && eng->idle(1000000) != 0; ++i) {
        }
    }

    int activeLayer() const { return static_cast<int>(eng->layers().back().id); }

    int importPattern() {
        const auto img = patternImage(kW, kH);
        const int id = eng->importImage(img.data(), kW, kH, ES_IMPORT_NORMAL);
        EXPECT_GT(id, 0);
        EXPECT_EQ(eng->setActiveLayer(id), ES_OK);
        return id;
    }

    int lasso(const std::vector<float>& poly, int mode = 0) {
        return eng->selectionLasso(poly.data(), static_cast<int>(poly.size() / 2), mode);
    }

    std::vector<std::uint8_t> layerBytes(int layer) {
        std::vector<std::uint8_t> out(static_cast<std::size_t>(kW) * kH * 4u, 0);
        std::vector<std::uint8_t> t(kTileBytes);
        for (std::uint32_t ty = 0; ty * 256 < static_cast<std::uint32_t>(kH); ++ty) {
            for (std::uint32_t tx = 0; tx * 256 < static_cast<std::uint32_t>(kW); ++tx) {
                eng->tileStore()->read(makeTileKey(static_cast<std::uint16_t>(layer), static_cast<std::uint16_t>(tx),
                                                   static_cast<std::uint16_t>(ty)), t.data());
                for (std::uint32_t y = 0; y < 256; ++y) {
                    for (std::uint32_t x = 0; x < 256; ++x) {
                        std::memcpy(out.data() + (static_cast<std::size_t>(ty * 256 + y) * kW + tx * 256 + x) * 4u,
                                    t.data() + (static_cast<std::size_t>(y) * 256 + x) * 4u, 4u);
                    }
                }
            }
        }
        return out;
    }

    std::vector<std::vector<std::uint8_t>> allLayers() {
        std::vector<std::vector<std::uint8_t>> v;
        for (const LayerState& l : eng->layers()) {
            v.push_back(layerBytes(static_cast<int>(l.id)));
        }
        return v;
    }

    void stroke(int brush, float x0, float y0, float x1, float y1, std::uint32_t color, std::uint64_t seed,
                float radius = 8.0f) {
        es_raw_sample s0{};
        s0.sx = x0; s0.sy = y0; s0.t_ms = seed * 1000.0; s0.pressure = 0.8f; s0.touch_major = -1.0f;
        ASSERT_EQ(eng->beginStroke(brush, radius, color, 1.0f, seed, kIdentityView, &s0), ES_OK);
        std::vector<es_raw_sample> pts;
        for (int i = 1; i <= 12; ++i) {
            es_raw_sample s{};
            const float u = static_cast<float>(i) / 12.0f;
            s.sx = x0 + (x1 - x0) * u; s.sy = y0 + (y1 - y0) * u;
            s.t_ms = seed * 1000.0 + i * 12.0; s.pressure = 0.8f; s.touch_major = -1.0f;
            pts.push_back(s);
        }
        ASSERT_EQ(eng->addStrokeSamples(pts.data(), static_cast<int>(pts.size())), ES_OK);
        ASSERT_EQ(eng->endStroke(), ES_OK);
        drain();
    }

    test::TempDir dir;
    std::unique_ptr<Engine> eng;
    es_config cfg_{};
    CpuRenderBackend cpuBackend_;
};

std::array<std::uint8_t, 4> at(const std::vector<std::uint8_t>& b, int x, int y) {
    const std::size_t i = (static_cast<std::size_t>(y) * kW + x) * 4u;
    return {b[i], b[i + 1], b[i + 2], b[i + 3]};
}

// Sélection d'essai : x de 200,5 à 300 (bord gauche à demi couvert : couverture 128), y de 100 à 200.
const std::vector<float> kSel = square(200.5f, 100.0f, 300.0f, 200.0f);

// Aucun pixel hors de la sélection (couverture nulle) ne doit avoir changé par rapport à `ref`.
void expectUntouchedOutside(const std::vector<std::uint8_t>& after, const std::vector<std::uint8_t>& ref) {
    int diffsOutside = 0;
    for (int y = 0; y < kH; ++y) {
        for (int x = 0; x < kW; ++x) {
            const bool outside = x < 200 || x >= 300 || y < 100 || y >= 200;
            if (outside && at(after, x, y) != at(ref, x, y)) {
                ++diffsOutside;
            }
        }
    }
    EXPECT_EQ(diffsOutside, 0);
}

int changedInside(const std::vector<std::uint8_t>& after, const std::vector<std::uint8_t>& ref) {
    int n = 0;
    for (int y = 100; y < 200; ++y) {
        for (int x = 200; x < 300; ++x) {
            if (at(after, x, y) != at(ref, x, y)) {
                ++n;
            }
        }
    }
    return n;
}

TEST(PaintInSelectionTest, StrokeAcrossTheEdgeLeavesTheOutsideIntactWithAnAntialiasedTransition) {
    Fixture plain;
    plain.open();
    plain.stroke(ES_BRUSH_MARKER, 100.0f, 150.0f, 400.0f, 150.0f, 0xFF204080u, 7);
    const auto full = plain.layerBytes(plain.activeLayer());

    Fixture f;
    f.open();
    const auto empty = f.layerBytes(f.activeLayer());
    ASSERT_EQ(f.lasso(kSel), ES_OK);
    f.stroke(ES_BRUSH_MARKER, 100.0f, 150.0f, 400.0f, 150.0f, 0xFF204080u, 7);
    const auto after = f.layerBytes(f.activeLayer());

    expectUntouchedOutside(after, empty);
    // Intérieur : identique au trait sans sélection.
    EXPECT_EQ(at(after, 250, 150), at(full, 250, 150));
    EXPECT_GT(at(after, 250, 150)[3], 100);
    // Bord anticrénelé (couverture 128) : environ la moitié de l'alpha du trait complet.
    const double a = at(full, 200, 150)[3];
    ASSERT_GT(a, 100.0);
    EXPECT_GT(at(after, 200, 150)[3], 0);
    EXPECT_NEAR(at(after, 200, 150)[3], a * 128.0 / 255.0, 3.0);
    EXPECT_EQ(at(after, 199, 150)[3], 0);
    EXPECT_EQ(at(after, 300, 150)[3], 0);
}

TEST(PaintInSelectionTest, WatercolorWetLayerIsMaskedToo) {
    Fixture f;
    f.open();
    const auto empty = f.layerBytes(f.activeLayer());
    ASSERT_EQ(f.lasso(kSel), ES_OK);
    f.stroke(ES_BRUSH_WATERCOLOR, 100.0f, 150.0f, 400.0f, 150.0f, 0xFF3070C0u, 9, 14.0f);
    const auto after = f.layerBytes(f.activeLayer());
    expectUntouchedOutside(after, empty);
    EXPECT_GT(changedInside(after, empty), 500);
    EXPECT_GT(at(after, 250, 150)[3], 0);
}

TEST(PaintInSelectionTest, EraserOnlyErasesInsideTheSelection) {
    Fixture f;
    f.open();
    const int id = f.importPattern();
    const auto before = f.layerBytes(id);
    ASSERT_EQ(f.lasso(kSel), ES_OK);
    f.stroke(ES_BRUSH_ERASER, 100.0f, 150.0f, 400.0f, 150.0f, 0xFF000000u, 11, 12.0f);
    const auto after = f.layerBytes(id);
    expectUntouchedOutside(after, before);
    EXPECT_GT(changedInside(after, before), 500);
    EXPECT_LT(at(after, 250, 150)[3], 255);
}

TEST(PaintInSelectionTest, SmudgeOnlyMovesPixelsInsideTheSelection) {
    Fixture f;
    f.open();
    const int id = f.importPattern();
    const auto before = f.layerBytes(id);
    ASSERT_EQ(f.lasso(kSel), ES_OK);
    f.stroke(ES_BRUSH_SMUDGE, 120.0f, 150.0f, 380.0f, 160.0f, 0xFF000000u, 13, 16.0f);
    const auto after = f.layerBytes(id);
    expectUntouchedOutside(after, before);
    EXPECT_GT(changedInside(after, before), 300);
}

TEST(PaintInSelectionTest, FillIsMultipliedByTheCoverage) {
    Fixture f;
    f.open();
    const auto empty = f.layerBytes(f.activeLayer());
    ASSERT_EQ(f.lasso(kSel), ES_OK);
    ASSERT_EQ(f.eng->fill(250.0f, 150.0f, 0xFFFF0000u, 0.15f, 0, false), ES_OK);
    f.drain();
    const auto after = f.layerBytes(f.activeLayer());
    expectUntouchedOutside(after, empty);
    EXPECT_EQ(at(after, 250, 150), (std::array<std::uint8_t, 4>{255, 0, 0, 255}));
    EXPECT_EQ(at(after, 299, 199), (std::array<std::uint8_t, 4>{255, 0, 0, 255}));
    // Bord à demi couvert : couverture 128, alpha et rouge prémultiplié 128.
    EXPECT_EQ(at(after, 200, 150), (std::array<std::uint8_t, 4>{128, 0, 0, 128}));
    EXPECT_EQ(at(after, 199, 150)[3], 0);
    // Une seule étape d'historique : annuler efface tout.
    EXPECT_EQ(f.eng->undo(), 1);
    EXPECT_EQ(f.layerBytes(f.activeLayer()), empty);
}

TEST(PaintInSelectionTest, SelectionClearedOrAbsentPaintsEverywhere) {
    Fixture f;
    f.open();
    ASSERT_EQ(f.lasso(kSel), ES_OK);
    ASSERT_EQ(f.eng->selectionClear(), ES_OK);
    f.stroke(ES_BRUSH_MARKER, 100.0f, 150.0f, 400.0f, 150.0f, 0xFF204080u, 7);
    const auto after = f.layerBytes(f.activeLayer());
    EXPECT_GT(at(after, 150, 150)[3], 100);
    EXPECT_GT(at(after, 350, 150)[3], 100);
}

TEST(PaintInSelectionTest, InvertedSelectionPaintsOnlyOutside) {
    Fixture f;
    f.open();
    ASSERT_EQ(f.lasso(square(200.0f, 100.0f, 300.0f, 200.0f)), ES_OK);
    ASSERT_EQ(f.eng->selectionInvert(), ES_OK);
    f.stroke(ES_BRUSH_MARKER, 100.0f, 150.0f, 400.0f, 150.0f, 0xFF204080u, 7);
    const auto after = f.layerBytes(f.activeLayer());
    EXPECT_GT(at(after, 150, 150)[3], 100);
    EXPECT_EQ(at(after, 250, 150)[3], 0);
    EXPECT_GT(at(after, 350, 150)[3], 100);
}

TEST(PaintInSelectionTest, UndoRestoresAndTheSelectionStaysActive) {
    Fixture f;
    f.open();
    const int id = f.importPattern();
    const auto before = f.layerBytes(id);
    ASSERT_EQ(f.lasso(kSel), ES_OK);
    f.stroke(ES_BRUSH_MARKER, 100.0f, 150.0f, 400.0f, 150.0f, 0xFF204080u, 7);
    const auto after = f.layerBytes(id);
    EXPECT_NE(after, before);
    EXPECT_EQ(f.eng->undo(), 1);
    EXPECT_EQ(f.layerBytes(id), before);
    EXPECT_EQ(f.eng->redo(), 1);
    EXPECT_EQ(f.layerBytes(id), after);
    float b[4]{};
    EXPECT_EQ(f.eng->selectionBounds(b), 1);
}

// --- Journal et rejeu ---------------------------------------------------------------------------------------

void scenario(Fixture& f) {
    const int id = f.importPattern();
    ASSERT_EQ(f.lasso(kSel), ES_OK);
    f.stroke(ES_BRUSH_MARKER, 100.0f, 150.0f, 400.0f, 150.0f, 0xFF204080u, 7);
    f.stroke(ES_BRUSH_WATERCOLOR, 120.0f, 120.0f, 380.0f, 180.0f, 0xFFC03020u, 8, 14.0f);
    f.stroke(ES_BRUSH_SMUDGE, 120.0f, 130.0f, 380.0f, 170.0f, 0xFF000000u, 9, 16.0f);
    ASSERT_EQ(f.lasso(square(320.0f, 250.0f, 450.0f, 380.0f), 1), ES_OK);   // ajouter un second contour
    ASSERT_EQ(f.eng->fill(380.0f, 300.0f, 0xFF00AA44u, 0.2f, 0, false), ES_OK);
    f.stroke(ES_BRUSH_ERASER, 300.0f, 320.0f, 460.0f, 320.0f, 0xFF000000u, 10, 10.0f);
    ASSERT_EQ(f.eng->selectionClear(), ES_OK);
    f.stroke(ES_BRUSH_MARKER, 40.0f, 450.0f, 460.0f, 450.0f, 0xFF884400u, 12);
    f.drain();
    (void)id;
}

TEST(PaintInSelectionReplayTest, ReopeningReplaysSelectionStrokesAndFillsToIdenticalPixels) {
    Fixture f;
    f.open();
    scenario(f);
    const auto direct = f.allLayers();
    f.crashAndReopen();
    EXPECT_TRUE(f.allLayers() == direct);
    // L'historique reste utilisable : annuler le dernier trait donne la même chose qu'en direct.
    EXPECT_EQ(f.eng->undo(), 1);
}

TEST(PaintInSelectionReplayTest, ReopeningAfterACheckpointReplaysTheTailExactly) {
    Fixture f;
    f.open();
    scenario(f);
    ASSERT_EQ(f.eng->checkpoint(), ES_OK);
    ASSERT_EQ(f.lasso(kSel), ES_OK);
    f.stroke(ES_BRUSH_MARKER, 100.0f, 110.0f, 400.0f, 190.0f, 0xFF112233u, 21);
    const auto direct = f.allLayers();
    f.crashAndReopen();
    EXPECT_TRUE(f.allLayers() == direct);
}

TEST(PaintInSelectionReplayTest, HistoryPreviewSnapshotsMatchTheFullReplay) {
    Fixture f;
    f.open();
    scenario(f);
    const int steps = f.eng->historyCount();
    ASSERT_GT(steps, 5);
    const int side = 160;
    std::vector<std::uint8_t> buf(static_cast<std::size_t>(side) * side * 4u);
    std::vector<std::uint8_t> ref(buf.size());
    int w = 0, h = 0;
    for (const int step : {2, steps / 2, steps - 1, steps}) {
        ASSERT_EQ(f.eng->historyPreview(step, side, buf.data(), &w, &h), ES_OK);
        ASSERT_EQ(f.eng->historyPreviewReference(step, side, ref.data(), &w, &h), ES_OK);
        EXPECT_EQ(buf, ref) << "étape " << step;
    }
    f.eng->historyPreviewEnd();
}

// --- Codec --------------------------------------------------------------------------------------------------

SelectionDesc sampleDesc() {
    SelectionDesc d;
    d.whole = false;
    d.invert = true;
    d.polys.push_back(SelectionPolygon{kSelectionModeAdd, square(10.0f, 20.0f, 90.0f, 80.0f)});
    d.polys.push_back(SelectionPolygon{kSelectionModeSubtract, {30.0f, 30.0f, 50.0f, 30.0f, 40.0f, 60.0f}});
    return d;
}

TEST(PaintInSelectionCodecTest, StrokeBeginWithoutSelectionStaysVersion5ByteForByte) {
    StrokeBeginPayload in{};
    in.layerId = 3;
    in.preset = ES_BRUSH_MARKER;
    in.opacity = 0.9f;
    in.seed = 77;
    const auto bytes = encodeStrokeBegin(in);
    ASSERT_FALSE(bytes.empty());
    EXPECT_EQ(bytes[0], 5);
    EXPECT_EQ(bytes.size(), 98u);
    StrokeBeginPayload out{};
    ASSERT_TRUE(decodeStrokeBegin(bytes, out));
    EXPECT_TRUE(out.selection.whole);
}

TEST(PaintInSelectionCodecTest, StrokeBeginWithSelectionRoundTripsAsVersion6) {
    StrokeBeginPayload in{};
    in.layerId = 3;
    in.preset = ES_BRUSH_WATERCOLOR;
    in.opacity = 0.5f;
    in.seed = 5;
    in.selection = sampleDesc();
    const auto bytes = encodeStrokeBegin(in);
    EXPECT_EQ(bytes[0], 6);
    StrokeBeginPayload out{};
    ASSERT_TRUE(decodeStrokeBegin(bytes, out));
    EXPECT_TRUE(out.selection == in.selection);
    EXPECT_EQ(out.layerId, in.layerId);
    EXPECT_EQ(out.seed, in.seed);
    // Tronquée : refusée.
    auto cut = bytes;
    cut.pop_back();
    EXPECT_FALSE(decodeStrokeBegin(cut, out));
    // Octets en trop : refusés.
    auto extra = bytes;
    extra.push_back(0);
    EXPECT_FALSE(decodeStrokeBegin(extra, out));
}

TEST(PaintInSelectionCodecTest, FillWithSelectionRoundTripsAsVersion3AndWithoutStaysVersion2) {
    FillPayload fp{};
    fp.layerId = 2;
    fp.cx = 10.5f;
    fp.cy = 20.25f;
    fp.argb = 0xFF112233u;
    fp.tolerance = 0.3f;
    fp.gapPx = 2;
    const auto plain = encodeFill(fp);
    EXPECT_EQ(plain[0], 2);
    EXPECT_EQ(plain.size(), 26u);

    fp.selection = sampleDesc();
    const auto bytes = encodeFill(fp);
    EXPECT_EQ(bytes[0], 3);
    FillPayload out{};
    ASSERT_TRUE(decodeFill(bytes, out));
    EXPECT_TRUE(out.selection == fp.selection);
    EXPECT_EQ(out.gapPx, 2);
    auto cut = bytes;
    cut.pop_back();
    EXPECT_FALSE(decodeFill(cut, out));
}

} // namespace
} // namespace esquisse
