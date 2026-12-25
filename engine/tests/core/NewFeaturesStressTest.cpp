// Endurance des fonctions du Jalon 4/5 : 100 000 opérations aléatoires à graine fixe (traits dynamiques, réglages,
// calques de réglage, clonage, opérations de toile, texte, sélection, annuler / rétablir) appliquées à deux documents.
//
//  - le document « modèle » ne se ferme jamais et ne recharge rien : c'est le comportement de référence en session ;
//  - le document « testé » subit en plus des checkpoints, des fermetures propres et des arrêts brutaux (rejeu du
//    journal) à intervalles aléatoires.
//
// Le composite exporté des deux documents (taille comprise) doit rester identique, au pixel près, tout au long de la
// série. Le suffixe Stress100k exclut ce test de la CI et de ctest -E Stress100k (comme TileStoreTest.Stress100k...).
// Données fabriquées uniquement.
#include <gtest/gtest.h>

#include <sys/resource.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <string>
#include <vector>

#include "FxDoc.hpp"
#include "esquisse_engine.h"

namespace esquisse::test {
namespace {

// Par défaut 10 séries en CI (5 000 opérations) ; définir ESQ_STRESS_SERIES=200 pour la validation longue
// (100 000 opérations).
constexpr int kDefaultSeries = 10;
constexpr int kOpsPerSeries = 500;
constexpr int kCompareEvery = 100;
constexpr int kStartW = 300;
constexpr int kStartH = 200;
constexpr std::uint32_t kBudget = 32u * 1024u * 1024u;
constexpr std::uint64_t kSeed = 0xE5C155E4F00DULL;

struct Rng {
    std::uint64_t s;
    std::uint64_t next() {
        s += 0x9E3779B97F4A7C15ULL;
        std::uint64_t z = s;
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
        return z ^ (z >> 31);
    }
    int range(int lo, int hi) { return lo + static_cast<int>(next() % static_cast<std::uint64_t>(hi - lo + 1)); }
    float unit() { return static_cast<float>(next() >> 40) / 16777216.0f; }
    float rangef(float lo, float hi) { return lo + (hi - lo) * unit(); }
    bool chance(int percent) { return range(0, 99) < percent; }
};

// Identifiants de calques propres à chaque document : après une réouverture, le moteur recalcule le prochain identifiant
// libre, qui peut différer de celui du modèle (les numéros de calques annulés sont réutilisés). Les opérations visent
// donc des rangs dans ces listes, pas des numéros.
struct Handles {
    std::vector<int> pixel;
    std::vector<int> adjust;
    std::vector<int> text;
};
using Op = std::function<int(FxDoc&, const Handles&)>;

int handle(const std::vector<int>& v, int rank) {
    return rank >= 0 && static_cast<std::size_t>(rank) < v.size() ? v[static_cast<std::size_t>(rank)] : 4242;
}

// Pointes bitmap enregistrées avant toute ouverture : le journal les référence par numéro.
void registerTips(es_engine* e) {
    std::vector<std::uint8_t> cross(33u * 33u, 0);
    std::vector<std::uint8_t> disc(32u * 32u, 0);
    for (int i = 0; i < 33; ++i) {
        for (int t = -2; t <= 2; ++t) {
            cross[static_cast<std::size_t>(i) * 33u + static_cast<std::size_t>(16 + t)] = 255;
            cross[static_cast<std::size_t>(16 + t) * 33u + static_cast<std::size_t>(i)] = 255;
        }
    }
    for (int y = 0; y < 32; ++y) {
        for (int x = 0; x < 32; ++x) {
            const float dx = static_cast<float>(x) - 15.5f;
            const float dy = static_cast<float>(y) - 15.5f;
            disc[static_cast<std::size_t>(y) * 32u + static_cast<std::size_t>(x)] =
                static_cast<std::uint8_t>(std::clamp(255.0f - 16.0f * (std::sqrt(dx * dx + dy * dy) - 8.0f), 0.0f, 255.0f));
        }
    }
    EXPECT_EQ(es_brush_tip_register(e, 1, cross.data(), 33, 33), ES_OK);
    EXPECT_EQ(es_brush_tip_register(e, 2, disc.data(), 32, 32), ES_OK);
}

void prepare(FxDoc& d) {
    d.beforeOpen = registerTips;
    registerTips(d.e());
    fxInstallTestFont(d, "font.ttf");
}

FxImage translucentPattern(int w, int h) {
    FxImage img(static_cast<std::size_t>(w) * h * 4u, 0);
    for (int y = h / 5; y < h * 4 / 5; ++y) {
        for (int x = w / 6; x < w * 5 / 6; ++x) {
            std::uint8_t* p = &img[(static_cast<std::size_t>(y) * w + x) * 4u];
            p[0] = static_cast<std::uint8_t>(40 + (x * 3) % 180);
            p[1] = static_cast<std::uint8_t>(200 - (y * 2) % 150);
            p[2] = static_cast<std::uint8_t>(90 + ((x ^ y) * 5) % 120);
            p[3] = static_cast<std::uint8_t>(110 + (x + y) % 120);
        }
    }
    return img;
}

// Trait en ligne droite avec pression variable ; n échantillons au plus.
int strokeLine(FxDoc& d, int brush, std::uint32_t color, float x0, float y0, float x1, float y1, float radius,
               std::uint64_t seed, double t0, float opacity, const es_brush_overrides* ov, float wet,
               const es_brush_dynamics* dyn) {
    es_raw_sample first{x0, y0, t0, 0.5f, -1.f, 0.f, 0.f};
    int rc = es_stroke_begin_dynamics(d.e(), brush, radius, color, opacity, seed, kFxIdentity, &first, ov, wet, dyn);
    if (rc != ES_OK) {
        return rc;
    }
    const float len = std::hypot(x1 - x0, y1 - y0);
    const int n = std::clamp(static_cast<int>(len / 5.0f), 3, 60);
    std::vector<es_raw_sample> pts;
    for (int i = 1; i <= n; ++i) {
        const float u = static_cast<float>(i) / static_cast<float>(n);
        pts.push_back(es_raw_sample{x0 + (x1 - x0) * u, y0 + (y1 - y0) * u, t0 + i * 10.0,
                                    0.35f + 0.6f * std::sin(u * 3.1f), -1.f, 0.f, 0.f});
    }
    rc = es_stroke_add(d.e(), pts.data(), n);
    if (rc != ES_OK) {
        return rc;
    }
    es_render_front(d.e(), kFxIdentity, nullptr, 0);
    return es_stroke_end(d.e());
}

es_adjust_v2 randomAdjust(Rng& r) {
    es_adjust_v2 a = fxIdentityAdjust();
    if (r.chance(60)) { a.hue_deg = r.rangef(-120, 120); }
    if (r.chance(50)) { a.saturation = r.rangef(-60, 60); }
    if (r.chance(50)) { a.lightness = r.rangef(-40, 40); }
    if (r.chance(40)) { a.contrast = r.rangef(-50, 50); }
    if (r.chance(25)) { a.blur_px = r.rangef(0.5f, 4.0f); }
    if (r.chance(35)) {
        const float g = r.rangef(0.5f, 1.8f);
        for (int i = 0; i < 256; ++i) {
            a.curves_luma[i] = static_cast<std::uint8_t>(std::lround(255.0 * std::pow(i / 255.0, g)));
            a.curves_g[i] = static_cast<std::uint8_t>(std::min(255, i + r.range(0, 1) * 12));
        }
    }
    if (r.chance(30)) {
        for (int c = 0; c < 3; ++c) {
            a.bal_shadows[c] = r.rangef(-0.4f, 0.4f);
            a.bal_midtones[c] = r.rangef(-0.4f, 0.4f);
            a.bal_highlights[c] = r.rangef(-0.4f, 0.4f);
        }
    }
    if (r.chance(10)) {
        a.gradient_map_enabled = 1;
        a.grad_color0 = 0xFF000000u | static_cast<std::uint32_t>(r.next() & 0xFFFFFFu);
        a.grad_color1 = 0xFF000000u | static_cast<std::uint32_t>(r.next() & 0xFFFFFFu);
    }
    if (r.chance(8)) { a.motion_blur_px = r.rangef(2, 10); a.motion_angle_deg = r.rangef(0, 180); }
    if (r.chance(6)) { a.radial_blur_px = r.rangef(2, 8); a.radial_cx = r.rangef(0, 300); a.radial_cy = r.rangef(0, 200); }
    if (r.chance(10)) { a.sharpen_amount = r.rangef(0.2f, 1.0f); }
    if (r.chance(8)) { a.grain_amount = r.rangef(0.05f, 0.5f); }
    if (r.chance(5)) { a.halftone_px = r.rangef(3, 8); }
    return a;
}

const char* kTexts[] = {"Esquisse", "Dessin hors ligne", "été\nà l'abri", "Aa Bb 123", "Pilmil"};

struct Series {
    FxDoc tested;
    FxDoc model;
    Handles model_h;
    Handles tested_h;
    int curW = kStartW;
    int curH = kStartH;
    double clockMs = 0.0;
    bool wetUsed = false;

