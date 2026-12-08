"""Collines et cyprès au crayon et au fusain : lignes de crête, hachures, ombres frottées."""
import math
import sys

from traits import CHARCOAL, MECH, PENCIL, Feuillet

W, H = 1400, 2200
f = Feuillet(W, H, paper="0xFFF4EFE4", grain=0.08, seed=11)
R = f.R


def ridge(y0, amp, freq, phase):
    return lambda x: y0 + amp * math.sin(x / W * freq * 6.28 + phase) + amp * 0.4 * math.sin(x / W * freq * 15 + phase * 2)


ridges = [ridge(860, 60, 0.8, 0.3), ridge(1080, 90, 0.6, 2.0), ridge(1360, 110, 0.5, 4.1), ridge(1680, 80, 0.7, 1.2)]
tones = ["8A8580", "6D6863", "4F4A46", "36322F"]
f.layer()
# Ombres au fusain : hachures obliques sous chaque crête, plus serrées au premier plan.
for k, (rf, tone) in enumerate(zip(ridges, tones)):
    x = -40.0
    patch = R.uniform(0, 6.28)
    while x < W + 40:
        x += R.uniform(9, 30) - k * 2
        dens = 0.5 + 0.5 * math.sin(x / 140 + patch)
        if R.random() > 0.25 + 0.75 * dens:
            continue
        y = rf(x) + R.uniform(2, 14)
        L = (50 + k * 45) * (0.4 + dens) * R.uniform(0.6, 1.2)
        a = 0.95 + R.uniform(-0.18, 0.18)
        f.stroke(CHARCOAL, 4 + k * 1.3, tone, 0.35 + 0.12 * k, [(x, y), (x + L * math.cos(a) * 0.5, y + L * math.sin(a) * 0.5), (x + L * math.cos(a), y + L * math.sin(a))], pmax=0.55 + 0.1 * dens, amp=1.5)
f.layer()
# Crêtes au crayon, en plusieurs passages comme un croquis qui se cherche.
for k, rf in enumerate(ridges):
    for passe in range(2):
        pts = [(x, rf(x) + passe * R.uniform(-4, 4)) for x in range(-20, W + 40, 35)]
        f.stroke(PENCIL, 2.6 + k * 0.6, "2E2B28", 0.9, pts, pmax=0.75, amp=3)
# Cyprès sur la deuxième crête.
for cx in (360, 430, 980):
    base = ridges[1](cx)
    h = R.uniform(260, 340)
    for side in (-1, 1):
        pts = [(cx + side * 24 * math.sin(math.pi * (i / 20) ** 0.7), base - h * i / 20) for i in range(21)]
        f.stroke(PENCIL, 2.4, "2E2B28", 0.95, pts, amp=2)
    pts = []
    for j in range(70):
        u = j / 69
        w = 20 * math.sin(math.pi * (1 - u) ** 0.7 * 0.999 + 0.001)
        pts.append((cx + (w if j % 2 else -w) * R.uniform(0.5, 1.0), base - h * (1 - u) * 0.97))
    f.stroke(CHARCOAL, 9, "2F2B28", 0.7, pts, taper=False, pmax=0.7, amp=1)
# Soleil bas et oiseaux, au porte-mine.
sx, sy, sr = 960, 470, 100
f.stroke(MECH, 2.2, "4A4643", 0.9, [(sx + sr * math.cos(a), sy + sr * math.sin(a)) for a in [i * 0.2 for i in range(33)]], pmax=0.7)
for bx, by in ((380, 400), (450, 350), (520, 420)):
    f.stroke(MECH, 1.8, "3A3633", 1.0, [(bx - 26, by - 6), (bx - 10, by - 12), (bx, by)], pmax=0.8)
    f.stroke(MECH, 1.8, "3A3633", 1.0, [(bx, by), (bx + 12, by - 14), (bx + 28, by - 8)], pmax=0.8)
# Herbes au premier plan.
for _ in range(60):
    gx, gy = R.uniform(0, W), R.uniform(1960, 2150)
    for b in range(3):
        a = -1.57 + R.uniform(-0.5, 0.5)
        L = R.uniform(40, 110)
        f.stroke(PENCIL, 2.2, "2E2B28", 0.85, [(gx, gy), (gx + L * 0.5 * math.cos(a), gy + L * 0.5 * math.sin(a)), (gx + L * math.cos(a) + 10, gy + L * math.sin(a))], pmax=0.8, amp=1)
sys.stdout.write(f.text())
