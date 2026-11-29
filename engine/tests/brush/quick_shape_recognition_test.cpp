// Jeu synthétique QuickShape : 200 formes bruitées par type (reconnaissance >= 95 %) et 200 traits libres
// (faux positifs <= 5 %). Bruit : tremblement ±2 px (sinus 4-12 Hz + capteur), formes imparfaites.
#include <gtest/gtest.h>

#include "brush/QuickShape.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <vector>

namespace esquisse {
namespace {

constexpr float kPi = 3.14159265358979323846f;
using P = std::array<float, 2>;

struct Rng {
    std::uint32_t s;
    explicit Rng(std::uint32_t seed) : s(seed * 2654435761u + 12345u) {}
    float u() { // [0,1)
        s = s * 1664525u + 1013904223u;
        return static_cast<float>(s >> 8) / 16777216.0f;
    }
    float range(float a, float b) { return a + (b - a) * u(); }
    float sym() { return u() * 2.0f - 1.0f; }
};

// Échantillonne un chemin à ~`step` px d'intervalle, puis ajoute tremblement et bruit capteur.
std::vector<BrushSample> finger(const std::vector<P>& path, Rng& rng, float step = 3.0f, float tremor = 1.2f) {
    std::vector<BrushSample> out;
    float acc = 0.0f;
    float tms = 0.0f;
    const float f1 = rng.range(4.0f, 12.0f), f2 = rng.range(4.0f, 12.0f);
    const float p1 = rng.range(0.0f, 6.28f), p2 = rng.range(0.0f, 6.28f);
    auto emit = [&](float x, float y) {
        const float t = tms * 0.001f;
        const float nx = tremor * std::sin(2 * kPi * f1 * t + p1) + 0.5f * rng.sym();
        const float ny = tremor * std::sin(2 * kPi * f2 * t + p2) + 0.5f * rng.sym();
        out.push_back(BrushSample{x + nx, y + ny, tms, 0.5f, 0.0f, 0.0f});
        tms += 8.33f;
    };
    emit(path[0][0], path[0][1]);
    for (std::size_t i = 0; i + 1 < path.size(); ++i) {
        const float dx = path[i + 1][0] - path[i][0], dy = path[i + 1][1] - path[i][1];
        const float len = std::hypot(dx, dy);
        float pos = step - acc;
        while (pos <= len) {
            emit(path[i][0] + dx * pos / len, path[i][1] + dy * pos / len);
            pos += step;
        }
        acc = len - (pos - step);
    }
    emit(path.back()[0], path.back()[1]);
    return out;
}

// Polygone avec coins arrondis (rayon `round` px) ; `closed` : l'anneau part d'un point quelconque et se ferme mal.
std::vector<P> polygonPath(const std::vector<P>& v, bool closed, float round, Rng& rng) {
    std::vector<P> path;
    const std::size_t k = v.size();
    auto corner = [&](std::size_t i) {
        const P& a = v[(i + k - 1) % k];
        const P& b = v[i];
        const P& c = v[(i + 1) % k];
        const float l1 = std::hypot(b[0] - a[0], b[1] - a[1]);
        const float l2 = std::hypot(c[0] - b[0], c[1] - b[1]);
        const float r = std::min(round, 0.4f * std::min(l1, l2));
        const P p1{b[0] + (a[0] - b[0]) * r / l1, b[1] + (a[1] - b[1]) * r / l1};
        const P p2{b[0] + (c[0] - b[0]) * r / l2, b[1] + (c[1] - b[1]) * r / l2};
        for (int j = 0; j <= 6; ++j) {
            const float t = static_cast<float>(j) / 6.0f;
            const float x = (1 - t) * (1 - t) * p1[0] + 2 * (1 - t) * t * b[0] + t * t * p2[0];
            const float y = (1 - t) * (1 - t) * p1[1] + 2 * (1 - t) * t * b[1] + t * t * p2[1];
            path.push_back({x, y});
        }
    };
    if (closed) {
        for (std::size_t i = 0; i < k; ++i) corner(i);
        path.push_back(path.front());
        // Départ au milieu d'un côté : rotation de la liste, fermeture imparfaite (écart de quelques px, léger dépassement).
        const std::size_t off = static_cast<std::size_t>(rng.u() * static_cast<float>(path.size() - 2));
        std::vector<P> rot(path.begin() + static_cast<std::ptrdiff_t>(off), path.end() - 1);
        rot.insert(rot.end(), path.begin(), path.begin() + static_cast<std::ptrdiff_t>(off));
        const float gap = rng.range(-6.0f, 10.0f);
        const P& f = rot.front();
        const P& l = rot.back();
        const float dx = l[0] - f[0], dy = l[1] - f[1];
        const float len = std::max(1e-3f, std::hypot(dx, dy));
        rot.push_back({f[0] + dx / len * gap, f[1] + dy / len * gap});
        return rot;
    }
    path.push_back(v[0]);
    for (std::size_t i = 1; i + 1 < k; ++i) corner(i);
    path.push_back(v[k - 1]);
    return path;
}

std::vector<P> ellipsePath(float cx, float cy, float rx, float ry, float rot, float a0, float sweep, Rng& rng) {
    std::vector<P> path;
    const int n = 120;
    const float wob = rng.range(0.0f, 0.04f);
    const float wf = rng.range(1.0f, 3.0f), wp = rng.range(0.0f, 6.28f);
    for (int i = 0; i <= n; ++i) {
        const float a = a0 + sweep * static_cast<float>(i) / n;
        const float k = 1.0f + wob * std::sin(wf * a + wp);
        const float lx = rx * k * std::cos(a), ly = ry * k * std::sin(a);
        path.push_back({cx + lx * std::cos(rot) - ly * std::sin(rot), cy + lx * std::sin(rot) + ly * std::cos(rot)});
    }
    return path;
}

struct Case {
    const char* name;
    QuickShapeType expect;
    std::function<std::vector<BrushSample>(Rng&)> make;
    std::function<bool(const QuickShapeResult&)> extra;
};

QuickShapeResult run(const std::vector<BrushSample>& s) {
    return detectQuickShape(s.data(), static_cast<int>(s.size()));
}

TEST(QuickShapeRecognition, RecognitionRateAndFalsePositives) {
    const std::vector<Case> cases = {
        {"ligne", QuickShapeType::Line, [](Rng& r) {
             const float x = r.range(60, 300), y = r.range(60, 300), a = r.range(0, 6.28f), l = r.range(70, 380);
             return finger({{x, y}, {x + l * std::cos(a), y + l * std::sin(a)}}, r);
         }, nullptr},
        {"arc", QuickShapeType::Arc, [](Rng& r) {
             const float rad = r.range(60, 220), a0 = r.range(0, 6.28f), sw = r.range(1.0f, 2.6f) * (r.u() < 0.5f ? 1 : -1);
             return finger(ellipsePath(300, 300, rad, rad, 0, a0, sw, r), r);
         }, nullptr},
        {"cercle", QuickShapeType::Ellipse, [](Rng& r) {
             const float rad = r.range(40, 200), oval = r.range(0.88f, 1.12f);
             return finger(ellipsePath(300, 300, rad, rad * oval, r.range(0, 3.14f), r.range(0, 6.28f),
                                       r.range(6.0f, 6.9f), r), r);
         }, nullptr},
        {"ellipse", QuickShapeType::Ellipse, [](Rng& r) {
             const float rad = r.range(60, 220), asp = r.range(0.4f, 0.7f);
             return finger(ellipsePath(300, 300, rad, rad * asp, r.range(0, 3.14f), r.range(0, 6.28f),
                                       r.range(6.0f, 6.9f), r), r);
         }, nullptr},
        {"rectangle", QuickShapeType::Rectangle, [](Rng& r) {
             const float w = r.range(80, 300), h = r.range(60, 260), th = r.u() < 0.5f ? 0.0f : r.range(-0.6f, 0.6f);
             const float c = std::cos(th), s = std::sin(th);
             std::vector<P> v;
             for (auto q : std::vector<P>{{-w / 2, -h / 2}, {w / 2, -h / 2}, {w / 2, h / 2}, {-w / 2, h / 2}}) {
                 v.push_back({300 + q[0] * c - q[1] * s + 4 * r.sym(), 300 + q[0] * s + q[1] * c + 4 * r.sym()});
             }
             return finger(polygonPath(v, true, r.range(2.0f, 0.1f * std::min(w, h)), r), r);
         }, nullptr},
        {"triangle", QuickShapeType::Triangle, [](Rng& r) {
             const float rad = r.range(70, 200), a0 = r.range(0, 6.28f);
             std::vector<P> v;
             for (int i = 0; i < 3; ++i) {
                 const float a = a0 + i * 2.0944f + r.range(-0.35f, 0.35f);
                 const float k = r.range(0.8f, 1.15f);
                 v.push_back({300 + rad * k * std::cos(a), 300 + rad * k * std::sin(a)});
             }
             return finger(polygonPath(v, true, r.range(2.0f, 14.0f), r), r);
         }, nullptr},
        {"polyligne", QuickShapeType::Polyline, [](Rng& r) {
             const int k = 3 + static_cast<int>(r.u() * 2.0f); // 3 ou 4 sommets (2-3 segments)
             std::vector<P> v{{100.0f + r.range(0, 60), 300.0f + r.range(-60, 60)}};
             float ang = r.range(-0.8f, 0.8f);
             for (int i = 1; i < k; ++i) {
                 const float l = r.range(90, 190);
                 v.push_back({v.back()[0] + l * std::cos(ang), v.back()[1] + l * std::sin(ang)});
                 ang += (r.u() < 0.5f ? 1 : -1) * r.range(0.9f, 2.0f);
             }
             return finger(polygonPath(v, false, r.range(2.0f, 12.0f), r), r);
         }, nullptr},
    };

    int fails = 0;
    for (const Case& c : cases) {
        int ok = 0;
        for (int i = 0; i < 200; ++i) {
            Rng rng(static_cast<std::uint32_t>(1000 + i));
            const auto s = c.make(rng);
            const QuickShapeResult res = run(s);
            if (res.type == c.expect) ++ok;
        }
        std::printf("reconnaissance %-10s : %3d / 200\n", c.name, ok);
        if (ok < 190) ++fails;
        EXPECT_GE(ok, 190) << c.name;
    }
    (void)fails;

    // Traits libres : S, spirales, gribouillis, écriture.
    struct Free { const char* name; std::function<std::vector<BrushSample>(Rng&)> make; };
    const std::vector<Free> frees = {
        {"S", [](Rng& r) {
             std::vector<P> p;
             const float amp = r.range(25, 70), len = r.range(150, 320);
             for (int i = 0; i <= 100; ++i) {
                 const float u = static_cast<float>(i) / 100.0f;
                 p.push_back({100 + len * u, 300 + amp * std::sin(u * 2 * kPi * r.range(0.95f, 1.0f))});
             }
             return finger(p, r);
         }},
        {"spirale", [](Rng& r) {
             std::vector<P> p;
             const float turns = r.range(1.2f, 3.0f), r0 = r.range(8, 25), r1 = r.range(70, 150);
             for (int i = 0; i <= 150; ++i) {
                 const float u = static_cast<float>(i) / 150.0f, a = u * turns * 2 * kPi;
                 p.push_back({300 + (r0 + (r1 - r0) * u) * std::cos(a), 300 + (r0 + (r1 - r0) * u) * std::sin(a)});
             }
             return finger(p, r);
         }},
        {"gribouillis", [](Rng& r) {
             std::vector<P> p{{300, 300}};
             float a = r.range(0, 6.28f);
             for (int i = 0; i < 160; ++i) {
                 a += r.range(-0.7f, 0.7f);
                 p.push_back({p.back()[0] + 6 * std::cos(a), p.back()[1] + 6 * std::sin(a)});
             }
             return finger(p, r);
         }},
        {"ecriture", [](Rng& r) {
             std::vector<P> p;
             const int loops = 4 + static_cast<int>(r.u() * 4.0f);
             for (int i = 0; i <= 40 * loops; ++i) {
                 const float u = static_cast<float>(i) / 40.0f;
                 p.push_back({100 + 22 * u + 14 * std::cos(u * 2 * kPi), 300 + 20 * std::sin(u * 2 * kPi) + 10 * std::sin(u * 7)});
             }
             return finger(p, r);
         }},
    };
    int freeTotal = 0, freeFalse = 0;
    for (const Free& f : frees) {
        int fp = 0;
        for (int i = 0; i < 50; ++i) {
            Rng rng(static_cast<std::uint32_t>(5000 + i));
            if (run(f.make(rng)).type != QuickShapeType::None) ++fp;
        }
        std::printf("faux positifs  %-12s : %2d / 50\n", f.name, fp);
        freeTotal += 50;
        freeFalse += fp;
    }
    std::printf("faux positifs total : %d / %d\n", freeFalse, freeTotal);
    EXPECT_LE(freeFalse, freeTotal / 20);
}

TEST(QuickShapeEdit, LineFollowsFingerAndConstrainsToFifteenDegrees) {
    QuickShapeResult line;
    line.type = QuickShapeType::Line;
    line.x0 = 100; line.y0 = 100; line.x1 = 200; line.y1 = 100;
    const auto free = editQuickShape(line, 200.0f, 150.0f, false);
    EXPECT_FLOAT_EQ(free.x1, 200.0f);
    EXPECT_FLOAT_EQ(free.y1, 150.0f);
    const auto snapped = editQuickShape(line, 200.0f, 112.0f, true); // ~6,8° -> 0°
    EXPECT_NEAR(snapped.y1, 100.0f, 0.01f);
    EXPECT_NEAR(snapped.x1, 100.0f + std::hypot(100.0f, 12.0f), 0.01f);
}

TEST(QuickShapeEdit, EllipseBecomesCircleRectangleBecomesSquareTriangleEquilateral) {
    QuickShapeResult e;
    e.type = QuickShapeType::Ellipse;
    e.cx = 100; e.cy = 100; e.rx = 80; e.ry = 40; e.closed = true;
    const auto c = editQuickShape(e, 190.0f, 100.0f, true);
    EXPECT_FLOAT_EQ(c.rx, c.ry);
    EXPECT_NEAR(c.rx, 90.0f, 0.01f);

    QuickShapeResult r;
    r.type = QuickShapeType::Rectangle;
    r.closed = true;
    r.pts = {{0, 0}, {100, 0}, {100, 60}, {0, 60}};
    r.drag = 2;
    const auto sq = editQuickShape(r, 120.0f, 80.0f, true);
    EXPECT_NEAR(std::hypot(sq.pts[1][0] - sq.pts[0][0], sq.pts[1][1] - sq.pts[0][1]),
                std::hypot(sq.pts[3][0] - sq.pts[0][0], sq.pts[3][1] - sq.pts[0][1]), 0.01f);

    QuickShapeResult t;
    t.type = QuickShapeType::Triangle;
    t.closed = true;
    t.pts = {{0, 0}, {100, 0}, {50, 80}};
    t.drag = 1;
    const auto eq = editQuickShape(t, 120.0f, 0.0f, true);
    auto d = [&](int a, int b) {
        return std::hypot(eq.pts[static_cast<std::size_t>(a)][0] - eq.pts[static_cast<std::size_t>(b)][0],
                          eq.pts[static_cast<std::size_t>(a)][1] - eq.pts[static_cast<std::size_t>(b)][1]);
    };
    EXPECT_NEAR(d(0, 1), d(1, 2), 0.01f);
    EXPECT_NEAR(d(1, 2), d(2, 0), 0.01f);
    EXPECT_GT(eq.pts[2][1], 0.0f); // le troisième sommet reste du même côté
}

} // namespace
} // namespace esquisse
