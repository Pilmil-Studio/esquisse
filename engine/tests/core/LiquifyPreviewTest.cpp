// Aperçu en direct de la liquéfaction (#45) et pression du stylet. Données fabriquées uniquement.
#include <gtest/gtest.h>

#include <cstdint>
#include <cstring>
#include <vector>

#include "../doc/test_temp_dir.hpp"
#include "FakeBackend.hpp"
#include "FxDoc.hpp"
#include "core/Engine.hpp"
#include "core/RecordCodec.hpp"
#include "esquisse_engine.h"
#include "tiles/TileConstants.hpp"

namespace esquisse::test {
namespace {

constexpr int kSize = 768;

struct Doc {
    TempDir dir;
    FakeBackend backend{0};
    es_engine* e = nullptr;
    int layer = 0;

    Doc() {
        es_config cfg{};
        cfg.budget_bytes = 32u * 1024u * 1024u;
        cfg.canvas_w = kSize;
        cfg.canvas_h = kSize;
        cfg.dp_per_px = 1.5f;
        e = es_engine_create(&cfg, &backend);
        EXPECT_EQ(es_gl_init(e), ES_OK);
        EXPECT_EQ(es_doc_open(e, dir.path().c_str()), ES_OK);
        // Damier : un déplacement d'un pixel se voit partout.
        std::vector<std::uint8_t> img(static_cast<std::size_t>(kSize) * kSize * 4u, 0u);
        for (int y = 60; y < 700; ++y) {
            for (int x = 60; x < 700; ++x) {
                std::uint8_t* p = img.data() + (static_cast<std::size_t>(y) * kSize + x) * 4u;
                p[0] = ((x / 13 + y / 11) & 1) != 0 ? 220 : 20;
                p[2] = static_cast<std::uint8_t>(x % 251);
                p[3] = 255;
            }
        }
        layer = es_import_image(e, img.data(), kSize, kSize, ES_IMPORT_NORMAL);
        EXPECT_GT(layer, 0);
        EXPECT_EQ(es_layer_set_active(e, layer), ES_OK);
    }
    ~Doc() { es_engine_destroy(e); }