    Series() : tested(kStartW, kStartH, kBudget), model(kStartW, kStartH, kBudget) {}
};

// Exécute l'opération sur les deux documents. Une réponse positive (identifiant de calque) vaut « réussi » : seuls les
// codes d'erreur et les réponses d'annulation doivent coïncider, les numéros de calques peuvent différer.
template <class Fn>
void both(Series& s, const char* what, int opIndex, Fn&& fn, int* outModelRc = nullptr, int* outTestedRc = nullptr) {
    int a = fn(s.model, s.model_h);
    int b = fn(s.tested, s.tested_h);
    if (outModelRc != nullptr) {
        *outModelRc = a;
    }
    if (outTestedRc != nullptr) {
        *outTestedRc = b;
    }
    if (a > 1 && b > 1) {
        a = b = 2;
    }
    ASSERT_EQ(b, a) << "série op #" << opIndex << " " << what << " : le document testé répond autrement que le modèle";
}

::testing::AssertionResult sameDocuments(FxDoc& model, FxDoc& tested) {
    int mw, mh, tw, th;
    model.size(mw, mh);
    tested.size(tw, th);
    if (mw != tw || mh != th) {
        return ::testing::AssertionFailure() << "taille " << tw << "x" << th << " au lieu de " << mw << "x" << mh;
    }
    const FxImage a = model.compose();
    const FxImage b = tested.compose();
    if (a != b) {
        for (std::size_t i = 0; i < a.size(); ++i) {
            if (a[i] != b[i]) {
                const std::size_t p = i / 4u;
                return ::testing::AssertionFailure()
                       << "composite différent, premier écart au pixel (" << p % static_cast<std::size_t>(mw) << ", "
                       << p / static_cast<std::size_t>(mw) << ") canal " << i % 4u << " : " << int(b[i]) << " au lieu de "
                       << int(a[i]);
            }
        }
    }
    return ::testing::AssertionSuccess();
}

// Génère une opération aléatoire. Les identifiants viennent des listes de la série ; une opération qui vise un calque
// disparu (annulation) est refusée à l'identique par les deux documents.
bool makeOp(Rng& r, Series& s, Op& op, const char*& name) {
    const int w = s.curW;
    const int h = s.curH;
    const int roll = r.range(0, 999);
    auto pickLayer = [&](const std::vector<int>& v) { return v.empty() ? -1 : r.range(0, static_cast<int>(v.size()) - 1); };

    if (roll < 300) {   // trait dynamique
        static const int brushes[] = {ES_BRUSH_MARKER, ES_BRUSH_PEN, ES_BRUSH_BRUSH_PEN, ES_BRUSH_GOUACHE,
                                      ES_BRUSH_AIRBRUSH, ES_BRUSH_CHARCOAL, ES_BRUSH_G_PEN, ES_BRUSH_CLONE};
        const int brush = brushes[r.range(0, 7)];
        const int layer = pickLayer(s.model_h.pixel);
        const std::uint32_t color = 0xFF000000u | static_cast<std::uint32_t>(r.next() & 0xFFFFFFu);
        const float x0 = r.rangef(-10, static_cast<float>(w + 10));
        const float y0 = r.rangef(-10, static_cast<float>(h + 10));
        const float x1 = x0 + r.rangef(-120, 120);
        const float y1 = y0 + r.rangef(-80, 80);
        const float radius = r.rangef(3, 22);
        const std::uint64_t seed = r.next();
        s.clockMs += r.chance(30) ? r.rangef(100, 2500) : r.rangef(2500, 9000);
        const double t0 = s.clockMs;
        const float opacity = r.rangef(0.3f, 1.0f);
        const bool withDyn = r.chance(60);
        es_brush_dynamics dyn{};
        dyn.struct_size = sizeof(dyn);
        dyn.spacing_ratio = r.chance(30) ? r.rangef(0.1f, 1.0f) : -1.0f;
        dyn.angle_jitter = r.chance(30) ? r.rangef(0, 3) : -1.0f;
        dyn.dwell_boost = -1.0f;
        dyn.grain_anchor = r.range(-1, 1);
        dyn.hue_jitter = r.rangef(0, 0.5f);
        dyn.sat_jitter = r.rangef(0, 0.4f);
        dyn.light_jitter = r.rangef(0, 0.4f);
        dyn.opacity_jitter = r.chance(30) ? r.rangef(0, 0.5f) : 0.0f;
        dyn.contour_noise = r.chance(30) ? r.rangef(0, 0.6f) : 0.0f;
        dyn.dual_tip_shape = r.chance(40) ? r.range(0, 3) : -1;
        dyn.dual_tip_scale = r.rangef(0.3f, 2.0f);
        dyn.dual_tip_strength = r.rangef(0, 1);
        dyn.pressure_gamma = r.rangef(0.4f, 2.5f);
        dyn.bitmap_tip_id = r.chance(30) ? r.range(1, 2) : -1;
        const float wet = r.chance(15) ? 1.0f : 0.0f;
        es_brush_overrides ov{};
        ov.grain_strength = ov.hardness = ov.speed_sensitivity = ov.scatter = ov.tilt_response = ov.fixed_aspect = -1.0f;
        ov.start_style = ov.end_style = ov.tip_shape = -1;
        ov.wetness = wet > 0.0f ? r.rangef(0.2f, 0.8f) : -1.0f;
        s.wetUsed = s.wetUsed || wet > 0.0f;
        static std::string description;
        description = "trait brosse=" + std::to_string(brush) + " calque=" + std::to_string(layer) +
                      " dyn=" + std::to_string(withDyn) + " humide=" + std::to_string(static_cast<int>(wet)) +
                      " pointe=" + std::to_string(withDyn ? dyn.bitmap_tip_id : -9) +
                      " double=" + std::to_string(withDyn ? dyn.dual_tip_shape : -9);
        name = description.c_str();
        op = [=](FxDoc& d, const Handles& h) {
            es_layer_set_active(d.e(), handle(h.pixel, layer));
            return strokeLine(d, brush, color, x0, y0, x1, y1, radius, seed, t0, opacity, &ov, wet,
                              withDyn ? &dyn : nullptr);
        };
        return true;
    }
    if (roll < 380) {   // réglage destructif
        const es_adjust_v2 a = randomAdjust(r);
        const int layer = pickLayer(s.model_h.pixel);
        name = "réglage destructif";
        op = [=](FxDoc& d, const Handles& h) {
            es_layer_set_active(d.e(), handle(h.pixel, layer));
            return es_adjust_v2_commit(d.e(), &a);
        };
        return true;
    }
    if (roll < 405) {   // calque de réglage
        const es_adjust_v2 a = randomAdjust(r);
        const int idx = r.range(-1, 1);
        name = "calque de réglage";
        op = [=](FxDoc& d, const Handles&) { return es_adjust_layer_add(d.e(), 0, idx, &a); };
        return true;
    }
    if (roll < 445) {
        const es_adjust_v2 a = randomAdjust(r);
        const int id = pickLayer(s.model_h.adjust);
        name = "réglage d'un calque";
        op = [=](FxDoc& d, const Handles& h) { return es_adjust_layer_set(d.e(), handle(h.adjust, id), &a); };
        return true;
    }
    if (roll < 475) {   // texte
        es_text_layer_info t{};
        t.struct_size = sizeof(t);
        t.x = r.rangef(0, static_cast<float>(w));
        t.y = r.rangef(10, static_cast<float>(h));
        t.font_px = r.rangef(12, 48);
        t.angle_deg = r.chance(30) ? r.rangef(-30, 30) : 0.0f;
        t.argb = 0xFF000000u | static_cast<std::uint32_t>(r.next() & 0xFFFFFFu);
        t.align = r.range(0, 2);
        std::snprintf(t.font_id, sizeof(t.font_id), "font.ttf");
        std::snprintf(t.utf8_text, sizeof(t.utf8_text), "%s %d", kTexts[r.range(0, 4)], r.range(0, 99));
        const bool update = !s.model_h.text.empty() && r.chance(50);
        const int id = pickLayer(s.model_h.text);
        name = update ? "texte (mise à jour)" : "texte (ajout)";
        op = [=](FxDoc& d, const Handles& h) {
            return update ? es_text_layer_update(d.e(), handle(h.text, id), &t) : es_text_layer_add(d.e(), 0, -1, &t);
        };
        return true;
    }
    if (roll < 500) {   // clonage
        const bool clear = r.chance(25);
        const float x = r.rangef(0, static_cast<float>(w));
        const float y = r.rangef(0, static_cast<float>(h));
        const int layer = pickLayer(s.model_h.pixel);
        const int aligned = r.range(0, 1);
        name = clear ? "clone (effacer)" : "clone (source)";
        op = [=](FxDoc& d, const Handles& h) {
            return clear ? es_clone_clear_source(d.e()) : es_clone_set_source(d.e(), x, y, handle(h.pixel, layer), aligned);
        };
        return true;
    }
    if (roll < 515) {
        const int on = r.range(0, 1);
        name = "aperçu raccordable";
        op = [=](FxDoc& d, const Handles&) { return es_set_tileable_preview(d.e(), on); };
        return true;
    }
    if (roll < 575) {   // sélection
        const int what = r.range(0, 9);
        const float x = r.rangef(0, static_cast<float>(w - 20));
        const float y = r.rangef(0, static_cast<float>(h - 20));
        const float sw = r.rangef(20, 160);
        const float sh = r.rangef(20, 120);
        const int mode = r.chance(70) ? 0 : r.range(1, 2);
        const float amount = r.rangef(-20, 20);
        name = "sélection";
        op = [=](FxDoc& d, const Handles&) {
            const float poly[] = {x, y, x + sw, y + 4, x + sw - 6, y + sh, x + 3, y + sh - 5};
            switch (what) {
            case 0: case 1: case 2: case 3: return es_selection_lasso(d.e(), poly, 4, mode);
            case 4: return es_selection_clear(d.e());
            case 5: return es_selection_all(d.e());
            case 6: return es_selection_invert(d.e());
            case 7: case 8: return es_selection_expand(d.e(), amount);
            default: return es_selection_feather(d.e(), std::fabs(amount) / 2.0f);
            }
        };
        return true;
    }
    if (roll < 615) {   // toile
        const int what = r.range(0, 5);
        const int cx = r.range(0, std::max(0, w / 4));
        const int cy = r.range(0, std::max(0, h / 4));
        const int cw = r.range(std::min(w, 64), std::max(std::min(w, 64), w - cx));
        const int ch = r.range(std::min(h, 64), std::max(std::min(h, 64), h - cy));
        const int nw = r.range(64, 300);
        const int nh = r.range(64, 240);
        const int anchor = r.range(0, 8);
        const int resample = r.range(0, 1);
        const int tr = r.range(0, 3);
        name = "toile";
        op = [=](FxDoc& d, const Handles&) {
            if (what <= 1) { return es_canvas_crop(d.e(), cx, cy, cw, ch); }
            if (what <= 3) { return es_canvas_resize(d.e(), nw, nh, anchor, resample); }
            return es_canvas_transform(d.e(), tr);
        };
        return true;
    }
    if (roll < 625) {   // petit trait de remplissage de l'historique
        name = "pot";
        const float x = r.rangef(0, static_cast<float>(w));
        const float y = r.rangef(0, static_cast<float>(h));
        const std::uint32_t color = 0xFF000000u | static_cast<std::uint32_t>(r.next() & 0xFFFFFFu);
        const int layer = pickLayer(s.model_h.pixel);
        op = [=](FxDoc& d, const Handles& h) {
            es_layer_set_active(d.e(), handle(h.pixel, layer));
            return es_fill(d.e(), x, y, color, 0.3f, 0, 0);
        };
        return true;
    }
    if (roll < 880) {
        name = "annuler";   // traité à part dans la boucle : l'historique du document testé peut être plus court
        op = [](FxDoc& d, const Handles&) { return es_undo(d.e()); };
        return true;
    }
    name = "rétablir";
    op = [](FxDoc& d, const Handles&) { return es_redo(d.e()); };
    return true;
}

// Petit trait (sans effet sur le reste) qui vide la pile « rétablir » : une réouverture passant par un instantané ne
// la conserve pas, le document modèle doit donc l'abandonner aussi avant ces événements.
void dropRedo(Series& s, int opIndex) {
    if ((es_history_state(s.model.e()) & ES_HISTORY_CAN_REDO) == 0) {
        return;
    }
    auto tiny = [&](FxDoc& d, const Handles& h) {
        es_layer_set_active(d.e(), h.pixel.front());
        return strokeLine(d, ES_BRUSH_MARKER, 0xFF808080u, 5, 5, 9, 9, 2.0f, 77u, s.clockMs + 20000.0, 1.0f, nullptr, 0.0f,
                          nullptr);
    };
    s.clockMs += 20000.0;
    both(s, "trait de purge", opIndex, tiny);
}

TEST(Stress100kNewFeaturesTest, RandomOpsKeepReopenedDocumentIdenticalToTheModel) {
    const auto t0 = std::chrono::steady_clock::now();
    Rng r{kSeed};
    int ops = 0;
    int shortHistory = 0;
    int checkpoints = 0, cleanReopens = 0, crashes = 0, compares = 0;

    int numSeries = kDefaultSeries;
    if (const char* envSeries = std::getenv("ESQ_STRESS_SERIES"); envSeries != nullptr && *envSeries != '\0') {
        const int parsed = std::atoi(envSeries);
        if (parsed > 0) {
            numSeries = parsed;
        }
    }

    for (int series = 0; series < numSeries; ++series) {
        Series s;
        prepare(s.model);
        prepare(s.tested);
        ASSERT_NE(s.model.e(), nullptr);
        ASSERT_NE(s.tested.e(), nullptr);
        for (int k = 0; k < 2; ++k) {
            const FxImage img = k == 0 ? fxPattern(kStartW, kStartH) : translucentPattern(kStartW, kStartH);
            const int a = s.model.layer(img, kStartW, kStartH);
            const int b = s.tested.layer(img, kStartW, kStartH);
            ASSERT_GT(a, 0);
            ASSERT_EQ(a, b);
            s.model_h.pixel.push_back(a);
            s.tested_h.pixel.push_back(b);
        }
        ASSERT_TRUE(sameDocuments(s.model, s.tested));

        for (int i = 0; i < kOpsPerSeries; ++i, ++ops) {
            const int event = r.range(0, 999);
            if (event < 12) {   // checkpoint du document testé seulement
                dropRedo(s, ops);
                ASSERT_EQ(es_doc_checkpoint(s.tested.e()), ES_OK) << "checkpoint, op #" << ops;
                ++checkpoints;
                continue;
            }
            if (event < 16) {   // fermeture propre ou arrêt brutal du document testé
                dropRedo(s, ops);
                const bool clean = r.chance(50);
                s.tested.restart(clean);
                clean ? ++cleanReopens : ++crashes;
                ASSERT_NE(s.tested.e(), nullptr);
                // L'état de session (aperçu raccordable, sélection) ne survit pas à une réouverture : on le remet à
                // zéro des deux côtés. La source de clonage, elle, est persistée et doit survivre.
                both(s, "remise à zéro de session", ops, [](FxDoc& d, const Handles&) {
                    const int a = es_set_tileable_preview(d.e(), 0);
                    return a != ES_OK ? a : es_selection_clear(d.e());
                });
                ASSERT_TRUE(sameDocuments(s.model, s.tested)) << "après réouverture " << (clean ? "propre" : "brutale")
                                                               << ", série " << series << ", op #" << ops;
                continue;
            }

            Op op;
            const char* name = "";
            ASSERT_TRUE(makeOp(r, s, op, name));
            int rc = 0;
            int rcTested = 0;
            if (std::string(name) == "annuler") {
                // Les historiques d'annulation des deux documents ne sont pas toujours de même longueur : un instantané
                // du document testé abandonne les étapes jusqu'à la dernière étape de structure (nouveau calque,
                // réglage, texte), et le modèle, qui fait ses propres instantanés automatiques, en fait autant à
                // d'autres moments. On n'annule donc que ce que les deux savent annuler.
                const int t = es_undo(s.tested.e());
                if (t == 1) {
                    if (es_undo(s.model.e()) != 1) {
                        ASSERT_EQ(es_redo(s.tested.e()), 1) << "annuler, op #" << ops;
                        ++shortHistory;
                    }
                } else {
                    ASSERT_EQ(t, 0);
                    ++shortHistory;
                }
            } else {
                both(s, name, ops, op, &rc, &rcTested);
            }
            if (std::string(name) == "calque de réglage" && rc > 0) {
                s.model_h.adjust.push_back(rc);
                s.tested_h.adjust.push_back(rcTested);
            } else if (std::string(name) == "texte (ajout)" && rc > 0) {
                s.model_h.text.push_back(rc);
                s.tested_h.text.push_back(rcTested);
            }
            if (HasFatalFailure()) {
                return;
            }

            if ((ops + 1) % kCompareEvery == 0 || (std::string(name) == "toile" && rc == ES_OK)) {
                ASSERT_TRUE(sameDocuments(s.model, s.tested)) << "série " << series << ", après l'op #" << ops << " (" << name << ")";
                s.tested.size(s.curW, s.curH);
                ++compares;
            }
        }

        // Fin de série : mêmes pixels, puis tout annuler / tout rétablir revient au même état des deux côtés.
        ASSERT_TRUE(sameDocuments(s.model, s.tested)) << "fin de la série " << series;
        if (series % 4 == 0) {
            const FxImage before = s.model.compose();
            int undone = 0;
            while (es_undo(s.tested.e()) == 1) {
                if (es_undo(s.model.e()) != 1) {
                    ASSERT_EQ(es_redo(s.tested.e()), 1) << "série " << series;
                    break;
                }
                ++undone;
            }
            ASSERT_TRUE(sameDocuments(s.model, s.tested)) << "tout annuler, série " << series;
            for (int k = 0; k < undone; ++k) {
                ASSERT_EQ(es_redo(s.model.e()), 1);
                ASSERT_EQ(es_redo(s.tested.e()), 1);
            }
            ASSERT_EQ(s.model.compose(), before) << "tout annuler puis tout rétablir doit rendre l'état de la série " << series;
            ASSERT_TRUE(sameDocuments(s.model, s.tested)) << "tout rétablir, série " << series;
        }

        // Budget mémoire du moteur : la mémoire d'annulation reste sous le budget configuré.
        es_mem_stats st{};
        es_mem_stats_get(s.tested.e(), &st);
        ASSERT_LE(st.undo_ram_bytes, kBudget) << "série " << series;
        ASSERT_LE(st.pool_used, st.pool_total) << "série " << series;
    }

    struct rusage usage {};
    ::getrusage(RUSAGE_SELF, &usage);
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    std::printf("[ stress ] %d opérations, %d comparaisons, %d checkpoints, %d réouvertures propres, %d arrêts brutaux, "
                "%d annulations sans objet (historique rechargé plus court), %.1f s, pic mémoire %ld Mo\n", ops, compares, checkpoints, cleanReopens, crashes, shortHistory, seconds,
                usage.ru_maxrss / 1024);
    EXPECT_LT(usage.ru_maxrss / 1024, 1024) << "le pic mémoire du processus dépasse 1 Go";
    EXPECT_LT(seconds, std::max(240.0, static_cast<double>(numSeries) * 45.0)) << "durée anormale";
}

} // namespace
} // namespace esquisse::test
