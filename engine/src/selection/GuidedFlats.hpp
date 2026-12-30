#pragma once

#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <vector>

namespace esquisse {

struct FlatSeed {
    std::uint32_t x;
    std::uint32_t y;
    std::uint8_t label;
};

inline constexpr std::size_t kGuidedFlatsBytesPerPixel = sizeof(std::uint32_t) + sizeof(std::uint8_t);

// Zero denotes an unfilled pixel. Labels 1–255 index the caller's palette.
// The barrier predicate receives coordinates relative to the selected region.
template <typename IsBlocked>
std::optional<std::vector<std::uint8_t>> guidedFlats(
    std::uint32_t width, std::uint32_t height,
    const std::vector<FlatSeed>& seeds, std::size_t workingBytes,
    IsBlocked isBlocked) {
    const auto area = static_cast<std::uint64_t>(width) * height;
    if (area == 0 || area > std::numeric_limits<std::uint32_t>::max() ||
        area > workingBytes / kGuidedFlatsBytesPerPixel) {
        return std::nullopt;
    }

    std::vector<std::uint8_t> labels(static_cast<std::size_t>(area));
    std::vector<std::uint32_t> pending;
    pending.reserve(static_cast<std::size_t>(area));

    const auto visit = [&](std::uint32_t x, std::uint32_t y, std::uint8_t label) {
        const auto index = y * width + x;
        if (labels[index] != 0 || isBlocked(x, y)) {
            return;
        }
        labels[index] = label;
        pending.push_back(index);
    };

    for (const auto& seed : seeds) {
        if (seed.label != 0 && seed.x < width && seed.y < height) {
            visit(seed.x, seed.y, seed.label);
        }
    }

    // Breadth-first propagation gives precedence to the closest seed,
    // with insertion order breaking ties.
    for (std::size_t head = 0; head < pending.size(); ++head) {
        const auto index = pending[head];
        const auto x = index % width;
        const auto y = index / width;
        const auto label = labels[index];
        if (x > 0) visit(x - 1, y, label);
        if (x + 1 < width) visit(x + 1, y, label);
        if (y > 0) visit(x, y - 1, label);
        if (y + 1 < height) visit(x, y + 1, label);
    }

    return labels;
}

} // namespace esquisse
