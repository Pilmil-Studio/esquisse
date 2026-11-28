#include "doc/posix_io.hpp"

#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace esquisse::detail {

bool writeAll(int fd, const void* data, std::size_t size) {
    const auto* ptr = static_cast<const std::uint8_t*>(data);
    std::size_t written = 0;
    while (written < size) {
        const ssize_t n = ::write(fd, ptr + written, size - written);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            return false;
        }
        if (n == 0) {
            return false;
        }
        written += static_cast<std::size_t>(n);
    }
    return true;
}

bool readUpTo(int fd, void* data, std::size_t size, std::size_t& bytes_read) {
    auto* ptr = static_cast<std::uint8_t*>(data);
    bytes_read = 0;
    while (bytes_read < size) {
        const ssize_t n = ::read(fd, ptr + bytes_read, size - bytes_read);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            return false;
        }
        if (n == 0) {
            break;
        }
        bytes_read += static_cast<std::size_t>(n);
    }
    return true;
}

bool preadExact(int fd, void* data, std::size_t size, std::uint64_t offset) {
    auto* ptr = static_cast<std::uint8_t*>(data);
    std::size_t total = 0;
    while (total < size) {
        const ssize_t n = ::pread(
            fd, ptr + total, size - total, static_cast<off_t>(offset + total));
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            return false;
        }
        if (n == 0) {
            return false;
        }
        total += static_cast<std::size_t>(n);
    }
    return true;
}

bool fileSizeFd(int fd, std::uint64_t& out_size) {
    struct stat st {};
    if (::fstat(fd, &st) != 0) {
        return false;
    }
    if (st.st_size < 0) {
        return false;
    }
    out_size = static_cast<std::uint64_t>(st.st_size);
    return true;
}

bool fsyncFd(int fd) {
    while (::fsync(fd) != 0) {
        if (errno == EINTR) {
            continue;
        }
        return false;
    }
    return true;
}

bool fdatasyncFd(int fd) {
    while (::fdatasync(fd) != 0) {
        if (errno == EINTR) {
            continue;
        }
        return false;
    }
    return true;
}

bool fsyncDir(const std::string& dir_path) {
    int fd = -1;
    do {
        fd = ::open(dir_path.c_str(), O_RDONLY | O_DIRECTORY);
    } while (fd < 0 && errno == EINTR);

    if (fd < 0) {
        return false;
    }
    const bool ok = fsyncFd(fd);
    ::close(fd);
    return ok;
}

std::string joinPath(const std::string& dir, const std::string& name) {
    if (dir.empty()) {
        return name;
    }
    if (dir.back() == '/') {
        return dir + name;
    }
    return dir + "/" + name;
}

void encodeU32Le(std::uint8_t* dst, std::uint32_t v) {
    dst[0] = static_cast<std::uint8_t>(v & 0xFFu);
    dst[1] = static_cast<std::uint8_t>((v >> 8) & 0xFFu);
    dst[2] = static_cast<std::uint8_t>((v >> 16) & 0xFFu);
    dst[3] = static_cast<std::uint8_t>((v >> 24) & 0xFFu);
}

void encodeU64Le(std::uint8_t* dst, std::uint64_t v) {
    for (int i = 0; i < 8; ++i) {
        dst[i] = static_cast<std::uint8_t>((v >> (8 * i)) & 0xFFu);
    }
}

std::uint32_t decodeU32Le(const std::uint8_t* src) {
    return static_cast<std::uint32_t>(src[0]) |
           (static_cast<std::uint32_t>(src[1]) << 8) |
           (static_cast<std::uint32_t>(src[2]) << 16) |
           (static_cast<std::uint32_t>(src[3]) << 24);
}

std::uint64_t decodeU64Le(const std::uint8_t* src) {
    std::uint64_t v = 0;
    for (int i = 0; i < 8; ++i) {
        v |= static_cast<std::uint64_t>(src[i]) << (8 * i);
    }
    return v;
}

void appendU8(std::vector<std::uint8_t>& buf, std::uint8_t v) {
    buf.push_back(v);
}

void appendU32Le(std::vector<std::uint8_t>& buf, std::uint32_t v) {
    std::uint8_t tmp[4];
    encodeU32Le(tmp, v);
    buf.insert(buf.end(), tmp, tmp + 4);
}

void appendU64Le(std::vector<std::uint8_t>& buf, std::uint64_t v) {
    std::uint8_t tmp[8];
    encodeU64Le(tmp, v);
    buf.insert(buf.end(), tmp, tmp + 8);
}

void appendF32Le(std::vector<std::uint8_t>& buf, float v) {
    std::uint32_t bits = 0;
    static_assert(sizeof(float) == sizeof(std::uint32_t), "float doit faire 32 bits");
    std::memcpy(&bits, &v, sizeof(bits));
    appendU32Le(buf, bits);
}

bool ByteCursor::readU8(std::uint8_t& out) {
    if (remaining() < 1) {
        return false;
    }
    out = data_[pos_++];
    return true;
}

bool ByteCursor::readU32Le(std::uint32_t& out) {
    if (remaining() < 4) {
        return false;
    }
    out = decodeU32Le(data_ + pos_);
    pos_ += 4;
    return true;
}

bool ByteCursor::readU64Le(std::uint64_t& out) {
    if (remaining() < 8) {
        return false;
    }
    out = decodeU64Le(data_ + pos_);
    pos_ += 8;
    return true;
}

bool ByteCursor::readF32Le(float& out) {
    std::uint32_t bits = 0;
    if (!readU32Le(bits)) {
        return false;
    }
    std::memcpy(&out, &bits, sizeof(out));
    return true;
}

bool ByteCursor::readBytes(void* dst, std::size_t len) {
    if (remaining() < len) {
        return false;
    }
    if (len > 0) {
        std::memcpy(dst, data_ + pos_, len);
        pos_ += len;
    }
    return true;
}

} // namespace esquisse::detail
