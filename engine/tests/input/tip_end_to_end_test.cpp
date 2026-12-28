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
#include "tip_predictor_port.hpp"
#include "esquisse_engine.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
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

namespace {

// Journal hors identité du document et horloge murale, qui changent à chaque exécution : tout ce qui dessine est comparé.
std::vector<std::uint8_t> readJournalBytes(const std::string& dir) {
    std::vector<std::uint8_t> out;
    JournalReader::forEach(dir + "/journal.bin", [&](const JournalRecord& rec) {
        if (rec.type == RecordType::PROVENANCE_GENESIS || rec.type == RecordType::PROVENANCE_SESSION) {
            return;
        }
        std::vector<std::uint8_t> payload = rec.payload;
        if (rec.type == RecordType::STROKE_END) {
            StrokeEndPayload end;
            EXPECT_TRUE(decodeStrokeEnd(rec.payload, end));
            end.monoDurationMs = 0;
            end.interStrokePauseMs = 0;
            payload = encodeStrokeEnd(end);
        }
        out.push_back(static_cast<std::uint8_t>(rec.type));
        out.insert(out.end(), payload.begin(), payload.end());
    });
    return out;
}

int countReversals(const std::vector<Frame>& frames, float minRetreatPx = 0.5f) {
    std::vector<Vec> av;
    for (std::size_t i = 1; i < frames.size(); ++i) {
        if (frames[i - 1].hasTip && frames[i].hasTip && frames[i - 1].t >= kEdgeMs && frames[i].t <= kGestureMs - kEdgeMs) {
            av.push_back({frames[i].tip.x - frames[i - 1].tip.x, frames[i].tip.y - frames[i - 1].tip.y});
        }
    }
    int rev = 0;
    for (std::size_t i = 3; i < av.size(); ++i) {
        const float dx = av[i - 3].x + av[i - 2].x + av[i - 1].x;
        const float dy = av[i - 3].y + av[i - 2].y + av[i - 1].y;
        const float n = std::hypot(dx, dy);
        if (n > 1e-4f) {
            const float proj = (av[i].x * dx + av[i].y * dy) / n;
            if (proj < -minRetreatPx) {
                ++rev;
            }
        }
    }
    return rev;
}

float computeMaxReversalPx(const std::vector<Frame>& frames) {
    std::vector<Vec> av;
    for (std::size_t i = 1; i < frames.size(); ++i) {
        if (frames[i - 1].hasTip && frames[i].hasTip && frames[i - 1].t >= kEdgeMs && frames[i].t <= kGestureMs - kEdgeMs) {
            av.push_back({frames[i].tip.x - frames[i - 1].tip.x, frames[i].tip.y - frames[i - 1].tip.y});
        }
    }
    float maxRev = 0.0f;
    for (std::size_t i = 3; i < av.size(); ++i) {
        const float dx = av[i - 3].x + av[i - 2].x + av[i - 1].x;
        const float dy = av[i - 3].y + av[i - 2].y + av[i - 1].y;
        const float n = std::hypot(dx, dy);
        if (n > 1e-4f) {
            const float proj = (av[i].x * dx + av[i].y * dy) / n;
            if (proj < 0.0f) {
                maxRev = std::max(maxRev, -proj);
            }
        }
    }
    return maxRev;
}

struct ProdResult {
    Stats stats;
    int reversals = 0;
    float maxReversalPx = 0.0f;
    double cornerOvershootDp = 0.0;
    double postCornerErrorPx = 0.0;
    double liftJumpDp = 0.0;
    std::vector<std::uint8_t> journal;
};

struct StopResult {
    float overshootPx = 0.0f;
    float maxRetreatPx = 0.0f;
    bool journalExact = false;
};

StopResult runStopScenario(double displayHz, double sensorHz, bool abruptStop, unsigned seed) {
    constexpr float kDpPerPx = 1.5f;
    constexpr double kTotalMs = 480.0;
    const double frameMs = 1000.0 / displayHz;
    StopResult worst{};
    worst.journalExact = true;

    auto speedFn = [abruptStop](float t) -> float {
        const float r = ramp(t);
        if (abruptStop) return (t <= 300.0f) ? 1.5f * r : 0.0f;
        if (t <= 300.0f) return 1.5f * r;
        if (t <= 330.0f) {
            const float u = (t - 300.0f) / 30.0f;
            return 1.5f * (1.0f - u * u * (3.0f - 2.0f * u));
        }
        return 0.0f;
    };
    std::vector<double> xOfT;
    double x = 100.0;
    for (int ms = 0; ms <= static_cast<int>(kTotalMs); ++ms) {
        xOfT.push_back(x);
        x += speedFn(static_cast<float>(ms));
    }
    auto xAt = [&](double t) {
        const double k = std::clamp(t, 0.0, static_cast<double>(xOfT.size() - 1));
        const std::size_t i = static_cast<std::size_t>(k);
        const double a = k - static_cast<double>(i);
        return static_cast<float>(xOfT[i] + (xOfT[std::min(i + 1, xOfT.size() - 1)] - xOfT[i]) * a);
    };

    std::vector<es_raw_sample> raw;
    for (double nominal = 0.0; nominal <= kTotalMs; nominal += 1000.0 / sensorHz) {
        if (abruptStop && nominal > 300.0) break;
        es_raw_sample r{};
        r.sx = xAt(nominal);
        r.sy = 300.0f;
        r.t_ms = kT0 + nominal;
        r.pressure = -1.0f;
        r.touch_major = 12.0f;
        raw.push_back(r);
    }
    const float finalX = abruptStop ? raw.back().sx : static_cast<float>(xOfT.back());
    (void)seed;

    for (int phaseIdx = 0; phaseIdx < 4; ++phaseIdx) {
        const double phase = frameMs * (static_cast<double>(phaseIdx) / 4.0);
        std::vector<std::uint8_t> journals[2];
        for (int mode = 0; mode < 2; ++mode) {
            const bool usePred = (mode == 1);
            test::TempDir dir;
            TipBackend backend;
            es_config cfg{};
            cfg.budget_bytes = 64u * 1024u * 1024u;
            cfg.canvas_w = 1600;
            cfg.canvas_h = 800;
            cfg.dp_per_px = kDpPerPx;
            Engine eng(cfg, &backend);
            EXPECT_EQ(eng.glInit(), ES_OK);
            EXPECT_EQ(eng.openDocument(dir.path().c_str()), ES_OK);
            EXPECT_EQ(eng.setStabilization(0.25f), ES_OK);
            EXPECT_EQ(eng.setInputOptions(0.0f, true), ES_OK);
            EXPECT_EQ(eng.beginStroke(ES_BRUSH_PENCIL, 6.0f, 0xFF000000u, 1.0f, 7u, kView, &raw[0]), ES_OK);

            test::TipPredictorPort pred(kDpPerPx);
            pred.add(raw[0]);
            std::vector<es_raw_sample> predicted;
            std::vector<Frame> frames;
            std::size_t next = 1;
            double lastT = raw[0].t_ms;
            es_raw_sample lastRaw = raw[0];
            for (int n = 0;; ++n) {
                const double T = kT0 + 4.0 + phase + n * frameMs;
                if (T - kT0 > kTotalMs) break;
                std::vector<es_raw_sample> batch;
                while (next < raw.size() && raw[next].t_ms <= T - 4.0) batch.push_back(raw[next++]);
                if (!batch.empty()) {
                    eng.addStrokeSamples(batch.data(), static_cast<int>(batch.size()));
                    for (const auto& r : batch) pred.add(r);
                    lastT = batch.back().t_ms;
                    lastRaw = batch.back();
                }
                if (T - lastT >= 12.0) {
                    es_raw_sample tick = lastRaw;
                    tick.t_ms = T;
                    eng.addStrokeSamples(&tick, 1);
                }
                predicted.clear();
                if (usePred) {
                    pred.predict(T, lastT, predicted, frameMs);
                }
                eng.renderFront(kView, predicted.empty() ? nullptr : predicted.data(), static_cast<int>(predicted.size()));
                Frame f{};
                f.t = T - kT0;
                const auto& so = backend.lastScreenOnlyDabs();
                if (!so.empty()) { f.tip = {so.back().x, so.back().y}; f.hasTip = true; }
                else if (backend.hasWet) { f.tip = {backend.lastWet.x, backend.lastWet.y}; f.hasTip = true; }
                frames.push_back(f);
            }
            EXPECT_EQ(eng.endStroke(), ES_OK);
            journals[mode] = readJournalBytes(dir.path());
            if (usePred) {
                float maxTipX = finalX;
                float maxRetreat = 0.0f;
                for (std::size_t i = 0; i < frames.size(); ++i) {
                    if (!frames[i].hasTip) continue;
                    maxTipX = std::max(maxTipX, frames[i].tip.x);
                    if (i > 0 && frames[i - 1].hasTip && frames[i - 1].t >= kEdgeMs) {
                        const float dx = frames[i].tip.x - frames[i - 1].tip.x;
                        if (dx < 0.0f) maxRetreat = std::max(maxRetreat, -dx);
                    }
                }
                worst.overshootPx = std::max(worst.overshootPx, maxTipX - finalX);
                worst.maxRetreatPx = std::max(worst.maxRetreatPx, maxRetreat);
            }
        }
        if (journals[0].empty() || journals[0] != journals[1]) worst.journalExact = false;
    }
    return worst;
}

ProdResult runProduction(const Gesture& gs, double displayHz, double sensorHz, bool usePrediction, unsigned seed,
                         float cornerX = 700.0f, double cornerTimeMs = -1.0) {
    ProdResult res;
    const double frameMs = 1000.0 / displayHz;
    constexpr float kDpPerPx = 1.5f;

    test::TempDir dir;
    TipBackend backend;
    es_config cfg{};
    cfg.budget_bytes = 64u * 1024u * 1024u;
    cfg.canvas_w = 2600;
    cfg.canvas_h = 1000;
    cfg.dp_per_px = kDpPerPx;
    Engine eng(cfg, &backend);
    EXPECT_EQ(eng.glInit(), ES_OK);
    EXPECT_EQ(eng.openDocument(dir.path().c_str()), ES_OK);
    EXPECT_EQ(eng.setStabilization(0.25f), ES_OK);
    EXPECT_EQ(eng.setInputOptions(0.0f, true), ES_OK);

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
    auto timeOfS = [&](double ss) {
        const auto it = std::lower_bound(sOfT.begin(), sOfT.end(), ss);
        if (it == sOfT.begin()) return 0.0;
        if (it == sOfT.end()) return static_cast<double>(sOfT.size() - 1);
        const std::size_t i = static_cast<std::size_t>(it - sOfT.begin());
        const double d = sOfT[i] - sOfT[i - 1];
        return static_cast<double>(i - 1) + (d > 1e-9 ? (ss - sOfT[i - 1]) / d : 0.0);
    };

    std::mt19937 rng(seed);
    std::uniform_real_distribution<float> uni(-1.0f, 1.0f);
    const double phase = 2.0 * (uni(rng) * 0.5 + 0.5);
    std::vector<es_raw_sample> raw;
    for (double nominal = 0.0; nominal <= kGestureMs; nominal += 1000.0 / sensorHz) {
        const Vec p = fingerAt(nominal);
        double rep = nominal + (raw.empty() ? 0.0 : uni(rng) * 0.8);
        if (!raw.empty()) rep = std::max(rep, raw.back().t_ms - kT0 + 0.5);
        es_raw_sample r{};
        r.sx = p.x;
        r.sy = p.y;
        r.t_ms = kT0 + rep;
        r.pressure = -1.0f;
        r.touch_major = 12.0f;
        raw.push_back(r);
    }

    EXPECT_EQ(eng.beginStroke(ES_BRUSH_PENCIL, 6.0f, 0xFF000000u, 1.0f, 7u, kView, &raw[0]), ES_OK);
    test::TipPredictorPort pred(kDpPerPx);
    pred.add(raw[0]);

    std::vector<es_raw_sample> predicted;
    std::vector<Frame> frames;
    std::size_t next = 1;
    double lastT = raw[0].t_ms;
    es_raw_sample lastRaw = raw[0];
    const double firstFrame = kT0 + 4.0 + phase;

    for (int n = 0;; ++n) {
        const double T = firstFrame + n * frameMs;
        if (T - kT0 > kGestureMs) break;
        const double cut = 4.0 + uni(rng) * 2.0;
        std::vector<es_raw_sample> batch;
        while (next < raw.size() && raw[next].t_ms <= T - cut) batch.push_back(raw[next++]);
        if (!batch.empty()) {
            eng.addStrokeSamples(batch.data(), static_cast<int>(batch.size()));
            for (const auto& r : batch) pred.add(r);
            lastT = batch.back().t_ms;
            lastRaw = batch.back();
        }
        if (T - lastT >= 12.0) {
            es_raw_sample tick = lastRaw;
            tick.t_ms = T;
            eng.addStrokeSamples(&tick, 1);
        }
        predicted.clear();
        if (usePrediction) {
            pred.predict(T, lastT, predicted, frameMs);
        }
        eng.renderFront(kView, predicted.empty() ? nullptr : predicted.data(), static_cast<int>(predicted.size()));
        Frame f{};
        f.t = T - kT0;
        const auto& so = backend.lastScreenOnlyDabs();
        if (!so.empty()) { f.tip = {so.back().x, so.back().y}; f.hasTip = true; }
        else if (backend.hasWet) { f.tip = {backend.lastWet.x, backend.lastWet.y}; f.hasTip = true; }
        frames.push_back(f);
    }

    const Vec lastLiveTip = frames.empty() ? Vec{raw.back().sx, raw.back().sy} : frames.back().tip;
    EXPECT_EQ(eng.endStroke(), ES_OK);
    const Vec finalFinger = fingerAt(kGestureMs);
    res.liftJumpDp = std::hypot(finalFinger.x - lastLiveTip.x, finalFinger.y - lastLiveTip.y) / kDpPerPx;
    res.reversals = countReversals(frames);
    res.maxReversalPx = computeMaxReversalPx(frames);
    if (gs.path == "angle_90_freine" || gs.path == "angle_90_brutal") {
        double maxX = 0.0;
        double maxPostX = 0.0;
        for (const Frame& f : frames) {
            if (!f.hasTip) continue;
            maxX = std::max(maxX, static_cast<double>(f.tip.x));
            if (cornerTimeMs > 0.0 && f.t >= cornerTimeMs + 20.0) {
                maxPostX = std::max(maxPostX, static_cast<double>(f.tip.x));
            }
        }
        res.cornerOvershootDp = std::max(0.0, (maxX - cornerX) / kDpPerPx);
        res.postCornerErrorPx = std::max(0.0, maxPostX - cornerX);
    }
    res.journal = readJournalBytes(dir.path());

    for (std::size_t i = 1; i < frames.size(); ++i) {
        const Frame& a = frames[i - 1];
        const Frame& b = frames[i];
        if (!a.hasTip || !b.hasTip || a.t < kEdgeMs || b.t > kGestureMs - kEdgeMs) continue;
        const double ta = std::hypot(b.tip.x - a.tip.x, b.tip.y - a.tip.y);
        res.stats.adv.push_back(ta);
        const double sf = sAt(b.t);
        const float sTip = gs.geom.project(b.tip, static_cast<float>(sf - 400.0), static_cast<float>(sf + 100.0));
        res.stats.lag.push_back(b.t - timeOfS(static_cast<double>(sTip)));
    }
    return res;
}

} // namespace

