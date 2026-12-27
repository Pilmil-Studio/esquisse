#include "formats/PsdWriter.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <sys/types.h>

#include "formats/NodeTree.hpp"
#include "formats/Premul.hpp"

namespace esquisse::formats {

namespace {

/// Fichier de sortie : positions sur 64 bits, première erreur mémorisée (les appels suivants ne font plus rien).
class PsdFile {
public:
    explicit PsdFile(const char* path) : fp_(std::fopen(path, "wb")), ok_(fp_ != nullptr) {}
    ~PsdFile() { close(); }
    PsdFile(const PsdFile&) = delete;
    PsdFile& operator=(const PsdFile&) = delete;

    bool ok() const noexcept { return ok_; }

    void write(const void* data, std::size_t size) {
        if (ok_ && size > 0 && std::fwrite(data, 1, size, fp_) != size) {
            ok_ = false;
        }
    }

    std::int64_t tell() {
        const off_t pos = ok_ ? ::ftello(fp_) : off_t{-1};
        if (pos < 0) {
            ok_ = false;
        }
        return static_cast<std::int64_t>(pos);
    }

    void seek(std::int64_t pos) {
        // off_t peut ne faire que 32 bits (armeabi-v7a) : une position tronquée écraserait le début du fichier.
        const off_t target = static_cast<off_t>(pos);
        if (ok_ && (pos < 0 || static_cast<std::int64_t>(target) != pos || ::fseeko(fp_, target, SEEK_SET) != 0)) {
            ok_ = false;
        }
    }

