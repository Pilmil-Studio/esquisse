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

// `on_record(result, type, seq, payload, size)` reçoit chaque enregistrement valide ; `hash`, s'il est fourni, tous les octets du préfixe sain.
template <typename OnRecord>
JournalReadResult scanJournal(const std::string& path, OnRecord&& on_record, Sha256* hash = nullptr) {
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

        on_record(result, static_cast<RecordType>(raw_type), detail::decodeU64Le(body_and_crc.data() + 1),
                  body_and_crc.data() + kRecordMinBodySize, static_cast<std::size_t>(length) - kRecordMinBodySize);
        if (hash != nullptr) {
            hash->update(len_buf, sizeof(len_buf));
            hash->update(body_and_crc.data(), body_and_crc.size());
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

JournalReadResult readFiltered(const std::string& path, std::uint64_t seq_threshold, bool inclusive) {
    return scanJournal(path, [&](JournalReadResult& result, RecordType type, std::uint64_t seq,
                                 const std::uint8_t* payload, std::size_t size) {
        const bool keep = inclusive ? (seq >= seq_threshold) : (seq > seq_threshold);
        if (keep) {
            result.records.push_back(JournalRecord{type, seq, {payload, payload + size}});
        }
    });
}

// Tampon circulaire : enregistrements contigus alignés sur 8 octets, en-tête type:u8 (0 = reste du tampon inutilisé),
// 3 octets libres, longueur:u32, seq:u64, puis la charge utile.
constexpr std::size_t kRingHeader = 16;
constexpr std::size_t kMaxKeptFrameBytes = 256u * 1024u;

void appendU16Le(std::vector<std::uint8_t>& buf, std::uint16_t v) {
    detail::appendU8(buf, static_cast<std::uint8_t>(v & 0xFFu));
    detail::appendU8(buf, static_cast<std::uint8_t>(v >> 8));
}

bool readU16Le(detail::ByteCursor& cursor, std::uint16_t& out) {
    std::uint8_t lo = 0;
    std::uint8_t hi = 0;
    if (!cursor.readU8(lo) || !cursor.readU8(hi)) {
        return false;
    }
    out = static_cast<std::uint16_t>(lo | (hi << 8));
    return true;
}

bool readString16(detail::ByteCursor& cursor, std::string& out) {
    std::uint16_t len = 0;
    if (!readU16Le(cursor, len) || len > kMaxProvenanceStringBytes || cursor.remaining() < len) {
        return false;
    }
    out.resize(len);
    return cursor.readBytes(out.data(), len);
}

} // namespace

std::vector<std::uint8_t> encodeProvenanceGenesis(const ProvenanceGenesisPayload& in) {
    std::vector<std::uint8_t> buf;
    buf.reserve(66);
    detail::appendU8(buf, 1u);
    buf.insert(buf.end(), in.documentId.begin(), in.documentId.end());
    detail::appendU32Le(buf, in.canvasW);
    detail::appendU32Le(buf, in.canvasH);
    detail::appendU8(buf, static_cast<std::uint8_t>(in.mode));
    buf.insert(buf.end(), in.initialStateHash.begin(), in.initialStateHash.end());
    detail::appendU64Le(buf, static_cast<std::uint64_t>(in.createdUtcEpochS));
    return buf;
}

bool decodeProvenanceGenesis(const std::uint8_t* data, std::size_t size, ProvenanceGenesisPayload& out) {
    detail::ByteCursor cursor(data, size);
    ProvenanceGenesisPayload parsed;
    std::uint8_t version = 0;
    std::uint8_t mode = 0;
    std::uint64_t created = 0;
    if (!cursor.readU8(version) || version != 1u ||
        !cursor.readBytes(parsed.documentId.data(), parsed.documentId.size()) || !cursor.readU32Le(parsed.canvasW) ||
        !cursor.readU32Le(parsed.canvasH) || !cursor.readU8(mode) ||
        mode > static_cast<std::uint8_t>(GenesisMode::ForkedVariant) ||
        !cursor.readBytes(parsed.initialStateHash.data(), parsed.initialStateHash.size()) ||
        !cursor.readU64Le(created) || cursor.remaining() != 0) {
        return false;
    }
    parsed.mode = static_cast<GenesisMode>(mode);
    parsed.createdUtcEpochS = static_cast<std::int64_t>(created);
    out = parsed;
    return true;
}

std::vector<std::uint8_t> encodeProvenanceSession(const ProvenanceSessionPayload& in) {
    if (in.engineVersion.size() > kMaxProvenanceStringBytes || in.platform.size() > kMaxProvenanceStringBytes) {
        return {};
    }
    std::vector<std::uint8_t> buf;
    buf.reserve(26 + in.engineVersion.size() + in.platform.size());
    detail::appendU8(buf, 1u);
    detail::appendU32Le(buf, in.sessionIndex);
    detail::appendU8(buf, in.event);
    detail::appendU64Le(buf, in.activeSessionMs);
    detail::appendU64Le(buf, static_cast<std::uint64_t>(in.wallUtcEpochS));
    for (const std::string* s : {&in.engineVersion, &in.platform}) {
        appendU16Le(buf, static_cast<std::uint16_t>(s->size()));
        buf.insert(buf.end(), s->begin(), s->end());
    }
    return buf;
}

bool decodeProvenanceSession(const std::uint8_t* data, std::size_t size, ProvenanceSessionPayload& out) {
    detail::ByteCursor cursor(data, size);
    ProvenanceSessionPayload parsed;
    std::uint8_t version = 0;
    std::uint64_t wall = 0;
    if (!cursor.readU8(version) || version != 1u || !cursor.readU32Le(parsed.sessionIndex) ||
        !cursor.readU8(parsed.event) ||
        (parsed.event != kProvenanceSessionOpen && parsed.event != kProvenanceSessionClose) ||
        !cursor.readU64Le(parsed.activeSessionMs) || !cursor.readU64Le(wall) ||
        !readString16(cursor, parsed.engineVersion) || !readString16(cursor, parsed.platform) ||
        cursor.remaining() != 0) {
        return false;
    }
    parsed.wallUtcEpochS = static_cast<std::int64_t>(wall);
    out = std::move(parsed);
    return true;
}

bool decodeStrokeEndPayload(const std::uint8_t* data, std::size_t size, StrokeEndPayload& out) {
    detail::ByteCursor cursor(data, size);
    StrokeEndPayload parsed;
    std::uint8_t version = 0;
    if (!cursor.readU8(version) || version < 1u || version > kStrokeEndVersionKinematics) {
        return false;
    }
    if (version == kStrokeEndVersionKinematics &&
        (!cursor.readU32Le(parsed.monoDurationMs) || !readU16Le(cursor, parsed.pressureMeanMilli) ||
         !cursor.readU32Le(parsed.pressureM2Scaled) || !cursor.readU32Le(parsed.speedMeanPxS) ||
         !cursor.readU32Le(parsed.interStrokePauseMs))) {
        return false;
    }
    if (cursor.remaining() != 0) {
        return false;
    }
    out = parsed;
    return true;
}

std::vector<std::uint8_t> encodeHistoryRewrite(std::uint64_t targetSeq) {
    std::vector<std::uint8_t> out{2};
    for (int i = 0; i < 8; ++i) {
        out.push_back(static_cast<std::uint8_t>(targetSeq >> (i * 8)));
    }
    return out;
}

bool decodeHistoryRewrite(const std::uint8_t* data, std::size_t size, std::uint64_t& targetSeq) {
    if (size != 9u || data[0] != 2u) {
        return false;
    }
    targetSeq = detail::decodeU64Le(data + 1);
    return true;
}

bool isValidRecordType(std::uint8_t raw) {
    return raw >= static_cast<std::uint8_t>(RecordType::STROKE_BEGIN) &&
           raw <= static_cast<std::uint8_t>(RecordType::PROVENANCE_SESSION);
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
    path_ = path;
    provenance_on_ = false;
    chain_ = ProvenanceChain{};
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
        std::lock_guard<std::mutex> chainLock(chain_mutex_);
        ringDrainLocked();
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
    drain_requested_ = false;
}

void JournalWriter::syncWorkerLoop() {
    while (true) {
        std::uint64_t target_seq = 0;
        int fd = -1;
        SyncFn sync_fn;

        {
            std::unique_lock<std::mutex> lock(sync_mutex_);
            sync_cv_.wait(lock, [this] {
                return stop_requested_ || drain_requested_ || (sync_request_seq_ > sync_done_seq_);
            });
            drain_requested_ = false;

            if (stop_requested_ && sync_request_seq_ <= sync_done_seq_) {
                break;
            }

            // Fusion des demandes en attente en une seule synchronisation
            target_seq = sync_request_seq_;
            if (target_seq > sync_done_seq_) {
                sync_started_seq_ = target_seq;
                sync_in_progress_ = true;
                fd = fd_;
                sync_fn = sync_fn_;
            }
        }

        // Tout enregistrement compté dans target_seq est déjà dans le tampon : la chaîne précède sync_done_seq_.
        {
            std::lock_guard<std::mutex> chainLock(chain_mutex_);
            ringDrainLocked();
        }
        if (fd < 0) {
            continue;   // réveil pour hacher seulement
        }

        // Pas de verrou tenu pendant fdatasync
        const bool ok = sync_fn ? sync_fn(fd) : detail::fdatasyncFd(fd);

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
    std::vector<std::uint8_t>& frame = frame_;
    frame.clear();
    frame.reserve(4u + length + 4u);

    detail::appendU32Le(frame, length);
    detail::appendU8(frame, static_cast<std::uint8_t>(type));
    detail::appendU64Le(frame, seq);
    frame.insert(frame.end(), payload.begin(), payload.end());

    const std::uint32_t crc = crc32(frame.data() + 4, length);
    detail::appendU32Le(frame, crc);

    // L'écriture reste synchrone et dans l'ordre
    const bool written = detail::writeAll(fd_, frame.data(), frame.size());
    if (frame.capacity() > kMaxKeptFrameBytes) {
        std::vector<std::uint8_t>().swap(frame);
    }
    if (!written) {
        return DocStatus::IoError;
    }

    has_last_seq_ = true;
    last_seq_ = seq;

    bool drain = false;
    if (provenance_on_) {
        if (ringPush(type, seq, payload)) {
            const std::uint64_t used = ring_head_.load(std::memory_order_relaxed) -
                                       ring_tail_.load(std::memory_order_acquire);
            drain = used > kProvenanceRingBytes / 2u;
        } else {
            // Trop grand, ou thread de fond en retard d'un tampon entier : l'ordre impose de vider d'abord.
            std::lock_guard<std::mutex> chainLock(chain_mutex_);
            ringDrainLocked();
            (void)chain_.advance(type, seq, payload.data(), payload.size());
        }
    }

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
        } else if (drain && !drain_requested_) {
            drain_requested_ = true;
            sync_cv_.notify_one();
        }
    }
    return DocStatus::Ok;
}

