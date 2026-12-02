#include "formats/PsdWriter.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace esquisse::formats {

namespace {

void writeU8(std::FILE* fp, std::uint8_t v) {
    std::fwrite(&v, 1, 1, fp);
}

void writeBe16(std::FILE* fp, std::uint16_t v) {
    const std::uint8_t b[2] = {
        static_cast<std::uint8_t>((v >> 8u) & 0xFFu),
        static_cast<std::uint8_t>(v & 0xFFu),
    };
    std::fwrite(b, 1, 2, fp);
}

void writeBe32(std::FILE* fp, std::uint32_t v) {
    const std::uint8_t b[4] = {
        static_cast<std::uint8_t>((v >> 24u) & 0xFFu),
        static_cast<std::uint8_t>((v >> 16u) & 0xFFu),
        static_cast<std::uint8_t>((v >> 8u) & 0xFFu),
        static_cast<std::uint8_t>(v & 0xFFu),
    };
    std::fwrite(b, 1, 4, fp);
}

void writeBe32At(std::FILE* fp, long pos, std::uint32_t v) {
    const long cur = std::ftell(fp);
    std::fseek(fp, pos, SEEK_SET);
    writeBe32(fp, v);
    std::fseek(fp, cur, SEEK_SET);
}

const char* blendModeKey(FileBlendMode m) noexcept {
    switch (m) {
    case FileBlendMode::Multiply: return "mul ";
    case FileBlendMode::Screen:   return "scrn";
    case FileBlendMode::Overlay:  return "over";
    case FileBlendMode::Darken:   return "dark";
    case FileBlendMode::Lighten:  return "lite";
    case FileBlendMode::Normal:
    default:                      return "norm";
    }
}

// Compression PackBits standard d'une ligne de `len` octets.
void packBitsRow(const std::uint8_t* src, int len, std::vector<std::uint8_t>& out) {
    out.clear();
    int i = 0;
    while (i < len) {
        // Chercher une répétition d'au moins 3 octets identiques (ou 2 en fin).
        int run = 1;
        while (i + run < len && run < 128 && src[i + run] == src[i]) {
            ++run;
        }
        if (run >= 3) {
            out.push_back(static_cast<std::uint8_t>(257 - run)); // -(run - 1) en int8
            out.push_back(src[i]);
            i += run;
            continue;
        }
        // Sinon, séquence littérale jusqu'au prochain run >= 3 ou 128 octets.
        const int litStart = i;
        int litLen = 0;
        while (i < len && litLen < 128) {
            int nextRun = 1;
            while (i + nextRun < len && nextRun < 3 && src[i + nextRun] == src[i]) {
                ++nextRun;
            }
            if (nextRun >= 3 && litLen > 0) {
                break;
            }
            if (nextRun >= 3) {
                break;
            }
            ++i;
            ++litLen;
        }
        if (litLen > 0) {
            out.push_back(static_cast<std::uint8_t>(litLen - 1));
            out.insert(out.end(), src + litStart, src + litStart + litLen);
        }
    }
}

// Décode UTF-8 vers UTF-16BE pour le bloc `luni`.
void utf8ToUtf16Be(const std::string& utf8, std::vector<std::uint16_t>& out) {
    out.clear();
    const std::size_t n = utf8.size();
    std::size_t i = 0;
    while (i < n) {
        std::uint32_t cp = 0;
        const std::uint8_t b0 = static_cast<std::uint8_t>(utf8[i]);
        if (b0 < 0x80u) {
            cp = b0;
            i += 1;
        } else if ((b0 & 0xE0u) == 0xC0u && i + 1 < n) {
            cp = ((b0 & 0x1Fu) << 6) | (static_cast<std::uint8_t>(utf8[i + 1]) & 0x3Fu);
            i += 2;
        } else if ((b0 & 0xF0u) == 0xE0u && i + 2 < n) {
            cp = ((b0 & 0x0Fu) << 12) |
                 ((static_cast<std::uint8_t>(utf8[i + 1]) & 0x3Fu) << 6) |
                 (static_cast<std::uint8_t>(utf8[i + 2]) & 0x3Fu);
            i += 3;
        } else if ((b0 & 0xF8u) == 0xF0u && i + 3 < n) {
            cp = ((b0 & 0x07u) << 18) |
                 ((static_cast<std::uint8_t>(utf8[i + 1]) & 0x3Fu) << 12) |
                 ((static_cast<std::uint8_t>(utf8[i + 2]) & 0x3Fu) << 6) |
                 (static_cast<std::uint8_t>(utf8[i + 3]) & 0x3Fu);
            i += 4;
        } else {
            cp = 0xFFFDu;
            i += 1;
        }
        if (cp <= 0xFFFFu) {
            out.push_back(static_cast<std::uint16_t>(cp));
        } else {
            cp -= 0x10000u;
            out.push_back(static_cast<std::uint16_t>(0xD800u + (cp >> 10)));
            out.push_back(static_cast<std::uint16_t>(0xDC00u + (cp & 0x3FFu)));
        }
    }
}

constexpr int kBandRows = 64;

} // namespace

