#include "tiles/TilePool.hpp"

#include <algorithm>
#include <cassert>
#include <new>

#include "tiles/TileConstants.hpp"

namespace esquisse {

TilePool::TilePool(std::size_t maxSlots)
    : maxSlots_(maxSlots) {
    if (maxSlots_ == 0) {
        return;
    }

    const std::size_t numChunks = (maxSlots_ + kPoolChunkSlots - 1) / kPoolChunkSlots;
    chunks_.resize(numChunks);
    freeSlots_.reserve(maxSlots_);

    std::size_t remaining = maxSlots_;
    for (std::size_t c = 0; c < numChunks; ++c) {
        auto data = std::make_unique<std::uint8_t[]>(kPoolChunkBytes);
        const std::size_t countInChunk = std::min(remaining, kPoolChunkSlots);
        std::uint8_t* base = data.get();
        // Empiler en ordre inverse pour distribuer d'abord le début du bloc.
        for (std::size_t i = countInChunk; i > 0; --i) {
            freeSlots_.push_back(SlotRef{base + (i - 1) * kTileBytes, c});
        }
        chunks_[c].data = std::move(data);
        chunks_[c].slotCount = countInChunk;
        chunks_[c].usedCount = 0;
        ++allocatedChunks_;
        remaining -= countInChunk;
    }
}

bool TilePool::allocateNextEmptyChunk() noexcept {
    for (std::size_t c = 0; c < chunks_.size(); ++c) {
        Chunk& chunk = chunks_[c];
        if (chunk.data != nullptr) {
            continue;
        }
        std::unique_ptr<std::uint8_t[]> data(new (std::nothrow) std::uint8_t[kPoolChunkBytes]());
        if (!data) {
            return false;
        }
        std::uint8_t* base = data.get();
        for (std::size_t i = chunk.slotCount; i > 0; --i) {
            freeSlots_.push_back(SlotRef{base + (i - 1) * kTileBytes, c});
        }
        chunk.data = std::move(data);
        chunk.usedCount = 0;
        ++allocatedChunks_;
        return true;
    }
    return false;
}

std::uint8_t* TilePool::acquire() noexcept {
    if (freeSlots_.empty()) {
        if (usedSlots_ >= maxSlots_ || !allocateNextEmptyChunk()) {
            return nullptr;
        }
    }
    const SlotRef ref = freeSlots_.back();
    freeSlots_.pop_back();
    ++chunks_[ref.chunkIndex].usedCount;
    ++usedSlots_;
    return ref.ptr;
}

void TilePool::release(std::uint8_t* slot) noexcept {
    if (slot == nullptr) {
        return;
    }
    assert(usedSlots_ > 0);
    for (std::size_t c = 0; c < chunks_.size(); ++c) {
        Chunk& chunk = chunks_[c];
        std::uint8_t* base = chunk.data.get();
        if (base == nullptr) {
            continue;
        }
        if (slot >= base && slot < base + chunk.slotCount * kTileBytes) {
            assert((static_cast<std::size_t>(slot - base) % kTileBytes) == 0);
            assert(chunk.usedCount > 0);
            --chunk.usedCount;
            --usedSlots_;
            freeSlots_.push_back(SlotRef{slot, c});
            return;
        }
    }
    assert(false && "TilePool::release : pointeur inconnu");
}

std::size_t TilePool::releaseEmptyChunks() noexcept {
    std::size_t freedChunks = 0;
    for (Chunk& chunk : chunks_) {
        if (chunk.data != nullptr && chunk.usedCount == 0) {
            chunk.data.reset();
            ++freedChunks;
            --allocatedChunks_;
        }
    }
    if (freedChunks == 0) {
        return 0;
    }
    freeSlots_.erase(
        std::remove_if(freeSlots_.begin(), freeSlots_.end(),
                       [this](const SlotRef& ref) {
                           return chunks_[ref.chunkIndex].data == nullptr;
                       }),
        freeSlots_.end());
    return freedChunks * kPoolChunkBytes;
}

} // namespace esquisse
