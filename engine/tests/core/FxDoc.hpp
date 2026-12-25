// Document temporaire sur backend CPU pour les tests des API du Jalon 4/5 (réglages, toile, texte, clonage, dynamique).
// Données fabriquées uniquement.
#pragma once

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include <sys/stat.h>

#include "../doc/test_temp_dir.hpp"
#include "esquisse_engine.h"
#include "render_cpu/CpuRenderBackend.hpp"

namespace esquisse::test {

constexpr float kFxIdentity[9] = {1.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 1.f};
constexpr std::uint32_t kFxPaper = 0xF7F4EEFFu;

using FxImage = std::vector<std::uint8_t>;

// Image RGBA8 opaque dont chaque pixel est distinct (une erreur de décalage ou d'orientation se voit).
inline FxImage fxPattern(int w, int h) {
    FxImage out(static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 4u);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            std::uint8_t* p = &out[(static_cast<std::size_t>(y) * w + x) * 4u];
            p[0] = static_cast<std::uint8_t>(20 + (x * 7) % 200);
            p[1] = static_cast<std::uint8_t>(30 + (y * 5) % 190);
            p[2] = static_cast<std::uint8_t>(40 + ((x + 3 * y) * 3) % 180);
            p[3] = 255;
        }
    }
    return out;
}

inline std::uint64_t fxHash(const FxImage& img) {
    std::uint64_t h = 1469598103934665603ull;
    for (const std::uint8_t b : img) {
        h = (h ^ b) * 1099511628211ull;
    }
    return h;
}

inline int fxMaxDiff(const FxImage& a, const FxImage& b) {
    if (a.size() != b.size()) {
        return 1000;
    }
    int worst = 0;
    for (std::size_t i = 0; i < a.size(); ++i) {
        const int d = static_cast<int>(a[i]) - static_cast<int>(b[i]);
        worst = std::max(worst, d < 0 ? -d : d);
    }
    return worst;
}

inline es_adjust_v2 fxIdentityAdjust() {
    es_adjust_v2 a{};
    a.struct_size = sizeof(a);
    for (int i = 0; i < 256; ++i) {
        a.curves_luma[i] = a.curves_r[i] = a.curves_g[i] = a.curves_b[i] = static_cast<std::uint8_t>(i);
    }
    return a;
}

// Pointe en croix, 33 x 33.
inline std::vector<std::uint8_t> fxCrossTip() {
    std::vector<std::uint8_t> a(33u * 33u, 0);
    for (int i = 0; i < 33; ++i) {
        for (int t = -2; t <= 2; ++t) {
            a[static_cast<std::size_t>(i) * 33u + static_cast<std::size_t>(16 + t)] = 255;
            a[static_cast<std::size_t>(16 + t) * 33u + static_cast<std::size_t>(i)] = 255;
        }
    }
    return a;
}

inline es_brush_dynamics fxTipDynamics(int tipId) {
    es_brush_dynamics d{};
    d.struct_size = sizeof(d);
    d.spacing_ratio = -1.0f;
    d.angle_jitter = -1.0f;
    d.dwell_boost = -1.0f;
    d.grain_anchor = -1;
    d.dual_tip_shape = -1;
    d.dual_tip_scale = 1.0f;
    d.pressure_gamma = 1.0f;
    d.bitmap_tip_id = tipId;
    return d;
}

class FxDoc {
public:
    explicit FxDoc(int w = 300, int h = 200, std::uint32_t budget = 32u * 1024u * 1024u)
        : w_(w), h_(h), budget_(budget) {
        start();
    }
    ~FxDoc() { stop(true); }
    FxDoc(const FxDoc&) = delete;
    FxDoc& operator=(const FxDoc&) = delete;

    // Appelé à chaque (ré)ouverture, après l'init du rendu et avant l'ouverture du document.
    std::function<void(es_engine*)> beforeOpen;

