#include "brush/QuickShape.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace esquisse {

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kTwoPi = 6.28318530717958647692;

struct Vec2d {
    double x = 0.0;
    double y = 0.0;
};

struct CircleFit {
    bool valid = false;
    double cx = 0.0;
    double cy = 0.0;
    double radius = 0.0;
};

struct EllipseFit {
    bool valid = false;
    double cx = 0.0;
    double cy = 0.0;
    double rx = 0.0;
    double ry = 0.0;
    double rotation = 0.0;
};

double wrapAngleDelta(double delta) noexcept {
    while (delta > kPi) {
        delta -= kTwoPi;
    }
    while (delta < -kPi) {
        delta += kTwoPi;
    }
    return delta;
}

std::vector<Vec2d> resampleUniform(const BrushSample* samples, int n, double totalArcLen) {
    const int targetCount = std::clamp(static_cast<int>(std::ceil(totalArcLen / 2.0)) + 1, 16, 256);
    std::vector<Vec2d> out;
    out.reserve(static_cast<std::size_t>(targetCount));

    std::vector<double> cumLen(static_cast<std::size_t>(n), 0.0);
    for (int i = 1; i < n; ++i) {
        const double d = std::hypot(
            static_cast<double>(samples[i].x) - static_cast<double>(samples[i - 1].x),
            static_cast<double>(samples[i].y) - static_cast<double>(samples[i - 1].y));
        cumLen[static_cast<std::size_t>(i)] = cumLen[static_cast<std::size_t>(i - 1)] + d;
    }

    int seg = 0;
    for (int k = 0; k < targetCount; ++k) {
        const double target = totalArcLen * static_cast<double>(k) / static_cast<double>(targetCount - 1);
        while (seg + 1 < n - 1 && cumLen[static_cast<std::size_t>(seg + 1)] < target) {
            ++seg;
        }
        const double s0 = cumLen[static_cast<std::size_t>(seg)];
        const double s1 = cumLen[static_cast<std::size_t>(seg + 1)];
        const double span = s1 - s0;
        const double u = (span > 1e-9) ? std::clamp((target - s0) / span, 0.0, 1.0) : 0.0;
        const double x0 = samples[seg].x;
        const double y0 = samples[seg].y;
        const double x1 = samples[seg + 1].x;
        const double y1 = samples[seg + 1].y;
        out.push_back({x0 + (x1 - x0) * u, y0 + (y1 - y0) * u});
    }
    return out;
}

// Diagonalisation de Jacobi pour une matrice symétrique 3×3 réelle.
void jacobiEigen3x3(std::array<std::array<double, 3>, 3> a,
                    std::array<double, 3>& eigenvalues,
                    std::array<std::array<double, 3>, 3>& eigenvectors) noexcept {
    eigenvectors = {{{1.0, 0.0, 0.0}, {0.0, 1.0, 0.0}, {0.0, 0.0, 1.0}}};

    for (int sweep = 0; sweep < 32; ++sweep) {
        int p = 0;
        int q = 1;
        double maxOff = std::abs(a[0][1]);
        if (std::abs(a[0][2]) > maxOff) {
            maxOff = std::abs(a[0][2]);
            p = 0;
            q = 2;
        }
        if (std::abs(a[1][2]) > maxOff) {
            maxOff = std::abs(a[1][2]);
            p = 1;
            q = 2;
        }
        if (maxOff <= 1e-14) {
            break;
        }

        const double app = a[p][p];
        const double aqq = a[q][q];
        const double apq = a[p][q];
        const double tau = (aqq - app) / (2.0 * apq);
        const double t = (tau >= 0.0)
            ? (1.0 / (tau + std::sqrt(1.0 + tau * tau)))
            : (-1.0 / (-tau + std::sqrt(1.0 + tau * tau)));
        const double c = 1.0 / std::sqrt(1.0 + t * t);
        const double s = t * c;

        a[p][p] = app - t * apq;
        a[q][q] = aqq + t * apq;
        a[p][q] = 0.0;
        a[q][p] = 0.0;

        for (int r = 0; r < 3; ++r) {
            if (r == p || r == q) {
                continue;
            }
            const double arp = a[r][p];
            const double arq = a[r][q];
            a[r][p] = c * arp - s * arq;
            a[p][r] = a[r][p];
            a[r][q] = s * arp + c * arq;
            a[q][r] = a[r][q];
        }

        for (int r = 0; r < 3; ++r) {
            const double vrp = eigenvectors[r][p];
            const double vrq = eigenvectors[r][q];
            eigenvectors[r][p] = c * vrp - s * vrq;
            eigenvectors[r][q] = s * vrp + c * vrq;
        }
    }

    eigenvalues = {a[0][0], a[1][1], a[2][2]};
}

// Ajustement algébrique de cercle de Taubin (1991) réduit à un problème symétrique 3×3.
CircleFit fitCircleTaubin(const std::vector<Vec2d>& pts) noexcept {
    if (pts.size() < 3) {
        return {};
    }

    const double invN = 1.0 / static_cast<double>(pts.size());
    double meanX = 0.0;
    double meanY = 0.0;
    for (const auto& p : pts) {
        meanX += p.x;
        meanY += p.y;
    }
    meanX *= invN;
    meanY *= invN;

    double mxx = 0.0;
    double myy = 0.0;
    for (const auto& p : pts) {
        const double dx = p.x - meanX;
        const double dy = p.y - meanY;
        mxx += dx * dx;
        myy += dy * dy;
    }
    const double scale = std::sqrt((mxx + myy) * invN);
    if (scale <= 1e-6) {
        return {};
    }
    const double invScale = 1.0 / scale;

    mxx = 0.0;
    myy = 0.0;
    double mxy = 0.0;
    double mxz = 0.0;
    double myz = 0.0;
    double mzz = 0.0;
    for (const auto& p : pts) {
        const double u = (p.x - meanX) * invScale;
        const double v = (p.y - meanY) * invScale;
        const double z = u * u + v * v;
        mxx += u * u;
        myy += v * v;
        mxy += u * v;
        mxz += u * z;
        myz += v * z;
        mzz += z * z;
    }
    mxx *= invN;
    myy *= invN;
    mxy *= invN;
    mxz *= invN;
    myz *= invN;
    mzz *= invN;

    const double mz = mxx + myy;
    if (mz <= 1e-12) {
        return {};
    }
    const double twoSqrtMz = 2.0 * std::sqrt(mz);

    std::array<std::array<double, 3>, 3> h = {{
        {(mzz - mz * mz) / (4.0 * mz), mxz / twoSqrtMz, myz / twoSqrtMz},
        {mxz / twoSqrtMz, mxx, mxy},
        {myz / twoSqrtMz, mxy, myy},
    }};

    std::array<double, 3> evals{};
    std::array<std::array<double, 3>, 3> evecs{};
    jacobiEigen3x3(h, evals, evecs);

    int bestIdx = 0;
    for (int i = 1; i < 3; ++i) {
        if (evals[i] < evals[bestIdx]) {
            bestIdx = i;
        }
    }

    const double a = evecs[0][bestIdx] / twoSqrtMz;
    const double b = evecs[1][bestIdx];
    const double c = evecs[2][bestIdx];
    if (std::abs(a) <= 1e-10) {
        return {};
    }

    const double uc = -b / (2.0 * a);
    const double vc = -c / (2.0 * a);
    const double rSq = uc * uc + vc * vc + mz;
    if (rSq <= 0.0) {
        return {};
    }

    CircleFit res;
    res.valid = true;
    res.cx = meanX + scale * uc;
    res.cy = meanY + scale * vc;
    res.radius = scale * std::sqrt(rSq);
    return res;
}

