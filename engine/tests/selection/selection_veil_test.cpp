// Voile hors sélection (couverture réelle de SelectionMask, contour progressif, transformation affine et maillage) et
// déformation par maillage (#7) : le moteur envoie au rendu la couverture à afficher ; on la compare à la référence
// calculée tuile par tuile et, pour le maillage, aux pixels réellement déformés.
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

#include "../core/FakeBackend.hpp"
#include "../doc/test_temp_dir.hpp"
#include "core/Engine.hpp"
#include "esquisse_engine.h"
#include "render_cpu/CpuRenderBackend.hpp"
#include "selection/SelectionMask.hpp"
#include "tiles/TileConstants.hpp"

namespace esquisse {
namespace {

constexpr float kIdentityView[9] = {1.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 1.f};
constexpr int kW = 512;
constexpr int kH = 384;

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

// Rendu qui garde la couverture du voile telle que le shader la lirait.
class VeilBackend : public test::FakeBackend {
public:
    bool init(int w, int h) override {
        cov_.clear();
        alpha_ = 0.f;
        xform_ = false;
        w_ = w;
        h_ = h;
        return FakeBackend::init(w, h);
    }
    void release() override {
        cov_.clear();
        alpha_ = 0.f;
        xform_ = false;
        FakeBackend::release();
    }
    void setSelectionVeil(float alpha) override {
        ++alphaCalls;
        alpha_ = alpha;
        if (!(alpha > 0.f)) {
            cov_.clear();
            xform_ = false;
        } else if (cov_.empty()) {
            cov_.assign(static_cast<std::size_t>(w_) * static_cast<std::size_t>(h_), 0);   // texture neuve
        }
    }
    void setVeilTile(int tx, int ty, const std::uint8_t* cov) override {
        ++tileCalls;
        if (cov_.empty()) return;
        for (int y = 0; y < 256; ++y) {
            for (int x = 0; x < 256; ++x) {
                const int cx = tx * 256 + x;
                const int cy = ty * 256 + y;
                if (cx >= w_ || cy >= h_) continue;
                cov_[static_cast<std::size_t>(cy) * w_ + cx] = cov != nullptr ? cov[y * 256 + x] : 0;
            }
        }
    }
    void setVeilTransform(const float m[6]) override {
        if (m == nullptr) {
            xform_ = false;
            return;
        }
        const double a = m[0], b = m[1], c = m[2], d = m[3], tx = m[4], ty = m[5];
        const double det = a * d - b * c;
        const double ia = d / det, ib = -b / det, ic = -c / det, id = a / det;
        inv_[0] = ia;
        inv_[1] = ib;
        inv_[2] = ic;
        inv_[3] = id;
        inv_[4] = -(ia * tx + ic * ty);
        inv_[5] = -(ib * tx + id * ty);
        xform_ = true;
    }

    bool on() const { return alpha_ > 0.f && !cov_.empty(); }
    float alpha() const { return alpha_; }
    bool transformed() const { return xform_; }

    // Couverture lue par le shader au pixel de toile (x, y) : mode 1 sans transformation, mode 3 avec.
    double coverageAt(int x, int y) const {
        if (cov_.empty()) return 255.0;   // pas de voile : tout est visible
        if (!xform_) return fetch(x, y);
        const double cx = x + 0.5, cy = y + 0.5;
        const double ox = inv_[0] * cx + inv_[2] * cy + inv_[4] - 0.5;
        const double oy = inv_[1] * cx + inv_[3] * cy + inv_[5] - 0.5;
        const double fx = std::floor(ox), fy = std::floor(oy);
        const double ux = ox - fx, uy = oy - fy;
        const int ix = static_cast<int>(fx), iy = static_cast<int>(fy);
        const double top = fetch(ix, iy) * (1 - ux) + fetch(ix + 1, iy) * ux;
        const double bot = fetch(ix, iy + 1) * (1 - ux) + fetch(ix + 1, iy + 1) * ux;
        return top * (1 - uy) + bot * uy;
    }
    // Couverture brute envoyée, sans la transformation.
    int stored(int x, int y) const { return static_cast<int>(fetch(x, y)); }

