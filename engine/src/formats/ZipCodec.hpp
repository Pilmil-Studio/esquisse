#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include <zlib.h>

#include "formats/FormatTypes.hpp"

namespace esquisse::formats {

/// Plafond par défaut contre les bombes de décompression ZIP (512 Mio par entrée).
inline constexpr std::uint64_t kDefaultMaxZipEntryBytes = 512ull * 1024ull * 1024ull;

/// Écrivain ZIP en flux (méthodes store et deflate).
/// Supporte l'écriture directe (sans descripteur, requis pour `mimetype` OpenRaster)
/// et l'écriture en flux avec descripteur de données (PK\x07\x08).
class ZipWriter {
public:
    ZipWriter() = default;
    ~ZipWriter();

    ZipWriter(const ZipWriter&) = delete;
    ZipWriter& operator=(const ZipWriter&) = delete;

    FormatStatus begin(ByteSink& sink);

    /// Écrit une entrée complète dont la taille est connue d'avance (sans descripteur).
    FormatStatus writeEntry(std::string_view name, const void* data, std::size_t size, bool compress);

    /// Démarre une entrée en flux (utilise un descripteur de données en fin d'entrée).
    FormatStatus beginEntry(std::string_view name, bool compress);

    /// Écrit des données brutes dans l'entrée ouverte par beginEntry().
    FormatStatus writeData(const void* data, std::size_t size);

    /// Termine l'entrée courante (flush zlib + descripteur de données).
    FormatStatus endEntry();

    /// Puits adaptateur pour connecter directement un écrivain en flux (ex. PngStreamWriter).
    ByteSink& entrySink() { return entrySinkAdapter_; }

    /// Écrit le répertoire central et le bloc de fin EOCD.
    FormatStatus finish();

private:
    class EntrySinkAdapter final : public ByteSink {
    public:
        explicit EntrySinkAdapter(ZipWriter& parent) : parent_(parent) {}
        bool write(const void* data, std::size_t size) override {
            lastStatus_ = parent_.writeData(data, size);
            return lastStatus_.ok;
        }
        const FormatStatus& lastStatus() const { return lastStatus_; }

    private:
        ZipWriter& parent_;
        FormatStatus lastStatus_;
    };

    struct CdRecord {
        std::string name;
        std::uint16_t flags = 0;
        std::uint16_t method = 0;
        std::uint32_t crc32 = 0;
        std::uint32_t compSize = 0;
        std::uint32_t uncompSize = 0;
        std::uint32_t localHeaderOffset = 0;
    };

    bool writeRaw(const void* data, std::size_t size);
    FormatStatus flushDeflate(int flushMode);

    ByteSink* sink_ = nullptr;
    std::uint64_t bytesWritten_ = 0;
    bool started_ = false;
    bool finished_ = false;
    bool failed_ = false;

    bool inEntry_ = false;
    bool entryCompressed_ = false;
    CdRecord current_{};
    std::uint64_t entryCompSize_ = 0;
    std::uint64_t entryUncompSize_ = 0;
    z_stream z_{};
    bool zInit_ = false;
    std::vector<std::uint8_t> zlibOut_;

    std::vector<CdRecord> records_;
    EntrySinkAdapter entrySinkAdapter_{*this};
};

/// Métadonnées d'une entrée lue depuis le répertoire central ZIP.
struct ZipEntryInfo {
    std::string name;
    std::uint16_t method = 0;
    std::uint32_t crc32 = 0;
    std::uint32_t compressedSize = 0;
    std::uint32_t uncompressedSize = 0;
    std::uint32_t localHeaderOffset = 0;
};

/// Lecteur séquentiel en flux d'une entrée ZIP (store ou deflate), avec vérification CRC32
/// et plafond anti-bombe de décompression.
class ZipEntryStream final : public SequentialSource {
public:
    ZipEntryStream() = default;
    ~ZipEntryStream() override;

    ZipEntryStream(const ZipEntryStream&) = delete;
    ZipEntryStream& operator=(const ZipEntryStream&) = delete;

    std::size_t read(void* dst, std::size_t size) override;
    bool hasError() const override { return error_; }
    const FormatStatus& status() const { return status_; }
    bool isEof() const { return eof_; }

private:
    friend class ZipReader;

    FormatStatus init(ByteSource& source, const ZipEntryInfo& info,
                      std::uint64_t payloadOffset, std::uint64_t maxUncompressedBytes);
    void failStream(FormatError err, std::string msg);

    ByteSource* source_ = nullptr;
    ZipEntryInfo info_{};
    std::uint64_t payloadOffset_ = 0;
    std::uint64_t compRead_ = 0;
    std::uint64_t uncompRead_ = 0;
    std::uint64_t maxAllowed_ = 0;
    std::uint32_t crc_ = 0;

    bool initialized_ = false;
    bool eof_ = false;
    bool error_ = false;
    bool zInit_ = false;
    z_stream z_{};
    std::vector<std::uint8_t> inBuf_;
    FormatStatus status_;
};

/// Lecteur ZIP basé sur le répertoire central (store et deflate, entrées non fiables).
class ZipReader {
public:
    ZipReader() = default;

    FormatStatus open(ByteSource& source);

    const std::vector<ZipEntryInfo>& entries() const noexcept { return entries_; }
    int findEntry(std::string_view name) const noexcept;

    /// Ouvre une entrée en flux (store ou deflate).
    FormatStatus openEntry(std::size_t index, ZipEntryStream& outStream,
                           std::uint64_t maxUncompressedBytes = kDefaultMaxZipEntryBytes) const;

    /// Lit intégralement une entrée bornée en mémoire (ex. mimetype, stack.xml).
    FormatStatus readEntryToMemory(std::size_t index, std::vector<std::uint8_t>& out,
                                   std::uint64_t maxBytes) const;

private:
    ByteSource* source_ = nullptr;
    std::vector<ZipEntryInfo> entries_;
};

} // namespace esquisse::formats
