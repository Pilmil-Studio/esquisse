"""Outils communs : traits « à la main » (tremblé lent, pression en cloche) au format de croquis.cpp."""
import math
import random

PENCIL, PEN, BRUSH, WATER, CHARCOAL, GPEN, MECH = 0, 1, 2, 6, 8, 12, 13


class Feuillet:
    def __init__(self, w, h, paper="0xFFF7F2E7", grain=0.06, seed=7):
        self.R = random.Random(seed)
        self.out = [f"canvas {w} {h} {paper} {grain}"]

    def layer(self):
        self.out.append("layer")

    def wobble(self, amp=2.0):
        R = self.R
        ph = [(R.uniform(0, 6.28), R.uniform(0.5, 2.5), amp * R.uniform(0.4, 1.0)) for _ in range(3)]
        return lambda u: sum(a * math.sin(f * u * 6.28 + p) for p, f, a in ph)

    def stroke(self, brush, radius, color, opacity, pts, taper=True, pmax=0.85, amp=2.0):
        self.out.append(f"stroke {brush} {radius:.2f} {color} {opacity:.2f} {self.R.randrange(1, 10**6)}")
        wx, wy = self.wobble(amp), self.wobble(amp)
        n = len(pts)
        for i, (x, y) in enumerate(pts):
            u = i / max(1, n - 1)
            p = pmax * (math.sin(math.pi * u) ** 0.6 if taper else 1.0) + 0.08
            self.out.append(f"{x + wx(u):.1f} {y + wy(u):.1f} {min(1.0, p):.3f}")
        self.out.append("end")

    def text(self):
        return "\n".join(self.out) + "\n"


def bezier(p0, p1, p2, p3, n=40):
    res = []
    for i in range(n):
        t = i / (n - 1)
        a, b, c, d = (1 - t) ** 3, 3 * t * (1 - t) ** 2, 3 * t * t * (1 - t), t ** 3
        res.append((a * p0[0] + b * p1[0] + c * p2[0] + d * p3[0], a * p0[1] + b * p1[1] + c * p2[1] + d * p3[1]))
    return res
