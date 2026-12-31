#include "ParityCatalogue.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>

#include <stdlib.h>
#include <unistd.h>

#include "esquisse_engine.h"
#include "tiles/TileConstants.hpp"

namespace esquisse::parity {
namespace {

constexpr int kTile = static_cast<int>(kTileWidth);
constexpr float kIdentity[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};

// Toile des scènes : deux tuiles dans chaque sens, la seconde découpée au bord.
constexpr int kW = 320;
constexpr int kH = 288;

// --- Seuils. Zéro par défaut : toute autre valeur porte son motif. ----------------------------------------------------

constexpr Seuil kExact{};
constexpr Seuil kUn{1, "une opération : le CPU arrondit à l'octet à chaque étape, le GPU seulement à l'écriture"};
constexpr Seuil kDeux{2, "deux quantifications RGBA8 (trait ou fusion, puis affichage sur le papier)"};
constexpr Seuil kTrois{3, "trois quantifications arrondies chacune à part (tampons, fusion, papier)"};
constexpr Seuil kEcretage{5, "écrêtage : alpha de base, opacité puis fusion arrondis l'un après l'autre par le CPU, "
                             "et Incrustation double l'écart"};
constexpr Seuil kReglage{5, "le réglage (teinte, contraste, balance) amplifie un écart d'un niveau du calque"};
constexpr Seuil kGroupes{4, "groupes imbriqués : une quantification RGBA8 de plus par niveau, puis le papier"};

constexpr Seuil connue(Seuil seuil, const char* cause, Borne gles, Borne metal) {
    return Seuil{seuil.max, seuil.motif, cause, gles, metal};
}
constexpr Borne kNon{};

constexpr const char* kMasqueHumide =
    "accumulation du masque humide : R16F (demi-flottant) sur GPU, entier 16 bits sur CPU ; au bord d'un tampon répété "
    "des centaines de fois, l'alpha diffère";
constexpr const char* kGiguePigment =
    "le CPU accumule la couleur de gigue en 8 bits par tampon, le GPU en flottant ; le pigment amplifie l'écart";
constexpr const char* kCumul =
    "cumul d'arrondis : le CPU arrondit source × opacité avant la fusion, puis Teinte, Incrustation et Différence "
    "amplifient l'écart sur les pixels peu couverts";
constexpr const char* kPigment =
    "mélange pigmentaire : la couleur du dessous pèse autant quel que soit son alpha ; sur une frange d'alpha 1/255, "
    "un niveau d'arrondi change toute la teinte (défaut présent aussi dans le rendu CPU)";
constexpr const char* kRaccord =
    "Metal : stampDirect ignore le mode raccordable, l'estompe ne se replie pas d'un bord à l'autre";
constexpr const char* kModeActif =
    "moteur : needsFinalMode ignore le mode de fusion du calque actif, affiché en Normal alors que l'export applique "
    "Produit";

// --- Contenus fabriqués ----------------------------------------------------------------------------------------------

std::uint8_t mul255(int v, int a) { return static_cast<std::uint8_t>((v * a + 127) / 255); }

// Tuile RGBA prémultipliée dont chaque zone est reconnaissable ; `seed` change les teintes.
std::vector<std::uint8_t> patternTile(int tx, int ty, int seed, int minAlpha = 0) {
    std::vector<std::uint8_t> t(kTileBytes);
    for (int y = 0; y < kTile; ++y) {
        for (int x = 0; x < kTile; ++x) {
            const int cx = tx * kTile + x;
            const int cy = ty * kTile + y;
            const int a = minAlpha + (cx * 3 + cy * 5 + seed * 71) % (256 - minAlpha);
            std::uint8_t* p = &t[(static_cast<std::size_t>(y) * kTileWidth + static_cast<std::size_t>(x)) * 4u];
            p[0] = mul255((cx + seed * 40) % 256, a);
            p[1] = mul255((cy * 2 + seed * 90) % 256, a);
            p[2] = mul255(((cx ^ cy) + seed * 20) % 256, a);
            p[3] = static_cast<std::uint8_t>(a);
        }
    }
    return t;
}

// Couverture : bande pleine, bande vide, puis dégradé.
std::vector<std::uint8_t> coverageTile(int tx, int ty) {
    std::vector<std::uint8_t> c(kTilePixels);
    for (int y = 0; y < kTile; ++y) {
        for (int x = 0; x < kTile; ++x) {
            const int cx = tx * kTile + x;
            const int cy = ty * kTile + y;
            int v = (cx * 2 + cy) % 256;
            if (cx >= 60 && cx < 140) v = 255;
            if (cx >= 140 && cx < 180) v = 0;
            c[static_cast<std::size_t>(y) * kTileWidth + static_cast<std::size_t>(x)] = static_cast<std::uint8_t>(v);
        }
    }
    return c;
}

// Pointe sans symétrie : une erreur d'axe, d'orientation ou de demi-texel se voit.
std::vector<std::uint8_t> bitmapTip(int w, int h) {
    std::vector<std::uint8_t> a(static_cast<std::size_t>(w) * static_cast<std::size_t>(h));
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const int u = x * 255 / std::max(1, w - 1);
            const int v = y * 255 / std::max(1, h - 1);
            a[static_cast<std::size_t>(y * w + x)] = static_cast<std::uint8_t>((u * 3 + v * v / 64) % 256);
        }
    }
    return a;
}

std::vector<Dab> path(int n, float x0, float y0, float dx, float dy, float radius, float flow = 0.6f,
                      float aspect = 1.0f, std::uint8_t shape = 0) {
    std::vector<Dab> out;
    for (int i = 0; i < n; ++i) {
        const float t = static_cast<float>(i);
        Dab d{x0 + dx * t, y0 + dy * t + static_cast<float>((i * 5) % 11) - 5.0f, radius, flow, 0.35f * t, aspect, shape,
              {}};
        d.colourJitter[0] = static_cast<std::uint8_t>(static_cast<std::int8_t>((i * 47) % 255 - 127));
        d.colourJitter[1] = static_cast<std::uint8_t>(static_cast<std::int8_t>((i * 91) % 255 - 127));
        d.colourJitter[2] = static_cast<std::uint8_t>(static_cast<std::int8_t>((i * 13) % 255 - 127));
        out.push_back(d);
    }
    return out;
}

StrokeStyle style(std::uint32_t rgba = 0xFF2060C0u, float opacity = 0.9f, float hardness = 0.6f) {
    StrokeStyle s{};
    s.rgba = rgba;
    s.opacity = opacity;
    s.hardness = hardness;
    return s;
}

// --- Contexte d'une scène --------------------------------------------------------------------------------------------

#define PARITY_CHECK(ctx, expr) (ctx).check((expr), #expr, __LINE__)

class Ctx {
public:
    Ctx(Target& target, Run& run) : target_(target), run_(run) {}

    Target& target() { return target_; }
    RenderBackend& r() { return target_.backend(); }
    int width() const { return w_; }
    int height() const { return h_; }
    int tilesX() const { return (w_ + kTile - 1) / kTile; }
    int tilesY() const { return (h_ + kTile - 1) / kTile; }

    bool check(bool ok, const char* what, int line) {
        if (!ok) {
            run_.errors.push_back("ligne " + std::to_string(line) + " : " + what);
        }
        return ok;
    }

    // Scènes qui pilotent le rendu directement (les scènes de moteur passent par es_gl_init).
    bool open(int w = kW, int h = kH) {
        w_ = w;
        h_ = h;
        if (!PARITY_CHECK(*this, r().init(w, h)) || !PARITY_CHECK(*this, target_.setSurface(w, h))) {
            return false;
        }
        PresentOptions o{};
        o.paperGrain = 0.0f;
        r().setPresentOptions(o);
        return true;
    }