    int alphaCalls = 0;
    int tileCalls = 0;

private:
    double fetch(int x, int y) const {
        if (x < 0 || y < 0 || x >= w_ || y >= h_) return 0.0;
        return cov_[static_cast<std::size_t>(y) * w_ + x];
    }
    std::vector<std::uint8_t> cov_;
    float alpha_ = 0.f;
    bool xform_ = false;
    double inv_[6] = {1, 0, 0, 1, 0, 0};
    int w_ = 0;
    int h_ = 0;
};

// Couverture de référence de la sélection (SelectionMask), par tuile.
std::vector<std::uint8_t> referencePlane(const SelectionDesc& desc) {
    std::vector<std::uint8_t> out(static_cast<std::size_t>(kW) * kH, 0);
    std::vector<std::uint8_t> tile(kSelectionTilePixels);
    for (int ty = 0; ty * 256 < kH; ++ty) {
        for (int tx = 0; tx * 256 < kW; ++tx) {
            computeSelectionMaskTile(desc, tx, ty, tile.data());
            for (int y = 0; y < 256 && ty * 256 + y < kH; ++y) {
                for (int x = 0; x < 256 && tx * 256 + x < kW; ++x) {
                    out[static_cast<std::size_t>(ty * 256 + y) * kW + tx * 256 + x] = tile[y * 256 + x];
                }
            }
        }
    }
    return out;
}

int maxPlaneDiff(const VeilBackend& b, const std::vector<std::uint8_t>& ref) {
    int worst = 0;
    for (int y = 0; y < kH; ++y) {
        for (int x = 0; x < kW; ++x) {
            const int d = std::abs(b.stored(x, y) - static_cast<int>(ref[static_cast<std::size_t>(y) * kW + x]));
            worst = std::max(worst, d);
        }
    }
    return worst;
}

struct VeilFixture {
    test::TempDir dir;
    VeilBackend backend;
    Engine eng;
    int layer = 0;

    VeilFixture() : eng(makeCfg(), &backend) {}

    bool open() {
        if (eng.glInit() != ES_OK || eng.openDocument(dir.path().c_str()) != ES_OK) return false;
        es_layer_info info{};
        if (eng.getLayerInfo(0, &info) != ES_OK) return false;
        layer = info.id;
        return eng.setActiveLayer(layer) == ES_OK;
    }

    int lasso(const std::vector<float>& poly, int mode = 0) {
        return eng.selectionLasso(poly.data(), static_cast<int>(poly.size() / 2), mode);
    }

    std::array<std::uint8_t, 4> px(int x, int y) {
        std::vector<std::uint8_t> t(kTileBytes);
        eng.tileStore()->read(makeTileKey(static_cast<std::uint16_t>(layer), static_cast<std::uint16_t>(x / 256),
                                          static_cast<std::uint16_t>(y / 256)), t.data());
        const std::size_t i = (static_cast<std::size_t>(y % 256) * 256 + static_cast<std::size_t>(x % 256)) * 4u;
        return {t[i], t[i + 1], t[i + 2], t[i + 3]};
    }

    std::vector<std::uint8_t> layerBytes() {
        std::vector<std::uint8_t> out(static_cast<std::size_t>(kW) * kH * 4u, 0);
        std::vector<std::uint8_t> t(kTileBytes);
        for (int ty = 0; ty * 256 < kH; ++ty) {
            for (int tx = 0; tx * 256 < kW; ++tx) {
                eng.tileStore()->read(makeTileKey(static_cast<std::uint16_t>(layer), static_cast<std::uint16_t>(tx),
                                                  static_cast<std::uint16_t>(ty)), t.data());
                for (int y = 0; y < 256 && ty * 256 + y < kH; ++y) {
                    for (int x = 0; x < 256 && tx * 256 + x < kW; ++x) {
                        std::memcpy(out.data() + (static_cast<std::size_t>(ty * 256 + y) * kW + tx * 256 + x) * 4u,
                                    t.data() + (static_cast<std::size_t>(y) * 256 + x) * 4u, 4u);
                    }
                }
            }
        }
        return out;
    }

