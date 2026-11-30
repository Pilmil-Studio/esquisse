// Banc de bout en bout « ce que voit l'utilisateur » : doigt à trajectoire connue -> capteur (90/100/120 Hz, gigue
// d'horodatage) -> livraison Android par image (échantillons <= image - 5 ms +/- 3 ms) -> DisplayResampler (port C++ de
// la version Kotlin de l'appli, cf. display_resampler_port.hpp) -> Engine::addStrokeSamples -> renderFront -> pointe
// affichée (dernier tampon de l'écran seul, à défaut le dernier tampon posé). Réglages par défaut de l'appli :
// stabilisation 25 % (UserPrefsData.DEFAULT_STABILIZATION_PCT), corde tirée 0 dp, QuickShape actif, queue vive dès le
// départ en attente. Comparé au même scénario SANS rééchantillonnage (envoi direct à la livraison + battement de
// 12 ms comme l'appli sans USE_DISPLAY_RESAMPLING). Gestes fabriqués, aucune donnée réelle.
//
// Métriques (phases hors 150 premiers ms et 150 derniers ms) : p90/p10 de l'avancée de la pointe par image, écart-type
// relatif, retard de la pointe sur le doigt réel (en ms, par projection de la pointe sur le chemin).
#include "../doc/test_temp_dir.hpp"
#include "../core/FakeBackend.hpp"
#include "core/Engine.hpp"
#include "display_resampler_port.hpp"
#include "esquisse_engine.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <random>
#include <string>
#include <vector>