    void fillActive(int seed, int minAlpha = 0) {
        for (int ty = 0; ty < tilesY(); ++ty) {
            for (int tx = 0; tx < tilesX(); ++tx) {
                const auto tile = patternTile(tx, ty, seed, minAlpha);
                r().uploadActiveTile(tx, ty, tile.data());
            }
        }
    }
    void clearActive() {
        for (int ty = 0; ty < tilesY(); ++ty) {
            for (int tx = 0; tx < tilesX(); ++tx) {
                r().uploadActiveTile(tx, ty, nullptr);
            }
        }
    }
    void composite(RenderBackend::Composite which, int seed, float opacity = 1.0f, BlendMode mode = BlendMode::Normal,
                   const int clipSeed = -1) {
        for (int ty = 0; ty < tilesY(); ++ty) {
            for (int tx = 0; tx < tilesX(); ++tx) {
                const auto tile = patternTile(tx, ty, seed);
                const auto clip = clipSeed >= 0 ? patternTile(tx, ty, clipSeed) : std::vector<std::uint8_t>();
                r().compositeTile(which, tx, ty, tile.data(), opacity, mode, clip.empty() ? nullptr : clip.data());
            }
        }
    }
    void rebuild(RenderBackend::Composite which, int seed, float opacity = 1.0f) {
        r().beginComposite(which);
        composite(which, seed, opacity);
        r().endComposite(which);
    }
    void stroke(const StrokeStyle& s, const std::vector<Dab>& dabs) {
        r().beginStroke(s);
        r().stampWet(dabs.data(), static_cast<int>(dabs.size()));
        r().commitWet(CanvasRect{0, 0, w_, h_});
    }

    // Calque actif relu tuile par tuile, rassemblé à la taille de la toile.
    void active(const std::string& label) {
        std::vector<std::uint8_t> out(static_cast<std::size_t>(w_) * static_cast<std::size_t>(h_) * 4u, 0);
        std::vector<std::uint8_t> tile(kTileBytes, 0);
        for (int ty = 0; ty < tilesY(); ++ty) {
            for (int tx = 0; tx < tilesX(); ++tx) {
                const ReadbackTicket ticket = r().requestReadback(tx, ty);
                r().flushReadbacks();
                bool read = false;
                // Le rendu CPU peut simuler une latence de relecture.
                for (int i = 0; i < 16 && !read; ++i) {
                    read = r().pollReadback(ticket, tile.data());
                }
                PARITY_CHECK(*this, read);
                const int rows = std::min(kTile, h_ - ty * kTile);
                const int cols = std::min(kTile, w_ - tx * kTile);
                for (int y = 0; y < rows; ++y) {
                    std::memcpy(&out[(static_cast<std::size_t>(ty * kTile + y) * static_cast<std::size_t>(w_) +
                                      static_cast<std::size_t>(tx * kTile)) * 4u],
                                &tile[static_cast<std::size_t>(y) * kTileWidth * 4u], static_cast<std::size_t>(cols) * 4u);
                }
            }
        }
        add(label, std::move(out));
    }

    void screen(const std::string& label, const float* view = kIdentity, CanvasRect dirty = {},
                const Dab* provisional = nullptr, int n = 0) {
        target_.bindSurface();
        r().present(view, dirty, provisional, n);
        std::vector<std::uint8_t> surface = target_.readSurface();
        if (dirty.empty() || surface.size() != static_cast<std::size_t>(w_) * static_cast<std::size_t>(h_) * 4u) {
            add(label, std::move(surface));
            return;
        }
        // Présent partiel : seul le rectangle demandé est contractuel, un rendu peut en recomposer davantage.
        std::vector<std::uint8_t> inside;
        for (int y = dirty.y0; y < dirty.y1; ++y) {
            const auto row = surface.begin() + static_cast<std::ptrdiff_t>((y * w_ + dirty.x0) * 4);
            inside.insert(inside.end(), row, row + static_cast<std::ptrdiff_t>((dirty.x1 - dirty.x0) * 4));
        }
        run_.captures.push_back(Capture{label, dirty.x1 - dirty.x0, dirty.y1 - dirty.y0, std::move(inside), {}});
    }

    void add(const std::string& label, std::vector<std::uint8_t> rgba) {
        run_.captures.push_back(Capture{label, w_, h_, std::move(rgba), {}});
    }

    void setSize(int w, int h) {
        w_ = w;
        h_ = h;
    }

private:
    Target& target_;
    Run& run_;
    int w_ = 0;
    int h_ = 0;
};

// Un document ouvert dans un moteur qui dessine sur le rendu de la scène, par l'API C.
class Doc {
public:
    explicit Doc(Ctx& c, int w = kW, int h = kH) : c_(c) {
        c_.setSize(w, h);
        std::string pattern = (std::filesystem::temp_directory_path() / "esq_parite_XXXXXX").string();
        const char* dir = ::mkdtemp(pattern.data());
        PARITY_CHECK(c_, dir != nullptr);
        dir_ = dir != nullptr ? dir : "";
        es_config cfg{};
        cfg.budget_bytes = 48u * 1024u * 1024u;
        cfg.canvas_w = static_cast<std::uint32_t>(w);
        cfg.canvas_h = static_cast<std::uint32_t>(h);
        cfg.dp_per_px = 1.5f;
        e = es_engine_create(&cfg, static_cast<void*>(&c_.r()));
        PARITY_CHECK(c_, e != nullptr);
        PARITY_CHECK(c_, es_doc_open(e, dir_.c_str()) == ES_OK);
        PARITY_CHECK(c_, es_gl_init(e) == ES_OK);
        PARITY_CHECK(c_, c_.target().setSurface(w, h));
        PARITY_CHECK(c_, es_set_present_options(e, 0xFFF7F4EEu, 0.0f, 0, ES_GRID_NONE, 0.0f, 0u) == ES_OK);
    }
    ~Doc() {
        if (e != nullptr) {
            es_doc_close(e);
            es_gl_release(e);
            es_engine_destroy(e);
        }
        std::error_code ignored;
        std::filesystem::remove_all(dir_, ignored);
    }
    Doc(const Doc&) = delete;
    Doc& operator=(const Doc&) = delete;

    static es_raw_sample sample(float x, float y, double t) { return es_raw_sample{x, y, t, 0.8f, -1.0f, 0.0f, 0.0f}; }

    // Trait diagonal laissé en cours.
    void begin(int brush, float radius, std::uint32_t color, float x, float y, float wetPickup = -1.0f) {
        const es_raw_sample first = sample(x, y, 0.0);
        // Grain ancré au trait coupé : le rendu CPU de référence l'ignore par contrat (StrokeStyle::grainStrength).
        const es_brush_overrides noGrain{0.0f, -1.0f, -1.0f, -1, -1, -1.0f, -1.0f, -1.0f, -1, -1.0f};
        const int started =
            wetPickup < 0.0f
                ? es_stroke_begin_custom(e, brush, radius, color, 0.9f, 9u, kIdentity, &first, &noGrain)
                : es_stroke_begin_wet(e, brush, radius, color, 0.9f, 9u, kIdentity, &first, &noGrain, wetPickup);
        PARITY_CHECK(c_, started == ES_OK);
        std::vector<es_raw_sample> points;
        for (int i = 1; i <= 20; ++i) {
            points.push_back(sample(x + 11.0f * static_cast<float>(i), y + 2.0f * static_cast<float>(i), i * 12.0));
        }
        PARITY_CHECK(c_, es_stroke_add(e, points.data(), 20) == ES_OK);
    }
    void end() { PARITY_CHECK(c_, es_stroke_end(e) == ES_OK); }
    void draw(int brush, float radius, std::uint32_t color, float x, float y, float wetPickup = -1.0f) {
        begin(brush, radius, color, x, y, wetPickup);
        end();
    }

    int layer(int index) {
        const int id = es_layer_add(e, index);
        PARITY_CHECK(c_, id > 0);
        PARITY_CHECK(c_, es_layer_set_active(e, id) == ES_OK);
        return id;
    }
    void props(int id, float opacity, int mode, bool clip = false) {
        PARITY_CHECK(c_, es_layer_set_props(e, id, opacity, mode, 1, 0, clip ? 1 : 0) == ES_OK);
    }
    void lasso(float x0, float y0, float x1, float y1, int mode = 0) {
        const float xy[8] = {x0, y0, x1, y0 + 12.0f, x1 - 20.0f, y1, x0 + 7.0f, y1 - 9.0f};
        PARITY_CHECK(c_, es_selection_lasso(e, xy, 4, mode) == ES_OK);
    }

