#include "formats/JpegWriter.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "formats/Premul.hpp"
#include "tiles/TileConstants.hpp"

namespace esquisse::formats {
namespace {

constexpr int kZigZag[64] = {
     0,  1,  8, 16,  9,  2,  3, 10,
    17, 24, 32, 25, 18, 11,  4,  5,
    12, 19, 26, 33, 40, 48, 41, 34,
    27, 20, 13,  6,  7, 14, 21, 28,
    35, 42, 49, 56, 57, 50, 43, 36,
    29, 22, 15, 23, 30, 37, 44, 51,
    58, 59, 52, 45, 38, 31, 39, 46,
    53, 60, 61, 54, 47, 55, 62, 63
};

// Tables de quantification standard ITU-T T.81 Annexe K (K.1 et K.2)
constexpr int kStdQuantLum[64] = {
    16, 11, 10, 16,  24,  40,  51,  61,
    12, 12, 14, 19,  26,  58,  60,  55,
    14, 13, 16, 24,  40,  57,  69,  56,
    14, 17, 22, 29,  51,  87,  80,  62,
    18, 22, 37, 56,  68, 109, 103,  77,
    24, 35, 55, 64,  81, 104, 113,  92,
    49, 64, 78, 87, 103, 121, 120, 101,
    72, 92, 95, 98, 112, 100, 103,  99
};

constexpr int kStdQuantChrom[64] = {
    17, 18, 24, 47, 99, 99, 99, 99,
    18, 21, 26, 66, 99, 99, 99, 99,
    24, 26, 56, 99, 99, 99, 99, 99,
    47, 66, 99, 99, 99, 99, 99, 99,
    99, 99, 99, 99, 99, 99, 99, 99,
    99, 99, 99, 99, 99, 99, 99, 99,
    99, 99, 99, 99, 99, 99, 99, 99,
    99, 99, 99, 99, 99, 99, 99, 99
};

// Tables de Huffman standard ITU-T T.81 Annexe K.3
constexpr std::uint8_t kDcLumBits[16] = {0, 1, 5, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0};
constexpr std::uint8_t kDcLumVals[12] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11};

constexpr std::uint8_t kDcChromBits[16] = {0, 3, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0};
constexpr std::uint8_t kDcChromVals[12] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11};

constexpr std::uint8_t kAcLumBits[16] = {0, 2, 1, 3, 3, 2, 4, 3, 5, 5, 4, 4, 0, 0, 1, 0x7d};
constexpr std::uint8_t kAcLumVals[162] = {
    0x01, 0x02, 0x03, 0x00, 0x04, 0x11, 0x05, 0x12,
    0x21, 0x31, 0x41, 0x06, 0x13, 0x51, 0x61, 0x07,
    0x22, 0x71, 0x14, 0x32, 0x81, 0x91, 0xa1, 0x08,
    0x23, 0x42, 0xb1, 0xc1, 0x15, 0x52, 0xd1, 0xf0,
    0x24, 0x33, 0x62, 0x72, 0x82, 0x09, 0x0a, 0x16,
    0x17, 0x18, 0x19, 0x1a, 0x25, 0x26, 0x27, 0x28,
    0x29, 0x2a, 0x34, 0x35, 0x36, 0x37, 0x38, 0x39,
    0x3a, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48, 0x49,
    0x4a, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59,
    0x5a, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69,
    0x6a, 0x73, 0x74, 0x75, 0x76, 0x77, 0x78, 0x79,
    0x7a, 0x83, 0x84, 0x85, 0x86, 0x87, 0x88, 0x89,
    0x8a, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97, 0x98,
    0x99, 0x9a, 0xa2, 0xa3, 0xa4, 0xa5, 0xa6, 0xa7,
    0xa8, 0xa9, 0xaa, 0xb2, 0xb3, 0xb4, 0xb5, 0xb6,
    0xb7, 0xb8, 0xb9, 0xba, 0xc2, 0xc3, 0xc4, 0xc5,
    0xc6, 0xc7, 0xc8, 0xc9, 0xca, 0xd2, 0xd3, 0xd4,
    0xd5, 0xd6, 0xd7, 0xd8, 0xd9, 0xda, 0xe1, 0xe2,
    0xe3, 0xe4, 0xe5, 0xe6, 0xe7, 0xe8, 0xe9, 0xea,
    0xf1, 0xf2, 0xf3, 0xf4, 0xf5, 0xf6, 0xf7, 0xf8,
    0xf9, 0xfa
};

