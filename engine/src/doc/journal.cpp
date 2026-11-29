#include "doc/journal.hpp"

#include "doc/crc32.hpp"
#include "doc/posix_io.hpp"

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <limits>
#include <unistd.h>

namespace esquisse {

namespace {

constexpr std::size_t kRecordMinBodySize = 1 + 8; // type:u8 + seq:u64

JournalReadResult readFiltered(const std::string& path, std::uint64_t seq_threshold, bool inclusive) {
    JournalReadResult result;

    int fd = -1;
    do {
        fd = ::open(path.c_str(), O_RDONLY);
    } while (fd < 0 && errno == EINTR);

    if (fd < 0) {
        result.status = (errno == ENOENT) ? DocStatus::NotFound : DocStatus::IoError;
        return result;
    }

    std::uint64_t file_size = 0;
    if (!detail::fileSizeFd(fd, file_size)) {
        ::close(fd);
        result.status = DocStatus::IoError;
        return result;
    }

    // Lecture par fenêtres de 256 Ko : un journal non tronqué compte des milliers d'enregistrements.
    std::vector<std::uint8_t> window(256u * 1024u);
    std::uint64_t window_start = 0;
    std::size_t window_len = 0;
    auto readAt = [&](std::uint64_t pos, std::uint8_t* dst, std::size_t n) -> bool {
        if (n > window.size()) {
            return detail::preadExact(fd, dst, n, pos);
        }
        if (pos < window_start || pos + n > window_start + window_len) {
            const std::uint64_t want = std::min<std::uint64_t>(window.size(), file_size - pos);
            if (want < n || !detail::preadExact(fd, window.data(), static_cast<std::size_t>(want), pos)) {
                return false;
            }
            window_start = pos;
            window_len = static_cast<std::size_t>(want);
        }
        std::memcpy(dst, window.data() + (pos - window_start), n);
        return true;
    };

    std::uint64_t offset = 0;
    std::vector<std::uint8_t> body_and_crc;
    while (offset < file_size) {
        if (file_size - offset < 4) {
            result.stopped_on_corruption = true;
            break;
        }

        std::uint8_t len_buf[4];
        if (!readAt(offset, len_buf, 4)) {
            result.status = DocStatus::IoError;
            ::close(fd);
            return result;
        }
        const std::uint32_t length = detail::decodeU32Le(len_buf);
        if (length < kRecordMinBodySize) {
            result.stopped_on_corruption = true;
            break;
        }

        const std::uint64_t total_record_size = 4ull + static_cast<std::uint64_t>(length) + 4ull;
        if (total_record_size > file_size - offset) {
            result.stopped_on_corruption = true;
            break;
        }

        body_and_crc.resize(static_cast<std::size_t>(length) + 4u);
        if (!readAt(offset + 4, body_and_crc.data(), body_and_crc.size())) {
            result.status = DocStatus::IoError;
            ::close(fd);
            return result;
        }

        const std::uint32_t expected_crc = detail::decodeU32Le(body_and_crc.data() + length);
        const std::uint32_t actual_crc = crc32(body_and_crc.data(), length);
        if (actual_crc != expected_crc) {
            result.stopped_on_corruption = true;
            break;
        }

        const std::uint8_t raw_type = body_and_crc[0];
        if (!isValidRecordType(raw_type)) {
            result.stopped_on_corruption = true;
            break;
        }

        const std::uint64_t seq = detail::decodeU64Le(body_and_crc.data() + 1);
        const bool keep = inclusive ? (seq >= seq_threshold) : (seq > seq_threshold);
        if (keep) {
            JournalRecord rec;
            rec.type = static_cast<RecordType>(raw_type);
            rec.seq = seq;
            const std::size_t payload_size = static_cast<std::size_t>(length) - kRecordMinBodySize;
            rec.payload.assign(
                body_and_crc.data() + kRecordMinBodySize,
                body_and_crc.data() + kRecordMinBodySize + payload_size);
            result.records.push_back(std::move(rec));
        }

        result.last_valid_record_offset = offset;
        result.has_valid_record = true;
        offset += total_record_size;
        result.valid_end_offset = offset;
    }

    ::close(fd);
    result.status = DocStatus::Ok;
    return result;
}

} // namespace

bool isValidRecordType(std::uint8_t raw) {
    return raw >= static_cast<std::uint8_t>(RecordType::STROKE_BEGIN) &&
           raw <= static_cast<std::uint8_t>(RecordType::TRANSFORM);
}

JournalWriter::~JournalWriter() {
    close();
}

DocStatus JournalWriter::open(const std::string& path) {
    // Après un arrêt brutal, le journal peut finir par un enregistrement coupé.
    // On le retire avant d'ajouter quoi que ce soit : sinon les nouveaux
    // enregistrements seraient écrits derrière lui, et la lecture, qui s'arrête
    // au premier enregistrement invalide, ne les verrait jamais.
    const JournalReadResult existing = JournalReader::readFrom(path, 0);
    if (existing.status != DocStatus::Ok && existing.status != DocStatus::NotFound) {
        return existing.status;
    }
    return openAt(path, existing.valid_end_offset);
}

DocStatus JournalWriter::openAt(const std::string& path, std::uint64_t valid_end_offset) {
    close();
    int fd = -1;
    do {
        fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_APPEND, 0644);
    } while (fd < 0 && errno == EINTR);

