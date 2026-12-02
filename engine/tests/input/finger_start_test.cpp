// Début de trait au doigt : pose, quasi-immobilité avec touchMajor qui grandit, puis accélération ;
// et appui bref sans mouvement. Gestes fabriqués (pas d'export réel).
#include "brush/StrokeBuilder.hpp"
#include "input/InputStage.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <vector>

namespace esquisse {
namespace {

// Zoom 0,575, feuille décalée : canvas = (écran - origine) / 0,575.
constexpr float kZoom = 0.575f;
constexpr float kView[9] = {1.0f / kZoom, 0.0f, -602.0f / kZoom,
                            0.0f, 1.0f / kZoom, 0.0f,
                            0.0f, 0.0f, 1.0f};
constexpr float kDpPerPx = 1.5f;
// Dépassement toléré du rayon de départ sur la médiane du trait (invisible en dessous de quelques %).
constexpr float kBlobTolerance = 1.02f;

BrushParams pencil() {
    BrushParams p = presetParams(BrushPreset::Pencil);
    p.baseRadius = 16.0f;
    return p;
}

std::vector<BrushSample> runInput(const std::vector<RawSample>& raws, bool flush) {
    InputStage in;
    in.begin(raws.front(), InputProfile{}, kView, kDpPerPx);
    std::vector<StrokeSample> out;
    for (std::size_t i = 1; i < raws.size(); ++i) in.add(raws[i], out);
    if (flush) in.flushPending(out);
    in.end();
    std::vector<BrushSample> bs;
    for (const auto& s : out) bs.push_back({s.x, s.y, s.t, s.pressure, s.tilt, s.orientation});
    return bs;
}

// Doigt réaliste : `restMs` d'immobilité (tremblement < 0,4 px, touchMajor 4 → 9 px), puis accélération
// jusqu'à vitesseMax (px écran / ms) en `rampMs`, puis vitesse constante. Échantillons à 120 Hz.
std::vector<RawSample> fingerStroke(float restMs, float rampMs, float speedMax, float totalMs = 400.0f) {
    std::vector<RawSample> r;
    float x = 900.0f, y = 600.0f;
    for (float t = 0.0f; t <= totalMs; t += 8.0f) {
        float tm = 4.0f + 5.0f * std::min(1.0f, t / std::max(restMs, 1.0f));
        if (t > restMs + 1.0f) tm = 9.0f;
        if (t <= restMs) {
            const float j = 0.3f * std::sin(t * 0.7f);
            r.push_back({x + j, y - j, 1000.0 + t, -1.0f, tm * 1.5f, 0.0f, 0.0f});
        } else {
            const float k = std::min(1.0f, (t - restMs) / rampMs);
            x += speedMax * k * 8.0f;
            y += 0.15f * speedMax * k * 8.0f;
            r.push_back({x, y, 1000.0 + t, -1.0f, tm * 1.5f, 0.0f, 0.0f});
        }
    }
    return r;
}

struct StartStats { float maxStart; float median; int count; };

StartStats startStats(const std::vector<Dab>& dabs, float limitPx) {
    StartStats s{0.0f, 0.0f, static_cast<int>(dabs.size())};
    if (dabs.empty()) return s;
    std::vector<float> rs;
    for (const Dab& d : dabs) rs.push_back(d.radius);
    std::sort(rs.begin(), rs.end());
    s.median = rs[rs.size() / 2];
    for (const Dab& d : dabs)
        if (std::hypot(d.x - dabs.front().x, d.y - dabs.front().y) < limitPx) s.maxStart = std::max(s.maxStart, d.radius);
    return s;
}

// Vitesses jusqu'à 1 px/ms d'écran (~670 dp/s). Au-delà (1,2 px/ms et plus) le début dépasse encore
// légèrement le corps du trait : la vitesse de départ, mesurée pendant l'accélération, reste sous-estimée.
TEST(FingerStart, NoBlobAtStrokeStart) {
    for (float rest : {30.0f, 50.0f, 80.0f}) {
        for (float speed : {0.3f, 0.6f, 1.0f}) {
            const auto raws = fingerStroke(rest, 100.0f, speed);
            const auto bs = runInput(raws, false);
            ASSERT_GT(bs.size(), 3u);
            const auto dabs = buildStroke(pencil(), 1, bs.data(), static_cast<int>(bs.size()));
            const StartStats st = startStats(dabs, 15.0f);
            // 2 % : un tas visible dépasserait nettement (la pression de corps 1,0 → 0,15 donne ~0,6 %, soit < 0,1 px).
            EXPECT_LE(st.maxStart, st.median * kBlobTolerance) << "rest=" << rest << " speed=" << speed;
        }
    }
}

TEST(FingerStart, ShortTapNotBiggerThanStrokeStart) {
    const std::vector<RawSample> tap = {{900.0f, 600.0f, 1000.0, -1.0f, 6.0f, 0.0f, 0.0f},
                                        {900.2f, 600.1f, 1008.0, -1.0f, 9.0f, 0.0f, 0.0f}};
    const auto bs = runInput(tap, true);
    ASSERT_EQ(bs.size(), 1u);
    const InputProfile prof{};
    EXPECT_LE(bs[0].pressure, prof.simStartPressureMax + 1e-6f);
    const auto dabs = buildStroke(pencil(), 1, bs.data(), 1);
    ASSERT_EQ(dabs.size(), 1u);
    // Un début de trait normal (premier tampon à pression de départ, effilement compris) ne dépasse pas ce rayon.
    const auto raws = fingerStroke(50.0f, 100.0f, 0.8f);
    const auto sb = runInput(raws, false);
    const auto sd = buildStroke(pencil(), 1, sb.data(), static_cast<int>(sb.size()));
    float med = startStats(sd, 15.0f).median;
    EXPECT_LE(dabs[0].radius, med * 1.001f);
}

} // namespace
} // namespace esquisse