constexpr std::uint8_t kAcChromBits[16] = {0, 2, 1, 2, 4, 4, 3, 4, 7, 5, 4, 4, 0, 1, 2, 0x77};
constexpr std::uint8_t kAcChromVals[162] = {
    0x00, 0x01, 0x02, 0x03, 0x11, 0x04, 0x05, 0x21,
    0x31, 0x06, 0x12, 0x41, 0x51, 0x07, 0x61, 0x71,
    0x13, 0x22, 0x32, 0x81, 0x08, 0x14, 0x42, 0x91,
    0xa1, 0xb1, 0xc1, 0x09, 0x23, 0x33, 0x52, 0xf0,
    0x15, 0x62, 0x72, 0xd1, 0x0a, 0x16, 0x24, 0x34,
    0xe1, 0x25, 0xf1, 0x17, 0x18, 0x19, 0x1a, 0x26,
    0x27, 0x28, 0x29, 0x2a, 0x35, 0x36, 0x37, 0x38,
    0x39, 0x3a, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48,
    0x49, 0x4a, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58,
    0x59, 0x5a, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68,
    0x69, 0x6a, 0x73, 0x74, 0x75, 0x76, 0x77, 0x78,
    0x79, 0x7a, 0x82, 0x83, 0x84, 0x85, 0x86, 0x87,
    0x88, 0x89, 0x8a, 0x92, 0x93, 0x94, 0x95, 0x96,
    0x97, 0x98, 0x99, 0x9a, 0xa2, 0xa3, 0xa4, 0xa5,
    0xa6, 0xa7, 0xa8, 0xa9, 0xaa, 0xb2, 0xb3, 0xb4,
    0xb5, 0xb6, 0xb7, 0xb8, 0xb9, 0xba, 0xc2, 0xc3,
    0xc4, 0xc5, 0xc6, 0xc7, 0xc8, 0xc9, 0xca, 0xd2,
    0xd3, 0xd4, 0xd5, 0xd6, 0xd7, 0xd8, 0xd9, 0xda,
    0xe2, 0xe3, 0xe4, 0xe5, 0xe6, 0xe7, 0xe8, 0xe9,
    0xea, 0xf2, 0xf3, 0xf4, 0xf5, 0xf6, 0xf7, 0xf8,
    0xf9, 0xfa
};

const std::array<std::array<float, 8>, 8>& dctCosTable() {
    static const auto tbl = [] {
        std::array<std::array<float, 8>, 8> t{};
        constexpr double kPi = 3.14159265358979323846;
        for (int x = 0; x < 8; ++x) {
            for (int u = 0; u < 8; ++u) {
                const double c = (u == 0) ? 0.3535533905932737622 : 0.5;
                t[x][u] = static_cast<float>(c * std::cos((2.0 * x + 1.0) * u * kPi / 16.0));
            }
        }
        return t;
    }();
    return tbl;
}

template <std::size_t N>
void buildHuffTable(const std::uint8_t bits[16], const std::uint8_t* vals,
                    std::size_t valCount, std::array<JpegStreamWriter::HuffCode, N>& out) {
    std::uint16_t code = 0;
    std::size_t idx = 0;
    for (int len = 1; len <= 16; ++len) {
        const int count = bits[len - 1];
        for (int k = 0; k < count && idx < valCount; ++k) {
            const std::uint8_t sym = vals[idx++];
            out[sym] = {code, static_cast<std::uint8_t>(len)};
            ++code;
        }
        code = static_cast<std::uint16_t>(code << 1);
    }
}