    void stroke(float x0, float y0, float x1, float y1, std::uint32_t color, std::uint64_t seed) {
        es_raw_sample s0{};
        s0.sx = x0; s0.sy = y0; s0.t_ms = seed * 1000.0; s0.pressure = 0.8f; s0.touch_major = -1.0f;
        ASSERT_EQ(eng.beginStroke(ES_BRUSH_MARKER, 8.0f, color, 1.0f, seed, kIdentityView, &s0), ES_OK);
        std::vector<es_raw_sample> pts;
        for (int i = 1; i <= 8; ++i) {
            es_raw_sample s{};
            const float u = static_cast<float>(i) / 8.0f;
            s.sx = x0 + (x1 - x0) * u; s.sy = y0 + (y1 - y0) * u;
            s.t_ms = seed * 1000.0 + i * 12.0; s.pressure = 0.8f; s.touch_major = -1.0f;
            pts.push_back(s);
        }
        ASSERT_EQ(eng.addStrokeSamples(pts.data(), static_cast<int>(pts.size())), ES_OK);
        ASSERT_EQ(eng.endStroke(), ES_OK);
        for (int i = 0; i < 100000 && eng.idle(1000000) != 0; ++i) {
        }
    }
};

// Grille 3×3 régulière sur le cadre (x, y, w, h), chaque point déplacé par (dx, dy) ; points[i] = {col, row} → fn.
void gridMesh(float out[18], float x, float y, float w, float h, float dx, float dy) {
    for (int j = 0; j < 3; ++j) {
        for (int i = 0; i < 3; ++i) {
            const int k = j * 3 + i;
            out[k * 2 + 0] = x + w * 0.5f * static_cast<float>(i) + dx;
            out[k * 2 + 1] = y + h * 0.5f * static_cast<float>(j) + dy;
        }
    }
}

// --- Voile : couverture réelle ------------------------------------------------------------------------------

TEST(SelectionVeilTest, IsOffByDefaultAndWithoutSelectionOrWhenEverythingIsSelected) {
    VeilFixture f;
    ASSERT_TRUE(f.open());
    ASSERT_EQ(f.lasso(square(100, 100, 200, 200)), ES_OK);
    EXPECT_FALSE(f.backend.on());                       // opacité 0 par défaut : le rendu n'a rien reçu
    EXPECT_EQ(f.backend.tileCalls, 0);

    ASSERT_EQ(f.eng.setSelectionVeil(0.18f), ES_OK);
    EXPECT_TRUE(f.backend.on());
    EXPECT_FLOAT_EQ(f.backend.alpha(), 0.18f);

    ASSERT_EQ(f.eng.selectionClear(), ES_OK);           // pas de sélection : rien à voiler
    EXPECT_FALSE(f.backend.on());
    ASSERT_EQ(f.lasso(square(100, 100, 200, 200)), ES_OK);
    EXPECT_TRUE(f.backend.on());
    ASSERT_EQ(f.eng.selectionAll(), ES_OK);             // tout est sélectionné : rien n'est hors de la sélection
    EXPECT_FALSE(f.backend.on());
    ASSERT_EQ(f.eng.selectionInvert(), ES_OK);          // inverse de « tout » : tout est voilé
    ASSERT_TRUE(f.backend.on());
    EXPECT_EQ(f.backend.stored(300, 200), 0);

    ASSERT_EQ(f.eng.setSelectionVeil(0.f), ES_OK);
    EXPECT_FALSE(f.backend.on());
    EXPECT_EQ(f.eng.setSelectionVeil(1.5f), ES_ERR_ARGUMENT);
    EXPECT_EQ(f.eng.setSelectionVeil(std::nanf("")), ES_ERR_ARGUMENT);
    ASSERT_EQ(f.eng.closeDocument(), ES_OK);
}

TEST(SelectionVeilTest, UsesTheRealCoverageIncludingTheFeatheredEdge) {
    VeilFixture f;
    ASSERT_TRUE(f.open());
    ASSERT_EQ(f.eng.setSelectionVeil(0.18f), ES_OK);
    ASSERT_EQ(f.lasso(square(100, 100, 300, 250)), ES_OK);
    EXPECT_EQ(maxPlaneDiff(f.backend, referencePlane(f.eng.selection())), 0);
    EXPECT_EQ(f.backend.stored(200, 150), 255);
    EXPECT_EQ(f.backend.stored(50, 50), 0);
    EXPECT_EQ(f.backend.stored(100, 150), 255);   // bord net aligné : pixel plein
    EXPECT_EQ(f.backend.stored(99, 150), 0);

    ASSERT_EQ(f.eng.selectionFeather(10.f), ES_OK);
    const std::vector<std::uint8_t> ref = referencePlane(f.eng.selection());
    EXPECT_EQ(maxPlaneDiff(f.backend, ref), 0);
    // Le contour progressif donne bien des couvertures intermédiaires, de part et d'autre du bord.
    int partial = 0;
    for (int x = 85; x < 115; ++x) {
        const int c = f.backend.stored(x, 150);
        if (c > 0 && c < 255) ++partial;
    }
    EXPECT_GT(partial, 5);
    EXPECT_EQ(f.backend.stored(200, 175), 255);   // loin du bord : plein
    EXPECT_EQ(f.backend.stored(20, 20), 0);

    // Les tuiles stables ne sont pas renvoyées : un nouvel appel identique n'envoie rien.
    const int calls = f.backend.tileCalls;
    ASSERT_EQ(f.eng.selectionFeather(10.f), ES_OK);
    EXPECT_EQ(f.backend.tileCalls, calls);
    ASSERT_EQ(f.eng.closeDocument(), ES_OK);
}

TEST(SelectionVeilTest, TracksAddSubtractInvertDisjointZonesAndSmallContours) {
    VeilFixture f;
    ASSERT_TRUE(f.open());
    ASSERT_EQ(f.eng.setSelectionVeil(0.2f), ES_OK);
    ASSERT_EQ(f.lasso(square(40, 40, 140, 140)), ES_OK);
    ASSERT_EQ(f.lasso(square(300, 200, 420, 330), 1), ES_OK);    // zone disjointe, autre tuile
    ASSERT_EQ(f.lasso(square(10, 10, 14, 14), 1), ES_OK);        // petit contour
    EXPECT_EQ(maxPlaneDiff(f.backend, referencePlane(f.eng.selection())), 0);
    EXPECT_EQ(f.backend.stored(100, 100), 255);
    EXPECT_EQ(f.backend.stored(350, 250), 255);
    EXPECT_EQ(f.backend.stored(12, 12), 255);
    EXPECT_EQ(f.backend.stored(200, 100), 0);

    ASSERT_EQ(f.lasso(square(60, 60, 100, 100), 2), ES_OK);      // retrait : un trou dans la première zone
    EXPECT_EQ(maxPlaneDiff(f.backend, referencePlane(f.eng.selection())), 0);
    EXPECT_EQ(f.backend.stored(80, 80), 0);
    EXPECT_EQ(f.backend.stored(50, 50), 255);

    ASSERT_EQ(f.eng.selectionInvert(), ES_OK);
    EXPECT_EQ(maxPlaneDiff(f.backend, referencePlane(f.eng.selection())), 0);
    EXPECT_EQ(f.backend.stored(80, 80), 255);
    EXPECT_EQ(f.backend.stored(50, 50), 0);
    EXPECT_EQ(f.backend.stored(480, 350), 255);

    ASSERT_EQ(f.lasso(square(300, 200, 420, 330), 2), ES_OK);    // retrait sur la sélection inversée
    EXPECT_EQ(maxPlaneDiff(f.backend, referencePlane(f.eng.selection())), 0);

    ASSERT_EQ(f.eng.selectionClear(), ES_OK);
    EXPECT_FALSE(f.backend.on());
    ASSERT_EQ(f.eng.closeDocument(), ES_OK);
}

TEST(SelectionVeilTest, ReappearsAfterAGraphicsContextLoss) {
    VeilFixture f;
    ASSERT_TRUE(f.open());
    ASSERT_EQ(f.eng.setSelectionVeil(0.18f), ES_OK);
    ASSERT_EQ(f.lasso(square(100, 100, 300, 250)), ES_OK);
    ASSERT_EQ(f.eng.selectionFeather(6.f), ES_OK);
    f.eng.glRelease();
    EXPECT_FALSE(f.backend.on());
    ASSERT_EQ(f.eng.glInit(), ES_OK);
    ASSERT_TRUE(f.backend.on());
    EXPECT_EQ(maxPlaneDiff(f.backend, referencePlane(f.eng.selection())), 0);
    ASSERT_EQ(f.eng.closeDocument(), ES_OK);
}

TEST(SelectionVeilTest, IsDisplayOnlyAndNeverChangesThePixels) {
    VeilFixture f;
    ASSERT_TRUE(f.open());
    f.stroke(60.f, 120.f, 260.f, 140.f, 0xFF204080u, 1u);
    f.stroke(60.f, 200.f, 260.f, 210.f, 0xFF802040u, 2u);
    const std::vector<std::uint8_t> before = f.layerBytes();
    std::vector<std::uint8_t> composite(static_cast<std::size_t>(kW) * kH * 4u);
    ASSERT_EQ(f.eng.readCompositePatch(0, 0, kW, kH, composite.data()), ES_OK);

    ASSERT_EQ(f.eng.setSelectionVeil(0.5f), ES_OK);
    ASSERT_EQ(f.lasso(square(100, 100, 300, 250)), ES_OK);
    ASSERT_EQ(f.eng.selectionFeather(8.f), ES_OK);
    EXPECT_EQ(f.layerBytes(), before);
    std::vector<std::uint8_t> withVeil(composite.size());
    ASSERT_EQ(f.eng.readCompositePatch(0, 0, kW, kH, withVeil.data()), ES_OK);
    EXPECT_EQ(withVeil, composite);
    ASSERT_EQ(f.eng.closeDocument(), ES_OK);
}

// --- Voile pendant une transformation ----------------------------------------------------------------------

TEST(SelectionVeilTest, FollowsAnAffineTransformLikeTheContent) {
    VeilFixture f;
    ASSERT_TRUE(f.open());
    f.stroke(110.f, 130.f, 190.f, 130.f, 0xFF204080u, 1u);
    ASSERT_EQ(f.eng.setSelectionVeil(0.18f), ES_OK);
    ASSERT_EQ(f.lasso(square(100, 100, 200, 200)), ES_OK);
    ASSERT_EQ(f.eng.transformBegin(), ES_OK);
    EXPECT_FALSE(f.backend.transformed());

    const float shift[6] = {1.f, 0.f, 0.f, 1.f, 150.f, 60.f};
    ASSERT_EQ(f.eng.transformUpdate(shift), ES_OK);
    ASSERT_TRUE(f.backend.transformed());
    // La zone non voilée a suivi le contenu : décalée de (150, 60), l'ancienne zone est voilée.
    EXPECT_EQ(f.backend.coverageAt(300, 200), 255.0);
    EXPECT_EQ(f.backend.coverageAt(250, 160), 255.0);
    EXPECT_EQ(f.backend.coverageAt(150, 150), 0.0);
    EXPECT_EQ(f.backend.coverageAt(399, 259), 0.0);
    EXPECT_EQ(f.backend.coverageAt(250, 159), 0.0);

    // Rotation et échelle avec contour progressif : même échantillonnage que le contenu (bilinéaire de M⁻¹).
    const float rot[6] = {0.f, 1.f, -1.f, 0.f, 330.f, -20.f};   // quart de tour
    ASSERT_EQ(f.eng.transformUpdate(rot), ES_OK);
    // x' = -y + 330, y' = x - 20 : le point (150, 150) d'origine arrive en (180, 130).
    EXPECT_EQ(f.backend.coverageAt(180, 130), 255.0);
    EXPECT_EQ(f.backend.coverageAt(250, 100), 0.0);
    ASSERT_EQ(f.eng.transformCancel(), ES_OK);
    EXPECT_FALSE(f.backend.transformed());
    EXPECT_EQ(f.backend.coverageAt(300, 200), 0.0);
    EXPECT_EQ(f.backend.coverageAt(150, 150), 255.0);
    EXPECT_EQ(maxPlaneDiff(f.backend, referencePlane(f.eng.selection())), 0);

    ASSERT_EQ(f.eng.transformBegin(), ES_OK);
    ASSERT_EQ(f.eng.transformUpdate(shift), ES_OK);
    ASSERT_EQ(f.eng.transformCommit(), ES_OK);
    EXPECT_FALSE(f.backend.transformed());
    EXPECT_EQ(maxPlaneDiff(f.backend, referencePlane(f.eng.selection())), 0);
    ASSERT_EQ(f.eng.closeDocument(), ES_OK);
}

TEST(SelectionVeilTest, AffineVeilHasTheSameFeatheredEdgeAsTheSelectionShifted) {
    VeilFixture f;
    ASSERT_TRUE(f.open());
    f.stroke(110.f, 130.f, 190.f, 130.f, 0xFF204080u, 1u);
    ASSERT_EQ(f.eng.setSelectionVeil(0.18f), ES_OK);
    ASSERT_EQ(f.lasso(square(100, 100, 220, 220)), ES_OK);
    ASSERT_EQ(f.eng.selectionFeather(12.f), ES_OK);
    const std::vector<std::uint8_t> ref = referencePlane(f.eng.selection());
    ASSERT_EQ(f.eng.transformBegin(), ES_OK);
    const float shift[6] = {1.f, 0.f, 0.f, 1.f, 120.f, 40.f};
    ASSERT_EQ(f.eng.transformUpdate(shift), ES_OK);
    int worst = 0;
    for (int y = 60; y < 340; ++y) {
        for (int x = 60; x < 500; ++x) {
            const int src = (x - 120 >= 0 && y - 40 >= 0) ? ref[static_cast<std::size_t>(y - 40) * kW + (x - 120)] : 0;
            worst = std::max(worst, static_cast<int>(std::abs(f.backend.coverageAt(x, y) - src)));
        }
    }
    EXPECT_LE(worst, 1);   // décalage entier : bilinéaire exact
    ASSERT_EQ(f.eng.transformCancel(), ES_OK);
    ASSERT_EQ(f.eng.closeDocument(), ES_OK);
}

TEST(SelectionVeilTest, MeshWarpDeformsTheVeilLikeTheContent) {
    VeilFixture f;
    ASSERT_TRUE(f.open());
    // Contenu opaque dans toute la sélection (bords alignés : couverture 0 ou 255, donc alpha = couverture).
    ASSERT_EQ(f.lasso(square(100, 100, 220, 200)), ES_OK);
    ASSERT_EQ(f.eng.fillGradient(100.f, 100.f, 220.f, 200.f, 0xFF228844u, 0xFF663399u, 0), ES_OK);
    ASSERT_EQ(f.eng.setSelectionVeil(0.18f), ES_OK);

    ASSERT_EQ(f.eng.transformBegin(), ES_OK);
    float mesh[18];
    gridMesh(mesh, 100.f, 100.f, 120.f, 100.f, 0.f, 0.f);
    ASSERT_EQ(f.eng.transformUpdateMesh(mesh), ES_OK);
    EXPECT_FALSE(f.backend.transformed());
    // Grille inchangée : même couverture qu'au départ.
    EXPECT_LE(maxPlaneDiff(f.backend, referencePlane(f.eng.selection())), 2);

    // Colonne de droite tirée de 100 px, point central remonté : le voile se déforme avec la grille.
    gridMesh(mesh, 100.f, 100.f, 120.f, 100.f, 0.f, 0.f);
    for (int j = 0; j < 3; ++j) mesh[(j * 3 + 2) * 2 + 0] += 100.f;
    mesh[4 * 2 + 0] += 50.f;
    mesh[4 * 2 + 1] -= 20.f;
    ASSERT_EQ(f.eng.transformUpdateMesh(mesh), ES_OK);
    EXPECT_EQ(f.backend.stored(300, 150), 255);    // hors de l'ancienne zone, dans la grille tirée
    EXPECT_EQ(f.backend.stored(330, 150), 0);
    EXPECT_EQ(f.backend.stored(160, 150), 255);
    EXPECT_EQ(f.backend.stored(160, 80), 0);
    const std::vector<std::uint8_t> veilPreview = [&] {
        std::vector<std::uint8_t> v(static_cast<std::size_t>(kW) * kH);
        for (int y = 0; y < kH; ++y) for (int x = 0; x < kW; ++x) v[static_cast<std::size_t>(y) * kW + x] = static_cast<std::uint8_t>(f.backend.stored(x, y));
        return v;
    }();

    ASSERT_EQ(f.eng.transformCommit(), ES_OK);
    // Après validation : couverture de la sélection d'origine, et le contenu déformé occupe la zone que le voile laissait
    // claire (même grille, même cadre, même échantillonneur).
    EXPECT_EQ(maxPlaneDiff(f.backend, referencePlane(f.eng.selection())), 0);
    const std::vector<std::uint8_t> committed = f.layerBytes();
    int worst = 0;
    for (int y = 0; y < kH; ++y) {
        for (int x = 0; x < kW; ++x) {
            const int alpha = committed[(static_cast<std::size_t>(y) * kW + x) * 4u + 3u];
            worst = std::max(worst, std::abs(alpha - static_cast<int>(veilPreview[static_cast<std::size_t>(y) * kW + x])));
        }
    }
    EXPECT_LE(worst, 1);

    // Retour à l'affine puis annulation : la couverture d'origine revient.
    ASSERT_EQ(f.eng.transformBegin(), ES_OK);
    ASSERT_EQ(f.eng.transformUpdateMesh(mesh), ES_OK);
    const float shift[6] = {1.f, 0.f, 0.f, 1.f, 80.f, 0.f};
    ASSERT_EQ(f.eng.transformUpdate(shift), ES_OK);
    EXPECT_TRUE(f.backend.transformed());
    ASSERT_EQ(f.eng.transformCancel(), ES_OK);
    EXPECT_FALSE(f.backend.transformed());
    EXPECT_EQ(maxPlaneDiff(f.backend, referencePlane(f.eng.selection())), 0);
    ASSERT_EQ(f.eng.closeDocument(), ES_OK);
}

// --- Déformation par maillage : cadre et sources (#7) -----------------------------------------------------

TEST(MeshWarpTest, UnchangedGridKeepsTheContentWhenTheSelectionIsLargerThanTheDrawnZone) {
    VeilFixture f;
    ASSERT_TRUE(f.open());
    f.stroke(110.f, 120.f, 190.f, 150.f, 0xFF204080u, 1u);   // contenu dans la tuile (0, 0) seulement
    // Cadre (100, 100)–(400, 300) : plus large que la zone soulevée (tuile non vide ∩ sélection).
    ASSERT_EQ(f.lasso(square(100, 100, 400, 300)), ES_OK);
    float bounds[4];
    ASSERT_EQ(f.eng.selectionBounds(bounds), 1);
    const std::vector<std::uint8_t> before = f.layerBytes();

    ASSERT_EQ(f.eng.transformBegin(), ES_OK);
    float mesh[18];
    gridMesh(mesh, bounds[0], bounds[1], bounds[2], bounds[3], 0.f, 0.f);
    ASSERT_EQ(f.eng.transformUpdateMesh(mesh), ES_OK);
    ASSERT_EQ(f.eng.transformCommit(), ES_OK);
    const std::vector<std::uint8_t> after = f.layerBytes();
    int worst = 0;
    for (std::size_t i = 0; i < before.size(); ++i) {
        worst = std::max(worst, std::abs(static_cast<int>(before[i]) - static_cast<int>(after[i])));
    }
    EXPECT_LE(worst, 4);   // un étirement vers le cadre entier déplacerait le trait de plusieurs dizaines de pixels
    ASSERT_EQ(f.eng.closeDocument(), ES_OK);
}

TEST(MeshWarpTest, TranslatedGridMovesContentAcrossTilesWithoutReadingRewrittenTiles) {
    VeilFixture f;
    ASSERT_TRUE(f.open());
    // Trait à cheval sur la frontière de tuiles x = 256 ; la destination déborde sur des tuiles encore vides.
    f.stroke(230.f, 100.f, 290.f, 110.f, 0xFF204080u, 1u);
    ASSERT_EQ(f.lasso(square(200, 60, 330, 160)), ES_OK);
    const std::vector<std::uint8_t> before = f.layerBytes();

    ASSERT_EQ(f.eng.transformBegin(), ES_OK);
    float mesh[18];
    gridMesh(mesh, 200.f, 60.f, 130.f, 100.f, 100.f, 30.f);
    ASSERT_EQ(f.eng.transformUpdateMesh(mesh), ES_OK);
    ASSERT_EQ(f.eng.transformCommit(), ES_OK);
    const std::vector<std::uint8_t> after = f.layerBytes();

    // Chaque pixel de la zone d'origine se retrouve décalé de (100, 30) ; l'ancienne zone est vidée (hors recouvrement).
    int worst = 0;
    int opaque = 0;
    for (int y = 60; y < 160; ++y) {
        for (int x = 200; x < 330; ++x) {
            const int nx = x + 100;
            const int ny = y + 30;
            for (int c = 0; c < 4; ++c) {
                const int o = before[(static_cast<std::size_t>(y) * kW + x) * 4u + c];
                const int n = after[(static_cast<std::size_t>(ny) * kW + nx) * 4u + c];
                worst = std::max(worst, std::abs(o - n));
            }
            if (before[(static_cast<std::size_t>(y) * kW + x) * 4u + 3u] > 200) ++opaque;
        }
    }
    EXPECT_GT(opaque, 100);
    EXPECT_LE(worst, 6);
    // Annuler rend exactement l'original, rétablir redonne le même résultat.
    ASSERT_EQ(f.eng.undo(), 1);
    EXPECT_EQ(f.layerBytes(), before);
    ASSERT_EQ(f.eng.redo(), 1);
    EXPECT_EQ(f.layerBytes(), after);
    ASSERT_EQ(f.eng.closeDocument(), ES_OK);
}

TEST(MeshWarpTest, PreviewMatchesTheCommittedResultAndReplaysExactly) {
    test::TempDir dir;
    CpuRenderBackend backend;
    Engine e(makeCfg(), &backend);
    ASSERT_EQ(e.glInit(), ES_OK);
    ASSERT_EQ(e.openDocument(dir.path().c_str()), ES_OK);

    es_raw_sample s0{};
    s0.sx = 120.f; s0.sy = 130.f; s0.t_ms = 0.0; s0.pressure = 0.8f; s0.touch_major = -1.0f;
    ASSERT_EQ(e.beginStroke(ES_BRUSH_MARKER, 8.0f, 0xFF204080u, 1.0f, 3u, kIdentityView, &s0), ES_OK);
    std::vector<es_raw_sample> pts;
    for (int i = 1; i <= 8; ++i) {
        es_raw_sample s{};
        s.sx = 120.f + 14.f * static_cast<float>(i); s.sy = 130.f + 5.f * static_cast<float>(i);
        s.t_ms = i * 12.0; s.pressure = 0.8f; s.touch_major = -1.0f;
        pts.push_back(s);
    }
    ASSERT_EQ(e.addStrokeSamples(pts.data(), static_cast<int>(pts.size())), ES_OK);
    ASSERT_EQ(e.endStroke(), ES_OK);
    for (int i = 0; i < 100000 && e.idle(1000000) != 0; ++i) {
    }

    const float poly[8] = {100.f, 100.f, 380.f, 100.f, 380.f, 300.f, 100.f, 300.f};
    ASSERT_EQ(e.selectionLasso(poly, 4, 0), ES_OK);
    const auto original = backend.active();
    ASSERT_EQ(e.transformBegin(), ES_OK);
    float mesh[18];
    gridMesh(mesh, 100.f, 100.f, 280.f, 200.f, 20.f, 10.f);
    mesh[4 * 2 + 0] += 30.f;
    mesh[4 * 2 + 1] -= 25.f;
    ASSERT_EQ(e.transformUpdateMesh(mesh), ES_OK);
    const auto preview = backend.active();
    EXPECT_NE(preview, original);
    ASSERT_EQ(e.transformCommit(), ES_OK);
    EXPECT_EQ(backend.active(), preview);

    std::vector<std::uint8_t> snap(128u * 128u * 4u);
    int w = 0, h = 0;
    ASSERT_EQ(e.renderThumbnail(128, snap.data(), &w, &h), ES_OK);
    ASSERT_EQ(e.closeDocument(), ES_OK);

    Engine e2(makeCfg(), &backend);
    ASSERT_EQ(e2.glInit(), ES_OK);
    ASSERT_EQ(e2.openDocument(dir.path().c_str()), ES_OK);
    std::vector<std::uint8_t> replayed(snap.size());
    ASSERT_EQ(e2.renderThumbnail(128, replayed.data(), &w, &h), ES_OK);
    EXPECT_EQ(replayed, snap);
    ASSERT_EQ(e2.closeDocument(), ES_OK);
}

// --- Sélection : cadre et transformation (#6) ------------------------------------------------------------

TEST(SelectionFrameTest, BoundsFollowTheSelectionAndAnAffineTranslationMovesTheContentTheSameWay) {
    VeilFixture f;
    ASSERT_TRUE(f.open());
    f.stroke(120.f, 140.f, 180.f, 140.f, 0xFF204080u, 1u);
    ASSERT_EQ(f.lasso(square(100, 100, 220, 200)), ES_OK);
    float b[4];
    ASSERT_EQ(f.eng.selectionBounds(b), 1);
    EXPECT_FLOAT_EQ(b[0], 100.f);
    EXPECT_FLOAT_EQ(b[1], 100.f);
    EXPECT_FLOAT_EQ(b[2], 120.f);
    EXPECT_FLOAT_EQ(b[3], 100.f);

    // Le contenu suit le signe de la translation (pas de sens inverse), vue identité comme sous miroir : la conversion
    // écran → toile est faite côté appli ; le moteur reçoit une matrice toile → toile.
    const float tr[6] = {1.f, 0.f, 0.f, 1.f, 70.f, -25.f};
    ASSERT_EQ(f.eng.transformBegin(), ES_OK);
    ASSERT_EQ(f.eng.transformUpdate(tr), ES_OK);
    ASSERT_EQ(f.eng.transformCommit(), ES_OK);
    EXPECT_GT(f.px(150 + 70, 140 - 25)[3], 200);
    EXPECT_EQ(f.px(150, 140)[3], 0);

    // Miroir horizontal du contenu autour de x = 160 (a = -1, tx = 320) : le trait reste dans le cadre.
    ASSERT_EQ(f.eng.undo(), 1);
    ASSERT_EQ(f.eng.transformBegin(), ES_OK);
    const float mirror[6] = {-1.f, 0.f, 0.f, 1.f, 320.f, 0.f};
    ASSERT_EQ(f.eng.transformUpdate(mirror), ES_OK);
    ASSERT_EQ(f.eng.transformCommit(), ES_OK);
    EXPECT_GT(f.px(320 - 130, 140)[3], 200);   // x = 130 se retrouve en 190
    ASSERT_EQ(f.eng.closeDocument(), ES_OK);
}

}  // namespace
}  // namespace esquisse