// Ajustement direct d'ellipse de Fitzgibbon (1999) via la réduction de Halíř & Flusser (1998).
EllipseFit fitEllipseFitzgibbon(const std::vector<Vec2d>& pts) noexcept {
    if (pts.size() < 5) {
        return {};
    }

    const double invN = 1.0 / static_cast<double>(pts.size());
    double meanX = 0.0;
    double meanY = 0.0;
    for (const auto& p : pts) {
        meanX += p.x;
        meanY += p.y;
    }
    meanX *= invN;
    meanY *= invN;

    double varX = 0.0;
    double varY = 0.0;
    for (const auto& p : pts) {
        const double dx = p.x - meanX;
        const double dy = p.y - meanY;
        varX += dx * dx;
        varY += dy * dy;
    }
    const double scale = std::sqrt((varX + varY) * invN);
    if (scale <= 1e-6) {
        return {};
    }
    const double invScale = 1.0 / scale;

    std::array<std::array<double, 3>, 3> s1{};
    std::array<std::array<double, 3>, 3> s2{};
    std::array<std::array<double, 3>, 3> s3{};

    for (const auto& p : pts) {
        const double u = (p.x - meanX) * invScale;
        const double v = (p.y - meanY) * invScale;
        const double d1[3] = {u * u, u * v, v * v};
        const double d2[3] = {u, v, 1.0};
        for (int r = 0; r < 3; ++r) {
            for (int c = 0; c < 3; ++c) {
                s1[r][c] += d1[r] * d1[c];
                s2[r][c] += d1[r] * d2[c];
                s3[r][c] += d2[r] * d2[c];
            }
        }
    }
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) {
            s1[r][c] *= invN;
            s2[r][c] *= invN;
            s3[r][c] *= invN;
        }
    }

    // Inversion analytique de S3 (3×3 symétrique définie positive).
    const double detS3 =
        s3[0][0] * (s3[1][1] * s3[2][2] - s3[1][2] * s3[2][1]) -
        s3[0][1] * (s3[1][0] * s3[2][2] - s3[1][2] * s3[2][0]) +
        s3[0][2] * (s3[1][0] * s3[2][1] - s3[1][1] * s3[2][0]);
    if (std::abs(detS3) <= 1e-14) {
        return {};
    }
    const double invDet = 1.0 / detS3;
    std::array<std::array<double, 3>, 3> invS3{};
    invS3[0][0] = (s3[1][1] * s3[2][2] - s3[1][2] * s3[2][1]) * invDet;
    invS3[0][1] = (s3[0][2] * s3[2][1] - s3[0][1] * s3[2][2]) * invDet;
    invS3[0][2] = (s3[0][1] * s3[1][2] - s3[0][2] * s3[1][1]) * invDet;
    invS3[1][0] = invS3[0][1];
    invS3[1][1] = (s3[0][0] * s3[2][2] - s3[0][2] * s3[2][0]) * invDet;
    invS3[1][2] = (s3[0][2] * s3[1][0] - s3[0][0] * s3[1][2]) * invDet;
    invS3[2][0] = invS3[0][2];
    invS3[2][1] = invS3[1][2];
    invS3[2][2] = (s3[0][0] * s3[1][1] - s3[0][1] * s3[1][0]) * invDet;

    // T = -S3^-1 * S2^T
    std::array<std::array<double, 3>, 3> tMat{};
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) {
            double sum = 0.0;
            for (int k = 0; k < 3; ++k) {
                sum += invS3[r][k] * s2[c][k];
            }
            tMat[r][c] = -sum;
        }
    }

    // M_red = S1 + S2 * T (symétrique semi-définie positive).
    std::array<std::array<double, 3>, 3> mRed = s1;
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) {
            double sum = 0.0;
            for (int k = 0; k < 3; ++k) {
                sum += s2[r][k] * tMat[k][c];
            }
            mRed[r][c] += sum;
        }
    }
    for (int r = 0; r < 3; ++r) {
        for (int c = r + 1; c < 3; ++c) {
            const double avg = 0.5 * (mRed[r][c] + mRed[c][r]);
            mRed[r][c] = avg;
            mRed[c][r] = avg;
        }
    }

    // Régularisation infime pour gérer les ellipses sans bruit (M_red de rang 2).
    const double reg = 1e-11 * std::max(1.0, mRed[0][0] + mRed[1][1] + mRed[2][2]);
    mRed[0][0] += reg;
    mRed[1][1] += reg;
    mRed[2][2] += reg;

    // Cholesky M_red = L * L^T.
    std::array<std::array<double, 3>, 3> chol{};
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j <= i; ++j) {
            double sum = mRed[i][j];
            for (int k = 0; k < j; ++k) {
                sum -= chol[i][k] * chol[j][k];
            }
            if (i == j) {
                if (sum <= 1e-15) {
                    return {};
                }
                chol[i][j] = std::sqrt(sum);
            } else {
                chol[i][j] = sum / chol[j][j];
            }
        }
    }

    // K = L^-1 (triangulaire inférieure).
    std::array<std::array<double, 3>, 3> kMat{};
    kMat[0][0] = 1.0 / chol[0][0];
    kMat[1][1] = 1.0 / chol[1][1];
    kMat[2][2] = 1.0 / chol[2][2];
    kMat[1][0] = -chol[1][0] * kMat[0][0] * kMat[1][1];
    kMat[2][1] = -chol[2][1] * kMat[1][1] * kMat[2][2];
    kMat[2][0] = -(chol[2][0] * kMat[0][0] + chol[2][1] * kMat[1][0]) * kMat[2][2];

    // C1 = [[0, 0, 2], [0, -1, 0], [2, 0, 0]], B = K * C1 * K^T (symétrique).
    constexpr double c1[3][3] = {{0.0, 0.0, 2.0}, {0.0, -1.0, 0.0}, {2.0, 0.0, 0.0}};
    std::array<std::array<double, 3>, 3> kc1{};
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) {
            for (int k = 0; k < 3; ++k) {
                kc1[r][c] += kMat[r][k] * c1[k][c];
            }
        }
    }
    std::array<std::array<double, 3>, 3> bMat{};
    for (int r = 0; r < 3; ++r) {
        for (int c = r; c < 3; ++c) {
            double sum = 0.0;
            for (int k = 0; k < 3; ++k) {
                sum += kc1[r][k] * kMat[c][k];
            }
            bMat[r][c] = sum;
            bMat[c][r] = sum;
        }
    }

    std::array<double, 3> evals{};
    std::array<std::array<double, 3>, 3> evecs{};
    jacobiEigen3x3(bMat, evals, evecs);

    // L'unique valeur propre strictement positive garantit 4ac - b² > 0 et minimise a1^T M_red a1.
    int bestIdx = 0;
    for (int i = 1; i < 3; ++i) {
        if (evals[i] > evals[bestIdx]) {
            bestIdx = i;
        }
    }
    if (evals[bestIdx] <= 0.0) {
        return {};
    }

    // a1 = K^T * y
    double a1[3] = {0.0, 0.0, 0.0};
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) {
            a1[r] += kMat[c][r] * evecs[c][bestIdx];
        }
    }
    double a2[3] = {0.0, 0.0, 0.0};
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) {
            a2[r] += tMat[r][c] * a1[c];
        }
    }

    double A = a1[0];
    double B = a1[1];
    double C = a1[2];
    double D = a2[0];
    double E = a2[1];
    double F = a2[2];
    if (A < 0.0) {
        A = -A;
        B = -B;
        C = -C;
        D = -D;
        E = -E;
        F = -F;
    }

    const double delta = B * B - 4.0 * A * C;
    if (delta >= -1e-12 || A <= 1e-12) {
        return {};
    }

    const double uc = (2.0 * C * D - B * E) / delta;
    const double vc = (2.0 * A * E - B * D) / delta;
    const double fCenter = F + 0.5 * (D * uc + E * vc);
    const double val = -fCenter;
    if (val <= 1e-12) {
        return {};
    }

    double theta = 0.5 * std::atan2(B, A - C);
    const double cosT = std::cos(theta);
    const double sinT = std::sin(theta);
    const double lambda1 = A * cosT * cosT + B * cosT * sinT + C * sinT * sinT;
    const double lambda2 = A * sinT * sinT - B * cosT * sinT + C * cosT * cosT;
    if (lambda1 <= 1e-12 || lambda2 <= 1e-12) {
        return {};
    }

    double rxU = std::sqrt(val / lambda1);
    double ryU = std::sqrt(val / lambda2);
    if (ryU > rxU) {
        std::swap(rxU, ryU);
        theta += kPi * 0.5;
    }
    // Ramener theta dans [-pi/2, pi/2).
    while (theta >= kPi * 0.5) {
        theta -= kPi;
    }
    while (theta < -kPi * 0.5) {
        theta += kPi;
    }

    EllipseFit res;
    res.valid = true;
    res.cx = meanX + scale * uc;
    res.cy = meanY + scale * vc;
    res.rx = scale * rxU;
    res.ry = scale * ryU;
    res.rotation = theta;
    return res;
}