TEST(TipEndToEnd, ProductionPipelineWithTipPredictor) {
    const Path line([](float u) { return Vec{100.0f + 2280.0f * u, 100.0f + 744.0f * u}; });
    const Path curve([](float u) {
        return Vec{100.0f + 2300.0f * u, 500.0f + 250.0f * std::sin(u * 6.2832f * 1.5f)};
    });
    const std::vector<Gesture> gestures = {
        {"droite", "1.5", line, [](float t) { return 1.5f * ramp(t); }, true},
        {"courbe", "1.5", curve, [](float t) { return 1.5f * ramp(t); }, true},
    };
    const struct { double displayHz, sensorHz; } modes[] = {
        {60.0, 120.0},
        {90.0, 120.0},
        {120.0, 240.0},
        {144.0, 240.0},
    };

    std::printf("\nPipeline de production (USE_DISPLAY_RESAMPLING=false + TipPredictor + preview pont direct)\n"
                "%-5s %-6s %-6s | %5s %5s %5s %4s %6s | %5s %5s %5s %4s %6s | journal\n",
                "Hz", "capt", "chemin", "OFF r", "lg50", "lg90", "rec", "sautDp", "ON r", "lg50", "lg90", "rec", "sautDp");
    for (const auto& m : modes) {
        for (const auto& gs : gestures) {
            const ProdResult off = runProduction(gs, m.displayHz, m.sensorHz, false, 701u);
            const ProdResult on = runProduction(gs, m.displayHz, m.sensorHz, true, 701u);
            const bool journalExact = !off.journal.empty() && off.journal == on.journal;
            std::printf("%3.0fHz %4.0fHz %-6s | %5.2f %5.1f %5.1f %4d %6.2f | %5.2f %5.1f %5.1f %4d %6.2f | %s\n",
                        m.displayHz, m.sensorHz, gs.path.c_str(),
                        ratio(off.stats.adv), pct(off.stats.lag, 0.5), pct(off.stats.lag, 0.9), off.reversals, off.liftJumpDp,
                        ratio(on.stats.adv), pct(on.stats.lag, 0.5), pct(on.stats.lag, 0.9), on.reversals, on.liftJumpDp,
                        journalExact ? "IDENTIQUE" : "DIVERGENT");
            EXPECT_TRUE(journalExact) << m.displayHz << " Hz " << gs.path;
            EXPECT_EQ(on.reversals, 0) << m.displayHz << " Hz " << gs.path;
            EXPECT_LE(ratio(on.stats.adv), 1.4) << m.displayHz << " Hz " << gs.path;
            EXPECT_GE(pct(on.stats.lag, 0.5), -6.0) << m.displayHz << " Hz " << gs.path;
            EXPECT_LE(pct(on.stats.lag, 0.5), pct(off.stats.lag, 0.5) + 0.5) << m.displayHz << " Hz " << gs.path;
        }
    }

    // 1. Coin réaliste avec freinage humain : smoothstep 1,5 -> 0,12 px/ms sur 100 ms avant le sommet (t = 400 ms).
    auto speedFreine = [](float t) {
        if (t <= 300.0f) return 1.5f * ramp(t);
        if (t <= 400.0f) {
            const float u = (t - 300.0f) / 100.0f;
            const float k = u * u * (3.0f - 2.0f * u);
            return 1.5f + (0.12f - 1.5f) * k;
        }
        if (t <= 500.0f) {
            const float u = (t - 400.0f) / 100.0f;
            const float k = u * u * (3.0f - 2.0f * u);
            return 0.12f + (1.5f - 0.12f) * k;
        }
        return 1.5f;
    };
    double sCorner = 0.0;
    for (int ms = 0; ms < 400; ++ms) sCorner += speedFreine(static_cast<float>(ms));
    const float cornerFreineX = 100.0f + static_cast<float>(sCorner);
    const Path pathFreine([sCorner](float u) {
        const float s = static_cast<float>(sCorner);
        return u <= 0.5f
            ? Vec{100.0f + 2.0f * s * u, 300.0f}
            : Vec{100.0f + s, 300.0f + 2.0f * s * (u - 0.5f)};
    });
    const Gesture cornerFreine{"angle_90_freine", "1.5", pathFreine, speedFreine, true};
    for (const auto& m : modes) {
        const ProdResult off = runProduction(cornerFreine, m.displayHz, m.sensorHz, false, 701u, cornerFreineX, 400.0);
        const ProdResult on = runProduction(cornerFreine, m.displayHz, m.sensorHz, true, 701u, cornerFreineX, 400.0);
        const bool journalExact = !off.journal.empty() && off.journal == on.journal;
        std::printf("%3.0fHz %4.0fHz %-15s | depass=%.2fdp (OFF %.2fdp) rec=%d maxRec=%.2fpx (OFF %d) | %s\n",
                    m.displayHz, m.sensorHz, "angle_90_freine", on.cornerOvershootDp, off.cornerOvershootDp,
                    on.reversals, on.maxReversalPx, off.reversals, journalExact ? "IDENTIQUE" : "DIVERGENT");
        EXPECT_TRUE(journalExact) << m.displayHz << " Hz angle_90_freine";
        EXPECT_LE(on.cornerOvershootDp, 2.5) << m.displayHz << " Hz angle_90_freine";
        EXPECT_LE(on.reversals, 1) << m.displayHz << " Hz angle_90_freine";
        EXPECT_LE(on.maxReversalPx, 1.5f) << m.displayHz << " Hz angle_90_freine";
    }

    // 2. Coin brutal sans freinage (1,5 px/ms constant) : journal intact, dépassement borné, retour rapide.
    const Path pathBrutal([](float u) {
        return u <= 0.5f
            ? Vec{100.0f + 1200.0f * u, 300.0f}
            : Vec{700.0f, 300.0f + 1200.0f * (u - 0.5f)};
    });
    auto speedBrutal = [](float t) { return 1.5f * ramp(t); };
    double sBrutal = 0.0;
    double cornerBrutalT = 0.0;
    for (int ms = 0; ms <= static_cast<int>(kGestureMs); ++ms) {
        if (sBrutal >= 600.0) { cornerBrutalT = static_cast<double>(ms); break; }
        sBrutal += speedBrutal(static_cast<float>(ms));
    }
    const Gesture cornerBrutal{"angle_90_brutal", "1.5", pathBrutal, speedBrutal, true};
    for (const auto& m : modes) {
        const ProdResult off = runProduction(cornerBrutal, m.displayHz, m.sensorHz, false, 701u, 700.0f, cornerBrutalT);
        const ProdResult on = runProduction(cornerBrutal, m.displayHz, m.sensorHz, true, 701u, 700.0f, cornerBrutalT);
        const bool journalExact = !off.journal.empty() && off.journal == on.journal;
        const double maxBoundDp = (m.displayHz <= 90.0) ? 14.0 : 9.0;
        std::printf("%3.0fHz %4.0fHz %-15s | depass=%.2fdp post=%.2fpx (OFF %.2fdp) | %s\n",
                    m.displayHz, m.sensorHz, "angle_90_brutal", on.cornerOvershootDp, on.postCornerErrorPx,
                    off.cornerOvershootDp, journalExact ? "IDENTIQUE" : "DIVERGENT");
        EXPECT_TRUE(journalExact) << m.displayHz << " Hz angle_90_brutal";
        EXPECT_LE(on.cornerOvershootDp, maxBoundDp) << m.displayHz << " Hz angle_90_brutal";
        EXPECT_LE(on.postCornerErrorPx, 2.0) << m.displayHz << " Hz angle_90_brutal";
    }

    // 3. Arrêts rapides (pire cas sur 4 phases écran/capteur) : freinage 30 ms et arrêt net sans nouvel événement.
    for (const auto& m : modes) {
        const StopResult s30 = runStopScenario(m.displayHz, m.sensorHz, false, 701u);
        const StopResult s0 = runStopScenario(m.displayHz, m.sensorHz, true, 701u);
        std::printf("%3.0fHz %4.0fHz %-15s | depass=%.2fpx recMax=%.2fpx | %s\n",
                    m.displayHz, m.sensorHz, "arret_30ms", s30.overshootPx, s30.maxRetreatPx,
                    s30.journalExact ? "IDENTIQUE" : "DIVERGENT");
        std::printf("%3.0fHz %4.0fHz %-15s | depass=%.2fpx recMax=%.2fpx | %s\n",
                    m.displayHz, m.sensorHz, "arret_0ms", s0.overshootPx, s0.maxRetreatPx,
                    s0.journalExact ? "IDENTIQUE" : "DIVERGENT");
        EXPECT_TRUE(s30.journalExact) << m.displayHz << " Hz arret_30ms";
        EXPECT_TRUE(s0.journalExact) << m.displayHz << " Hz arret_0ms";
        EXPECT_LE(s30.overshootPx, (m.displayHz <= 90.0) ? 12.0f : 6.0f) << m.displayHz << " Hz arret_30ms depass";
        EXPECT_LE(s30.maxRetreatPx, (m.displayHz <= 90.0) ? 12.0f : 7.5f) << m.displayHz << " Hz arret_30ms rec";
        EXPECT_LE(s0.overshootPx, (m.displayHz <= 90.0) ? 28.0f : 20.0f) << m.displayHz << " Hz arret_0ms depass";
        EXPECT_LE(s0.maxRetreatPx, (m.displayHz <= 90.0) ? 19.0f : 12.0f) << m.displayHz << " Hz arret_0ms rec";
    }
}