    // Ce que l'écran montre du calque actif.
    std::vector<std::uint8_t> shown() const {
        std::vector<std::uint8_t> out;
        for (int ty = 0; ty * static_cast<int>(kTileWidth) < kSize; ++ty) {
            for (int tx = 0; tx * static_cast<int>(kTileWidth) < kSize; ++tx) {
                const auto t = backend.readActiveTile(tx, ty);
                out.insert(out.end(), t.begin(), t.end());
            }
        }
        return out;
    }
    std::vector<std::uint8_t> stored() const {
        std::vector<std::uint8_t> out(static_cast<std::size_t>(kSize) * kSize * 4u);
        EXPECT_EQ(es_export_band(e, 1.0f, 0, kSize, out.data()), ES_OK);
        return out;
    }
};

// Geste qui traverse plusieurs tuiles et revient sur ses pas.
const std::vector<float> kPath = {200, 200, 230, 205, 262, 214, 300, 230, 352, 260, 400, 300,
                                  430, 360, 420, 420, 380, 450, 320, 430, 280, 380, 270, 320};
const std::vector<float> kPressure = {0.2f, 0.4f, 0.6f, 0.8f, 1.0f, 0.9f, 0.7f, 0.5f, 0.3f, 0.6f, 0.9f, 1.0f};

int count() { return static_cast<int>(kPath.size() / 2); }

TEST(LiquifyPreviewTest, IncrementalPreviewShowsExactlyWhatTheStrokeCommits) {
    for (int mode = 0; mode <= 4; ++mode) {
        for (const float* pressure : {static_cast<const float*>(nullptr), kPressure.data()}) {
            SCOPED_TRACE(testing::Message() << "mode " << mode << " pression " << (pressure != nullptr));
            Doc live, direct;
            for (Doc* d : {&live, &direct}) {
                ASSERT_EQ(es_liquify_begin_session(d->e), ES_OK);
                if (mode == 4) {   // de quoi reconstruire
                    ASSERT_EQ(es_liquify_stroke(d->e, 0, 90.0f, 1.0f, kPath.data(), count()), ES_OK);
                }
            }
            const auto storedBefore = live.stored();
            const std::int64_t topBefore = es_history_top_id(live.e);
            for (int n = 1; n <= count(); n += (n < 5 ? 1 : 3)) {
                ASSERT_EQ(es_liquify_preview(live.e, mode, 70.0f, 0.8f, kPath.data(), pressure, n), ES_OK);
            }
            ASSERT_EQ(es_liquify_preview(live.e, mode, 70.0f, 0.8f, kPath.data(), pressure, count()), ES_OK);
            EXPECT_EQ(live.stored(), storedBefore) << "l'aperçu n'écrit rien";
            EXPECT_EQ(es_history_top_id(live.e), topBefore) << "l'aperçu n'ajoute pas d'étape";

            ASSERT_EQ(es_liquify_stroke_pressure(direct.e, mode, 70.0f, 0.8f, kPath.data(), pressure, count()), ES_OK);
            EXPECT_TRUE(live.shown() == direct.shown()) << "aperçu différent du trait validé";

            ASSERT_EQ(es_liquify_stroke_pressure(live.e, mode, 70.0f, 0.8f, kPath.data(), pressure, count()), ES_OK);
            EXPECT_TRUE(live.shown() == direct.shown());
            EXPECT_TRUE(live.stored() == direct.stored());
            ASSERT_EQ(es_undo(live.e), 1);
            EXPECT_TRUE(live.stored() == storedBefore) << "une seule étape par geste";
        }
    }
}

TEST(LiquifyPreviewTest, CancelAndUndoRestoreTheScreen) {
    Doc d;
    const auto before = d.shown();
    ASSERT_EQ(es_liquify_preview(d.e, 0, 70.0f, 1.0f, kPath.data(), nullptr, count()), ES_OK);
    EXPECT_TRUE(d.shown() != before);
    ASSERT_EQ(es_liquify_preview_cancel(d.e), ES_OK);
    EXPECT_TRUE(d.shown() == before);

    ASSERT_EQ(es_liquify_preview(d.e, 1, 70.0f, 1.0f, kPath.data(), nullptr, count()), ES_OK);
    ASSERT_EQ(es_liquify_end_session(d.e), ES_OK);
    EXPECT_TRUE(d.shown() == before) << "fermer l'outil retire l'aperçu";
}

TEST(LiquifyPreviewTest, PressureWeakensTheDeformationAndIsReplayed) {
    Doc full, light;
    const std::vector<float> ones(kPath.size() / 2, 1.0f);
    const std::vector<float> none(kPath.size() / 2, 0.0f);
    const auto before = light.stored();
    ASSERT_EQ(es_liquify_stroke_pressure(light.e, 0, 70.0f, 1.0f, kPath.data(), none.data(), count()), ES_OK);
    EXPECT_TRUE(light.stored() == before);
    ASSERT_EQ(es_liquify_stroke_pressure(full.e, 0, 70.0f, 1.0f, kPath.data(), kPressure.data(), count()), ES_OK);
    const auto after = full.stored();
    EXPECT_TRUE(after != before);
    ASSERT_EQ(es_doc_close(full.e), ES_OK);
    ASSERT_EQ(es_doc_open(full.e, full.dir.path().c_str()), ES_OK);
    EXPECT_TRUE(full.stored() == after) << "le rejeu applique la même pression";
}

// Image affichée pendant le geste, puis après le lever : elles doivent coïncider.
void expectScreenFollows(FxDoc& doc) {
    auto screen = [&] {
        es_render_full(doc.e(), kFxIdentity);
        return doc.backend().screen();
    };
    const float path[] = {120.0f, 150.0f, 170.0f, 160.0f, 230.0f, 190.0f, 300.0f, 200.0f};
    const FxImage before = screen();
    ASSERT_EQ(es_liquify_preview(doc.e(), 0, 90.0f, 1.0f, path, nullptr, 4), ES_OK);
    const FxImage live = screen();
    EXPECT_TRUE(live != before) << "rien ne bouge pendant le geste";
    ASSERT_EQ(es_liquify_preview_cancel(doc.e()), ES_OK);
    EXPECT_TRUE(screen() == before);
    ASSERT_EQ(es_liquify_preview(doc.e(), 0, 90.0f, 1.0f, path, nullptr, 4), ES_OK);
    ASSERT_EQ(es_liquify_stroke(doc.e(), 0, 90.0f, 1.0f, path, 4), ES_OK);
    EXPECT_LE(fxMaxDiff(screen(), live), 1) << "l'écran change au lever";
}

// Disque opaque : sa silhouette bouge quand on le pousse.
FxImage disc(int w, int h) {
    FxImage img(static_cast<std::size_t>(w) * h * 4u, 0);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            if ((x - 170) * (x - 170) + (y - 170) * (y - 170) > 80 * 80) continue;
            std::uint8_t* p = &img[(static_cast<std::size_t>(y) * w + x) * 4u];
            p[0] = 200;
            p[1] = static_cast<std::uint8_t>(x % 200);
            p[3] = 255;
        }
    }
    return img;
}