// Distance géométrique exacte d'un point à l'ellipse (Eberly, bissection sur [lo, hi]).
double pointToEllipseDistance(double px, double py, double cx, double cy,
                              double rx, double ry, double rot) noexcept {
    const double dx = px - cx;
    const double dy = py - cy;
    const double cosR = std::cos(rot);
    const double sinR = std::sin(rot);
    const double lx = std::abs(dx * cosR + dy * sinR);
    const double ly = std::abs(-dx * sinR + dy * cosR);

    if (ly <= 1e-12) {
        const double focusBoundary = (rx * rx - ry * ry) / rx;
        if (lx >= focusBoundary) {
            return std::abs(lx - rx);
        }
        const double xe = (rx * rx * lx) / (rx * rx - ry * ry);
        const double ye = ry * std::sqrt(std::max(0.0, 1.0 - (xe / rx) * (xe / rx)));
        return std::hypot(lx - xe, ye);
    }
    if (lx <= 1e-12) {
        return std::abs(ly - ry);
    }

    const double rx2 = rx * rx;
    const double ry2 = ry * ry;
    auto g = [&](double s) noexcept {
        const double tx = (rx * lx) / (s + rx2);
        const double ty = (ry * ly) / (s + ry2);
        return tx * tx + ty * ty - 1.0;
    };

    const double g0 = g(0.0);
    double lo = 0.0;
    double hi = 0.0;
    if (g0 <= 0.0) {
        lo = -ry2 + ry * ly;
        hi = 0.0;
    } else {
        lo = 0.0;
        hi = -ry2 + std::hypot(rx * lx, ry * ly);
    }

    for (int iter = 0; iter < 36; ++iter) {
        const double mid = 0.5 * (lo + hi);
        if (g(mid) > 0.0) {
            lo = mid;
        } else {
            hi = mid;
        }
    }
    const double s = 0.5 * (lo + hi);
    const double xe = (rx2 * lx) / (s + rx2);
    const double ye = (ry2 * ly) / (s + ry2);
    return std::hypot(lx - xe, ly - ye);
}

// Vérifie que le parcours angulaire autour d'un centre est monotone et retourne le balayage signé.
bool computeUnwrappedSweep(const BrushSample* samples, int n, double cx, double cy,
                           double rx, double ry, double rot, double maxReversalRad,
                           double& outStartAngle, double& outSweepAngle) noexcept {
    const double cosR = std::cos(rot);
    const double sinR = std::sin(rot);
    auto localAngle = [&](const BrushSample& pt) noexcept {
        const double dx = static_cast<double>(pt.x) - cx;
        const double dy = static_cast<double>(pt.y) - cy;
        const double lx = (dx * cosR + dy * sinR) / rx;
        const double ly = (-dx * sinR + dy * cosR) / ry;
        return std::atan2(ly, lx);
    };

    const double a0 = localAngle(samples[0]);
    double prev = a0;
    double unwrapped = a0;
    double minAngle = a0;
    double maxAngle = a0;
    double posSum = 0.0;
    double negSum = 0.0;

    for (int i = 1; i < n; ++i) {
        const double cur = localAngle(samples[i]);
        const double d = wrapAngleDelta(cur - prev);
        unwrapped += d;
        if (d > 0.0) {
            posSum += d;
        } else {
            negSum -= d;
        }
        minAngle = std::min(minAngle, unwrapped);
        maxAngle = std::max(maxAngle, unwrapped);
        prev = cur;
    }

    const double sweep = unwrapped - a0;
    const double reversal = (sweep >= 0.0) ? negSum : posSum;
    // Autoriser un léger bruit angulaire mais rejeter les zigzag / inversions en S.
    if (reversal > maxReversalRad && reversal > std::abs(sweep) * 0.20) {
        return false;
    }
    if ((maxAngle - minAngle) > std::abs(sweep) + maxReversalRad * 2.0) {
        return false;
    }

    outStartAngle = a0;
    outSweepAngle = sweep;
    return true;
}

QuickShapeResult tryDetectLine(const BrushSample* samples, int n,
                               const std::vector<Vec2d>& fitPts,
                               const QuickShapeParams& params) noexcept {
    const double invM = 1.0 / static_cast<double>(fitPts.size());
    double meanX = 0.0;
    double meanY = 0.0;
    for (const auto& p : fitPts) {
        meanX += p.x;
        meanY += p.y;
    }
    meanX *= invM;
    meanY *= invM;

    double cxx = 0.0;
    double cxy = 0.0;
    double cyy = 0.0;
    for (const auto& p : fitPts) {
        const double dx = p.x - meanX;
        const double dy = p.y - meanY;
        cxx += dx * dx;
        cxy += dx * dy;
        cyy += dy * dy;
    }

    const double theta = 0.5 * std::atan2(2.0 * cxy, cxx - cyy);
    double ux = std::cos(theta);
    double uy = std::sin(theta);

    // Orienter (ux, uy) du départ vers l'arrivée du tracé.
    const double endDx = static_cast<double>(samples[n - 1].x) - static_cast<double>(samples[0].x);
    const double endDy = static_cast<double>(samples[n - 1].y) - static_cast<double>(samples[0].y);
    if (endDx * ux + endDy * uy < 0.0) {
        ux = -ux;
        uy = -uy;
    }
    const double nx = -uy;
    const double ny = ux;

    auto projectT = [&](const BrushSample& pt) noexcept {
        return (static_cast<double>(pt.x) - meanX) * ux +
               (static_cast<double>(pt.y) - meanY) * uy;
    };

    const double t0 = projectT(samples[0]);
    const double t1 = projectT(samples[n - 1]);
    const double lineLen = std::abs(t1 - t0);
    if (lineLen < static_cast<double>(params.minLengthPx)) {
        return {};
    }

    double maxPerpDist = 0.0;
    double maxBacktrack = 0.0;
    double maxTReached = t0;
    for (int i = 0; i < n; ++i) {
        const double dx = static_cast<double>(samples[i].x) - meanX;
        const double dy = static_cast<double>(samples[i].y) - meanY;
        const double perp = std::abs(dx * nx + dy * ny);
        maxPerpDist = std::max(maxPerpDist, perp);

        const double ti = dx * ux + dy * uy;
        maxTReached = std::max(maxTReached, ti);
        maxBacktrack = std::max(maxBacktrack, maxTReached - ti);
    }

    const double relErr = maxPerpDist / lineLen;
    const double maxLineErrPx = std::max(lineLen * static_cast<double>(params.maxLineRelError), 7.0);
    if (maxPerpDist > maxLineErrPx) {
        return {};
    }
    if (maxBacktrack > lineLen * static_cast<double>(params.maxLineBacktrackRatio)) {
        return {};
    }

    QuickShapeResult res;
    res.type = QuickShapeType::Line;
    res.score = static_cast<float>(std::clamp(
        1.0 - relErr / (static_cast<double>(params.maxLineRelError) * 1.25), 0.0, 1.0));
    res.x0 = static_cast<float>(meanX + t0 * ux);
    res.y0 = static_cast<float>(meanY + t0 * uy);
    res.x1 = static_cast<float>(meanX + t1 * ux);
    res.y1 = static_cast<float>(meanY + t1 * uy);
    return res;
}

