#pragma once

#include <algorithm>
#include <cstdint>
#include <utility>

namespace esquisse {

struct FlatClosure {
    std::int32_t x0;
    std::int32_t y0;
    std::int32_t x1;
    std::int32_t y1;
};

// Les extrémités sont des centres de pixels en coordonnées de toile.
// Visite chaque pixel touché, coins compris, en coordonnées locales.
// Peut écrire directement dans le masque natif. Aucune allocation temporaire.
template <typename MarkBlocked>
void rasterizeFlatClosure(FlatClosure closure, std::int32_t left, std::int32_t top,
                          std::uint32_t width, std::uint32_t height, MarkBlocked markBlocked) {
    if (width == 0 || height == 0) return;
    if (closure.x0 > closure.x1) {
        std::swap(closure.x0, closure.x1);
        std::swap(closure.y0, closure.y1);
    }

    const std::int64_t right = static_cast<std::int64_t>(left) + width - 1;
    const std::int64_t bottom = static_cast<std::int64_t>(top) + height - 1;
    const auto firstColumn = std::max(closure.x0, left);
    const auto lastColumn = std::min<std::int64_t>(closure.x1, right);
    if (firstColumn > lastColumn || std::max(closure.y0, closure.y1) < top ||
        std::min(closure.y0, closure.y1) > bottom) {
        return;
    }

    const auto run = static_cast<std::uint64_t>(static_cast<std::int64_t>(closure.x1) - closure.x0);
    const auto deltaY = static_cast<std::int64_t>(closure.y1) - closure.y0;
    const auto rise = static_cast<std::uint64_t>(deltaY < 0 ? -deltaY : deltaY);
    const auto rowAt = [&](std::uint64_t distance) -> std::int64_t {
        const auto offset = static_cast<std::int64_t>(distance);
        return closure.y0 + (deltaY < 0 ? -offset : offset);
    };

    // Au bord après la colonne i, la distance verticale vaut (i + 1/2) * rise / run.
    // Garder le demi séparé évite de doubler le produit des écarts sur 32 bits.
    const auto rowDistanceAtEdge = [&](std::uint64_t i, bool trailingEdge) {
        const auto numerator = i * rise + rise / 2;
        const auto twiceRemainder = 2 * (numerator % run) + rise % 2;
        const bool roundUp = twiceRemainder > run || (twiceRemainder == run && trailingEdge);
        return numerator / run + roundUp;
    };

    for (std::int64_t x = firstColumn; x <= lastColumn; ++x) {
        const auto column = static_cast<std::uint64_t>(x - closure.x0);
        const auto entry = rowAt(column == 0 ? 0 : rowDistanceAtEdge(column - 1, false));
        const auto exit = rowAt(column == run ? rise : rowDistanceAtEdge(column, true));
        const auto firstRow = std::max<std::int64_t>(top, std::min(entry, exit));
        const auto lastRow = std::min(bottom, std::max(entry, exit));
        for (auto y = firstRow; y <= lastRow; ++y) {
            markBlocked(static_cast<std::uint32_t>(x - left), static_cast<std::uint32_t>(y - top));
        }
    }
}

} // namespace esquisse
