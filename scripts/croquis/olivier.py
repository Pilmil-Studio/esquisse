"""Branche d'olivier : lavis aquarelle sous un trait d'encre, tracés point par point comme à la main.
Sortie : fichier de traits pour croquis.cpp (voir son en-tête)."""
import math
import random
import sys

R = random.Random(7)
W, H = 1400, 2200
PEN, BRUSH, WATER, GPEN, PENCIL = 1, 2, 6, 12, 0
out = []


def wobble(n_terms=3, amp=2.0):
    ph = [(R.uniform(0, 6.28), R.uniform(0.5, 2.5), amp * R.uniform(0.4, 1.0)) for _ in range(n_terms)]
    return lambda u: sum(a * math.sin(f * u * 6.28 + p) for p, f, a in ph)


def stroke(brush, radius, color, opacity, pts, taper=True, pmax=0.85):
    """pts : liste (x, y) ; pression en cloche si taper (attaque et levée du trait)."""
    out.append(f"stroke {brush} {radius:.2f} {color} {opacity:.2f} {R.randrange(1, 10**6)}")
    wx, wy = wobble(), wobble()
    n = len(pts)
    for i, (x, y) in enumerate(pts):
        u = i / max(1, n - 1)
        p = pmax * (math.sin(math.pi * u) ** 0.6 if taper else 1.0) + 0.08
        out.append(f"{x + wx(u):.1f} {y + wy(u):.1f} {min(1.0, p):.3f}")
    out.append("end")


def bezier(p0, p1, p2, p3, n=40):
    res = []
    for i in range(n):
        t = i / (n - 1)
        a, b, c, d = (1 - t) ** 3, 3 * t * (1 - t) ** 2, 3 * t * t * (1 - t), t ** 3
        res.append((a * p0[0] + b * p1[0] + c * p2[0] + d * p3[0], a * p0[1] + b * p1[1] + c * p2[1] + d * p3[1]))
    return res


def stem_point(t):
    return bezier((260, 2100), (420, 1500), (700, 900), (1120, 260), 2)[0] if False else _stem(t)


_P = [(300, 2120), (740, 1680), (520, 900), (1220, 280)]


def _stem(t):
    a, b, c, d = (1 - t) ** 3, 3 * t * (1 - t) ** 2, 3 * t * t * (1 - t), t ** 3
    x = a * _P[0][0] + b * _P[1][0] + c * _P[2][0] + d * _P[3][0]
    y = a * _P[0][1] + b * _P[1][1] + c * _P[2][1] + d * _P[3][1]
    return x, y


def leaf_outline(base, ang, length, width, side_pts=30):
    """Deux bords d'une feuille lancéolée, de la base à la pointe."""
    ca, sa = math.cos(ang), math.sin(ang)
    left, right, mid = [], [], []
    bend = R.uniform(-0.12, 0.12)
    for i in range(side_pts):
        u = i / (side_pts - 1)
        w = width * math.sin(math.pi * u ** 0.85) * (1 - 0.15 * u)
        cx, cy = u * length, bend * length * math.sin(math.pi * u)
        for lst, s in ((left, 1), (right, -1)):
            px, py = cx, cy + s * w
            lst.append((base[0] + px * ca - py * sa, base[1] + px * sa + py * ca))
        mid.append((base[0] + cx * ca - cy * sa, base[1] + cx * sa + cy * ca))
    return left, right, mid


def curve_at(P, t):
    a, b, c, d = (1 - t) ** 3, 3 * t * (1 - t) ** 2, 3 * t * t * (1 - t), t ** 3
    return (a * P[0][0] + b * P[1][0] + c * P[2][0] + d * P[3][0], a * P[0][1] + b * P[1][1] + c * P[2][1] + d * P[3][1])


