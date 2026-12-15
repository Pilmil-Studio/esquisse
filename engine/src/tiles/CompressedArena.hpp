#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

#include "tiles/TileConstants.hpp"

namespace esquisse {

// Bloc alloué dans l'arène compressée.
struct ArenaBlock {
    std::unique_ptr<std::uint8_t[]> data;
    std::uint32_t dataSize = 0; // Taille utile (compressée ou brute)
    std::uint32_t rawBytes = static_cast<std::uint32_t>(kTileBytes); // Taille de la tuile en clair (256 Ko ou 64 Ko)
    std::uint8_t sizeClass = 0; // Indice de classe [0..5]
    bool compressed = false;

    explicit operator bool() const noexcept { return data != nullptr; }
};

// Arène de blocs LZ4 par classes de taille fixes (8, 16, 32, 64, 128 et 256 Ko).
// Réutilise les blocs libérés de même classe pour limiter la fragmentation.
class CompressedArena {
public:
    static constexpr std::size_t kNumSizeClasses = 6;
    static constexpr std::array<std::size_t, kNumSizeClasses> kClassSizes = {
        8 * 1024,
        16 * 1024,
        32 * 1024,
        64 * 1024,
        128 * 1024,
        256 * 1024,
    };

    explicit CompressedArena(std::size_t budgetBytes);

    CompressedArena(const CompressedArena&) = delete;
    CompressedArena& operator=(const CompressedArena&) = delete;
    CompressedArena(CompressedArena&&) = delete;
    CompressedArena& operator=(CompressedArena&&) = delete;

    // Compresse une tuile de `bytes` octets (kTileBytes ou kMaskTileBytes). Stockage brut si la compression
    // dépasse 128 Ko (tuile RGBA) ou ne fait pas gagner de place (tuile de masque).
    ArenaBlock store(const std::uint8_t* pixels, std::size_t bytes = kTileBytes);

    // Libère un bloc et le replace dans la liste libre de sa classe.
    void release(ArenaBlock& block) noexcept;

    // Décompresse (ou copie si brut) le bloc dans outPixels (block.rawBytes octets).
    bool read(const ArenaBlock& block, std::uint8_t* outPixels) const noexcept;

    // Exporte les octets utiles du bloc (pour écriture vers ColdStorage).
    void exportPayload(const ArenaBlock& block, std::vector<std::uint8_t>& out) const;

    // Décompresse un bloc issu de ColdStorage dans outPixels (`bytes` octets).
    static bool decompressPayload(const std::vector<std::uint8_t>& payload,
                                  std::uint8_t* outPixels,
                                  std::size_t bytes = kTileBytes) noexcept;

    std::size_t budgetBytes() const noexcept { return budgetBytes_; }
    std::size_t usedBytes() const noexcept { return usedBytes_; }
    std::size_t backingBytes() const noexcept { return backingBytes_; }
    std::size_t freeListCount(std::size_t classIndex) const noexcept;

    // Rend au système les tampons libres gardés pour réutilisation.
    // Appelé sous forte pression mémoire, quand la réutilisation compte moins que la RAM.
    void releaseFreeBuffers() noexcept;

    static std::size_t classSize(std::size_t classIndex) noexcept {
        return kClassSizes[classIndex];
    }

private:
    std::unique_ptr<std::uint8_t[]> acquireBuffer(std::size_t classIndex);

    std::size_t budgetBytes_ = 0;
    std::size_t usedBytes_ = 0;
    std::size_t backingBytes_ = 0;
    std::vector<std::uint8_t> compressScratch_;
    std::array<std::vector<std::unique_ptr<std::uint8_t[]>>, kNumSizeClasses> freeLists_;
};

} // namespace esquisse
