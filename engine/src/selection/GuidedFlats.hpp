#pragma once

#include <bitset>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <utility>
#include <vector>

namespace esquisse {

struct FlatSeed {
    std::uint32_t x;
    std::uint32_t y;
    std::uint8_t label;
};

inline constexpr std::size_t kGuidedFlatsBytesPerPixel = sizeof(std::uint32_t) + sizeof(std::uint8_t);

struct IgnoreFlatPixel {
    void operator()(std::uint32_t, std::uint32_t, std::uint8_t) const {}
};

// Zero denotes an unfilled pixel. Labels 1–255 index the caller's palette.
// The barrier predicate receives coordinates relative to the selected region.
template <typename IsBlocked, typename OnFill = IgnoreFlatPixel>
std::optional<std::vector<std::uint8_t>> guidedFlats(
    std::uint32_t width, std::uint32_t height,
    const std::vector<FlatSeed>& seeds, std::size_t workingBytes,
    IsBlocked isBlocked, OnFill onFill = {}) {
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
        onFill(x, y, label);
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

struct GuidedFlatsPreview {
    std::vector<std::uint8_t> labels;
    std::bitset<256> reachingSelectionEdge;
};

template <typename IsBlocked, typename IsOutsideSelection>
std::optional<GuidedFlatsPreview> previewGuidedFlats(
    std::uint32_t width, std::uint32_t height,
    const std::vector<FlatSeed>& seeds, std::size_t workingBytes,
    IsBlocked isBlocked, IsOutsideSelection isOutsideSelection) {
    std::bitset<256> reachingSelectionEdge;
    auto labels = guidedFlats(width, height, seeds, workingBytes, isBlocked,
        [&](std::uint32_t x, std::uint32_t y, std::uint8_t label) {
            if (reachingSelectionEdge[label]) return;
            if (x == 0 || y == 0 || x + 1 == width || y + 1 == height ||
                isOutsideSelection(x - 1, y) || isOutsideSelection(x + 1, y) ||
                isOutsideSelection(x, y - 1) || isOutsideSelection(x, y + 1)) {
                reachingSelectionEdge[label] = true;
            }
        });
    if (!labels) return std::nullopt;
    return GuidedFlatsPreview{std::move(*labels), reachingSelectionEdge};
}

} // namespace esquisse
