#include "formats/GifWriter.hpp"

#include <algorithm>
#include <cstring>

namespace esquisse::formats {

namespace {

// Palette globale 256 couleurs : 216 couleurs (cube 6×6×6) + 40 niveaux de gris.
void buildGlobalPalette(std::uint8_t pal[256 * 3]) {
    int idx = 0;
    for (int r = 0; r < 6; ++r) {
        for (int g = 0; g < 6; ++g) {
            for (int b = 0; b < 6; ++b) {
                pal[idx * 3 + 0] = static_cast<std::uint8_t>(r * 51);
                pal[idx * 3 + 1] = static_cast<std::uint8_t>(g * 51);
                pal[idx * 3 + 2] = static_cast<std::uint8_t>(b * 51);
                ++idx;
            }
        }
    }
    for (int i = 0; i < 40; ++i) {
        const std::uint8_t v = static_cast<std::uint8_t>((i * 255) / 39);
        pal[idx * 3 + 0] = v;
        pal[idx * 3 + 1] = v;
        pal[idx * 3 + 2] = v;
        ++idx;
    }
}

std::uint8_t quantizeRgb(std::uint8_t r, std::uint8_t g, std::uint8_t b) noexcept {
    // Si presque neutre, utiliser la rampe de gris (216..255) pour des dégradés plus doux.
    const int maxC = std::max({r, g, b});
    const int minC = std::min({r, g, b});
    if (maxC - minC <= 8) {
        const int lum = (r + g + b) / 3;
        return static_cast<std::uint8_t>(216 + (lum * 39 + 127) / 255);
    }
    const int ri = (r * 5 + 127) / 255;
    const int gi = (g * 5 + 127) / 255;
    const int bi = (b * 5 + 127) / 255;
    return static_cast<std::uint8_t>(ri * 36 + gi * 6 + bi);
}

void writeU16Le(std::FILE* fp, std::uint16_t v) {
    const std::uint8_t b[2] = {
        static_cast<std::uint8_t>(v & 0xFFu),
        static_cast<std::uint8_t>((v >> 8u) & 0xFFu),
    };
    std::fwrite(b, 1, 2, fp);
}

// Encodeur LZW GIF standard (minCodeSize = 8, codes jusqu'à 12 bits).
class LzwBitWriter {
public:
    explicit LzwBitWriter(std::FILE* fp) : fp_(fp) {}

    void writeBits(std::uint32_t code, int bits) {
        acc_ |= (code << accBits_);
        accBits_ += bits;
        while (accBits_ >= 8) {
            block_[blockLen_++] = static_cast<std::uint8_t>(acc_ & 0xFFu);
            acc_ >>= 8;
            accBits_ -= 8;
            if (blockLen_ == 255) {
                flushBlock();
            }
        }
    }

    void finish() {
        if (accBits_ > 0) {
            block_[blockLen_++] = static_cast<std::uint8_t>(acc_ & 0xFFu);
            acc_ = 0;
            accBits_ = 0;
        }
        flushBlock();
        const std::uint8_t zero = 0;
        std::fwrite(&zero, 1, 1, fp_);
    }

private:
    void flushBlock() {
        if (blockLen_ == 0) return;
        const std::uint8_t len = static_cast<std::uint8_t>(blockLen_);
        std::fwrite(&len, 1, 1, fp_);
        std::fwrite(block_, 1, blockLen_, fp_);
        blockLen_ = 0;
    }