QuickShapeResult tryDetectEllipse(const BrushSample* samples, int n,
                                  const std::vector<Vec2d>& fitPts,
                                  double arcLength,
                                  const QuickShapeParams& params) noexcept {
    const EllipseFit eFit = fitEllipseFitzgibbon(fitPts);
    const CircleFit cFit = fitCircleTaubin(fitPts);

    auto evalCircle = [&](const CircleFit& cf, double& maxErr) -> bool {
        if (!cf.valid || cf.radius < static_cast<double>(params.minRadiusPx)) {
            return false;
        }
        maxErr = 0.0;
        for (int i = 0; i < n; ++i) {
            const double d = std::hypot(
                static_cast<double>(samples[i].x) - cf.cx,
                static_cast<double>(samples[i].y) - cf.cy);
            maxErr = std::max(maxErr, std::abs(d - cf.radius));
        }
        return true;
    };

    double circleMaxErr = 0.0;
    const bool circleValid = evalCircle(cFit, circleMaxErr);

    bool useCircle = false;
    double cx = 0.0, cy = 0.0, rx = 0.0, ry = 0.0, rot = 0.0;
    double maxDist = 0.0;

    if (eFit.valid &&
        eFit.ry >= static_cast<double>(params.minRadiusPx) &&
        eFit.rx / eFit.ry <= static_cast<double>(params.maxEllipseAspectRatio)) {
        for (int i = 0; i < n; ++i) {
            const double d = pointToEllipseDistance(
                samples[i].x, samples[i].y, eFit.cx, eFit.cy, eFit.rx, eFit.ry, eFit.rotation);
            maxDist = std::max(maxDist, d);
        }
        if (circleValid &&
            eFit.rx / eFit.ry <= static_cast<double>(params.circleSnapAspectRatio) &&
            circleMaxErr <= static_cast<double>(params.maxEllipseRelError) * cFit.radius) {
            useCircle = true;
        } else {
            cx = eFit.cx;
            cy = eFit.cy;
            rx = eFit.rx;
            ry = eFit.ry;
            rot = eFit.rotation;
        }
    } else if (circleValid) {
        useCircle = true;
    } else {
        return {};
    }

    if (useCircle) {
        cx = cFit.cx;
        cy = cFit.cy;
        rx = cFit.radius;
        ry = cFit.radius;
        rot = 0.0;
        maxDist = circleMaxErr;
    }

    const double meanR = 0.5 * (rx + ry);
    const double relErr = maxDist / std::max(meanR, 1.0);
    if (relErr > static_cast<double>(params.maxEllipseRelError)) {
        return {};
    }

    // Périmètre approché de Ramanujan pour vérifier que le tracé fait un tour complet cohérent.
    const double hTerm = std::sqrt(std::max(0.0, (3.0 * rx + ry) * (rx + 3.0 * ry)));
    const double perimeter = kPi * (3.0 * (rx + ry) - hTerm);
    if (arcLength < perimeter * 0.72 || arcLength > perimeter * 1.45) {
        return {};
    }

    double startAngle = 0.0;
    double sweep = 0.0;
    if (!computeUnwrappedSweep(samples, n, cx, cy, rx, ry, rot,
                               static_cast<double>(params.maxAngleReversalRad),
                               startAngle, sweep)) {
        return {};
    }
    if (std::abs(sweep) < kPi * 1.55 || std::abs(sweep) > kTwoPi + 0.65) {
        return {};
    }

    QuickShapeResult res;
    res.type = QuickShapeType::Ellipse;
    res.score = static_cast<float>(std::clamp(
        1.0 - relErr / (static_cast<double>(params.maxEllipseRelError) * 1.25), 0.0, 1.0));
    res.cx = static_cast<float>(cx);
    res.cy = static_cast<float>(cy);
    res.rx = static_cast<float>(rx);
    res.ry = static_cast<float>(ry);
    res.rotation = static_cast<float>(rot);
    res.startAngle = static_cast<float>(startAngle);
    res.sweepAngle = static_cast<float>((sweep >= 0.0) ? kTwoPi : -kTwoPi);
    res.closed = true;
    return res;
}

QuickShapeResult tryDetectArc(const BrushSample* samples, int n,
                              const std::vector<Vec2d>& fitPts,
                              double arcLength, double chord,
                              const QuickShapeParams& params) noexcept {
    const CircleFit cf = fitCircleTaubin(fitPts);
    if (!cf.valid ||
        cf.radius < static_cast<double>(params.minRadiusPx) ||
        cf.radius > static_cast<double>(params.maxArcRadiusPx)) {
        return {};
    }

    double startAngle = 0.0;
    double sweep = 0.0;
    if (!computeUnwrappedSweep(samples, n, cf.cx, cf.cy, cf.radius, cf.radius, 0.0,
                               static_cast<double>(params.maxAngleReversalRad),
                               startAngle, sweep)) {
        return {};
    }
    const double absSweep = std::abs(sweep);
    if (absSweep < static_cast<double>(params.minArcAngleRad) ||
        absSweep > kTwoPi + 0.45) {
        return {};
    }

    double maxRadialErr = 0.0;
    for (int i = 0; i < n; ++i) {
        const double d = std::hypot(
            static_cast<double>(samples[i].x) - cf.cx,
            static_cast<double>(samples[i].y) - cf.cy);
        maxRadialErr = std::max(maxRadialErr, std::abs(d - cf.radius));
    }

    const double relRadiusErr = maxRadialErr / cf.radius;
    if (relRadiusErr > static_cast<double>(params.maxCircleRelError)) {
        return {};
    }

    if (chord > 1e-6 &&
        maxRadialErr / chord > static_cast<double>(params.maxArcChordRelError)) {
        return {};
    }

    // La flèche doit rester nettement supérieure à l'erreur pour ne pas accepter une courbe en S plate.
    const double halfAngle = std::min(absSweep, kPi) * 0.5;
    const double sagitta = cf.radius * (1.0 - std::cos(halfAngle));
    if (sagitta <= 1e-6 ||
        maxRadialErr > sagitta * static_cast<double>(params.maxArcSagittaErrorRatio)) {
        return {};
    }

    const double expectedLen = cf.radius * absSweep;
    if (arcLength < expectedLen * 0.72 || arcLength > expectedLen * 1.65) {
        return {};
    }

    QuickShapeResult res;
    res.type = QuickShapeType::Arc;
    res.score = static_cast<float>(std::clamp(
        1.0 - relRadiusErr / (static_cast<double>(params.maxCircleRelError) * 1.25), 0.0, 1.0));
    res.cx = static_cast<float>(cf.cx);
    res.cy = static_cast<float>(cf.cy);
    res.rx = static_cast<float>(cf.radius);
    res.ry = static_cast<float>(cf.radius);
    res.rotation = 0.0f;
    res.startAngle = static_cast<float>(startAngle);
    res.sweepAngle = static_cast<float>(std::clamp(sweep, -kTwoPi, kTwoPi));
    res.closed = false;
    return res;
}

// --- Polygones et polylignes ------------------------------------------------------------------------------------

double distPointSegment(const Vec2d& p, const Vec2d& a, const Vec2d& b) noexcept {
    const double dx = b.x - a.x;
    const double dy = b.y - a.y;
    const double l2 = dx * dx + dy * dy;
    const double u = (l2 > 1e-12) ? std::clamp(((p.x - a.x) * dx + (p.y - a.y) * dy) / l2, 0.0, 1.0) : 0.0;
    return std::hypot(p.x - (a.x + dx * u), p.y - (a.y + dy * u));
}

