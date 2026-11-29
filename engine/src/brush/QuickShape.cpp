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
    if (relErr > static_cast<double>(params.maxLineRelError)) {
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

} // namespace

QuickShapeResult detectQuickShape(const BrushSample* samples, int n,
                                  const QuickShapeParams& params) {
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
        return tryDetectEllipse(samples, n, fitPts, arcLength, params);
    }

    if (const QuickShapeResult line = tryDetectLine(samples, n, fitPts, params);
        line.type != QuickShapeType::None) {
        return line;
    }

    return tryDetectArc(samples, n, fitPts, arcLength, startEndDist, params);
}

std::vector<BrushSample> generateQuickShape(const QuickShapeResult& shape,
                                            const BrushSample* original, int n,
                                            float spacingPx) {
    if (shape.type == QuickShapeType::None) {
        return {};
    }

    const float safeSpacing = (spacingPx > 0.1f) ? spacingPx : 1.5f;

    float avgPressure = 1.0f;
    float avgTilt = 0.0f;
    float avgOrientation = 0.0f;
    float tStart = 0.0f;
    float tEnd = 0.0f;
    if (original != nullptr && n > 0) {
        double pSum = 0.0;
        double tiltSum = 0.0;
        double oriSum = 0.0;
        for (int i = 0; i < n; ++i) {
            pSum += original[i].pressure;
            tiltSum += original[i].tilt;
            oriSum += original[i].orientation;
        }
        const double invN = 1.0 / static_cast<double>(n);
        avgPressure = std::clamp(static_cast<float>(pSum * invN), 0.0f, 1.0f);
        avgTilt = static_cast<float>(tiltSum * invN);
        avgOrientation = static_cast<float>(oriSum * invN);
        tStart = original[0].t;
        tEnd = std::max(tStart, original[n - 1].t);
    }

    auto makePt = [&](float x, float y, float u) noexcept {
        return BrushSample{
            x,
            y,
            tStart + (tEnd - tStart) * u,
            avgPressure,
            avgTilt,
            avgOrientation,
        };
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
