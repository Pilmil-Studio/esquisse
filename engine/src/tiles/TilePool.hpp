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

    std::size_t capacity() const noexcept { return maxSlots_; }
    std::size_t available() const noexcept { return freeSlots_.size(); }
    std::size_t used() const noexcept { return maxSlots_ - freeSlots_.size(); }
    std::size_t chunkCount() const noexcept { return chunks_.size(); }

private:
    std::size_t maxSlots_ = 0;
    std::vector<std::unique_ptr<std::uint8_t[]>> chunks_;
    std::vector<std::uint8_t*> freeSlots_;
};

} // namespace esquisse
