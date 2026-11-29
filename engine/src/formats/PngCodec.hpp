#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include <zlib.h>

#include "formats/FormatTypes.hpp"

namespace esquisse::formats {

/// Écrivain PNG en flux ligne par ligne (8 bits, RGB ou RGBA non prémultiplié, filtre adaptatif).
class PngStreamWriter {
public:
    PngStreamWriter() = default;
    ~PngStreamWriter();

    PngStreamWriter(const PngStreamWriter&) = delete;
    PngStreamWriter& operator=(const PngStreamWriter&) = delete;

    /// Démarre l'écriture d'un PNG (en-tête + flux zlib).
    FormatStatus begin(int width, int height, ByteSink& sink, bool withAlpha = true);

    /// Écrit une ligne de pixels (width * (withAlpha ? 4 : 3) octets non prémultipliés).
    FormatStatus writeRow(const std::uint8_t* rowPixels);

    /// Finalise le flux zlib et écrit le bloc IEND.
    FormatStatus finish();

private:
    FormatStatus flushDeflate(int flushMode);
    bool writeChunk(const char type[4], const void* data, std::size_t size);

    ByteSink* sink_ = nullptr;
    int width_ = 0;
    int height_ = 0;
    int rowsWritten_ = 0;
    int bpp_ = 4;
    std::size_t rowBytes_ = 0;

    z_stream z_{};
    bool zInit_ = false;
    bool finished_ = false;
    bool failed_ = false;

    std::vector<std::uint8_t> prevRow_;
    std::vector<std::uint8_t> bestFilt_;
    std::vector<std::uint8_t> candFilt_;
    std::vector<std::uint8_t> zlibOut_;
};

/// Lecteur PNG en flux ligne par ligne (types 0, 2, 3, 4, 6 en 8 bits et 16 bits ramenés à 8).
/// L'entrelacement Adam7 est refusé avec FormatError::Unsupported.
class PngStreamReader {
public:
    PngStreamReader() = default;
    ~PngStreamReader();

    PngStreamReader(const PngStreamReader&) = delete;
    PngStreamReader& operator=(const PngStreamReader&) = delete;

    /// Lit la signature, IHDR, PLTE/tRNS éventuels et prépare la décompression.
    FormatStatus begin(SequentialSource& src);

    int width() const noexcept { return width_; }
    int height() const noexcept { return height_; }
    std::uint8_t colorType() const noexcept { return colorType_; }
    std::uint8_t bitDepth() const noexcept { return bitDepth_; }

    /// Décode la ligne suivante en RGBA8 non prémultiplié (width * 4 octets).
    FormatStatus readRow(std::uint8_t* outRgba8);

    /// Termine la vérification du flux (fin zlib + IEND).
    FormatStatus finish();

private:
    FormatStatus readChunkHeader(std::uint32_t& outLen, char outType[4]);
    FormatStatus readExactAndCrc(void* dst, std::size_t size, std::uint32_t& crc);
    FormatStatus skipAndVerifyChunk(std::uint32_t len, std::uint32_t initCrc);
    FormatStatus advanceToNextIdat();
    FormatStatus inflateExact(void* dst, std::size_t size);
    FormatStatus decodeRowToRgba8(std::uint8_t* outRgba8);

    SequentialSource* src_ = nullptr;
    int width_ = 0;
    int height_ = 0;
    int rowsRead_ = 0;
    std::uint8_t bitDepth_ = 0;
    std::uint8_t colorType_ = 0;
    std::uint8_t channels_ = 0;
    std::uint8_t filterBpp_ = 1;
    std::size_t rawRowBytes_ = 0;

    std::vector<std::uint8_t> palette_; // RGB triplets (3 * N)
    std::vector<std::uint8_t> trns_;    // Données tRNS brutes
    bool hasPlte_ = false;
    bool hasTrns_ = false;

    std::uint32_t idatRemaining_ = 0;
    std::uint32_t idatCrc_ = 0;
    bool reachedIend_ = false;
    bool zInit_ = false;
    bool zStreamEnd_ = false;
    z_stream z_{};

    std::vector<std::uint8_t> inBuf_;
    std::vector<std::uint8_t> rawRow_;
    std::vector<std::uint8_t> prevRawRow_;
};

/// Exporte un TileSource en PNG (RGBA8 non prémultiplié) en flux par rangée de tuiles.
FormatStatus exportPng(TileSource& src, ByteSink& sink, bool withAlpha = true);

/// Importe un PNG en flux vers un TileSink (RGBA8 prémultiplié).
FormatStatus importPng(SequentialSource& src, TileSink& sink, int& outWidth, int& outHeight);

} // namespace esquisse::formats