// Douglas-Peucker sur pts[i0..i1] (bornes incluses) : ajoute à `keep` les indices conservés, bornes exclues.
void douglasPeucker(const std::vector<Vec2d>& pts, int i0, int i1, double eps, std::vector<int>& keep) {
    if (i1 - i0 < 2) {
        return;
    }
    double best = -1.0;
    int bi = -1;
    for (int i = i0 + 1; i < i1; ++i) {
        const double d = distPointSegment(pts[static_cast<std::size_t>(i)], pts[static_cast<std::size_t>(i0)],
                                          pts[static_cast<std::size_t>(i1)]);
        if (d > best) {
            best = d;
            bi = i;
        }
    }
    if (best > eps) {
        douglasPeucker(pts, i0, bi, eps, keep);
        keep.push_back(bi);
        douglasPeucker(pts, bi, i1, eps, keep);
    }
}

// Déviation (rad) au sommet i : angle entre les directions d'entrée et de sortie.
double vertexDeflection(const std::vector<Vec2d>& v, std::size_t i, bool closed) noexcept {
    const std::size_t k = v.size();
    if (!closed && (i == 0 || i + 1 == k)) {
        return kPi;
    }
    const Vec2d& a = v[(i + k - 1) % k];
    const Vec2d& b = v[i];
    const Vec2d& c = v[(i + 1) % k];
    const double a1 = std::atan2(b.y - a.y, b.x - a.x);
    const double a2 = std::atan2(c.y - b.y, c.x - b.x);
    return std::abs(wrapAngleDelta(a2 - a1));
}

double polyLength(const std::vector<Vec2d>& v, bool closed) noexcept {
    double len = 0.0;
    for (std::size_t i = 0; i + 1 < v.size(); ++i) {
        len += std::hypot(v[i + 1].x - v[i].x, v[i + 1].y - v[i].y);
    }
    if (closed && v.size() > 2) {
        len += std::hypot(v.front().x - v.back().x, v.front().y - v.back().y);
    }
    return len;
}

bool lineIntersection(const Vec2d& a, const Vec2d& b, const Vec2d& c, const Vec2d& d, Vec2d& out) noexcept {
    const double r1x = b.x - a.x, r1y = b.y - a.y;
    const double r2x = d.x - c.x, r2y = d.y - c.y;
    const double den = r1x * r2y - r1y * r2x;
    if (std::abs(den) < 1e-9) {
        return false;
    }
    const double t = ((c.x - a.x) * r2y - (c.y - a.y) * r2x) / den;
    out = {a.x + r1x * t, a.y + r1y * t};
    return true;
}

// Nettoie la liste de sommets : retire les quasi-alignés (< 20°), les extrémités courtes (bouts de lever de doigt) et
// fusionne les côtés courts (coins arrondis) en l'intersection des deux côtés voisins.
void simplifyVertices(std::vector<Vec2d>& v, bool closed, double minSeg, double collinearRad) {
    for (int guard = 0; guard < 64; ++guard) {
        bool changed = false;
        // Sommets quasi alignés.
        if (v.size() >= 3) {
            double smallest = collinearRad;
            int idx = -1;
            for (std::size_t i = 0; i < v.size(); ++i) {
                const double d = vertexDeflection(v, i, closed);
                if (d < smallest) {
                    smallest = d;
                    idx = static_cast<int>(i);
                }
            }
            if (idx >= 0) {
                v.erase(v.begin() + idx);
                changed = true;
            }
        }
        // Extrémités courtes d'une polyligne ouverte.
        if (!closed && v.size() >= 3) {
            if (std::hypot(v[1].x - v[0].x, v[1].y - v[0].y) < minSeg) {
                v.erase(v.begin());
                changed = true;
            } else if (std::hypot(v[v.size() - 1].x - v[v.size() - 2].x,
                                  v[v.size() - 1].y - v[v.size() - 2].y) < minSeg) {
                v.pop_back();
                changed = true;
            }
        }
        // Côté intérieur court : coin arrondi.
        const std::size_t k = v.size();
        if (!changed && k >= (closed ? 4u : 4u)) {
            double shortest = minSeg;
            int si = -1;
            const std::size_t segCount = closed ? k : k - 1;
            for (std::size_t i = 0; i < segCount; ++i) {
                if (!closed && (i == 0 || i + 1 == segCount)) {
                    continue; // les côtés d'extrémité sont traités plus haut
                }
                const Vec2d& a = v[i];
                const Vec2d& b = v[(i + 1) % k];
                const double l = std::hypot(b.x - a.x, b.y - a.y);
                if (l < shortest) {
                    shortest = l;
                    si = static_cast<int>(i);
                }
            }
            if (si >= 0) {
                const std::size_t i = static_cast<std::size_t>(si);
                const std::size_t j = (i + 1) % k;
                const Vec2d& pPrev = v[(i + k - 1) % k];
                const Vec2d& pNext = v[(j + 1) % k];
                Vec2d x{};
                const Vec2d mid{(v[i].x + v[j].x) * 0.5, (v[i].y + v[j].y) * 0.5};
                if (!lineIntersection(pPrev, v[i], v[j], pNext, x) ||
                    std::hypot(x.x - mid.x, x.y - mid.y) > 4.0 * minSeg) {
                    x = mid;
                }
                v[i] = x;
                v.erase(v.begin() + static_cast<std::ptrdiff_t>(j));
                if (j < i) {
                    // le sommet effacé précédait i : rien d'autre à décaler (anneau)
                }
                changed = true;
            }
        }
        if (!changed) {
            break;
        }
    }
}

