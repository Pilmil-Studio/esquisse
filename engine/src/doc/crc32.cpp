#include "doc/crc32.hpp"

#include <array>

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

const std::array<std::uint32_t, 256>& crc32Table() {
    static const std::array<std::uint32_t, 256> table = makeCrc32Table();
    return table;
}

} // namespace

std::uint32_t crc32Update(std::uint32_t current_crc, const void* data, std::size_t size) {
    if (data == nullptr || size == 0) {
        return current_crc;
    }
    const auto& table = crc32Table();
    const auto* bytes = static_cast<const std::uint8_t*>(data);
    std::uint32_t c = current_crc ^ 0xFFFFFFFFu;
    for (std::size_t i = 0; i < size; ++i) {
        c = table[(c ^ bytes[i]) & 0xFFu] ^ (c >> 8);
    }
    return c ^ 0xFFFFFFFFu;
}

std::uint32_t crc32(const void* data, std::size_t size) {
    return crc32Update(0u, data, size);
}

} // namespace esquisse
