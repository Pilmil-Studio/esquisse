#include "innovations/PigmentPhysics.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace esquisse {

namespace {

float clamp01(float v) { return std::max(0.0f, std::min(1.0f, v)); }

float srgbToLinear(std::uint8_t c) {
    float x = static_cast<float>(c) / 255.0f;
    return (x <= 0.04045f) ? (x / 12.92f) : std::pow((x + 0.055f) / 1.055f, 2.4f);
}

std::uint8_t linearToSrgb(float x) {
    float v = clamp01(x);
    float s = (v <= 0.0031308f) ? (v * 12.92f) : (1.055f * std::pow(v, 1.0f / 2.4f) - 0.055f);
    return static_cast<std::uint8_t>(std::lround(clamp01(s) * 255.0f));
}

// Reconstitution spectrale 4 bandes [bleu, cyan-vert, jaune-ambre, rouge].
// Le recouvrement bleu/jaune dans la bande cyan-vert produit un vert lumineux au lieu d'un gris terne.
std::array<float, 4> rgbToSpectrum4(float r, float g, float b) {
    float b0 = std::max(0.002f, 0.90f * b + 0.10f * g);
    float b1 = std::max(0.002f, 0.55f * g + 0.35f * b + 0.30f * r);
    float b2 = std::max(0.002f, 0.55f * g + 0.55f * r + 0.05f * b);
    float b3 = std::max(0.002f, 0.90f * r + 0.10f * g);
    return {clamp01(b0), clamp01(b1), clamp01(b2), clamp01(b3)};
}

std::array<float, 3> spectrum4ToRgb(const std::array<float, 4>& sp) {
    float b = clamp01(sp[0] * 1.02f - sp[2] * 0.05f);
    float r = clamp01(sp[3] * 1.02f - sp[0] * 0.05f);
    float g = clamp01(0.65f * sp[1] + 0.55f * sp[2] - 0.15f * sp[0] - 0.15f * sp[3]);
    return {r, g, b};
}

} // namespace

std::uint32_t SpectralMix::mixRgba(std::uint32_t rgbaA, std::uint32_t rgbaB, float weight) {
    float t = clamp01(weight);
    float aA = static_cast<float>((rgbaA >> 24) & 0xFFu) / 255.0f;
    float aB = static_cast<float>((rgbaB >> 24) & 0xFFu) / 255.0f;

    auto spA = rgbToSpectrum4(
        srgbToLinear(static_cast<std::uint8_t>((rgbaA >> 16) & 0xFFu)),
        srgbToLinear(static_cast<std::uint8_t>((rgbaA >> 8) & 0xFFu)),
        srgbToLinear(static_cast<std::uint8_t>(rgbaA & 0xFFu)));
    auto spB = rgbToSpectrum4(
        srgbToLinear(static_cast<std::uint8_t>((rgbaB >> 16) & 0xFFu)),
        srgbToLinear(static_cast<std::uint8_t>((rgbaB >> 8) & 0xFFu)),
        srgbToLinear(static_cast<std::uint8_t>(rgbaB & 0xFFu)));

    std::array<float, 4> spOut{};
    for (int i = 0; i < 4; ++i) {
        float ra = std::max(0.002f, spA[i]);
        float rb = std::max(0.002f, spB[i]);
        float ksA = ((1.0f - ra) * (1.0f - ra)) / (2.0f * ra);
        float ksB = ((1.0f - rb) * (1.0f - rb)) / (2.0f * rb);
        float ks = (1.0f - t) * ksA + t * ksB;
        spOut[i] = clamp01(1.0f + ks - std::sqrt(ks * ks + 2.0f * ks));
    }

    auto rgb = spectrum4ToRgb(spOut);
    std::uint8_t aOut = static_cast<std::uint8_t>(std::lround(clamp01((1.0f - t) * aA + t * aB) * 255.0f));
    return (static_cast<std::uint32_t>(aOut) << 24) |
           (static_cast<std::uint32_t>(linearToSrgb(rgb[0])) << 16) |
           (static_cast<std::uint32_t>(linearToSrgb(rgb[1])) << 8) |
           static_cast<std::uint32_t>(linearToSrgb(rgb[2]));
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
    float p = clamp01(pressure);
    float g = clamp01(grain);
    // Les sommets du grain (g élevé) sont allégés avant les creux.
    float threshold = clamp01(1.0f - p * 1.15f);
    float lift = (g >= threshold) ? clamp01((g - threshold + 0.15f) * (0.5f + p)) : (p * 0.2f * g);
    float kept = static_cast<float>(pixelAlpha) * (1.0f - clamp01(lift));
    return static_cast<std::uint8_t>(std::lround(std::max(0.0f, std::min(255.0f, kept))));
}

float ActivePaper::capillaryBleed(float ink, float grain, float fiberBias) {
    float base = clamp01(ink);
    float valley = 1.0f - clamp01(grain);
    return clamp01(base * (1.0f + clamp01(fiberBias) * 0.45f * valley));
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
    float dwellFactor = clamp01(0.35f + static_cast<float>(std::min<std::uint32_t>(dwellMs, 800u)) / 800.0f * 0.65f);
    float deposit = cov * dwellFactor * (0.4f + 0.6f * g);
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
