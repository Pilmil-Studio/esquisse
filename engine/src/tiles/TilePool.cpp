#include "tiles/TilePool.hpp"

#include <algorithm>
#include <cassert>

#include "tiles/TileConstants.hpp"

namespace esquisse {

TilePool::TilePool(std::size_t maxSlots)
    : maxSlots_(maxSlots) {
    if (maxSlots_ == 0) {
        return;
    }

    const std::size_t numChunks = (maxSlots_ + kPoolChunkSlots - 1) / kPoolChunkSlots;
    chunks_.reserve(numChunks);
    freeSlots_.reserve(maxSlots_);

    std::size_t remaining = maxSlots_;
    for (std::size_t c = 0; c < numChunks; ++c) {
        auto chunk = std::make_unique<std::uint8_t[]>(kPoolChunkBytes);
        const std::size_t countInChunk = std::min(remaining, kPoolChunkSlots);
        std::uint8_t* base = chunk.get();
        // Empiler en ordre inverse pour distribuer d'abord le début du bloc.
        for (std::size_t i = countInChunk; i > 0; --i) {
            freeSlots_.push_back(base + (i - 1) * kTileBytes);
        }
        chunks_.push_back(std::move(chunk));
        remaining -= countInChunk;
    }
}

std::uint8_t* TilePool::acquire() noexcept {
    if (freeSlots_.empty()) {
        return nullptr;
    }
    std::uint8_t* slot = freeSlots_.back();
    freeSlots_.pop_back();
    return slot;
}

void TilePool::release(std::uint8_t* slot) noexcept {
    if (slot == nullptr) {
        return;
    }
    assert(freeSlots_.size() < maxSlots_);
    freeSlots_.push_back(slot);
}

} // namespace esquisse
