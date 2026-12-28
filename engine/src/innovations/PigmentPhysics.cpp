#include "innovations/PigmentPhysics.hpp"

#include "render_cpu/PixelMath.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace esquisse {

namespace {

float clamp01(float v) { return std::max(0.0f, std::min(1.0f, v)); }

} // namespace

std::uint32_t SpectralMix::mixRgba(std::uint32_t rgbaA, std::uint32_t rgbaB, float weight) {
    const float t = clamp01(weight);
    float a[3], b[3], out[3];
    for (int i = 0; i < 3; ++i) {
        a[i] = static_cast<float>((rgbaA >> (16 - 8 * i)) & 0xFFu) / 255.0f;
        b[i] = static_cast<float>((rgbaB >> (16 - 8 * i)) & 0xFFu) / 255.0f;
    }
    pixel_math::spectralMix(a, b, t, out);
    const float alpha = (1.0f - t) * static_cast<float>(rgbaA >> 24) + t * static_cast<float>(rgbaB >> 24);
    std::uint32_t result = static_cast<std::uint32_t>(std::lround(alpha)) << 24;
    for (int i = 0; i < 3; ++i) result |= static_cast<std::uint32_t>(pixel_math::floatToByte(out[i])) << (16 - 8 * i);
    return result;
}

float ActivePaper::grainHeight(int x, int y, std::uint32_t seed, float scale) {
    float sx = static_cast<float>(x) / std::max(0.25f, scale);
    float sy = static_cast<float>(y) / std::max(0.25f, scale);
    std::uint32_t h = static_cast<std::uint32_t>(std::lround(sx)) * 374761393u +
                      static_cast<std::uint32_t>(std::lround(sy)) * 668265263u +
                      seed * 1442695041u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= (h >> 16);
    float noise = static_cast<float>(h & 0xFFFFu) / 65535.0f;
    float fiber = 0.5f + 0.5f * std::sin(sx * 0.35f + sy * 0.12f);
    return clamp01(0.75f * noise + 0.25f * fiber);
}

std::uint8_t ActivePaper::kneadedErase(std::uint8_t pixelAlpha, float grain, float pressure) {
    const float kept = static_cast<float>(pixelAlpha) * (1.0f - pixel_math::grainLift(grain, pressure));
    return static_cast<std::uint8_t>(std::lround(std::max(0.0f, std::min(255.0f, kept))));
}

float ActivePaper::capillaryBleed(float ink, float grain, float fiberBias) {
    float base = clamp01(ink);
    float valley = 1.0f - clamp01(grain);
    return clamp01(base * (1.0f + clamp01(fiberBias) * 0.45f * valley));
}

float DryAccumulation::dwellFactor(std::uint32_t dwellMs) noexcept {
    return clamp01(0.35f + static_cast<float>(std::min<std::uint32_t>(dwellMs, 800u)) / 800.0f * 0.65f);
}

std::uint8_t DryAccumulation::applyPass(std::uint8_t currentAlpha, float coverage,
                                        std::uint32_t dwellMs, float grain, bool scratchMode) {
    float cur = static_cast<float>(currentAlpha) / 255.0f;
    float cov = clamp01(coverage);
    float g = clamp01(grain);
    if (scratchMode) {
        // Grattage sec : révèle les sommets du grain du papier.
        float remove = cov * (0.35f + 0.65f * g);
        return static_cast<std::uint8_t>(std::lround(clamp01(cur * (1.0f - remove)) * 255.0f));
    }
    float deposit = cov * dwellFactor(dwellMs) * (0.4f + 0.6f * g);
    float next = clamp01(cur + (1.0f - cur) * deposit);
    return static_cast<std::uint8_t>(std::lround(next * 255.0f));
}

void ImpastoLighting::factors(const std::uint8_t* window, std::int16_t* k) {
    constexpr float kFlat = 0.70710678f;            // lumière à 45°
    constexpr float kSlope = 1.0f / (8.0f * 24.0f); // Sobel (8 px de poids) ; 24 niveaux par pixel = pente à 45°
    for (int y = 0; y < kSide; ++y) {
        const std::uint8_t* up = window + y * kWindow;
        const std::uint8_t* mid = up + kWindow;
        const std::uint8_t* down = mid + kWindow;
        for (int x = 0; x < kSide; ++x) {
            const int gx = (up[x + 2] + 2 * mid[x + 2] + down[x + 2]) - (up[x] + 2 * mid[x] + down[x]);
            const int gy = (down[x] + 2 * down[x + 1] + down[x + 2]) - (up[x] + 2 * up[x + 1] + up[x + 2]);
            std::int16_t v = 0;
            if (gx != 0 || gy != 0) {
                float sx = static_cast<float>(gx) * kSlope;
                float sy = static_cast<float>(gy) * kSlope;
                // Pente bornée à 45° : au-delà, la face tournée vers la lumière se rassombrirait.
                const float slope = std::sqrt(sx * sx + sy * sy);
                if (slope > 1.0f) {
                    sx /= slope;
                    sy /= slope;
                }
                const float lit = (0.5f * sx + 0.5f * sy + kFlat) / std::sqrt(sx * sx + sy * sy + 1.0f);
                v = static_cast<std::int16_t>(std::lround(std::clamp((lit - kFlat) * 0.8f, -0.5f, 0.5f) * 256.0f));
            }
            k[y * kSide + x] = v;
        }
    }
}

void ImpastoLighting::shade(std::uint8_t* rgba, const std::int16_t* k, std::size_t first, std::size_t end) {
    for (std::size_t p = first; p < end; ++p) {
        const int f = k[p];
        std::uint8_t* px = rgba + p * 4u;
        const int a = px[3];
        if (f == 0 || a == 0) continue;
        for (int c = 0; c < 3; ++c) {
            const int v = px[c];
            const int room = f > 0 ? std::max(0, a - v) : v;
            px[c] = static_cast<std::uint8_t>(v + (room * f + (f > 0 ? 128 : -128)) / 256);
        }
    }
}

void ImpastoLighting::overlay(const std::uint8_t* rgba, const std::int16_t* k, std::uint8_t* out) {
    for (std::size_t p = 0; p < static_cast<std::size_t>(kSide) * kSide; ++p) {
        const int f = k[p];
        const int a = (std::abs(f) * rgba[p * 4u + 3u] + 128) / 256;
        const auto light = static_cast<std::uint8_t>(f > 0 ? a : 0);
        out[p * 4u] = out[p * 4u + 1u] = out[p * 4u + 2u] = light;
        out[p * 4u + 3u] = static_cast<std::uint8_t>(a);
    }
}

} // namespace esquisse
