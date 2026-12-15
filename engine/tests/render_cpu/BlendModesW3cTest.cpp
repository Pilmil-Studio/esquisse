// Évolution 19, étape 1 : les six modes de fusion W3C Compositing Level 1 ajoutés (Densité couleur +, Lumière crue,
// Différence, Exclusion, Saturation, Luminosité). La sortie de pixel_math::blendMode est comparée à une référence
// calculée ici en double précision avec les formules de specs/evolutions/19 §3.4, indépendamment de PixelMath.hpp.
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>

#include "core/RenderBackend.hpp"
#include "esquisse_engine.h"
#include "render_cpu/PixelMath.hpp"

namespace esquisse {
namespace {

static_assert(static_cast<int>(BlendMode::Color) == ES_BLEND_COLOR, "valeurs 0 à 10 inchangées");
static_assert(static_cast<int>(BlendMode::ColorBurn) == ES_BLEND_COLOR_BURN, "ColorBurn");
static_assert(static_cast<int>(BlendMode::HardLight) == ES_BLEND_HARD_LIGHT, "HardLight");
static_assert(static_cast<int>(BlendMode::Difference) == ES_BLEND_DIFFERENCE, "Difference");
static_assert(static_cast<int>(BlendMode::Exclusion) == ES_BLEND_EXCLUSION, "Exclusion");
static_assert(static_cast<int>(BlendMode::Saturation) == ES_BLEND_SATURATION, "Saturation");
static_assert(static_cast<int>(BlendMode::Luminosity) == ES_BLEND_LUMINOSITY, "Luminosity");
static_assert(ES_BLEND_PASS_THROUGH == 32 && ES_ERR_LIMIT == -7, "constantes de la section v7");

using Vec3 = std::array<double, 3>;

double lum(const Vec3& c) { return 0.299 * c[0] + 0.587 * c[1] + 0.114 * c[2]; }

Vec3 clipColor(Vec3 c) {
    const double l = lum(c);
    const double n = std::min({c[0], c[1], c[2]});
    const double x = std::max({c[0], c[1], c[2]});
    if (n < 0.0) {
        for (double& v : c) v = l + (v - l) * l / (l - n);
    }
    if (x > 1.0) {
        for (double& v : c) v = l + (v - l) * (1.0 - l) / (x - l);
    }
    return c;
}

Vec3 setLum(Vec3 c, double l) {
    const double d = l - lum(c);
    for (double& v : c) v += d;
    return clipColor(c);
}

double sat(const Vec3& c) { return std::max({c[0], c[1], c[2]}) - std::min({c[0], c[1], c[2]}); }

Vec3 setSat(Vec3 c, double s) {
    const double mn = std::min({c[0], c[1], c[2]});
    const double mx = std::max({c[0], c[1], c[2]});
    Vec3 out{0.0, 0.0, 0.0};
    if (mx > mn) {
        for (int i = 0; i < 3; ++i) out[i] = (c[i] - mn) * s / (mx - mn);
    }
    return out;
}

double multiply(double cb, double cs) { return cb * cs; }
double screen(double cb, double cs) { return cb + cs - cb * cs; }

// B(Cb, Cs) du mode demandé, couleurs non prémultipliées dans [0, 1].
Vec3 refB(BlendMode mode, const Vec3& cb, const Vec3& cs) {
    Vec3 b{};
    switch (mode) {
    case BlendMode::ColorBurn:
        for (int i = 0; i < 3; ++i) {
            if (cb[i] >= 1.0) b[i] = 1.0;
            else if (cs[i] <= 0.0) b[i] = 0.0;
            else b[i] = 1.0 - std::min(1.0, (1.0 - cb[i]) / cs[i]);
        }
        return b;
    case BlendMode::HardLight:
        for (int i = 0; i < 3; ++i) {
            b[i] = (cs[i] <= 0.5) ? multiply(cb[i], 2.0 * cs[i]) : screen(cb[i], 2.0 * cs[i] - 1.0);
        }
        return b;
    case BlendMode::Difference:
        for (int i = 0; i < 3; ++i) b[i] = std::fabs(cb[i] - cs[i]);
        return b;
    case BlendMode::Exclusion:
        for (int i = 0; i < 3; ++i) b[i] = cb[i] + cs[i] - 2.0 * cb[i] * cs[i];
        return b;
    case BlendMode::Saturation:
        return setLum(setSat(cb, sat(cs)), lum(cb));
    case BlendMode::Luminosity:
        return setLum(cb, lum(cs));
    default:
        return cs;
    }
}

// Résultat attendu (prémultiplié) pour dst et src prémultipliés 8 bits :
// co = as (1 - ab) Cs + ab (1 - as) Cb + as ab B(Cb, Cs), ao = as + ab - as ab.
// Cb et Cs sont les couleurs relues des octets prémultipliés (c'est tout ce que le document stocke).
std::array<double, 4> refBlend(BlendMode mode, const std::array<std::uint8_t, 4>& dst,
                               const std::array<std::uint8_t, 4>& src) {
    const double ab = dst[3] / 255.0;
    const double as = src[3] / 255.0;
    std::array<double, 4> out{};
    Vec3 cb{0.0, 0.0, 0.0};
    Vec3 cs{0.0, 0.0, 0.0};
    for (int i = 0; i < 3; ++i) {
        if (ab > 0.0) cb[i] = std::clamp((dst[i] / 255.0) / ab, 0.0, 1.0);
        if (as > 0.0) cs[i] = std::clamp((src[i] / 255.0) / as, 0.0, 1.0);
    }
    const Vec3 b = refB(mode, cb, cs);
    for (int i = 0; i < 3; ++i) {
        const double co = as * (1.0 - ab) * cs[i] + ab * (1.0 - as) * cb[i] + as * ab * b[i];
        out[i] = std::clamp(co, 0.0, 1.0) * 255.0;
    }
    out[3] = std::clamp(as + ab - as * ab, 0.0, 1.0) * 255.0;
    return out;
}

std::array<std::uint8_t, 4> premul(const std::array<int, 3>& c, int alpha) {
    auto p = [alpha](int v) { return static_cast<std::uint8_t>((v * alpha + 127) / 255); };
    return {p(c[0]), p(c[1]), p(c[2]), static_cast<std::uint8_t>(alpha)};
}

const std::array<std::array<int, 3>, 12> kPalette = {{
    {0, 0, 0},        // Cs = 0 (tous canaux)
    {255, 255, 255},  // Cb = 1 (tous canaux)
    {255, 0, 0},      // Cb = 1 et Cs = 0 selon le canal
    {0, 255, 0},
    {0, 0, 255},
    {128, 128, 128},  // gris moyen (Cs autour de 0,5 pour HardLight)
    {127, 127, 127},
    {200, 60, 30},
    {30, 160, 220},
    {255, 128, 0},
    {10, 10, 10},
    {90, 200, 140},
}};
constexpr std::array<int, 5> kAlphas = {0, 1, 96, 200, 255};

constexpr BlendMode kNewModes[] = {BlendMode::ColorBurn,  BlendMode::HardLight,  BlendMode::Difference,
                                   BlendMode::Exclusion,  BlendMode::Saturation, BlendMode::Luminosity};

const char* modeName(BlendMode m) {
    switch (m) {
    case BlendMode::ColorBurn: return "ColorBurn";
    case BlendMode::HardLight: return "HardLight";
    case BlendMode::Difference: return "Difference";
    case BlendMode::Exclusion: return "Exclusion";
    case BlendMode::Saturation: return "Saturation";
    case BlendMode::Luminosity: return "Luminosity";
    default: return "?";
    }
}

} // namespace

// Grille complète (Cb, Cs, alpha_b, alpha_s) : tolérance de 1 niveau par canal, alpha compris.
TEST(BlendModesW3cTest, SixNewModesMatchFloatReferenceOnGrid) {
    for (const BlendMode mode : kNewModes) {
        int worst = 0;
        for (const auto& cbRgb : kPalette) {
            for (const int ab : kAlphas) {
                for (const auto& csRgb : kPalette) {
                    for (const int as : kAlphas) {
                        const auto dst0 = premul(cbRgb, ab);
                        const auto src = premul(csRgb, as);
                        auto dst = dst0;
                        pixel_math::blendMode(mode, dst.data(), src[0], src[1], src[2], src[3]);
                        const auto ref = refBlend(mode, dst0, src);
                        for (int c = 0; c < 4; ++c) {
                            const int diff = std::abs(static_cast<int>(dst[static_cast<std::size_t>(c)]) -
                                                      static_cast<int>(std::lround(ref[static_cast<std::size_t>(c)])));
                            worst = std::max(worst, diff);
                            EXPECT_LE(diff, 1)
                                << modeName(mode) << " canal " << c << " Cb=(" << cbRgb[0] << "," << cbRgb[1] << ","
                                << cbRgb[2] << ") ab=" << ab << " Cs=(" << csRgb[0] << "," << csRgb[1] << ","
                                << csRgb[2] << ") as=" << as << " obtenu=" << static_cast<int>(dst[static_cast<std::size_t>(c)])
                                << " attendu=" << ref[static_cast<std::size_t>(c)];
                        }
                    }
                }
            }
        }
        EXPECT_LE(worst, 1) << modeName(mode);
    }
}

// Balayage fin des niveaux de gris opaques : couvre les deux branches de HardLight (Cs de part et d'autre de 0,5)
// et la pente de ColorBurn.
TEST(BlendModesW3cTest, SeparableModesOnOpaqueGrayRamp) {
    for (const BlendMode mode : {BlendMode::ColorBurn, BlendMode::HardLight, BlendMode::Difference,
                                 BlendMode::Exclusion}) {
        for (int cb = 0; cb < 256; cb += 5) {
            for (int cs = 0; cs < 256; cs += 5) {
                const std::array<std::uint8_t, 4> dst0 = {static_cast<std::uint8_t>(cb), static_cast<std::uint8_t>(cb),
                                                          static_cast<std::uint8_t>(cb), 255};
                auto dst = dst0;
                const std::uint8_t s = static_cast<std::uint8_t>(cs);
                pixel_math::blendMode(mode, dst.data(), s, s, s, 255);
                const auto ref = refBlend(mode, dst0, {s, s, s, 255});
                for (int c = 0; c < 3; ++c) {
                    EXPECT_LE(std::abs(static_cast<int>(dst[static_cast<std::size_t>(c)]) -
                                       static_cast<int>(std::lround(ref[static_cast<std::size_t>(c)]))), 1)
                        << modeName(mode) << " Cb=" << cb << " Cs=" << cs;
                }
                EXPECT_EQ(dst[3], 255u);
            }
        }
    }
}

// Valeurs exactes calculées à la main (opaque sur opaque).
TEST(BlendModesW3cTest, HandComputedOpaqueValues) {
    auto run = [](BlendMode m, std::array<std::uint8_t, 4> dst, std::array<std::uint8_t, 4> src) {
        pixel_math::blendMode(m, dst.data(), src[0], src[1], src[2], src[3]);
        return dst;
    };
    using P = std::array<std::uint8_t, 4>;
    // ColorBurn : Cb = 1 donne 1 même pour Cs = 0 ; Cb < 1 avec Cs = 0 donne 0.
    EXPECT_EQ(run(BlendMode::ColorBurn, P{255, 255, 255, 255}, P{0, 0, 0, 255}), (P{255, 255, 255, 255}));
    EXPECT_EQ(run(BlendMode::ColorBurn, P{128, 128, 128, 255}, P{0, 0, 0, 255}), (P{0, 0, 0, 255}));
    // ColorBurn : Cs = 1 laisse Cb (1 - min(1, 1 - Cb) = Cb).
    EXPECT_EQ(run(BlendMode::ColorBurn, P{100, 150, 200, 255}, P{255, 255, 255, 255}), (P{100, 150, 200, 255}));
    // HardLight : Cs = 0 -> 0, Cs = 1 -> 1.
    EXPECT_EQ(run(BlendMode::HardLight, P{90, 120, 200, 255}, P{0, 0, 0, 255}), (P{0, 0, 0, 255}));
    EXPECT_EQ(run(BlendMode::HardLight, P{90, 120, 200, 255}, P{255, 255, 255, 255}), (P{255, 255, 255, 255}));
    // Différence : |200 - 50| = 150 ; blanc sur noir = blanc ; identique = noir.
    EXPECT_EQ(run(BlendMode::Difference, P{200, 200, 200, 255}, P{50, 50, 50, 255}), (P{150, 150, 150, 255}));
    EXPECT_EQ(run(BlendMode::Difference, P{0, 0, 0, 255}, P{255, 255, 255, 255}), (P{255, 255, 255, 255}));
    EXPECT_EQ(run(BlendMode::Difference, P{77, 88, 99, 255}, P{77, 88, 99, 255}), (P{0, 0, 0, 255}));
    // Exclusion : Cb + Cs - 2 Cb Cs, blanc sur blanc = noir, noir = neutre.
    EXPECT_EQ(run(BlendMode::Exclusion, P{255, 255, 255, 255}, P{255, 255, 255, 255}), (P{0, 0, 0, 255}));
    EXPECT_EQ(run(BlendMode::Exclusion, P{12, 34, 56, 255}, P{0, 0, 0, 255}), (P{12, 34, 56, 255}));
    // Saturation : une source grise (Sat = 0) désature le dessous à sa luminance (0,299 * 255 = 76,2).
    EXPECT_EQ(run(BlendMode::Saturation, P{255, 0, 0, 255}, P{128, 128, 128, 255}), (P{76, 76, 76, 255}));
    // Luminosité : un blanc sur du rouge écrête (SetLum + ClipColor) vers le blanc.
    EXPECT_EQ(run(BlendMode::Luminosity, P{255, 0, 0, 255}, P{255, 255, 255, 255}), (P{255, 255, 255, 255}));
    // Luminosité : une source grise sur un dessous gris donne la luminance de la source.
    EXPECT_EQ(run(BlendMode::Luminosity, P{40, 40, 40, 255}, P{200, 200, 200, 255}), (P{200, 200, 200, 255}));
}

// Cas limites d'alpha : source transparente = dessous inchangé ; dessous transparent = source telle quelle.
TEST(BlendModesW3cTest, AlphaZeroEdges) {
    for (const BlendMode mode : kNewModes) {
        std::array<std::uint8_t, 4> dst = {40, 80, 120, 200};
        const auto before = dst;
        pixel_math::blendMode(mode, dst.data(), 0, 0, 0, 0);
        EXPECT_EQ(dst, before) << modeName(mode);

        std::array<std::uint8_t, 4> empty = {0, 0, 0, 0};
        pixel_math::blendMode(mode, empty.data(), 30, 60, 90, 120);
        EXPECT_EQ(empty, (std::array<std::uint8_t, 4>{30, 60, 90, 120})) << modeName(mode);
    }
}

} // namespace esquisse