TEST(LiquifyPreviewScreenTest, ShowsThroughAnAdjustmentLayerAbove) {
    FxDoc doc(512, 384);
    const int base = doc.layer(disc(512, 384), 512, 384);
    es_adjust_v2 adj = fxIdentityAdjust();
    adj.lightness = -40.0f;
    ASSERT_GT(es_adjust_layer_add(doc.e(), 0, -1, &adj), 0);
    ASSERT_EQ(es_layer_set_active(doc.e(), base), ES_OK);
    expectScreenFollows(doc);
}

TEST(LiquifyPreviewScreenTest, AClippedLayerAboveFollowsTheNewSilhouette) {
    FxDoc doc(512, 384);
    const int base = doc.layer(disc(512, 384), 512, 384);
    const int above = doc.layer(fxPattern(512, 384), 512, 384);
    ASSERT_EQ(es_layer_set_props(doc.e(), above, 1.0f, ES_BLEND_NORMAL, 1, 0, 1), ES_OK);
    ASSERT_EQ(es_layer_set_active(doc.e(), base), ES_OK);
    expectScreenFollows(doc);
}

TEST(LiquifyPreviewMemoryTest, WideStrokesStayUnderTheLimitAndStillMatchTheCommit) {
    constexpr int kBig = 2048;
    constexpr std::size_t kLimit = 16u * 1024u * 1024u;
    std::vector<std::uint8_t> img(static_cast<std::size_t>(kBig) * kBig * 4u);
    for (std::size_t i = 0; i < img.size(); i += 4) {
        const std::size_t px = i / 4;
        img[i] = ((px % kBig / 13 + px / kBig / 11) & 1) != 0 ? 220 : 20;
        img[i + 3] = 255;
    }
    es_config cfg{};
    cfg.budget_bytes = 64u * 1024u * 1024u;
    cfg.canvas_w = kBig;
    cfg.canvas_h = kBig;
    cfg.dp_per_px = 1.5f;
    // Coins puis croisement de tuiles, un point à la fois ; puis le même trait d'un seul bloc.
    const std::vector<float> path = {520, 520, 1530, 520, 1530, 1530, 520, 1530, 1024, 1024, 768, 1280};
    const int n = static_cast<int>(path.size() / 2);
    for (const bool allAtOnce : {false, true}) {
        SCOPED_TRACE(allAtOnce);
        TempDir liveDir, directDir;
        FakeBackend liveBackend(0), directBackend(0);
        Engine live(cfg, &liveBackend), direct(cfg, &directBackend);
        for (auto [engine, dir] : {std::pair{&live, &liveDir}, std::pair{&direct, &directDir}}) {
            ASSERT_EQ(engine->glInit(), ES_OK);
            ASSERT_EQ(engine->openDocument(dir->path().c_str()), ES_OK);
            const int id = engine->importImage(img.data(), kBig, kBig, ES_IMPORT_NORMAL);
            ASSERT_GT(id, 0);
            ASSERT_EQ(engine->setActiveLayer(id), ES_OK);
        }
        for (int i = allAtOnce ? n : 1; i <= n; ++i) {
            ASSERT_EQ(live.liquifyPreview(1, 512.0f, 1.0f, path.data(), nullptr, i), ES_OK);
        }
        EXPECT_GT(live.liquifyPreviewPeakBytes(), 0u);
        EXPECT_LE(live.liquifyPreviewPeakBytes(), kLimit);
        ASSERT_EQ(direct.liquifyStroke(1, 512.0f, 1.0f, path.data(), n), ES_OK);
        for (int ty = 0; ty < kBig / 256; ++ty) {
            for (int tx = 0; tx < kBig / 256; ++tx) {
                ASSERT_TRUE(liveBackend.readActiveTile(tx, ty) == directBackend.readActiveTile(tx, ty))
                    << "tuile " << tx << "," << ty;
            }
        }
    }
}

TEST(LiquifyRecordTest, PressureIsOnlyWrittenWhenItDiffersFromFull) {
    LiquifyRecord r;
    r.layerId = 3;
    r.xy = {1, 2, 3, 4};
    const auto plain = encodeLiquify(r);
    r.pressure = {0.5f, 1.0f};
    const auto pressed = encodeLiquify(r);
    EXPECT_GT(pressed.size(), plain.size());
    LiquifyRecord back;
    ASSERT_TRUE(decodeLiquify(pressed, back));
    EXPECT_EQ(back.pressure, r.pressure);
    ASSERT_TRUE(decodeLiquify(plain, back));
    EXPECT_TRUE(back.pressure.empty());
}

}  // namespace
}  // namespace esquisse::test