    // Affichage du moteur.
    void screen(const std::string& label) {
        c_.target().bindSurface();
        es_render_full(e, kIdentity);
        c_.add(label, c_.target().readSurface());
    }
    // Document composé : la référence est l'export CPU (exact avec des groupes, que le rendu CPU n'isole pas à l'écran),
    // le GPU montre son affichage.
    void document(const std::string& label) {
        if (!c_.target().reference()) {
            screen(label);
            return;
        }
        std::vector<std::uint8_t> out(static_cast<std::size_t>(c_.width()) * static_cast<std::size_t>(c_.height()) * 4u);
        PARITY_CHECK(c_, es_export_band(e, 1.0f, 0, c_.height(), out.data()) == ES_OK);
        c_.add(label, std::move(out));
    }

    es_engine* e = nullptr;

private:
    Ctx& c_;
    std::string dir_;
};

es_adjust_v2 identityAdjust() {
    es_adjust_v2 a{};
    a.struct_size = sizeof(a);
    for (int i = 0; i < 256; ++i) {
        a.curves_luma[i] = a.curves_r[i] = a.curves_g[i] = a.curves_b[i] = static_cast<std::uint8_t>(i);
    }
    return a;
}

// --- Scènes ----------------------------------------------------------------------------------------------------------

// Grille couleur × alpha de la source sur couleur × alpha du dessous, pour chaque mode, pré-fusionné puis en mode final.
void blendModes(Ctx& c) {
    if (!c.open(120, 120)) return;
    const int palette[12][3] = {{0, 0, 0},       {255, 255, 255}, {255, 0, 0},   {0, 255, 0},
                                {0, 0, 255},     {128, 128, 128}, {127, 127, 127}, {200, 60, 30},
                                {30, 160, 220},  {255, 128, 0},   {10, 10, 10},  {90, 200, 140}};
    const int alphas[5] = {0, 1, 96, 200, 255};
    std::vector<std::uint8_t> base(kTileBytes, 0), top(kTileBytes, 0);
    for (int y = 0; y < 120; ++y) {
        for (int x = 0; x < 120; ++x) {
            const int* cs = palette[x / 10];
            const int* cb = palette[y / 10];
            const int as = alphas[(x / 2) % 5];
            const int ab = alphas[(y / 2) % 5];
            const std::size_t i = (static_cast<std::size_t>(y) * kTileWidth + static_cast<std::size_t>(x)) * 4u;
            for (std::size_t k = 0; k < 3; ++k) {
                top[i + k] = mul255(cs[k], as);
                base[i + k] = mul255(cb[k], ab);
            }
            top[i + 3] = static_cast<std::uint8_t>(as);
            base[i + 3] = static_cast<std::uint8_t>(ab);
        }
    }
    using Composite = RenderBackend::Composite;
    for (int m = 0; m <= static_cast<int>(BlendMode::Luminosity); ++m) {
        const BlendMode mode = static_cast<BlendMode>(m);
        for (const bool final : {false, true}) {
            c.r().beginComposite(Composite::Above);
            c.r().endComposite(Composite::Above);
            c.r().beginComposite(Composite::Below);
            c.r().compositeTile(Composite::Below, 0, 0, base.data(), 1.0f, BlendMode::Normal, nullptr);
            if (!final) {
                c.r().compositeTile(Composite::Below, 0, 0, top.data(), 1.0f, mode, nullptr);
            }
            c.r().endComposite(Composite::Below);
            c.r().setFinalMode(final);
            if (final) {
                c.r().finalTileBegin(0, 0);
                c.r().finalTileApply(top.data(), 1.0f, mode, nullptr);
                c.r().finalTileEnd();
            }
            c.screen("mode " + std::to_string(m) + (final ? " final" : " dessous"));
            c.r().setFinalMode(false);
        }
    }
}

// Piles de calques à opacité partielle sous et sur le calque actif.
void layerStack(Ctx& c) {
    if (!c.open()) return;
    using Composite = RenderBackend::Composite;
    // Témoin au seuil strict : un seul calque Normal au-dessus, sans cumul.
    c.fillActive(5);
    c.screen("calque actif seul");
    c.r().beginComposite(Composite::Above);
    c.composite(Composite::Above, 6, 0.6f);
    c.r().endComposite(Composite::Above);
    c.screen("un calque au-dessus");
    c.r().beginComposite(Composite::Above);
    c.r().endComposite(Composite::Above);
    c.r().beginComposite(Composite::Below);
    c.composite(Composite::Below, 1);
    c.composite(Composite::Below, 2, 0.7f, BlendMode::Multiply);
    c.composite(Composite::Below, 3, 0.45f, BlendMode::SoftLight);
    c.composite(Composite::Below, 4, 0.33f, BlendMode::Hue);
    c.r().endComposite(Composite::Below);
    c.fillActive(5);
    c.screen("sans les calques du dessus");
    c.r().setActiveOpacity(0.75f);
    c.r().beginComposite(Composite::Above);
    c.composite(Composite::Above, 6, 0.6f);
    c.composite(Composite::Above, 7, 0.2f);
    c.r().endComposite(Composite::Above);
    c.screen("pile pré-fusionnée");
    c.r().setFinalMode(true);
    for (int ty = 0; ty < c.tilesY(); ++ty) {
        for (int tx = 0; tx < c.tilesX(); ++tx) {
            c.r().finalTileBegin(tx, ty);
            c.r().finalTileApply(patternTile(tx, ty, 8).data(), 0.7f, BlendMode::Overlay, nullptr);
            c.r().finalTileApply(patternTile(tx, ty, 9).data(), 0.4f, BlendMode::Screen, nullptr);
            c.r().finalTileApply(patternTile(tx, ty, 10).data(), 1.0f, BlendMode::Difference, nullptr);
            c.r().finalTileEnd();
        }
    }
    c.screen("mode final à trois calques");
}

void strokeStyles(Ctx& c) {
    if (!c.open()) return;
    const auto dabs = path(24, 40.0f, 60.0f, 11.0f, 9.0f, 22.0f, 0.6f, 0.6f);
    struct Variant {
        const char* name;
        StrokeStyle s;
    };
    std::vector<Variant> variants;
    variants.push_back({"normal", style(0xFF2060C0u, 0.75f)});
    variants.push_back({"gomme", style()});
    variants.back().s.erase = true;
    variants.push_back({"pigment", style(0xFFE0C020u, 0.8f)});
    variants.back().s.pigment = true;
    variants.push_back({"verrou alpha", style(0xFFC03060u, 0.9f)});
    variants.back().s.alphaLock = true;
    variants.push_back({"pointe molle", style(0xFF108040u, 1.0f, 0.0f)});
    variants.push_back({"pointe dure", style(0xFF108040u, 1.0f, 1.0f)});
    variants.push_back({"gouache", style(0xFF803010u, 0.9f)});
    variants.back().s.mixRatio = 0.3f;
    variants.push_back({"grain de toile", style(0xFF102030u, 1.0f, 1.0f)});
    variants.back().s.grainStrength = 0.85f;
    variants.back().s.grainAnchor = GrainAnchor::Canvas;

    c.rebuild(RenderBackend::Composite::Below, 11);
    c.fillActive(3);
    c.active("calque initial");
    c.screen("écran initial");
    for (const Variant& v : variants) {
        c.fillActive(3);
        c.r().beginStroke(v.s);
        c.r().stampWet(dabs.data(), static_cast<int>(dabs.size()));
        c.screen(std::string(v.name) + ", trait en cours");
        c.r().commitWet(CanvasRect{0, 0, kW, kH});
        c.active(std::string(v.name) + ", fusionné");
        c.screen(std::string(v.name) + ", après fusion");
    }
    // Présent partiel : le reste de la surface vient de l'image précédente.
    c.fillActive(3);
    c.r().beginStroke(variants.front().s);
    c.screen("avant le présent partiel");
    c.r().stampWet(dabs.data(), static_cast<int>(dabs.size()));
    c.screen("présent partiel", kIdentity, CanvasRect{100, 100, 200, 180});
    c.screen("sans tampons provisoires");
    // Tampons provisoires : à l'écran seulement.
    const auto tip = path(5, 200.0f, 40.0f, 9.0f, 4.0f, 14.0f);
    c.screen("tampons provisoires", kIdentity, {}, tip.data(), static_cast<int>(tip.size()));
    c.r().clearWet(CanvasRect{0, 0, kW, kH});
    c.screen("trait annulé");
    c.active("trait annulé, calque intact");
}