FormatStatus exportPsd(
    const char* path,
    int width,
    int height,
    const std::vector<PsdLayerExport>& layers,
    const std::function<bool(int y0, int rows, std::uint8_t* outRgba)>& composeBand) {
    if (path == nullptr || width <= 0 || height <= 0 || width > 30000 || height > 30000) {
        return FormatStatus::fail(FormatError::InvalidArgument, "Invalid PSD dimensions");
    }
    std::FILE* fp = std::fopen(path, "wb");
    if (fp == nullptr) {
        return FormatStatus::fail(FormatError::IoError, "Cannot open PSD output");
    }

    // 1. File Header (26 octets)
    std::fwrite("8BPS", 1, 4, fp);
    writeBe16(fp, 1);                                  // version 1
    std::uint8_t reserved[6]{};
    std::fwrite(reserved, 1, 6, fp);
    writeBe16(fp, 3);                                  // 3 canaux (RGB) pour l'image composite
    writeBe32(fp, static_cast<std::uint32_t>(height));
    writeBe32(fp, static_cast<std::uint32_t>(width));
    writeBe16(fp, 8);                                  // 8 bits par canal
    writeBe16(fp, 3);                                  // Color mode = RGB

    // 2. Color Mode Data (0) & Image Resources (0)
    writeBe32(fp, 0);
    writeBe32(fp, 0);

    // 3. Layer and Mask Information Section
    const long layerMaskLenPos = std::ftell(fp);
    writeBe32(fp, 0);                                  // placeholder

    if (!layers.empty()) {
        const long layerInfoLenPos = std::ftell(fp);
        writeBe32(fp, 0);                              // placeholder
        writeBe16(fp, static_cast<std::uint16_t>(layers.size()));

        struct ChannelLenPatch {
            long pos;
            std::uint32_t len;
        };
        std::vector<std::vector<ChannelLenPatch>> patchPos(layers.size());

        // 3a. Layer records
        for (std::size_t li = 0; li < layers.size(); ++li) {
            const PsdLayerExport& l = layers[li];
            const int lw = std::max(0, l.right - l.left);
            const int lh = std::max(0, l.bottom - l.top);
            writeBe32(fp, static_cast<std::uint32_t>(lh > 0 ? l.top : 0));
            writeBe32(fp, static_cast<std::uint32_t>(lw > 0 ? l.left : 0));
            writeBe32(fp, static_cast<std::uint32_t>(lh > 0 ? l.bottom : 0));
            writeBe32(fp, static_cast<std::uint32_t>(lw > 0 ? l.right : 0));
            writeBe16(fp, 4);                          // 4 canaux : -1(A), 0(R), 1(G), 2(B)

            static constexpr std::int16_t kChanIds[4] = {-1, 0, 1, 2};
            patchPos[li].resize(4);
            for (int c = 0; c < 4; ++c) {
                writeBe16(fp, static_cast<std::uint16_t>(kChanIds[c]));
                patchPos[li][c].pos = std::ftell(fp);
                writeBe32(fp, 2);                      // placeholder (au moins 2 octets compression)
            }

            std::fwrite("8BIM", 1, 4, fp);
            std::fwrite(blendModeKey(l.blendMode), 1, 4, fp);
            writeU8(fp, static_cast<std::uint8_t>(std::clamp(l.opacity, 0.0f, 1.0f) * 255.0f + 0.5f));
            writeU8(fp, l.clip ? 1u : 0u);
            const std::uint8_t flags = static_cast<std::uint8_t>(
                (l.alphaLock ? 1u : 0u) | (l.visible ? 0u : 2u));
            writeU8(fp, flags);
            writeU8(fp, 0);                            // filler

            const long extraLenPos = std::ftell(fp);
            writeBe32(fp, 0);                          // placeholder extra data length
            writeBe32(fp, 0);                          // layer mask data (0)
            writeBe32(fp, 0);                          // blending ranges (0)

            // Pascal name (<= 255 octets, aligné sur 4 octets)
            const std::size_t pascalLen = std::min<std::size_t>(l.name.size(), 255u);
            writeU8(fp, static_cast<std::uint8_t>(pascalLen));
            if (pascalLen > 0) {
                std::fwrite(l.name.data(), 1, pascalLen, fp);
            }
            const std::size_t totalPascal = 1u + pascalLen;
            const std::size_t pad = (4u - (totalPascal % 4u)) % 4u;
            for (std::size_t p = 0; p < pad; ++p) writeU8(fp, 0);

            // Bloc `luni` (nom Unicode UTF-16BE)
            std::vector<std::uint16_t> utf16;
            utf8ToUtf16Be(l.name, utf16);
            std::fwrite("8BIMluni", 1, 8, fp);
            const std::uint32_t luniDataBytes = 4u + static_cast<std::uint32_t>(utf16.size()) * 2u;
            const std::uint32_t luniPad = (luniDataBytes % 4u == 0u) ? 0u : (4u - (luniDataBytes % 4u));
            writeBe32(fp, luniDataBytes + luniPad);
            writeBe32(fp, static_cast<std::uint32_t>(utf16.size()));
            for (std::uint16_t u : utf16) writeBe16(fp, u);
            for (std::uint32_t p = 0; p < luniPad; ++p) writeU8(fp, 0);

            const long extraEnd = std::ftell(fp);
            writeBe32At(fp, extraLenPos, static_cast<std::uint32_t>(extraEnd - extraLenPos - 4));
        }

        // 3b. Channel Image Data (un canal à la fois, par bandes, RLE PackBits)
        std::vector<std::uint8_t> bandRgba;
        std::vector<std::uint8_t> rowPlanar;
        std::vector<std::uint8_t> rleRow;
        for (std::size_t li = 0; li < layers.size(); ++li) {
            const PsdLayerExport& l = layers[li];
            const int lw = std::max(0, l.right - l.left);
            const int lh = std::max(0, l.bottom - l.top);
            if (lw == 0 || lh == 0 || !l.readBand) {
                for (int c = 0; c < 4; ++c) {
                    const long cStart = std::ftell(fp);
                    writeBe16(fp, 1);                  // RLE
                    const long cEnd = std::ftell(fp);
                    writeBe32At(fp, patchPos[li][c].pos, static_cast<std::uint32_t>(cEnd - cStart));
                }
                continue;
            }
            bandRgba.resize(static_cast<std::size_t>(lw) * static_cast<std::size_t>(kBandRows) * 4u);
            rowPlanar.resize(static_cast<std::size_t>(lw));

            // Pour chaque canal : -1(A=rgba+3), 0(R=rgba+0), 1(G=rgba+1), 2(B=rgba+2)
            static constexpr int kRgbaOffset[4] = {3, 0, 1, 2};
            for (int c = 0; c < 4; ++c) {
                const long cStart = std::ftell(fp);
                writeBe16(fp, 1);                      // RLE
                const long rowLensPos = std::ftell(fp);
                for (int r = 0; r < lh; ++r) writeBe16(fp, 0); // placeholders

                std::vector<std::uint16_t> rowLens(static_cast<std::size_t>(lh), 0);
                for (int y = 0; y < lh; y += kBandRows) {
                    const int rows = std::min(kBandRows, lh - y);
                    if (!l.readBand(l.top + y, rows, bandRgba.data())) {
                        std::fclose(fp);
                        return FormatStatus::fail(FormatError::IoError, "Layer band read failed");
                    }
                    const int off = kRgbaOffset[c];
                    for (int r = 0; r < rows; ++r) {
                        const std::uint8_t* srcRow = bandRgba.data() + static_cast<std::size_t>(r) * lw * 4u;
                        for (int x = 0; x < lw; ++x) {
                            rowPlanar[static_cast<std::size_t>(x)] = srcRow[static_cast<std::size_t>(x) * 4u + off];
                        }
                        packBitsRow(rowPlanar.data(), lw, rleRow);
                        rowLens[static_cast<std::size_t>(y + r)] = static_cast<std::uint16_t>(rleRow.size());
                        std::fwrite(rleRow.data(), 1, rleRow.size(), fp);
                    }
                }
                const long cEnd = std::ftell(fp);
                std::fseek(fp, rowLensPos, SEEK_SET);
                for (int r = 0; r < lh; ++r) writeBe16(fp, rowLens[static_cast<std::size_t>(r)]);
                std::fseek(fp, cEnd, SEEK_SET);
                writeBe32At(fp, patchPos[li][c].pos, static_cast<std::uint32_t>(cEnd - cStart));
            }
        }

        const long layerInfoEnd = std::ftell(fp);
        std::uint32_t layerInfoLen = static_cast<std::uint32_t>(layerInfoEnd - layerInfoLenPos - 4);
        if ((layerInfoLen & 1u) != 0u) {
            writeU8(fp, 0);
            ++layerInfoLen;
        }
        writeBe32At(fp, layerInfoLenPos, layerInfoLen);
        writeBe32(fp, 0);                              // Global layer mask info (0)
    }

    const long layerMaskEnd = std::ftell(fp);
    writeBe32At(fp, layerMaskLenPos, static_cast<std::uint32_t>(layerMaskEnd - layerMaskLenPos - 4));

    // 4. Image Data Section (3 canaux RGB, RLE PackBits, par bandes)
    writeBe16(fp, 1);                                  // RLE
    const long compRowLensPos = std::ftell(fp);
    for (int i = 0; i < 3 * height; ++i) writeBe16(fp, 0);

    std::vector<std::uint16_t> compRowLens(static_cast<std::size_t>(3 * height), 0);
    std::vector<std::uint8_t> compBand(static_cast<std::size_t>(width) * static_cast<std::size_t>(kBandRows) * 4u);
    std::vector<std::uint8_t> compPlanar(static_cast<std::size_t>(width));
    std::vector<std::uint8_t> compRle;

    for (int c = 0; c < 3; ++c) {
        for (int y = 0; y < height; y += kBandRows) {
            const int rows = std::min(kBandRows, height - y);
            if (!composeBand(y, rows, compBand.data())) {
                std::fclose(fp);
                return FormatStatus::fail(FormatError::IoError, "Composite band read failed");
            }
            for (int r = 0; r < rows; ++r) {
                const std::uint8_t* srcRow = compBand.data() + static_cast<std::size_t>(r) * width * 4u;
                for (int x = 0; x < width; ++x) {
                    compPlanar[static_cast<std::size_t>(x)] = srcRow[static_cast<std::size_t>(x) * 4u + c];
                }
                packBitsRow(compPlanar.data(), width, compRle);
                compRowLens[static_cast<std::size_t>(c * height + y + r)] =
                    static_cast<std::uint16_t>(compRle.size());
                std::fwrite(compRle.data(), 1, compRle.size(), fp);
            }
        }
    }
    const long compEnd = std::ftell(fp);
    std::fseek(fp, compRowLensPos, SEEK_SET);
    for (const std::uint16_t rl : compRowLens) writeBe16(fp, rl);
    std::fseek(fp, compEnd, SEEK_SET);

    const bool ok = (std::ferror(fp) == 0);
    std::fclose(fp);
    return ok ? FormatStatus{} : FormatStatus::fail(FormatError::IoError, "PSD write failed");
}

} // namespace esquisse::formats
