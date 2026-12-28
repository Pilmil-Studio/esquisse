#include "selection/FlatIndexAsset.hpp"

#include <algorithm>
#include <fcntl.h>
#include <unistd.h>

#include "doc/posix_io.hpp"

namespace esquisse {
namespace {
constexpr std::array<std::uint8_t, 4> kMagic{'E', 'F', 'I', '1'};
constexpr std::size_t kPaletteOffset = 20;
constexpr std::size_t kHeaderSize = kPaletteOffset + 256 * 4;
}

bool writeFlatIndices(const std::string& path, const FlatIndexHeader& header,
                      const std::vector<std::uint8_t>& labels) {
    if (header.width == 0 || header.height == 0 ||
        static_cast<std::uint64_t>(header.width) * header.height != labels.size()) {
        return false;
    }
    std::array<std::uint8_t, kHeaderSize> bytes{};
    std::copy(kMagic.begin(), kMagic.end(), bytes.begin());
    detail::encodeU32Le(bytes.data() + 4, header.x);
    detail::encodeU32Le(bytes.data() + 8, header.y);
    detail::encodeU32Le(bytes.data() + 12, header.width);
    detail::encodeU32Le(bytes.data() + 16, header.height);
    for (std::size_t i = 1; i < header.palette.size(); ++i) {
        detail::encodeU32Le(bytes.data() + kPaletteOffset + i * 4, header.palette[i]);
    }

    const int fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    if (fd < 0) return false;
    const bool written = detail::writeAll(fd, bytes.data(), bytes.size()) &&
                         detail::writeAll(fd, labels.data(), labels.size()) &&
                         detail::fdatasyncFd(fd);
    if (::close(fd) == 0 && written) return true;
    ::unlink(path.c_str());
    return false;
}

bool readFlatIndexHeader(int fd, FlatIndexHeader& header) {
    std::array<std::uint8_t, kHeaderSize> bytes{};
    std::uint64_t size = 0;
    if (!detail::preadExact(fd, bytes.data(), bytes.size(), 0) ||
        !std::equal(kMagic.begin(), kMagic.end(), bytes.begin()) ||
        !detail::fileSizeFd(fd, size)) {
        return false;
    }
    FlatIndexHeader parsed;
    parsed.x = detail::decodeU32Le(bytes.data() + 4);
    parsed.y = detail::decodeU32Le(bytes.data() + 8);
    parsed.width = detail::decodeU32Le(bytes.data() + 12);
    parsed.height = detail::decodeU32Le(bytes.data() + 16);
    if (parsed.width == 0 || parsed.height == 0 || size < kHeaderSize ||
        static_cast<std::uint64_t>(parsed.width) * parsed.height != size - kHeaderSize) {
        return false;
    }
    for (std::size_t i = 1; i < parsed.palette.size(); ++i) {
        parsed.palette[i] = detail::decodeU32Le(bytes.data() + kPaletteOffset + i * 4);
    }
    header = parsed;
    return true;
}

bool readFlatIndexSpan(int fd, const FlatIndexHeader& header, std::uint32_t y,
                       std::uint32_t x, std::uint32_t count, std::uint8_t* output) {
    if (y >= header.height || x >= header.width || count > header.width - x || output == nullptr) return false;
    const std::uint64_t offset = kHeaderSize + static_cast<std::uint64_t>(y) * header.width + x;
    return detail::preadExact(fd, output, count, offset);
}

} // namespace esquisse