void lowFlowStack(Ctx& c) {
    if (!c.open(256, 256)) return;
    c.clearActive();
    c.active("calque vide");
    // Témoin au seuil strict : un seul tampon, sans accumulation.
    const Dab single{128.3f, 127.6f, 60.0f, 0.3f};
    c.stroke(style(0xFF000000u, 1.0f, 0.3f), {single});
    c.active("un tampon à flux 30 %");
    for (const float flow : {0.02f, 0.05f, 0.3f}) {
        c.clearActive();
        const std::vector<Dab> dabs(500, Dab{128.3f, 127.6f, 60.0f, flow});
        c.stroke(style(0xFF000000u, 1.0f, 0.3f), dabs);
        c.active("500 tampons à flux " + std::to_string(static_cast<int>(flow * 100.0f)) + " %");
    }
}

void brushDynamics(Ctx& c) {
    if (!c.open()) return;
    auto run = [&c](const std::string& name, const StrokeStyle& s, const std::vector<Dab>& dabs) {
        c.fillActive(2);
        c.r().beginStroke(s);
        c.r().stampWet(dabs.data(), static_cast<int>(dabs.size()));
        c.screen(name + ", trait en cours");
        c.r().commitWet(CanvasRect{0, 0, kW, kH});
        c.active(name);
    };
    c.fillActive(2);
    c.active("calque initial");
    for (std::uint8_t shape = 0; shape < 4; ++shape) {
        run("forme " + std::to_string(shape), style(), path(20, 30.0f, 80.0f, 13.0f, 7.0f, 24.0f, 0.7f, 0.45f, shape));
    }

    BrushParams jitter{};
    jitter.hueJitter = 0.5f;
    jitter.satJitter = 0.4f;
    jitter.lightJitter = 0.35f;
    jitter.opacityJitter = 0.45f;
    for (const bool pigment : {false, true}) {
        StrokeStyle plain = style(0xFFCC4422u, 0.85f, 0.55f);
        plain.pigment = pigment;
        c.r().setExtendedBrushDynamics(BrushParams{}, 0u);
        run(pigment ? "sans gigue, pigment" : "sans gigue", plain, path(30, 30.0f, 90.0f, 9.0f, 4.0f, 14.0f));
        c.r().setExtendedBrushDynamics(jitter, 424242u);
        StrokeStyle s = style(0xFFCC4422u, 0.85f, 0.55f);
        s.pigment = pigment;
        run(pigment ? "gigue de couleur, pigment" : "gigue de couleur", s, path(30, 30.0f, 90.0f, 9.0f, 4.0f, 14.0f));
    }

    BrushParams dual{};
    dual.contourNoise = 0.7f;
    dual.dualTipShape = static_cast<std::int32_t>(TipShape::DryBrush);
    dual.dualTipScale = 0.85f;
    dual.dualTipStrength = 0.6f;
    c.r().setExtendedBrushDynamics(BrushParams{}, 0u);
    run("pointe simple", style(0xFF7030A0u), path(24, 40.0f, 60.0f, 11.0f, 9.0f, 22.0f));
    c.r().setExtendedBrushDynamics(dual, 0xCAFE1234u);
    run("double brosse et bruit de contour", style(0xFF7030A0u), path(24, 40.0f, 60.0f, 11.0f, 9.0f, 22.0f));

    c.r().setExtendedBrushDynamics(BrushParams{}, 0u);
    run("pointe ronde", style(0xFF205090u, 0.9f, 0.8f), path(7, 50.0f, 120.0f, 34.0f, 0.0f, 28.0f, 0.75f, 0.65f));
    const int sizes[3][2] = {{64, 64}, {33, 21}, {512, 384}};
    for (int i = 0; i < 3; ++i) {
        const auto tip = bitmapTip(sizes[i][0], sizes[i][1]);
        PARITY_CHECK(c, c.r().registerBitmapTip(i + 1, tip.data(), sizes[i][0], sizes[i][1]));
        BrushParams p{};
        p.bitmapTipId = i + 1;
        c.r().setExtendedBrushDynamics(p, 11u);
        run("pointe bitmap " + std::to_string(sizes[i][0]) + "x" + std::to_string(sizes[i][1]),
            style(0xFF205090u, 0.9f, 0.8f), path(7, 50.0f, 120.0f, 34.0f, 0.0f, 28.0f, 0.75f, 0.65f));
    }
    c.r().setExtendedBrushDynamics(BrushParams{}, 0u);
    c.r().clearBitmapTips();
}

void selectionScene(Ctx& c) {
    if (!c.open()) return;
    c.fillActive(4);
    c.active("calque initial");
    c.stroke(style(0xFF2060C0u, 0.85f), path(24, 40.0f, 60.0f, 11.0f, 9.0f, 30.0f));
    c.active("trait sans sélection");
    c.r().setSelectionActive(true);
    for (const int ty : {0, 1}) {
        // La tuile (1, 1) n'est pas fournie : couverture 0.
        for (const int tx : {0, 1}) {
            if (tx == 1 && ty == 1) continue;
            const auto cov = coverageTile(tx, ty);
            c.r().setSelectionTile(tx, ty, cov.data());
        }
    }
    const auto dabs = path(24, 40.0f, 60.0f, 11.0f, 9.0f, 30.0f);
    for (const int variant : {0, 1, 2}) {
        const std::string name = variant == 0 ? "trait" : variant == 1 ? "gomme" : "pigment";
        StrokeStyle s = style(0xFF2060C0u, 0.85f);
        s.erase = variant == 1;
        s.pigment = variant == 2;
        c.fillActive(4);
        c.r().beginStroke(s);
        c.r().stampWet(dabs.data(), static_cast<int>(dabs.size()));
        const auto tip = path(4, 100.0f, 200.0f, 12.0f, 3.0f, 20.0f);
        c.screen(name + " masqué, en cours", kIdentity, {}, tip.data(), static_cast<int>(tip.size()));
        c.r().commitWet(CanvasRect{0, 0, kW, kH});
        c.active(name + " masqué, fusionné");
    }
    c.fillActive(5);
    c.active("avant estompe");
    c.r().beginStroke(style());
    c.r().stampDirect(dabs.data(), static_cast<int>(dabs.size()), DirectParams{});
    c.active("estompe masquée");
    c.r().setSelectionActive(false);

    // Voile hors sélection, puis le même suivant une transformation affine.
    c.screen("sans voile");
    c.r().setSelectionVeil(0.55f);
    for (const int ty : {0, 1}) {
        const auto cov = coverageTile(0, ty);
        c.r().setVeilTile(0, ty, cov.data());
    }
    c.screen("voile");
    const float rot[6] = {0.8f, 0.5f, -0.5f, 0.8f, 70.0f, -30.0f};
    c.r().setVeilTransform(rot);
    c.screen("voile transformé");
    const float flat[6] = {0.0f, 0.0f, 0.0f, 0.0f, 10.0f, 10.0f};
    c.r().setVeilTransform(flat);
    c.screen("voile, matrice non inversible");
}

