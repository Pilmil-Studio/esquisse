#pragma once

#include <cstddef>
#include <cstdint>

#include "tiles/ColdStorage.hpp"

namespace esquisse {

inline constexpr std::size_t kTileWidth = 256;
inline constexpr std::size_t kTileHeight = 256;
inline constexpr std::size_t kTileChannels = 4; // RGBA8 prémultiplié
inline constexpr std::size_t kTilePixels = kTileWidth * kTileHeight;
inline constexpr std::size_t kTileBytes = kTilePixels * kTileChannels; // 262 144 octets (256 Ko)

inline constexpr std::size_t kMaskTileBytes = kTilePixels; // 65 536 octets (64 Ko), 1 octet par pixel
static_assert(kTileBytes % kMaskTileBytes == 0, "un emplacement 256 Ko doit se découper en tuiles de masque");
inline constexpr std::size_t kMaskTilesPerSlot = kTileBytes / kMaskTileBytes; // 4

// Taille en octets de la tuile désignée par `key` : 64 Ko pour le plan de masque 8 bits, 256 Ko sinon.
inline constexpr std::size_t tileBytes(TileKey key) noexcept {
    return isLayerMask8Key(key) ? kMaskTileBytes : kTileBytes;
}

inline constexpr std::size_t kPoolChunkSlots = 16; // 16 emplacements par bloc de 4 Mo
inline constexpr std::size_t kPoolChunkBytes = kPoolChunkSlots * kTileBytes; // 4 194 304 octets

} // namespace esquisse
