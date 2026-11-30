#include "doc/async_tile_pack.hpp"

#include "doc/crc32.hpp"
#include "doc/posix_io.hpp"

#include <algorithm>
#include <cerrno>
#include <fcntl.h>
#include <limits>
#include <stdexcept>
#include <unistd.h>

namespace esquisse {
namespace {

bool pwriteExact(int fd, const void* data, std::size_t size, std::uint64_t offset) {
    const auto* ptr = static_cast<const std::uint8_t*>(data);
    std::size_t total = 0;
    while (total < size) {
        const ssize_t n = ::pwrite(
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

} // namespace

AsyncTilePack::AsyncTilePack()
    : owned_worker_(std::make_unique<IoWorker>()),
      worker_(owned_worker_.get()) {}

AsyncTilePack::AsyncTilePack(IoWorker& worker)
    : worker_(&worker) {}

AsyncTilePack::~AsyncTilePack() {
    close();
}

DocStatus AsyncTilePack::open(const std::string& path) {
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

    {
        std::lock_guard<std::mutex> lock(mutex_);
        fd_ = fd;
        disk_end_offset_ = size;
        io_error_ = false;
    }
    write_offset_ = size;
    path_ = path;
    return DocStatus::Ok;
}

void AsyncTilePack::close() {
    int fd_to_close = -1;
    {
        std::unique_lock<std::mutex> lock(mutex_);
        waitPendingWritesLocked(lock);
        fd_to_close = fd_;
        fd_ = -1;
        disk_end_offset_ = 0;
        pending_.clear();
        io_error_ = false;
    }
    if (fd_to_close >= 0) {
        ::close(fd_to_close);
    }
    write_offset_ = 0;
    path_.clear();
}

bool AsyncTilePack::isOpen() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return fd_ >= 0;
}

std::size_t AsyncTilePack::pendingCount() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return pending_ops_;
}

void AsyncTilePack::waitPendingWritesLocked(std::unique_lock<std::mutex>& lock) {
    cv_.wait(lock, [this]() { return pending_ops_ == 0; });
}

ColdHandle AsyncTilePack::put(TileKey key, const std::vector<std::uint8_t>& block) {
    if (block.size() > std::numeric_limits<std::uint32_t>::max()) {
        throw std::runtime_error("AsyncTilePack::put : bloc trop volumineux");
    }

    auto entry = std::make_shared<PendingEntry>();
    entry->key = key;
    entry->block = block;

    const ColdHandle handle = write_offset_;
    const std::uint64_t entry_size = kHeaderSize + static_cast<std::uint64_t>(block.size());

    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (fd_ < 0) {
            throw std::runtime_error("AsyncTilePack::put appelé sur un fichier fermé");
        }
        pending_.emplace(handle, entry);
        ++pending_ops_;
    }

    if (!worker_->post([this, handle, entry]() { writeEntry(handle, *entry); })) {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            pending_.erase(handle);
            --pending_ops_;
        }
        cv_.notify_all();
        throw std::runtime_error("AsyncTilePack::put : IoWorker arrêté");
    }

    write_offset_ += entry_size;
    return handle;
}

void AsyncTilePack::writeEntry(ColdHandle handle, const PendingEntry& entry) {
    int fd = -1;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        fd = fd_;
    }

    bool ok = false;
    if (fd >= 0) {
        const std::uint32_t len = static_cast<std::uint32_t>(entry.block.size());
        std::uint8_t header[kHeaderSize];
        detail::encodeU64Le(header, entry.key);
        detail::encodeU32Le(header + 8, len);

        std::uint32_t crc = crc32(header, 12);
        crc = crc32Update(crc, entry.block.data(), entry.block.size());
        detail::encodeU32Le(header + 12, crc);

        ok = pwriteExact(fd, header, sizeof(header), handle);
        if (ok && !entry.block.empty()) {
            ok = pwriteExact(fd, entry.block.data(), entry.block.size(), handle + kHeaderSize);
        }
    }

    {
        std::lock_guard<std::mutex> lock(mutex_);
        pending_.erase(handle);
        if (ok) {
            const std::uint64_t entry_end =
                handle + kHeaderSize + static_cast<std::uint64_t>(entry.block.size());
            disk_end_offset_ = std::max(disk_end_offset_, entry_end);
        } else {
            io_error_ = true;
        }
        --pending_ops_;
    }
    cv_.notify_all();
}

bool AsyncTilePack::get(ColdHandle handle, std::vector<std::uint8_t>& out) {
    TileKey unused_key = 0;
    return getWithKey(handle, unused_key, out);
}

bool AsyncTilePack::getWithKey(ColdHandle handle, TileKey& key_out, std::vector<std::uint8_t>& out) {
    int fd = -1;
    std::uint64_t end_offset = 0;
    std::shared_ptr<const PendingEntry> pending_entry;

    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (fd_ < 0) {
            return false;
        }
        const auto it = pending_.find(handle);
        if (it != pending_.end()) {
            pending_entry = it->second;
        } else {
            fd = fd_;
            end_offset = disk_end_offset_;
        }
    }

    if (pending_entry) {
        key_out = pending_entry->key;
        out = pending_entry->block;
        return true;
    }

    if (handle > end_offset || end_offset - handle < kHeaderSize) {
        return false;
    }

    std::uint8_t header[kHeaderSize];
    if (!detail::preadExact(fd, header, sizeof(header), handle)) {
        return false;
    }

    const TileKey key = detail::decodeU64Le(header);
    const std::uint32_t len = detail::decodeU32Le(header + 8);
    const std::uint32_t expected_crc = detail::decodeU32Le(header + 12);

    const std::uint64_t remaining = end_offset - (handle + kHeaderSize);
    if (static_cast<std::uint64_t>(len) > remaining) {
        return false;
    }

    std::vector<std::uint8_t> temp(len);
    if (len > 0 && !detail::preadExact(fd, temp.data(), len, handle + kHeaderSize)) {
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

DocStatus AsyncTilePack::flush() {
    int fd = -1;
    bool had_error = false;
    {
        std::unique_lock<std::mutex> lock(mutex_);
        if (fd_ < 0) {
            return DocStatus::IoError;
        }
        waitPendingWritesLocked(lock);
        fd = fd_;
        had_error = io_error_;
    }

    if (had_error || fd < 0) {
        return DocStatus::IoError;
    }
    return detail::fsyncFd(fd) ? DocStatus::Ok : DocStatus::IoError;
}

} // namespace esquisse
