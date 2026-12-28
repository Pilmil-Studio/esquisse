#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace esquisse {

struct FlatIndexHeader {
    std::uint32_t x = 0;
    std::uint32_t y = 0;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::array<std::uint32_t, 256> palette{};
};

bool writeFlatIndices(const std::string& path, const FlatIndexHeader& header,
                      const std::vector<std::uint8_t>& labels);
bool readFlatIndexHeader(int fd, FlatIndexHeader& header);
bool readFlatIndexSpan(int fd, const FlatIndexHeader& header, std::uint32_t y,
                       std::uint32_t x, std::uint32_t count, std::uint8_t* output);

} // namespace esquisse