bool JournalWriter::ringPush(RecordType type, std::uint64_t seq, const std::vector<std::uint8_t>& payload) noexcept {
    if (payload.size() > kProvenanceRingBytes - kRingHeader) {
        return false;
    }
    const std::size_t need = (kRingHeader + payload.size() + 7u) & ~std::size_t{7};
    const std::uint64_t head = ring_head_.load(std::memory_order_relaxed);
    const std::uint64_t used = head - ring_tail_.load(std::memory_order_acquire);
    const auto pos = static_cast<std::size_t>(head % kProvenanceRingBytes);
    const std::size_t skip = kProvenanceRingBytes - pos < need ? kProvenanceRingBytes - pos : 0u;
    if (skip + need > kProvenanceRingBytes - used) {
        return false;
    }
    if (skip != 0) {
        ring_[pos] = 0;
    }
    std::uint8_t* dst = ring_.get() + (skip != 0 ? 0u : pos);
    dst[0] = static_cast<std::uint8_t>(type);
    detail::encodeU32Le(dst + 4, static_cast<std::uint32_t>(payload.size()));
    detail::encodeU64Le(dst + 8, seq);
    if (!payload.empty()) {
        std::memcpy(dst + kRingHeader, payload.data(), payload.size());
    }
    ring_head_.store(head + skip + need, std::memory_order_release);
    return true;
}

