// Aimantation du trait : règle, ellipse et perspective sur tous les points (départ, lever, prédiction), grille passive.
#include "input/InputStage.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <vector>

namespace esquisse {
namespace {

constexpr float kView[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
constexpr float kDpPerPx = 1.5f;
constexpr float kCos30 = 0.8660254f;

RawSample raw(float x, float y, double t) { return RawSample{x, y, t, -1.0f, -1.0f, 0.0f, 0.0f}; }

// Trait de (x0, y0) vers (x1, y1), un point toutes les 8 ms, lever compris.
std::vector<StrokeSample> drag(InputStage& stage, float x0, float y0, float x1, float y1, int n = 30) {
    std::vector<StrokeSample> out;
    stage.begin(raw(x0, y0, 0.0), InputProfile{}, kView, kDpPerPx);
    for (int i = 1; i <= n; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(n);
        stage.add(raw(x0 + (x1 - x0) * t, y0 + (y1 - y0) * t, i * 8.0), out);
    }
    stage.flushPending(out);
    stage.end();
    return out;
}

InputStage::ShapeGuide ruler(float y) {
    InputStage::ShapeGuide g;
    g.type = 1;
    g.cy = y;
    g.snap = true;
    return g;
}

InputStage::PerspectiveGuides vanishingPoint(float x, float y) {
    InputStage::PerspectiveGuides g;
    g.vpCount = 1;
    g.vpX[0] = x;
    g.vpY[0] = y;
    g.snap = true;
    return g;
}

GridSnapConfig grid(GridSnapType type, float spacing = 50.0f) {
    GridSnapConfig g;
    g.enabled = true;
    g.gridType = type;
    g.spacingPx = spacing;
    return g;
}

// Écart maximal des points à la droite nx·x + ny·y = c.
float maxOffset(const std::vector<StrokeSample>& pts, float nx, float ny, float c) {
    float worst = 0.0f;
    for (const StrokeSample& p : pts) worst = std::max(worst, std::abs(nx * p.x + ny * p.y - c));
    return worst;
}

TEST(InputGuideSnapTest, RulerSnapsFirstAndLiftPoints) {
    InputStage stage;
    stage.setShapeGuide(ruler(100.0f));
    const auto pts = drag(stage, 20.0f, 130.0f, 220.0f, 118.0f);
    ASSERT_GE(pts.size(), 10u);
    EXPECT_FLOAT_EQ(pts.front().x, 20.0f);
    EXPECT_NEAR(pts.back().x, 220.0f, 0.5f);   // le lever rejoint le doigt, le long de la règle
    EXPECT_LT(maxOffset(pts, 0.0f, 1.0f, 100.0f), 1e-3f);
}

TEST(InputGuideSnapTest, RulerSnapsATapAndTheStillFingerCatchUp) {
    InputStage tap;
    tap.setShapeGuide(ruler(100.0f));
    std::vector<StrokeSample> out;
    tap.begin(raw(40.0f, 130.0f, 0.0), InputProfile{}, kView, kDpPerPx);
    EXPECT_FLOAT_EQ(tap.pendingFirstForDisplay().y, 100.0f);
    tap.flushPending(out);
    ASSERT_EQ(out.size(), 1u);
    EXPECT_FLOAT_EQ(out[0].y, 100.0f);

    InputStage hold;
    hold.setShapeGuide(ruler(100.0f));
    out.clear();
    hold.begin(raw(0.0f, 130.0f, 0.0), InputProfile{}, kView, kDpPerPx);
    double t = 0.0;
    for (int i = 1; i <= 20; ++i) hold.add(raw(i * 10.0f, 130.0f, t += 8.0), out);
    bool caughtUp = false;
    for (int i = 0; i < 40; ++i) {
        hold.add(raw(200.0f, 130.0f, t += 8.0), out);
        caughtUp = caughtUp || hold.lastOutcome() == InputStage::Outcome::HoldCatchUp;
    }
    EXPECT_TRUE(caughtUp);
    EXPECT_LT(maxOffset(out, 0.0f, 1.0f, 100.0f), 1e-3f);
}

TEST(InputGuideSnapTest, EllipseSnapsEveryPoint) {
    InputStage stage;
    InputStage::ShapeGuide g;
    g.type = 2;
    g.cx = g.cy = 200.0f;
    g.rx = 100.0f;
    g.ry = 50.0f;
    g.snap = true;
    stage.setShapeGuide(g);
    const auto pts = drag(stage, 320.0f, 210.0f, 190.0f, 280.0f);
    ASSERT_GE(pts.size(), 5u);
    for (const StrokeSample& p : pts) {
        EXPECT_NEAR(std::hypot((p.x - 200.0f) / 100.0f, (p.y - 200.0f) / 50.0f), 1.0f, 1e-3f);
    }
}

TEST(InputGuideSnapTest, PerspectiveLeavesNoHookAtEitherEnd) {
    InputStage stage;
    stage.setPerspectiveGuides(vanishingPoint(500.0f, 500.0f));
    // ~8° d'écart avec la fuyante : l'aimantation se décide après 12 px, mais aucun point ne reste à côté.
    const auto pts = drag(stage, 0.0f, 0.0f, 150.0f, 200.0f, 60);
    ASSERT_GE(pts.size(), 15u);
    EXPECT_LT(maxOffset(pts, 0.7071068f, -0.7071068f, 0.0f), 1e-2f);
    for (std::size_t i = 1; i < pts.size(); ++i) EXPECT_GE(pts[i].t, pts[i - 1].t);
}

TEST(InputGuideSnapTest, PerspectiveFreeStrokeKeepsItsEarlyPoints) {
    InputStage guided;
    guided.setPerspectiveGuides(vanishingPoint(500.0f, 500.0f));
    InputStage plain;
    const auto a = drag(guided, 0.0f, 0.0f, 200.0f, 90.0f, 60);
    const auto b = drag(plain, 0.0f, 0.0f, 200.0f, 90.0f, 60);
    ASSERT_EQ(a.size(), b.size());
    for (std::size_t i = 0; i < a.size(); ++i) {
        EXPECT_FLOAT_EQ(a[i].x, b[i].x);
        EXPECT_FLOAT_EQ(a[i].y, b[i].y);
        EXPECT_FLOAT_EQ(a[i].pressure, b[i].pressure);
        EXPECT_FLOAT_EQ(a[i].t, b[i].t);
    }
}

TEST(InputGuideSnapTest, ShortStrokeWithoutADirectionIsEmittedOnLift) {
    InputStage stage;
    stage.setPerspectiveGuides(vanishingPoint(500.0f, 500.0f));
    std::vector<StrokeSample> out;
    stage.begin(raw(10.0f, 10.0f, 0.0), InputProfile{}, kView, kDpPerPx);
    stage.add(raw(14.0f, 11.0f, 8.0), out);
    stage.add(raw(17.0f, 12.0f, 16.0), out);
    EXPECT_TRUE(out.empty());
    EXPECT_TRUE(stage.hasPendingFirst());          // l'affichage relie encore le départ au doigt
    EXPECT_FLOAT_EQ(stage.pendingFirstForDisplay().x, 10.0f);
    stage.flushPending(out);
    ASSERT_GE(out.size(), 2u);
    EXPECT_FLOAT_EQ(out.front().x, 10.0f);
    EXPECT_NEAR(out.back().x, 17.0f, 0.5f);
}

TEST(InputGuideSnapTest, ScribbleInsideTheObservationRadiusIsNotHeldForever) {
    InputStage stage;
    stage.setPerspectiveGuides(vanishingPoint(500.0f, 500.0f));
    InputProfile profile;
    profile.stillRadiusDp = 0.0f;
    std::vector<StrokeSample> out;
    stage.begin(raw(100.0f, 100.0f, 0.0), profile, kView, kDpPerPx);
    for (int i = 1; i <= 200; ++i) {
        const float a = static_cast<float>(i) * 0.7f;
        stage.add(raw(100.0f + 6.0f * std::cos(a), 100.0f + 6.0f * std::sin(a), i * 8.0), out);
    }
    EXPECT_GT(out.size(), 32u);
}

TEST(InputGuideSnapTest, PredictedPointsFollowRulerPerspectiveAndGrid) {
    const auto predict = [](InputStage& stage, bool locked) {
        std::vector<StrokeSample> out;
        stage.begin(raw(0.0f, 10.0f, 0.0), InputProfile{}, kView, kDpPerPx);
        int i = 1;
        for (; i <= (locked ? 12 : 1); ++i) stage.add(raw(i * 3.0f, 10.0f + i * 0.3f, i * 8.0), out);
        std::vector<RawSample> next;
        for (int k = 0; k < 6; ++k, ++i) next.push_back(raw(i * 3.0f, 10.0f + i * 0.3f, i * 8.0));
        const std::size_t emitted = out.size();
        std::vector<StrokeSample> tail;
        stage.preview(next.data(), static_cast<int>(next.size()), tail);
        // La prédiction ne touche pas l'état réel : la suite réelle donne exactement les mêmes points.
        std::vector<StrokeSample> real;
        for (const RawSample& r : next) stage.add(r, real);
        EXPECT_EQ(out.size(), emitted);
        EXPECT_EQ(tail.size(), real.size());
        for (std::size_t k = 0; k < std::min(tail.size(), real.size()); ++k) {
            EXPECT_FLOAT_EQ(tail[k].x, real[k].x);
            EXPECT_FLOAT_EQ(tail[k].y, real[k].y);
        }
        stage.end();
        return tail;
    };
    for (const bool locked : {false, true}) {
        InputStage r;
        r.setShapeGuide(ruler(40.0f));
        auto tail = predict(r, locked);
        ASSERT_FALSE(tail.empty());
        EXPECT_LT(maxOffset(tail, 0.0f, 1.0f, 40.0f), 1e-3f);

        InputStage p;
        p.setPerspectiveGuides(vanishingPoint(500.0f, 10.0f));
        tail = predict(p, locked);
        ASSERT_FALSE(tail.empty());
        EXPECT_LT(maxOffset(tail, 0.0f, 1.0f, 10.0f), 1e-3f);

        InputStage g;
        g.setGridSnap(grid(GridSnapType::Squares));
        tail = predict(g, locked);
        ASSERT_FALSE(tail.empty());
        EXPECT_LT(maxOffset(tail, 0.0f, 1.0f, 0.0f), 1e-3f);
    }
}

TEST(InputGridSnapTest, SquaresAndDotsLockHorizontalOrVerticalOnTheNearestLine) {
    for (const GridSnapType type : {GridSnapType::Squares, GridSnapType::Dots}) {
        InputStage stage;
        stage.setGridSnap(grid(type));
        auto pts = drag(stage, 13.0f, 92.0f, 213.0f, 108.0f);
        ASSERT_GE(pts.size(), 10u);
        EXPECT_LT(maxOffset(pts, 0.0f, 1.0f, 100.0f), 1e-3f);
        EXPECT_NEAR(pts.front().x, 13.0f, 1e-3f);          // libre le long de la ligne
        EXPECT_NEAR(pts.back().x, 213.0f, 0.5f);

        pts = drag(stage, 160.0f, 300.0f, 150.0f, 60.0f);
        ASSERT_GE(pts.size(), 10u);
        EXPECT_LT(maxOffset(pts, 1.0f, 0.0f, 150.0f), 1e-3f);
    }
}

TEST(InputGridSnapTest, IsometricLocksOnTheThreeGridAxes) {
    struct Axis { float dx, dy; };
    for (const Axis a : {Axis{kCos30, 0.5f}, Axis{kCos30, -0.5f}, Axis{0.0f, 1.0f}}) {
        InputStage stage;
        stage.setGridSnap(grid(GridSnapType::Isometric));
        // Geste à ~5° de l'axe.
        const float ex = a.dx - 0.09f * a.dy;
        const float ey = a.dy + 0.09f * a.dx;
        const auto pts = drag(stage, 210.0f, 220.0f, 210.0f + 180.0f * ex, 220.0f + 180.0f * ey);
        ASSERT_GE(pts.size(), 10u);
        const float nx = -a.dy;
        const float ny = a.dx;
        const float offset = nx * pts.front().x + ny * pts.front().y;
        EXPECT_LT(maxOffset(pts, nx, ny, offset), 2e-2f);
        EXPECT_NEAR(offset / 50.0f, std::round(offset / 50.0f), 1e-3f);   // une vraie ligne de la grille
    }
    // L'horizontale n'est pas un axe isométrique : le trait reste libre.
    InputStage stage;
    stage.setGridSnap(grid(GridSnapType::Isometric));
    const auto pts = drag(stage, 0.0f, 20.0f, 200.0f, 20.0f);
    EXPECT_LT(maxOffset(pts, 0.0f, 1.0f, 20.0f), 1e-3f);
}

TEST(InputGridSnapTest, ThirdsCatchOnlyNearbyLines) {
    GridSnapConfig g = grid(GridSnapType::Thirds);
    g.canvasW = 900.0f;
    g.canvasH = 600.0f;
    InputStage stage;
    stage.setGridSnap(g);
    EXPECT_LT(maxOffset(drag(stage, 50.0f, 190.0f, 300.0f, 200.0f), 0.0f, 1.0f, 200.0f), 1e-3f);
    EXPECT_LT(maxOffset(drag(stage, 610.0f, 50.0f, 600.0f, 300.0f), 1.0f, 0.0f, 600.0f), 1e-3f);
    // Loin d'un tiers : direction verrouillée, hauteur du geste conservée.
    EXPECT_LT(maxOffset(drag(stage, 50.0f, 300.0f, 300.0f, 310.0f), 0.0f, 1.0f, 300.0f), 1e-3f);
}

TEST(InputGridSnapTest, DisabledOrInvalidGridAndDiagonalsLeaveTheStrokeUntouched) {
    InputStage plain;
    const auto sameAsPlain = [&](InputStage& stage, float x1, float y1) {
        const auto a = drag(stage, 13.0f, 22.0f, x1, y1);
        const auto b = drag(plain, 13.0f, 22.0f, x1, y1);
        ASSERT_EQ(a.size(), b.size());
        for (std::size_t i = 0; i < a.size(); ++i) {
            EXPECT_FLOAT_EQ(a[i].x, b[i].x);
            EXPECT_FLOAT_EQ(a[i].y, b[i].y);
        }
    };
    InputStage off;
    GridSnapConfig g = grid(GridSnapType::Squares);
    g.enabled = false;
    off.setGridSnap(g);
    sameAsPlain(off, 213.0f, 30.0f);
    InputStage none;
    none.setGridSnap(grid(GridSnapType::None));
    sameAsPlain(none, 213.0f, 30.0f);
    InputStage broken;
    broken.setGridSnap(grid(GridSnapType::Squares, std::nanf("")));
    sameAsPlain(broken, 213.0f, 30.0f);
    InputStage diagonal;
    diagonal.setGridSnap(grid(GridSnapType::Squares));
    sameAsPlain(diagonal, 213.0f, 222.0f);
}

TEST(InputGridSnapTest, ExplicitGuidesTakePrecedence) {
    InputStage withRuler;
    withRuler.setGridSnap(grid(GridSnapType::Squares));
    withRuler.setShapeGuide(ruler(77.0f));
    EXPECT_LT(maxOffset(drag(withRuler, 10.0f, 92.0f, 210.0f, 96.0f), 0.0f, 1.0f, 77.0f), 1e-3f);

    InputStage withPerspective;
    withPerspective.setGridSnap(grid(GridSnapType::Squares));
    withPerspective.setPerspectiveGuides(vanishingPoint(500.0f, 32.0f));
    EXPECT_LT(maxOffset(drag(withPerspective, 0.0f, 32.0f, 200.0f, 36.0f), 0.0f, 1.0f, 32.0f), 1e-3f);

    // Guide affiché mais sans aimantation : la grille reprend la main.
    InputStage passive;
    passive.setGridSnap(grid(GridSnapType::Squares));
    InputStage::ShapeGuide shown = ruler(77.0f);
    shown.snap = false;
    passive.setShapeGuide(shown);
    EXPECT_LT(maxOffset(drag(passive, 10.0f, 92.0f, 210.0f, 96.0f), 0.0f, 1.0f, 100.0f), 1e-3f);
}

TEST(InputGridSnapTest, DisplayPointsFollowTheLockedAxis) {
    InputStage stage;
    stage.setGridSnap(grid(GridSnapType::Squares));
    std::vector<StrokeSample> out;
    stage.begin(raw(0.0f, 92.0f, 0.0), InputProfile{}, kView, kDpPerPx);
    for (int i = 1; i <= 10; ++i) stage.add(raw(i * 10.0f, 92.0f, i * 8.0), out);
    float x = 130.0f, y = 94.0f;
    stage.snapForDisplay(x, y);
    EXPECT_FLOAT_EQ(x, 130.0f);
    EXPECT_FLOAT_EQ(y, 100.0f);
}

} // namespace
TEST(InputGuideSnapTest, ParallelRulerFollowsItsOwnStart) {
    InputStage stage;
    InputStage::ShapeGuide g;
    g.type = 3;
    g.cy = 500.0f;          // l'ancre du guide ne compte pas : chaque trait a sa parallèle
    g.snap = true;
    stage.setShapeGuide(g);
    for (const float y : {40.0f, 120.0f}) {
        const auto pts = drag(stage, 20.0f, y, 220.0f, y + 25.0f);
        ASSERT_GE(pts.size(), 10u);
        EXPECT_LT(maxOffset(pts, 0.0f, 1.0f, y), 1e-3f);
        EXPECT_NEAR(pts.back().x, 220.0f, 0.5f);
    }
}

TEST(InputGuideSnapTest, SpeedLinesPointAtTheFocus) {
    InputStage stage;
    InputStage::ShapeGuide g;
    g.type = 4;
    g.cx = 100.0f;
    g.cy = 100.0f;
    g.snap = true;
    stage.setShapeGuide(g);
    const auto pts = drag(stage, 200.0f, 200.0f, 300.0f, 260.0f);
    ASSERT_GE(pts.size(), 10u);
    EXPECT_LT(maxOffset(pts, 0.7071068f, -0.7071068f, 0.0f), 1e-2f);

    // Posé sur le foyer : pas de direction, trait libre.
    const auto loose = drag(stage, 100.0f, 100.0f, 250.0f, 130.0f);
    ASSERT_GE(loose.size(), 5u);
    EXPECT_GT(loose.back().x - loose.back().y, 50.0f);
}

TEST(InputGuideSnapTest, PredictedPointsFollowParallelRulersAndSpeedLines) {
    for (const int type : {3, 4}) {
        InputStage stage;
        InputStage::ShapeGuide g;
        g.type = type;
        g.snap = true;
        stage.setShapeGuide(g);
        std::vector<StrokeSample> out;
        stage.begin(raw(50.0f, 10.0f, 0.0), InputProfile{}, kView, kDpPerPx);
        for (int i = 1; i <= 8; ++i) stage.add(raw(50.0f + i * 6.0f, 10.0f + i * 2.0f, i * 8.0), out);
        std::vector<RawSample> next;
        for (int i = 9; i <= 14; ++i) next.push_back(raw(50.0f + i * 6.0f, 10.0f + i * 2.0f, i * 8.0));
        std::vector<StrokeSample> tail;
        stage.preview(next.data(), static_cast<int>(next.size()), tail);
        std::vector<StrokeSample> real;
        for (const RawSample& r : next) stage.add(r, real);
        ASSERT_EQ(tail.size(), real.size());
        for (std::size_t k = 0; k < tail.size(); ++k) {
            EXPECT_FLOAT_EQ(tail[k].x, real[k].x);
            EXPECT_FLOAT_EQ(tail[k].y, real[k].y);
        }
    }
}

} // namespace esquisse