    es_engine* e() const { return engine_; }
    const CpuRenderBackend& backend() const { return *backend_; }
    CpuRenderBackend& backend() { return *backend_; }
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
        cfg.budget_bytes = budget_;
        cfg.canvas_w = static_cast<std::uint32_t>(w_);
        cfg.canvas_h = static_cast<std::uint32_t>(h_);
        cfg.dp_per_px = 1.5f;
        backend_ = std::make_unique<CpuRenderBackend>();
        engine_ = es_engine_create(&cfg, backend_.get());
        ASSERT_NE(engine_, nullptr);
        EXPECT_EQ(es_gl_init(engine_), ES_OK);
        if (beforeOpen) {
            beforeOpen(engine_);   // p. ex. enregistrer les pointes bitmap avant le rejeu du journal
        }
        EXPECT_EQ(es_doc_open(engine_, dir_.path().c_str()), ES_OK);
        EXPECT_EQ(es_set_present_options(engine_, 0xFFF7F4EEu, 0.0f, 0, ES_GRID_NONE, 64.0f, 0u), ES_OK);
    }
    // close = false : arrêt brutal, la reprise rejoue le journal.
    void restart(bool close) {
        stop(close);
        start();
    }

    // Taille réelle de la toile du moteur (miniature pleine taille ; la toile des tests tient dans 1024 px).
    void size(int& w, int& h) const {
        std::vector<std::uint8_t> buf(static_cast<std::size_t>(1024) * 1024u * 4u);
        w = h = 0;
        EXPECT_EQ(es_render_thumbnail(e(), 1024, buf.data(), &w, &h), ES_OK);
    }
    int width() const { int w, h; size(w, h); return w; }
    int height() const { int w, h; size(w, h); return h; }

    int layer(const FxImage& img, int w, int h) {
        const int id = es_import_image(e(), img.data(), w, h, ES_IMPORT_NORMAL);
        EXPECT_GT(id, 0);
        EXPECT_EQ(es_layer_set_active(e(), id), ES_OK);
        return id;
    }
    int patternLayer() { return layer(fxPattern(w_, h_), w_, h_); }

    // Image aplatie sur le papier, à la taille actuelle de la toile.
    FxImage compose() const {
        int w, h;
        size(w, h);
        FxImage out(static_cast<std::size_t>(w) * h * 4u);
        EXPECT_EQ(es_export_band(e(), 1.0f, 0, h, out.data()), ES_OK);
        return out;
    }

    // Trait horizontal : échantillons espacés de 6 px, pression constante, 12 ms entre deux points.
    int stroke(int brush, std::uint32_t color, float x0, float x1, float y, float radius, std::uint64_t seed,
               double t0 = 0.0, float opacity = 1.0f, const es_brush_overrides* ov = nullptr, float wet = 0.0f,
               const es_brush_dynamics* dyn = nullptr) {
        es_raw_sample first{x0, y, t0, 0.8f, -1.f, 0.f, 0.f};
        int rc = (dyn != nullptr || wet > 0.0f || ov != nullptr)
                     ? es_stroke_begin_dynamics(e(), brush, radius, color, opacity, seed, kFxIdentity, &first, ov,
                                                wet, dyn)
                     : es_stroke_begin(e(), brush, radius, color, opacity, seed, kFxIdentity, &first);
        if (rc != ES_OK) {
            return rc;
        }
        std::vector<es_raw_sample> pts;
        const int n = std::max(2, static_cast<int>(std::abs(x1 - x0) / 6.0f));
        for (int i = 1; i <= n; ++i) {
            const float u = static_cast<float>(i) / static_cast<float>(n);
            pts.push_back(es_raw_sample{x0 + (x1 - x0) * u, y, t0 + i * 12.0, 0.8f, -1.f, 0.f, 0.f});
        }
        rc = es_stroke_add(e(), pts.data(), static_cast<int>(pts.size()));
        if (rc != ES_OK) {
            return rc;
        }
        es_render_front(e(), kFxIdentity, nullptr, 0);
        return es_stroke_end(e());
    }

private:
    int w_;
    int h_;
    std::uint32_t budget_;
    TempDir dir_;
    std::unique_ptr<CpuRenderBackend> backend_;
    es_engine* engine_ = nullptr;
};

// Place un fichier de police sous <document>/fonts/<id>. Le dépôt n'en fournit pas : on prend une police du système
// (variable ESQUISSE_TEST_FONT, sinon DejaVu / Roboto) ; sans police, un faux fichier lisible mais invalide (le calque
// de texte reste alors vide). Renvoie vrai si la police est réelle.
inline bool fxInstallTestFont(const FxDoc& doc, const std::string& id) {
    const std::string dir = doc.path() + "/fonts";
    ::mkdir(dir.c_str(), 0700);
    std::vector<std::string> candidates;
    if (const char* env = std::getenv("ESQUISSE_TEST_FONT"); env != nullptr && *env != '\0') {
        candidates.push_back(env);
    }
    candidates.push_back("/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf");
    candidates.push_back("/usr/share/fonts/dejavu/DejaVuSans.ttf");
    candidates.push_back("/usr/share/fonts/TTF/DejaVuSans.ttf");
    candidates.push_back("/system/fonts/Roboto-Regular.ttf");
    std::vector<char> bytes(64, 'x');
    bool real = false;
    for (const std::string& path : candidates) {
        std::ifstream in(path, std::ios::binary | std::ios::ate);
        if (!in) {
            continue;
        }
        const std::streamsize size = in.tellg();
        if (size < 1024 || size > 8 * 1024 * 1024) {
            continue;
        }
        bytes.resize(static_cast<std::size_t>(size));
        in.seekg(0);
        in.read(bytes.data(), size);
        real = static_cast<bool>(in);
        break;
    }
    std::ofstream out(dir + "/" + id, std::ios::binary);
    out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    return real && static_cast<bool>(out);
}

} // namespace esquisse::test
