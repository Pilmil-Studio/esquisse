// Clonage par tuiles, motifs raccordables par axe, pointes image et voile du rendu CPU de référence. Tous les appels
// passent par RenderBackend, comme le fait le moteur. Données fabriquées uniquement.
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstdint>
#include <string>
#include <vector>

#include "render_cpu/CpuRenderBackend.hpp"
#include "render_cpu/PixelMath.hpp"
#include "tiles/TileConstants.hpp"

namespace esquisse {
namespace {

constexpr int kW = 300;   // ni multiple de 256 ni carrée : les bords de toile ne tombent pas sur ceux des tuiles
constexpr int kH = 270;
constexpr int kTile = static_cast<int>(kTileWidth);
constexpr float kIdentity[9] = {1.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 1.f};

using Image = std::vector<std::uint8_t>;   // kW × kH × 4

std::size_t at(int x, int y) {
    return (static_cast<std::size_t>(y) * kW + static_cast<std::size_t>(x)) * 4u;
}

Image pattern(int seed) {
    Image img(static_cast<std::size_t>(kW) * kH * 4u);
    for (int y = 0; y < kH; ++y) {
        for (int x = 0; x < kW; ++x) {
            const int a = 60 + (x * 7 + y * 3 + seed * 11) % 196;
            std::uint8_t* p = &img[at(x, y)];
            p[0] = static_cast<std::uint8_t>((x * 5 + seed) % 256 * a / 255);
            p[1] = static_cast<std::uint8_t>((y * 9 + seed * 3) % 256 * a / 255);
            p[2] = static_cast<std::uint8_t>((x + y * 2) % 256 * a / 255);
            p[3] = static_cast<std::uint8_t>(a);
        }
    }
    return img;
}

Image shifted(const Image& img, int dx, int dy) {
    Image out(img.size());
    for (int y = 0; y < kH; ++y) {
        for (int x = 0; x < kW; ++x) {
            std::copy_n(&img[at(x, y)], 4, &out[at(pixel_math::wrapIndex(x + dx, kW), pixel_math::wrapIndex(y + dy, kH))]);
        }
    }
    return out;
}

template <typename Fn>
void forEachTile(const Image& img, Fn&& fn) {
    std::vector<std::uint8_t> tile(kTileBytes);
    for (int ty = 0; ty * kTile < kH; ++ty) {
        for (int tx = 0; tx * kTile < kW; ++tx) {
            std::fill(tile.begin(), tile.end(), std::uint8_t{0});
            for (int y = ty * kTile; y < std::min(kH, (ty + 1) * kTile); ++y) {
                for (int x = tx * kTile; x < std::min(kW, (tx + 1) * kTile); ++x) {
                    std::copy_n(&img[at(x, y)], 4,
                                &tile[(static_cast<std::size_t>(y - ty * kTile) * kTileWidth +
                                       static_cast<std::size_t>(x - tx * kTile)) * 4u]);
                }
            }
            fn(tx, ty, tile.data());
        }
    }
}

void uploadActive(RenderBackend& b, const Image& img) {
    forEachTile(img, [&](int tx, int ty, const std::uint8_t* p) { b.uploadActiveTile(tx, ty, p); });
}
void uploadClone(RenderBackend& b, const Image& img) {
    b.clearCloneSourceTiles();
    forEachTile(img, [&](int tx, int ty, const std::uint8_t* p) { b.setCloneSourceTile(tx, ty, p); });
}

StrokeStyle style(float opacity = 1.0f, float hardness = 0.6f) {
    StrokeStyle s{};
    s.rgba = 0xFF3060C0u;
    s.opacity = opacity;
    s.hardness = hardness;
    return s;
}

// Coordonnées en quarts de pixel : un décalage entier garde des distances identiques au bit près.
std::vector<Dab> path(float x, float y, float dx = 0.0f, float dy = 0.0f) {
    std::vector<Dab> out;
    for (int i = 0; i < 7; ++i) {
        const float t = static_cast<float>(i);
        Dab d{x + dx + 9.25f * t, y + dy - 4.5f * t, 18.0f, 0.6f, 0.4f * t, i % 2 == 0 ? 1.0f : 0.5f, 0, {}};
        d.colourJitter[0] = static_cast<std::uint8_t>(30 * i);
        out.push_back(d);
    }
    return out;
}

struct Fixture {
    CpuRenderBackend cpu;
    RenderBackend& b = cpu;
    Fixture() {
        EXPECT_TRUE(b.init(kW, kH));
        PresentOptions o{};
        o.paperGrain = 0.0f;
        b.setPresentOptions(o);
    }
    void stroke(const StrokeStyle& s, const std::vector<Dab>& dabs) {
        b.beginStroke(s);
        b.stampWet(dabs.data(), static_cast<int>(dabs.size()));
        b.commitWet(CanvasRect{0, 0, kW, kH});
    }
    int alpha(int x, int y) const { return cpu.active()[at(x, y) + 3u]; }
};

// --- Motifs raccordables --------------------------------------------------------------------------------------------

TEST(CpuTileableTest, ModeRoundTripsThroughTheInterfaceAndUnknownModesAreOff) {
    Fixture f;
    EXPECT_EQ(f.b.tileableMode(), 0);
    for (int mode = 0; mode <= 3; ++mode) {
        f.b.setTileableMode(mode);
        EXPECT_EQ(f.b.tileableMode(), mode);
        EXPECT_EQ(f.b.tileablePreview(), mode != 0);
    }
    for (const int bad : {-1, 4, 1000}) {
        f.b.setTileableMode(bad);
        EXPECT_EQ(f.b.tileableMode(), 0);
    }
    f.b.setTileablePreview(true);
    EXPECT_EQ(f.b.tileableMode(), 1);
}

TEST(CpuTileableTest, EachModeWrapsOnlyItsAxes) {
    for (int mode = 0; mode <= 3; ++mode) {
        Fixture f;
        f.b.setTileableMode(mode);
        const bool x = mode == 1 || mode == 2;
        const bool y = mode == 1 || mode == 3;
        const Dab corner{3.0f, 4.0f, 20.0f, 1.0f, 0.0f};
        f.stroke(style(), {corner});
        EXPECT_GT(f.alpha(3, 4), 0);
        EXPECT_EQ(f.alpha(kW - 4, 4) > 0, x) << mode;
        EXPECT_EQ(f.alpha(3, kH - 4) > 0, y) << mode;
        EXPECT_EQ(f.alpha(kW - 4, kH - 4) > 0, x && y) << mode;

        // Entièrement hors toile, à plus d'une toile de distance.
        Fixture g;
        g.b.setTileableMode(mode);
        g.stroke(style(), {Dab{100.0f - 2.0f * kW, 100.0f, 12.0f, 1.0f, 0.0f}});
        EXPECT_EQ(g.alpha(100, 100) > 0, x) << mode;
    }
}

// Banc volontairement hors CI : comparer sur la même machine et le même scénario.
TEST(CpuTileableTest, DISABLED_SmudgeTiming) {
    constexpr int repetitions = 40;
    const auto source = pattern(1);
    const auto dabs = path(120.f, 130.f);
    std::array<double, repetitions> timings{};
    Fixture fixture;
    for (double& elapsed : timings) {
        uploadActive(fixture.b, source);
        fixture.b.beginStroke(style(0.8f));
        const auto start = std::chrono::steady_clock::now();
        fixture.b.stampDirect(dabs.data(), static_cast<int>(dabs.size()), DirectParams{0.7f});
        elapsed = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    }
    std::sort(timings.begin(), timings.end());
    std::printf("Estompe CPU, %d tampons : médiane %.3f ms, p95 %.3f ms\n",
                static_cast<int>(dabs.size()), timings[repetitions / 2], timings[37]);
    EXPECT_NE(fixture.cpu.active(), source);
}

TEST(CpuTileableTest, SmudgeAtRestLeavesPixelsUnchanged) {
    Fixture fixture;
    const auto source = pattern(1);
    uploadActive(fixture.b, source);
    fixture.b.beginStroke(style(0.8f));
    std::array<Dab, 64> dabs;
    dabs.fill(Dab{120.f, 130.f, 25.f, 1.f, 0.f});
    const auto start = std::chrono::steady_clock::now();
    fixture.b.stampDirect(dabs.data(), static_cast<int>(dabs.size()), DirectParams{0.7f});
    if (std::getenv("ESQUISSE_BENCH_SMUDGE") != nullptr) {
        const auto elapsed = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start);
        std::printf("Estompe CPU au repos, 64 tampons : %.3f ms\n", elapsed.count());
    }
    EXPECT_EQ(fixture.cpu.active(), source);
}

// Motif sans couture : décaler le trait et la toile d'un nombre entier de pixels décale le résultat, au bit près.
TEST(CpuTileableTest, StrokesAreShiftInvariantAcrossEveryEdge) {
    enum Kind { Plain, Noise, Jitter, Pigment, Erase, Clone, Smudge, Kinds };
    const Image base = pattern(1);
    const Image source = pattern(5);
    const auto run = [&](int kind, int dx, int dy) {
        Fixture f;
        f.b.setTileableMode(1);
        uploadActive(f.b, shifted(base, dx, dy));
        BrushParams p{};
        p.contourNoise = kind == Noise ? 0.8f : 0.0f;
        p.hueJitter = kind == Jitter ? 0.7f : 0.0f;
        f.b.setExtendedBrushDynamics(p, 99u);
        StrokeStyle s = style(0.8f);
        s.pigment = kind == Pigment;
        s.erase = kind == Erase;
        if (kind == Clone) {
            f.b.setCloneSource(40.5f + static_cast<float>(dx), 200.25f + static_cast<float>(dy), 0, false);
            uploadClone(f.b, shifted(source, dx, dy));
        }
        const auto dabs = path(120.0f, 130.0f, static_cast<float>(dx), static_cast<float>(dy));
        if (kind == Smudge) {
            f.b.beginStroke(s);
            f.b.stampDirect(dabs.data(), static_cast<int>(dabs.size()), DirectParams{0.7f});
        } else {
            f.stroke(s, dabs);
        }
        return f.cpu.active();
    };
    for (int kind = 0; kind < Kinds; ++kind) {
        const Image centred = run(kind, 0, 0);
        EXPECT_NE(centred, base) << "genre " << kind;
        for (const auto& d : {std::array<int, 2>{-140, 0}, {170, 0}, {0, 135}, {0, -120}, {165, 140}}) {
            EXPECT_EQ(run(kind, d[0], d[1]), shifted(centred, d[0], d[1])) << "genre " << kind << " décalage " << d[0] << "," << d[1];
        }
    }
}

TEST(CpuTileableTest, ProvisionalDabsWrapAndNeverPaintTheWorkspace) {
    for (int mode = 0; mode <= 3; ++mode) {
        Fixture f;
        f.cpu.setScreenSize(kW + 40, kH + 40);
        f.b.setTileableMode(mode);
        f.b.beginStroke(style());
        const float view[9] = {1.f, 0.f, 20.f, 0.f, 1.f, 20.f, 0.f, 0.f, 1.f};
        const auto screen = [&](int x, int y) {
            const std::size_t i = (static_cast<std::size_t>(y + 20) * (kW + 40) + static_cast<std::size_t>(x + 20)) * 4u;
            return std::array<int, 3>{f.cpu.screen()[i], f.cpu.screen()[i + 1], f.cpu.screen()[i + 2]};
        };
        f.b.present(view, CanvasRect{}, nullptr, 0);
        const auto workspace = screen(-3, 100);
        const auto paper = screen(kW - 3, 100);
        const Dab d{2.0f, 100.0f, 15.0f, 1.0f, 0.0f};
        f.b.present(view, CanvasRect{}, &d, 1);
        EXPECT_NE(screen(3, 100), paper);
        const bool wrapsX = mode == 1 || mode == 2;
        // Sur X raccordé, ce point est la copie voisine du bord droit ; sinon l'espace de travail reste intact.
        EXPECT_EQ(screen(-3, 100), wrapsX ? screen(kW - 3, 100) : workspace) << mode;
        EXPECT_EQ(screen(kW - 3, 100) != paper, wrapsX) << mode;
    }
}

// --- Clonage --------------------------------------------------------------------------------------------------------

TEST(CpuCloneTest, ProvidedTilesReplaceTheActiveLayerForEveryLayerChoice) {
    const Image source = pattern(9);
    for (const int layerId : {-1, 0, 4}) {
        Fixture f;
        f.b.setCloneSource(30.0f, 20.0f, layerId, true);
        uploadClone(f.b, source);
        // Tampon dur et opaque : copie exacte, à cheval sur les tuiles de destination (x = 256) et de source.
        f.stroke(style(1.0f, 1.0f), {Dab{250.0f, 240.0f, 14.0f, 1.0f, 0.0f}});
        for (const auto& d : {std::array<int, 2>{0, 0}, {-10, 0}, {9, 0}, {0, 11}, {0, -11}}) {
            for (std::size_t c = 0; c < 4u; ++c) {
                EXPECT_EQ(f.cpu.active()[at(250 + d[0], 240 + d[1]) + c], source[at(30 + d[0], 20 + d[1]) + c]);
            }
        }
    }
}

TEST(CpuCloneTest, MissingAndNullTilesAreTransparentAndClearRestoresTheActiveSnapshot) {
    Fixture f;
    const Image base = pattern(2);
    uploadActive(f.b, base);
    const std::vector<Dab> dab{Dab{80.0f, 80.0f, 12.0f, 1.0f, 0.0f}};
    f.b.setCloneSource(270.0f, 100.0f, 0, false);   // lit la tuile (1, 0)
    const std::vector<std::uint8_t> opaque(kTileBytes, 255);
    f.b.setCloneSourceTile(0, 0, opaque.data());
    f.stroke(style(1.0f, 1.0f), dab);
    EXPECT_EQ(f.cpu.active(), base) << "tuile jamais fournie";
    f.b.setCloneSourceTile(1, 0, opaque.data());
    f.b.setCloneSourceTile(1, 0, nullptr);
    f.stroke(style(1.0f, 1.0f), dab);
    EXPECT_EQ(f.cpu.active(), base) << "tuile vidée";
    // Hors toile : ignoré, sans écriture parasite.
    f.b.setCloneSourceTile(-1, 0, opaque.data());
    f.b.setCloneSourceTile(2, 0, opaque.data());
    f.b.setCloneSourceTile(0, 2, opaque.data());
    f.stroke(style(1.0f, 1.0f), dab);
    EXPECT_EQ(f.cpu.active(), base);
    // Sans tuiles : instantané du calque actif au début du trait.
    f.b.clearCloneSourceTiles();
    Image cleared = base;
    std::fill_n(cleared.begin() + static_cast<std::ptrdiff_t>(at(80, 80)), 4, std::uint8_t{0});
    uploadActive(f.b, cleared);
    f.stroke(style(1.0f, 1.0f), dab);
    for (std::size_t c = 0; c < 4u; ++c) {
        EXPECT_EQ(f.cpu.active()[at(80, 80) + c], base[at(270, 100) + c]);
    }
}

TEST(CpuCloneTest, SourceWaitsForACloningBrushAndKeepsItsAlignedOffset) {
    Fixture f;
    Fixture plain;
    f.b.setCloneSource(40.0f, 50.0f, 0, true);
    uploadClone(f.b, pattern(3));
    f.b.setCloneActiveBrush(false);
    f.stroke(style(), path(120.0f, 130.0f));
    plain.stroke(style(), path(120.0f, 130.0f));
    EXPECT_EQ(f.cpu.active(), plain.cpu.active());
    float x = 0.0f, y = 0.0f;
    EXPECT_FALSE(f.b.cloneOffset(x, y));   // une autre brosse ne fixe pas le décalage
    EXPECT_TRUE(f.b.hasCloneSource());

    f.b.setCloneActiveBrush(true);
    f.stroke(style(), path(100.0f, 130.0f));
    ASSERT_TRUE(f.b.cloneOffset(x, y));
    EXPECT_FLOAT_EQ(x, -60.0f);
    EXPECT_FLOAT_EQ(y, -80.0f);
    f.stroke(style(), path(200.0f, 200.0f));
    ASSERT_TRUE(f.b.cloneOffset(x, y));
    EXPECT_FLOAT_EQ(x, -60.0f);
    f.b.clearCloneSource();
    EXPECT_FALSE(f.b.hasCloneSource());
    EXPECT_FALSE(f.b.cloneOffset(x, y));
}

// L'écran montre pendant le trait ce que la fusion écrira : ni aplat pour le clonage, ni couleur de base pour la gigue.
TEST(CpuCloneTest, LiveDisplayEqualsTheCommittedStroke) {
    for (const bool clone : {false, true}) {
        Fixture f;
        uploadActive(f.b, pattern(4));
        BrushParams p{};
        p.hueJitter = clone ? 0.0f : 0.8f;
        f.b.setExtendedBrushDynamics(p, 1u);
        if (clone) {
            f.b.setCloneSource(60.0f, 60.0f, 0, true);
            uploadClone(f.b, pattern(8));
        }
        const auto dabs = path(120.0f, 130.0f);
        f.b.beginStroke(style(0.9f));
        f.b.stampWet(dabs.data(), static_cast<int>(dabs.size()));
        f.b.present(kIdentity, CanvasRect{}, nullptr, 0);
        const Image live = f.cpu.screen();
        f.b.commitWet(CanvasRect{0, 0, kW, kH});
        f.b.present(kIdentity, CanvasRect{}, nullptr, 0);
        EXPECT_EQ(f.cpu.screen(), live) << (clone ? "clonage" : "gigue");
    }
}

// --- Pointes image --------------------------------------------------------------------------------------------------

TEST(CpuBitmapTipTest, LargeTipsAreReducedByAveragingAndSmallOnesAreKept) {
    std::vector<std::uint8_t> big(512u * 300u);
    for (std::size_t i = 0; i < big.size(); ++i) {
        big[i] = (i % 2u == 0u) ? 200 : 100;   // colonnes alternées : la moyenne est uniforme
    }
    const pixel_math::BitmapTip reduced = pixel_math::makeBitmapTip(big.data(), 512, 300);
    EXPECT_EQ(reduced.w, 256);
    EXPECT_EQ(reduced.h, 256);
    EXPECT_EQ(reduced.alpha, std::vector<std::uint8_t>(256u * 256u, 150));
    const pixel_math::BitmapTip kept = pixel_math::makeBitmapTip(big.data(), 256, 8);
    EXPECT_EQ(kept.w, 256);
    EXPECT_EQ(kept.h, 8);
    EXPECT_TRUE(std::equal(kept.alpha.begin(), kept.alpha.end(), big.begin()));
    EXPECT_TRUE(pixel_math::makeBitmapTip(big.data(), 1025, 1).alpha.empty());
    EXPECT_TRUE(pixel_math::makeBitmapTip(nullptr, 8, 8).alpha.empty());

    Fixture f;
    EXPECT_FALSE(f.b.registerBitmapTip(-1, big.data(), 8, 8));
    EXPECT_FALSE(f.b.registerBitmapTip(1, big.data(), 1025, 1));
    EXPECT_TRUE(f.b.registerBitmapTip(1, big.data(), 512, 300));
}

// --- Voile hors sélection -------------------------------------------------------------------------------------------

TEST(CpuSelectionVeilTest, DarkensOutsideTheCoverageAndFollowsTheTransform) {
    Fixture f;
    f.b.present(kIdentity, CanvasRect{}, nullptr, 0);
    const Image paper = f.cpu.screen();
    std::vector<std::uint8_t> cov(static_cast<std::size_t>(kTile) * kTile, 0);
    for (int y = 100; y < 150; ++y) {
        for (int x = 100; x < 150; ++x) {
            cov[static_cast<std::size_t>(y) * kTile + static_cast<std::size_t>(x)] = x < 125 ? 255 : 128;
        }
    }
    f.b.setVeilTile(0, 0, cov.data());   // sans voile actif : ignoré
    f.b.setSelectionVeil(0.5f);
    f.b.setVeilTile(0, 0, cov.data());
    f.b.present(kIdentity, CanvasRect{}, nullptr, 0);
    const auto red = [&](int x, int y) { return static_cast<int>(f.cpu.screen()[at(x, y)]); };
    const int full = paper[at(10, 10)];
    EXPECT_EQ(red(110, 120), full);
    EXPECT_NEAR(red(140, 120), full * 0.75, 1.0);
    EXPECT_NEAR(red(50, 50), full * 0.5, 1.0);
    EXPECT_NEAR(red(280, 120), full * 0.5, 1.0);   // tuile jamais fournie

    const float move[6] = {1.f, 0.f, 0.f, 1.f, 120.f, 0.f};
    f.b.setVeilTransform(move);
    f.b.present(kIdentity, CanvasRect{}, nullptr, 0);
    EXPECT_EQ(red(230, 120), full);
    EXPECT_NEAR(red(110, 120), full * 0.5, 1.0);
    const float flat[6] = {0.f, 0.f, 0.f, 0.f, 0.f, 0.f};
    f.b.setVeilTransform(flat);
    f.b.present(kIdentity, CanvasRect{}, nullptr, 0);
    EXPECT_NEAR(red(110, 120), full * 0.5, 1.0);

    f.b.setVeilTransform(nullptr);
    f.b.setSelectionVeil(0.0f);
    f.b.present(kIdentity, CanvasRect{}, nullptr, 0);
    EXPECT_EQ(f.cpu.screen(), paper);
    EXPECT_TRUE(std::all_of(f.cpu.active().begin(), f.cpu.active().end(), [](std::uint8_t v) { return v == 0; }));
}

} // namespace
} // namespace esquisse
