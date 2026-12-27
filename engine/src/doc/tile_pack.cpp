#include "doc/tile_pack.hpp"

#include "doc/crc32.hpp"
#include "doc/posix_io.hpp"

#include <cerrno>
#include <fcntl.h>
#include <limits>
#include <stdexcept>
#include <unistd.h>

namespace esquisse {

TilePack::~TilePack() {
    close();
}

DocStatus TilePack::open(const std::string& path) {
    close();
    int fd = -1;
    do {
        fd = ::open(path.c_str(), O_RDWR | O_CREAT, 0644);
    } while (fd < 0 && errno == EINTR);

    if (fd < 0) {
        return DocStatus::IoError;
    }

    std::uint64_t size = 0;
    if (!detail::fileSizeFd(fd, size)) {
        ::close(fd);
        return DocStatus::IoError;
    }

    fd_ = fd;
    write_offset_ = size;
    path_ = path;
    return DocStatus::Ok;
}

DocStatus TilePack::openReadOnly(const std::string& path) {
    close();
    int fd;
    do {
        fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    } while (fd < 0 && errno == EINTR);
    if (fd < 0) return DocStatus::IoError;
    if (!detail::fileSizeFd(fd, write_offset_)) {
        ::close(fd);
        return DocStatus::IoError;
    }
    fd_ = fd;
    path_ = path;
    read_only_ = true;
    return DocStatus::Ok;
}

void TilePack::close() {
    if (fd_ >= 0) {
        ::close(fd_);
        fd_ = -1;
    }
    write_offset_ = 0;
    read_only_ = false;
    path_.clear();
}

ColdHandle TilePack::put(TileKey key, const std::vector<std::uint8_t>& block) {
    if (fd_ < 0 || read_only_) {
        throw std::runtime_error("TilePack::put appelé sur un fichier fermé");
    }
    if (block.size() > std::numeric_limits<std::uint32_t>::max()) {
        throw std::runtime_error("TilePack::put : bloc trop volumineux");
    }

    const std::uint32_t len = static_cast<std::uint32_t>(block.size());
    std::uint8_t header[kHeaderSize];
    detail::encodeU64Le(header, key);
    detail::encodeU32Le(header + 8, len);

    std::uint32_t crc = crc32(header, 12);
    crc = crc32Update(crc, block.data(), block.size());
    detail::encodeU32Le(header + 12, crc);

    if (::lseek(fd_, static_cast<off_t>(write_offset_), SEEK_SET) < 0) {
        throw std::runtime_error("TilePack::put : échec de lseek");
    }
    if (!detail::writeAll(fd_, header, sizeof(header))) {
        throw std::runtime_error("TilePack::put : échec d'écriture de l'en-tête");
    }
    if (!block.empty() && !detail::writeAll(fd_, block.data(), block.size())) {
        throw std::runtime_error("TilePack::put : échec d'écriture du bloc");
    }

    const ColdHandle handle = write_offset_;
    write_offset_ += kHeaderSize + static_cast<std::uint64_t>(len);
    return handle;
}

bool TilePack::get(ColdHandle handle, std::vector<std::uint8_t>& out) {
    TileKey unused_key = 0;
    return getWithKey(handle, unused_key, out);
}

bool TilePack::getWithKey(ColdHandle handle, TileKey& key_out, std::vector<std::uint8_t>& out) {
    if (fd_ < 0) {
        return false;
    }
    if (handle > write_offset_ || write_offset_ - handle < kHeaderSize) {
        return false;
    }

    std::uint8_t header[kHeaderSize];
    if (!detail::preadExact(fd_, header, sizeof(header), handle)) {
        return false;
    }

    const TileKey key = detail::decodeU64Le(header);
    const std::uint32_t len = detail::decodeU32Le(header + 8);
    const std::uint32_t expected_crc = detail::decodeU32Le(header + 12);

    const std::uint64_t remaining = write_offset_ - (handle + kHeaderSize);
    if (static_cast<std::uint64_t>(len) > remaining) {
        return false;
    }

    std::vector<std::uint8_t> temp(len);
    if (len > 0 && !detail::preadExact(fd_, temp.data(), len, handle + kHeaderSize)) {
        return false;
    }

    std::uint32_t actual_crc = crc32(header, 12);
    actual_crc = crc32Update(actual_crc, temp.data(), temp.size());
    if (actual_crc != expected_crc) {
        return false;
    }

    key_out = key;
    out = std::move(temp);
    return true;
}

bool TilePack::readEntrySize(ColdHandle handle, std::uint32_t& block_len_out) const {
    if (fd_ < 0) {
        return false;
    }
    if (handle > write_offset_ || write_offset_ - handle < kHeaderSize) {
        return false;
    }
    std::uint8_t header[kHeaderSize];
    if (!detail::preadExact(fd_, header, sizeof(header), handle)) {
        return false;
    }
    const std::uint32_t len = detail::decodeU32Le(header + 8);
    if (static_cast<std::uint64_t>(len) > write_offset_ - (handle + kHeaderSize)) {
        return false;
    }
    block_len_out = len;
    return true;
}

DocStatus TilePack::flush() {
    if (fd_ < 0 || read_only_) {
        return DocStatus::IoError;
    }
    return detail::fsyncFd(fd_) ? DocStatus::Ok : DocStatus::IoError;
}

} // namespace esquisse