int bitSize(int v) noexcept {
    int a = v < 0 ? -v : v;
    int bits = 0;
    while (a > 0) {
        ++bits;
        a >>= 1;
    }
    return bits;
}

std::uint8_t clampU8(float v) noexcept {
    if (v <= 0.0f) return 0;
    if (v >= 255.0f) return 255;
    return static_cast<std::uint8_t>(v + 0.5f);
}

} // namespace

FormatStatus JpegStreamWriter::begin(int width, int height, ByteSink& sink, int quality) {
    if (width <= 0 || height <= 0 ||
        static_cast<std::uint32_t>(width) > kMaxImageDimension ||
        static_cast<std::uint32_t>(height) > kMaxImageDimension) {
        return FormatStatus::fail(FormatError::InvalidArgument, "Dimensions JPEG invalides");
    }

    sink_ = &sink;
    width_ = width;
    height_ = height;
    paddedW_ = ((width + 15) / 16) * 16;
    rowsWritten_ = 0;
    stripRows_ = 0;
    started_ = true;
    finished_ = false;
    failed_ = false;
    prevDcY_ = 0;
    prevDcCb_ = 0;
    prevDcCr_ = 0;
    bitBuf_ = 0;
    bitCount_ = 0;

    const int q = std::clamp(quality, 1, 100);
    const int scale = (q < 50) ? (5000 / q) : (200 - 2 * q);
    for (int i = 0; i < 64; ++i) {
        const int ql = (kStdQuantLum[i] * scale + 50) / 100;
        const int qc = (kStdQuantChrom[i] * scale + 50) / 100;
        quantLum_[i] = std::clamp(ql, 1, 255);
        quantChrom_[i] = std::clamp(qc, 1, 255);
    }

    buildHuffTable(kDcLumBits, kDcLumVals, sizeof(kDcLumVals), dcLumHuff_);
    buildHuffTable(kDcChromBits, kDcChromVals, sizeof(kDcChromVals), dcChromHuff_);
    buildHuffTable(kAcLumBits, kAcLumVals, sizeof(kAcLumVals), acLumHuff_);
    buildHuffTable(kAcChromBits, kAcChromVals, sizeof(kAcChromVals), acChromHuff_);

    stripY_.assign(static_cast<std::size_t>(paddedW_) * 16u, 0);
    stripCb_.assign(static_cast<std::size_t>(paddedW_) * 16u, 128);
    stripCr_.assign(static_cast<std::size_t>(paddedW_) * 16u, 128);
    outBuf_.reserve(8192);
    outBuf_.clear();

    writeMarkers();
    if (failed_) {
        return FormatStatus::fail(FormatError::IoError, "Échec d'écriture des en-têtes JPEG");
    }
    return FormatStatus::success();
}

void JpegStreamWriter::flushOutBuf() {
    if (failed_ || outBuf_.empty()) {
        return;
    }
    if (!sink_->write(outBuf_.data(), outBuf_.size())) {
        failed_ = true;
    }
    outBuf_.clear();
}

void JpegStreamWriter::emitRawByte(std::uint8_t b) {
    outBuf_.push_back(b);
    if (outBuf_.size() >= 8192u) {
        flushOutBuf();
    }
}

void JpegStreamWriter::emitByte(std::uint8_t b) {
    emitRawByte(b);
    if (b == 0xFFu) {
        emitRawByte(0x00u);
    }
}

void JpegStreamWriter::putBits(std::uint32_t bits, int count) {
    bitBuf_ = (bitBuf_ << count) | (bits & ((1u << count) - 1u));
    bitCount_ += count;
    while (bitCount_ >= 8) {
        bitCount_ -= 8;
        const auto byte = static_cast<std::uint8_t>((bitBuf_ >> bitCount_) & 0xFFu);
        emitByte(byte);
    }
}

void JpegStreamWriter::flushBitBufferByteAlign() {
    if (bitCount_ > 0) {
        const int pad = 8 - bitCount_;
        putBits((1u << pad) - 1u, pad);
    }
}