void clipping(Ctx& c) {
    if (!c.open()) return;
    using Composite = RenderBackend::Composite;
    c.r().beginComposite(Composite::Below);
    c.composite(Composite::Below, 1);
    c.composite(Composite::Below, 2, 0.8f, BlendMode::Multiply);
    c.composite(Composite::Below, 4, 1.0f, BlendMode::Screen);
    c.r().endComposite(Composite::Below);
    c.screen("calques sans écrêtage");
    c.r().beginComposite(Composite::Below);
    c.composite(Composite::Below, 1);
    c.composite(Composite::Below, 2, 0.8f, BlendMode::Multiply, 3);
    c.composite(Composite::Below, 4, 1.0f, BlendMode::Screen, 3);
    c.r().endComposite(Composite::Below);
    c.screen("calques écrêtés sous le calque actif");

    for (int ty = 0; ty < c.tilesY(); ++ty) {
        for (int tx = 0; tx < c.tilesX(); ++tx) {
            c.r().uploadClipBaseTile(tx, ty, patternTile(tx, ty, 6).data());
        }
    }
    c.fillActive(5);
    c.screen("calque actif non écrêté");
    c.r().setActiveClipped(true);
    c.r().setActiveOpacity(0.8f);
    c.screen("calque actif écrêté");
    const auto dabs = path(24, 40.0f, 60.0f, 11.0f, 9.0f, 26.0f);
    c.r().beginStroke(style(0xFFE0A020u));
    c.r().stampWet(dabs.data(), static_cast<int>(dabs.size()));
    c.screen("trait sur calque écrêté");
    c.r().setFinalMode(true);
    for (int ty = 0; ty < c.tilesY(); ++ty) {
        for (int tx = 0; tx < c.tilesX(); ++tx) {
            const auto base = patternTile(tx, ty, 6);
            c.r().finalTileBegin(tx, ty);
            c.r().finalTileApply(patternTile(tx, ty, 7).data(), 0.6f, BlendMode::Overlay, base.data());
            c.r().finalTileEnd();
        }
    }
    c.screen("mode final écrêté");
}

// Mélange humide : estompe, aquarelle et gouache qui reprennent la peinture déjà posée.
void wetMix(Ctx& c) {
    if (!c.open()) return;
    const auto dabs = path(24, 40.0f, 60.0f, 11.0f, 9.0f, 26.0f);
    c.fillActive(5);
    c.active("calque initial");
    for (const float strength : {0.2f, 0.6f, 1.0f}) {
        c.fillActive(5);
        c.r().beginStroke(style());
        c.r().stampDirect(dabs.data(), static_cast<int>(dabs.size()), DirectParams{strength});
        c.active("estompe " + std::to_string(static_cast<int>(strength * 100.0f)) + " %");
    }
    c.clearActive();
    StrokeStyle blue = style(0xFF2040D0u, 0.8f);
    blue.pigment = true;
    StrokeStyle yellow = style(0xFFF0D010u, 0.7f);
    yellow.pigment = true;
    c.stroke(blue, path(20, 40.0f, 120.0f, 12.0f, 0.0f, 30.0f));
    c.active("bleu seul");
    c.stroke(yellow, path(20, 160.0f, 40.0f, 0.0f, 11.0f, 30.0f));
    c.active("deux pigments croisés");
}

void wetMixEngine(Ctx& c) {
    {
        Doc empty(c);
        empty.screen("calque vide");
        empty.draw(ES_BRUSH_WATERCOLOR, 24.0f, 0xFFD02040u, 20.0f, 120.0f, 0.6f);
        empty.screen("aquarelle sur calque vide");
    }
    Doc doc(c);
    doc.draw(ES_BRUSH_MARKER, 30.0f, 0xFF2040D0u, 30.0f, 100.0f);
    doc.screen("feutre seul");
    doc.draw(ES_BRUSH_GOUACHE, 20.0f, 0xFFF0D010u, 40.0f, 80.0f, 0.8f);
    doc.screen("gouache qui reprend");
    doc.begin(ES_BRUSH_WATERCOLOR, 24.0f, 0xFFD02040u, 20.0f, 120.0f, 0.6f);
    doc.screen("aquarelle en cours");
    doc.end();
    doc.screen("aquarelle fusionnée");
    doc.draw(ES_BRUSH_SMUDGE, 22.0f, 0xFF000000u, 50.0f, 70.0f);
    doc.screen("estompe par le moteur");
}

void cloneScene(Ctx& c) {
    if (!c.open()) return;
    const auto dabs = path(6, 160.0f, 140.0f, 8.0f, 5.0f, 18.0f, 0.8f);
    const StrokeStyle s = style(0xFF000000u, 0.85f, 0.5f);
    // Second trait, parti ailleurs et sans redéfinir la source : c'est là que l'alignement se voit.
    const auto next = path(6, 60.0f, 200.0f, 8.0f, 5.0f, 18.0f, 0.8f);
    c.fillActive(1, 90);
    c.active("calque initial");
    c.screen("écran initial");
    for (const bool aligned : {false, true}) {
        c.fillActive(1, 90);
        c.r().setCloneSource(30.5f, 40.25f, -1, aligned);
        c.r().beginStroke(s);
        c.r().stampWet(dabs.data(), static_cast<int>(dabs.size()));
        const std::string name = aligned ? "aligné" : "non aligné";
        c.screen("clonage " + name + ", en cours");
        c.r().commitWet(CanvasRect{0, 0, kW, kH});
        c.active("clonage " + name);
        c.stroke(s, next);
        c.active("second trait " + name);
    }
    c.fillActive(1, 90);
    c.r().setCloneOffset(-80.0f, -70.0f);
    c.r().stampClone(dabs.data(), 3);
    c.active("stampClone direct");

    // Source fournie par tuiles, à la place de l'instantané du calque.
    for (int ty = 0; ty < c.tilesY(); ++ty) {
        for (int tx = 0; tx < c.tilesX(); ++tx) {
            c.r().setCloneSourceTile(tx, ty, patternTile(tx, ty, 9, 60).data());
        }
    }
    c.r().setCloneSource(12.0f, 20.0f, 2, false);
    c.stroke(s, dabs);
    c.active("clonage depuis des tuiles fournies");
    c.r().clearCloneSourceTiles();
    c.r().clearCloneSource();
}

void cloneEngine(Ctx& c) {
    Doc doc(c);
    doc.lasso(10.0f, 40.0f, 140.0f, 200.0f);
    const int lower = doc.layer(1);
    PARITY_CHECK(c, es_fill(doc.e, 60.0f, 100.0f, 0xFFCC2020u, 0.0f, 0, 0) == ES_OK);
    const int upper = doc.layer(2);
    PARITY_CHECK(c, es_fill(doc.e, 60.0f, 100.0f, 0xFF2030CCu, 0.0f, 0, 0) == ES_OK);
    doc.props(upper, 0.5f, ES_BLEND_NORMAL);
    PARITY_CHECK(c, es_selection_clear(doc.e) == ES_OK);
    doc.screen("avant clonage");
    float y = 50.0f;
    for (const int source : {-1, 0, lower}) {
        const std::string name = source < 0 ? "calque actif" : source == 0 ? "image composée" : "calque désigné";
        PARITY_CHECK(c, es_clone_set_source(doc.e, 40.0f, 90.0f, source, 1) == ES_OK);
        doc.begin(ES_BRUSH_CLONE, 16.0f, 0xFF000000u, 40.0f, y);
        doc.screen(name + ", en cours");
        doc.end();
        doc.screen(name + ", fusionné");
        y += 70.0f;
    }
}

