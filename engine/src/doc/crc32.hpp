#pragma once

#include <cstddef>
#include <cstdint>

namespace esquisse {

/// Met à jour un CRC32 (polynôme IEEE 802.3, 0xEDB88320) de façon incrémentale.
/// Valeur initiale attendue pour un nouveau calcul : 0.
std::uint32_t crc32Update(std::uint32_t current_crc, const void* data, std::size_t size);

/// Calcule le CRC32 (polynôme IEEE 802.3) d'un tampon mémoire.
std::uint32_t crc32(const void* data, std::size_t size);

} // namespace esquisse