void JpegStreamWriter::writeMarkers() {
    auto putU16 = [this](std::uint16_t v) {
        emitRawByte(static_cast<std::uint8_t>((v >> 8) & 0xFFu));
        emitRawByte(static_cast<std::uint8_t>(v & 0xFFu));
    };

    // SOI
    emitRawByte(0xFF); emitRawByte(0xD8);

    // APP0 JFIF 1.01
    emitRawByte(0xFF); emitRawByte(0xE0);
    putU16(16);
    emitRawByte('J'); emitRawByte('F'); emitRawByte('I'); emitRawByte('F'); emitRawByte(0);
    emitRawByte(1); emitRawByte(1);
    emitRawByte(0);
    putU16(1); putU16(1);
    emitRawByte(0); emitRawByte(0);

    // DQT (0 = Lum, 1 = Chrom)
    auto writeDqt = [&](std::uint8_t id, const int q[64]) {
        emitRawByte(0xFF); emitRawByte(0xDB);
        putU16(67);
        emitRawByte(id);
        for (int i = 0; i < 64; ++i) {
            emitRawByte(static_cast<std::uint8_t>(q[kZigZag[i]]));
        }
    };
    writeDqt(0, quantLum_);
    writeDqt(1, quantChrom_);

    // SOF0 Baseline DCT
    emitRawByte(0xFF); emitRawByte(0xC0);
    putU16(17);
    emitRawByte(8);
    putU16(static_cast<std::uint16_t>(height_));
    putU16(static_cast<std::uint16_t>(width_));
    emitRawByte(3);
    emitRawByte(1); emitRawByte(0x22); emitRawByte(0); // Y : 2x2
    emitRawByte(2); emitRawByte(0x11); emitRawByte(1); // Cb : 1x1
    emitRawByte(3); emitRawByte(0x11); emitRawByte(1); // Cr : 1x1

    // DHT
    auto writeDht = [&](std::uint8_t tcTh, const std::uint8_t bits[16],
                        const std::uint8_t* vals, std::size_t valCount) {
        emitRawByte(0xFF); emitRawByte(0xC4);
        putU16(static_cast<std::uint16_t>(2 + 1 + 16 + valCount));
        emitRawByte(tcTh);
        for (int i = 0; i < 16; ++i) {
            emitRawByte(bits[i]);
        }
        for (std::size_t i = 0; i < valCount; ++i) {
            emitRawByte(vals[i]);
        }
    };
    writeDht(0x00, kDcLumBits, kDcLumVals, sizeof(kDcLumVals));
    writeDht(0x10, kAcLumBits, kAcLumVals, sizeof(kAcLumVals));
    writeDht(0x01, kDcChromBits, kDcChromVals, sizeof(kDcChromVals));
    writeDht(0x11, kAcChromBits, kAcChromVals, sizeof(kAcChromVals));

    // SOS
    emitRawByte(0xFF); emitRawByte(0xDA);
    putU16(12);
    emitRawByte(3);
    emitRawByte(1); emitRawByte(0x00);
    emitRawByte(2); emitRawByte(0x11);
    emitRawByte(3); emitRawByte(0x11);
    emitRawByte(0); emitRawByte(63); emitRawByte(0);
    flushOutBuf();
}