// Trois niveaux : groupes isolés et Transmettre, masque de groupe, calque écrêté, calque actif à l'intérieur.
void groups(Ctx& c) {
    Doc doc(c);
    PARITY_CHECK(c, es_fill(doc.e, 5.0f, 5.0f, 0xFF66AA88u, 0.0f, 0, 0) == ES_OK);
    doc.document("fond seul");
    const int outer = es_group_add(doc.e, 0, -1);
    PARITY_CHECK(c, outer > 0);
    const int low = doc.layer(1);
    PARITY_CHECK(c, es_layer_reparent(doc.e, low, outer, -1) == ES_OK);
    doc.draw(ES_BRUSH_MARKER, 34.0f, 0xFFD03060u, 20.0f, 60.0f);
    const int inner = es_group_add(doc.e, outer, -1);
    PARITY_CHECK(c, inner > 0);
    const int base = doc.layer(2);
    PARITY_CHECK(c, es_layer_reparent(doc.e, base, inner, -1) == ES_OK);
    doc.draw(ES_BRUSH_SOFT, 40.0f, 0xFF2060E0u, 40.0f, 40.0f);
    const int clipped = doc.layer(2);
    PARITY_CHECK(c, es_layer_reparent(doc.e, clipped, inner, -1) == ES_OK);
    doc.props(clipped, 0.9f, ES_BLEND_MULTIPLY, true);
    doc.draw(ES_BRUSH_MARKER, 26.0f, 0xFFF0C020u, 70.0f, 30.0f);
    doc.document("groupes Transmettre");

    PARITY_CHECK(c, es_layer_set_active(doc.e, base) == ES_OK);
    for (const int mode : {static_cast<int>(ES_BLEND_NORMAL), static_cast<int>(ES_BLEND_MULTIPLY),
                           static_cast<int>(ES_BLEND_DIFFERENCE), static_cast<int>(ES_BLEND_PASS_THROUGH)}) {
        doc.props(inner, 0.75f, mode);
        doc.props(outer, 0.85f, ES_BLEND_NORMAL);
        doc.document("groupe intérieur en mode " + std::to_string(mode));
    }
    doc.props(inner, 0.9f, ES_BLEND_SCREEN);
    doc.document("avant masque");
    doc.lasso(30.0f, 20.0f, 230.0f, 190.0f);
    PARITY_CHECK(c, es_selection_feather(doc.e, 14.0f) == ES_OK);
    PARITY_CHECK(c, es_layer_mask_add(doc.e, inner, ES_MASK_FROM_SELECTION) == ES_OK);
    PARITY_CHECK(c, es_selection_clear(doc.e) == ES_OK);
    doc.document("masque de groupe");
    PARITY_CHECK(c, es_layer_mask_invert(doc.e, inner) == ES_OK);
    doc.document("masque de groupe inversé");
}

void masks(Ctx& c) {
    Doc doc(c);
    PARITY_CHECK(c, es_fill(doc.e, 5.0f, 5.0f, 0xFF4488CCu, 0.0f, 0, 0) == ES_OK);
    const int top = doc.layer(1);
    doc.draw(ES_BRUSH_MARKER, 60.0f, 0xFFE08020u, 30.0f, 90.0f);
    doc.screen("sans masque");
    doc.lasso(40.0f, 40.0f, 240.0f, 220.0f);
    PARITY_CHECK(c, es_selection_feather(doc.e, 20.0f) == ES_OK);
    PARITY_CHECK(c, es_layer_mask_add(doc.e, top, ES_MASK_FROM_SELECTION) == ES_OK);
    PARITY_CHECK(c, es_selection_clear(doc.e) == ES_OK);
    doc.screen("masque depuis une sélection au contour progressif");
    PARITY_CHECK(c, es_edit_target_set(doc.e, ES_TARGET_MASK) == ES_OK);
    // Pas de capture pendant le trait : le rendu CPU n'affiche pas un masque en direct (RenderBackend::setActiveTarget).
    doc.draw(ES_BRUSH_SOFT, 30.0f, 0xFF000000u, 30.0f, 80.0f);
    doc.screen("masque peint");
    PARITY_CHECK(c, es_layer_mask_invert(doc.e, top) == ES_OK);
    doc.screen("masque inversé");
    PARITY_CHECK(c, es_layer_mask_set_enabled(doc.e, top, 0) == ES_OK);
    doc.screen("masque désactivé");
}

// Calques de réglage et aperçu de réglage, sous un trait vif et après.
void adjustments(Ctx& c) {
    Doc doc(c);
    PARITY_CHECK(c, es_fill(doc.e, 5.0f, 5.0f, 0xFF4488CCu, 0.0f, 0, 0) == ES_OK);
    const int low = doc.layer(1);
    doc.draw(ES_BRUSH_SOFT, 50.0f, 0xFFE0A020u, 30.0f, 60.0f);

    es_adjust_v2 hsl = identityAdjust();
    hsl.hue_deg = 95.0f;
    hsl.saturation = -30.0f;
    hsl.lightness = 10.0f;
    hsl.contrast = 35.0f;
    es_adjust_v2 curves = identityAdjust();
    for (int i = 0; i < 256; ++i) {
        curves.curves_luma[i] = static_cast<std::uint8_t>((i * i) / 255);
        curves.curves_r[i] = static_cast<std::uint8_t>(255 - i);
    }
    es_adjust_v2 balance = identityAdjust();
    balance.bal_shadows[0] = 0.6f;
    balance.bal_midtones[1] = -0.4f;
    balance.bal_highlights[2] = 0.5f;
    es_adjust_v2 map = identityAdjust();
    map.gradient_map_enabled = 1;
    map.grad_color0 = 0xFF102040u;
    map.grad_color1 = 0xFFF0D080u;

    const struct {
        const char* name;
        const es_adjust_v2* a;
    } preview[] = {{"teinte et contraste", &hsl}, {"courbes", &curves}, {"balance", &balance}, {"carte de dégradé", &map}};
    for (const auto& p : preview) {
        PARITY_CHECK(c, es_adjust_preview(doc.e, p.a) == ES_OK);
        doc.screen(std::string("aperçu ") + p.name);
    }
    PARITY_CHECK(c, es_adjust_preview(doc.e, nullptr) == ES_OK);
    doc.screen("aperçu retiré");

    const int adjust = es_adjust_layer_add(doc.e, 0, -1, &hsl);
    PARITY_CHECK(c, adjust > 0);
    PARITY_CHECK(c, es_layer_set_active(doc.e, low) == ES_OK);
    doc.begin(ES_BRUSH_MARKER, 20.0f, 0xFFD03060u, 30.0f, 120.0f);
    doc.screen("calque de réglage sur un trait en cours");
    doc.end();
    doc.screen("calque de réglage sur le trait fusionné");
    for (const auto& p : preview) {
        PARITY_CHECK(c, es_adjust_layer_set(doc.e, adjust, p.a) == ES_OK);
        doc.screen(std::string("calque de réglage ") + p.name);
    }
}

void tileable(Ctx& c) {
    if (!c.open()) return;
    const std::vector<Dab> corner{{4.0f, 4.0f, 30.0f, 0.9f}, {315.0f, 283.0f, 24.0f, 0.7f}, {160.0f, 2.0f, 20.0f, 0.8f}};
    // Estompe loin des bords : le raccord n'intervient pas, elle doit agir à l'identique dans tous les modes.
    const auto inner = path(12, 80.0f, 110.0f, 12.0f, 6.0f, 30.0f, 0.9f);
    c.clearActive();
    c.active("calque vide");
    for (const int mode : {1, 2, 3}) {
        c.clearActive();
        c.r().setTileableMode(mode);
        c.stroke(style(0xFFE03020u, 1.0f, 0.7f), corner);
        c.active("trait raccordé, mode " + std::to_string(mode));
        c.r().beginStroke(style());
        c.r().stampDirect(corner.data(), static_cast<int>(corner.size()), DirectParams{});
        c.active("estompe raccordée, mode " + std::to_string(mode));
        c.fillActive(6);
        c.active("avant estompe intérieure, mode " + std::to_string(mode));
        c.r().beginStroke(style());
        c.r().stampDirect(inner.data(), static_cast<int>(inner.size()), DirectParams{});
        c.active("estompe intérieure, mode " + std::to_string(mode));
    }
}