    if (fd < 0) {
        return DocStatus::IoError;
    }

    std::uint64_t size = 0;
    if (!detail::fileSizeFd(fd, size)) {
        ::close(fd);
        return DocStatus::IoError;
    }
    if (size > valid_end_offset) {
        int rc = 0;
        do {
            rc = ::ftruncate(fd, static_cast<off_t>(valid_end_offset));
        } while (rc != 0 && errno == EINTR);
        if (rc != 0 || !detail::fsyncFd(fd)) {
            ::close(fd);
            return DocStatus::IoError;
        }
    }

    fd_ = fd;
    has_last_seq_ = false;
    last_seq_ = 0;
    return DocStatus::Ok;
}

void JournalWriter::close() {
    if (fd_ >= 0) {
        ::close(fd_);
        fd_ = -1;
    }
    has_last_seq_ = false;
    last_seq_ = 0;
}

DocStatus JournalWriter::append(
    RecordType type, std::uint64_t seq, const std::vector<std::uint8_t>& payload) {
    if (fd_ < 0) {
        return DocStatus::IoError;
    }
    if (!isValidRecordType(static_cast<std::uint8_t>(type))) {
        return DocStatus::InvalidArgument;
    }
    if (has_last_seq_ && seq <= last_seq_) {
        return DocStatus::InvalidArgument;
    }
    if (payload.size() > static_cast<std::size_t>(std::numeric_limits<std::uint32_t>::max()) - kRecordMinBodySize) {
        return DocStatus::InvalidArgument;
    }

    const std::uint32_t length = static_cast<std::uint32_t>(kRecordMinBodySize + payload.size());
    std::vector<std::uint8_t> frame;
    frame.reserve(4u + length + 4u);

    detail::appendU32Le(frame, length);
    detail::appendU8(frame, static_cast<std::uint8_t>(type));
    detail::appendU64Le(frame, seq);
    frame.insert(frame.end(), payload.begin(), payload.end());

    const std::uint32_t crc = crc32(frame.data() + 4, length);
    detail::appendU32Le(frame, crc);

    if (!detail::writeAll(fd_, frame.data(), frame.size())) {
        return DocStatus::IoError;
    }

    has_last_seq_ = true;
    last_seq_ = seq;

    if (type == RecordType::STROKE_END) {
        if (!detail::fdatasyncFd(fd_)) {
            return DocStatus::IoError;
        }
    }
    return DocStatus::Ok;
}

DocStatus JournalWriter::sync() {
    if (fd_ < 0) {
        return DocStatus::IoError;
    }
    return detail::fdatasyncFd(fd_) ? DocStatus::Ok : DocStatus::IoError;
}

JournalReadResult JournalReader::readFrom(const std::string& path, std::uint64_t min_seq) {
    return readFiltered(path, min_seq, true);
}

JournalReadResult JournalReader::readAfter(const std::string& path, std::uint64_t after_seq) {
    return readFiltered(path, after_seq, false);
}

} // namespace esquisse