void JpegStreamWriter::encodeBlock(const float block[64], const int quant[64],
                                   const std::array<HuffCode, 12>& dcTable,
                                   const std::array<HuffCode, 256>& acTable,
                                   int& prevDc) {
    const auto& cosT = dctCosTable();
    float tmp[64]{};
    for (int r = 0; r < 8; ++r) {
        for (int u = 0; u < 8; ++u) {
            float sum = 0.0f;
            for (int x = 0; x < 8; ++x) {
                sum += block[r * 8 + x] * cosT[x][u];
            }
            tmp[r * 8 + u] = sum;
        }
    }

    int qCoeff[64]{};
    for (int v = 0; v < 8; ++v) {
        for (int u = 0; u < 8; ++u) {
            float sum = 0.0f;
            for (int y = 0; y < 8; ++y) {
                sum += cosT[y][v] * tmp[y * 8 + u];
            }
            const int idx = v * 8 + u;
            const float val = sum / static_cast<float>(quant[idx]);
            qCoeff[idx] = (val >= 0.0f) ? static_cast<int>(val + 0.5f)
                                        : -static_cast<int>(-val + 0.5f);
        }
    }

    // DC différentiel
    const int dc = qCoeff[0];
    const int diff = dc - prevDc;
    prevDc = dc;
    if (diff == 0) {
        putBits(dcTable[0].code, dcTable[0].len);
    } else {
        const int nbits = bitSize(diff);
        const std::uint32_t mantissa = static_cast<std::uint32_t>(diff > 0 ? diff : (diff - 1));
        putBits(dcTable[nbits].code, dcTable[nbits].len);
        putBits(mantissa, nbits);
    }

    // AC zig-zag RLE
    int lastNonZero = 0;
    for (int z = 63; z >= 1; --z) {
        if (qCoeff[kZigZag[z]] != 0) {
            lastNonZero = z;
            break;
        }
    }

    int zeroRun = 0;
    for (int z = 1; z <= lastNonZero; ++z) {
        const int ac = qCoeff[kZigZag[z]];
        if (ac == 0) {
            ++zeroRun;
            continue;
        }
        while (zeroRun >= 16) {
            putBits(acTable[0xF0].code, acTable[0xF0].len);
            zeroRun -= 16;
        }
        const int nbits = bitSize(ac);
        const std::uint8_t sym = static_cast<std::uint8_t>((zeroRun << 4) | nbits);
        const std::uint32_t mantissa = static_cast<std::uint32_t>(ac > 0 ? ac : (ac - 1));
        putBits(acTable[sym].code, acTable[sym].len);
        putBits(mantissa, nbits);
        zeroRun = 0;
    }
    if (lastNonZero < 63) {
        putBits(acTable[0x00].code, acTable[0x00].len);
    }
}

void JpegStreamWriter::encodeStrip(int validRows) {
    // Remplit les lignes manquantes en fin d'image par recopie de la dernière ligne valide
    for (int y = validRows; y < 16; ++y) {
        const std::size_t srcOff = static_cast<std::size_t>(validRows - 1) * static_cast<std::size_t>(paddedW_);
        const std::size_t dstOff = static_cast<std::size_t>(y) * static_cast<std::size_t>(paddedW_);
        std::memcpy(stripY_.data() + dstOff, stripY_.data() + srcOff, paddedW_);
        std::memcpy(stripCb_.data() + dstOff, stripCb_.data() + srcOff, paddedW_);
        std::memcpy(stripCr_.data() + dstOff, stripCr_.data() + srcOff, paddedW_);
    }

    const int mcusX = paddedW_ / 16;
    for (int mx = 0; mx < mcusX; ++mx) {
        const int baseX = mx * 16;
        // 4 blocs Y (2×2)
        for (int by = 0; by < 2; ++by) {
            for (int bx = 0; bx < 2; ++bx) {
                float blockY[64];
                for (int y = 0; y < 8; ++y) {
                    const std::uint8_t* row = stripY_.data() +
                        static_cast<std::size_t>(by * 8 + y) * static_cast<std::size_t>(paddedW_) +
                        static_cast<std::size_t>(baseX + bx * 8);
                    for (int x = 0; x < 8; ++x) {
                        blockY[y * 8 + x] = static_cast<float>(row[x]) - 128.0f;
                    }
                }
                encodeBlock(blockY, quantLum_, dcLumHuff_, acLumHuff_, prevDcY_);
            }
        }

        // Sous-échantillonnage 4:2:0 pour Cb et Cr (moyenne 2×2)
        float blockCb[64];
        float blockCr[64];
        for (int y = 0; y < 8; ++y) {
            const std::size_t r0 = static_cast<std::size_t>(y * 2) * static_cast<std::size_t>(paddedW_) + baseX;
            const std::size_t r1 = r0 + static_cast<std::size_t>(paddedW_);
            for (int x = 0; x < 8; ++x) {
                const int sx = x * 2;
                const int sumCb = stripCb_[r0 + sx] + stripCb_[r0 + sx + 1] +
                                  stripCb_[r1 + sx] + stripCb_[r1 + sx + 1];
                const int sumCr = stripCr_[r0 + sx] + stripCr_[r0 + sx + 1] +
                                  stripCr_[r1 + sx] + stripCr_[r1 + sx + 1];
                blockCb[y * 8 + x] = (static_cast<float>(sumCb) * 0.25f) - 128.0f;
                blockCr[y * 8 + x] = (static_cast<float>(sumCr) * 0.25f) - 128.0f;
            }
        }
        encodeBlock(blockCb, quantChrom_, dcChromHuff_, acChromHuff_, prevDcCb_);
        encodeBlock(blockCr, quantChrom_, dcChromHuff_, acChromHuff_, prevDcCr_);
    }
}

