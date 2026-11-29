#include "formats/ZipCodec.hpp"

#include <algorithm>
#include <array>
#include <cstring>

#include "doc/crc32.hpp"

namespace esquisse::formats {
namespace {

constexpr std::uint32_t kMaxZip32Size = 0xFFFFFFFFu;
constexpr std::size_t kZipChunkBytes = 32u * 1024u;
constexpr std::uint16_t kZipMethodStore = 0;
constexpr std::uint16_t kZipMethodDeflate = 8;
constexpr std::uint16_t kZipFlagDataDescriptor = 0x0008u;
constexpr std::uint16_t kZipFlagUtf8 = 0x0800u;

void writeLe16(std::uint8_t* p, std::uint16_t v) noexcept {
    p[0] = static_cast<std::uint8_t>(v & 0xFFu);
    p[1] = static_cast<std::uint8_t>((v >> 8) & 0xFFu);
}

void writeLe32(std::uint8_t* p, std::uint32_t v) noexcept {
    p[0] = static_cast<std::uint8_t>(v & 0xFFu);
    p[1] = static_cast<std::uint8_t>((v >> 8) & 0xFFu);
    p[2] = static_cast<std::uint8_t>((v >> 16) & 0xFFu);
    p[3] = static_cast<std::uint8_t>((v >> 24) & 0xFFu);
}

std::uint16_t readLe16(const std::uint8_t* p) noexcept {
    return static_cast<std::uint16_t>(p[0] | (static_cast<std::uint16_t>(p[1]) << 8));
}

std::uint32_t readLe32(const std::uint8_t* p) noexcept {
    return static_cast<std::uint32_t>(p[0]) |
           (static_cast<std::uint32_t>(p[1]) << 8) |
           (static_cast<std::uint32_t>(p[2]) << 16) |
           (static_cast<std::uint32_t>(p[3]) << 24);
}

} // namespace

// --- ZipWriter ----------------------------------------------------------------------------------

ZipWriter::~ZipWriter() {
    if (zInit_) {
        deflateEnd(&z_);
        zInit_ = false;
    }
}

bool ZipWriter::writeRaw(const void* data, std::size_t size) {
    if (failed_ || !sink_) {
        return false;
    }
    if (bytesWritten_ + size > kMaxZip32Size) {
        failed_ = true;
        return false;
    }
    if (!sink_->write(data, size)) {
        failed_ = true;
        return false;
    }
    bytesWritten_ += size;
    return true;
}

FormatStatus ZipWriter::begin(ByteSink& sink) {
    if (zInit_) {
        deflateEnd(&z_);
        zInit_ = false;
    }
    sink_ = &sink;
    bytesWritten_ = 0;
    started_ = true;
    finished_ = false;
    failed_ = false;
    inEntry_ = false;
    records_.clear();
    zlibOut_.resize(kZipChunkBytes);
    return FormatStatus::success();
}

FormatStatus ZipWriter::writeEntry(std::string_view name, const void* data, std::size_t size, bool compress) {
    if (!started_ || finished_ || failed_ || inEntry_) {
        return FormatStatus::fail(FormatError::InvalidArgument, "État écrivain ZIP invalide");
    }
    if (name.empty() || name.size() > 65535u || records_.size() >= 65535u) {
        return FormatStatus::fail(FormatError::InvalidArgument, "Nom ou nombre d'entrées ZIP invalide");
    }
    if (size > kMaxZip32Size) {
        return FormatStatus::fail(FormatError::LimitExceeded, "Entrée ZIP supérieure à 4 Gio");
    }

    const std::uint32_t crc = crc32(data, size);
    std::vector<std::uint8_t> compressed;
    const void* payload = data;
    std::size_t payloadSize = size;
    std::uint16_t method = kZipMethodStore;

    if (compress && size > 0) {
        z_stream zs{};
        if (deflateInit2(&zs, Z_DEFAULT_COMPRESSION, Z_DEFLATED, -MAX_WBITS, 8, Z_DEFAULT_STRATEGY) != Z_OK) {
            return FormatStatus::fail(FormatError::MemoryLimit, "Échec d'initialisation zlib ZIP");
        }
        compressed.resize(deflateBound(&zs, static_cast<uLong>(size)));
        zs.next_in = const_cast<Bytef*>(static_cast<const Bytef*>(data));
        zs.avail_in = static_cast<uInt>(size);
        zs.next_out = compressed.data();
        zs.avail_out = static_cast<uInt>(compressed.size());
        const int rc = deflate(&zs, Z_FINISH);
        const std::size_t outLen = zs.total_out;
        deflateEnd(&zs);
        if (rc != Z_STREAM_END) {
            return FormatStatus::fail(FormatError::IoError, "Échec de compression deflate ZIP");
        }
        compressed.resize(outLen);
        payload = compressed.data();
        payloadSize = outLen;
        method = kZipMethodDeflate;
    }

    if (bytesWritten_ > kMaxZip32Size) {
        return FormatStatus::fail(FormatError::LimitExceeded, "Archive ZIP supérieure à 4 Gio");
    }
    const std::uint32_t localOffset = static_cast<std::uint32_t>(bytesWritten_);
    const std::uint16_t flags = kZipFlagUtf8;

    std::uint8_t lfh[30]{};
    writeLe32(lfh + 0, 0x04034B50u);
    writeLe16(lfh + 4, 20);
    writeLe16(lfh + 6, flags);
    writeLe16(lfh + 8, method);
    writeLe16(lfh + 10, 0);
    writeLe16(lfh + 12, 0);
    writeLe32(lfh + 14, crc);
    writeLe32(lfh + 18, static_cast<std::uint32_t>(payloadSize));
    writeLe32(lfh + 22, static_cast<std::uint32_t>(size));
    writeLe16(lfh + 26, static_cast<std::uint16_t>(name.size()));
    writeLe16(lfh + 28, 0);

    if (!writeRaw(lfh, sizeof(lfh)) ||
        !writeRaw(name.data(), name.size()) ||
        (payloadSize > 0 && !writeRaw(payload, payloadSize))) {
        return FormatStatus::fail(FormatError::IoError, "Échec d'écriture de l'entrée ZIP");
    }

    CdRecord rec;
    rec.name.assign(name);
    rec.flags = flags;
    rec.method = method;
    rec.crc32 = crc;
    rec.compSize = static_cast<std::uint32_t>(payloadSize);
    rec.uncompSize = static_cast<std::uint32_t>(size);
    rec.localHeaderOffset = localOffset;
    records_.push_back(std::move(rec));

    return FormatStatus::success();
}

FormatStatus ZipWriter::beginEntry(std::string_view name, bool compress) {
    if (!started_ || finished_ || failed_ || inEntry_) {
        return FormatStatus::fail(FormatError::InvalidArgument, "État écrivain ZIP invalide");
    }
    if (name.empty() || name.size() > 65535u || records_.size() >= 65535u) {
        return FormatStatus::fail(FormatError::InvalidArgument, "Nom ou nombre d'entrées ZIP invalide");
    }
    if (bytesWritten_ > kMaxZip32Size) {
        return FormatStatus::fail(FormatError::LimitExceeded, "Archive ZIP supérieure à 4 Gio");
    }

    current_ = CdRecord{};
    current_.name.assign(name);
    current_.flags = static_cast<std::uint16_t>(kZipFlagUtf8 | kZipFlagDataDescriptor);
    current_.method = compress ? kZipMethodDeflate : kZipMethodStore;
    current_.localHeaderOffset = static_cast<std::uint32_t>(bytesWritten_);

    entryCompressed_ = compress;
    entryCompSize_ = 0;
    entryUncompSize_ = 0;

    if (compress) {
        std::memset(&z_, 0, sizeof(z_));
        if (deflateInit2(&z_, Z_DEFAULT_COMPRESSION, Z_DEFLATED, -MAX_WBITS, 8, Z_DEFAULT_STRATEGY) != Z_OK) {
            return FormatStatus::fail(FormatError::MemoryLimit, "Échec d'initialisation deflate ZIP");
        }
        zInit_ = true;
    }

    std::uint8_t lfh[30]{};
    writeLe32(lfh + 0, 0x04034B50u);
    writeLe16(lfh + 4, 20);
    writeLe16(lfh + 6, current_.flags);
    writeLe16(lfh + 8, current_.method);
    writeLe16(lfh + 10, 0);
    writeLe16(lfh + 12, 0);
    writeLe32(lfh + 14, 0);
    writeLe32(lfh + 18, 0);
    writeLe32(lfh + 22, 0);
    writeLe16(lfh + 26, static_cast<std::uint16_t>(name.size()));
    writeLe16(lfh + 28, 0);

    if (!writeRaw(lfh, sizeof(lfh)) || !writeRaw(name.data(), name.size())) {
        if (zInit_) {
            deflateEnd(&z_);
            zInit_ = false;
        }
        return FormatStatus::fail(FormatError::IoError, "Échec d'écriture de l'en-tête local ZIP");
    }

    inEntry_ = true;
    return FormatStatus::success();
}

FormatStatus ZipWriter::flushDeflate(int flushMode) {
    while (true) {
        z_.next_out = zlibOut_.data();
        z_.avail_out = static_cast<uInt>(zlibOut_.size());
        const int rc = deflate(&z_, flushMode);
        if (rc == Z_STREAM_ERROR || (rc == Z_BUF_ERROR && flushMode != Z_NO_FLUSH)) {
            failed_ = true;
            return FormatStatus::fail(FormatError::IoError, "Erreur interne deflate ZIP");
        }
        const std::size_t produced = zlibOut_.size() - z_.avail_out;
        if (produced > 0) {
            if (entryCompSize_ + produced > kMaxZip32Size || !writeRaw(zlibOut_.data(), produced)) {
                return FormatStatus::fail(FormatError::IoError, "Échec d'écriture compressée ZIP");
            }
            entryCompSize_ += produced;
        }
        if (flushMode == Z_FINISH) {
            if (rc == Z_STREAM_END) {
                break;
            }
        } else {
            if (z_.avail_in == 0 && z_.avail_out > 0) {
                break;
            }
            if (rc == Z_BUF_ERROR) {
                break;
            }
        }
    }
    return FormatStatus::success();
}

FormatStatus ZipWriter::writeData(const void* data, std::size_t size) {
    if (!inEntry_ || failed_) {
        return FormatStatus::fail(FormatError::InvalidArgument, "Aucune entrée ZIP ouverte");
    }
    if (size == 0) {
        return FormatStatus::success();
    }
    if (!data) {
        return FormatStatus::fail(FormatError::InvalidArgument, "Pointeur nul dans ZipWriter::writeData");
    }
    if (entryUncompSize_ + size > kMaxZip32Size) {
        return FormatStatus::fail(FormatError::LimitExceeded, "Entrée ZIP supérieure à 4 Gio");
    }

    current_.crc32 = crc32Update(current_.crc32, data, size);
    entryUncompSize_ += size;

    if (!entryCompressed_) {
        if (!writeRaw(data, size)) {
            return FormatStatus::fail(FormatError::IoError, "Échec d'écriture brute ZIP");
        }
        entryCompSize_ += size;
        return FormatStatus::success();
    }

    const auto* ptr = static_cast<const std::uint8_t*>(data);
    std::size_t rem = size;
    while (rem > 0) {
        const std::size_t chunk = std::min<std::size_t>(rem, 1024u * 1024u);
        z_.next_in = const_cast<Bytef*>(ptr);
        z_.avail_in = static_cast<uInt>(chunk);
        FormatStatus st = flushDeflate(Z_NO_FLUSH);
        if (!st.ok) return st;
        ptr += chunk;
        rem -= chunk;
    }
    return FormatStatus::success();
}

FormatStatus ZipWriter::endEntry() {
    if (!inEntry_ || failed_) {
        return FormatStatus::fail(FormatError::InvalidArgument, "Aucune entrée ZIP à fermer");
    }
    if (entryCompressed_) {
        z_.next_in = nullptr;
        z_.avail_in = 0;
        FormatStatus st = flushDeflate(Z_FINISH);
        deflateEnd(&z_);
        zInit_ = false;
        if (!st.ok) {
            inEntry_ = false;
            return st;
        }
    }

    current_.compSize = static_cast<std::uint32_t>(entryCompSize_);
    current_.uncompSize = static_cast<std::uint32_t>(entryUncompSize_);

    std::uint8_t dd[16]{};
    writeLe32(dd + 0, 0x08074B50u);
    writeLe32(dd + 4, current_.crc32);
    writeLe32(dd + 8, current_.compSize);
    writeLe32(dd + 12, current_.uncompSize);
    if (!writeRaw(dd, sizeof(dd))) {
        inEntry_ = false;
        return FormatStatus::fail(FormatError::IoError, "Échec d'écriture du descripteur ZIP");
    }

    records_.push_back(std::move(current_));
    inEntry_ = false;
    return FormatStatus::success();
}

FormatStatus ZipWriter::finish() {
    if (failed_) {
        return FormatStatus::fail(FormatError::IoError, "Écrivain ZIP en erreur");
    }
    if (finished_) {
        return FormatStatus::success();
    }
    if (!started_ || inEntry_) {
        return FormatStatus::fail(FormatError::InvalidArgument, "État final ZIP invalide");
    }

    if (bytesWritten_ > kMaxZip32Size) {
        return FormatStatus::fail(FormatError::LimitExceeded, "Décalage répertoire central ZIP hors limites");
    }
    const std::uint32_t cdOffset = static_cast<std::uint32_t>(bytesWritten_);

    for (const auto& r : records_) {
        std::uint8_t cd[46]{};
        writeLe32(cd + 0, 0x02014B50u);
        writeLe16(cd + 4, 20);
        writeLe16(cd + 6, 20);
        writeLe16(cd + 8, r.flags);
        writeLe16(cd + 10, r.method);
        writeLe16(cd + 12, 0);
        writeLe16(cd + 14, 0);
        writeLe32(cd + 16, r.crc32);
        writeLe32(cd + 20, r.compSize);
        writeLe32(cd + 24, r.uncompSize);
        writeLe16(cd + 28, static_cast<std::uint16_t>(r.name.size()));
        writeLe16(cd + 30, 0);
        writeLe16(cd + 32, 0);
        writeLe16(cd + 34, 0);
        writeLe16(cd + 36, 0);
        writeLe32(cd + 38, 0);
        writeLe32(cd + 42, r.localHeaderOffset);
        if (!writeRaw(cd, sizeof(cd)) || !writeRaw(r.name.data(), r.name.size())) {
            return FormatStatus::fail(FormatError::IoError, "Échec d'écriture du répertoire central ZIP");
        }
    }

    const std::uint64_t cdSize64 = bytesWritten_ - cdOffset;
    if (cdSize64 > kMaxZip32Size) {
        return FormatStatus::fail(FormatError::LimitExceeded, "Répertoire central ZIP trop grand");
    }

    std::uint8_t eocd[22]{};
    writeLe32(eocd + 0, 0x06054B50u);
    writeLe16(eocd + 4, 0);
    writeLe16(eocd + 6, 0);
    writeLe16(eocd + 8, static_cast<std::uint16_t>(records_.size()));
    writeLe16(eocd + 10, static_cast<std::uint16_t>(records_.size()));
    writeLe32(eocd + 12, static_cast<std::uint32_t>(cdSize64));
    writeLe32(eocd + 16, cdOffset);
    writeLe16(eocd + 20, 0);
    if (!writeRaw(eocd, sizeof(eocd))) {
        return FormatStatus::fail(FormatError::IoError, "Échec d'écriture EOCD ZIP");
    }

    finished_ = true;
    return FormatStatus::success();
}

// --- ZipEntryStream -----------------------------------------------------------------------------

ZipEntryStream::~ZipEntryStream() {
    if (zInit_) {
        inflateEnd(&z_);
        zInit_ = false;
    }
}

void ZipEntryStream::failStream(FormatError err, std::string msg) {
    error_ = true;
    status_ = FormatStatus::fail(err, std::move(msg));
}

FormatStatus ZipEntryStream::init(ByteSource& source, const ZipEntryInfo& info,
                                  std::uint64_t payloadOffset, std::uint64_t maxUncompressedBytes) {
    if (zInit_) {
        inflateEnd(&z_);
        zInit_ = false;
    }

    source_ = &source;
    info_ = info;
    payloadOffset_ = payloadOffset;
    compRead_ = 0;
    uncompRead_ = 0;
    maxAllowed_ = maxUncompressedBytes;
    crc_ = 0;
    initialized_ = false;
    eof_ = false;
    error_ = false;
    status_ = FormatStatus::success();

    if (info.uncompressedSize > maxAllowed_) {
        failStream(FormatError::LimitExceeded, "Entrée ZIP dépasse le plafond de décompression");
        return status_;
    }
    if (info.method == kZipMethodStore && info.compressedSize != info.uncompressedSize) {
        failStream(FormatError::Corrupted, "Entrée ZIP store incohérente");
        return status_;
    }
    if (info.method != kZipMethodStore && info.method != kZipMethodDeflate) {
        failStream(FormatError::Unsupported, "Méthode de compression ZIP non prise en charge");
        return status_;
    }
    if (payloadOffset_ + info.compressedSize > source_->size()) {
        failStream(FormatError::Corrupted, "Données d'entrée ZIP hors limites du fichier");
        return status_;
    }

    if (info.method == kZipMethodDeflate) {
        std::memset(&z_, 0, sizeof(z_));
        if (inflateInit2(&z_, -MAX_WBITS) != Z_OK) {
            failStream(FormatError::MemoryLimit, "Échec d'initialisation inflate ZIP");
            return status_;
        }
        zInit_ = true;
        inBuf_.resize(kZipChunkBytes);
    }

    initialized_ = true;
    return FormatStatus::success();
}

std::size_t ZipEntryStream::read(void* dst, std::size_t size) {
    if (!initialized_ || error_ || eof_ || size == 0 || !dst) {
        return 0;
    }

    if (info_.method == kZipMethodStore) {
        const std::uint64_t rem = info_.compressedSize - compRead_;
        if (rem == 0) {
            if (crc_ != info_.crc32) {
                failStream(FormatError::Corrupted, "CRC32 invalide sur entrée ZIP store");
                return 0;
            }
            eof_ = true;
            return 0;
        }
        if (!source_->seek(payloadOffset_ + compRead_)) {
            failStream(FormatError::IoError, "Échec de positionnement ZIP");
            return 0;
        }
        const std::size_t toRead = static_cast<std::size_t>(std::min<std::uint64_t>(rem, size));
        if (!source_->readExact(dst, toRead)) {
            failStream(FormatError::Corrupted, "Lecture ZIP store tronquée");
            return 0;
        }
        compRead_ += toRead;
        uncompRead_ += toRead;
        crc_ = crc32Update(crc_, dst, toRead);
        if (compRead_ == info_.compressedSize) {
            if (crc_ != info_.crc32) {
                failStream(FormatError::Corrupted, "CRC32 invalide sur entrée ZIP store");
                return 0;
            }
            eof_ = true;
        }
        return toRead;
    }

    // Méthode DEFLATE
    if (uncompRead_ >= maxAllowed_) {
        failStream(FormatError::LimitExceeded, "Plafond de décompression ZIP atteint");
        return 0;
    }
    const std::size_t reqSize = std::min<std::size_t>(size, 1024u * 1024u);
    z_.next_out = static_cast<Bytef*>(dst);
    z_.avail_out = static_cast<uInt>(reqSize);

    while (z_.avail_out > 0) {
        if (z_.avail_in == 0) {
            const std::uint64_t remComp = info_.compressedSize - compRead_;
            if (remComp > 0) {
                if (!source_->seek(payloadOffset_ + compRead_)) {
                    failStream(FormatError::IoError, "Échec de positionnement ZIP");
                    return 0;
                }
                const std::size_t toRead = static_cast<std::size_t>(
                    std::min<std::uint64_t>(remComp, inBuf_.size()));
                if (!source_->readExact(inBuf_.data(), toRead)) {
                    failStream(FormatError::Corrupted, "Lecture ZIP deflate tronquée");
                    return 0;
                }
                compRead_ += toRead;
                z_.next_in = inBuf_.data();
                z_.avail_in = static_cast<uInt>(toRead);
            }
        }

        const uInt beforeOut = z_.avail_out;
        const int rc = inflate(&z_, Z_NO_FLUSH);
        const std::size_t produced = beforeOut - z_.avail_out;

        if (produced > 0) {
            const std::uint64_t newTotal = uncompRead_ + produced;
            if (newTotal > info_.uncompressedSize || newTotal > maxAllowed_) {
                failStream(FormatError::LimitExceeded, "Bombe de décompression ZIP détectée");
                return 0;
            }
            const auto* outPtr = static_cast<const std::uint8_t*>(dst) +
                                 (reqSize - z_.avail_out - produced);
            crc_ = crc32Update(crc_, outPtr, produced);
            uncompRead_ = newTotal;
        }

        if (rc == Z_STREAM_END) {
            if (uncompRead_ != info_.uncompressedSize) {
                failStream(FormatError::Corrupted, "Taille décompressée ZIP incohérente");
                return 0;
            }
            if (crc_ != info_.crc32) {
                failStream(FormatError::Corrupted, "CRC32 invalide sur entrée ZIP deflate");
                return 0;
            }
            eof_ = true;
            break;
        }
        if (rc != Z_OK) {
            failStream(FormatError::Corrupted, "Flux deflate ZIP corrompu");
            return 0;
        }
        if (z_.avail_in == 0 && compRead_ == info_.compressedSize && produced == 0) {
            failStream(FormatError::Corrupted, "Flux deflate ZIP incomplet");
            return 0;
        }
    }

    return reqSize - z_.avail_out;
}

// --- ZipReader ----------------------------------------------------------------------------------

FormatStatus ZipReader::open(ByteSource& source) {
    entries_.clear();
    source_ = &source;
    const std::uint64_t totalSize = source.size();
    if (totalSize < 22u) {
        return FormatStatus::fail(FormatError::Corrupted, "Archive ZIP trop petite");
    }

    const std::uint64_t searchLen = std::min<std::uint64_t>(totalSize, 65535u + 22u);
    const std::uint64_t searchStart = totalSize - searchLen;
    if (!source.seek(searchStart)) {
        return FormatStatus::fail(FormatError::IoError, "Échec de lecture EOCD ZIP");
    }
    std::vector<std::uint8_t> tail(static_cast<std::size_t>(searchLen));
    if (!source.readExact(tail.data(), tail.size())) {
        return FormatStatus::fail(FormatError::IoError, "Lecture de fin ZIP impossible");
    }

    std::int64_t eocdRel = -1;
    for (std::int64_t i = static_cast<std::int64_t>(tail.size()) - 22; i >= 0; --i) {
        if (tail[static_cast<std::size_t>(i) + 0] == 0x50 &&
            tail[static_cast<std::size_t>(i) + 1] == 0x4B &&
            tail[static_cast<std::size_t>(i) + 2] == 0x05 &&
            tail[static_cast<std::size_t>(i) + 3] == 0x06) {
            const std::uint16_t commentLen = readLe16(tail.data() + i + 20);
            if (static_cast<std::size_t>(i) + 22u + commentLen == tail.size()) {
                eocdRel = i;
                break;
            }
        }
    }

    if (eocdRel < 0) {
        return FormatStatus::fail(FormatError::Corrupted, "Signature EOCD ZIP introuvable");
    }

    const std::uint8_t* eocd = tail.data() + eocdRel;
    const std::uint64_t eocdPos = searchStart + static_cast<std::uint64_t>(eocdRel);
    const std::uint16_t diskNum = readLe16(eocd + 4);
    const std::uint16_t cdDisk = readLe16(eocd + 6);
    const std::uint16_t diskEntries = readLe16(eocd + 8);
    const std::uint16_t totalEntries = readLe16(eocd + 10);
    const std::uint32_t cdSize = readLe32(eocd + 12);
    const std::uint32_t cdOffset = readLe32(eocd + 16);

    if (diskNum != 0 || cdDisk != 0 || diskEntries != totalEntries) {
        return FormatStatus::fail(FormatError::Unsupported, "Archives ZIP multi-disques non prises en charge");
    }
    if (cdOffset == 0xFFFFFFFFu || cdSize == 0xFFFFFFFFu || totalEntries == 0xFFFFu) {
        return FormatStatus::fail(FormatError::Unsupported, "ZIP64 non pris en charge");
    }
    if (static_cast<std::uint64_t>(cdOffset) + static_cast<std::uint64_t>(cdSize) > eocdPos) {
        return FormatStatus::fail(FormatError::Corrupted, "Répertoire central ZIP hors limites");
    }

    if (!source.seek(cdOffset)) {
        return FormatStatus::fail(FormatError::IoError, "Positionnement sur répertoire central impossible");
    }

    entries_.reserve(totalEntries);
    std::uint64_t consumed = 0;
    for (std::uint16_t idx = 0; idx < totalEntries; ++idx) {
        if (consumed + 46u > cdSize) {
            return FormatStatus::fail(FormatError::Corrupted, "Entrée de répertoire central tronquée");
        }
        std::uint8_t cd[46]{};
        if (!source.readExact(cd, sizeof(cd))) {
            return FormatStatus::fail(FormatError::Corrupted, "Lecture répertoire central impossible");
        }
        consumed += 46u;
        if (readLe32(cd + 0) != 0x02014B50u) {
            return FormatStatus::fail(FormatError::Corrupted, "Signature d'entrée centrale ZIP invalide");
        }

        const std::uint16_t flags = readLe16(cd + 8);
        const std::uint16_t method = readLe16(cd + 10);
        const std::uint32_t crc = readLe32(cd + 16);
        const std::uint32_t compSize = readLe32(cd + 20);
        const std::uint32_t uncompSize = readLe32(cd + 24);
        const std::uint16_t nameLen = readLe16(cd + 28);
        const std::uint16_t extraLen = readLe16(cd + 30);
        const std::uint16_t commentLen = readLe16(cd + 32);
        const std::uint32_t localOffset = readLe32(cd + 42);

        if ((flags & 0x0001u) != 0u) {
            return FormatStatus::fail(FormatError::Unsupported, "Archives ZIP chiffrées non prises en charge");
        }
        const std::uint64_t varLen = static_cast<std::uint64_t>(nameLen) + extraLen + commentLen;
        if (consumed + varLen > cdSize) {
            return FormatStatus::fail(FormatError::Corrupted, "Métadonnées d'entrée ZIP hors limites");
        }
        if (localOffset >= cdOffset) {
            return FormatStatus::fail(FormatError::Corrupted, "Décalage d'en-tête local ZIP invalide");
        }

        std::string name(nameLen, '\0');
        if (nameLen > 0 && !source.readExact(&name[0], nameLen)) {
            return FormatStatus::fail(FormatError::Corrupted, "Nom d'entrée ZIP tronqué");
        }
        if (extraLen + commentLen > 0) {
            if (!source.seek(source.tell() + extraLen + commentLen)) {
                return FormatStatus::fail(FormatError::Corrupted, "Extension d'entrée ZIP tronquée");
            }
        }
        consumed += varLen;

        ZipEntryInfo info;
        info.name = std::move(name);
        info.method = method;
        info.crc32 = crc;
        info.compressedSize = compSize;
        info.uncompressedSize = uncompSize;
        info.localHeaderOffset = localOffset;
        entries_.push_back(std::move(info));
    }

    return FormatStatus::success();
}

int ZipReader::findEntry(std::string_view name) const noexcept {
    for (std::size_t i = 0; i < entries_.size(); ++i) {
        if (entries_[i].name == name) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

FormatStatus ZipReader::openEntry(std::size_t index, ZipEntryStream& outStream,
                                  std::uint64_t maxUncompressedBytes) const {
    if (!source_ || index >= entries_.size()) {
        return FormatStatus::fail(FormatError::InvalidArgument, "Indice d'entrée ZIP invalide");
    }
    const ZipEntryInfo& info = entries_[index];
    if (static_cast<std::uint64_t>(info.localHeaderOffset) + 30u > source_->size()) {
        return FormatStatus::fail(FormatError::Corrupted, "En-tête local ZIP hors fichier");
    }
    if (!source_->seek(info.localHeaderOffset)) {
        return FormatStatus::fail(FormatError::IoError, "Positionnement sur en-tête local ZIP impossible");
    }
    std::uint8_t lfh[30]{};
    if (!source_->readExact(lfh, sizeof(lfh)) || readLe32(lfh + 0) != 0x04034B50u) {
        return FormatStatus::fail(FormatError::Corrupted, "En-tête local ZIP invalide");
    }
    const std::uint16_t nameLen = readLe16(lfh + 26);
    const std::uint16_t extraLen = readLe16(lfh + 28);
    const std::uint64_t payloadOffset =
        static_cast<std::uint64_t>(info.localHeaderOffset) + 30u + nameLen + extraLen;

    return outStream.init(*source_, info, payloadOffset, maxUncompressedBytes);
}

FormatStatus ZipReader::readEntryToMemory(std::size_t index, std::vector<std::uint8_t>& out,
                                            std::uint64_t maxBytes) const {
    out.clear();
    if (index >= entries_.size()) {
        return FormatStatus::fail(FormatError::InvalidArgument, "Indice d'entrée ZIP invalide");
    }
    const std::uint64_t limit = std::min<std::uint64_t>(maxBytes, entries_[index].uncompressedSize);
    if (entries_[index].uncompressedSize > maxBytes) {
        return FormatStatus::fail(FormatError::LimitExceeded, "Entrée ZIP trop volumineuse");
    }

    ZipEntryStream stream;
    FormatStatus st = openEntry(index, stream, maxBytes);
    if (!st.ok) return st;

    out.resize(static_cast<std::size_t>(limit));
    std::size_t total = 0;
    std::array<std::uint8_t, 8192> chunk{};
    while (!stream.isEof()) {
        const std::size_t n = stream.read(chunk.data(), chunk.size());
        if (stream.hasError()) {
            out.clear();
            return stream.status();
        }
        if (n == 0) {
            break;
        }
        if (total + n > out.size()) {
            out.clear();
            return FormatStatus::fail(FormatError::LimitExceeded, "Dépassement mémoire lors de la lecture ZIP");
        }
        std::memcpy(out.data() + total, chunk.data(), n);
        total += n;
    }
    if (stream.hasError()) {
        out.clear();
        return stream.status();
    }
    out.resize(total);
    return FormatStatus::success();
}

} // namespace esquisse::formats
