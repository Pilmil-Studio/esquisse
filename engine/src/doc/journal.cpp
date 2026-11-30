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
           raw <= static_cast<std::uint8_t>(RecordType::SELECTION_TO_LAYER);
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
    write_seq_ = 0;
    sync_request_seq_ = 0;
    sync_started_seq_ = 0;
    sync_done_seq_ = 0;
    sync_in_progress_ = false;
    sync_error_ = false;
    stop_requested_ = false;
    sync_thread_ = std::thread(&JournalWriter::syncWorkerLoop, this);
    return DocStatus::Ok;
}

void JournalWriter::close() {
    if (sync_thread_.joinable()) {
        {
            std::lock_guard<std::mutex> lock(sync_mutex_);
            // Arrêt propre après une dernière synchronisation :
            // On s'assure que toutes les écritures sont persistées sur disque.
            const std::uint64_t target = std::max(write_seq_, sync_done_seq_ + 1);
            sync_request_seq_ = std::max(sync_request_seq_, target);
            stop_requested_ = true;
        }
        sync_cv_.notify_all();
        sync_thread_.join();
    }
    if (fd_ >= 0) {
        ::close(fd_);
        fd_ = -1;
    }
    has_last_seq_ = false;
    last_seq_ = 0;
    write_seq_ = 0;
    sync_request_seq_ = 0;
    sync_started_seq_ = 0;
    sync_done_seq_ = 0;
    sync_in_progress_ = false;
    sync_error_ = false;
    stop_requested_ = false;
}

void JournalWriter::syncWorkerLoop() {
    while (true) {
        std::uint64_t target_seq = 0;
        int fd = -1;
        SyncFn sync_fn;

        {
            std::unique_lock<std::mutex> lock(sync_mutex_);
            sync_cv_.wait(lock, [this] {
                return stop_requested_ || (sync_request_seq_ > sync_done_seq_);
            });

            if (stop_requested_ && sync_request_seq_ <= sync_done_seq_) {
                break;
            }

            // Fusion des demandes en attente en une seule synchronisation
            target_seq = sync_request_seq_;
            sync_started_seq_ = target_seq;
            sync_in_progress_ = true;
            fd = fd_;
            sync_fn = sync_fn_;
        }

        // Pas de verrou tenu pendant fdatasync
        const bool ok = (fd >= 0) ? (sync_fn ? sync_fn(fd) : detail::fdatasyncFd(fd)) : true;

        {
            std::lock_guard<std::mutex> lock(sync_mutex_);
            sync_in_progress_ = false;
            if (!ok) {
                sync_error_ = true;
            }
            sync_done_seq_ = std::max(sync_done_seq_, target_seq);
            sync_cv_.notify_all();

            if (stop_requested_ && sync_request_seq_ <= sync_done_seq_) {
                break;
            }
        }
    }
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

    // L'écriture reste synchrone et dans l'ordre
    if (!detail::writeAll(fd_, frame.data(), frame.size())) {
        return DocStatus::IoError;
    }

    has_last_seq_ = true;
    last_seq_ = seq;

    // Décision d'architecture (docs/architecture.md §7.4) :
    // Le fdatasync ne protège que d'une coupure de courant brutale (une appli tuée
    // par le système ne perd pas ce qui est écrit, le cache du système le garde).
    // En cas de coupure de courant, au plus le dernier trait est perdu, comme le prévoit
    // docs/architecture.md §7.4. Le fdatasync déclenché par STROKE_END est donc confié
    // à un thread de fond propre au JournalWriter pour ne pas bloquer le thread de rendu.
    {
        std::lock_guard<std::mutex> lock(sync_mutex_);
        ++write_seq_;
        if (type == RecordType::STROKE_END) {
            sync_request_seq_ = write_seq_;
            sync_cv_.notify_one();
        }
    }
    return DocStatus::Ok;
}

DocStatus JournalWriter::sync() {
    if (fd_ < 0) {
        return DocStatus::IoError;
    }
    std::unique_lock<std::mutex> lock(sync_mutex_);
    const std::uint64_t target_seq =
        std::max(write_seq_, sync_done_seq_ + (sync_in_progress_ ? 0 : 1));
    sync_request_seq_ = std::max(sync_request_seq_, target_seq);
    sync_cv_.notify_all();
    sync_cv_.wait(lock, [this, target_seq] {
        return sync_done_seq_ >= target_seq || stop_requested_;
    });
    return sync_error_ ? DocStatus::IoError : DocStatus::Ok;
}

void JournalWriter::setSyncFnForTesting(SyncFn sync_fn) {
    std::lock_guard<std::mutex> lock(sync_mutex_);
    sync_fn_ = std::move(sync_fn);
}

JournalReadResult JournalReader::readFrom(const std::string& path, std::uint64_t min_seq) {
    return readFiltered(path, min_seq, true);
}

JournalReadResult JournalReader::readAfter(const std::string& path, std::uint64_t after_seq) {
    return readFiltered(path, after_seq, false);
}

} // namespace esquisse