FormatStatus JpegStreamWriter::writeRowRgb(const std::uint8_t* rowRgb) {
    if (!started_ || finished_ || failed_ || !rowRgb) {
        return FormatStatus::fail(FormatError::InvalidArgument, "État écrivain JPEG invalide");
    }
    if (rowsWritten_ >= height_) {
        return FormatStatus::fail(FormatError::InvalidArgument, "Trop de lignes écrites dans le JPEG");
    }

    const std::size_t off = static_cast<std::size_t>(stripRows_) * static_cast<std::size_t>(paddedW_);
    std::uint8_t* dstY = stripY_.data() + off;
    std::uint8_t* dstCb = stripCb_.data() + off;
    std::uint8_t* dstCr = stripCr_.data() + off;

    for (int x = 0; x < width_; ++x) {
        const float r = static_cast<float>(rowRgb[x * 3 + 0]);
        const float g = static_cast<float>(rowRgb[x * 3 + 1]);
        const float b = static_cast<float>(rowRgb[x * 3 + 2]);
        dstY[x]  = clampU8(0.299f * r + 0.587f * g + 0.114f * b);
        dstCb[x] = clampU8(-0.168736f * r - 0.331264f * g + 0.5f * b + 128.0f);
        dstCr[x] = clampU8(0.5f * r - 0.418688f * g - 0.081312f * b + 128.0f);
    }
    for (int x = width_; x < paddedW_; ++x) {
        dstY[x] = dstY[width_ - 1];
        dstCb[x] = dstCb[width_ - 1];
        dstCr[x] = dstCr[width_ - 1];
    }

    ++stripRows_;
    ++rowsWritten_;
    if (stripRows_ == 16) {
        encodeStrip(16);
        stripRows_ = 0;
        if (failed_) {
            return FormatStatus::fail(FormatError::IoError, "Échec d'écriture des données JPEG");
        }
    }
    return FormatStatus::success();
}

FormatStatus JpegStreamWriter::writeRowPremulRgba(const std::uint8_t* rowPremulRgba, std::uint32_t bgRgb) {
    if (!started_ || finished_ || failed_ || !rowPremulRgba) {
        return FormatStatus::fail(FormatError::InvalidArgument, "État écrivain JPEG invalide");
    }
    if (rowsWritten_ >= height_) {
        return FormatStatus::fail(FormatError::InvalidArgument, "Trop de lignes écrites dans le JPEG");
    }

    const std::size_t off = static_cast<std::size_t>(stripRows_) * static_cast<std::size_t>(paddedW_);
    std::uint8_t* dstY = stripY_.data() + off;
    std::uint8_t* dstCb = stripCb_.data() + off;
    std::uint8_t* dstCr = stripCr_.data() + off;

    for (int x = 0; x < width_; ++x) {
        std::uint8_t r8 = 0, g8 = 0, b8 = 0;
        flattenPremulOnRgb(rowPremulRgba + static_cast<std::size_t>(x) * 4u, bgRgb, r8, g8, b8);
        const float r = static_cast<float>(r8);
        const float g = static_cast<float>(g8);
        const float b = static_cast<float>(b8);
        dstY[x]  = clampU8(0.299f * r + 0.587f * g + 0.114f * b);
        dstCb[x] = clampU8(-0.168736f * r - 0.331264f * g + 0.5f * b + 128.0f);
        dstCr[x] = clampU8(0.5f * r - 0.418688f * g - 0.081312f * b + 128.0f);
    }
    for (int x = width_; x < paddedW_; ++x) {
        dstY[x] = dstY[width_ - 1];
        dstCb[x] = dstCb[width_ - 1];
        dstCr[x] = dstCr[width_ - 1];
    }

    ++stripRows_;
    ++rowsWritten_;
    if (stripRows_ == 16) {
        encodeStrip(16);
        stripRows_ = 0;
        if (failed_) {
            return FormatStatus::fail(FormatError::IoError, "Échec d'écriture des données JPEG");
        }
    }
    return FormatStatus::success();
}