x0, y0 = _stem(0.42)
TWIG = [(x0, y0), (x0 - 150, y0 - 140), (x0 - 230, y0 - 380), (x0 - 250, y0 - 640)]
leaves = []
leaf_sites = [(lambda t: _stem(t), 0.06 + k * 0.05, 1 - 0.3 * (0.06 + k * 0.05)) for k in range(19)]
leaf_sites += [(lambda t: curve_at(TWIG, t), 0.12 + k * 0.11, 0.8) for k in range(8)]
for k, (fn, t, scale) in enumerate(leaf_sites):
    if t > 0.98:
        continue
    x, y = fn(t)
    x2, y2 = fn(min(1, t + 0.01))
    tang = math.atan2(y2 - y, x2 - x)
    side = 1 if k % 2 else -1
    ang = tang + side * R.uniform(0.55, 0.95)
    length = R.uniform(260, 380) * scale
    leaves.append(leaf_outline((x, y), ang, length, length * R.uniform(0.11, 0.15)))

olives = []
stalks = []
for t, dx in ((0.30, 70), (0.33, 150), (0.62, 60), (0.66, 140), (0.68, -40)):
    x, y = _stem(t)
    ox, oy, r = x + dx, y + R.uniform(110, 150), R.uniform(46, 58)
    olives.append((ox, oy, r))
    stalks.append([(x, y), ((x + ox) / 2 + 10, (y + oy - r) / 2 - 15), (ox, oy - r * 0.95)])

out.append(f"canvas {W} {H} 0xFFF7F2E7 0.06")
out.append("layer")
# Lavis : passages larges et transparents, un peu décalés du contour, comme une aquarelle rapide.
greens = ["7E9A6A", "93A97A", "6E8B62", "A3B48A"]
for left, right, mid in leaves:
    col = R.choice(greens)
    for passe in range(2):
        pts = []
        for i in range(1, len(mid) - 1):
            src = left if (i + passe) % 2 == 0 else right
            f = R.uniform(0.35, 0.8)
            pts.append((mid[i][0] + (src[i][0] - mid[i][0]) * f, mid[i][1] + (src[i][1] - mid[i][1]) * f))
        stroke(WATER, 14, col, 0.38, pts, taper=False, pmax=0.7)
for x, y, r in olives:
    for rr, col in ((0.55, "4A3F4E"), (0.3, "2F2A36")):
        ring = [(x + 6 + r * rr * math.cos(a), y + 8 + r * rr * 1.25 * math.sin(a)) for a in [i * 0.45 for i in range(16)]]
        stroke(WATER, r * 0.45, col, 0.75, ring, taper=False)
out.append("layer")
# Encre : tige, contours, nervures, quelques hachures.
stem = [_stem(i / 79) for i in range(80)]
stroke(GPEN, 7.5, "2E2A26", 1.0, stem, pmax=0.95)
stroke(GPEN, 5.0, "2E2A26", 1.0, [curve_at(TWIG, i / 59) for i in range(60)], pmax=0.9)
for st in stalks:
    stroke(PEN, 1.8, "2E2A26", 1.0, bezier(st[0], st[1], st[1], st[2], 12), pmax=0.7)
for left, right, mid in leaves:
    stroke(GPEN, 3.2, "2E2A26", 1.0, left)
    stroke(GPEN, 3.2, "2E2A26", 1.0, right)
    stroke(PEN, 1.6, "3A342E", 0.9, mid[2:-4], pmax=0.6)
    for i in range(6, len(right) - 6, 4):
        a, b = mid[i], right[i]
        stroke(PEN, 1.2, "3A342E", 0.8, [(a[0] + (b[0] - a[0]) * s, a[1] + (b[1] - a[1]) * s) for s in (0.2, 0.5, 0.85)], pmax=0.5)
for x, y, r in olives:
    ring = [(x + r * 0.78 * math.cos(a), y + r * math.sin(a)) for a in [-1.9 + i * 0.29 for i in range(23)]]
    stroke(GPEN, 3.0, "2E2A26", 1.0, ring)
    for j in range(5):
        a = 0.2 + j * 0.22
        stroke(PEN, 1.1, "2E2A26", 0.8, [(x + r * 0.7 * math.cos(a), y + r * 0.9 * math.sin(a)), (x + r * 0.35 * math.cos(a), y + r * 0.6 * math.sin(a))], pmax=0.5)
# Signature discrète du feuillet
sys.stdout.write("\n".join(out) + "\n")
