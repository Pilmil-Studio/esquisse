#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

#include "tiles/TileConstants.hpp"

namespace esquisse {

// Pool d'emplacements de tuiles pré-alloués par blocs de 4 Mo, en deux classes de taille :
//  - 256 Ko (tuile RGBA, acquire/release) ;
//  - 64 Ko (tuile de masque 8 bits, acquireSmall/releaseSmall), taillée dans un emplacement de 256 Ko
//    (4 tuiles par emplacement). Il n'y a donc qu'un seul budget, compté en octets : un emplacement de
//    256 Ko découpé est réservé tant qu'une de ses quatre parts est utilisée, et rendu entier dès que la
//    dernière est libérée.
// Aucune allocation mémoire n'est effectuée après la construction.
class TilePool {
public:
    // maxSlots : budget total, en emplacements de 256 Ko (soit maxSlots * kTileBytes octets).
    explicit TilePool(std::size_t maxSlots);

    TilePool(const TilePool&) = delete;
    TilePool& operator=(const TilePool&) = delete;
    TilePool(TilePool&&) = delete;
    TilePool& operator=(TilePool&&) = delete;

    // Acquiert un emplacement de 256 Ko en O(1), ou nullptr si le budget est épuisé.
    std::uint8_t* acquire() noexcept;

    // Libère un emplacement de 256 Ko précédemment acquis en O(1).
    void release(std::uint8_t* slot) noexcept;

    // Acquiert un emplacement de 64 Ko, ou nullptr si le budget est épuisé.
    std::uint8_t* acquireSmall() noexcept;

    // Libère un emplacement de 64 Ko précédemment acquis.
    void releaseSmall(std::uint8_t* slot) noexcept;

    // Variantes par taille de tuile (kTileBytes ou kMaskTileBytes), pour les appelants génériques.
    std::uint8_t* acquire(std::size_t bytes) noexcept {
        return bytes == kMaskTileBytes ? acquireSmall() : acquire();
    }
    void release(std::uint8_t* slot, std::size_t bytes) noexcept {
        if (bytes == kMaskTileBytes) {
            releaseSmall(slot);
        } else {
            release(slot);
        }
    }

    // Rend au système les blocs de 4 Mo dont aucun emplacement n'est utilisé.
    // Renvoie le nombre d'octets rendus.
    std::size_t releaseEmptyChunks() noexcept;

    // Budget et occupation en emplacements de 256 Ko : un emplacement découpé en tuiles de masque compte pour un.
    std::size_t capacity() const noexcept { return maxSlots_; }
    std::size_t available() const noexcept { return maxSlots_ - usedSlots_; }
    std::size_t used() const noexcept { return usedSlots_; }
    std::size_t chunkCount() const noexcept { return allocatedChunks_; }

    // Budget et occupation en octets.
    std::size_t capacityBytes() const noexcept { return maxSlots_ * kTileBytes; }
    std::size_t reservedBytes() const noexcept { return usedSlots_ * kTileBytes; }
    // Octets réellement occupés par des tuiles (sans la perte des emplacements découpés partiellement remplis).
    std::size_t tileBytesInUse() const noexcept {
        return (usedSlots_ - splitSlots_) * kTileBytes + smallInUse_ * kMaskTileBytes;
    }

private:
    struct Chunk {
        std::unique_ptr<std::uint8_t[]> data;
        std::size_t slotCount = 0;
        std::size_t usedCount = 0;
        // Tuiles de masque utilisées dans chaque emplacement ; 0 = emplacement entier (libre ou RGBA).
        std::array<std::uint8_t, kPoolChunkSlots> smallUsed{};
    };

    struct SlotRef {
        std::uint8_t* ptr = nullptr;
        std::size_t chunkIndex = 0;
    };

    bool allocateNextEmptyChunk() noexcept;
    bool takeSlot(SlotRef& out) noexcept;
    bool locate(const std::uint8_t* slot, std::size_t& chunkIndex, std::size_t& slotIndex) const noexcept;

    std::size_t maxSlots_ = 0;
    std::size_t usedSlots_ = 0;
    std::size_t splitSlots_ = 0;   // emplacements de 256 Ko découpés en tuiles de masque
    std::size_t smallInUse_ = 0;   // tuiles de masque en cours d'utilisation
    std::size_t allocatedChunks_ = 0;
    std::vector<Chunk> chunks_;
    std::vector<SlotRef> freeSlots_;
    std::vector<std::uint8_t*> freeSmall_;
};

} // namespace esquisse
