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
    freeSmall_.reserve(maxSlots_ * (kMaskTilesPerSlot - 1));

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
        chunk.smallUsed.fill(0);
        ++allocatedChunks_;
        return true;
    }
    return false;
}

bool TilePool::takeSlot(SlotRef& out) noexcept {
    if (freeSlots_.empty()) {
        if (usedSlots_ >= maxSlots_ || !allocateNextEmptyChunk()) {
            return false;
        }
    }
    out = freeSlots_.back();
    freeSlots_.pop_back();
    ++chunks_[out.chunkIndex].usedCount;
    ++usedSlots_;
    return true;
}

bool TilePool::locate(const std::uint8_t* slot, std::size_t& chunkIndex, std::size_t& slotIndex) const noexcept {
    for (std::size_t c = 0; c < chunks_.size(); ++c) {
        const Chunk& chunk = chunks_[c];
        const std::uint8_t* base = chunk.data.get();
        if (base == nullptr) {
            continue;
        }
        if (slot >= base && slot < base + chunk.slotCount * kTileBytes) {
            chunkIndex = c;
            slotIndex = static_cast<std::size_t>(slot - base) / kTileBytes;
            return true;
        }
    }
    return false;
}

std::uint8_t* TilePool::acquire() noexcept {
    SlotRef ref;
    if (!takeSlot(ref)) {
        return nullptr;
    }
    return ref.ptr;
}

std::uint8_t* TilePool::acquireSmall() noexcept {
    if (freeSmall_.empty()) {
        // Découpe un emplacement de 256 Ko entier : la première part est rendue, les autres restent libres.
        SlotRef ref;
        if (!takeSlot(ref)) {
            return nullptr;
        }
        Chunk& chunk = chunks_[ref.chunkIndex];
        const std::size_t slotIndex = static_cast<std::size_t>(ref.ptr - chunk.data.get()) / kTileBytes;
        chunk.smallUsed[slotIndex] = 1;
        ++splitSlots_;
        ++smallInUse_;
        // Ordre inverse : la part suivante dans la mémoire est distribuée la première.
        for (std::size_t i = kMaskTilesPerSlot - 1; i > 0; --i) {
            freeSmall_.push_back(ref.ptr + i * kMaskTileBytes);
        }
        return ref.ptr;
    }
    std::uint8_t* part = freeSmall_.back();
    freeSmall_.pop_back();
    std::size_t c = 0;
    std::size_t s = 0;
    const bool found = locate(part, c, s);
    assert(found);
    (void)found;
    assert(chunks_[c].smallUsed[s] > 0);
    ++chunks_[c].smallUsed[s];
    ++smallInUse_;
    return part;
}

void TilePool::release(std::uint8_t* slot) noexcept {
    if (slot == nullptr) {
        return;
    }
    assert(usedSlots_ > 0);
    std::size_t c = 0;
    std::size_t s = 0;
    if (!locate(slot, c, s)) {
        assert(false && "TilePool::release : pointeur inconnu");
        return;
    }
    Chunk& chunk = chunks_[c];
    assert((static_cast<std::size_t>(slot - chunk.data.get()) % kTileBytes) == 0);
    assert(chunk.smallUsed[s] == 0 && "TilePool::release : emplacement découpé, utiliser releaseSmall");
    assert(chunk.usedCount > 0);
    --chunk.usedCount;
    --usedSlots_;
    freeSlots_.push_back(SlotRef{slot, c});
}

void TilePool::releaseSmall(std::uint8_t* slot) noexcept {
    if (slot == nullptr) {
        return;
    }
    std::size_t c = 0;
    std::size_t s = 0;
    if (!locate(slot, c, s)) {
        assert(false && "TilePool::releaseSmall : pointeur inconnu");
        return;
    }
    Chunk& chunk = chunks_[c];
    std::uint8_t* base = chunk.data.get() + s * kTileBytes;
    assert(((slot - base) % static_cast<std::ptrdiff_t>(kMaskTileBytes)) == 0);
    assert(chunk.smallUsed[s] > 0);
    --chunk.smallUsed[s];
    --smallInUse_;
    if (chunk.smallUsed[s] > 0) {
        freeSmall_.push_back(slot);
        return;
    }
    // Dernière part libérée : retirer les parts libres de cet emplacement et le rendre entier.
    freeSmall_.erase(std::remove_if(freeSmall_.begin(), freeSmall_.end(),
                                    [base](const std::uint8_t* p) {
                                        return p >= base && p < base + kTileBytes;
                                    }),
                     freeSmall_.end());
    --splitSlots_;
    --chunk.usedCount;
    --usedSlots_;
    freeSlots_.push_back(SlotRef{base, c});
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