QuickShapeResult tryDetectPolygon(const BrushSample* samples, int n, const std::vector<Vec2d>& fitPts,
                                  double arcLength, double diag, bool isClosed,
                                  const QuickShapeParams& params) {
    const int m = static_cast<int>(fitPts.size());
    if (m < 8) {
        return {};
    }
    const double eps = std::max(3.0, 0.015 * diag);

    std::vector<Vec2d> v;
    if (isClosed) {
        int far = 0;
        double best = -1.0;
        for (int i = 0; i < m; ++i) {
            const double d = std::hypot(fitPts[static_cast<std::size_t>(i)].x - fitPts[0].x,
                                        fitPts[static_cast<std::size_t>(i)].y - fitPts[0].y);
            if (d > best) {
                best = d;
                far = i;
            }
        }
        if (far < 2 || far > m - 3) {
            return {};
        }
        // Anneau : [0 .. far] puis [far .. m-1, 0].
        std::vector<Vec2d> ring(fitPts.begin(), fitPts.end());
        ring.push_back(fitPts.front());
        std::vector<int> keep{0};
        douglasPeucker(ring, 0, far, eps, keep);
        keep.push_back(far);
        douglasPeucker(ring, far, m, eps, keep);
        for (int i : keep) {
            v.push_back(ring[static_cast<std::size_t>(i)]);
        }
    } else {
        std::vector<int> keep{0};
        douglasPeucker(fitPts, 0, m - 1, eps, keep);
        keep.push_back(m - 1);
        for (int i : keep) {
            v.push_back(fitPts[static_cast<std::size_t>(i)]);
        }
    }
    if (v.size() < 3) {
        return {};
    }

    const double minSeg = std::max(8.0, static_cast<double>(params.polyMinSegmentRatio) * polyLength(v, isClosed));
    simplifyVertices(v, isClosed, minSeg, 0.35);
    const std::size_t maxV = static_cast<std::size_t>(isClosed ? params.maxClosedPolylineVertices
                                                               : params.maxOpenPolylineVertices);
    if (v.size() < 3 || v.size() > maxV) {
        return {};
    }
    for (std::size_t i = 0; i < v.size(); ++i) {
        if (vertexDeflection(v, i, isClosed) < static_cast<double>(params.minCornerDeflectionRad)) {
            return {};
        }
    }

    // Le tracé doit coller au polygone et le parcourir en entier.
    const double polyLen = polyLength(v, isClosed);
    if (polyLen < 1e-6 || arcLength < 0.85 * polyLen || arcLength > 1.25 * polyLen + 8.0) {
        return {};
    }
    const double tol = std::max(static_cast<double>(params.polyFitMinPx),
                                static_cast<double>(params.polyFitRelError) * diag);
    double maxDev = 0.0;
    for (const Vec2d& p : fitPts) {
        double dmin = 1e18;
        const std::size_t k = v.size();
        const std::size_t segCount = isClosed ? k : k - 1;
        for (std::size_t i = 0; i < segCount; ++i) {
            dmin = std::min(dmin, distPointSegment(p, v[i], v[(i + 1) % k]));
        }
        maxDev = std::max(maxDev, dmin);
    }
    if (maxDev > tol) {
        return {};
    }

    QuickShapeResult res;
    res.score = static_cast<float>(std::clamp(1.0 - maxDev / (tol * 1.25), 0.0, 1.0));
    res.closed = isClosed;

    auto assign = [&](QuickShapeType type, const std::vector<Vec2d>& pts) {
        res.type = type;
        res.pts.clear();
        for (const Vec2d& p : pts) {
            res.pts.push_back({static_cast<float>(p.x), static_cast<float>(p.y)});
        }
    };

    if (isClosed && v.size() == 3) {
        assign(QuickShapeType::Triangle, v);
    } else if (isClosed && v.size() == 4) {
        bool rect = true;
        for (std::size_t i = 0; i < 4 && rect; ++i) {
            rect = std::abs(vertexDeflection(v, i, true) - kPi * 0.5) <= static_cast<double>(params.rectAngleTolRad);
        }
        double len[4];
        for (std::size_t i = 0; i < 4; ++i) {
            len[i] = std::hypot(v[(i + 1) % 4].x - v[i].x, v[(i + 1) % 4].y - v[i].y);
        }
        const double r = static_cast<double>(params.rectOppositeRatio);
        rect = rect && len[0] <= r * len[2] && len[2] <= r * len[0] && len[1] <= r * len[3] && len[3] <= r * len[1];
        if (rect) {
            // Orientation : moyenne pondérée des directions des côtés modulo 90°.
            double sx = 0.0, sy = 0.0;
            for (std::size_t i = 0; i < 4; ++i) {
                const double a = std::atan2(v[(i + 1) % 4].y - v[i].y, v[(i + 1) % 4].x - v[i].x);
                sx += len[i] * std::cos(4.0 * a);
                sy += len[i] * std::sin(4.0 * a);
            }
            double theta = std::atan2(sy, sx) / 4.0; // (-45°, 45°]
            if (std::abs(theta) < static_cast<double>(params.rectSnapRad)) {
                theta = 0.0;
            }
            const double ux = std::cos(theta), uy = std::sin(theta);
            const double vx = -uy, vy = ux;
            double cx = 0.0, cy = 0.0;
            for (const Vec2d& p : v) {
                cx += p.x * 0.25;
                cy += p.y * 0.25;
            }
            double hw = 0.0, hh = 0.0;
            for (const Vec2d& p : v) {
                hw += std::abs((p.x - cx) * ux + (p.y - cy) * uy) * 0.25;
                hh += std::abs((p.x - cx) * vx + (p.y - cy) * vy) * 0.25;
            }
            std::vector<Vec2d> corners;
            for (const Vec2d& p : v) {
                const double sa = ((p.x - cx) * ux + (p.y - cy) * uy) >= 0.0 ? 1.0 : -1.0;
                const double sb = ((p.x - cx) * vx + (p.y - cy) * vy) >= 0.0 ? 1.0 : -1.0;
                corners.push_back({cx + sa * hw * ux + sb * hh * vx, cy + sa * hw * uy + sb * hh * vy});
            }
            assign(QuickShapeType::Rectangle, corners);
            res.rotation = static_cast<float>(theta);
        } else {
            assign(QuickShapeType::Polyline, v);
        }
    } else {
        assign(QuickShapeType::Polyline, v);
    }

    // Sommet saisi par le doigt : le plus proche de la fin du tracé (le dernier pour une polyligne ouverte).
    if (isClosed) {
        double best = 1e18;
        for (std::size_t i = 0; i < v.size(); ++i) {
            const double d = std::hypot(v[i].x - samples[n - 1].x, v[i].y - samples[n - 1].y);
            if (d < best) {
                best = d;
                res.drag = static_cast<int>(i);
            }
        }
    } else {
        res.drag = static_cast<int>(v.size()) - 1;
    }
    return res;
}

} // namespace

namespace {

QuickShapeResult detectQuickShapeImpl(const BrushSample* samples, int n, const QuickShapeParams& params) {
    if (samples == nullptr || n < 2) {
        return {};
    }

    double arcLength = 0.0;
    double minX = samples[0].x;
    double maxX = samples[0].x;
    double minY = samples[0].y;
    double maxY = samples[0].y;
    for (int i = 1; i < n; ++i) {
        const double x = samples[i].x;
        const double y = samples[i].y;
        arcLength += std::hypot(x - static_cast<double>(samples[i - 1].x),
                                y - static_cast<double>(samples[i - 1].y));
        minX = std::min(minX, x);
        maxX = std::max(maxX, x);
        minY = std::min(minY, y);
        maxY = std::max(maxY, y);
    }

    if (arcLength < static_cast<double>(params.minLengthPx)) {
        return {};
    }

    const double diag = std::hypot(maxX - minX, maxY - minY);
    if (diag < static_cast<double>(params.minLengthPx) * 0.25) {
        return {};
    }

    const double startEndDist = std::hypot(
        static_cast<double>(samples[n - 1].x) - static_cast<double>(samples[0].x),
        static_cast<double>(samples[n - 1].y) - static_cast<double>(samples[0].y));
    const double closeThresh = std::max(
        static_cast<double>(params.closureMinPx),
        static_cast<double>(params.closureRatio) * diag);
    const bool isClosed = (startEndDist <= closeThresh) && (arcLength >= 1.8 * diag);

    const std::vector<Vec2d> fitPts = resampleUniform(samples, n, arcLength);

    if (isClosed) {
        if (const QuickShapeResult ell = tryDetectEllipse(samples, n, fitPts, arcLength, params);
            ell.type != QuickShapeType::None) {
            return ell;
        }
        return tryDetectPolygon(samples, n, fitPts, arcLength, diag, true, params);
    }

    if (const QuickShapeResult line = tryDetectLine(samples, n, fitPts, params);
        line.type != QuickShapeType::None) {
        return line;
    }

    if (const QuickShapeResult poly = tryDetectPolygon(samples, n, fitPts, arcLength, diag, false, params);
        poly.type != QuickShapeType::None) {
        return poly;
    }

    return tryDetectArc(samples, n, fitPts, arcLength, startEndDist, params);
}

/**
 * Fin de tracé qui repasse sur son début (cercle ou rectangle « bouclé » avec chevauchement) : rend le nombre
 * d'échantillons à garder pour couper au premier retour près du point de départ, ou n si rien ne revient.
 */
int overlapCutCount(const BrushSample* samples, int n, const QuickShapeParams& params) {
    if (n < 8) {
        return n;
    }
    std::vector<double> cum(static_cast<std::size_t>(n), 0.0);
    double minX = samples[0].x, maxX = samples[0].x, minY = samples[0].y, maxY = samples[0].y;
    for (int i = 1; i < n; ++i) {
        cum[static_cast<std::size_t>(i)] = cum[static_cast<std::size_t>(i - 1)] +
            std::hypot(static_cast<double>(samples[i].x) - samples[i - 1].x,
                       static_cast<double>(samples[i].y) - samples[i - 1].y);
        minX = std::min(minX, static_cast<double>(samples[i].x));
        maxX = std::max(maxX, static_cast<double>(samples[i].x));
        minY = std::min(minY, static_cast<double>(samples[i].y));
        maxY = std::max(maxY, static_cast<double>(samples[i].y));
    }
    const double total = cum[static_cast<std::size_t>(n - 1)];
    const double diag = std::hypot(maxX - minX, maxY - minY);
    if (total <= 0.0 || diag <= 0.0) {
        return n;
    }
    const double thresh = std::max(
        static_cast<double>(params.overlapReturnMinPx),
        static_cast<double>(params.overlapReturnRatio) * diag);
    int headEnd = 1;
    while (headEnd < n / 10 && cum[static_cast<std::size_t>(headEnd)] <= 0.12 * diag) {
        ++headEnd;
    }
    int best = -1;
    double bestDist = 1e300;
    bool inside = false;
    for (int i = headEnd; i < n; ++i) {
        // Le retour au départ n'a de sens qu'après avoir fait le tour : plus de 1,8 diagonale parcourue.
        if (cum[static_cast<std::size_t>(i)] < 1.8 * diag) {
            continue;
        }
        double d = 1e300;
        for (int j = 0; j < headEnd; ++j) {
            d = std::min(d, std::hypot(static_cast<double>(samples[i].x) - samples[j].x,
                                       static_cast<double>(samples[i].y) - samples[j].y));
        }
        if (d <= thresh) {
            inside = true;
            if (d < bestDist) {
                bestDist = d;
                best = i;
            }
        } else if (inside) {
            break;
        }
    }
    return (best > 0 && best < n - 1) ? best + 1 : n;
}

} // namespace

