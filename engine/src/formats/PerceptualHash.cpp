#include "formats/PerceptualHash.hpp"

#include <algorithm>
#include <cmath>

#include "formats/FormatTypes.hpp"

namespace esquisse::formats {
namespace {

constexpr double kPi = 3.14159265358979323846;

inline std::uint8_t pixelLuminance(const std::uint8_t* px, int channels) noexcept {
    std::uint32_t r = px[0];
    std::uint32_t g = px[1];
    std::uint32_t b = px[2];
    if (channels == 4) {
        const std::uint32_t a = px[3];
        if (a < 255u) {
            const std::uint32_t invA = 255u - a;
            r = (r * a + 255u * invA + 127u) / 255u;
            g = (g * a + 255u * invA + 127u) / 255u;
            b = (b * a + 255u * invA + 127u) / 255u;
        }
    }
    return static_cast<std::uint8_t>((299u * r + 587u * g + 114u * b + 500u) / 1000u);
}

template <std::size_t GW, std::size_t GH>
void accumulateGridRow(int y, int width, int height, int channels, const std::uint8_t* rowPixels,
                       std::array<std::uint64_t, GW * GH>& sum,
                       std::array<std::uint32_t, GW * GH>& count) noexcept {
    const std::uint64_t W = static_cast<std::uint64_t>(width);
    const std::uint64_t H = static_cast<std::uint64_t>(height);
    const std::uint64_t ch = static_cast<std::uint64_t>(channels);

    auto accumulateColumns = [&](std::size_t by) noexcept {
        const std::size_t rowBase = by * GW;
        if (W >= GW) {
            for (std::size_t bx = 0; bx < GW; ++bx) {
                const std::uint64_t x0 = (static_cast<std::uint64_t>(bx) * W) / GW;
                const std::uint64_t x1 = (static_cast<std::uint64_t>(bx + 1u) * W) / GW;
                std::uint64_t rowSum = 0;
                for (std::uint64_t x = x0; x < x1; ++x) {
                    rowSum += pixelLuminance(rowPixels + x * ch, channels);
                }
                sum[rowBase + bx] += rowSum;
                count[rowBase + bx] += static_cast<std::uint32_t>(x1 - x0);
            }
        } else {
            for (std::size_t bx = 0; bx < GW; ++bx) {
                const std::uint64_t sx = ((2u * static_cast<std::uint64_t>(bx) + 1u) * W) / (2u * GW);
                sum[rowBase + bx] += pixelLuminance(rowPixels + sx * ch, channels);
                count[rowBase + bx] += 1u;
            }
        }
    };

    if (H >= GH) {
        const std::size_t by = static_cast<std::size_t>(
            ((static_cast<std::uint64_t>(y) + 1u) * GH - 1u) / H);
        accumulateColumns(by);
    } else {
        for (std::size_t by = 0; by < GH; ++by) {
            const std::uint64_t sy = ((2u * static_cast<std::uint64_t>(by) + 1u) * H) / (2u * GH);
            if (sy == static_cast<std::uint64_t>(y)) {
                accumulateColumns(by);
            }
        }
    }
}

} // namespace

bool PerceptualHashAccumulator::begin(int width, int height, int channels) noexcept {
    if (width <= 0 || height <= 0 ||
        static_cast<std::uint32_t>(width) > kMaxImageDimension ||
        static_cast<std::uint32_t>(height) > kMaxImageDimension ||
        (channels != 3 && channels != 4)) {
        active_ = false;
        return false;
    }

    width_ = width;
    height_ = height;
    channels_ = channels;
    rowsAdded_ = 0;
    active_ = true;

    phashSum_.fill(0);
    phashCount_.fill(0);
    dhashSum_.fill(0);
    dhashCount_.fill(0);
    return true;
}

bool PerceptualHashAccumulator::addRow(const std::uint8_t* rowPixels) noexcept {
    if (!active_ || !rowPixels || rowsAdded_ >= height_) {
        return false;
    }

    accumulateGridRow<32u, 32u>(rowsAdded_, width_, height_, channels_, rowPixels,
                                phashSum_, phashCount_);
    accumulateGridRow<9u, 8u>(rowsAdded_, width_, height_, channels_, rowPixels,
                              dhashSum_, dhashCount_);
    ++rowsAdded_;
    return true;
}

bool PerceptualHashAccumulator::finalize(PerceptualHashes& out) const noexcept {
    out = PerceptualHashes{};
    if (!isComplete()) {
        return false;
    }

    // 1. Grille 32x32 en double et DCT-II 2D séparable sur le bloc basse fréquence 8x8
    double grid[32][32]{};
    for (std::size_t y = 0; y < 32u; ++y) {
        for (std::size_t x = 0; x < 32u; ++x) {
            const std::size_t idx = y * 32u + x;
            const std::uint32_t cnt = phashCount_[idx];
            if (cnt == 0u) {
                return false;
            }
            grid[y][x] = static_cast<double>(phashSum_[idx]) / static_cast<double>(cnt);
        }
    }

    double cosLut[8][32]{};
    for (int u = 0; u < 8; ++u) {
        for (int x = 0; x < 32; ++x) {
            cosLut[u][x] = std::cos(kPi * static_cast<double>(2 * x + 1) * static_cast<double>(u) / 64.0);
        }
    }

    double rowDct[32][8]{};
    for (int y = 0; y < 32; ++y) {
        for (int u = 0; u < 8; ++u) {
            double acc = 0.0;
            for (int x = 0; x < 32; ++x) {
                acc += grid[y][x] * cosLut[u][x];
            }
            rowDct[y][u] = acc;
        }
    }

    double dct[8][8]{};
    std::array<double, 63> ac{};
    std::size_t acIdx = 0;
    for (int v = 0; v < 8; ++v) {
        for (int u = 0; u < 8; ++u) {
            double acc = 0.0;
            for (int y = 0; y < 32; ++y) {
                acc += rowDct[y][u] * cosLut[v][y];
            }
            dct[v][u] = acc;
            if (u != 0 || v != 0) {
                ac[acIdx++] = acc;
            }
        }
    }

    std::sort(ac.begin(), ac.end());
    const double median = ac[31];

    std::uint64_t phash = 0;
    for (int v = 0; v < 8; ++v) {
        for (int u = 0; u < 8; ++u) {
            if (u == 0 && v == 0) {
                continue;
            }
            if (dct[v][u] > median) {
                phash |= (std::uint64_t{1} << (v * 8 + u));
            }
        }
    }

    // 2. Grille 9x8 et gradients horizontaux pour dhash_64
    double dgrid[8][9]{};
    for (std::size_t y = 0; y < 8u; ++y) {
        for (std::size_t x = 0; x < 9u; ++x) {
            const std::size_t idx = y * 9u + x;
            const std::uint32_t cnt = dhashCount_[idx];
            if (cnt == 0u) {
                return false;
            }
            dgrid[y][x] = static_cast<double>(dhashSum_[idx]) / static_cast<double>(cnt);
        }
    }

    std::uint64_t dhash = 0;
    for (int y = 0; y < 8; ++y) {
        for (int x = 0; x < 8; ++x) {
            if (dgrid[y][x] > dgrid[y][x + 1]) {
                dhash |= (std::uint64_t{1} << (y * 8 + x));
            }
        }
    }

    out.phash64 = phash;
    out.dhash64 = dhash;
    return true;
}

bool computePerceptualHashes(const std::uint8_t* pixels, int width, int height, int channels,
                             PerceptualHashes& out) noexcept {
    if (!pixels) {
        return false;
    }
    PerceptualHashAccumulator acc;
    if (!acc.begin(width, height, channels)) {
        return false;
    }
    const std::size_t stride = static_cast<std::size_t>(width) * static_cast<std::size_t>(channels);
    for (int y = 0; y < height; ++y) {
        if (!acc.addRow(pixels + static_cast<std::size_t>(y) * stride)) {
            return false;
        }
    }
    return acc.finalize(out);
}

int hammingDistance64(std::uint64_t a, std::uint64_t b) noexcept {
    std::uint64_t x = a ^ b;
    int count = 0;
    while (x != 0u) {
        x &= (x - 1u);
        ++count;
    }
    return count;
}

std::string formatHex64(std::uint64_t value) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out(16u, '0');
    for (int i = 0; i < 16; ++i) {
        out[static_cast<std::size_t>(15 - i)] = kHex[(value >> (i * 4)) & 0xFu];
    }
    return out;
}

bool parseHex64(std::string_view hex, std::uint64_t& out) noexcept {
    if (hex.size() != 16u) {
        return false;
    }
    std::uint64_t val = 0;
    for (char c : hex) {
        val <<= 4u;
        if (c >= '0' && c <= '9') {
            val |= static_cast<std::uint64_t>(c - '0');
        } else if (c >= 'a' && c <= 'f') {
            val |= static_cast<std::uint64_t>(10 + (c - 'a'));
        } else if (c >= 'A' && c <= 'F') {
            val |= static_cast<std::uint64_t>(10 + (c - 'A'));
        } else {
            return false;
        }
    }
    out = val;
    return true;
}

std::string isccStyleVisualId(std::uint64_t phash, std::uint64_t dhash) {
    std::string id;
    id.reserve(41u);
    id += "ESQ-SB1:";
    id += formatHex64(phash);
    id.push_back(':');
    id += formatHex64(dhash);
    return id;
}

} // namespace esquisse::formats