    bool close() {
        if (fp_ != nullptr && std::fclose(fp_) != 0) {
            ok_ = false;
        }
        fp_ = nullptr;
        return ok_;
    }

private:
    std::FILE* fp_ = nullptr;
    bool ok_ = false;
};

void writeU8(PsdFile& fp, std::uint8_t v) {
    fp.write(&v, 1);
}

void writeBe16(PsdFile& fp, std::uint16_t v) {
    const std::uint8_t b[2] = {
        static_cast<std::uint8_t>((v >> 8u) & 0xFFu),
        static_cast<std::uint8_t>(v & 0xFFu),
    };
    fp.write(b, 2);
}

void writeBe32(PsdFile& fp, std::uint32_t v) {
    const std::uint8_t b[4] = {
        static_cast<std::uint8_t>((v >> 24u) & 0xFFu),
        static_cast<std::uint8_t>((v >> 16u) & 0xFFu),
        static_cast<std::uint8_t>((v >> 8u) & 0xFFu),
        static_cast<std::uint8_t>(v & 0xFFu),
    };
    fp.write(b, 4);
}

void writeBe32At(PsdFile& fp, std::int64_t pos, std::uint32_t v) {
    const std::int64_t cur = fp.tell();
    fp.seek(pos);
    writeBe32(fp, v);
    fp.seek(cur);
}

/// Longueur de section sur 32 bits ; faux si elle n'y tient pas (limite du format PSD v1).
bool sectionLength(std::int64_t begin, std::int64_t end, std::uint32_t& out) {
    const std::int64_t len = end - begin;
    out = static_cast<std::uint32_t>(len);
    return len >= 0 && len <= std::int64_t{0xFFFFFFFF};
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
constexpr std::size_t kMaxPsdRecords = 32767;

/// Un enregistrement PSD, dans l'ordre du fichier (du bas vers le haut).
struct Record {
    enum class Kind { Layer, GroupEnd, GroupHeader };
    const PsdLayerExport* node;
    Kind kind;
};

void appendRecords(const std::vector<PsdLayerExport>& layers, const NodeTree& tree,
                   const std::vector<int>& nodes, std::vector<Record>& out) {
    for (const int index : nodes) {
        const PsdLayerExport& node = layers[static_cast<std::size_t>(index)];
        if (!node.isGroup) {
            out.push_back({&node, Record::Kind::Layer});
            continue;
        }
        out.push_back({&node, Record::Kind::GroupEnd});
        appendRecords(layers, tree, tree.children[static_cast<std::size_t>(index)], out);
        out.push_back({&node, Record::Kind::GroupHeader});
    }
}

struct Rect {
    int left = 0;
    int top = 0;
    int right = 0;
    int bottom = 0;
    int width() const { return std::max(0, right - left); }
    int height() const { return std::max(0, bottom - top); }
};

/// Rectangle du masque ramené à la toile ; nul s'il est vide (la couleur par défaut suffit).
Rect maskRect(const MaskExport& mask, int width, int height) {
    Rect r{std::clamp(mask.left, 0, width), std::clamp(mask.top, 0, height),
           std::clamp(mask.right, 0, width), std::clamp(mask.bottom, 0, height)};
    if (r.width() == 0 || r.height() == 0) {
        return Rect{};
    }
    return r;
}

/// Écrit un canal en RLE PackBits par bandes et renvoie sa longueur dans `len`.
/// [fillRows] remplit `rows` lignes à partir de `y` (relatif au rectangle), largeur `lw`.
FormatStatus writeChannel(PsdFile& fp, int lw, int lh,
                          const std::function<bool(int y, int rows, std::uint8_t* out)>& fillRows,
                          std::uint32_t& len) {
    const std::int64_t cStart = fp.tell();
    writeBe16(fp, 1);                                  // RLE
    if (lw > 0 && lh > 0) {
        const std::int64_t rowLensPos = fp.tell();
        for (int r = 0; r < lh; ++r) writeBe16(fp, 0); // placeholders

        std::vector<std::uint16_t> rowLens(static_cast<std::size_t>(lh), 0);
        std::vector<std::uint8_t> band(static_cast<std::size_t>(lw) * static_cast<std::size_t>(kBandRows));
        std::vector<std::uint8_t> rowPlanar(static_cast<std::size_t>(lw));
        std::vector<std::uint8_t> rleRow;
        for (int y = 0; y < lh; y += kBandRows) {
            const int rows = std::min(kBandRows, lh - y);
            if (!fillRows(y, rows, band.data())) {
                return FormatStatus::fail(FormatError::IoError, "Layer band read failed");
            }
            for (int r = 0; r < rows; ++r) {
                std::memcpy(rowPlanar.data(), band.data() + static_cast<std::size_t>(r) * lw,
                            static_cast<std::size_t>(lw));
                packBitsRow(rowPlanar.data(), lw, rleRow);
                rowLens[static_cast<std::size_t>(y + r)] = static_cast<std::uint16_t>(rleRow.size());
                fp.write(rleRow.data(), rleRow.size());
            }
        }
        const std::int64_t cEnd = fp.tell();
        fp.seek(rowLensPos);
        for (int r = 0; r < lh; ++r) writeBe16(fp, rowLens[static_cast<std::size_t>(r)]);
        fp.seek(cEnd);
    }
    const std::int64_t end = fp.tell();
    if (!fp.ok()) {
        return FormatStatus::fail(FormatError::IoError, "PSD write failed");
    }
    if (!sectionLength(cStart, end, len)) {
        return FormatStatus::fail(FormatError::LimitExceeded, "PSD channel too large");
    }
    return FormatStatus::success();
}

/// Données supplémentaires d'un enregistrement : masque, plages de fusion, noms et `lsct`.
void writeExtraData(PsdFile& fp, const Record& record, int width, int height) {
    const PsdLayerExport& l = *record.node;
    const bool isEnd = record.kind == Record::Kind::GroupEnd;
    const std::string name = isEnd ? std::string("</Layer group>") : l.name;

    const std::int64_t extraLenPos = fp.tell();
    writeBe32(fp, 0);                                  // placeholder extra data length

    if (l.mask.present && !isEnd) {
        const Rect r = maskRect(l.mask, width, height);
        writeBe32(fp, 20);                             // layer mask data
        writeBe32(fp, static_cast<std::uint32_t>(r.top));
        writeBe32(fp, static_cast<std::uint32_t>(r.left));
        writeBe32(fp, static_cast<std::uint32_t>(r.bottom));
        writeBe32(fp, static_cast<std::uint32_t>(r.right));
        writeU8(fp, l.mask.defaultValue);
        writeU8(fp, l.mask.enabled ? 0u : 2u);         // bit 1 : masque désactivé
        writeBe16(fp, 0);
    } else {
        writeBe32(fp, 0);
    }
    writeBe32(fp, 0);                                  // blending ranges (0)

    // Pascal name (<= 255 octets, aligné sur 4 octets)
    const std::size_t pascalLen = std::min<std::size_t>(name.size(), 255u);
    writeU8(fp, static_cast<std::uint8_t>(pascalLen));
    if (pascalLen > 0) {
        fp.write(name.data(), pascalLen);
    }
    const std::size_t totalPascal = 1u + pascalLen;
    const std::size_t pad = (4u - (totalPascal % 4u)) % 4u;
    for (std::size_t p = 0; p < pad; ++p) writeU8(fp, 0);

    // Bloc `luni` (nom Unicode UTF-16BE)
    std::vector<std::uint16_t> utf16;
    utf8ToUtf16Be(name, utf16);
    fp.write("8BIMluni", 8);
    const std::uint32_t luniDataBytes = 4u + static_cast<std::uint32_t>(utf16.size()) * 2u;
    const std::uint32_t luniPad = (luniDataBytes % 4u == 0u) ? 0u : (4u - (luniDataBytes % 4u));
    writeBe32(fp, luniDataBytes + luniPad);
    writeBe32(fp, static_cast<std::uint32_t>(utf16.size()));
    for (std::uint16_t u : utf16) writeBe16(fp, u);
    for (std::uint32_t p = 0; p < luniPad; ++p) writeU8(fp, 0);

    // Bloc `lsct` : 3 = fin de groupe ; 1/2 = en-tête ouvert/replié avec sa clé de mode.
    if (isEnd) {
        fp.write("8BIMlsct", 8);
        writeBe32(fp, 4);
        writeBe32(fp, 3);
    } else if (record.kind == Record::Kind::GroupHeader) {
        fp.write("8BIMlsct", 8);
        writeBe32(fp, 12);
        writeBe32(fp, l.collapsed ? 2u : 1u);
        fp.write("8BIM", 4);
        fp.write(psdBlendKey(l.blendMode), 4);
    }

    const std::int64_t extraEnd = fp.tell();
    writeBe32At(fp, extraLenPos, static_cast<std::uint32_t>(extraEnd - extraLenPos - 4));
}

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
    NodeTree tree;
    const FormatStatus treeStatus = buildNodeTree(layers, tree);
    if (!treeStatus.ok) {
        return treeStatus;
    }
    for (const PsdLayerExport& l : layers) {
        if (!l.mask.valid()) {
            return FormatStatus::fail(FormatError::InvalidArgument, "Layer mask without tile reader");
        }
    }
    std::vector<Record> records;
    appendRecords(layers, tree, tree.roots, records);
    if (records.size() > kMaxPsdRecords) {
        return FormatStatus::fail(FormatError::LimitExceeded, "Too many PSD layers");
    }
    PsdFile fp(path);
    if (!fp.ok()) {
        return FormatStatus::fail(FormatError::IoError, "Cannot open PSD output");
    }

    // 1. File Header (26 octets)
    fp.write("8BPS", 4);
    writeBe16(fp, 1);                                  // version 1
    std::uint8_t reserved[6]{};
    fp.write(reserved, 6);
    writeBe16(fp, 3);                                  // 3 canaux (RGB) pour l'image composite
    writeBe32(fp, static_cast<std::uint32_t>(height));
    writeBe32(fp, static_cast<std::uint32_t>(width));
    writeBe16(fp, 8);                                  // 8 bits par canal
    writeBe16(fp, 3);                                  // Color mode = RGB

    // 2. Color Mode Data (0) & Image Resources (0)
    writeBe32(fp, 0);
    writeBe32(fp, 0);

    // 3. Layer and Mask Information Section
    const std::int64_t layerMaskLenPos = fp.tell();
    writeBe32(fp, 0);                                  // placeholder

    if (!layers.empty()) {
        const std::int64_t layerInfoLenPos = fp.tell();
        writeBe32(fp, 0);                              // placeholder
        writeBe16(fp, static_cast<std::uint16_t>(records.size()));

        // Positions des longueurs de canaux à corriger : -1(A), 0(R), 1(G), 2(B), puis -2 (masque).
        static constexpr std::int16_t kChanIds[5] = {-1, 0, 1, 2, -2};
        std::vector<std::vector<std::int64_t>> patchPos(records.size());

        // 3a. Layer records
        for (std::size_t li = 0; li < records.size(); ++li) {
            const Record& record = records[li];
            const PsdLayerExport& l = *record.node;
            const bool isLayer = record.kind == Record::Kind::Layer;
            const bool isEnd = record.kind == Record::Kind::GroupEnd;
            // Sans lecteur de bandes, le calque n'a pas de pixels : rectangle nul.
            const Rect r = (isLayer && l.readBand) ? Rect{l.left, l.top, l.right, l.bottom} : Rect{};
            const int lw = r.width();
            const int lh = r.height();
            writeBe32(fp, static_cast<std::uint32_t>(lh > 0 ? r.top : 0));
            writeBe32(fp, static_cast<std::uint32_t>(lw > 0 ? r.left : 0));
            writeBe32(fp, static_cast<std::uint32_t>(lh > 0 ? r.bottom : 0));
            writeBe32(fp, static_cast<std::uint32_t>(lw > 0 ? r.right : 0));
            const int channels = (l.mask.present && !isEnd) ? 5 : 4;
            writeBe16(fp, static_cast<std::uint16_t>(channels));

            patchPos[li].resize(static_cast<std::size_t>(channels));
            for (int c = 0; c < channels; ++c) {
                writeBe16(fp, static_cast<std::uint16_t>(kChanIds[c]));
                patchPos[li][static_cast<std::size_t>(c)] = fp.tell();
                writeBe32(fp, 2);                      // placeholder (au moins 2 octets compression)
            }

            // Un groupe Transmettre porte « norm » ici et « pass » dans lsct, comme Photoshop.
            const FileBlendMode mode =
                (isEnd || l.blendMode == FileBlendMode::PassThrough) ? FileBlendMode::Normal : l.blendMode;
            fp.write("8BIM", 4);
            fp.write(psdBlendKey(mode), 4);
            const float opacity = isEnd ? 1.0f : std::clamp(l.opacity, 0.0f, 1.0f);
            writeU8(fp, static_cast<std::uint8_t>(opacity * 255.0f + 0.5f));
            writeU8(fp, (isLayer && l.clip) ? 1u : 0u);
            std::uint8_t flags = (isEnd || l.visible) ? 0u : 2u;
            if (isLayer) {
                flags |= l.alphaLock ? 1u : 0u;
            } else {
                flags |= 0x18u;                        // pixels sans effet sur l'apparence
            }
            writeU8(fp, flags);
            writeU8(fp, 0);                            // filler

            writeExtraData(fp, record, width, height);
        }

        // 3b. Channel Image Data (un canal à la fois, par bandes, RLE PackBits)
        std::vector<std::uint8_t> bandRgba;
        std::vector<std::uint8_t> maskScratch;
        for (std::size_t li = 0; li < records.size(); ++li) {
            const Record& record = records[li];
            const PsdLayerExport& l = *record.node;
            const bool hasPixels = record.kind == Record::Kind::Layer && l.readBand != nullptr;
            const int lw = hasPixels ? std::max(0, l.right - l.left) : 0;
            const int lh = hasPixels ? std::max(0, l.bottom - l.top) : 0;

            // Pour chaque canal : -1(A=rgba+3), 0(R=rgba+0), 1(G=rgba+1), 2(B=rgba+2)
            static constexpr int kRgbaOffset[4] = {3, 0, 1, 2};
            for (std::size_t c = 0; c < patchPos[li].size(); ++c) {
                std::uint32_t len = 0;
                FormatStatus st;
                if (c < 4u) {
                    const auto fill = [&](int y, int rows, std::uint8_t* out) {
                        bandRgba.resize(static_cast<std::size_t>(lw) * static_cast<std::size_t>(rows) * 4u);
                        if (!l.readBand(l.top + y, rows, bandRgba.data())) {
                            return false;
                        }
                        const int off = kRgbaOffset[c];
                        for (std::size_t p = 0; p < bandRgba.size() / 4u; ++p) {
                            out[p] = bandRgba[p * 4u + off];
                        }
                        return true;
                    };
                    st = writeChannel(fp, lw, lh, fill, len);
                } else {
                    const Rect r = maskRect(l.mask, width, height);
                    const auto fill = [&](int y, int rows, std::uint8_t* out) {
                        return readMaskRegion(l.mask, r.left, r.top + y, r.width(), rows, out, maskScratch);
                    };
                    st = writeChannel(fp, r.width(), r.height(), fill, len);
                }
                if (!st.ok) {
                    return st;
                }
                writeBe32At(fp, patchPos[li][c], len);
            }
        }

        const std::int64_t layerInfoEnd = fp.tell();
        std::uint32_t layerInfoLen = 0;
        if (!sectionLength(layerInfoLenPos + 4, layerInfoEnd, layerInfoLen) || layerInfoLen == 0xFFFFFFFFu) {
            return fp.ok() ? FormatStatus::fail(FormatError::LimitExceeded, "PSD layers too large")
                           : FormatStatus::fail(FormatError::IoError, "PSD write failed");
        }
        if ((layerInfoLen & 1u) != 0u) {
            writeU8(fp, 0);
            ++layerInfoLen;
        }
        writeBe32At(fp, layerInfoLenPos, layerInfoLen);
        writeBe32(fp, 0);                              // Global layer mask info (0)
    }

    const std::int64_t layerMaskEnd = fp.tell();
    std::uint32_t layerMaskLen = 0;
    if (!sectionLength(layerMaskLenPos + 4, layerMaskEnd, layerMaskLen)) {
        return fp.ok() ? FormatStatus::fail(FormatError::LimitExceeded, "PSD layers too large")
                       : FormatStatus::fail(FormatError::IoError, "PSD write failed");
    }
    writeBe32At(fp, layerMaskLenPos, layerMaskLen);

    // 4. Image Data Section (3 canaux RGB, RLE PackBits, par bandes)
    writeBe16(fp, 1);                                  // RLE
    const std::int64_t compRowLensPos = fp.tell();
    for (int i = 0; i < 3 * height; ++i) writeBe16(fp, 0);

    std::vector<std::uint16_t> compRowLens(static_cast<std::size_t>(3 * height), 0);
    std::vector<std::uint8_t> compBand(static_cast<std::size_t>(width) * static_cast<std::size_t>(kBandRows) * 4u);
    std::vector<std::uint8_t> compPlanar(static_cast<std::size_t>(width));
    std::vector<std::uint8_t> compRle;

    for (int c = 0; c < 3; ++c) {
        for (int y = 0; y < height; y += kBandRows) {
            const int rows = std::min(kBandRows, height - y);
            if (!fp.ok()) {
                return FormatStatus::fail(FormatError::IoError, "PSD write failed");
            }
            if (!composeBand(y, rows, compBand.data())) {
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
                fp.write(compRle.data(), compRle.size());
            }
        }
    }
    const std::int64_t compEnd = fp.tell();
    fp.seek(compRowLensPos);
    for (const std::uint16_t rl : compRowLens) writeBe16(fp, rl);
    fp.seek(compEnd);

    return fp.close() ? FormatStatus{} : FormatStatus::fail(FormatError::IoError, "PSD write failed");
}

} // namespace esquisse::formats
