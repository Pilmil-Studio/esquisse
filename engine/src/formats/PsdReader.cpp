#include "formats/PsdReader.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <vector>

#include "formats/NodeTree.hpp"
#include "formats/Premul.hpp"
#include "tiles/TileConstants.hpp"

namespace esquisse::formats {
namespace {

constexpr std::size_t kMaxPsdLayers = 2048;
constexpr std::uint16_t kMaxPsdChannels = 56;
constexpr std::size_t kMaxPsdNesting = 64;
/// Borne des coordonnées de rectangle, pour que les calculs de position ne débordent pas.
constexpr std::int32_t kMaxPsdCoordinate = 1 << 24;

std::uint16_t readBe16(const std::uint8_t* p) noexcept {
    return static_cast<std::uint16_t>((static_cast<std::uint16_t>(p[0]) << 8) | p[1]);
}

std::uint32_t readBe32(const std::uint8_t* p) noexcept {
    return (static_cast<std::uint32_t>(p[0]) << 24) |
           (static_cast<std::uint32_t>(p[1]) << 16) |
           (static_cast<std::uint32_t>(p[2]) << 8) |
           static_cast<std::uint32_t>(p[3]);
}

std::int16_t readBeS16(const std::uint8_t* p) noexcept {
    return static_cast<std::int16_t>(readBe16(p));
}

std::int32_t readBeS32(const std::uint8_t* p) noexcept {
    return static_cast<std::int32_t>(readBe32(p));
}

void appendUtf8(std::string& out, std::uint32_t cp) {
    if (cp == 0 || cp > 0x10FFFFu) return;
    if (cp <= 0x7Fu) {
        out.push_back(static_cast<char>(cp));
    } else if (cp <= 0x7FFu) {
        out.push_back(static_cast<char>(0xC0u | (cp >> 6)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else if (cp <= 0xFFFFu) {
        out.push_back(static_cast<char>(0xE0u | (cp >> 12)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else {
        out.push_back(static_cast<char>(0xF0u | (cp >> 18)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    }
}

std::string utf16BeToUtf8(const std::uint8_t* data, std::size_t codeUnits) {
    std::string out;
    out.reserve(codeUnits);
    for (std::size_t i = 0; i < codeUnits; ++i) {
        std::uint32_t u = readBe16(data + i * 2u);
        if (u >= 0xD800u && u <= 0xDBFFu && i + 1 < codeUnits) {
            const std::uint32_t lo = readBe16(data + (i + 1) * 2u);
            if (lo >= 0xDC00u && lo <= 0xDFFFu) {
                u = 0x10000u + (((u - 0xD800u) << 10) | (lo - 0xDC00u));
                ++i;
            }
        }
        appendUtf8(out, u);
    }
    return out;
}

struct PsdChannelRef {
    std::int16_t id = 0;
    std::uint32_t length = 0;
    std::uint64_t offset = 0;
};

struct PsdParsedLayer {
    PsdLayerImport meta;
    std::vector<PsdChannelRef> channels;
    bool hasUserMaskChannel = false;    // canal -2
    bool hasVectorMaskChannel = false;  // canal -3
    bool hasMaskData = false;           // section « layer mask data » non vide
    bool maskRelative = false;
    bool maskInverted = false;
    PsdMaskImport mask;                 // rectangle brut, tel que lu
    bool clipping = false;
    bool unknownBlend = false;
    std::string unknownBlendKey;
    std::uint32_t sectionType = 0; // 0=normal, 1/2=dossier ouvert/fermé, 3=fin de groupe
};

void applyBlendKey(PsdParsedLayer& layer, std::string_view key) {
    layer.unknownBlend = !fileBlendModeFromPsdKey(key, layer.meta.blendMode);
    layer.unknownBlendKey = layer.unknownBlend ? std::string(key) : std::string();
}

bool coordinatesInRange(std::int32_t a, std::int32_t b, std::int32_t c, std::int32_t d) noexcept {
    for (const std::int32_t v : {a, b, c, d}) {
        if (v < -kMaxPsdCoordinate || v > kMaxPsdCoordinate) return false;
    }
    return true;
}

/// Lit le début de « layer mask data » : rectangle, couleur par défaut, drapeaux.
FormatStatus readMaskData(ByteSource& src, std::uint32_t length, PsdParsedLayer& layer) {
    std::uint8_t buf[18]{};
    if (length < sizeof(buf) || !src.readExact(buf, sizeof(buf))) {
        return FormatStatus::fail(FormatError::Corrupted, "Masque de calque PSD tronqué");
    }
    PsdMaskImport& mask = layer.mask;
    mask.top = readBeS32(buf + 0);
    mask.left = readBeS32(buf + 4);
    mask.bottom = readBeS32(buf + 8);
    mask.right = readBeS32(buf + 12);
    if (mask.bottom < mask.top || mask.right < mask.left ||
        !coordinatesInRange(mask.left, mask.top, mask.right, mask.bottom)) {
        return FormatStatus::fail(FormatError::Corrupted, "Rectangle de masque PSD invalide");
    }
    if (static_cast<std::int64_t>(mask.right) - mask.left > kMaxImageDimension ||
        static_cast<std::int64_t>(mask.bottom) - mask.top > kMaxImageDimension) {
        return FormatStatus::fail(FormatError::LimitExceeded, "Masque PSD dépasse la dimension maximale");
    }
    const std::uint8_t flags = buf[17];
    layer.maskRelative = (flags & 0x01u) != 0u;
    mask.enabled = (flags & 0x02u) == 0u;
    layer.maskInverted = (flags & 0x04u) != 0u;
    mask.defaultValue = layer.maskInverted ? static_cast<std::uint8_t>(255u - buf[16]) : buf[16];
    layer.hasMaskData = true;
    return FormatStatus::success();
}

struct PsdChannelCursor {
    bool present = false;
    bool isRle = false;
    std::uint64_t dataOffset = 0;
    std::vector<std::uint16_t> rleRowLens;
    std::uint64_t rleCursor = 0;
    int rowIdx = 0;
};

FormatStatus prepareChannelCursor(ByteSource& src, const PsdChannelRef& ref, int width, int height,
                                  PsdChannelCursor& out) {
    out = PsdChannelCursor{};
    if (width <= 0 || height <= 0) {
        return FormatStatus::success();
    }
    if (ref.length < 2u || ref.offset + ref.length > src.size()) {
        return FormatStatus::fail(FormatError::Corrupted, "Données de canal PSD tronquées");
    }
    if (!src.seek(ref.offset)) {
        return FormatStatus::fail(FormatError::IoError, "Positionnement sur canal PSD impossible");
    }
    std::uint8_t compBuf[2]{};
    if (!src.readExact(compBuf, 2)) {
        return FormatStatus::fail(FormatError::Corrupted, "Compression de canal PSD tronquée");
    }
    const std::uint16_t comp = readBe16(compBuf);
    if (comp == 0) {
        const std::uint64_t needed = 2u + static_cast<std::uint64_t>(width) * static_cast<std::uint64_t>(height);
        if (ref.length < needed) {
            return FormatStatus::fail(FormatError::Corrupted, "Canal brut PSD trop court");
        }
        out.present = true;
        out.isRle = false;
        out.dataOffset = ref.offset + 2u;
        return FormatStatus::success();
    }
    if (comp == 1) {
        const std::uint64_t countsBytes = static_cast<std::uint64_t>(height) * 2u;
        if (ref.length < 2u + countsBytes) {
            return FormatStatus::fail(FormatError::Corrupted, "Table RLE PSD tronquée");
        }
        std::vector<std::uint8_t> rawCounts(static_cast<std::size_t>(countsBytes));
        if (!src.readExact(rawCounts.data(), rawCounts.size())) {
            return FormatStatus::fail(FormatError::Corrupted, "Lecture table RLE PSD impossible");
        }
        out.rleRowLens.resize(static_cast<std::size_t>(height));
        std::uint64_t sum = 0;
        for (int y = 0; y < height; ++y) {
            const std::uint16_t rl = readBe16(rawCounts.data() + static_cast<std::size_t>(y) * 2u);
            out.rleRowLens[static_cast<std::size_t>(y)] = rl;
            sum += rl;
        }
        if (2u + countsBytes + sum > ref.length) {
            return FormatStatus::fail(FormatError::Corrupted, "Données RLE PSD dépassent la taille du canal");
        }
        out.present = true;
        out.isRle = true;
        out.dataOffset = ref.offset + 2u + countsBytes;
        out.rleCursor = out.dataOffset;
        out.rowIdx = 0;
        return FormatStatus::success();
    }
    if (comp == 2 || comp == 3) {
        return FormatStatus::fail(FormatError::Unsupported, "Compression ZIP dans PSD non prise en charge");
    }
    return FormatStatus::fail(FormatError::Corrupted, "Méthode de compression PSD inconnue");
}

FormatStatus readPackBitsRow(ByteSource& src, std::uint64_t startOffset, std::uint16_t packedLen,
                             std::uint8_t* out, int width) {
    if (startOffset + packedLen > src.size()) {
        return FormatStatus::fail(FormatError::Corrupted, "Ligne RLE PSD hors fichier");
    }
    if (!src.seek(startOffset)) {
        return FormatStatus::fail(FormatError::IoError, "Positionnement ligne RLE PSD impossible");
    }
    std::vector<std::uint8_t> packed(packedLen);
    if (packedLen > 0 && !src.readExact(packed.data(), packedLen)) {
        return FormatStatus::fail(FormatError::Corrupted, "Lecture ligne RLE PSD impossible");
    }

    std::size_t inPos = 0;
    int outPos = 0;
    while (outPos < width) {
        if (inPos >= packed.size()) {
            return FormatStatus::fail(FormatError::Corrupted, "Ligne RLE PackBits PSD incomplète");
        }
        const auto n = static_cast<std::int8_t>(packed[inPos++]);
        if (n >= 0) {
            const int count = static_cast<int>(n) + 1;
            if (outPos + count > width || inPos + static_cast<std::size_t>(count) > packed.size()) {
                return FormatStatus::fail(FormatError::Corrupted, "Débordement littéral PackBits PSD");
            }
            std::memcpy(out + outPos, packed.data() + inPos, static_cast<std::size_t>(count));
            inPos += static_cast<std::size_t>(count);
            outPos += count;
        } else if (n >= -127) {
            const int count = 1 - static_cast<int>(n);
            if (outPos + count > width || inPos >= packed.size()) {
                return FormatStatus::fail(FormatError::Corrupted, "Débordement répétition PackBits PSD");
            }
            const std::uint8_t val = packed[inPos++];
            std::memset(out + outPos, val, static_cast<std::size_t>(count));
            outPos += count;
        }
        // n == -128 : sans effet
    }
    return FormatStatus::success();
}

FormatStatus readChannelRow(ByteSource& src, PsdChannelCursor& cur, int py, int width,
                            std::uint8_t* out, std::uint8_t fillVal) {
    if (!cur.present) {
        std::memset(out, fillVal, static_cast<std::size_t>(width));
        return FormatStatus::success();
    }
    if (!cur.isRle) {
        const std::uint64_t off = cur.dataOffset + static_cast<std::uint64_t>(py) * static_cast<std::uint64_t>(width);
        if (!src.seek(off) || !src.readExact(out, static_cast<std::size_t>(width))) {
            return FormatStatus::fail(FormatError::Corrupted, "Lecture ligne brute PSD impossible");
        }
        return FormatStatus::success();
    }
    if (py < 0 || static_cast<std::size_t>(py) >= cur.rleRowLens.size()) {
        return FormatStatus::fail(FormatError::Corrupted, "Indice de ligne RLE PSD invalide");
    }
    const std::uint16_t packedLen = cur.rleRowLens[static_cast<std::size_t>(py)];
    FormatStatus st = readPackBitsRow(src, cur.rleCursor, packedLen, out, width);
    cur.rleCursor += packedLen;
    return st;
}

FormatStatus streamChannelsToSink(ByteSource& src, int canvasW, int canvasH,
                                  int offsetX, int offsetY, int layerW, int layerH,
                                  PsdChannelCursor& curR, PsdChannelCursor& curG,
                                  PsdChannelCursor& curB, PsdChannelCursor& curA,
                                  TileSink& sink) {
    if (layerW <= 0 || layerH <= 0) {
        return FormatStatus::success();
    }

    const int tilesX = (canvasW + static_cast<int>(kTileWidth) - 1) / static_cast<int>(kTileWidth);
    std::vector<std::uint8_t> rowR(static_cast<std::size_t>(layerW));
    std::vector<std::uint8_t> rowG(static_cast<std::size_t>(layerW));
    std::vector<std::uint8_t> rowB(static_cast<std::size_t>(layerW));
    std::vector<std::uint8_t> rowA(static_cast<std::size_t>(layerW));
    std::vector<std::uint8_t> tileRowBuf(static_cast<std::size_t>(tilesX) * kTileBytes, 0);
    std::vector<bool> tileTouched(static_cast<std::size_t>(tilesX), false);
    int currentTy = -1;

    auto flushCurrentTy = [&]() {
        if (currentTy < 0) return;
        for (int tx = 0; tx < tilesX; ++tx) {
            if (tileTouched[static_cast<std::size_t>(tx)]) {
                sink.writeTile(tx, currentTy, tileRowBuf.data() + static_cast<std::size_t>(tx) * kTileBytes);
            }
        }
        std::fill(tileRowBuf.begin(), tileRowBuf.end(), std::uint8_t{0});
        std::fill(tileTouched.begin(), tileTouched.end(), false);
    };

    for (int py = 0; py < layerH; ++py) {
        FormatStatus st = readChannelRow(src, curR, py, layerW, rowR.data(), 0);
        if (!st.ok) return st;
        st = readChannelRow(src, curG, py, layerW, rowG.data(), 0);
        if (!st.ok) return st;
        st = readChannelRow(src, curB, py, layerW, rowB.data(), 0);
        if (!st.ok) return st;
        st = readChannelRow(src, curA, py, layerW, rowA.data(), 255);
        if (!st.ok) return st;

        const int cy = offsetY + py;
        if (cy < 0 || cy >= canvasH) {
            continue;
        }
        const int ty = cy / static_cast<int>(kTileHeight);
        const int inTileY = cy % static_cast<int>(kTileHeight);
        if (ty != currentTy) {
            flushCurrentTy();
            currentTy = ty;
        }

        const int pxStart = std::max(0, -offsetX);
        const int pxEnd = std::min(layerW, canvasW - offsetX);
        for (int px = pxStart; px < pxEnd; ++px) {
            const int cx = offsetX + px;
            const int tx = cx / static_cast<int>(kTileWidth);
            const int inTileX = cx % static_cast<int>(kTileWidth);
            const std::uint8_t straight[4] = {
                rowR[static_cast<std::size_t>(px)],
                rowG[static_cast<std::size_t>(px)],
                rowB[static_cast<std::size_t>(px)],
                rowA[static_cast<std::size_t>(px)]
            };
            std::uint8_t* dst = tileRowBuf.data() +
                static_cast<std::size_t>(tx) * kTileBytes +
                (static_cast<std::size_t>(inTileY) * kTileWidth + static_cast<std::size_t>(inTileX)) * 4u;
            straightToPremul(straight, dst);
            tileTouched[static_cast<std::size_t>(tx)] = true;
        }
    }

    flushCurrentTy();
    return FormatStatus::success();
}

FormatStatus importCompositeImage(ByteSource& src, std::uint64_t imageDataOffset,
                                  int width, int height, std::uint16_t channels,
                                  PsdLayerReceiver& receiver, FormatStatus& result) {
    if (imageDataOffset + 2u > src.size()) {
        return FormatStatus::fail(FormatError::Corrupted, "Section image composite PSD tronquée");
    }
    if (!src.seek(imageDataOffset)) {
        return FormatStatus::fail(FormatError::IoError, "Positionnement image composite PSD impossible");
    }
    std::uint8_t compBuf[2]{};
    if (!src.readExact(compBuf, 2)) {
        return FormatStatus::fail(FormatError::Corrupted, "En-tête image composite PSD tronqué");
    }
    const std::uint16_t comp = readBe16(compBuf);

    PsdChannelCursor cursors[4]{};
    if (comp == 0) {
        const std::uint64_t planeSize = static_cast<std::uint64_t>(width) * static_cast<std::uint64_t>(height);
        const std::uint64_t needed = 2u + planeSize * channels;
        if (imageDataOffset + needed > src.size()) {
            return FormatStatus::fail(FormatError::Corrupted, "Données image composite brute PSD tronquées");
        }
        const int useChans = std::min<int>(channels, 4);
        for (int c = 0; c < useChans; ++c) {
            cursors[c].present = true;
            cursors[c].isRle = false;
            cursors[c].dataOffset = imageDataOffset + 2u + static_cast<std::uint64_t>(c) * planeSize;
        }
    } else if (comp == 1) {
        const std::uint64_t totalRows = static_cast<std::uint64_t>(channels) * static_cast<std::uint64_t>(height);
        const std::uint64_t tableBytes = totalRows * 2u;
        if (imageDataOffset + 2u + tableBytes > src.size()) {
            return FormatStatus::fail(FormatError::Corrupted, "Table RLE composite PSD tronquée");
        }
        std::vector<std::uint8_t> rawCounts(static_cast<std::size_t>(tableBytes));
        if (!src.readExact(rawCounts.data(), rawCounts.size())) {
            return FormatStatus::fail(FormatError::Corrupted, "Lecture table RLE composite PSD impossible");
        }
        std::uint64_t offset = imageDataOffset + 2u + tableBytes;
        for (int c = 0; c < channels; ++c) {
            std::uint64_t chanBytes = 0;
            if (c < 4) {
                cursors[c].present = true;
                cursors[c].isRle = true;
                cursors[c].rleCursor = offset;
                cursors[c].rleRowLens.resize(static_cast<std::size_t>(height));
            }
            for (int y = 0; y < height; ++y) {
                const std::size_t idx = (static_cast<std::size_t>(c) * static_cast<std::size_t>(height) +
                                         static_cast<std::size_t>(y)) * 2u;
                const std::uint16_t rl = readBe16(rawCounts.data() + idx);
                if (c < 4) {
                    cursors[c].rleRowLens[static_cast<std::size_t>(y)] = rl;
                }
                chanBytes += rl;
            }
            offset += chanBytes;
        }
        if (offset > src.size()) {
            return FormatStatus::fail(FormatError::Corrupted, "Données RLE composite PSD hors fichier");
        }
    } else if (comp == 2 || comp == 3) {
        return FormatStatus::fail(FormatError::Unsupported, "Compression ZIP composite PSD non prise en charge");
    } else {
        return FormatStatus::fail(FormatError::Corrupted, "Compression composite PSD inconnue");
    }

    PsdLayerImport meta;
    meta.name = "Composite";
    meta.left = 0;
    meta.top = 0;
    meta.right = width;
    meta.bottom = height;
    meta.opacity = 1.0f;
    meta.visible = true;
    meta.blendMode = FileBlendMode::Normal;

    TileSink* sink = receiver.beginLayer(meta);
    if (sink) {
        FormatStatus st = streamChannelsToSink(src, width, height, 0, 0, width, height,
                                               cursors[0], cursors[1], cursors[2], cursors[3], *sink);
        if (!st.ok) return st;
        receiver.endLayer(meta, sink);
    }
    return result;
}

/// Arbre des groupes, enfants de bas en haut.
struct PsdNode {
    int layer = -1;             // enregistrement (en-tête pour un groupe)
    bool isGroup = false;
    std::vector<PsdNode> children;
};

/// Reconstruit l'arbre : en remontant le fichier, `lsct` 3 ouvre un groupe et 1/2 le ferme.
/// Une structure déséquilibrée perd le groupe fautif, jamais de calque.
FormatStatus buildPsdTree(const std::vector<PsdParsedLayer>& layers, std::vector<PsdNode>& roots,
                          FormatStatus& result) {
    std::vector<std::vector<PsdNode>> open(1);
    bool unbalanced = false;
    for (std::size_t i = 0; i < layers.size(); ++i) {
        const std::uint32_t type = layers[i].sectionType;
        if (type == 3u) {
            if (open.size() > kMaxPsdNesting) {
                return FormatStatus::fail(FormatError::LimitExceeded, "Groupes PSD trop imbriqués");
            }
            open.emplace_back();
        } else if (type == 1u || type == 2u) {
            if (open.size() == 1u) {
                unbalanced = true;
                continue;
            }
            PsdNode group;
            group.layer = static_cast<int>(i);
            group.isGroup = true;
            group.children = std::move(open.back());
            open.pop_back();
            open.back().push_back(std::move(group));
        } else {
            PsdNode leaf;
            leaf.layer = static_cast<int>(i);
            open.back().push_back(std::move(leaf));
        }
    }
    while (open.size() > 1u) {
        unbalanced = true;
        std::vector<PsdNode> orphans = std::move(open.back());
        open.pop_back();
        for (auto& node : orphans) {
            open.back().push_back(std::move(node));
        }
    }
    if (unbalanced) {
        result.addWarning("Structure de groupes PSD incohérente : calques remontés d'un niveau");
    }
    roots = std::move(open.front());
    return FormatStatus::success();
}

/// Lit le canal -2 et transmet les tuiles de masque différentes de la couleur par défaut.
FormatStatus streamMaskToSink(ByteSource& src, const PsdChannelRef& ref, const PsdMaskImport& mask,
                              bool inverted, int canvasW, int canvasH, MaskSink& sink) {
    const int mw = mask.right - mask.left;
    const int mh = mask.bottom - mask.top;
    if (mw <= 0 || mh <= 0) {
        return FormatStatus::success();
    }
    PsdChannelCursor cursor;
    FormatStatus st = prepareChannelCursor(src, ref, mw, mh, cursor);
    if (!st.ok) return st;

    constexpr int kSide = static_cast<int>(kTileWidth);
    const int tilesX = (canvasW + kSide - 1) / kSide;
    std::vector<std::uint8_t> row(static_cast<std::size_t>(mw));
    std::vector<std::uint8_t> tiles(static_cast<std::size_t>(tilesX) * kTilePixels, mask.defaultValue);
    int currentTy = -1;

    auto flush = [&]() {
        if (currentTy < 0) return;
        for (int tx = 0; tx < tilesX; ++tx) {
            const std::uint8_t* tile = tiles.data() + static_cast<std::size_t>(tx) * kTilePixels;
            if (std::any_of(tile, tile + kTilePixels, [&](std::uint8_t v) { return v != mask.defaultValue; })) {
                sink.writeMaskTile(tx, currentTy, tile);
            }
        }
        std::fill(tiles.begin(), tiles.end(), mask.defaultValue);
    };

    const int x0 = std::max(0, mask.left);
    const int x1 = std::min(canvasW, mask.right);
    for (int py = 0; py < mh; ++py) {
        st = readChannelRow(src, cursor, py, mw, row.data(), mask.defaultValue);
        if (!st.ok) return st;
        const int cy = mask.top + py;
        if (cy < 0 || cy >= canvasH) {
            continue;
        }
        if (cy / kSide != currentTy) {
            flush();
            currentTy = cy / kSide;
        }
        for (int cx = x0; cx < x1; ++cx) {
            const std::uint8_t v = row[static_cast<std::size_t>(cx - mask.left)];
            tiles[static_cast<std::size_t>(cx / kSide) * kTilePixels +
                  static_cast<std::size_t>(cy % kSide) * kTileWidth + static_cast<std::size_t>(cx % kSide)] =
                inverted ? static_cast<std::uint8_t>(255u - v) : v;
        }
    }
    flush();
    return FormatStatus::success();
}

/// Valeurs reportées par les groupes aplatis.
struct PsdInherited {
    float opacity = 1.0f;
    bool visible = true;
};

/// Transmet l'arbre au récepteur, de bas en haut. La récursion est bornée par kMaxPsdNesting.
struct PsdEmitter {
    ByteSource& source;
    PsdLayerReceiver& receiver;
    FormatStatus& result;
    const std::vector<PsdParsedLayer>& layers;
    int canvasW;
    int canvasH;
    int maxDepth;
    bool depthWarned = false;

    FormatStatus emit(const std::vector<PsdNode>& siblings, const PsdInherited& inherited, int depth) {
        for (const PsdNode& node : siblings) {
            const FormatStatus st = node.isGroup ? emitGroup(node, inherited, depth)
                                                 : emitLayer(layers[static_cast<std::size_t>(node.layer)], inherited);
            if (!st.ok) return st;
        }
        return FormatStatus::success();
    }

    void warnUnknownBlend(const PsdParsedLayer& layer) {
        if (layer.unknownBlend) {
            result.addWarning("Mode de fusion PSD inconnu '" + layer.unknownBlendKey +
                              "' sur '" + layer.meta.name + "', repli sur Normal");
        }
    }

    void warnIgnoredMask(const PsdParsedLayer& layer) {
        result.addWarning("Masque de calque PSD ignoré sur '" + layer.meta.name + "'");
    }

    FormatStatus emitMask(const PsdParsedLayer& layer) {
        if (layer.hasVectorMaskChannel) {
            result.addWarning("Masque vectoriel PSD ignoré sur '" + layer.meta.name + "'");
        }
        if (!layer.hasUserMaskChannel || !layer.hasMaskData) {
            // Canal sans description, ou description sans canal : rien d'exploitable.
            if (layer.hasUserMaskChannel || (layer.hasMaskData && !layer.hasVectorMaskChannel)) {
                warnIgnoredMask(layer);
            }
            return FormatStatus::success();
        }
        PsdMaskImport mask = layer.mask;
        if (layer.maskRelative) {
            mask.left += layer.meta.left;
            mask.right += layer.meta.left;
            mask.top += layer.meta.top;
            mask.bottom += layer.meta.top;
        }
        MaskSink* sink = receiver.beginMask(mask);
        if (!sink) {
            warnIgnoredMask(layer);
            return FormatStatus::success();
        }
        for (const auto& ch : layer.channels) {
            if (ch.id == -2) {
                return streamMaskToSink(source, ch, mask, layer.maskInverted, canvasW, canvasH, *sink);
            }
        }
        return FormatStatus::success();
    }

    FormatStatus emitGroup(const PsdNode& node, PsdInherited inherited, int depth) {
        const PsdParsedLayer& header = layers[static_cast<std::size_t>(node.layer)];
        warnUnknownBlend(header);
        if (depth < maxDepth) {
            PsdGroupImport meta;
            meta.name = header.meta.name;
            meta.opacity = header.meta.opacity;
            meta.visible = header.meta.visible;
            meta.blendMode = header.meta.blendMode;
            meta.collapsed = header.sectionType == 2u;
            receiver.beginGroup(meta);
            FormatStatus st = emitMask(header);
            if (!st.ok) return st;
            st = emit(node.children, inherited, depth + 1);
            if (!st.ok) return st;
            receiver.endGroup();
            return st;
        }
        if (maxDepth > 0 && !depthWarned) {
            result.addWarning("Groupes aplatis au-delà de " + std::to_string(maxDepth) + " niveaux");
            depthWarned = true;
        }
        if (header.meta.blendMode != FileBlendMode::Normal &&
            header.meta.blendMode != FileBlendMode::PassThrough) {
            result.addWarning("Groupe PSD aplati ('" + header.meta.name + "') : mode de fusion de groupe ignoré");
        }
        if (header.hasUserMaskChannel || header.hasVectorMaskChannel || header.hasMaskData) {
            warnIgnoredMask(header);
        }
        inherited.opacity *= header.meta.opacity;
        inherited.visible = inherited.visible && header.meta.visible;
        return emit(node.children, inherited, depth);
    }

    FormatStatus emitLayer(const PsdParsedLayer& layer, const PsdInherited& inherited) {
        PsdLayerImport meta = layer.meta;
        meta.opacity *= inherited.opacity;
        meta.visible = meta.visible && inherited.visible;
        if (meta.blendMode == FileBlendMode::PassThrough) {
            meta.blendMode = FileBlendMode::Normal;
        }
        if (layer.clipping) {
            result.addWarning("Masque d'écrêtage PSD ignoré sur '" + meta.name + "'");
        }
        warnUnknownBlend(layer);

        TileSink* sink = receiver.beginLayer(meta);
        if (!sink) {
            return FormatStatus::success();
        }

        const int lw = meta.right - meta.left;
        const int lh = meta.bottom - meta.top;
        if (lw > 0 && lh > 0) {
            PsdChannelCursor curR{}, curG{}, curB{}, curA{};
            for (const auto& ch : layer.channels) {
                PsdChannelCursor* target = nullptr;
                if (ch.id == 0) target = &curR;
                else if (ch.id == 1) target = &curG;
                else if (ch.id == 2) target = &curB;
                else if (ch.id == -1) target = &curA;
                if (target) {
                    FormatStatus st = prepareChannelCursor(source, ch, lw, lh, *target);
                    if (!st.ok) return st;
                }
            }

            FormatStatus st = streamChannelsToSink(source, canvasW, canvasH, meta.left, meta.top, lw, lh,
                                                   curR, curG, curB, curA, *sink);
            if (!st.ok) return st;
        }

        const FormatStatus st = emitMask(layer);
        if (!st.ok) return st;
        receiver.endLayer(meta, sink);
        return FormatStatus::success();
    }
};

} // namespace

FormatStatus importPsd(ByteSource& source, PsdLayerReceiver& receiver) {
    if (source.size() < 26u) {
        return FormatStatus::fail(FormatError::Corrupted, "Fichier PSD trop petit");
    }
    if (!source.seek(0)) {
        return FormatStatus::fail(FormatError::IoError, "Lecture en-tête PSD impossible");
    }

    std::uint8_t hdr[26]{};
    if (!source.readExact(hdr, sizeof(hdr))) {
        return FormatStatus::fail(FormatError::Corrupted, "En-tête PSD tronqué");
    }
    if (std::memcmp(hdr, "8BPS", 4) != 0) {
        return FormatStatus::fail(FormatError::Corrupted, "Signature PSD invalide (8BPS attendu)");
    }

    const std::uint16_t version = readBe16(hdr + 4);
    if (version == 2) {
        return FormatStatus::fail(FormatError::Unsupported, "Format PSB (Large Document) non pris en charge");
    }
    if (version != 1) {
        return FormatStatus::fail(FormatError::Unsupported, "Version PSD non prise en charge");
    }

    const std::uint16_t channels = readBe16(hdr + 12);
    const std::uint32_t height = readBe32(hdr + 14);
    const std::uint32_t width = readBe32(hdr + 18);
    const std::uint16_t depth = readBe16(hdr + 22);
    const std::uint16_t colorMode = readBe16(hdr + 24);

    if (width == 0 || height == 0 || width > kMaxImageDimension || height > kMaxImageDimension) {
        return FormatStatus::fail(FormatError::LimitExceeded, "Dimensions PSD hors limites");
    }
    if (depth != 8) {
        if (depth == 16 || depth == 32) {
            return FormatStatus::fail(FormatError::Unsupported,
                                      "Profondeur " + std::to_string(depth) + " bits PSD non prise en charge");
        }
        return FormatStatus::fail(FormatError::Unsupported, "Profondeur de bits PSD non prise en charge");
    }
    if (colorMode != 3) {
        const char* modeName = "inconnu";
        switch (colorMode) {
        case 0: modeName = "Bitmap"; break;
        case 1: modeName = "Niveaux de gris"; break;
        case 2: modeName = "Couleurs indexées"; break;
        case 4: modeName = "CMYK"; break;
        case 7: modeName = "Multicanal"; break;
        case 8: modeName = "Bichromie"; break;
        case 9: modeName = "Lab"; break;
        default: break;
        }
        return FormatStatus::fail(FormatError::Unsupported,
                                  std::string("Mode colorimétrique PSD ") + modeName + " non pris en charge");
    }
    if (channels < 3 || channels > kMaxPsdChannels) {
        return FormatStatus::fail(FormatError::Corrupted, "Nombre de canaux PSD invalide");
    }

    // Section 2 : Color Mode Data
    std::uint8_t lenBuf[4]{};
    if (!source.readExact(lenBuf, 4)) {
        return FormatStatus::fail(FormatError::Corrupted, "Section Color Mode Data PSD tronquée");
    }
    const std::uint32_t colorDataLen = readBe32(lenBuf);
    if (source.tell() + colorDataLen > source.size() || !source.seek(source.tell() + colorDataLen)) {
        return FormatStatus::fail(FormatError::Corrupted, "Section Color Mode Data PSD hors limites");
    }

    // Section 3 : Image Resources
    if (!source.readExact(lenBuf, 4)) {
        return FormatStatus::fail(FormatError::Corrupted, "Section Image Resources PSD tronquée");
    }
    const std::uint32_t resLen = readBe32(lenBuf);
    if (source.tell() + resLen > source.size() || !source.seek(source.tell() + resLen)) {
        return FormatStatus::fail(FormatError::Corrupted, "Section Image Resources PSD hors limites");
    }

    // Section 4 : Layer and Mask Information
    if (!source.readExact(lenBuf, 4)) {
        return FormatStatus::fail(FormatError::Corrupted, "Section calques PSD tronquée");
    }
    const std::uint32_t layerMaskLen = readBe32(lenBuf);
    const std::uint64_t layerMaskStart = source.tell();
    if (layerMaskStart + layerMaskLen > source.size()) {
        return FormatStatus::fail(FormatError::Corrupted, "Section calques PSD hors limites");
    }
    const std::uint64_t imageDataOffset = layerMaskStart + layerMaskLen;

    FormatStatus result = FormatStatus::success();
    receiver.onCanvasSize(static_cast<int>(width), static_cast<int>(height));

    if (layerMaskLen == 0) {
        return importCompositeImage(source, imageDataOffset,
                                    static_cast<int>(width), static_cast<int>(height),
                                    channels, receiver, result);
    }

    if (layerMaskLen < 4u || !source.readExact(lenBuf, 4)) {
        return FormatStatus::fail(FormatError::Corrupted, "En-tête Layer Info PSD tronqué");
    }
    const std::uint32_t layerInfoLen = readBe32(lenBuf);
    const std::uint64_t layerInfoStart = source.tell();
    if (layerInfoLen == 0) {
        return importCompositeImage(source, imageDataOffset,
                                    static_cast<int>(width), static_cast<int>(height),
                                    channels, receiver, result);
    }
    if (layerInfoLen < 2u || layerInfoStart + layerInfoLen > imageDataOffset) {
        return FormatStatus::fail(FormatError::Corrupted, "Taille Layer Info PSD hors limites");
    }
    const std::uint64_t layerInfoEnd = layerInfoStart + layerInfoLen;

    std::uint8_t countBuf[2]{};
    if (!source.readExact(countBuf, 2)) {
        return FormatStatus::fail(FormatError::Corrupted, "Nombre de calques PSD tronqué");
    }
    const std::int16_t rawLayerCount = readBeS16(countBuf);
    const int absLayerCount = rawLayerCount < 0 ? -static_cast<int>(rawLayerCount) : static_cast<int>(rawLayerCount);
    if (absLayerCount == 0) {
        return importCompositeImage(source, imageDataOffset,
                                    static_cast<int>(width), static_cast<int>(height),
                                    channels, receiver, result);
    }
    if (static_cast<std::size_t>(absLayerCount) > kMaxPsdLayers) {
        return FormatStatus::fail(FormatError::LimitExceeded, "Nombre de calques PSD excessif");
    }

    std::vector<PsdParsedLayer> layers(static_cast<std::size_t>(absLayerCount));

    for (int i = 0; i < absLayerCount; ++i) {
        if (source.tell() + 18u > layerInfoEnd) {
            return FormatStatus::fail(FormatError::Corrupted, "Enregistrement de calque PSD tronqué");
        }
        std::uint8_t rectBuf[18]{};
        if (!source.readExact(rectBuf, sizeof(rectBuf))) {
            return FormatStatus::fail(FormatError::Corrupted, "Lecture géométrie calque PSD impossible");
        }
        PsdParsedLayer& layer = layers[static_cast<std::size_t>(i)];
        layer.meta.top = readBeS32(rectBuf + 0);
        layer.meta.left = readBeS32(rectBuf + 4);
        layer.meta.bottom = readBeS32(rectBuf + 8);
        layer.meta.right = readBeS32(rectBuf + 12);
        const std::uint16_t numChans = readBe16(rectBuf + 16);

        if (layer.meta.bottom < layer.meta.top || layer.meta.right < layer.meta.left) {
            return FormatStatus::fail(FormatError::Corrupted, "Rectangle de calque PSD inversé");
        }
        const std::int64_t lw = static_cast<std::int64_t>(layer.meta.right) - layer.meta.left;
        const std::int64_t lh = static_cast<std::int64_t>(layer.meta.bottom) - layer.meta.top;
        if (lw > kMaxImageDimension || lh > kMaxImageDimension) {
            return FormatStatus::fail(FormatError::LimitExceeded, "Calque PSD dépasse la dimension maximale");
        }
        if (!coordinatesInRange(layer.meta.left, layer.meta.top, layer.meta.right, layer.meta.bottom)) {
            return FormatStatus::fail(FormatError::Corrupted, "Position de calque PSD hors limites");
        }
        if (numChans > kMaxPsdChannels ||
            source.tell() + static_cast<std::uint64_t>(numChans) * 6u + 16u > layerInfoEnd) {
            return FormatStatus::fail(FormatError::Corrupted, "Table des canaux PSD hors limites");
        }

        layer.channels.resize(numChans);
        for (std::uint16_t c = 0; c < numChans; ++c) {
            std::uint8_t cb[6]{};
            if (!source.readExact(cb, sizeof(cb))) {
                return FormatStatus::fail(FormatError::Corrupted, "Descripteur canal PSD tronqué");
            }
            layer.channels[c].id = readBeS16(cb + 0);
            layer.channels[c].length = readBe32(cb + 2);
            if (layer.channels[c].id == -2) {
                layer.hasUserMaskChannel = true;
            } else if (layer.channels[c].id == -3) {
                layer.hasVectorMaskChannel = true;
            }
        }

        std::uint8_t props[16]{};
        if (!source.readExact(props, sizeof(props))) {
            return FormatStatus::fail(FormatError::Corrupted, "Propriétés de calque PSD tronquées");
        }
        if (std::memcmp(props, "8BIM", 4) != 0) {
            return FormatStatus::fail(FormatError::Corrupted, "Signature 8BIM de calque PSD absente");
        }
        const std::string_view blendKey(reinterpret_cast<const char*>(props + 4), 4);
        applyBlendKey(layer, blendKey);

        layer.meta.opacity = static_cast<float>(props[8]) / 255.0f;
        layer.clipping = (props[9] != 0);
        const std::uint8_t flags = props[10];
        layer.meta.visible = ((flags & 0x02u) == 0u);
        const std::uint32_t extraLen = readBe32(props + 12);

        const std::uint64_t extraStart = source.tell();
        if (extraStart + extraLen > layerInfoEnd) {
            return FormatStatus::fail(FormatError::Corrupted, "Données supplémentaires de calque PSD hors limites");
        }
        const std::uint64_t extraEnd = extraStart + extraLen;

        if (extraLen >= 4u) {
            // 1. Layer mask data
            if (!source.readExact(lenBuf, 4)) {
                return FormatStatus::fail(FormatError::Corrupted, "Masque de calque PSD tronqué");
            }
            const std::uint32_t maskLen = readBe32(lenBuf);
            const std::uint64_t maskEnd = source.tell() + maskLen;
            if (maskEnd > extraEnd) {
                return FormatStatus::fail(FormatError::Corrupted, "Masque de calque PSD hors limites");
            }
            if (maskLen > 0) {
                const FormatStatus st = readMaskData(source, maskLen, layer);
                if (!st.ok) return st;
                if (!source.seek(maskEnd)) {
                    return FormatStatus::fail(FormatError::IoError, "Positionnement masque PSD impossible");
                }
            }

            // 2. Blending ranges
            if (source.tell() + 4u <= extraEnd) {
                if (!source.readExact(lenBuf, 4)) {
                    return FormatStatus::fail(FormatError::Corrupted, "Plages de fusion PSD tronquées");
                }
                const std::uint32_t rangesLen = readBe32(lenBuf);
                if (source.tell() + rangesLen > extraEnd || !source.seek(source.tell() + rangesLen)) {
                    return FormatStatus::fail(FormatError::Corrupted, "Plages de fusion PSD hors limites");
                }
            }

            // 3. Nom Pascal aligné sur 4 octets
            if (source.tell() < extraEnd) {
                std::uint8_t nameLen = 0;
                if (!source.readExact(&nameLen, 1)) {
                    return FormatStatus::fail(FormatError::Corrupted, "Nom de calque PSD tronqué");
                }
                if (source.tell() + nameLen > extraEnd) {
                    return FormatStatus::fail(FormatError::Corrupted, "Nom de calque PSD hors limites");
                }
                if (nameLen > 0) {
                    layer.meta.name.resize(nameLen);
                    if (!source.readExact(&layer.meta.name[0], nameLen)) {
                        return FormatStatus::fail(FormatError::Corrupted, "Lecture nom de calque PSD impossible");
                    }
                }
                const std::uint32_t totalName = 1u + static_cast<std::uint32_t>(nameLen);
                const std::uint32_t pad = (4u - (totalName % 4u)) % 4u;
                if (source.tell() + pad > extraEnd || !source.seek(source.tell() + pad)) {
                    return FormatStatus::fail(FormatError::Corrupted, "Alignement nom de calque PSD invalide");
                }
            }

            // 4. Blocs Additional Layer Information ("luni", "lsct", etc.)
            while (source.tell() + 12u <= extraEnd) {
                std::uint8_t blk[12]{};
                if (!source.readExact(blk, sizeof(blk))) {
                    return FormatStatus::fail(FormatError::Corrupted, "Bloc additionnel PSD tronqué");
                }
                if (std::memcmp(blk, "8BIM", 4) != 0 && std::memcmp(blk, "8B64", 4) != 0) {
                    break;
                }
                const std::string_view key(reinterpret_cast<const char*>(blk + 4), 4);
                const std::uint32_t blkLen = readBe32(blk + 8);
                const std::uint64_t blkDataStart = source.tell();
                if (blkDataStart + blkLen > extraEnd) {
                    return FormatStatus::fail(FormatError::Corrupted, "Taille bloc additionnel PSD hors limites");
                }

                if (key == "luni" && blkLen >= 4u) {
                    std::uint8_t ccBuf[4]{};
                    if (source.readExact(ccBuf, 4)) {
                        const std::uint32_t chars = readBe32(ccBuf);
                        if (chars <= 4096u && 4u + static_cast<std::uint64_t>(chars) * 2u <= blkLen) {
                            std::vector<std::uint8_t> u16(static_cast<std::size_t>(chars) * 2u);
                            if (chars == 0 || source.readExact(u16.data(), u16.size())) {
                                layer.meta.name = utf16BeToUtf8(u16.data(), chars);
                            }
                        }
                    }
                } else if (key == "lsct" || key == "lsdk") {
                    std::uint8_t stBuf[12]{};
                    const std::size_t wanted = blkLen >= 12u ? 12u : 4u;
                    if (blkLen < 4u || !source.readExact(stBuf, wanted)) {
                        return FormatStatus::fail(FormatError::Corrupted, "Bloc lsct PSD tronqué");
                    }
                    layer.sectionType = readBe32(stBuf);
                    // Une clé de mode signée 8BIM prime sur celle de l'enregistrement.
                    if (wanted == 12u && std::memcmp(stBuf + 4, "8BIM", 4) == 0) {
                        applyBlendKey(layer, std::string_view(reinterpret_cast<const char*>(stBuf + 8), 4));
                    }
                }

                const std::uint64_t aligned2 = blkDataStart + ((static_cast<std::uint64_t>(blkLen) + 1u) & ~1ull);
                const std::uint64_t aligned4 = blkDataStart + ((static_cast<std::uint64_t>(blkLen) + 3u) & ~3ull);
                std::uint64_t nextPos = std::min(aligned2, extraEnd);
                if (aligned2 != aligned4 && aligned4 <= extraEnd && aligned2 + 4u <= extraEnd) {
                    std::uint8_t probe[4]{};
                    if (source.seek(aligned2) && source.readExact(probe, 4) &&
                        std::memcmp(probe, "8BIM", 4) != 0 && std::memcmp(probe, "8B64", 4) != 0) {
                        nextPos = aligned4;
                    }
                }
                if (!source.seek(nextPos)) {
                    return FormatStatus::fail(FormatError::IoError, "Positionnement bloc additionnel PSD impossible");
                }
            }
        }

        if (!source.seek(extraEnd)) {
            return FormatStatus::fail(FormatError::IoError, "Positionnement fin d'extra PSD impossible");
        }
    }

    // Calcule les décalages de chaque canal dans le flux Channel Image Data
    std::uint64_t channelDataOffset = source.tell();
    for (auto& layer : layers) {
        for (auto& ch : layer.channels) {
            ch.offset = channelDataOffset;
            if (channelDataOffset + ch.length > layerInfoEnd) {
                return FormatStatus::fail(FormatError::Corrupted, "Données de canaux PSD hors limites");
            }
            channelDataOffset += ch.length;
        }
    }

    std::vector<PsdNode> roots;
    const FormatStatus treeStatus = buildPsdTree(layers, roots, result);
    if (!treeStatus.ok) return treeStatus;

    PsdEmitter emitter{source, receiver, result, layers,
                       static_cast<int>(width), static_cast<int>(height),
                       std::clamp(receiver.maxGroupDepth(), 0, kMaxFileGroupDepth)};
    const FormatStatus emitStatus = emitter.emit(roots, PsdInherited{}, 0);
    if (!emitStatus.ok) return emitStatus;

    return result;
}

} // namespace esquisse::formats