// Aperçu d'une transformation (contenu soulevé) par le moteur, avec le voile.
void transformPreview(Ctx& c) {
    Doc doc(c);
    doc.draw(ES_BRUSH_MARKER, 30.0f, 0xFF204080u, 30.0f, 110.0f);
    doc.screen("sans sélection");
    doc.lasso(60.0f, 60.0f, 240.0f, 200.0f);
    PARITY_CHECK(c, es_selection_set_veil(doc.e, 0.5f) == ES_OK);
    doc.screen("sélection voilée");
    PARITY_CHECK(c, es_transform_begin(doc.e) == ES_OK);
    const float shift[6] = {1.0f, 0.0f, 0.0f, 1.0f, 33.0f, -12.0f};
    PARITY_CHECK(c, es_transform_update(doc.e, shift) == ES_OK);
    doc.screen("translation entière");
    const float turn[6] = {0.9f, 0.2f, -0.2f, 0.9f, 40.0f, 5.0f};
    PARITY_CHECK(c, es_transform_update(doc.e, turn) == ES_OK);
    doc.screen("rotation et réduction");
    PARITY_CHECK(c, es_transform_commit(doc.e) == ES_OK);
    doc.screen("transformation validée");
}

void presentation(Ctx& c) {
    if (!c.open()) return;
    c.fillActive(2);
    c.screen("papier clair");
    PresentOptions o{};
    o.paperGrain = 0.0f;
    o.paperColor = 0xFF203040u;
    c.r().setPresentOptions(o);
    c.screen("papier sombre");
    o.grayscale = true;
    c.r().setPresentOptions(o);
    c.screen("niveaux de gris");
    o.grayscale = false;
    o.paperColor = 0xFFF7F4EEu;
    o.gridColor = 0x80204060u;
    o.gridSpacing = 40.0f;
    c.r().setPresentOptions(o);
    c.screen("sans grille");
    for (const GridType grid : {GridType::Dots, GridType::Squares, GridType::Isometric, GridType::Thirds}) {
        o.grid = grid;
        c.r().setPresentOptions(o);
        c.screen("grille " + std::to_string(static_cast<int>(grid)));
    }
    o.grid = GridType::None;
    c.r().setPresentOptions(o);
    const float zoom[9] = {1.7f, 0.0f, -60.37f, 0.0f, 1.7f, -50.41f, 0.0f, 0.0f, 1.0f};
    c.screen("vue agrandie", zoom);
    const float turned[9] = {0.7071f, -0.7071f, 160.3f, 0.7071f, 0.7071f, -40.45f, 0.0f, 0.0f, 1.0f};
    c.screen("vue tournée", turned);
}

template <void (*Fn)(Ctx&)>
void play(Target& target, Run& run) {
    Ctx ctx(target, run);
    Fn(ctx);
}

} // namespace

namespace {

using Effets = std::vector<std::pair<std::string, std::string>>;

Effets effets(const std::string& scene) {
    Effets e;
    const auto add = [&e](const std::string& after, const std::string& before) { e.emplace_back(after, before); };
    if (scene == "modes_de_fusion") {
        for (int m = 1; m <= static_cast<int>(BlendMode::Luminosity); ++m) {
            add("mode " + std::to_string(m) + " dessous", "mode 0 dessous");
            add("mode " + std::to_string(m) + " final", "mode 0 final");
        }
    } else if (scene == "pile_de_calques") {
        add("un calque au-dessus", "calque actif seul");
        add("sans les calques du dessus", "calque actif seul");
        add("pile pré-fusionnée", "sans les calques du dessus");
        add("mode final à trois calques", "pile pré-fusionnée");
    } else if (scene == "styles_de_trait") {
        for (const char* v : {"normal", "gomme", "pigment", "verrou alpha", "pointe molle", "pointe dure", "gouache",
                              "grain de toile"}) {
            add(std::string(v) + ", trait en cours", "écran initial");
            add(std::string(v) + ", fusionné", "calque initial");
            add(std::string(v) + ", après fusion", "écran initial");
        }
        add("pointe dure, fusionné", "pointe molle, fusionné");
        add("tampons provisoires", "sans tampons provisoires");
    } else if (scene == "accumulation_faible_flux") {
        add("un tampon à flux 30 %", "calque vide");
        for (const char* pct : {"2", "5", "30"}) add(std::string("500 tampons à flux ") + pct + " %", "calque vide");
    } else if (scene == "dynamique_de_brosse") {
        add("forme 0", "calque initial");
        for (const char* shape : {"forme 1", "forme 2", "forme 3"}) add(shape, "forme 0");
        add("gigue de couleur", "sans gigue");
        add("gigue de couleur, trait en cours", "sans gigue, trait en cours");
        add("gigue de couleur, pigment", "sans gigue, pigment");
        add("double brosse et bruit de contour", "pointe simple");
        for (const char* tip : {"64x64", "33x21", "512x384"}) {
            add(std::string("pointe bitmap ") + tip, "pointe ronde");
            add(std::string("pointe bitmap ") + tip + ", trait en cours", "pointe ronde, trait en cours");
        }
    } else if (scene == "selection") {
        add("trait sans sélection", "calque initial");
        add("trait masqué, fusionné", "trait sans sélection");
        for (const char* v : {"trait", "gomme", "pigment"}) add(std::string(v) + " masqué, fusionné", "calque initial");
        add("estompe masquée", "avant estompe");
        add("voile", "sans voile");
        add("voile transformé", "voile");
        add("voile, matrice non inversible", "voile transformé");
    } else if (scene == "ecretage") {
        add("calques écrêtés sous le calque actif", "calques sans écrêtage");
        add("calque actif écrêté", "calque actif non écrêté");
        add("trait sur calque écrêté", "calque actif écrêté");
        add("mode final écrêté", "trait sur calque écrêté");
    } else if (scene == "melange_humide") {
        for (const char* pct : {"20", "60", "100"}) add(std::string("estompe ") + pct + " %", "calque initial");
        add("deux pigments croisés", "bleu seul");
    } else if (scene == "melange_humide_moteur") {
        add("aquarelle sur calque vide", "calque vide");
        add("gouache qui reprend", "feutre seul");
        add("aquarelle en cours", "gouache qui reprend");
        add("aquarelle fusionnée", "gouache qui reprend");
        add("estompe par le moteur", "aquarelle fusionnée");
    } else if (scene == "clonage") {
        for (const char* v : {"aligné", "non aligné"}) {
            add(std::string("clonage ") + v, "calque initial");
            add(std::string("clonage ") + v + ", en cours", "écran initial");
        }
        add("second trait aligné", "second trait non aligné");
        add("stampClone direct", "calque initial");
        add("clonage depuis des tuiles fournies", "stampClone direct");
    } else if (scene == "clonage_moteur") {
        add("calque actif, en cours", "avant clonage");
        add("calque actif, fusionné", "avant clonage");
        add("image composée, en cours", "calque actif, fusionné");
        add("image composée, fusionné", "calque actif, fusionné");
        add("calque désigné, en cours", "image composée, fusionné");
        add("calque désigné, fusionné", "image composée, fusionné");
    } else if (scene == "groupes") {
        add("groupes Transmettre", "fond seul");
        add("groupe intérieur en mode 1", "groupe intérieur en mode 0");
        add("groupe intérieur en mode 13", "groupe intérieur en mode 0");
        add("masque de groupe", "avant masque");
        add("masque de groupe inversé", "masque de groupe");
    } else if (scene == "masques") {
        add("masque depuis une sélection au contour progressif", "sans masque");
        add("masque peint", "masque depuis une sélection au contour progressif");
        add("masque inversé", "masque peint");
        add("masque désactivé", "masque inversé");
    } else if (scene == "reglages") {
        for (const char* p : {"teinte et contraste", "courbes", "balance", "carte de dégradé"}) {
            add(std::string("aperçu ") + p, "aperçu retiré");
        }
        add("calque de réglage sur un trait en cours", "aperçu retiré");
        add("calque de réglage sur le trait fusionné", "aperçu retiré");
        for (const char* p : {"courbes", "balance", "carte de dégradé"}) {
            add(std::string("calque de réglage ") + p, "calque de réglage teinte et contraste");
        }
    } else if (scene == "motif_raccordable") {
        for (const char* m : {"1", "2", "3"}) {
            const std::string mode = std::string(", mode ") + m;
            add("trait raccordé" + mode, "calque vide");
            add("estompe raccordée" + mode, "trait raccordé" + mode);
            add("estompe intérieure" + mode, "avant estompe intérieure" + mode);
        }
    } else if (scene == "apercu_transformation") {
        add("sélection voilée", "sans sélection");
        add("translation entière", "sélection voilée");
        add("rotation et réduction", "translation entière");
        add("transformation validée", "sélection voilée");
    } else if (scene == "presentation") {
        add("papier sombre", "papier clair");
        add("niveaux de gris", "papier sombre");
        for (const char* g : {"1", "2", "3", "4"}) add(std::string("grille ") + g, "sans grille");
        add("vue agrandie", "sans grille");
        add("vue tournée", "sans grille");
    }
    return e;
}

} // namespace

