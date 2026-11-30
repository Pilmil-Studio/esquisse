// Banc « le trait avance par sauts » : simule l'appli (gestes au doigt à ~120 Hz avec gigue, livrés par lots à
// chaque image de 60 Hz à addStrokeSamples (= es_stroke_add), battement qui répète le dernier point après >= 12 ms sans événement,
// puis renderFront) et mesure à chaque image la pointe AFFICHÉE (dernier tampon committed, ou dernier tampon
// de l'écran seul = provisoire + queue vive) contre le doigt réel. Gestes fabriqués, aucune donnée réelle.
#include "../doc/test_temp_dir.hpp"
#include "../core/FakeBackend.hpp"
#include "core/Engine.hpp"
#include "esquisse_engine.h"   // es_config, es_raw_sample, ES_BRUSH_PENCIL
#include "input/InputStage.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <map>
#include <random>
#include <string>
#include <vector>

namespace esquisse {
namespace {

constexpr float kView[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
constexpr double kT0 = 1000.0;
constexpr double kFrameMs = 1000.0 / 60.0;

// Backend qui retient la dernière position de tampon stampée (committed) et la queue de l'écran seul.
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

// Géométrie paramétrée par l'abscisse curviligne s (table numérique : une seule fonction c(u) par geste).
struct Path {
    std::vector<float> cum;
    std::vector<Vec> pts;
    explicit Path(const std::function<Vec(float)>& c, int n = 6000) {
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
};

struct Gesture {
    std::string name;
    Path path;
    std::function<float(float)> speed;   // px/ms en fonction du temps depuis la pose (ms)
};

float rampUp(float t) { return std::min(1.0f, 0.15f + t / 120.0f); }

Vec polyline(const std::vector<Vec>& v, float u) {
    const float f = u * static_cast<float>(v.size() - 1);
    const std::size_t i = std::min<std::size_t>(static_cast<std::size_t>(f), v.size() - 2);
    const float a = f - static_cast<float>(i);
    return {v[i].x + (v[i + 1].x - v[i].x) * a, v[i].y + (v[i + 1].y - v[i].y) * a};
}

std::vector<Gesture> makeGestures() {
    std::vector<Gesture> g;
    auto line = [](float len) {
        return Path([len](float u) { return Vec{200.0f + 0.94f * len * u, 300.0f + 0.34f * len * u}; });
    };
    g.push_back({"ligne 0,2 px/ms", line(120), [](float t) { return 0.2f * rampUp(t); }});
    g.push_back({"ligne 0,6 px/ms", line(500), [](float t) { return 0.6f * rampUp(t); }});
    g.push_back({"ligne 1,5 px/ms", line(900), [](float t) { return 1.5f * rampUp(t); }});
    g.push_back({"ligne 3 px/ms", line(1100), [](float t) { return 3.0f * rampUp(t); }});
    g.push_back({"ligne ralentie 2>0,2>2", line(700), [](float t) {
        return (1.1f + 0.9f * std::cos(t / 330.0f)) * rampUp(t) + 0.2f; }});
    g.push_back({"cercle r150", Path([](float u) {
        const float a = u * 6.2832f * 1.1f; return Vec{600.0f + 150.0f * std::cos(a), 500.0f + 150.0f * std::sin(a)}; }),
        [](float t) { return (0.5f + 0.3f * std::sin(t / 500.0f)) * rampUp(t); }});
    g.push_back({"S", Path([](float u) {
        const float a = u * 6.2832f; return u < 0.5f
            ? Vec{400.0f + 110.0f * std::sin(a), 300.0f + 110.0f - 110.0f * std::cos(a)}
            : Vec{400.0f - 110.0f * std::sin(a), 300.0f + 330.0f - 110.0f * std::cos(a) + 0.0f}; }),
        [](float t) { return 0.7f * rampUp(t); }});
    g.push_back({"zigzag lent", Path([](float u) {
        return polyline({{300, 300}, {400, 330}, {320, 400}, {430, 440}, {340, 520}, {450, 540}}, u); }),
        [](float t) { return 0.3f * rampUp(t); }});
    g.push_back({"ecriture", Path([](float u) {
        const float a = u * 6.2832f * 4.0f; return Vec{300.0f + 22.0f * a - 38.0f * std::sin(a), 400.0f - 38.0f * std::cos(a)}; }),
        [](float t) { return (0.8f + 0.5f * std::sin(t / 260.0f)) * rampUp(t); }});
    return g;
}

struct FrameRec {
    double t;
    Vec finger;      // doigt réel sans bruit
    Vec tip;         // pointe affichée
    bool hasTip;
    int batchN = 0;  // échantillons reçus dans l'image
    bool tick = false;
    int emitted;     // échantillons émis par l'étage d'entrée dans l'image
    InputStage::Outcome lastOutcome;
    bool tailOff;    // queue vive désactivée (hasPendingFirst / corde)
    bool pending;
};

// Conditions de livraison des événements.
struct Scenario {
    const char* name;
    double sensorHz = 120.0;
    float jitterMs = 2.0f;       // gigue d'horodatage de chaque échantillon
    double cutMs = 0.0;          // les événements plus récents que (image - cutMs) ne sont livrés qu'à l'image suivante
    float frameJitterMs = 0.0f;  // gigue de l'instant d'image
};

struct Result {
    std::string name;
    float level;
    int frames = 0;
    double fingerAdv = 0, tipP10 = 0, tipP50 = 0, tipP90 = 0, tipMax = 0;
    int stalls = 0, jumps = 0, stallThenJump = 0, tailOffFrames = 0;
    double lagMean = 0, lagMax = 0;
    int onsetFrames = 0;      // images sans aucune pointe affichée au début du trait
    double onsetPx = 0;       // distance déjà parcourue par le doigt quand la pointe apparaît
    std::map<int, int> stallReasons;   // Outcome du dernier échantillon d'une image figée
};

Result runGesture(const Gesture& gs, float level, const Scenario& sc, bool tailAtStart, bool dumpReasons) {
    test::TempDir dir;
    TipBackend backend;
    es_config cfg{};
    cfg.budget_bytes = 64u * 1024u * 1024u;
    cfg.canvas_w = 1400;
    cfg.canvas_h = 1000;
    cfg.dp_per_px = 1.5f;
    Engine eng(cfg, &backend);
    EXPECT_EQ(eng.glInit(), ES_OK);
    EXPECT_EQ(eng.openDocument(dir.path().c_str()), ES_OK);
    EXPECT_EQ(eng.setStabilization(level), ES_OK);
    eng.setTailFromPendingStart(tailAtStart);

    // Temps du geste : intégration de la vitesse jusqu'au bout du chemin.
    std::vector<double> sOfT;   // s à chaque ms
    float s = 0.0f;
    for (int ms = 0; s < gs.path.length() && ms < 6000; ++ms) {
        sOfT.push_back(s);
        s += gs.speed(static_cast<float>(ms));
    }
    const double totalMs = static_cast<double>(sOfT.size());
    auto finger = [&](double tRel) {
        const double k = std::clamp(tRel, 0.0, totalMs - 1.0);
        const std::size_t i = static_cast<std::size_t>(k);
        const double a = k - static_cast<double>(i);
        const double ss = sOfT[i] + (sOfT[std::min(i + 1, sOfT.size() - 1)] - sOfT[i]) * a;
        return gs.path.at(static_cast<float>(ss));
    };

    std::mt19937 rng(12345);
    std::uniform_real_distribution<float> tremor(-1.0f, 1.0f), jitter(-2.0f, 2.0f);
    std::vector<es_raw_sample> raw;
    for (double nominal = 0.0; nominal <= totalMs; nominal += 1000.0 / sc.sensorHz) {
        double t = nominal + (raw.empty() ? 0.0 : jitter(rng) * sc.jitterMs / 2.0f);
        if (!raw.empty()) t = std::max(t, raw.back().t_ms - kT0 + 1.0);
        const Vec p = finger(t);
        es_raw_sample r{};
        r.sx = p.x + tremor(rng);
        r.sy = p.y + tremor(rng);
        r.t_ms = kT0 + t;
        r.pressure = -1.0f;
        r.touch_major = 12.0f;
        raw.push_back(r);
    }

    // Miroir de l'étage d'entrée (même profil, mêmes échantillons) pour lire ses décisions.
    InputStage mirror;
    {
        InputProfile pr = InputProfile::fromStabilization(level);
        RawSample f{raw[0].sx, raw[0].sy, raw[0].t_ms, -1.0f, 12.0f, 0.0f, 0.0f};
        mirror.begin(f, pr, kView, 1.5f);
    }
    auto feedMirror = [&](const es_raw_sample& r, int& emitted, InputStage::Outcome& oc) {
        std::vector<StrokeSample> out;
        mirror.add(RawSample{r.sx, r.sy, r.t_ms, r.pressure, r.touch_major, r.tilt, r.orientation}, out);
        emitted += static_cast<int>(out.size());
        oc = mirror.lastOutcome();
    };

    EXPECT_EQ(eng.beginStroke(ES_BRUSH_PENCIL, 6.0f, 0xFF000000u, 1.0f, 7u, kView, &raw[0]), ES_OK);

    std::vector<FrameRec> frames;
    std::size_t next = 1;
    double lastT = raw[0].t_ms;
    es_raw_sample lastRaw = raw[0];
    const double firstFrame = kT0 + 5.0;
    for (int n = 0;; ++n) {
        const double T = firstFrame + n * kFrameMs + (sc.frameJitterMs > 0 ? jitter(rng) * sc.frameJitterMs / 2.0f : 0.0);
        if (T - kT0 > totalMs + kFrameMs) break;
        std::vector<es_raw_sample> batch;
        while (next < raw.size() && raw[next].t_ms <= T - sc.cutMs) batch.push_back(raw[next++]);
        int emitted = 0;
        bool didTick = false;
        InputStage::Outcome oc = InputStage::Outcome::None;
        if (!batch.empty()) {
            eng.addStrokeSamples(batch.data(), static_cast<int>(batch.size()));
            for (const auto& r : batch) feedMirror(r, emitted, oc);
            lastT = batch.back().t_ms;
            lastRaw = batch.back();
        }
        if (T - lastT >= 12.0) {   // battement de l'appli
            didTick = true;
            es_raw_sample tick = lastRaw;
            tick.t_ms = T;
            eng.addStrokeSamples(&tick, 1);
            feedMirror(tick, emitted, oc);
        }
        eng.renderFront(kView, nullptr, 0);
        FrameRec fr{};
        fr.t = T - kT0;
        fr.finger = finger(T - kT0);
        const auto& so = backend.lastScreenOnlyDabs();
        if (!so.empty()) { fr.tip = {so.back().x, so.back().y}; fr.hasTip = true; }
        else if (backend.hasWet) { fr.tip = {backend.lastWet.x, backend.lastWet.y}; fr.hasTip = true; }
        fr.emitted = emitted;
        fr.batchN = static_cast<int>(batch.size());
        fr.tick = didTick;
        fr.lastOutcome = oc;
        fr.pending = mirror.hasPendingFirst();
        fr.tailOff = mirror.stringPullDp() > 0.0f || mirror.hasPendingFirst();
        frames.push_back(fr);
    }
    eng.endStroke();

    if (std::getenv("ESQ_TIP_TRACE") != nullptr && gs.name == std::getenv("ESQ_TIP_TRACE")) {
        for (std::size_t i = 1; i < frames.size(); ++i) {
            const double fa = std::hypot(frames[i].finger.x - frames[i - 1].finger.x, frames[i].finger.y - frames[i - 1].finger.y);
            const double ta = std::hypot(frames[i].tip.x - frames[i - 1].tip.x, frames[i].tip.y - frames[i - 1].tip.y);
            std::printf("  img %3zu t=%7.1f doigt+%5.2f pointe+%5.2f lot=%d tick=%d emis=%d oc=%d lag=%5.2f\n", i, frames[i].t, fa, ta,
                        frames[i].batchN, frames[i].tick ? 1 : 0, frames[i].emitted, static_cast<int>(frames[i].lastOutcome),
                        std::hypot(frames[i].tip.x - frames[i].finger.x, frames[i].tip.y - frames[i].finger.y));
        }
    }
    Result res;
    res.name = gs.name;
    res.level = level;
    for (std::size_t i = 0; i < frames.size(); ++i) {
        if (frames[i].hasTip) {
            res.onsetFrames = static_cast<int>(i);
            res.onsetPx = std::hypot(frames[i].finger.x - frames[0].finger.x, frames[i].finger.y - frames[0].finger.y);
            break;
        }
    }
    std::vector<double> tipAdv;
    std::vector<char> stallFlag;
    double sumTip = 0, sumFing = 0, lagSum = 0;
    int lagN = 0;
    // Le tout début (filtre en montée, la pointe passe de la queue du départ au point émis) est jugé par onsetFrames.
    for (std::size_t i = static_cast<std::size_t>(res.onsetFrames) + 4; i < frames.size(); ++i) {
        if (!frames[i].hasTip || !frames[i - 1].hasTip) continue;
        const double fa = std::hypot(frames[i].finger.x - frames[i - 1].finger.x, frames[i].finger.y - frames[i - 1].finger.y);
        const double ta = std::hypot(frames[i].tip.x - frames[i - 1].tip.x, frames[i].tip.y - frames[i - 1].tip.y);
        tipAdv.push_back(ta);
        stallFlag.push_back(fa > 2.0 && ta < 0.3 ? 1 : 0);
        sumTip += ta;
        sumFing += fa;
        const double lag = std::hypot(frames[i].tip.x - frames[i].finger.x, frames[i].tip.y - frames[i].finger.y);
        lagSum += lag;
        ++lagN;
        res.lagMax = std::max(res.lagMax, lag);
        if (frames[i].tailOff) ++res.tailOffFrames;
        if (fa > 2.0 && ta < 0.3) {
            ++res.stalls;
            if (dumpReasons) ++res.stallReasons[static_cast<int>(frames[i].lastOutcome) + (frames[i].pending ? 100 : 0)];
        }
    }
    res.frames = static_cast<int>(tipAdv.size());
    if (!tipAdv.empty()) {
        const double mean = sumTip / static_cast<double>(tipAdv.size());
        for (std::size_t k = 0; k < tipAdv.size(); ++k) {
            if (tipAdv[k] > 2.0 * mean) {
                ++res.jumps;
                if (k > 0 && stallFlag[k - 1]) ++res.stallThenJump;
            }
        }
        std::vector<double> sorted = tipAdv;
        std::sort(sorted.begin(), sorted.end());
        res.tipP10 = sorted[sorted.size() / 10];
        res.tipP50 = sorted[sorted.size() / 2];
        res.tipP90 = sorted[sorted.size() * 9 / 10];
        res.tipMax = sorted.back();
        res.fingerAdv = sumFing / static_cast<double>(tipAdv.size());
        res.lagMean = lagSum / lagN;
    }
    return res;
}

const std::vector<Scenario>& scenarios() {
    static const std::vector<Scenario> v = {
        {"120Hz gigue2", 120.0, 2.0f, 0.0, 0.0f},
        {"120Hz coupe5 imgjit3", 120.0, 2.0f, 5.0, 3.0f},
        {"100Hz gigue3", 100.0, 3.0f, 0.0, 0.0f},
        {"90Hz coupe5", 90.0, 3.0f, 5.0, 0.0f},
        {"60Hz", 60.0, 2.0f, 0.0, 0.0f},
    };
    return v;
}

void printHeader() {
    std::printf("%-24s %4s %-5s %5s %6s | %5s %5s %5s %6s | %6s %5s %5s | %6s %6s | %4s %6s\n", "geste", "lis%",
                "queue", "imgs", "doigt", "p10", "p50", "p90", "max", "figees", "sauts", "fig>s", "retard", "r.max",
                "dem", "dem px");
}

void printRow(const Result& r, bool tailAtStart) {
    std::printf("%-24s %4.0f %-5s %5d %6.2f | %5.2f %5.2f %5.2f %6.2f | %6d %5d %5d | %6.2f %6.2f | %4d %6.1f\n",
                r.name.c_str(), r.level * 100.0f, tailAtStart ? "debut" : "base", r.frames, r.fingerAdv, r.tipP10,
                r.tipP50, r.tipP90, r.tipMax, r.stalls, r.jumps, r.stallThenJump, r.lagMean, r.lagMax,
                r.onsetFrames, r.onsetPx);
}

// Colonnes : doigt = avancée moyenne du doigt par image (px) ; p10/p50/p90/max = avancée de la pointe par image ;
// figees = images où la pointe avance < 0,3 px alors que le doigt avance > 2 px ; sauts = images où la pointe avance
// > 2x sa moyenne ; fig>s = image figée suivie directement d'un saut ; retard = distance pointe-doigt réel (moyenne,
// max) ; dem = images sans aucune pointe au début du trait, dem px = chemin déjà fait par le doigt à ce moment.
// Les statistiques ignorent les 4 images qui suivent l'apparition de la pointe (filtre en montée).
// Critère (livraison régulière 120 Hz, queue vive dès le début activée, lissage 25 %) : 0 image figée,
// 0 figée suivie d'un saut, pointe visible au plus tard à la 2e image. Les autres lignes sont informatives.
// ESQ_TIP_VERBOSE=1 : tous les scénarios et les causes d'images figées ; ESQ_TIP_TRACE=<geste> : trace par image.
TEST(TipSmoothness, GesturesAtFingerRate) {
    const bool verbose = std::getenv("ESQ_TIP_VERBOSE") != nullptr;
    for (const Scenario& sc : scenarios()) {
        if (!verbose && sc.sensorHz != 120.0) continue;
        std::printf("=== %s\n", sc.name);
        printHeader();
        for (const Gesture& gs : makeGestures()) {
            for (float level : {0.0f, 0.25f, 0.5f}) {
                for (bool tailAtStart : {false, true}) {
                    const Result r = runGesture(gs, level, sc, tailAtStart, verbose);
                    printRow(r, tailAtStart);
                    for (const auto& kv : r.stallReasons)
                        std::printf("      cause figee: outcome=%d pendingFirst=%d : %d images\n", kv.first % 100,
                                    kv.first / 100, kv.second);
                    if (tailAtStart && level == 0.25f && sc.sensorHz == 120.0 && sc.cutMs == 0.0) {
                        EXPECT_EQ(r.stalls, 0) << r.name;
                        EXPECT_EQ(r.stallThenJump, 0) << r.name;
                        EXPECT_LE(r.onsetFrames, 2) << r.name;
                    }
                }
            }
        }
    }
}

} // namespace
} // namespace esquisse
