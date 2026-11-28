#pragma once

#include <cstddef>
#include <cstdint>

namespace esquisse {

inline constexpr std::size_t kTileWidth = 256;
inline constexpr std::size_t kTileHeight = 256;
inline constexpr std::size_t kTileChannels = 4; // RGBA8 prémultiplié
inline constexpr std::size_t kTilePixels = kTileWidth * kTileHeight;
inline constexpr std::size_t kTileBytes = kTilePixels * kTileChannels; // 262 144 octets (256 Ko)

inline constexpr std::size_t kPoolChunkSlots = 16; // 16 emplacements par bloc de 4 Mo
inline constexpr std::size_t kPoolChunkBytes = kPoolChunkSlots * kTileBytes; // 4 194 304 octets

} // namespace esquisse