QuickShapeResult detectQuickShape(const BrushSample* samples, int n, const QuickShapeParams& params) {
    QuickShapeResult res = detectQuickShapeImpl(samples, n, params);
    if (samples == nullptr) {
        return res;
    }
    if (res.type == QuickShapeType::None || !res.closed) {
        // Retour d'essai : une forme fermée tracée en dépassant ou en repassant sur son début doit rester prioritaire.
        const int cut = overlapCutCount(samples, n, params);
        if (cut < n) {
            const QuickShapeResult closedRes = detectQuickShapeImpl(samples, cut, params);
            if (closedRes.type != QuickShapeType::None && closedRes.closed) {
                return closedRes;
            }
        }
    }
    return res;
}

QuickShapeResult editQuickShape(const QuickShapeResult& base, float fx, float fy, bool constrained) {
    QuickShapeResult r = base;
    constexpr float kStep = 3.14159265358979323846f / 12.0f; // 15°
    auto snapAngle = [&](float a) noexcept { return std::round(a / kStep) * kStep; };

    switch (base.type) {
    case QuickShapeType::Line: {
        float dx = fx - base.x0;
        float dy = fy - base.y0;
        if (constrained) {
            const float len = std::hypot(dx, dy);
            const float a = snapAngle(std::atan2(dy, dx));
            dx = len * std::cos(a);
            dy = len * std::sin(a);
        }
        r.x1 = base.x0 + dx;
        r.y1 = base.y0 + dy;
        break;
    }
    case QuickShapeType::Arc: {
        // L'arc reste semblable à lui-même : seule sa corde (début -> doigt) change d'échelle et d'angle.
        const float a0 = base.startAngle;
        const float a1 = base.startAngle + base.sweepAngle;
        const float p0x = base.cx + base.rx * std::cos(a0), p0y = base.cy + base.rx * std::sin(a0);
        const float p1x = base.cx + base.rx * std::cos(a1), p1y = base.cy + base.rx * std::sin(a1);
        const float oldLen = std::hypot(p1x - p0x, p1y - p0y);
        float dx = fx - p0x, dy = fy - p0y;
        float newLen = std::hypot(dx, dy);
        if (oldLen < 1e-3f || newLen < 1.0f) {
            break;
        }
        float newAng = std::atan2(dy, dx);
        if (constrained) {
            newAng = snapAngle(newAng);
        }
        const float k = newLen / oldLen;
        const float rot = newAng - std::atan2(p1y - p0y, p1x - p0x);
        const float cosR = std::cos(rot), sinR = std::sin(rot);
        const float vx = base.cx - p0x, vy = base.cy - p0y;
        r.cx = p0x + k * (vx * cosR - vy * sinR);
        r.cy = p0y + k * (vx * sinR + vy * cosR);
        r.rx = r.ry = base.rx * k;
        r.startAngle = base.startAngle + rot;
        break;
    }
    case QuickShapeType::Ellipse: {
        const float dx = fx - base.cx, dy = fy - base.cy;
        const float len = std::hypot(dx, dy);
        if (len < 1.0f) {
            break;
        }
        const float ratio = (base.rx > 1e-3f) ? base.ry / base.rx : 1.0f;
        r.rx = len;
        r.ry = constrained ? len : std::max(1.0f, len * ratio);
        if (!constrained) {
            r.rotation = std::atan2(dy, dx);
        }
        break;
    }
    case QuickShapeType::Polyline: {
        if (base.drag < 0 || base.drag >= static_cast<int>(base.pts.size())) {
            break;
        }
        const std::size_t d = static_cast<std::size_t>(base.drag);
        float x = fx, y = fy;
        if (constrained && base.pts.size() >= 2) {
            const std::size_t nb = (d > 0) ? d - 1 : d + 1;
            const float dx = fx - base.pts[nb][0], dy = fy - base.pts[nb][1];
            const float len = std::hypot(dx, dy);
            const float a = snapAngle(std::atan2(dy, dx));
            x = base.pts[nb][0] + len * std::cos(a);
            y = base.pts[nb][1] + len * std::sin(a);
        }
        r.pts[d] = {x, y};
        break;
    }
    case QuickShapeType::Triangle: {
        if (base.drag < 0 || base.drag >= 3) {
            break;
        }
        const std::size_t d = static_cast<std::size_t>(base.drag);
        r.pts[d] = {fx, fy};
        if (constrained) {
            const std::size_t o = (d + 1) % 3;
            const std::size_t t = (d + 2) % 3;
            const float ex = fx - base.pts[o][0], ey = fy - base.pts[o][1];
            const float mx = (fx + base.pts[o][0]) * 0.5f, my = (fy + base.pts[o][1]) * 0.5f;
            const float h = 0.8660254f; // sqrt(3)/2
            const float px = -ey * h, py = ex * h;
            // Côté du troisième sommet d'origine.
            const float side = ((base.pts[t][0] - mx) * px + (base.pts[t][1] - my) * py) >= 0.0f ? 1.0f : -1.0f;
            r.pts[t] = {mx + side * px, my + side * py};
        }
        break;
    }
    case QuickShapeType::Rectangle: {
        if (base.drag < 0 || base.drag >= 4) {
            break;
        }
        const std::size_t d = static_cast<std::size_t>(base.drag);
        const std::size_t opp = (d + 2) % 4;
        const std::size_t n1 = (d + 1) % 4;
        const std::size_t n2 = (d + 3) % 4;
        const float ux = std::cos(base.rotation), uy = std::sin(base.rotation);
        const float vx = -uy, vy = ux;
        const float fxo = base.pts[opp][0], fyo = base.pts[opp][1];
        float a = (fx - fxo) * ux + (fy - fyo) * uy;
        float b = (fx - fxo) * vx + (fy - fyo) * vy;
        if (constrained) {
            const float sz = std::max(std::abs(a), std::abs(b));
            a = (a >= 0.0f ? 1.0f : -1.0f) * sz;
            b = (b >= 0.0f ? 1.0f : -1.0f) * sz;
        }
        r.pts[d] = {fxo + a * ux + b * vx, fyo + a * uy + b * vy};
        const float e1u = (base.pts[n1][0] - fxo) * ux + (base.pts[n1][1] - fyo) * uy;
        const float e1v = (base.pts[n1][0] - fxo) * vx + (base.pts[n1][1] - fyo) * vy;
        const std::array<float, 2> alongU{fxo + a * ux, fyo + a * uy};
        const std::array<float, 2> alongV{fxo + b * vx, fyo + b * vy};
        if (std::abs(e1u) >= std::abs(e1v)) {
            r.pts[n1] = alongU;
            r.pts[n2] = alongV;
        } else {
            r.pts[n1] = alongV;
            r.pts[n2] = alongU;
        }
        break;
    }
    case QuickShapeType::None:
        break;
    }
    return r;
}

