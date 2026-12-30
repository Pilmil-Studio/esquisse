#pragma once

// Calcul d'un pixel liquéfié, commun au trait validé (executeLiquify) et à son aperçu : les deux donnent les mêmes octets.

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

#include "tiles/TileConstants.hpp"

namespace esquisse::liquify {

inline constexpr int kSide = static_cast<int>(kTileWidth);

struct Job {
    int mode = 0;                     // 0 = pousser, 1 = gonfler, 2 = pincer, 3 = tourbillon, 4 = reconstruire
    float radius = 1.0f;
    float strength = 0.0f;
    const float* xy = nullptr;
    const float* pressure = nullptr;  // une valeur par point ; nul = 1 partout
    int count = 0;

    float weight(int i) const noexcept { return pressure != nullptr ? strength * pressure[i] : strength; }
};

/** Source en lecture des tuiles du rectangle affecté ; `tiles(tx, ty)` rend nul pour une tuile vide. */
struct Window {
    int cw = 0, ch = 0;
    int tx0 = 0, ty0 = 0, tx1 = -1, ty1 = -1;

    template <class Tiles>
    void sample(float sx, float sy, Tiles& tiles, std::uint8_t out[4]) const {
        const int ix = static_cast<int>(std::floor(sx));
        const int iy = static_cast<int>(std::floor(sy));
        const float fx = sx - static_cast<float>(ix);
        const float fy = sy - static_cast<float>(iy);
        auto readPx = [&](int px, int py, float c[4]) {
            c[0] = c[1] = c[2] = c[3] = 0.0f;
            if (px < 0 || px >= cw || py < 0 || py >= ch) return;
            const int tx = px / kSide;
            const int ty = py / kSide;
            if (tx < tx0 || tx > tx1 || ty < ty0 || ty > ty1) return;
            const std::uint8_t* buf = tiles(tx, ty);
            if (buf == nullptr) return;
            const std::size_t p = (static_cast<std::size_t>(py - ty * kSide) * kSide +
                                   static_cast<std::size_t>(px - tx * kSide)) * 4u;
            for (int i = 0; i < 4; ++i) c[i] = static_cast<float>(buf[p + static_cast<std::size_t>(i)]);
        };
        float p00[4], p10[4], p01[4], p11[4];
        readPx(ix, iy, p00);
        readPx(ix + 1, iy, p10);
        readPx(ix, iy + 1, p01);
        readPx(ix + 1, iy + 1, p11);
        const float w00 = (1.0f - fx) * (1.0f - fy);
        const float w10 = fx * (1.0f - fy);
        const float w01 = (1.0f - fx) * fy;
        const float w11 = fx * fy;
        for (int i = 0; i < 4; ++i) {
            const float v = p00[i] * w00 + p10[i] * w10 + p01[i] * w01 + p11[i] * w11;
            out[i] = static_cast<std::uint8_t>(std::clamp(v + 0.5f, 0.0f, 255.0f));
        }
    }
};

/**
 * Valeur du pixel (x, y) après le geste. [cur] : le pixel actuel du calque ; [ref] : pour reconstruire, la référence au
 * même endroit ; [sel] : sélection 1..255. [tiles] sert de source aux autres modes.
 */
template <class Tiles>
inline void pixel(const Job& j, const Window& win, int x, int y, const std::uint8_t cur[4], const std::uint8_t ref[4],
                  std::uint8_t sel, Tiles& tiles, std::uint8_t out[4]) {
    const float R = j.radius;
    const float R2 = R * R;
    float sx = static_cast<float>(x) + 0.5f;
    float sy = static_cast<float>(y) + 0.5f;
    std::uint8_t sampled[4];
    if (j.mode == 4) {
        float alpha = 0.0f;
        for (int i = 0; i < j.count; ++i) {
            const float ddx = sx - j.xy[2 * i];
            const float ddy = sy - j.xy[2 * i + 1];
            const float d2 = ddx * ddx + ddy * ddy;
            if (d2 < R2) {
                const float w = 1.0f - std::sqrt(d2) / R;
                const float f = w * w * j.weight(i);
                alpha = 1.0f - (1.0f - alpha) * (1.0f - f);
            }
        }
        if (alpha <= 0.0f) {
            std::memcpy(out, cur, 4u);
            return;
        }
        for (int c = 0; c < 4; ++c) {
            const float from = static_cast<float>(cur[c]);
            sampled[c] = static_cast<std::uint8_t>(std::clamp(
                std::lround(from + (static_cast<float>(ref[c]) - from) * alpha), 0L, 255L));
        }
    } else {
        // Échantillons en ordre inverse : champ de déplacement inverse.
        if (j.mode == 0) {
            for (int i = j.count - 1; i >= 1; --i) {
                const float ddx = sx - j.xy[2 * i];
                const float ddy = sy - j.xy[2 * i + 1];
                const float d2 = ddx * ddx + ddy * ddy;
                if (d2 < R2) {
                    const float w = 1.0f - std::sqrt(d2) / R;
                    const float falloff = w * w * j.weight(i);
                    sx -= (j.xy[2 * i] - j.xy[2 * (i - 1)]) * falloff;
                    sy -= (j.xy[2 * i + 1] - j.xy[2 * (i - 1) + 1]) * falloff;
                }
            }
        } else {
            for (int i = j.count - 1; i >= 0; --i) {
                const float px = j.xy[2 * i];
                const float py = j.xy[2 * i + 1];
                const float ddx = sx - px;
                const float ddy = sy - py;
                const float d2 = ddx * ddx + ddy * ddy;
                if (d2 < R2 && d2 > 1e-4f) {
                    const float dist = std::sqrt(d2);
                    const float w = 1.0f - dist / R;
                    const float f = w * w * j.weight(i) * 0.35f;
                    if (j.mode == 1) {
                        sx -= ddx * f;
                        sy -= ddy * f;
                    } else if (j.mode == 2) {
                        sx += ddx * f;
                        sy += ddy * f;
                    } else {
                        const float ang = f * 1.5f;
                        const float c = std::cos(ang);
                        const float s = std::sin(ang);
                        sx = px + ddx * c - ddy * s;
                        sy = py + ddx * s + ddy * c;
                    }
                }
            }
        }
        win.sample(sx - 0.5f, sy - 0.5f, tiles, sampled);
    }
    if (sel < 255u) {
        const std::uint8_t inv = static_cast<std::uint8_t>(255u - sel);
        for (int c = 0; c < 4; ++c) {
            sampled[c] = static_cast<std::uint8_t>((sampled[c] * sel + cur[c] * inv + 127u) / 255u);
        }
    }
    std::memcpy(out, sampled, 4u);
}

}  // namespace esquisse::liquify
