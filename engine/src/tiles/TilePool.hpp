#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace esquisse {

// Pool d'emplacements de tuiles (256 Ko chacun) pré-alloués par blocs de 4 Mo.
// Aucune allocation mémoire n'est effectuée après la construction.
class TilePool {
public:
    explicit TilePool(std::size_t maxSlots);

    TilePool(const TilePool&) = delete;
    TilePool& operator=(const TilePool&) = delete;
    TilePool(TilePool&&) = delete;
    TilePool& operator=(TilePool&&) = delete;

    // Acquiert un emplacement libre en O(1), ou nullptr si le pool est plein.
    std::uint8_t* acquire() noexcept;

    // Libère un emplacement précédemment acquis en O(1).
    void release(std::uint8_t* slot) noexcept;

    // Rend au système les blocs de 4 Mo dont aucun emplacement n'est utilisé.
    // Renvoie le nombre d'octets rendus.
    std::size_t releaseEmptyChunks() noexcept;

    std::size_t capacity() const noexcept { return maxSlots_; }
    std::size_t available() const noexcept { return maxSlots_ - usedSlots_; }
    std::size_t used() const noexcept { return usedSlots_; }
    std::size_t chunkCount() const noexcept { return allocatedChunks_; }

private:
    struct Chunk {
        std::unique_ptr<std::uint8_t[]> data;
        std::size_t slotCount = 0;
        std::size_t usedCount = 0;
    };

    struct SlotRef {
        std::uint8_t* ptr = nullptr;
        std::size_t chunkIndex = 0;
    };

    bool allocateNextEmptyChunk() noexcept;

    std::size_t maxSlots_ = 0;
    std::size_t usedSlots_ = 0;
    std::size_t allocatedChunks_ = 0;
    std::vector<Chunk> chunks_;
    std::vector<SlotRef> freeSlots_;
};

} // namespace esquisse