TEST(TipEndToEnd, GoldenParityWithKotlinTipPredictor) {
    struct ExpectedPt { float x, y; double tMs; };
    auto mk = [](float x, float y, double t) {
        es_raw_sample s{};
        s.sx = x; s.sy = y; s.t_ms = t; s.pressure = 0.5f; s.touch_major = -1.0f;
        return s;
    };
    auto checkVec = [](const std::vector<es_raw_sample>& actual, const std::vector<ExpectedPt>& expected, const char* tag) {
        ASSERT_EQ(actual.size(), expected.size()) << tag;
        for (std::size_t i = 0; i < expected.size(); ++i) {
            EXPECT_NEAR(actual[i].sx, expected[i].x, 1e-3f) << tag << " [" << i << "].x";
            EXPECT_NEAR(actual[i].sy, expected[i].y, 1e-3f) << tag << " [" << i << "].y";
            EXPECT_NEAR(actual[i].t_ms, expected[i].tMs, 1e-3) << tag << " [" << i << "].t";
        }
    };
    auto verifyRate = [&](double hz, const std::vector<std::pair<std::string, std::vector<ExpectedPt>>>& exp) {
        auto findExp = [&](const std::string& key) -> const std::vector<ExpectedPt>& {
            for (const auto& kv : exp) if (kv.first == key) return kv.second;
            ADD_FAILURE() << "missing key " << key;
            static const std::vector<ExpectedPt> kEmpty;
            return kEmpty;
        };
        const double period = 1000.0 / hz;
        test::TipPredictorPort pred(1.5f);
        std::vector<es_raw_sample> out;
        for (int i = 0; i < 6; ++i) {
            const double t = i * 8.0;
            pred.add(mk(static_cast<float>(t), 100.0f, t));
            pred.predict(t + 8.0, t, out, period);
            if (i == 2) checkVec(out, findExp("start_2"), "start_2");
            else if (i == 5) checkVec(out, findExp("straight_5"), "straight_5");
        }
        const float r = 150.0f, cx = 40.0f, cy = 250.0f;
        for (int i = 1; i <= 12; ++i) {
            const double t = 40.0 + i * 8.0;
            const float a = static_cast<float>(-1.57079632679 + (i * 8.0) / r);
            pred.add(mk(cx + r * std::cos(a), cy + r * std::sin(a), t));
            pred.predict(t + 8.0, t, out, period);
            if (i == 12) checkVec(out, findExp("curve_12"), "curve_12");
        }
        pred.reset();
        float x = 0.0f;
        double t = 0.0;
        for (int i = 0; i < 10; ++i) {
            x += 12.0f;
            t = i * 8.0;
            pred.add(mk(x, 100.0f, t));
            pred.predict(t + 8.0, t, out, period);
        }
        const float brakeV[] = {1.1f, 0.7f, 0.3f, 0.05f};
        for (int i = 0; i < 4; ++i) {
            x += brakeV[i] * 8.0f;
            t += 8.0;
            pred.add(mk(x, 100.0f, t));
            pred.predict(t + 8.0, t, out, period);
            if (i == 1) checkVec(out, findExp("brake_1"), "brake_1");
            else if (i == 3) checkVec(out, findExp("brake_3"), "brake_3");
        }
        pred.reset();
        double kx = 0.0, kt = 0.0, kv = 1.5;
        for (int i = 0; i < 10; ++i) {
            kx += kv * 8.0;
            kt = i * 8.0;
            pred.add(mk(static_cast<float>(kx), 100.0f, kt));
            pred.predict(kt + 8.0, kt, out, period);
        }
        for (int i = 0; i < 3; ++i) {
            kv *= 0.82;
            kx += kv * 8.0;
            kt += 8.0;
            pred.add(mk(static_cast<float>(kx), 100.0f, kt));
            pred.predict(kt + 8.0, kt, out, period);
            const std::string key = "kin_brake_" + std::to_string(i + 1);
            checkVec(out, findExp(key), key.c_str());
        }
        pred.reset();
        for (int i = 0; i < 10; ++i) {
            const double ti = i * 8.0;
            pred.add(mk(static_cast<float>(ti * 1.5), 100.0f, ti));
            pred.predict(ti + 8.0, ti, out, period);
            if (i == 9) checkVec(out, findExp("fast_9"), "fast_9");
        }
        pred.predict(72.0 + 16.0, 72.0, out, period);
        checkVec(out, findExp("abrupt_16"), "abrupt_16");
        pred.predict(72.0 + 24.0, 72.0, out, period);
        checkVec(out, findExp("abrupt_24"), "abrupt_24");
        pred.predict(72.0 + 32.0, 72.0, out, period);
        checkVec(out, findExp("abrupt_32"), "abrupt_32");
        pred.predict(72.0 + 56.0, 72.0, out, period);
        checkVec(out, findExp("abrupt_56"), "abrupt_56");
    };

    verifyRate(60.0, {
        {"start_2", {{19.0f, 100.0f, 28.0}}},
        {"straight_5", {{47.5f, 100.0f, 52.0}}},
        {"curve_12", {{134.54102f, 132.95807f, 142.0}, {139.11894f, 136.81401f, 148.0}}},
        {"brake_1", {{142.09155f, 100.0f, 94.0}}},
        {"brake_3", {}},
        {"kin_brake_1", {{147.61792f, 100.0f, 92.0}}},
        {"kin_brake_2", {{147.61792f, 100.0f, 100.0}}},
        {"kin_brake_3", {{147.61792f, 100.0f, 108.0}}},
        {"fast_9", {{126.0f, 100.0f, 84.0}}},
        {"abrupt_16", {{131.93292f, 100.0f, 89.7}}},
        {"abrupt_24", {{122.83007f, 100.0f, 89.7}}},
        {"abrupt_32", {{114.67353f, 100.0f, 89.7}}},
        {"abrupt_56", {}},
    });
    verifyRate(120.0, {
        {"start_2", {{17.30208f, 100.0f, 26.0}}},
        {"straight_5", {{45.05208f, 100.0f, 50.0}}},
        {"curve_12", {{133.76318f, 132.33336f, 141.0}, {137.61015f, 135.50839f, 146.0}}},
        {"brake_1", {{141.72147f, 100.0f, 93.0}}},
        {"brake_3", {}},
        {"kin_brake_1", {{144.88792f, 100.0f, 90.0}}},
        {"kin_brake_2", {{144.88792f, 100.0f, 98.0}}},
        {"kin_brake_3", {}},
        {"fast_9", {{123.0f, 100.0f, 82.0}}},
        {"abrupt_16", {{123.51953f, 100.0f, 84.083}}},
        {"abrupt_24", {{114.98379f, 100.0f, 84.083}}},
        {"abrupt_32", {}},
        {"abrupt_56", {}},
    });
}

} // namespace
} // namespace esquisse
