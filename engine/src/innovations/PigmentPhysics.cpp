#include "innovations/PigmentPhysics.hpp"

#include "render_cpu/PixelMath.hpp"

#include <algorithm>
#include <cmath>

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

std::uint8_t ImpastoTile::get(int x, int y) const noexcept {
    if (x < 0 || x >= kTileSize || y < 0 || y >= kTileSize) return 0;
    if (data_.empty()) return uniform_;
    return data_[static_cast<std::size_t>(y) * kTileSize + static_cast<std::size_t>(x)];
}

void ImpastoTile::set(int x, int y, std::uint8_t height) {
    if (x < 0 || x >= kTileSize || y < 0 || y >= kTileSize) return;
    if (data_.empty()) {
        if (height == uniform_) return;
        data_.assign(static_cast<std::size_t>(kTileSize) * kTileSize, uniform_);
    }
    data_[static_cast<std::size_t>(y) * kTileSize + static_cast<std::size_t>(x)] = height;
}

void ImpastoTile::fill(std::uint8_t height) {
    uniform_ = height;
    data_.clear();
    data_.shrink_to_fit();
}

void ImpastoLighting::shadeBuffer(std::uint8_t* rgba, const std::uint8_t* heights, int w, int h,
                                  float azimuthRad, float elevationRad, float strength) {
    if (!rgba || !heights || w <= 2 || h <= 2 || strength <= 0.0f) return;
    float lx = std::cos(elevationRad) * std::cos(azimuthRad);
    float ly = std::cos(elevationRad) * std::sin(azimuthRad);
    float lz = std::sin(elevationRad);
    float s = clamp01(strength);

    auto hAt = [&](int x, int y) -> float {
        int cx = std::max(0, std::min(w - 1, x));
        int cy = std::max(0, std::min(h - 1, y));
        return static_cast<float>(heights[cy * w + cx]) / 255.0f;
    };

    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            std::size_t o = (static_cast<std::size_t>(y) * w + static_cast<std::size_t>(x)) * 4u;
            if (rgba[o + 3] == 0) continue;
            float gx = (hAt(x + 1, y - 1) + 2.0f * hAt(x + 1, y) + hAt(x + 1, y + 1)) -
                       (hAt(x - 1, y - 1) + 2.0f * hAt(x - 1, y) + hAt(x - 1, y + 1));
            float gy = (hAt(x - 1, y + 1) + 2.0f * hAt(x, y + 1) + hAt(x + 1, y + 1)) -
                       (hAt(x - 1, y - 1) + 2.0f * hAt(x, y - 1) + hAt(x + 1, y - 1));
            float nx = -gx * 2.5f * s;
            float ny = -gy * 2.5f * s;
            float nz = 1.0f;
            float invLen = 1.0f / std::sqrt(nx * nx + ny * ny + nz * nz);
            float ndotl = (nx * lx + ny * ly + nz * lz) * invLen;
            float delta = (ndotl - lz) * 56.0f * s;
            for (int c = 0; c < 3; ++c) {
                int v = static_cast<int>(std::lround(static_cast<float>(rgba[o + c]) + delta));
                rgba[o + c] = static_cast<std::uint8_t>(std::max(0, std::min(255, v)));
            }
        }
    }
}

} // namespace esquisse