namespace esquisse {
namespace {

constexpr float kView[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
constexpr double kT0 = 1000.0;
constexpr double kFrameMs = 1000.0 / 60.0;
constexpr double kGestureMs = 800.0;
constexpr double kEdgeMs = 150.0;

class TipBackend : public test::FakeBackend {
public:
    void stampWet(const Dab* d, int n) override {
        test::FakeBackend::stampWet(d, n);
        if (n > 0) { lastWet = d[n - 1]; hasWet = true; }
    }
    Dab lastWet{};
    bool hasWet = false;
};

struct Vec { float x, y; };

struct Path {
    std::vector<float> cum;
    std::vector<Vec> pts;
    explicit Path(const std::function<Vec(float)>& c, int n = 8000) {
        for (int i = 0; i <= n; ++i) {
            const Vec p = c(static_cast<float>(i) / static_cast<float>(n));
            pts.push_back(p);
            cum.push_back(i == 0 ? 0.0f : cum.back() + std::hypot(p.x - pts[i - 1].x, p.y - pts[i - 1].y));
        }
    }
    float length() const { return cum.back(); }
    Vec at(float s) const {
        s = std::clamp(s, 0.0f, cum.back());
        const auto it = std::lower_bound(cum.begin(), cum.end(), s);
        const std::size_t i = std::max<std::size_t>(1, static_cast<std::size_t>(it - cum.begin()));
        const float a = (s - cum[i - 1]) / std::max(1e-6f, cum[i] - cum[i - 1]);
        return {pts[i - 1].x + (pts[i].x - pts[i - 1].x) * a, pts[i - 1].y + (pts[i].y - pts[i - 1].y) * a};
    }
    // Abscisse curviligne du point du chemin le plus proche de p, cherché dans [s0, s1].
    float project(Vec p, float s0, float s1) const {
        const std::size_t a = static_cast<std::size_t>(std::lower_bound(cum.begin(), cum.end(), std::max(0.0f, s0)) - cum.begin());
        const std::size_t b = static_cast<std::size_t>(std::upper_bound(cum.begin(), cum.end(), s1) - cum.begin());
        float best = 1e30f, bs = s0;
        for (std::size_t i = a; i < std::min(b, pts.size()); ++i) {
            const float d = std::hypot(pts[i].x - p.x, pts[i].y - p.y);
            if (d < best) { best = d; bs = cum[i]; }
        }
        return bs;
    }
};

struct Gesture {
    std::string path;     // « droite » ou « courbe »
    std::string speed;    // « 0,5 », « 1,5 », « 3 » ou « accel »
    Path geom;
    std::function<float(float)> v;   // px/ms selon le temps depuis la pose (ms)
    bool constant;
};

float ramp(float t) { const float u = std::clamp(t / 100.0f, 0.0f, 1.0f); return u * u * (3.0f - 2.0f * u); }

std::vector<Gesture> makeGestures() {
    const Path line([](float u) { return Vec{100.0f + 2280.0f * u, 100.0f + 744.0f * u}; });
    const Path curve([](float u) {
        return Vec{100.0f + 2300.0f * u, 500.0f + 250.0f * std::sin(u * 6.2832f * 1.5f)}; });
    std::vector<Gesture> g;
    for (const Path* p : {&line, &curve}) {
        const std::string name = (p == &line) ? "droite" : "courbe";
        for (float v : {0.5f, 1.5f, 3.0f}) {
            char buf[16];
            std::snprintf(buf, sizeof buf, "%g", v);
            g.push_back({name, buf, *p, [v](float t) { return v * ramp(t); }, true});
        }
        g.push_back({name, "accel", *p, [](float t) { return (0.5f + 2.5f * t / 800.0f) * ramp(t); }, false});
    }
    return g;
}

struct Sensor { double hz; float jitter; };

struct Frame {
    double t;      // ms depuis la pose
    Vec tip;
    bool hasTip;
};

struct Stats {
    std::vector<double> adv;      // avancée de la pointe par image (px), phases retenues
    std::vector<double> norm;     // avancée de la pointe / avancée du doigt (accélérations)
    std::vector<double> lag;      // retard en ms
    int drains = 0, noSynthetic = 0;   // rééchantillonneur : images sans échantillon synthétique
    double noSynthShare() const { return drains > 0 ? static_cast<double>(noSynthetic) / drains : 0.0; }
};

// Une exécution : renvoie les mesures de la phase retenue.
// cutScale : 0 = livraison sans gigue de coupe (toujours image - 5 ms). Sert au diagnostic des causes.
void runOnce(const Gesture& gs, int brush, const Sensor& sn, bool resample, unsigned seed, Stats& st,
             double cutScale = 1.0, bool legacyDelay = false) {
    test::TempDir dir;
    TipBackend backend;
    es_config cfg{};
    cfg.budget_bytes = 64u * 1024u * 1024u;
    cfg.canvas_w = 2600;
    cfg.canvas_h = 1000;
    cfg.dp_per_px = 1.5f;
    Engine eng(cfg, &backend);
    ASSERT_EQ(eng.glInit(), ES_OK);
    ASSERT_EQ(eng.openDocument(dir.path().c_str()), ES_OK);
    ASSERT_EQ(eng.setStabilization(0.25f), ES_OK);   // UserPrefsData.DEFAULT_STABILIZATION_PCT = 25
    ASSERT_EQ(eng.setInputOptions(0.0f, true), ES_OK); // corde tirée 0, QuickShape actif

    // Temps -> abscisse curviligne du doigt (table à 1 ms).
    std::vector<double> sOfT;
    double s = 0.0;
    for (int ms = 0; ms <= static_cast<int>(kGestureMs); ++ms) {
        sOfT.push_back(std::min(s, static_cast<double>(gs.geom.length())));
        s += gs.v(static_cast<float>(ms));
    }
    auto sAt = [&](double t) {
        const double k = std::clamp(t, 0.0, static_cast<double>(sOfT.size() - 1));
        const std::size_t i = static_cast<std::size_t>(k);
        const double a = k - static_cast<double>(i);
        return sOfT[i] + (sOfT[std::min(i + 1, sOfT.size() - 1)] - sOfT[i]) * a;
    };
    auto fingerAt = [&](double t) { return gs.geom.at(static_cast<float>(sAt(t))); };
    auto timeOfS = [&](double ss) {   // inverse de sAt (monotone)
        const auto it = std::lower_bound(sOfT.begin(), sOfT.end(), ss);
        if (it == sOfT.begin()) return 0.0;
        if (it == sOfT.end()) return static_cast<double>(sOfT.size() - 1);
        const std::size_t i = static_cast<std::size_t>(it - sOfT.begin());
        const double d = sOfT[i] - sOfT[i - 1];
        return static_cast<double>(i - 1) + (d > 1e-9 ? (ss - sOfT[i - 1]) / d : 0.0);
    };

    // Capteur : positions réelles aux instants nominaux, horodatage rapporté avec gigue.
    std::mt19937 rng(seed);
    std::uniform_real_distribution<float> uni(-1.0f, 1.0f);
    const double phase = 3.0 * (uni(rng) * 0.5 + 0.5);   // phase capteur / écran variable
    std::vector<es_raw_sample> raw;
    for (double nominal = 0.0; nominal <= kGestureMs; nominal += 1000.0 / sn.hz) {
        const Vec p = fingerAt(nominal);
        double rep = nominal + (raw.empty() ? 0.0 : uni(rng) * sn.jitter);
        if (!raw.empty()) rep = std::max(rep, raw.back().t_ms - kT0 + 0.5);
        es_raw_sample r{};
        r.sx = p.x;
        r.sy = p.y;
        r.t_ms = kT0 + rep;
        r.pressure = -1.0f;
        r.touch_major = 12.0f;
        raw.push_back(r);
    }
    auto toPort = [](const es_raw_sample& r) {
        test::ResamplerSample o;
        o.sx = r.sx; o.sy = r.sy; o.t = r.t_ms; o.pressure = r.pressure; o.touchMajor = r.touch_major;
        o.tilt = r.tilt; o.orientation = r.orientation;
        return o;
    };
    auto fromPort = [](const test::ResamplerSample& o) {
        es_raw_sample r{};
        r.sx = o.sx; r.sy = o.sy; r.t_ms = o.t; r.pressure = o.pressure; r.touch_major = o.touchMajor;
        r.tilt = o.tilt; r.orientation = o.orientation;
        return r;
    };

    ASSERT_EQ(eng.beginStroke(brush, 6.0f, 0xFF000000u, 1.0f, 7u, kView, &raw[0]), ES_OK);
    test::DisplayResamplerPort rs;
    rs.useAgeDelay = !legacyDelay;
    rs.begin(toPort(raw[0]));

    std::vector<Frame> frames;
    std::size_t next = 1;
    double lastT = raw[0].t_ms;
    es_raw_sample lastRaw = raw[0];
    const double firstFrame = kT0 + 4.0 + phase;
    std::vector<test::ResamplerSample> out;
    std::vector<es_raw_sample> batch;
    for (int n = 0;; ++n) {
        const double T = firstFrame + n * kFrameMs;
        if (T - kT0 > kGestureMs + kFrameMs) break;
        const double cut = 5.0 + uni(rng) * 3.0 * cutScale;
        batch.clear();
        while (next < raw.size() && raw[next].t_ms <= T - cut) batch.push_back(raw[next++]);
        if (resample) {
            for (const auto& r : batch) rs.pushOne(toPort(r));
            out.clear();
            rs.drain(T, out);
            if (out.empty()) rs.holdSample(T, out);
            if (!out.empty()) {
                std::vector<es_raw_sample> send;
                for (const auto& o : out) send.push_back(fromPort(o));
                eng.addStrokeSamples(send.data(), static_cast<int>(send.size()));
            }
        } else {
            if (!batch.empty()) {
                eng.addStrokeSamples(batch.data(), static_cast<int>(batch.size()));
                lastT = batch.back().t_ms;
                lastRaw = batch.back();
            }
            if (T - lastT >= 12.0) {   // battement de l'appli sans rééchantillonnage
                es_raw_sample tick = lastRaw;
                tick.t_ms = T;
                eng.addStrokeSamples(&tick, 1);
            }
        }
        eng.renderFront(kView, nullptr, 0);
        Frame f{};
        f.t = T - kT0;
        const auto& so = backend.lastScreenOnlyDabs();
        if (!so.empty()) { f.tip = {so.back().x, so.back().y}; f.hasTip = true; }
        else if (backend.hasWet) { f.tip = {backend.lastWet.x, backend.lastWet.y}; f.hasTip = true; }
        frames.push_back(f);
    }
    eng.endStroke();

    st.drains += rs.drains;
    st.noSynthetic += rs.drainsNoSynthetic;
    for (std::size_t i = 1; i < frames.size(); ++i) {
        const Frame& a = frames[i - 1];
        const Frame& b = frames[i];
        if (!a.hasTip || !b.hasTip || a.t < kEdgeMs || b.t > kGestureMs - kEdgeMs) continue;
        const double ta = std::hypot(b.tip.x - a.tip.x, b.tip.y - a.tip.y);
        st.adv.push_back(ta);
        const Vec fa = fingerAt(a.t), fb = fingerAt(b.t);
        const double fadv = std::hypot(fb.x - fa.x, fb.y - fa.y);
        if (fadv > 1e-3) st.norm.push_back(ta / fadv);
        const double sf = sAt(b.t);
        const float sTip = gs.geom.project(b.tip, static_cast<float>(sf - 400.0), static_cast<float>(sf + 100.0));
        st.lag.push_back(b.t - timeOfS(static_cast<double>(sTip)));
    }
}

double pct(std::vector<double> v, double p) {
    if (v.empty()) return 0.0;
    std::sort(v.begin(), v.end());
    return v[std::min(v.size() - 1, static_cast<std::size_t>(p * static_cast<double>(v.size())))];
}

double relStd(const std::vector<double>& v) {
    if (v.size() < 2) return 0.0;
    double m = 0.0;
    for (double x : v) m += x;
    m /= static_cast<double>(v.size());
    double q = 0.0;
    for (double x : v) q += (x - m) * (x - m);
    return m > 1e-9 ? std::sqrt(q / static_cast<double>(v.size())) / m : 0.0;
}

double ratio(const std::vector<double>& v) {
    const double p10 = pct(v, 0.10);
    return p10 > 1e-3 ? pct(v, 0.90) / p10 : 99.0;
}

TEST(TipEndToEnd, RegularityAndLagWithDisplayResampler) {
    const std::vector<Sensor> sensors = {{90.0, 2.0f}, {100.0, 1.5f}, {120.0, 1.0f}};
    const std::vector<std::pair<int, const char*>> brushes = {
        {ES_BRUSH_PENCIL, "crayon"}, {ES_BRUSH_PEN, "plume"}, {ES_BRUSH_SOFT, "doux"}, {ES_BRUSH_WATERCOLOR, "aquarelle"}};
    const std::vector<Gesture> gestures = makeGestures();
    constexpr int kSeeds = 3;

    std::printf("\nBanc bout en bout (60 Hz, stabilisation 25 %%, corde 0, QuickShape actif). Avancee par image, phases hors %.0f ms de bord.\n"
                "RS = rééchantillonneur (d = p90 des ages + 1 ms), AV = ancien d (1,25 x mediane), DIR = envoi direct.\n"
                "r = p90/p10 ; sd = ecart-type relatif ; lg = retard en ms (p50/p90) ; ss = part d'images sans synthetique (%%).\n"
                "%-6s %-6s %-9s %-9s | %5s %5s %5s %5s %5s | %5s %5s %5s %5s | %5s %5s\n",
                kEdgeMs, "capteur", "chemin", "vitesse", "brosse", "RS r", "RS sd", "lg50", "lg90", "ss%", "AV r", "lg50", "lg90",
                "ss%", "DIR r", "DIR sd");
    bool directWitness = false;
    for (const Sensor& sn : sensors) {
        for (const Gesture& gs : gestures) {
            for (const auto& br : brushes) {
                Stats rs, av, dir;
                for (unsigned seed = 1; seed <= kSeeds; ++seed) {
                    runOnce(gs, br.first, sn, true, 100u * seed + 7u, rs);
                    runOnce(gs, br.first, sn, true, 100u * seed + 7u, av, 1.0, true);
                    runOnce(gs, br.first, sn, false, 100u * seed + 7u, dir);
                }
                const bool inf = !gs.constant;
                const double rRs = inf ? ratio(rs.norm) : ratio(rs.adv);
                const double rAv = inf ? ratio(av.norm) : ratio(av.adv);
                const double rDir = inf ? ratio(dir.norm) : ratio(dir.adv);
                std::printf("%3.0fHz  %-6s %-9s %-9s | %5.2f %5.2f %5.1f %5.1f %5.1f | %5.2f %5.1f %5.1f %5.1f | %5.2f %5.2f%s\n", sn.hz,
                            gs.path.c_str(), (gs.speed + " px/ms").c_str(), br.second, rRs, relStd(inf ? rs.norm : rs.adv),
                            pct(rs.lag, 0.5), pct(rs.lag, 0.9), 100.0 * rs.noSynthShare(), rAv, pct(av.lag, 0.5),
                            pct(av.lag, 0.9), 100.0 * av.noSynthShare(), rDir, relStd(inf ? dir.norm : dir.adv),
                            inf ? "  (accel : avancee normalisee, informatif)" : "");
                if (gs.constant) {
                    EXPECT_LE(rRs, 1.4) << sn.hz << " Hz " << gs.path << " " << gs.speed << " " << br.second;
                    if (rDir > 1.3) directWitness = true;
                }
                EXPECT_LT(pct(rs.lag, 0.9), 45.0) << "retard p90 " << sn.hz << " Hz " << gs.path << " " << gs.speed << " " << br.second;
            }
        }
    }
    // Diagnostic (information) : qu'est-ce qui fait monter p90/p10 a 120 Hz ? On retire tour a tour la gigue
    // d'horodatage du capteur et la gigue de coupe de livraison (crayon, rééchantillonné).
    std::printf("\nDiagnostic 120 Hz, crayon, RS : r = p90/p10 selon les gigues retirees\n%-8s %-10s | %9s %12s %12s %10s\n",
                "chemin", "vitesse", "complet", "sans gigue ts", "sans gigue coupe", "sans les 2");
    for (const Gesture& gs : gestures) {
        if (!gs.constant) continue;
        double r[4];
        for (int k = 0; k < 4; ++k) {
            Sensor sn{120.0, (k & 1) ? 0.0f : 1.0f};
            Stats st;
            for (unsigned seed = 1; seed <= kSeeds; ++seed) runOnce(gs, ES_BRUSH_PENCIL, sn, true, 100u * seed + 7u, st, (k & 2) ? 0.0 : 1.0);
            r[k] = ratio(st.adv);
        }
        std::printf("%-8s %-10s | %9.2f %12.2f %12.2f %10.2f\n", gs.path.c_str(), (gs.speed + " px/ms").c_str(), r[0], r[1], r[2], r[3]);
    }
    EXPECT_TRUE(directWitness) << "le temoin sans rééchantillonnage devrait depasser 1,3 sur au moins un scénario";
}

} // namespace
} // namespace esquisse
