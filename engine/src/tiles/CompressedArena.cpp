#include "tiles/CompressedArena.hpp"

#include <cassert>
#include <cstring>

#include "lz4/lz4.h"
#include "tiles/TileConstants.hpp"

namespace esquisse {

constexpr std::array<std::size_t, CompressedArena::kNumSizeClasses> CompressedArena::kClassSizes;

CompressedArena::CompressedArena(std::size_t budgetBytes)
    : budgetBytes_(budgetBytes),
      compressScratch_(kClassSizes[4]) { // 128 Ko max pour LZ4
}

std::size_t CompressedArena::freeListCount(std::size_t classIndex) const noexcept {
    if (classIndex >= kNumSizeClasses) {
        return 0;
    }
    return freeLists_[classIndex].size();
}

std::unique_ptr<std::uint8_t[]> CompressedArena::acquireBuffer(std::size_t classIndex) {
    auto& list = freeLists_[classIndex];
    if (!list.empty()) {
        auto ptr = std::move(list.back());
        list.pop_back();
        return ptr;
    }

    const std::size_t size = kClassSizes[classIndex];
    // Libérer d'éventuels blocs libres d'autres classes pour rester sous le plafond.
    while (backingBytes_ + size > budgetBytes_) {
        bool freedAny = false;
        for (std::size_t c = kNumSizeClasses; c > 0; --c) {
            const std::size_t idx = c - 1;
            if (idx == classIndex || freeLists_[idx].empty()) {
                continue;
            }
            freeLists_[idx].pop_back();
            backingBytes_ -= kClassSizes[idx];
            freedAny = true;
            break;
        }
        if (!freedAny) {
            break;
        }
    }

    auto buf = std::make_unique<std::uint8_t[]>(size);
    backingBytes_ += size;
    return buf;
}

void CompressedArena::releaseFreeBuffers() noexcept {
    for (std::size_t c = 0; c < kNumSizeClasses; ++c) {
        backingBytes_ -= freeLists_[c].size() * kClassSizes[c];
        freeLists_[c].clear();
        freeLists_[c].shrink_to_fit();
    }
}

ArenaBlock CompressedArena::store(const std::uint8_t* pixels, std::size_t bytes) {
    assert(pixels != nullptr);
    assert(bytes == kTileBytes || bytes == kMaskTileBytes);

    const int maxCompressed = static_cast<int>(kClassSizes[4]); // 128 Ko max pour LZ4
    const int compressedSize = LZ4_compress_default(
        reinterpret_cast<const char*>(pixels),
        reinterpret_cast<char*>(compressScratch_.data()),
        static_cast<int>(bytes),
        maxCompressed);

    ArenaBlock block;
    block.rawBytes = static_cast<std::uint32_t>(bytes);
    if (compressedSize > 0 && static_cast<std::size_t>(compressedSize) < bytes) {
        const std::size_t cSize = static_cast<std::size_t>(compressedSize);
        std::size_t classIdx = 4;
        for (std::size_t i = 0; i < 5; ++i) {
            if (cSize <= kClassSizes[i]) {
                classIdx = i;
                break;
            }
        }
        block.data = acquireBuffer(classIdx);
        block.dataSize = static_cast<std::uint32_t>(cSize);
        block.sizeClass = static_cast<std::uint8_t>(classIdx);
        block.compressed = true;
        std::memcpy(block.data.get(), compressScratch_.data(), cSize);
        usedBytes_ += kClassSizes[classIdx];
    } else {
        // Compression > 128 Ko (tuile RGBA) ou sans gain (masque) : stockage brut dans la plus petite classe
        // qui contient la tuile (256 Ko pour RGBA, 64 Ko pour un masque).
        std::size_t rawClass = kNumSizeClasses - 1;
        for (std::size_t i = 0; i < kNumSizeClasses; ++i) {
            if (bytes <= kClassSizes[i]) {
                rawClass = i;
                break;
            }
        }
        block.data = acquireBuffer(rawClass);
        block.dataSize = static_cast<std::uint32_t>(bytes);
        block.sizeClass = static_cast<std::uint8_t>(rawClass);
        block.compressed = false;
        std::memcpy(block.data.get(), pixels, bytes);
        usedBytes_ += kClassSizes[rawClass];
    }

    return block;
}

void CompressedArena::release(ArenaBlock& block) noexcept {
    if (!block.data) {
        return;
    }
    const std::size_t classIdx = block.sizeClass;
    assert(classIdx < kNumSizeClasses);
    assert(usedBytes_ >= kClassSizes[classIdx]);
    usedBytes_ -= kClassSizes[classIdx];
    freeLists_[classIdx].push_back(std::move(block.data));
    block.dataSize = 0;
    block.sizeClass = 0;
    block.compressed = false;
    block.rawBytes = static_cast<std::uint32_t>(kTileBytes);
}

bool CompressedArena::read(const ArenaBlock& block, std::uint8_t* outPixels) const noexcept {
    if (!block.data || outPixels == nullptr) {
        return false;
    }
    if (!block.compressed) {
        if (block.dataSize != block.rawBytes) {
            return false;
        }
        std::memcpy(outPixels, block.data.get(), block.rawBytes);
        return true;
    }
    const int decoded = LZ4_decompress_safe(
        reinterpret_cast<const char*>(block.data.get()),
        reinterpret_cast<char*>(outPixels),
        static_cast<int>(block.dataSize),
        static_cast<int>(block.rawBytes));
    return decoded == static_cast<int>(block.rawBytes);
}

void CompressedArena::exportPayload(const ArenaBlock& block,
                                    std::vector<std::uint8_t>& out) const {
    if (!block.data) {
        out.clear();
        return;
    }
    out.assign(block.data.get(), block.data.get() + block.dataSize);
}

bool CompressedArena::decompressPayload(const std::vector<std::uint8_t>& payload,
                                        std::uint8_t* outPixels,
                                        std::size_t bytes) noexcept {
    if (outPixels == nullptr) {
        return false;
    }
    if (payload.size() == bytes) {
        std::memcpy(outPixels, payload.data(), bytes);
        return true;
    }
    if (payload.empty() || payload.size() > kClassSizes[4]) {
        return false;
    }
    const int decoded = LZ4_decompress_safe(
        reinterpret_cast<const char*>(payload.data()),
        reinterpret_cast<char*>(outPixels),
        static_cast<int>(payload.size()),
        static_cast<int>(bytes));
    return decoded == static_cast<int>(bytes);
}

} // namespace esquisse