void JournalWriter::ringDrainLocked() {
    std::uint64_t tail = ring_tail_.load(std::memory_order_relaxed);
    while (tail != ring_head_.load(std::memory_order_acquire)) {
        const auto pos = static_cast<std::size_t>(tail % kProvenanceRingBytes);
        const std::uint8_t* src = ring_.get() + pos;
        if (src[0] == 0) {
            tail += kProvenanceRingBytes - pos;
        } else {
            const std::size_t size = detail::decodeU32Le(src + 4);
            (void)chain_.advance(static_cast<RecordType>(src[0]), detail::decodeU64Le(src + 8), src + kRingHeader, size);
            tail += (kRingHeader + size + 7u) & ~std::size_t{7};
        }
        ring_tail_.store(tail, std::memory_order_release);
    }
}

void JournalWriter::setProvenanceChain(const ProvenanceChain& chain) {
    std::lock_guard<std::mutex> lock(chain_mutex_);
    ringDrainLocked();
    if (!ring_) {
        ring_ = std::make_unique<std::uint8_t[]>(kProvenanceRingBytes);
    }
    chain_ = chain;
    provenance_on_ = true;
}

ProvenanceChain JournalWriter::provenanceChain() {
    std::lock_guard<std::mutex> lock(chain_mutex_);
    ringDrainLocked();
    return chain_;
}

DocStatus JournalWriter::computeFileSha256(Digest256& out, const std::function<void(const JournalRecord&)>& visitor) {
    const DocStatus synced = sync();
    if (synced != DocStatus::Ok) {
        return synced;
    }
    const JournalReadResult res = JournalReader::forEach(path_, visitor, &out);
    if (res.status != DocStatus::Ok) {
        return res.status;
    }
    return res.stopped_on_corruption ? DocStatus::Corrupted : DocStatus::Ok;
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

JournalReadResult JournalReader::forEach(
    const std::string& path, const std::function<void(const JournalRecord&)>& visitor, Digest256* prefix_sha256) {
    Sha256 hash;
    JournalRecord rec;   // charge utile réutilisée d'un enregistrement à l'autre
    JournalReadResult result = scanJournal(
        path,
        [&](JournalReadResult&, RecordType type, std::uint64_t seq, const std::uint8_t* payload, std::size_t size) {
            if (visitor) {
                rec.type = type;
                rec.seq = seq;
                rec.payload.assign(payload, payload + size);
                visitor(rec);
            }
        },
        prefix_sha256 != nullptr ? &hash : nullptr);
    if (prefix_sha256 != nullptr) {
        *prefix_sha256 = hash.finalize();
    }
    return result;
}

} // namespace esquisse