    std::FILE* fp_;
    std::uint32_t acc_ = 0;
    int accBits_ = 0;
    std::uint8_t block_[255]{};
    int blockLen_ = 0;
};

void writeLzwImageData(std::FILE* fp, const std::uint8_t* indices, std::size_t count) {
    const std::uint8_t minCodeSize = 8;
    std::fwrite(&minCodeSize, 1, 1, fp);

    constexpr int kClearCode = 256;
    constexpr int kEndCode = 257;
    constexpr int kMaxCode = 4095;

    // Table de hachage ouverte légère pour (prefix << 8 | sym).
    constexpr int kHashSize = 8192;
    std::vector<std::int32_t> keys(kHashSize, -1);
    std::vector<std::int16_t> vals(kHashSize, -1);

    auto clearDict = [&](int& nextCode, int& codeBits) {
        std::fill(keys.begin(), keys.end(), -1);
        nextCode = 258;
        codeBits = 9;
    };

    LzwBitWriter bw(fp);
    int nextCode = 258;
    int codeBits = 9;
    clearDict(nextCode, codeBits);
    bw.writeBits(kClearCode, codeBits);

    if (count == 0) {
        bw.writeBits(kEndCode, codeBits);
        bw.finish();
        return;
    }

    int prefix = indices[0];
    for (std::size_t i = 1; i < count; ++i) {
        const int sym = indices[i];
        const std::int32_t k = (prefix << 8) | sym;
        int h = static_cast<int>((static_cast<std::uint32_t>(k) * 2654435761u) >> 19u) & (kHashSize - 1);
        bool found = false;
        while (keys[h] != -1) {
            if (keys[h] == k) {
                prefix = vals[h];
                found = true;
                break;
            }
            h = (h + 1) & (kHashSize - 1);
        }
        if (!found) {
            bw.writeBits(static_cast<std::uint32_t>(prefix), codeBits);
            if (nextCode <= kMaxCode) {
                keys[h] = k;
                vals[h] = static_cast<std::int16_t>(nextCode);
                if (nextCode == (1 << codeBits) && codeBits < 12) {
                    ++codeBits;
                }
                ++nextCode;
            } else {
                bw.writeBits(kClearCode, codeBits);
                clearDict(nextCode, codeBits);
            }
            prefix = sym;
        }
    }
    bw.writeBits(static_cast<std::uint32_t>(prefix), codeBits);
    bw.writeBits(kEndCode, codeBits);
    bw.finish();
}

} // namespace

GifWriter::~GifWriter() {
    if (fp_ != nullptr && !closed_) {
        close();
    }
}

bool GifWriter::open(const char* path, int width, int height) {
    if (path == nullptr || width <= 0 || height <= 0 || width > 65535 || height > 65535) {
        return false;
    }
    fp_ = std::fopen(path, "wb");
    if (fp_ == nullptr) {
        return false;
    }
    width_ = width;
    height_ = height;
    closed_ = false;
    indices_.resize(static_cast<std::size_t>(width) * static_cast<std::size_t>(height));

    // En-tête GIF89a
    std::fwrite("GIF89a", 1, 6, fp_);
    writeU16Le(fp_, static_cast<std::uint16_t>(width));
    writeU16Le(fp_, static_cast<std::uint16_t>(height));
    // GCT présente (1), résolution 7 (3 bits), non triée (0), taille GCT 7 (256 couleurs -> 0xF7)
    const std::uint8_t packed = 0xF7u;
    const std::uint8_t bgIndex = 0u;
    const std::uint8_t aspect = 0u;
    std::fwrite(&packed, 1, 1, fp_);
    std::fwrite(&bgIndex, 1, 1, fp_);
    std::fwrite(&aspect, 1, 1, fp_);

    std::uint8_t pal[256 * 3]{};
    buildGlobalPalette(pal);
    std::fwrite(pal, 1, sizeof(pal), fp_);

    // Extension Netscape 2.0 pour boucle infinie
    const std::uint8_t netscape[] = {
        0x21, 0xFF, 0x0B,
        'N', 'E', 'T', 'S', 'C', 'A', 'P', 'E', '2', '.', '0',
        0x03, 0x01, 0x00, 0x00, 0x00
    };
    std::fwrite(netscape, 1, sizeof(netscape), fp_);
    return std::ferror(fp_) == 0;
}

bool GifWriter::addFrame(const std::uint8_t* rgba, int delayCs) {
    if (fp_ == nullptr || closed_ || rgba == nullptr) {
        return false;
    }
    const std::size_t n = indices_.size();
    for (std::size_t i = 0; i < n; ++i) {
        indices_[i] = quantizeRgb(rgba[i * 4 + 0], rgba[i * 4 + 1], rgba[i * 4 + 2]);
    }
    const std::uint16_t d = static_cast<std::uint16_t>(std::clamp(delayCs, 2, 65535));
    // Graphic Control Extension
    const std::uint8_t gce[8] = {
        0x21, 0xF9, 0x04, 0x00,
        static_cast<std::uint8_t>(d & 0xFFu),
        static_cast<std::uint8_t>((d >> 8u) & 0xFFu),
        0x00, 0x00
    };
    std::fwrite(gce, 1, sizeof(gce), fp_);

    // Image Descriptor
    const std::uint8_t sep = 0x2Cu;
    std::fwrite(&sep, 1, 1, fp_);
    writeU16Le(fp_, 0);
    writeU16Le(fp_, 0);
    writeU16Le(fp_, static_cast<std::uint16_t>(width_));
    writeU16Le(fp_, static_cast<std::uint16_t>(height_));
    const std::uint8_t imgPacked = 0x00u;
    std::fwrite(&imgPacked, 1, 1, fp_);

    writeLzwImageData(fp_, indices_.data(), n);
    return std::ferror(fp_) == 0;
}

bool GifWriter::close() {
    if (fp_ == nullptr) {
        return false;
    }
    if (!closed_) {
        const std::uint8_t trailer = 0x3Bu;
        std::fwrite(&trailer, 1, 1, fp_);
        closed_ = true;
    }
    const bool ok = std::ferror(fp_) == 0;
    std::fclose(fp_);
    fp_ = nullptr;
    return ok;
}

} // namespace esquisse::formats
