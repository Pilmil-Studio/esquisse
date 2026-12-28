#include "core/Engine.hpp"
#include "selection/FlatIndexAsset.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>

#include "doc/posix_io.hpp"

#include "selection/GuidedFlats.hpp"
#include "tiles/TileConstants.hpp"

namespace esquisse {

int Engine::prepareGuidedFlats(
    int referenceId, const std::vector<FlatSeed>& canvasSeeds, std::size_t workingBytes,
    CanvasRect& region, std::vector<std::uint8_t>& labels, int gapPx) {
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
    constexpr std::uint8_t ink = 1u;
    constexpr std::uint8_t outsideSelection = 2u;
    constexpr std::uint8_t expandedInk = 3u;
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
                        (kind == SelectionTileKind::Partial && coverage[tilePixel] == 0)
                            ? outsideSelection : (scratchTileA_[tilePixel * 4 + 3] >= 128 ? ink : 0u);
                }
            }
        }
    }

    // Comme dans le pot de peinture, dilater l'encre dans un disque.
    // Les pixels ajoutés ne deviennent pas des centres de dilatation.
    const int radius = std::clamp(gapPx, 0, 64);
    const int w = static_cast<int>(width);
    const int h = static_cast<int>(height);
    if (radius > 0) {
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                if (blocked[static_cast<std::size_t>(y) * width + x] != ink) continue;
                bool boundary = false;
                for (int ny = std::max(0, y - 1); ny <= std::min(h - 1, y + 1) && !boundary; ++ny) {
                    for (int nx = std::max(0, x - 1); nx <= std::min(w - 1, x + 1); ++nx) {
                        if (blocked[static_cast<std::size_t>(ny) * width + nx] != ink) {
                            boundary = true;
                            break;
                        }
                    }
                }
                if (!boundary) continue;
                for (int dy = std::max(-radius, -y); dy <= std::min(radius, h - 1 - y); ++dy) {
                    const int reach = static_cast<int>(std::sqrt(radius * radius - dy * dy));
                    for (int dx = std::max(-reach, -x); dx <= std::min(reach, w - 1 - x); ++dx) {
                        auto& entry = blocked[static_cast<std::size_t>(y + dy) * width + x + dx];
                        if (entry == 0) entry = expandedInk;
                    }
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
    const std::array<std::uint32_t, 256>& palette, std::size_t workingBytes, int gapPx) {
    CanvasRect region{};
    std::vector<std::uint8_t> labels;
    // L'import garde simultanément les pixels droits et prémultipliés.
    const std::size_t preparationBudget = workingBytes / 3u * 2u;
    const int result = prepareGuidedFlats(referenceId, seeds, preparationBudget, region, labels, gapPx);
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
    const FlatIndexHeader header{
        static_cast<std::uint32_t>(region.x0), static_cast<std::uint32_t>(region.y0),
        static_cast<std::uint32_t>(region.x1 - region.x0),
        static_cast<std::uint32_t>(region.y1 - region.y0), palette,
    };
    return importImage(rgba.data(), region.x1 - region.x0, region.y1 - region.y0,
                       ES_IMPORT_NORMAL, region.x0, region.y0, &header, &labels);
}

int Engine::recolorFlat(int id, std::uint8_t label, std::uint32_t from, std::uint32_t to) {
    if (!docOpen_ || !tileStore_ || strokeActive_ || transform_.active || !deferredReplay_.empty()) {
        return ES_ERR_STATE;
    }
    if (id <= 0 || label == 0 || from == to) return ES_ERR_ARGUMENT;
    flushAndCollectReadbacks();
    LayerOpPayload op{};
    op.op = LayerOpKind::RecolorFlat;
    op.layerId = static_cast<std::uint32_t>(id);
    op.flatLabel = label;
    op.flatFrom = from;
    op.flatTo = to;
    return applyFlatRecolor(op, true, true);
}

int Engine::applyFlatRecolor(const LayerOpPayload& op, bool updateBackend, bool record) {
    noteSourceEdit(op.layerId);
    const int index = findLayerIndex(op.layerId);
    if (index < 0 || layers_[index].flat_index_seq == 0) return ES_ERR_ARGUMENT;
    const auto relative = "assets/import_" + std::to_string(layers_[index].flat_index_seq) + ".png.indices";
    const auto path = detail::joinPath(assetSourceDir_.empty() ? docDir_ : assetSourceDir_, relative);
    std::unique_ptr<std::FILE, decltype(&std::fclose)> file(std::fopen(path.c_str(), "rb"), &std::fclose);
    FlatIndexHeader header;
    if (!file || !readFlatIndexHeader(::fileno(file.get()), header)) return ES_ERR_IO;
    if (header.x > cfg_.canvas_w || header.y > cfg_.canvas_h ||
        header.width > cfg_.canvas_w - header.x || header.height > cfg_.canvas_h - header.y) {
        return ES_ERR_CORRUPTED;
    }

    auto premul = [](std::uint32_t color) {
        const auto alpha = (color >> 24) & 255u;
        return std::array<std::uint8_t, 4>{
            static_cast<std::uint8_t>(((color >> 16 & 255u) * alpha + 127u) / 255u),
            static_cast<std::uint8_t>(((color >> 8 & 255u) * alpha + 127u) / 255u),
            static_cast<std::uint8_t>(((color & 255u) * alpha + 127u) / 255u),
            static_cast<std::uint8_t>(alpha),
        };
    };
    const auto from = premul(op.flatFrom);
    const auto to = premul(op.flatTo);
    const auto endX = header.x + header.width;
    const auto endY = header.y + header.height;
    const auto side = static_cast<std::uint32_t>(kTileWidth);
    const int fd = ::fileno(file.get());
    std::array<std::uint8_t, kTileWidth> labels{};
    std::vector<std::uint8_t> tile(kTileBytes);
    UndoEntry undo;
    std::vector<std::uint32_t> modified;
    std::uint64_t seq = 0;
    for (auto ty = header.y / side; ty <= (endY - 1) / side; ++ty) {
        for (auto tx = header.x / side; tx <= (endX - 1) / side; ++tx) {
            const auto left = std::max(header.x, tx * side);
            const auto right = std::min(endX, (tx + 1) * side);
            const auto key = makeTileKey(static_cast<std::uint16_t>(op.layerId),
                                         static_cast<std::uint16_t>(tx), static_cast<std::uint16_t>(ty));
            if (!tileStore_->read(key, tile.data())) return ES_ERR_IO;
            bool changed = false;
            for (auto y = std::max(header.y, ty * side); y < std::min(endY, (ty + 1) * side); ++y) {
                if (!readFlatIndexSpan(fd, header, y - header.y, left - header.x, right - left, labels.data())) {
                    return ES_ERR_IO;
                }
                for (auto x = left; x < right; ++x) {
                    if (labels[x - left] != op.flatLabel) continue;
                    auto* pixel = tile.data() + ((y - ty * side) * side + x - tx * side) * 4;
                    if (!std::equal(from.begin(), from.end(), pixel)) continue;
                    std::copy(to.begin(), to.end(), pixel);
                    changed = true;
                }
            }
            if (!changed) continue;
            if (record && seq == 0) {
                const int rc = appendJournal(RecordType::LAYER_OP, encodeLayerOp(op), &seq);
                if (rc != ES_OK) return rc;
            }
            auto snapshot = captureSnapshotFromStore(key);
            undo.ramBytes += snapshot.kind == UndoTileSnapshot::Kind::Uniform ? 4u : snapshot.data.size();
            undo.tiles.push_back(std::move(snapshot));
            tileStore_->write(key, tile.data());
            dirtyKeys_.insert(key);
            modified.push_back((ty << 16) | tx);
            spillGrowingEntry(undo);
        }
    }
    if (!modified.empty()) {
        undoStack_.push_back(std::move(undo));
        redoStack_.clear();
        enforceUndoLimits();
        if (updateBackend) refreshBackendAfterTileEdits(op.layerId, modified);
    }
    if (seq != 0) lastCompletedSeq_ = seq;
    return ES_OK;
}

} // namespace esquisse