FormatStatus JpegStreamWriter::finish() {
    if (failed_) {
        return FormatStatus::fail(FormatError::IoError, "Flux JPEG déjà en erreur");
    }
    if (finished_) {
        return FormatStatus::success();
    }
    if (!started_ || rowsWritten_ != height_) {
        return FormatStatus::fail(FormatError::InvalidArgument, "Nombre de lignes JPEG incomplet");
    }

    if (stripRows_ > 0) {
        encodeStrip(stripRows_);
        stripRows_ = 0;
    }
    flushBitBufferByteAlign();
    emitRawByte(0xFF);
    emitRawByte(0xD9); // EOI
    flushOutBuf();

    if (failed_) {
        return FormatStatus::fail(FormatError::IoError, "Échec de finalisation JPEG");
    }
    finished_ = true;
    return FormatStatus::success();
}

FormatStatus exportJpeg(TileSource& src, ByteSink& sink, int quality, std::uint32_t bgRgb) {
    const int width = src.width();
    const int height = src.height();
    if (width <= 0 || height <= 0 ||
        static_cast<std::uint32_t>(width) > kMaxImageDimension ||
        static_cast<std::uint32_t>(height) > kMaxImageDimension) {
        return FormatStatus::fail(FormatError::InvalidArgument, "Dimensions TileSource invalides");
    }

    JpegStreamWriter writer;
    FormatStatus st = writer.begin(width, height, sink, quality);
    if (!st.ok) return st;

    const int tilesX = (width + static_cast<int>(kTileWidth) - 1) / static_cast<int>(kTileWidth);
    const int tilesY = (height + static_cast<int>(kTileHeight) - 1) / static_cast<int>(kTileHeight);

    std::vector<std::uint8_t> tileRowBuf(static_cast<std::size_t>(tilesX) * kTileBytes);
    std::vector<std::uint8_t> scanline(static_cast<std::size_t>(width) * 4u);

    for (int ty = 0; ty < tilesY; ++ty) {
        for (int tx = 0; tx < tilesX; ++tx) {
            if (!src.readTile(tx, ty, tileRowBuf.data() + static_cast<std::size_t>(tx) * kTileBytes)) {
                return FormatStatus::fail(FormatError::IoError, "Échec de lecture de tuile source");
            }
        }
        const int rowsInTile = std::min(static_cast<int>(kTileHeight), height - ty * static_cast<int>(kTileHeight));
        for (int ly = 0; ly < rowsInTile; ++ly) {
            for (int tx = 0; tx < tilesX; ++tx) {
                const std::uint8_t* tileRow = tileRowBuf.data() +
                    static_cast<std::size_t>(tx) * kTileBytes +
                    static_cast<std::size_t>(ly) * kTileWidth * kTileChannels;
                const int xStart = tx * static_cast<int>(kTileWidth);
                const int cols = std::min(static_cast<int>(kTileWidth), width - xStart);
                std::memcpy(scanline.data() + static_cast<std::size_t>(xStart) * 4u,
                            tileRow,
                            static_cast<std::size_t>(cols) * 4u);
            }
            st = writer.writeRowPremulRgba(scanline.data(), bgRgb);
            if (!st.ok) return st;
        }
    }

    return writer.finish();
}

} // namespace esquisse::formats
