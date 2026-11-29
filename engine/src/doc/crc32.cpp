#include "doc/crc32.hpp"

#include <array>
#include <cstddef>

namespace esquisse {
namespace {

constexpr std::uint32_t kCrc32Poly = 0xEDB88320u;

std::array<std::uint32_t, 256> makeCrc32Table() {
    std::array<std::uint32_t, 256> table{};
    for (std::uint32_t i = 0; i < 256; ++i) {
        std::uint32_t c = i;
        for (int bit = 0; bit < 8; ++bit) {
            if ((c & 1u) != 0u) {
                c = kCrc32Poly ^ (c >> 1);
            } else {
                c >>= 1;
            }
        }
        table[i] = c;
    }
    return table;
}

// Tables « slicing-by-8 » : huit octets par tour de boucle (les tuiles font des dizaines de Ko).
using Crc32Tables = std::array<std::array<std::uint32_t, 256>, 8>;

const Crc32Tables& crc32Tables() {
    static const Crc32Tables tables = []() {
        Crc32Tables t{};
        t[0] = makeCrc32Table();
        for (std::uint32_t i = 0; i < 256; ++i) {
            for (std::size_t k = 1; k < 8; ++k) {
                t[k][i] = (t[k - 1][i] >> 8) ^ t[0][t[k - 1][i] & 0xFFu];
            }
        }
        return t;
    }();
    return tables;
}

} // namespace

std::uint32_t crc32Update(std::uint32_t current_crc, const void* data, std::size_t size) {
    if (data == nullptr || size == 0) {
        return current_crc;
    }
    const auto& t = crc32Tables();
    const auto* bytes = static_cast<const std::uint8_t*>(data);
    std::uint32_t c = current_crc ^ 0xFFFFFFFFu;
    while (size >= 8) {
        const std::uint32_t lo = c ^ (static_cast<std::uint32_t>(bytes[0]) | (static_cast<std::uint32_t>(bytes[1]) << 8) |
                                      (static_cast<std::uint32_t>(bytes[2]) << 16) | (static_cast<std::uint32_t>(bytes[3]) << 24));
        const std::uint32_t hi = static_cast<std::uint32_t>(bytes[4]) | (static_cast<std::uint32_t>(bytes[5]) << 8) |
                                 (static_cast<std::uint32_t>(bytes[6]) << 16) | (static_cast<std::uint32_t>(bytes[7]) << 24);
        c = t[7][lo & 0xFFu] ^ t[6][(lo >> 8) & 0xFFu] ^ t[5][(lo >> 16) & 0xFFu] ^ t[4][lo >> 24] ^
            t[3][hi & 0xFFu] ^ t[2][(hi >> 8) & 0xFFu] ^ t[1][(hi >> 16) & 0xFFu] ^ t[0][hi >> 24];
        bytes += 8;
        size -= 8;
    }
    while (size-- > 0) {
        c = t[0][(c ^ *bytes++) & 0xFFu] ^ (c >> 8);
    }
    return c ^ 0xFFFFFFFFu;
}

std::uint32_t crc32(const void* data, std::size_t size) {
    return crc32Update(0u, data, size);
}

} // namespace esquisse