std::vector<BrushSample> generateQuickShape(const QuickShapeResult& shape,
                                            const BrushSample* original, int n,
                                            float spacingPx) {
    if (shape.type == QuickShapeType::None) {
        return {};
    }

    const float safeSpacing = (spacingPx > 0.1f) ? spacingPx : 1.5f;

    float avgTilt = 0.0f;
    float avgOrientation = 0.0f;
    std::vector<double> originalDistance;
    if (original != nullptr && n > 0) {
        originalDistance.resize(static_cast<std::size_t>(n));
        double tiltSum = 0.0;
        double oriSum = 0.0;
        for (int i = 0; i < n; ++i) {
            tiltSum += original[i].tilt;
            oriSum += original[i].orientation;
            if (i > 0) {
                originalDistance[i] = originalDistance[i - 1] + std::hypot(
                    original[i].x - original[i - 1].x, original[i].y - original[i - 1].y);
            }
        }
        const double invN = 1.0 / static_cast<double>(n);
        avgTilt = static_cast<float>(tiltSum * invN);
        avgOrientation = static_cast<float>(oriSum * invN);
    }

    std::size_t segment = 0;
    auto makePt = [&](float x, float y, float u) noexcept {
        BrushSample sample{x, y, 0.0f, 1.0f, avgTilt, avgOrientation};
        if (originalDistance.empty()) {
            return sample;
        }
        std::size_t next = 0;
        float mix = 0.0f;
        if (u >= 1.0f) {
            segment = next = originalDistance.size() - 1;
        } else if (u > 0.0f && originalDistance.back() > 0.0) {
            const double target = originalDistance.back() * u;
            while (segment + 2 < originalDistance.size() && originalDistance[segment + 1] <= target) {
                ++segment;
            }
            next = segment + 1;
            const double length = originalDistance[next] - originalDistance[segment];
            if (length > 0.0) {
                mix = static_cast<float>((target - originalDistance[segment]) / length);
            }
        }
        const BrushSample& a = original[segment];
        const BrushSample& b = original[next];
        sample.t = a.t + (b.t - a.t) * mix;
        sample.pressure = std::clamp(a.pressure + (b.pressure - a.pressure) * mix, 0.0f, 1.0f);
        return sample;
    };

    std::vector<BrushSample> out;
    if (shape.type == QuickShapeType::Line) {
        const float dx = shape.x1 - shape.x0;
        const float dy = shape.y1 - shape.y0;
        const float len = std::hypot(dx, dy);
        const int steps = std::max(1, static_cast<int>(std::round(len / safeSpacing)));
        out.reserve(static_cast<std::size_t>(steps + 1));
        for (int i = 0; i <= steps; ++i) {
            const float u = static_cast<float>(i) / static_cast<float>(steps);
            out.push_back(makePt(shape.x0 + dx * u, shape.y0 + dy * u, u));
        }
        return out;
    }

    if (shape.type == QuickShapeType::Rectangle || shape.type == QuickShapeType::Triangle ||
        shape.type == QuickShapeType::Polyline) {
        const std::size_t k = shape.pts.size();
        if (k < 2) {
            return {};
        }
        const std::size_t segCount = shape.closed ? k : k - 1;
        std::vector<float> segLen(segCount);
        float total = 0.0f;
        for (std::size_t i = 0; i < segCount; ++i) {
            const auto& a = shape.pts[i];
            const auto& b = shape.pts[(i + 1) % k];
            segLen[i] = std::hypot(b[0] - a[0], b[1] - a[1]);
            total += segLen[i];
        }
        float acc = 0.0f;
        for (std::size_t i = 0; i < segCount; ++i) {
            const auto& a = shape.pts[i];
            const auto& b = shape.pts[(i + 1) % k];
            const int steps = std::max(1, static_cast<int>(std::round(segLen[i] / safeSpacing)));
            for (int j = 0; j < steps; ++j) {
                const float u = static_cast<float>(j) / static_cast<float>(steps);
                out.push_back(makePt(a[0] + (b[0] - a[0]) * u, a[1] + (b[1] - a[1]) * u,
                                     total > 0.0f ? (acc + segLen[i] * u) / total : 0.0f));
            }
            acc += segLen[i];
        }
        const auto& last = shape.closed ? shape.pts[0] : shape.pts[k - 1];
        out.push_back(makePt(last[0], last[1], 1.0f));
        return out;
    }

    if (shape.type == QuickShapeType::Arc) {
        const float len = shape.rx * std::abs(shape.sweepAngle);
        const int steps = std::max(2, static_cast<int>(std::round(len / safeSpacing)));
        out.reserve(static_cast<std::size_t>(steps + 1));
        for (int i = 0; i <= steps; ++i) {
            const float u = static_cast<float>(i) / static_cast<float>(steps);
            const float angle = shape.startAngle + shape.sweepAngle * u;
            const float x = shape.cx + shape.rx * std::cos(angle);
            const float y = shape.cy + shape.rx * std::sin(angle);
            out.push_back(makePt(x, y, u));
        }
        return out;
    }

    // Ellipse : paramétrage par longueur d'arc pour un espacement constant même si rx != ry.
    constexpr int kLutSteps = 512;
    std::vector<double> cumArc(kLutSteps + 1, 0.0);
    const double cosR = std::cos(static_cast<double>(shape.rotation));
    const double sinR = std::sin(static_cast<double>(shape.rotation));
    auto evalEllipse = [&](double theta, double& ox, double& oy) noexcept {
        const double lx = static_cast<double>(shape.rx) * std::cos(theta);
        const double ly = static_cast<double>(shape.ry) * std::sin(theta);
        ox = static_cast<double>(shape.cx) + lx * cosR - ly * sinR;
        oy = static_cast<double>(shape.cy) + lx * sinR + ly * cosR;
    };

    double prevX = 0.0;
    double prevY = 0.0;
    evalEllipse(shape.startAngle, prevX, prevY);
    for (int k = 1; k <= kLutSteps; ++k) {
        const double theta = static_cast<double>(shape.startAngle) +
                             static_cast<double>(shape.sweepAngle) * (static_cast<double>(k) / kLutSteps);
        double x = 0.0;
        double y = 0.0;
        evalEllipse(theta, x, y);
        cumArc[static_cast<std::size_t>(k)] =
            cumArc[static_cast<std::size_t>(k - 1)] + std::hypot(x - prevX, y - prevY);
        prevX = x;
        prevY = y;
    }

    const double totalLen = cumArc.back();
    const int steps = std::max(8, static_cast<int>(std::round(totalLen / static_cast<double>(safeSpacing))));
    out.reserve(static_cast<std::size_t>(steps + 1));

    int lutIdx = 0;
    for (int i = 0; i <= steps; ++i) {
        const double u = static_cast<double>(i) / static_cast<double>(steps);
        const double target = totalLen * u;
        while (lutIdx + 1 < kLutSteps && cumArc[static_cast<std::size_t>(lutIdx + 1)] < target) {
            ++lutIdx;
        }
        const double a0 = cumArc[static_cast<std::size_t>(lutIdx)];
        const double a1 = cumArc[static_cast<std::size_t>(lutIdx + 1)];
        const double frac = (a1 - a0 > 1e-9) ? std::clamp((target - a0) / (a1 - a0), 0.0, 1.0) : 0.0;
        const double kFrac = (static_cast<double>(lutIdx) + frac) / kLutSteps;
        const double theta = static_cast<double>(shape.startAngle) +
                             static_cast<double>(shape.sweepAngle) * kFrac;
        double x = 0.0;
        double y = 0.0;
        evalEllipse(theta, x, y);
        out.push_back(makePt(static_cast<float>(x), static_cast<float>(y), static_cast<float>(u)));
    }
    return out;
}

} // namespace esquisse
