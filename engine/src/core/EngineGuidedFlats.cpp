#include "core/Engine.hpp"

#include <algorithm>

#include "selection/GuidedFlats.hpp"
#include "tiles/TileConstants.hpp"

namespace esquisse {

int Engine::prepareGuidedFlats(
    int referenceId, const std::vector<FlatSeed>& canvasSeeds, std::size_t workingBytes,
    CanvasRect& region, std::vector<std::uint8_t>& labels) {
    if (!docOpen_ || !tileStore_ || strokeActive_ || transform_.active || !deferredReplay_.empty()) {
        return ES_ERR_STATE;
    }
    const int referenceIndex = referenceId > 0 ? findLayerIndex(static_cast<std::uint32_t>(referenceId)) : -1;
    if (selection_.whole || canvasSeeds.empty() || referenceIndex < 0 ||
        layers_[static_cast<std::size_t>(referenceIndex)].isGroup()) {
        return ES_ERR_ARGUMENT;
    }
    const auto box = selectionCoverageBounds(
        selection_, static_cast<int>(cfg_.canvas_w), static_cast<int>(cfg_.canvas_h));
    if (box.empty()) {
        return ES_ERR_ARGUMENT;
    }

    constexpr int tileSide = static_cast<int>(kTileWidth);
    const auto width = static_cast<std::uint32_t>(box.x1 - box.x0);
    const auto height = static_cast<std::uint32_t>(box.y1 - box.y0);
    const auto area = static_cast<std::uint64_t>(width) * height;
    if (workingBytes <= kSelectionTilePixels ||
        area > (workingBytes - kSelectionTilePixels) / 6u ||
        canvasSeeds.size() > kSelectionMaxPoints ||
        canvasSeeds.size() * sizeof(FlatSeed) > workingBytes - kSelectionTilePixels - area * 6u) {
        return ES_ERR_MEMORY;
    }

    std::vector<FlatSeed> seeds;
    seeds.reserve(canvasSeeds.size());
    const auto left = static_cast<std::uint32_t>(box.x0);
    const auto top = static_cast<std::uint32_t>(box.y0);
    for (const auto& seed : canvasSeeds) {
        if (seed.x >= left && seed.y >= top && seed.x - left < width && seed.y - top < height &&
            seed.label != 0) {
            seeds.push_back({seed.x - left, seed.y - top, seed.label});
        }
    }
    if (seeds.empty()) {
        return ES_ERR_ARGUMENT;
    }

    flushAndCollectReadbacks();
    std::vector<std::uint8_t> blocked(static_cast<std::size_t>(area));
    SelectionMaskCache selectionMask(selection_, 1);
    for (int ty = box.y0 / tileSide; ty <= (box.y1 - 1) / tileSide; ++ty) {
        for (int tx = box.x0 / tileSide; tx <= (box.x1 - 1) / tileSide; ++tx) {
            const std::uint8_t* coverage = nullptr;
            const auto kind = selectionMask.get(tx, ty, coverage);
            if (kind != SelectionTileKind::Empty &&
                !tileStore_->read(makeTileKey(static_cast<std::uint16_t>(referenceId), tx, ty),
                                  scratchTileA_.data())) {
                return ES_ERR_IO;
            }
            const int tileLeft = tx * tileSide;
            const int tileTop = ty * tileSide;
            for (int y = std::max(tileTop, box.y0); y < std::min(tileTop + tileSide, box.y1); ++y) {
                for (int x = std::max(tileLeft, box.x0); x < std::min(tileLeft + tileSide, box.x1); ++x) {
                    const auto tilePixel = static_cast<std::size_t>(y - tileTop) * tileSide + x - tileLeft;
                    blocked[static_cast<std::size_t>(y - box.y0) * width + x - box.x0] =
                        kind == SelectionTileKind::Empty ||
                        (kind == SelectionTileKind::Partial && coverage[tilePixel] == 0) ||
                        scratchTileA_[tilePixel * 4 + 3] >= 128;
                }
            }
        }
    }

    auto result = guidedFlats(width, height, seeds, static_cast<std::size_t>(area) * 5u,
                             [&](std::uint32_t x, std::uint32_t y) { return blocked[y * width + x] != 0; });
    if (!result) {
        return ES_ERR_MEMORY;
    }
    if (std::none_of(result->begin(), result->end(), [](std::uint8_t label) { return label != 0; })) {
        return ES_ERR_ARGUMENT;
    }
    region = box;
    labels = std::move(*result);
    return ES_OK;
}

int Engine::generateGuidedFlats(
    int referenceId, const std::vector<FlatSeed>& seeds,
    const std::array<std::uint32_t, 256>& palette, std::size_t workingBytes) {
    CanvasRect region{};
    std::vector<std::uint8_t> labels;
    // L'import garde simultanément les pixels droits et prémultipliés.
    const std::size_t preparationBudget = workingBytes / 3u * 2u;
    const int result = prepareGuidedFlats(referenceId, seeds, preparationBudget, region, labels);
    if (result != ES_OK) {
        return result;
    }

    std::vector<std::uint8_t> rgba(labels.size() * 4u);
    for (std::size_t i = 0; i < labels.size(); ++i) {
        const auto color = labels[i] == 0 ? 0u : palette[labels[i]];
        rgba[i * 4u] = static_cast<std::uint8_t>(color >> 16);
        rgba[i * 4u + 1u] = static_cast<std::uint8_t>(color >> 8);
        rgba[i * 4u + 2u] = static_cast<std::uint8_t>(color);
        rgba[i * 4u + 3u] = static_cast<std::uint8_t>(color >> 24);
    }
    return importImage(rgba.data(), region.x1 - region.x0, region.y1 - region.y0,
                       ES_IMPORT_NORMAL, region.x0, region.y0);
}

} // namespace esquisse
