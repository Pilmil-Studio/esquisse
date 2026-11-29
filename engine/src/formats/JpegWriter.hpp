#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "formats/FormatTypes.hpp"

namespace esquisse::formats {

/// Écrivain JPEG baseline (4:2:0, tables standard annexe K) en flux par bandes de 16 lignes.
class JpegStreamWriter {
public:
    struct HuffCode {
        std::uint16_t code = 0;
        std::uint8_t len = 0;
    };

    JpegStreamWriter() = default;
    ~JpegStreamWriter() = default;

    JpegStreamWriter(const JpegStreamWriter&) = delete;
    JpegStreamWriter& operator=(const JpegStreamWriter&) = delete;

    /// Démarre l'écriture d'un JPEG baseline (qualité 1..100).
    FormatStatus begin(int width, int height, ByteSink& sink, int quality = 90);

    /// Ajoute une ligne RGB8 (width * 3 octets) dans la bande courante de 16 lignes.
    FormatStatus writeRowRgb(const std::uint8_t* rowRgb);

    /// Ajoute une ligne RGBA8 prémultipliée aplatie sur `bgRgb` (0xRRGGBB).
    FormatStatus writeRowPremulRgba(const std::uint8_t* rowPremulRgba,
                                    std::uint32_t bgRgb = kDefaultPaperRgb);

    /// Vide la dernière bande (avec recopie du bord si hauteur non multiple de 16) et écrit EOI.
    FormatStatus finish();

private:

    void writeMarkers();
    void encodeStrip(int validRows);
    void encodeBlock(const float block[64], const int quant[64],
                     const std::array<HuffCode, 12>& dcTable,
                     const std::array<HuffCode, 256>& acTable,
                     int& prevDc);
    void putBits(std::uint32_t bits, int count);
    void flushBitBufferByteAlign();
    void emitByte(std::uint8_t b);
    void emitRawByte(std::uint8_t b);
    void flushOutBuf();

    ByteSink* sink_ = nullptr;
    int width_ = 0;
    int height_ = 0;
    int paddedW_ = 0;
    int rowsWritten_ = 0;
    int stripRows_ = 0;
    bool started_ = false;
    bool finished_ = false;
    bool failed_ = false;

    int quantLum_[64]{};
    int quantChrom_[64]{};
    std::array<HuffCode, 12> dcLumHuff_{};
    std::array<HuffCode, 12> dcChromHuff_{};
    std::array<HuffCode, 256> acLumHuff_{};
    std::array<HuffCode, 256> acChromHuff_{};

    int prevDcY_ = 0;
    int prevDcCb_ = 0;
    int prevDcCr_ = 0;

    std::uint32_t bitBuf_ = 0;
    int bitCount_ = 0;

    // Bande de 16 lignes en Y, Cb, Cr (largeur paddedW_)
    std::vector<std::uint8_t> stripY_;
    std::vector<std::uint8_t> stripCb_;
    std::vector<std::uint8_t> stripCr_;
    std::vector<std::uint8_t> outBuf_;
};

/// Exporte un TileSource en JPEG baseline 4:2:0 en flux par bandes de 16 lignes.
/// L'alpha est aplati sur `bgRgb` (papier #F7F4EE par défaut).
FormatStatus exportJpeg(TileSource& src, ByteSink& sink, int quality = 90,
                        std::uint32_t bgRgb = kDefaultPaperRgb);

} // namespace esquisse::formats