const std::vector<Scene>& catalogue() {
    static std::vector<Scene> scenes{
        {"modes_de_fusion", play<blendModes>, kUn},
        {"pile_de_calques", play<layerStack>, kDeux,
         {{"sans les calques du dessus", connue(kDeux, kCumul, {13, 660}, {13, 660})},
          {"pile pré-fusionnée", connue(kDeux, kCumul, {10, 120}, {5, 5})},
          {"mode final à trois calques", connue(kDeux, kCumul, {13, 2700}, {8, 650})}}},
        {"styles_de_trait", play<strokeStyles>, kDeux,
         {{"normal, après fusion", kTrois},
          {"gouache, après fusion", kTrois},
          {"pointe molle, après fusion", kTrois},
          {"grain de toile, après fusion", kTrois},
          {"présent partiel", kTrois},
          {"tampons provisoires", kTrois},
          {"trait annulé, calque intact", kExact}}},
        {"accumulation_faible_flux", play<lowFlowStack>, kDeux,
         {{"500 tampons à flux 2 %", connue(kDeux, kMasqueHumide, {20, 11400}, {20, 11400})},
          {"500 tampons à flux 5 %", connue(kDeux, kMasqueHumide, {20, 9900}, {20, 9900})},
          {"500 tampons à flux 30 %", connue(kDeux, kMasqueHumide, {20, 3800}, {20, 3800})}}},
        {"dynamique_de_brosse", play<brushDynamics>, kDeux,
         {{"forme 1, trait en cours", kTrois},
          {"gigue de couleur, trait en cours", kTrois},
          {"gigue de couleur, pigment, trait en cours", connue(kTrois, kGiguePigment, {9, 5}, {9, 5})},
          {"gigue de couleur, pigment", connue(kTrois, kGiguePigment, {9, 5}, {9, 5})}}},
        {"selection", play<selectionScene>, kDeux, {{"gomme masqué, en cours", kTrois}, {"estompe masquée", kExact}}},
        {"ecretage", play<clipping>, kEcretage},
        {"melange_humide", play<wetMix>, kUn, {{"deux pigments croisés", connue(kUn, kPigment, {140, 260}, {140, 260})}}},
        {"melange_humide_moteur", play<wetMixEngine>, kTrois,
         {{"aquarelle sur calque vide", kUn},
          {"aquarelle en cours", connue(kTrois, kPigment, {31, 20}, {150, 20})},
          {"aquarelle fusionnée", connue(kTrois, kPigment, {22, 20}, {95, 25})},
          {"estompe par le moteur", connue(kTrois, kPigment, {22, 20}, {95, 25})}}},
        {"clonage", play<cloneScene>, kDeux},
        {"clonage_moteur", play<cloneEngine>, kDeux},
        {"groupes", play<groups>, kGroupes, {{"groupes Transmettre", connue(kGroupes, kModeActif, {150, 11300}, {150, 11300})}}},
        {"masques", play<masks>, kDeux, {{"masque inversé", kTrois}}},
        {"reglages", play<adjustments>, kReglage},
        {"motif_raccordable", play<tileable>, kUn,
         {{"estompe raccordée, mode 1", connue(kUn, kRaccord, kNon, {125, 2650})},
          {"estompe raccordée, mode 2", connue(kUn, kRaccord, kNon, {105, 820})},
          {"estompe raccordée, mode 3", connue(kUn, kRaccord, kNon, {105, 1400})}}},
        {"apercu_transformation", play<transformPreview>, kDeux},
        {"presentation", play<presentation>, kUn, {{"papier sombre", kExact}, {"vue agrandie", kExact}}},
    };
    static const bool declared = [] {
        for (Scene& scene : scenes) scene.effets = effets(scene.name);
        return true;
    }();
    (void)declared;
    return scenes;
}

Run playScene(const Scene& scene, Target& target) {
    Run run;
    scene.play(target, run);
    for (Capture& capture : run.captures) {
        capture.seuil = scene.seuil;
        for (const auto& [label, seuil] : scene.exceptions) {
            if (capture.label == label) {
                capture.seuil = seuil;
            }
        }
    }
    return run;
}

Difference compare(const std::string& scene, const Capture& reference, const Capture& actual, Rendu rendu) {
    Difference d;
    const std::string head = "PARITE " + scene + " / " + reference.label + " : ";
    const std::size_t expected =
        static_cast<std::size_t>(reference.width) * static_cast<std::size_t>(reference.height) * 4u;
    if (reference.rgba.size() != expected || actual.rgba.size() != expected) {
        d.report = head + "tailles différentes";
        return d;
    }
    int firstX = -1, firstY = -1, worstX = -1, worstY = -1;
    std::size_t worstAt = 0;
    for (int y = 0; y < reference.height; ++y) {
        for (int x = 0; x < reference.width; ++x) {
            const std::size_t i =
                (static_cast<std::size_t>(y) * static_cast<std::size_t>(reference.width) + static_cast<std::size_t>(x)) * 4u;
            int diff = 0;
            for (std::size_t k = 0; k < 4u; ++k) {
                diff = std::max(diff, std::abs(static_cast<int>(reference.rgba[i + k]) - static_cast<int>(actual.rgba[i + k])));
            }
            if (diff > d.maxDiff) {
                d.maxDiff = diff;
                worstX = x;
                worstY = y;
                worstAt = i;
            }
            if (diff > reference.seuil.max && d.pixelsOver++ == 0) {
                firstX = x;
                firstY = y;
            }
        }
    }
    const bool justified = reference.seuil.max == 0 || reference.seuil.motif[0] != '\0';
    const Borne borne = rendu == Rendu::Gles ? reference.seuil.gles : reference.seuil.metal;
    const bool known = reference.seuil.connue != nullptr && borne.pixels > 0 && d.pixelsOver > 0;
    d.ok = justified && (d.pixelsOver == 0 || (known && d.maxDiff <= borne.ecart && d.pixelsOver <= borne.pixels));
    d.report = head + "écart " + std::to_string(d.maxDiff) + ", seuil " + std::to_string(reference.seuil.max);
    if (d.maxDiff > 0) {
        auto rgba = [worstAt](const std::vector<std::uint8_t>& v) {
            return "[" + std::to_string(v[worstAt]) + " " + std::to_string(v[worstAt + 1]) + " " +
                   std::to_string(v[worstAt + 2]) + " " + std::to_string(v[worstAt + 3]) + "]";
        };
        d.report += ", pire en (" + std::to_string(worstX) + ", " + std::to_string(worstY) + ") CPU " +
                    rgba(reference.rgba) + " GPU " + rgba(actual.rgba);
    }
    if (!justified) {
        d.report += " : seuil non nul sans motif";
    }
    if (d.pixelsOver > 0) {
        d.report += " : " + std::to_string(d.pixelsOver) + " pixel(s) au-delà, premier en (" + std::to_string(firstX) +
                    ", " + std::to_string(firstY) + ")";
    }
    if (known) {
        d.report += " : DIVERGENCE CONNUE (au plus " + std::to_string(borne.ecart) + " sur " +
                    std::to_string(borne.pixels) + " pixels) " + reference.seuil.connue;
    }
    return d;
}

} // namespace esquisse::parity
