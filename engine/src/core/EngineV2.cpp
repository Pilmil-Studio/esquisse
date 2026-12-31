#include "core/Engine.hpp"
#include "core/LiquifyKernel.hpp"
#include "selection/FlatIndexAsset.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <dirent.h>
#include <errno.h>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <sys/stat.h>
#include <unistd.h>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "doc/checkpointer.hpp"
#include "doc/posix_io.hpp"
#include "core/HistoryPreview.hpp"
#include "core/TextRasterizer.hpp"
#include "formats/FormatTypes.hpp"
#include "formats/GifWriter.hpp"
#include "formats/JpegWriter.hpp"
#include "formats/OraCodec.hpp"
#include "formats/PngCodec.hpp"
#include "formats/Premul.hpp"
#include "formats/PsdReader.hpp"
#include "formats/PsdWriter.hpp"
#include "lz4/lz4.h"
#include "render_cpu/CpuRenderBackend.hpp"
#include "render_cpu/PixelMath.hpp"
#include "tiles/CompressedArena.hpp"
#include "tiles/TileConstants.hpp"

namespace esquisse {

namespace {

constexpr int kTileSize = static_cast<int>(kTileWidth);
constexpr const char* kJournalFileName = "journal.bin";
constexpr std::uint32_t kMaxTimelapseBudgetBytes = 8u * 1024u * 1024u;
constexpr std::uint32_t kMinTempBudgetBytes = 2u * 1024u * 1024u;

bool ensureDirRecursiveLocal(const std::string& path) {
    if (path.empty()) {
        return false;
    }
    std::string cur;
    cur.reserve(path.size());
    for (std::size_t i = 0; i < path.size(); ++i) {
        cur.push_back(path[i]);
        if (path[i] == '/' || i + 1 == path.size()) {
            if (cur == "/") {
                continue;
            }
            if (::mkdir(cur.c_str(), 0755) != 0 && errno != EEXIST) {
                return false;
            }
        }
    }
    struct stat st {};
    return ::stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

void removeDirectoryRecursive(const std::string& path) {
    if (path.empty()) {
        return;
    }
    DIR* dir = ::opendir(path.c_str());
    if (dir == nullptr) {
        ::unlink(path.c_str());
        return;
    }
    struct dirent* ent = nullptr;
    while ((ent = ::readdir(dir)) != nullptr) {
        if (std::strcmp(ent->d_name, ".") == 0 || std::strcmp(ent->d_name, "..") == 0) {
            continue;
        }
        const std::string child = detail::joinPath(path, ent->d_name);
        struct stat st {};
        if (::lstat(child.c_str(), &st) == 0 && S_ISDIR(st.st_mode)) {
            removeDirectoryRecursive(child);
        } else {
            ::unlink(child.c_str());
        }
    }
    ::closedir(dir);
    ::rmdir(path.c_str());
}

struct TempDirGuard {
    std::string path;
    bool active = false;

    ~TempDirGuard() {
        cleanup();
    }

    bool create(const std::string& parentDir, const char* prefix) {
        cleanup();
        for (int attempt = 0; attempt < 64; ++attempt) {
            const std::string candidate = detail::joinPath(
                parentDir, std::string(prefix) + std::to_string(attempt));
            if (::mkdir(candidate.c_str(), 0755) == 0) {
                path = candidate;
                active = true;
                return true;
            }
            if (errno != EEXIST) {
                return false;
            }
        }
        return false;
    }

    void cleanup() {
        if (active && !path.empty()) {
            removeDirectoryRecursive(path);
            path.clear();
            active = false;
        }
    }
};

BlendMode toBlendModeLocal(int mode) noexcept {
    switch (mode) {
    case ES_BLEND_MULTIPLY: return BlendMode::Multiply;
    case ES_BLEND_SCREEN: return BlendMode::Screen;
    case ES_BLEND_OVERLAY: return BlendMode::Overlay;
    case ES_BLEND_DARKEN: return BlendMode::Darken;
    case ES_BLEND_LIGHTEN: return BlendMode::Lighten;
    case ES_BLEND_COLOR_DODGE: return BlendMode::ColorDodge;
    case ES_BLEND_ADD: return BlendMode::Add;
    case ES_BLEND_SOFT_LIGHT: return BlendMode::SoftLight;
    case ES_BLEND_HUE: return BlendMode::Hue;
    case ES_BLEND_COLOR: return BlendMode::Color;
    case ES_BLEND_COLOR_BURN: return BlendMode::ColorBurn;
    case ES_BLEND_HARD_LIGHT: return BlendMode::HardLight;
    case ES_BLEND_DIFFERENCE: return BlendMode::Difference;
    case ES_BLEND_EXCLUSION: return BlendMode::Exclusion;
    case ES_BLEND_SATURATION: return BlendMode::Saturation;
    case ES_BLEND_LUMINOSITY: return BlendMode::Luminosity;
    default: return BlendMode::Normal;
    }
}

constexpr std::pair<int, formats::FileBlendMode> kFileBlendModes[] = {
    {ES_BLEND_NORMAL, formats::FileBlendMode::Normal},
    {ES_BLEND_MULTIPLY, formats::FileBlendMode::Multiply},
    {ES_BLEND_SCREEN, formats::FileBlendMode::Screen},
    {ES_BLEND_OVERLAY, formats::FileBlendMode::Overlay},
    {ES_BLEND_DARKEN, formats::FileBlendMode::Darken},
    {ES_BLEND_LIGHTEN, formats::FileBlendMode::Lighten},
    {ES_BLEND_COLOR_DODGE, formats::FileBlendMode::ColorDodge},
    {ES_BLEND_ADD, formats::FileBlendMode::Add},
    {ES_BLEND_SOFT_LIGHT, formats::FileBlendMode::SoftLight},
    {ES_BLEND_HUE, formats::FileBlendMode::Hue},
    {ES_BLEND_COLOR, formats::FileBlendMode::Color},
    {ES_BLEND_COLOR_BURN, formats::FileBlendMode::ColorBurn},
    {ES_BLEND_HARD_LIGHT, formats::FileBlendMode::HardLight},
    {ES_BLEND_DIFFERENCE, formats::FileBlendMode::Difference},
    {ES_BLEND_EXCLUSION, formats::FileBlendMode::Exclusion},
    {ES_BLEND_SATURATION, formats::FileBlendMode::Saturation},
    {ES_BLEND_LUMINOSITY, formats::FileBlendMode::Luminosity},
    {ES_BLEND_PASS_THROUGH, formats::FileBlendMode::PassThrough},
};

formats::FileBlendMode toFileBlendMode(int mode) noexcept {
    for (const auto& [engine, file] : kFileBlendModes) {
        if (engine == mode) return file;
    }
    return formats::FileBlendMode::Normal;
}

int fromFileBlendMode(formats::FileBlendMode mode, const std::string& layerName,
                      std::vector<std::string>& warnings) {
    for (const auto& [engine, file] : kFileBlendModes) {
        if (file == mode) return engine;
    }
    warnings.push_back("Mode de fusion non pris en charge sur '" + layerName + "', repli sur Normal");
    return ES_BLEND_NORMAL;
}

int formatErrorToEs(formats::FormatError err) noexcept {
    switch (err) {
    case formats::FormatError::Ok: return ES_OK;
    case formats::FormatError::InvalidArgument: return ES_ERR_ARGUMENT;
    case formats::FormatError::IoError: return ES_ERR_IO;
    case formats::FormatError::Corrupted: return ES_ERR_CORRUPTED;
    case formats::FormatError::Unsupported: return ES_ERR_UNSUPPORTED;
    case formats::FormatError::MemoryLimit: return ES_ERR_MEMORY;
    case formats::FormatError::LimitExceeded: return ES_ERR_ARGUMENT;
    }
    return ES_ERR_STATE;
}

bool endsWithIgnoreCase(const std::string& s, const char* suffix) {
    const std::size_t slen = s.size();
    const std::size_t suflen = std::strlen(suffix);
    if (slen < suflen) {
        return false;
    }
    for (std::size_t i = 0; i < suflen; ++i) {
        const unsigned char a = static_cast<unsigned char>(s[slen - suflen + i]);
        const unsigned char b = static_cast<unsigned char>(suffix[i]);
        if (std::tolower(a) != std::tolower(b)) {
            return false;
        }
    }
    return true;
}

void computeScaledDimensions(int srcW, int srcH, int maxSide, int& outW, int& outH) noexcept {
    if (std::max(srcW, srcH) <= maxSide) {
        outW = srcW;
        outH = srcH;
        return;
    }
    if (srcW >= srcH) {
        outW = maxSide;
        outH = std::max(1, static_cast<int>(std::lround(
            static_cast<double>(srcH) * static_cast<double>(maxSide) / static_cast<double>(srcW))));
    } else {
        outH = maxSide;
        outW = std::max(1, static_cast<int>(std::lround(
            static_cast<double>(srcW) * static_cast<double>(maxSide) / static_cast<double>(srcH))));
    }
}

bool isTileAllZero(const std::uint8_t* pixels) noexcept {
    for (std::size_t i = 0; i < kTileBytes; i += 4u) {
        std::uint32_t v = 0;
        std::memcpy(&v, pixels + i, sizeof(v));
        if (v != 0u) {
            return false;
        }
    }
    return true;
}

void compressTileForCheckpoint(const std::uint8_t* pixels, std::size_t bytes,
                               std::vector<std::uint8_t>& scratch,
                               std::vector<std::uint8_t>& outBlock) {
    const int maxCompressed = static_cast<int>(CompressedArena::kClassSizes[4]);
    const int compressedSize = LZ4_compress_default(
        reinterpret_cast<const char*>(pixels),
        reinterpret_cast<char*>(scratch.data()),
        static_cast<int>(bytes),
        std::min(maxCompressed, static_cast<int>(bytes) - 1));
    if (compressedSize > 0) {
        outBlock.assign(scratch.data(), scratch.data() + compressedSize);
    } else {
        outBlock.assign(pixels, pixels + bytes);
    }
}

// --- Masques binaires clairsemés par tuile (1 bit/pixel = 8 Ko par tuile touchée) --------------

struct TileBits {
    std::uint64_t words[1024]{};

    bool get(int lx, int ly) const noexcept {
        const std::size_t bit = static_cast<std::size_t>(ly) * kTileWidth + static_cast<std::size_t>(lx);
        return (words[bit >> 6] & (std::uint64_t{1} << (bit & 63u))) != 0u;
    }

    void set(int lx, int ly) noexcept {
        const std::size_t bit = static_cast<std::size_t>(ly) * kTileWidth + static_cast<std::size_t>(lx);
        words[bit >> 6] |= (std::uint64_t{1} << (bit & 63u));
    }
};

class SparseTileBitmask {
public:
    SparseTileBitmask(int tilesX, int tilesY)
        : tilesX_(tilesX),
          tilesY_(tilesY),
          tiles_(static_cast<std::size_t>(tilesX) * static_cast<std::size_t>(tilesY)) {}

    bool get(int x, int y) const noexcept {
        const int tx = x / kTileSize;
        const int ty = y / kTileSize;
        const auto& ptr = tiles_[static_cast<std::size_t>(ty) * tilesX_ + tx];
        if (!ptr) {
            return false;
        }
        return ptr->get(x - tx * kTileSize, y - ty * kTileSize);
    }

    void set(int x, int y) {
        const int tx = x / kTileSize;
        const int ty = y / kTileSize;
        auto& ptr = tiles_[static_cast<std::size_t>(ty) * tilesX_ + tx];
        if (!ptr) {
            ptr = std::make_unique<TileBits>();
        }
        ptr->set(x - tx * kTileSize, y - ty * kTileSize);
    }

    TileBits* getOrCreateTile(int tx, int ty) {
        auto& ptr = tiles_[static_cast<std::size_t>(ty) * tilesX_ + tx];
        if (!ptr) {
            ptr = std::make_unique<TileBits>();
        }
        return ptr.get();
    }

    const TileBits* getTile(int tx, int ty) const noexcept {
        return tiles_[static_cast<std::size_t>(ty) * tilesX_ + tx].get();
    }

    int tilesX() const noexcept { return tilesX_; }
    int tilesY() const noexcept { return tilesY_; }

private:
    int tilesX_ = 0;
    int tilesY_ = 0;
    std::vector<std::unique_ptr<TileBits>> tiles_;
};

// Cache LRU borné (8 tuiles = 2 Mo max) pour la lecture de la référence du remplissage.
class RefTileCache {
public:
    static constexpr std::size_t kCapacity = 8;

    using ReadFn = std::function<void(int tx, int ty, std::uint8_t* dst)>;

    RefTileCache(int cw, int ch, ReadFn reader)
        : cw_(cw), ch_(ch), reader_(std::move(reader)) {}

    const std::uint8_t* tile(int tx, int ty) {
        const std::uint64_t key = (static_cast<std::uint64_t>(static_cast<std::uint32_t>(ty)) << 32) |
                                  static_cast<std::uint32_t>(tx);
        ++tick_;
        for (auto& slot : slots_) {
            if (slot.valid && slot.key == key) {
                slot.lastUsed = tick_;
                return slot.pixels.data();
            }
        }

        std::size_t victim = 0;
        std::uint64_t bestAge = UINT64_MAX;
        for (std::size_t i = 0; i < kCapacity; ++i) {
            if (!slots_[i].valid) {
                victim = i;
                break;
            }
            if (slots_[i].lastUsed < bestAge) {
                bestAge = slots_[i].lastUsed;
                victim = i;
            }
        }

        auto& s = slots_[victim];
        if (s.pixels.empty()) {
            s.pixels.resize(kTileBytes);
        }
        reader_(tx, ty, s.pixels.data());
        s.key = key;
        s.lastUsed = tick_;
        s.valid = true;
        return s.pixels.data();
    }

    void readPixel(int x, int y, std::uint8_t out[4]) {
        if (x < 0 || y < 0 || x >= cw_ || y >= ch_) {
            std::memset(out, 0, 4u);
            return;
        }
        const int tx = x / kTileSize;
        const int ty = y / kTileSize;
        const int lx = x - tx * kTileSize;
        const int ly = y - ty * kTileSize;
        const std::uint8_t* t = tile(tx, ty);
        const std::size_t idx = (static_cast<std::size_t>(ly) * kTileSize + static_cast<std::size_t>(lx)) * 4u;
        std::memcpy(out, t + idx, 4u);
    }

private:
    struct Slot {
        bool valid = false;
        std::uint64_t key = 0;
        std::uint64_t lastUsed = 0;
        std::vector<std::uint8_t> pixels;
    };

    int cw_ = 0;
    int ch_ = 0;
    ReadFn reader_;
    std::array<Slot, kCapacity> slots_{};
    std::uint64_t tick_ = 0;
};

// Copie un fichier binaire (assets lors du fork d'historique).
bool copyFileBinary(const std::string& srcPath, const std::string& dstPath) {
    std::FILE* in = std::fopen(srcPath.c_str(), "rb");
    if (!in) {
        return false;
    }
    std::FILE* out = std::fopen(dstPath.c_str(), "wb");
    if (!out) {
        std::fclose(in);
        return false;
    }
    std::array<std::uint8_t, 32768> buf{};
    bool ok = true;
    while (true) {
        const std::size_t n = std::fread(buf.data(), 1, buf.size(), in);
        if (n > 0 && std::fwrite(buf.data(), 1, n, out) != n) {
            ok = false;
            break;
        }
        if (n < buf.size()) {
            if (std::ferror(in)) {
                ok = false;
            }
            break;
        }
    }
    std::fclose(in);
    if (std::fclose(out) != 0) {
        ok = false;
    }
    return ok;
}

bool isCompletedStepRecord(RecordType t, bool& inStroke) noexcept {
    switch (t) {
    case RecordType::STROKE_BEGIN:
        inStroke = true;
        return false;
    case RecordType::STROKE_SAMPLES:
        return false;
    case RecordType::STROKE_CANCEL:
        inStroke = false;
        return false;
    case RecordType::STROKE_END:
        if (inStroke) {
            inStroke = false;
            return true;
        }
        return false;
    case RecordType::UNDO:
    case RecordType::REDO:
    case RecordType::LAYER_OP:
    case RecordType::FILL:
    case RecordType::IMPORT:
    case RecordType::TRANSFORM:
    case RecordType::SELECTION_ERASE:
    case RecordType::SELECTION_TO_LAYER:
    case RecordType::SELECTIVE_UNDO:
    case RecordType::FORK_LAYER:
    case RecordType::LAYER_EXTRA:
    case RecordType::ADJUST_COLOR:
    case RecordType::GRADIENT:
    case RecordType::PATTERN:
    case RecordType::TRANSFORM_MESH:
    case RecordType::TEXT:
    case RecordType::TEXT_LAYER:
    case RecordType::LIQUIFY:   // même liste que HistoryPreview::completesStep
    case RecordType::VECTOR_OP:
        inStroke = false;
        return true;
    default:
        return false;
    }
}

int countJournalSteps(const std::vector<JournalRecord>& records) noexcept {
    int count = 0;
    bool inStroke = false;
    for (const auto& rec : records) {
        if (isCompletedStepRecord(rec.type, inStroke)) {
            ++count;
        }
    }
    return count;
}

std::size_t findEndIndexForStep(const std::vector<JournalRecord>& records, int step) noexcept {
    if (step <= 0) {
        return 0;
    }
    int count = 0;
    bool inStroke = false;
    for (std::size_t i = 0; i < records.size(); ++i) {
        if (isCompletedStepRecord(records[i].type, inStroke)) {
            ++count;
            if (count == step) {
                // La marque d'un réglage de calque suit son LAYER_OP : elle appartient à la même étape.
                PropsMarkRecord mark;
                const bool marked = i + 1 < records.size() && records[i + 1].type == RecordType::STROKE_SAMPLES &&
                                    decodePropsMark(records[i + 1].payload, mark);
                return i + (marked ? 2 : 1);
            }
        }
    }
    return records.size();
}

// --- TileSources et TileSinks pour les formats ---------------------------------------------------

formats::MaskExport makeFileMask(TileStore& store, const LayerState& layer, int width, int height) {
    formats::MaskExport mask;
    if ((layer.group_flags & kNodeFlagHasMask) == 0) return mask;

    mask.present = true;
    mask.enabled = (layer.group_flags & kNodeFlagMaskEnabled) != 0;
    mask.defaultValue = layer.mask_default;
    const auto lid = static_cast<std::uint16_t>(layer.id);
    int left = width, top = height, right = 0, bottom = 0;
    for (int y = 0; y < height; y += kTileSize) {
        for (int x = 0; x < width; x += kTileSize) {
            const TileKey key = makeTileKey(lid, x / kTileSize, y / kTileSize) | kLayerMask8Plane;
            if (store.state(key) == TileState::Empty) continue;
            left = std::min(left, x);
            top = std::min(top, y);
            right = std::min(width, std::max(right, x + kTileSize));
            bottom = std::min(height, std::max(bottom, y + kTileSize));
        }
    }
    if (left < right && top < bottom) {
        mask.left = left;
        mask.top = top;
        mask.right = right;
        mask.bottom = bottom;
        mask.readTile = [&store, lid, value = mask.defaultValue](int tx, int ty, std::uint8_t* out) {
            const TileKey key = makeTileKey(lid, tx, ty) | kLayerMask8Plane;
            if (store.state(key) == TileState::Empty) {
                std::memset(out, value, kMaskTileBytes);
                return true;
            }
            return store.read(key, out);
        };
    }
    return mask;
}

class EngineLayerTileSource final : public formats::TileSource {
public:
    EngineLayerTileSource(int cw, int ch, TileStore& store, std::uint16_t lid,
                          bool clipped, bool baseVisible, std::uint16_t baseLid,
                          std::function<void(TileKey, std::uint8_t*)> baseMask,
                          std::function<void(int, int, std::uint8_t*)> projectLayer = {},
                          std::function<void(int, int, std::uint8_t*)> projectBase = {},
                          std::function<void(int, int, std::uint8_t*)> light = {})
        : light_(std::move(light)), projectLayer_(std::move(projectLayer)), projectBase_(std::move(projectBase)), cw_(cw), ch_(ch), store_(store), lid_(lid),
          clipped_(clipped), baseVisible_(baseVisible), baseLid_(baseLid),
          clipScratch_(clipped ? kTileBytes : 0u), baseMask_(std::move(baseMask)) {}

    int width() const override { return cw_; }
    int height() const override { return ch_; }

    bool readTile(int tx, int ty, std::uint8_t* rgbaPremul256x256) override {
        if (clipped_ && !baseVisible_) {
            std::memset(rgbaPremul256x256, 0, kTileBytes);
            return true;
        }
        const TileKey key = makeTileKey(lid_, static_cast<std::uint16_t>(tx), static_cast<std::uint16_t>(ty));
        if (!projectLayer_ && store_.state(key) == TileState::Empty) {
            std::memset(rgbaPremul256x256, 0, kTileBytes);
            return true;
        }
        const auto readLayer = [&] {
            if (projectLayer_) {
                projectLayer_(tx, ty, rgbaPremul256x256);
            } else {
                store_.read(key, rgbaPremul256x256);
                if (light_) light_(tx, ty, rgbaPremul256x256);
            }
        };
        if (clipped_) {
            const TileKey bKey = makeTileKey(baseLid_, static_cast<std::uint16_t>(tx), static_cast<std::uint16_t>(ty));
            if (!projectBase_ && store_.state(bKey) == TileState::Empty) {
                std::memset(rgbaPremul256x256, 0, kTileBytes);
                return true;
            }
            readLayer();
            if (projectBase_) {
                projectBase_(tx, ty, clipScratch_.data());
            } else {
                store_.read(bKey, clipScratch_.data());
                baseMask_(bKey, clipScratch_.data());
            }
            for (std::size_t i = 0; i < kTileBytes; i += 4u) {
                const std::uint8_t ba = clipScratch_[i + 3u];
                if (ba == 0u) {
                    rgbaPremul256x256[i + 0u] = 0u;
                    rgbaPremul256x256[i + 1u] = 0u;
                    rgbaPremul256x256[i + 2u] = 0u;
                    rgbaPremul256x256[i + 3u] = 0u;
                } else if (ba < 255u) {
                    rgbaPremul256x256[i + 0u] = pixel_math::mul255(rgbaPremul256x256[i + 0u], ba);
                    rgbaPremul256x256[i + 1u] = pixel_math::mul255(rgbaPremul256x256[i + 1u], ba);
                    rgbaPremul256x256[i + 2u] = pixel_math::mul255(rgbaPremul256x256[i + 2u], ba);
                    rgbaPremul256x256[i + 3u] = pixel_math::mul255(rgbaPremul256x256[i + 3u], ba);
                }
            }
            return true;
        }
        readLayer();
        return true;
    }

private:
    std::function<void(int, int, std::uint8_t*)> light_;    // relief cuit dans les pixels exportés
    std::function<void(int, int, std::uint8_t*)> projectLayer_;
    std::function<void(int, int, std::uint8_t*)> projectBase_;
    int cw_ = 0;
    int ch_ = 0;
    TileStore& store_;
    std::uint16_t lid_ = 0;
    bool clipped_ = false;
    bool baseVisible_ = true;
    std::uint16_t baseLid_ = 0;
    std::vector<std::uint8_t> clipScratch_;
    std::function<void(TileKey, std::uint8_t*)> baseMask_;
};

// Récepteur vers TileStore avec réduction en flux si src > dst (moyenne de boîte).
class StoreLayerTileSink final : public formats::TileSink {
public:
    StoreLayerTileSink(int srcW, int srcH, int dstW, int dstH,
                       TileStore& store, std::uint16_t lid,
                       std::vector<TileKey>& dirtyKeys)
        : srcW_(srcW), srcH_(srcH), dstW_(dstW), dstH_(dstH),
          dstTilesX_((dstW + kTileSize - 1) / kTileSize),
          dstTilesY_((dstH + kTileSize - 1) / kTileSize),
          store_(store), lid_(lid), dirtyKeys_(dirtyKeys),
          needsScale_(srcW != dstW || srcH != dstH) {}

    void writeTile(int tx, int ty, const std::uint8_t* rgbaPremul) override {
        if (rgbaPremul == nullptr) {
            return;
        }
        if (!needsScale_) {
            if (isTileAllZero(rgbaPremul)) {
                return;
            }
            const TileKey key = makeTileKey(lid_, static_cast<std::uint16_t>(tx), static_cast<std::uint16_t>(ty));
            store_.write(key, rgbaPremul);
            dirtyKeys_.push_back(key);
            return;
        }

        // Si le flux de tuiles progresse en ty, finaliser les lignes de tuiles destination terminées.
        if (ty > lastSrcTy_) {
            lastSrcTy_ = ty;
            flushCompletedDestRows(ty);
        }

        if (isTileAllZero(rgbaPremul)) {
            return;
        }

        const int srcX0 = tx * kTileSize;
        const int srcY0 = ty * kTileSize;
        const int srcX1 = std::min(srcW_, srcX0 + kTileSize);
        const int srcY1 = std::min(srcH_, srcY0 + kTileSize);
        for (int cy = srcY0; cy < srcY1; ++cy) {
            const int dstY = static_cast<int>(
                (static_cast<std::uint64_t>(cy) * static_cast<std::uint64_t>(dstH_)) /
                static_cast<std::uint64_t>(srcH_));
            const int dty = dstY / kTileSize;
            const int dly = dstY - dty * kTileSize;
            const int sly = cy - srcY0;
            for (int cx = srcX0; cx < srcX1; ++cx) {
                const int slx = cx - srcX0;
                const std::size_t sIdx = (static_cast<std::size_t>(sly) * kTileSize + slx) * 4u;
                const std::uint8_t sr = rgbaPremul[sIdx + 0u];
                const std::uint8_t sg = rgbaPremul[sIdx + 1u];
                const std::uint8_t sb = rgbaPremul[sIdx + 2u];
                const std::uint8_t sa = rgbaPremul[sIdx + 3u];
                if (sr == 0u && sg == 0u && sb == 0u && sa == 0u) {
                    continue;
                }
                const int dstX = static_cast<int>(
                    (static_cast<std::uint64_t>(cx) * static_cast<std::uint64_t>(dstW_)) /
                    static_cast<std::uint64_t>(srcW_));
                const int dtx = dstX / kTileSize;
                const int dlx = dstX - dtx * kTileSize;
                auto& acc = getOrCreateAccTile(dtx, dty);
                const std::size_t dIdx = (static_cast<std::size_t>(dly) * kTileSize + dlx) * 4u;
                acc[dIdx + 0u] += sr;
                acc[dIdx + 1u] += sg;
                acc[dIdx + 2u] += sb;
                acc[dIdx + 3u] += sa;
            }
        }
    }

    void finish() {
        if (!needsScale_) {
            return;
        }
        std::vector<std::uint64_t> keys;
        keys.reserve(accTiles_.size());
        for (const auto& [k, _] : accTiles_) {
            keys.push_back(k);
        }
        for (const std::uint64_t k : keys) {
            finalizeTile(static_cast<int>(k & 0xFFFFFFFFu), static_cast<int>(k >> 32));
        }
        accTiles_.clear();
    }

private:
    static std::uint64_t packCoord(int dtx, int dty) noexcept {
        return (static_cast<std::uint64_t>(static_cast<std::uint32_t>(dty)) << 32) |
               static_cast<std::uint32_t>(dtx);
    }

    std::vector<std::uint32_t>& getOrCreateAccTile(int dtx, int dty) {
        const std::uint64_t k = packCoord(dtx, dty);
        auto& v = accTiles_[k];
        if (v.empty()) {
            v.assign(kTilePixels * 4u, 0u);
        }
        return v;
    }

    void flushCompletedDestRows(int curSrcTy) {
        const int curSrcYMin = curSrcTy * kTileSize;
        std::vector<std::uint64_t> toFlush;
        for (const auto& [k, _] : accTiles_) {
            const int dty = static_cast<int>(k >> 32);
            const int dstYEnd = std::min(dstH_, (dty + 1) * kTileSize);
            const std::uint64_t maxSrcYPlus1 =
                (static_cast<std::uint64_t>(dstYEnd) * static_cast<std::uint64_t>(srcH_) + dstH_ - 1u) /
                static_cast<std::uint64_t>(dstH_);
            if (static_cast<std::uint64_t>(curSrcYMin) >= maxSrcYPlus1) {
                toFlush.push_back(k);
            }
        }
        for (const std::uint64_t k : toFlush) {
            finalizeTile(static_cast<int>(k & 0xFFFFFFFFu), static_cast<int>(k >> 32));
            accTiles_.erase(k);
        }
    }

    void finalizeTile(int dtx, int dty) {
        auto it = accTiles_.find(packCoord(dtx, dty));
        if (it == accTiles_.end() || it->second.empty()) {
            return;
        }
        const auto& acc = it->second;
        std::vector<std::uint8_t> tile(kTileBytes, 0u);
        const int baseX = dtx * kTileSize;
        const int baseY = dty * kTileSize;
        const int validW = std::min(kTileSize, dstW_ - baseX);
        const int validH = std::min(kTileSize, dstH_ - baseY);

        for (int ly = 0; ly < validH; ++ly) {
            const int dy = baseY + ly;
            const std::uint64_t cy0 =
                (static_cast<std::uint64_t>(dy) * srcH_ + dstH_ - 1u) / dstH_;
            const std::uint64_t cy1 = std::min<std::uint64_t>(
                srcH_, (static_cast<std::uint64_t>(dy + 1) * srcH_ + dstH_ - 1u) / dstH_);
            const std::uint64_t spanY = (cy1 > cy0) ? (cy1 - cy0) : 1u;

            for (int lx = 0; lx < validW; ++lx) {
                const int dx = baseX + lx;
                const std::uint64_t cx0 =
                    (static_cast<std::uint64_t>(dx) * srcW_ + dstW_ - 1u) / dstW_;
                const std::uint64_t cx1 = std::min<std::uint64_t>(
                    srcW_, (static_cast<std::uint64_t>(dx + 1) * srcW_ + dstW_ - 1u) / dstW_);
                const std::uint64_t spanX = (cx1 > cx0) ? (cx1 - cx0) : 1u;
                const std::uint64_t cnt = spanX * spanY;

                const std::size_t idx = (static_cast<std::size_t>(ly) * kTileSize + lx) * 4u;
                for (int c = 0; c < 4; ++c) {
                    const std::uint64_t sum = acc[idx + c];
                    tile[idx + c] = static_cast<std::uint8_t>(
                        std::min<std::uint64_t>(255u, (sum + cnt / 2u) / cnt));
                }
            }
        }

        if (!isTileAllZero(tile.data())) {
            const TileKey key = makeTileKey(lid_, static_cast<std::uint16_t>(dtx), static_cast<std::uint16_t>(dty));
            store_.write(key, tile.data());
            dirtyKeys_.push_back(key);
        }
    }

    int srcW_ = 0;
    int srcH_ = 0;
    int dstW_ = 0;
    int dstH_ = 0;
    int dstTilesX_ = 0;
    int dstTilesY_ = 0;
    TileStore& store_;
    std::uint16_t lid_ = 0;
    std::vector<TileKey>& dirtyKeys_;
    bool needsScale_ = false;
    int lastSrcTy_ = -1;
    std::unordered_map<std::uint64_t, std::vector<std::uint32_t>> accTiles_;
};

} // namespace

// --- TimelapseState -----------------------------------------------------------------------------

namespace {
// Fusion d'une tuile (calque ou contenu de groupe) dans l'accumulateur : écrêtage, puis opacité, puis mode.
void blendTileRange(std::uint8_t* acc, const std::uint8_t* src, const std::uint8_t* clipBase, std::uint8_t opByte,
                    BlendMode mode, std::size_t pStart, std::size_t pEnd) noexcept {
    for (std::size_t p = pStart; p < pEnd; p += 4u) {
        std::uint8_t sr = src[p + 0u];
        std::uint8_t sg = src[p + 1u];
        std::uint8_t sb = src[p + 2u];
        std::uint8_t sa = src[p + 3u];
        if (clipBase != nullptr) {
            const std::uint8_t baseA = clipBase[p + 3u];
            if (baseA == 0u) {
                continue;
            }
            if (baseA < 255u) {
                sr = pixel_math::mul255(sr, baseA);
                sg = pixel_math::mul255(sg, baseA);
                sb = pixel_math::mul255(sb, baseA);
                sa = pixel_math::mul255(sa, baseA);
            }
        }
        if (opByte < 255u) {
            sr = pixel_math::mul255(sr, opByte);
            sg = pixel_math::mul255(sg, opByte);
            sb = pixel_math::mul255(sb, opByte);
            sa = pixel_math::mul255(sa, opByte);
        }
        if (sr == 0u && sg == 0u && sb == 0u && sa == 0u) {
            continue;
        }
        pixel_math::blendMode(mode, acc + p, sr, sg, sb, sa);
    }
}

void tintPremul(std::uint8_t* px, std::size_t pStart, std::size_t pEnd, std::uint32_t rgb) noexcept {
    const std::uint32_t tr = (rgb >> 16u) & 0xFFu;
    const std::uint32_t tg = (rgb >> 8u) & 0xFFu;
    const std::uint32_t tb = rgb & 0xFFu;
    for (std::size_t p = pStart; p < pEnd; p += 4u) {
        const std::uint32_t a = px[p + 3u];
        if (a == 0u) continue;
        px[p + 0u] = static_cast<std::uint8_t>((tr * a + 127u) / 255u);
        px[p + 1u] = static_cast<std::uint8_t>((tg * a + 127u) / 255u);
        px[p + 2u] = static_cast<std::uint8_t>((tb * a + 127u) / 255u);
    }
}

thread_local Engine::TimelapseStats g_lastTimelapseStats{};

std::uint64_t steadyNowNs() noexcept {
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now().time_since_epoch())
            .count());
}
} // namespace

const Engine::TimelapseStats& Engine::lastGlobalTimelapseStats() noexcept {
    return g_lastTimelapseStats;
}

struct Engine::TimelapseState {
    TempDirGuard tempDir;
    std::unique_ptr<CpuRenderBackend> backend;
    std::unique_ptr<Engine> engine;
    std::vector<JournalRecord> records;
    std::size_t cursor = 0;
    int totalSteps = 0;
    int completedSteps = 0;
    int startStep = 0;
    int endStep = -1;
    int maxSide = 0;
    int strokesPerFrame = 1;
    bool finished = false;
    bool inStroke = false;
    StrokeBeginPayload strokeBegin{};
    std::vector<StrokeSample> strokeSamples;

    // --- Cache pour mise à jour tuile par tuile ---
    bool initialized = false;
    int scaledW = 0;
    int scaledH = 0;
    std::vector<int> dstXTable;
    std::vector<int> dstYTable;
    std::vector<std::uint32_t> cntTable;
    std::vector<std::int32_t> accumulators;
    std::vector<std::uint8_t> composedTiles;
    std::vector<std::uint8_t> cachedRgba;
    std::vector<std::uint8_t> dirtyTileFlags;
    std::vector<std::uint8_t> scratchCompTile;
    std::vector<std::uint8_t> scratchLayerTile;
    std::vector<std::uint8_t> scratchClipTile;
    bool allTilesDirty = true;
};

void Engine::TimelapseDeleter::operator()(TimelapseState* p) const noexcept {
    delete p;
}

// --- Composition à la demande depuis le magasin -------------------------------------------------

void Engine::composeTile(int tx, int ty, std::uint8_t* outPremul, bool withPaper) const {
    std::vector<std::uint8_t> layerTile(kTileBytes);
    std::vector<std::uint8_t> clipTile;
    composeTileRowsWithScratch(tx, ty, 0, kTileSize, outPremul, withPaper, layerTile, clipTile);
}

void Engine::composeTileRowsWithScratch(int tx, int ty, int ly0, int ly1,
                                        std::uint8_t* outPremul, bool withPaper,
                                        std::vector<std::uint8_t>& layerTile,
                                        std::vector<std::uint8_t>& clipTile, int firstLayer, int endLayer,
                                        int activeOverrideIdx, const std::uint8_t* activeOverrideTile,
                                        bool previewOpacity) const {
    const int r0 = std::clamp(ly0, 0, kTileSize);
    const int r1 = std::clamp(ly1, r0, kTileSize);
    if (r0 >= r1) {
        return;
    }
    const std::size_t pStart = static_cast<std::size_t>(r0) * kTileWidth * 4u;
    const std::size_t pEnd = static_cast<std::size_t>(r1) * kTileWidth * 4u;

    if (withPaper) {
        const auto color = presentOptions_.paperColor;
        const float grain = presentOptions_.paperGrain;
        if (exportPaperTile_.empty() || exportPaperColor_ != color || exportPaperGrain_ != grain) {
            // Le rendu écran utilise le même motif répété toutes les 256 px. À l'export, on échantillonne au
            // centre de chaque pixel de toile et on recopie les bandes utiles du motif déjà teinté.
            static const auto pattern = pixel_math::buildPaperGrainTexture();
            const auto pr = static_cast<std::uint8_t>((color >> 16) & 0xFFu);
            const auto pg = static_cast<std::uint8_t>((color >> 8) & 0xFFu);
            const auto pb = static_cast<std::uint8_t>(color & 0xFFu);
            exportPaperTile_.resize(kTileBytes);
            for (std::size_t p = 0; p < pattern.size(); ++p) {
                const float delta = (static_cast<float>(pattern[p]) / 255.0f - 0.5f) * grain;
                exportPaperTile_[p * 4u + 0u] = pixel_math::floatToByte(pr / 255.0f + delta);
                exportPaperTile_[p * 4u + 1u] = pixel_math::floatToByte(pg / 255.0f + delta);
                exportPaperTile_[p * 4u + 2u] = pixel_math::floatToByte(pb / 255.0f + delta);
                exportPaperTile_[p * 4u + 3u] = 255u;
            }
            exportPaperColor_ = color;
            exportPaperGrain_ = grain;
        }
        std::memcpy(outPremul + pStart, exportPaperTile_.data() + pStart, pEnd - pStart);
    } else {
        std::memset(outPremul + pStart, 0, pEnd - pStart);
    }

    if (!tileStore_ || tx < 0 || ty < 0 || tx >= static_cast<int>(tilesX_) || ty >= static_cast<int>(tilesY_)) {
        return;
    }

    if (layerTile.size() < kTileBytes) {
        layerTile.resize(kTileBytes);
    }

    // endLayer >= 0 : plage de calques frères (copie de calques), toujours à plat.
    if (endLayer < 0 && hasGroups()) {
        if (clipTile.size() < kTileBytes) {
            clipTile.resize(kTileBytes);
        }
        composeGroupedRows(tx, ty, pStart, pEnd, outPremul, layerTile.data(), clipTile.data(), 0,
                           static_cast<int>(layers_.size()), true, activeOverrideIdx, activeOverrideTile,
                           previewOpacity);
        return;
    }

    const std::uint16_t utx = static_cast<std::uint16_t>(tx);
    const std::uint16_t uty = static_cast<std::uint16_t>(ty);

    const int limit = endLayer < 0 ? static_cast<int>(layers_.size()) : endLayer;
    for (int i = firstLayer; i < limit; ++i) {
        const LayerState& layer = layers_[static_cast<std::size_t>(i)];
        const float layerOp = effectiveLayerOpacity(layer, previewOpacity);
        if (!(endLayer < 0 ? layerVisible(layer) : layer.visible) || layerOp <= 0.0f) {
            continue;
        }
        if (endLayer < 0 && !composeHidden_.empty() &&
            std::find(composeHidden_.begin(), composeHidden_.end(), layer.id) != composeHidden_.end()) {
            continue;
        }
        std::uint32_t tintRgb = 0u;
        float opacityMul = 1.0f;
        if (endLayer < 0 && !shouldComposeLayer(layer.id, tintRgb, opacityMul)) {
            continue;
        }
        const std::uint8_t opByte = pixel_math::floatToByte(std::clamp(layerOp * opacityMul, 0.0f, 1.0f));
        if (opByte == 0u) {
            continue;
        }
        if (layer.kind == ES_NODE_ADJUSTMENT) {
            applyAdjustLayerToTileRange(layer, tx, ty, pStart, pEnd, outPremul, layerTile.data(), nullptr,
                                        previewOpacity);
            continue;
        }

        const TileKey key = makeTileKey(static_cast<std::uint16_t>(layer.id), utx, uty);
        const bool useOverride = (i == activeOverrideIdx && activeOverrideTile != nullptr);
        if (!useOverride && !layer.requiresRasterProjection() && tileStore_->state(key) == TileState::Empty) {
            continue;
        }

        const int baseIdx = findClipBaseIndex(i);
        const std::uint8_t* clipPtr = nullptr;
        if (baseIdx >= 0) {
            const LayerState& baseLayer = layers_[static_cast<std::size_t>(baseIdx)];
            if (!(endLayer < 0 ? layerVisible(baseLayer) : baseLayer.visible)) {
                continue;
            }
            const TileKey bKey = makeTileKey(static_cast<std::uint16_t>(baseLayer.id), utx, uty);
            const bool baseOverride = (baseIdx == activeOverrideIdx && activeOverrideTile != nullptr);
            if (!baseOverride && !baseLayer.requiresRasterProjection() && tileStore_->state(bKey) == TileState::Empty) {
                continue;
            }
            if (clipTile.size() < kTileBytes) {
                clipTile.resize(kTileBytes);
            }
            if (baseOverride) {
                std::memcpy(clipTile.data(), activeOverrideTile, kTileBytes);
            } else if (baseLayer.requiresRasterProjection()) {
                projectRasterLayerTile(baseLayer, tx, ty, clipTile.data());
            } else {
                tileStore_->read(bKey, clipTile.data());
            }
            if (baseOverride || !baseLayer.requiresRasterProjection()) applyLayerMask(bKey, clipTile.data());
            clipPtr = clipTile.data();
        }

        if (useOverride) {
            std::memcpy(layerTile.data(), activeOverrideTile, kTileBytes);
        } else if (layer.requiresRasterProjection()) {
            projectRasterLayerTile(layer, tx, ty, layerTile.data());
        } else {
            tileStore_->read(key, layerTile.data());
        }
        if (useOverride || !layer.requiresRasterProjection()) applyLayerMask(key, layerTile.data());
        applyRelief(layer, tx, ty, layerTile.data(), pStart, pEnd);
        if (tintRgb != 0u) {
            tintPremul(layerTile.data(), pStart, pEnd, tintRgb);
        }
        blendTileRange(outPremul, layerTile.data(), clipPtr, opByte, toBlendModeLocal(layer.blend_mode), pStart, pEnd);
    }
}

void Engine::composeStripRows(int cy0, int rows, bool withPaper, std::uint8_t* stripPremul,
                              std::vector<std::uint8_t>& compTile,
                              std::vector<std::uint8_t>& layerTile,
                              std::vector<std::uint8_t>& clipTile) const {
    const int cw = static_cast<int>(cfg_.canvas_w);
    const int ty0 = cy0 / kTileSize;
    const int ty1 = (cy0 + rows - 1) / kTileSize;

    for (int ty = ty0; ty <= ty1; ++ty) {
        const int rStart = std::max(cy0, ty * kTileSize);
        const int rEnd = std::min(cy0 + rows, (ty + 1) * kTileSize);
        const int ly0 = rStart - ty * kTileSize;
        const int ly1 = rEnd - ty * kTileSize;
        for (int tx = 0; tx < static_cast<int>(tilesX_); ++tx) {
            composeTileRowsWithScratch(tx, ty, ly0, ly1, compTile.data(), withPaper, layerTile, clipTile);
            const int cx0 = tx * kTileSize;
            const int cols = std::min(kTileSize, cw - cx0);
            for (int cy = rStart; cy < rEnd; ++cy) {
                const int ly = cy - ty * kTileSize;
                const int sy = cy - cy0;
                std::memcpy(
                    stripPremul + (static_cast<std::size_t>(sy) * cw + cx0) * 4u,
                    compTile.data() + static_cast<std::size_t>(ly) * kTileSize * 4u,
                    static_cast<std::size_t>(cols) * 4u);
            }
        }
    }
}

// --- Pipette et loupe ---------------------------------------------------------------------------

int Engine::pickColor(float cx, float cy, std::uint32_t* outArgb) {
    if (!docOpen_ || !tileStore_) {
        return ES_ERR_STATE;
    }
    if (outArgb == nullptr || !std::isfinite(cx) || !std::isfinite(cy)) {
        return ES_ERR_ARGUMENT;
    }
    const int ix = static_cast<int>(std::floor(cx));
    const int iy = static_cast<int>(std::floor(cy));
    if (ix < 0 || iy < 0 || ix >= static_cast<int>(cfg_.canvas_w) || iy >= static_cast<int>(cfg_.canvas_h)) {
        return ES_ERR_ARGUMENT;
    }

    if (backendReady()) {
        flushAndCollectReadbacks();
    }

    const int tx = ix / kTileSize;
    const int ty = iy / kTileSize;
    const int lx = ix - tx * kTileSize;
    const int ly = iy - ty * kTileSize;

    std::uint8_t px[4] = {
        static_cast<std::uint8_t>((presentOptions_.paperColor >> 16) & 0xFFu),
        static_cast<std::uint8_t>((presentOptions_.paperColor >> 8) & 0xFFu),
        static_cast<std::uint8_t>(presentOptions_.paperColor & 0xFFu),
        255u
    };

    const std::size_t pxOff = (static_cast<std::size_t>(ly) * kTileSize + static_cast<std::size_t>(lx)) * 4u;
    const std::uint16_t utx = static_cast<std::uint16_t>(tx);
    const std::uint16_t uty = static_cast<std::uint16_t>(ty);

    // Avec des groupes, la ligne visée passe par le composeur récursif, sur le même fond de papier.
    const bool grouped = hasGroups();
    if (grouped) {
        std::vector<std::uint8_t> acc(kTileBytes), layerTile(kTileBytes), clipTile(kTileBytes);
        const std::size_t rowStart = static_cast<std::size_t>(ly) * kTileSize * 4u;
        const std::size_t rowEnd = rowStart + static_cast<std::size_t>(kTileSize) * 4u;
        for (std::size_t p = rowStart; p < rowEnd; p += 4u) {
            std::memcpy(acc.data() + p, px, 4u);
        }
        composeGroupedRows(tx, ty, rowStart, rowEnd, acc.data(), layerTile.data(), clipTile.data(), 0,
                           static_cast<int>(layers_.size()), true);
        std::memcpy(px, acc.data() + pxOff, 4u);
    }

    for (int i = 0; !grouped && i < static_cast<int>(layers_.size()); ++i) {
        const LayerState& layer = layers_[static_cast<std::size_t>(i)];
        if (!layerVisible(layer) || layer.opacity <= 0.0f) {
            continue;
        }
        std::uint32_t tintRgb = 0u;
        float opacityMul = 1.0f;
        if (!shouldComposeLayer(layer.id, tintRgb, opacityMul)) {
            continue;
        }
        const std::uint8_t opByte = pixel_math::floatToByte(std::clamp(layer.opacity * opacityMul, 0.0f, 1.0f));
        if (opByte == 0u) {
            continue;
        }
        const TileKey key = makeTileKey(static_cast<std::uint16_t>(layer.id), utx, uty);
        if (!layer.requiresRasterProjection() && tileStore_->state(key) == TileState::Empty) {
            continue;
        }

        std::uint8_t baseA = 255u;
        const int baseIdx = findClipBaseIndex(i);
        if (baseIdx >= 0) {
            const LayerState& baseLayer = layers_[static_cast<std::size_t>(baseIdx)];
            if (!layerVisible(baseLayer)) {
                continue;
            }
            const TileKey bKey = makeTileKey(static_cast<std::uint16_t>(baseLayer.id), utx, uty);
            if (!baseLayer.requiresRasterProjection() && tileStore_->state(bKey) == TileState::Empty) {
                continue;
            }
            if (baseLayer.requiresRasterProjection()) {
                projectRasterLayerTile(baseLayer, tx, ty, scratchTileB_.data());
            } else {
                tileStore_->read(bKey, scratchTileB_.data());
                applyLayerMask(bKey, scratchTileB_.data());
            }
            baseA = scratchTileB_[pxOff + 3u];
            if (baseA == 0u) {
                continue;
            }
        }

        if (layer.requiresRasterProjection()) {
            projectRasterLayerTile(layer, tx, ty, scratchTileA_.data());
        } else {
            tileStore_->read(key, scratchTileA_.data());
            applyLayerMask(key, scratchTileA_.data());
        }
        std::uint8_t sr = scratchTileA_[pxOff + 0u];
        std::uint8_t sg = scratchTileA_[pxOff + 1u];
        std::uint8_t sb = scratchTileA_[pxOff + 2u];
        std::uint8_t sa = scratchTileA_[pxOff + 3u];
        if (baseA < 255u) {
            sr = pixel_math::mul255(sr, baseA);
            sg = pixel_math::mul255(sg, baseA);
            sb = pixel_math::mul255(sb, baseA);
            sa = pixel_math::mul255(sa, baseA);
        }
        if (opByte < 255u) {
            sr = pixel_math::mul255(sr, opByte);
            sg = pixel_math::mul255(sg, opByte);
            sb = pixel_math::mul255(sb, opByte);
            sa = pixel_math::mul255(sa, opByte);
        }
        if (sr == 0u && sg == 0u && sb == 0u && sa == 0u) {
            continue;
        }
        pixel_math::blendMode(toBlendModeLocal(layer.blend_mode), px, sr, sg, sb, sa);
    }

    std::uint8_t straight[4]{};
    formats::premulToStraight(px, straight);
    *outArgb = (static_cast<std::uint32_t>(straight[3]) << 24) |
               (static_cast<std::uint32_t>(straight[0]) << 16) |
               (static_cast<std::uint32_t>(straight[1]) << 8) |
               static_cast<std::uint32_t>(straight[2]);
    return ES_OK;
}

int Engine::pickColorLayer(float cx, float cy, int layerId, std::uint32_t* outArgb) {
    if (!docOpen_ || !tileStore_) {
        return ES_ERR_STATE;
    }
    if (outArgb == nullptr || !std::isfinite(cx) || !std::isfinite(cy)) {
        return ES_ERR_ARGUMENT;
    }
    const int ix = static_cast<int>(std::floor(cx));
    const int iy = static_cast<int>(std::floor(cy));
    if (ix < 0 || iy < 0 || ix >= static_cast<int>(cfg_.canvas_w) || iy >= static_cast<int>(cfg_.canvas_h)) {
        return ES_ERR_ARGUMENT;
    }
    const int targetId = layerId < 0 ? static_cast<int>(activeLayerId_) : layerId;
    if (findLayerIndex(static_cast<std::uint32_t>(targetId)) < 0) {
        return ES_ERR_ARGUMENT;
    }
    if (backendReady()) {
        flushAndCollectReadbacks();
    }
    const int tx = ix / kTileSize;
    const int ty = iy / kTileSize;
    const TileKey key = makeTileKey(static_cast<std::uint16_t>(targetId),
                                    static_cast<std::uint16_t>(tx),
                                    static_cast<std::uint16_t>(ty));
    const int targetIdx = findLayerIndex(static_cast<std::uint32_t>(targetId));
    const auto projection = exportProjection(targetIdx < 0 ? nullptr : &layers_[static_cast<std::size_t>(targetIdx)]);
    if (!projection && tileStore_->state(key) == TileState::Empty) {
        *outArgb = 0u;
        return ES_OK;
    }
    const int lx = ix - tx * kTileSize;
    const int ly = iy - ty * kTileSize;
    const std::size_t pxOff = (static_cast<std::size_t>(ly) * kTileSize + static_cast<std::size_t>(lx)) * 4u;
    if (projection) {
        projection(tx, ty, scratchTileA_.data());
    } else {
        tileStore_->read(key, scratchTileA_.data());
    }
    std::uint8_t straight[4]{};
    formats::premulToStraight(scratchTileA_.data() + pxOff, straight);
    *outArgb = (static_cast<std::uint32_t>(straight[3]) << 24) |
               (static_cast<std::uint32_t>(straight[0]) << 16) |
               (static_cast<std::uint32_t>(straight[1]) << 8) |
               static_cast<std::uint32_t>(straight[2]);
    return ES_OK;
}

int Engine::readCompositePatch(int x, int y, int w, int h, std::uint8_t* out) {
    if (!docOpen_ || !tileStore_) {
        return ES_ERR_STATE;
    }
    if (w <= 0 || h <= 0 || out == nullptr) {
        return ES_ERR_ARGUMENT;
    }

    if (backendReady()) {
        flushAndCollectReadbacks();
    }

    const std::uint8_t wsR = static_cast<std::uint8_t>((presentOptions_.workspaceColor >> 16) & 0xFFu);
    const std::uint8_t wsG = static_cast<std::uint8_t>((presentOptions_.workspaceColor >> 8) & 0xFFu);
    const std::uint8_t wsB = static_cast<std::uint8_t>(presentOptions_.workspaceColor & 0xFFu);

    const std::size_t totalPixels = static_cast<std::size_t>(w) * static_cast<std::size_t>(h);
    for (std::size_t i = 0; i < totalPixels; ++i) {
        out[i * 4u + 0u] = wsR;
        out[i * 4u + 1u] = wsG;
        out[i * 4u + 2u] = wsB;
        out[i * 4u + 3u] = 255u;
    }

    const int cw = static_cast<int>(cfg_.canvas_w);
    const int ch = static_cast<int>(cfg_.canvas_h);
    const int x0 = std::max(0, x);
    const int y0 = std::max(0, y);
    const int x1 = std::min(cw, x + w);
    const int y1 = std::min(ch, y + h);
    if (x0 >= x1 || y0 >= y1) {
        return ES_OK;
    }

    const int tx0 = x0 / kTileSize;
    const int ty0 = y0 / kTileSize;
    const int tx1 = (x1 - 1) / kTileSize;
    const int ty1 = (y1 - 1) / kTileSize;
    std::vector<std::uint8_t> compTile(kTileBytes);
    std::vector<std::uint8_t> layerTile(kTileBytes);
    std::vector<std::uint8_t> clipTile;

    for (int ty = ty0; ty <= ty1; ++ty) {
        const int cy0 = std::max(y0, ty * kTileSize);
        const int cy1 = std::min(y1, (ty + 1) * kTileSize);
        for (int tx = tx0; tx <= tx1; ++tx) {
            const int cx0 = std::max(x0, tx * kTileSize);
            const int cx1 = std::min(x1, (tx + 1) * kTileSize);
            composeTileRowsWithScratch(tx, ty, cy0 - ty * kTileSize, cy1 - ty * kTileSize,
                                       compTile.data(), true, layerTile, clipTile);
            for (int cy = cy0; cy < cy1; ++cy) {
                const int ly = cy - ty * kTileSize;
                const int py = cy - y;
                for (int cx = cx0; cx < cx1; ++cx) {
                    const int lx = cx - tx * kTileSize;
                    const int px = cx - x;
                    const std::uint8_t* src = compTile.data() +
                        (static_cast<std::size_t>(ly) * kTileSize + static_cast<std::size_t>(lx)) * 4u;
                    std::uint8_t* dst = out +
                        (static_cast<std::size_t>(py) * static_cast<std::size_t>(w) +
                         static_cast<std::size_t>(px)) * 4u;
                    formats::premulToStraight(src, dst);
                }
            }
        }
    }
    return ES_OK;
}

// --- Remplissage (Flood Fill + fermeture des interstices) ---------------------------------------

int Engine::executeFill(std::uint32_t layerId, float cx, float cy, std::uint32_t argb,
                        float tolerance, int gapPx, bool referenceAll,
                        bool recordUndo, bool updateBackend, const SelectionDesc& sel, bool targetMask,
                        int underPx) {
    noteSourceEdit(layerId);
    const int layerIdx = findLayerIndex(layerId);
    if (layerIdx < 0 || (targetMask && !hasMask(layers_[static_cast<std::size_t>(layerIdx)]))) {
        return ES_ERR_CORRUPTED;
    }

    const int cw = static_cast<int>(cfg_.canvas_w);
    const int ch = static_cast<int>(cfg_.canvas_h);
    const int seedX = static_cast<int>(std::floor(cx));
    const int seedY = static_cast<int>(std::floor(cy));
    if (seedX < 0 || seedX >= cw || seedY < 0 || seedY >= ch) {
        return ES_ERR_ARGUMENT;
    }

    const int radius = std::clamp(gapPx, 0, 64);
    const int r2 = radius * radius;
    const float tolScaled = tolerance * 255.0f + 1e-4f;

    const std::int32_t refSourceId = (!referenceAll && referenceLayerId_ >= 0 && findLayerIndex(referenceLayerId_) >= 0)
        ? referenceLayerId_
        : static_cast<std::int32_t>(layerId);
    const std::uint16_t refLid = static_cast<std::uint16_t>(refSourceId);
    // Cible Masque sans calque de référence : la zone se cherche dans le masque lui-même.
    const bool maskReference = targetMask && !referenceAll && refSourceId == static_cast<std::int32_t>(layerId);
    std::vector<std::uint8_t> refMask(maskReference ? kMaskTileBytes : 0u);
    RefTileCache refCache(cw, ch, [&, referenceAll, refLid](int tx, int ty, std::uint8_t* dst) {
        if (referenceAll) {
            composeTile(tx, ty, dst, false);
        } else if (maskReference) {
            readMaskTile(layers_[static_cast<std::size_t>(layerIdx)], tx, ty, refMask.data());
            for (std::size_t p = 0; p < kTilePixels; ++p) {
                dst[p * 4u] = dst[p * 4u + 1u] = dst[p * 4u + 2u] = refMask[p];
                dst[p * 4u + 3u] = 255;
            }
        } else {
            const TileKey k = makeTileKey(refLid, static_cast<std::uint16_t>(tx), static_cast<std::uint16_t>(ty));
            if (tileStore_->state(k) == TileState::Empty) {
                std::memset(dst, 0, kTileBytes);
            } else {
                tileStore_->read(k, dst);
            }
        }
    });

    std::uint8_t seedPx[4]{};
    refCache.readPixel(seedX, seedY, seedPx);

    auto matchesSeed = [&](const std::uint8_t px[4]) noexcept -> bool {
        const int dr = std::abs(static_cast<int>(px[0]) - static_cast<int>(seedPx[0]));
        const int dg = std::abs(static_cast<int>(px[1]) - static_cast<int>(seedPx[1]));
        const int db = std::abs(static_cast<int>(px[2]) - static_cast<int>(seedPx[2]));
        const int da = std::abs(static_cast<int>(px[3]) - static_cast<int>(seedPx[3]));
        const int maxD = std::max(std::max(dr, dg), std::max(db, da));
        return static_cast<float>(maxD) <= tolScaled;
    };

    auto pixelMatchesAt = [&](int x, int y) -> bool {
        std::uint8_t p[4]{};
        refCache.readPixel(x, y, p);
        return matchesSeed(p);
    };

    // État de barrière par tuile (calculé paresseusement pour gap_px > 0).
    enum class BarrierKind : std::uint8_t { Uncomputed = 0, AllClear = 1, AllBlocked = 2, Mixed = 3 };
    const int txCount = static_cast<int>(tilesX_);
    const int tyCount = static_cast<int>(tilesY_);
    std::vector<BarrierKind> barrierKind;
    std::unique_ptr<SparseTileBitmask> barrierMask;

    if (radius > 0) {
        barrierKind.assign(static_cast<std::size_t>(txCount) * tyCount, BarrierKind::Uncomputed);
        barrierMask = std::make_unique<SparseTileBitmask>(txCount, tyCount);
    }

    auto ensureBarrierTile = [&](int tx, int ty) {
        const std::size_t tIdx = static_cast<std::size_t>(ty) * txCount + tx;
        if (barrierKind[tIdx] != BarrierKind::Uncomputed) {
            return;
        }
        const int x0 = tx * kTileSize;
        const int y0 = ty * kTileSize;
        const int x1 = std::min(cw, x0 + kTileSize);
        const int y1 = std::min(ch, y0 + kTileSize);

        const int ex0 = std::max(0, x0 - radius);
        const int ey0 = std::max(0, y0 - radius);
        const int ex1 = std::min(cw, x1 + radius);
        const int ey1 = std::min(ch, y1 + radius);

        bool anyBarrierInExt = false;
        bool anyMatchInTile = false;
        for (int y = ey0; y < ey1; ++y) {
            for (int x = ex0; x < ex1; ++x) {
                const bool m = pixelMatchesAt(x, y);
                if (!m) {
                    anyBarrierInExt = true;
                } else if (x >= x0 && x < x1 && y >= y0 && y < y1) {
                    anyMatchInTile = true;
                }
            }
        }

        if (!anyBarrierInExt) {
            barrierKind[tIdx] = BarrierKind::AllClear;
            return;
        }
        if (!anyMatchInTile) {
            barrierKind[tIdx] = BarrierKind::AllBlocked;
            return;
        }

        barrierKind[tIdx] = BarrierKind::Mixed;
        TileBits* bits = barrierMask->getOrCreateTile(tx, ty);

        for (int y = ey0; y < ey1; ++y) {
            for (int x = ex0; x < ex1; ++x) {
                if (pixelMatchesAt(x, y)) {
                    continue;
                }
                if (x >= x0 && x < x1 && y >= y0 && y < y1) {
                    bits->set(x - x0, y - y0);
                }
                // Dilater uniquement les pixels frontières de la barrière.
                bool isBoundary = false;
                for (int ny = std::max(0, y - 1); ny <= std::min(ch - 1, y + 1) && !isBoundary; ++ny) {
                    for (int nx = std::max(0, x - 1); nx <= std::min(cw - 1, x + 1); ++nx) {
                        if (pixelMatchesAt(nx, ny)) {
                            isBoundary = true;
                            break;
                        }
                    }
                }
                if (!isBoundary) {
                    continue;
                }
                const int dx0 = std::max(x0, x - radius);
                const int dx1 = std::min(x1 - 1, x + radius);
                const int dy0 = std::max(y0, y - radius);
                const int dy1 = std::min(y1 - 1, y + radius);
                for (int qy = dy0; qy <= dy1; ++qy) {
                    const int ddy = qy - y;
                    for (int qx = dx0; qx <= dx1; ++qx) {
                        const int ddx = qx - x;
                        if (ddx * ddx + ddy * ddy <= r2) {
                            bits->set(qx - x0, qy - y0);
                        }
                    }
                }
            }
        }
    };

    auto isBlocked = [&](int x, int y) -> bool {
        if (x < 0 || y < 0 || x >= cw || y >= ch) {
            return true;
        }
        if (radius == 0) {
            return !pixelMatchesAt(x, y);
        }
        const int tx = x / kTileSize;
        const int ty = y / kTileSize;
        ensureBarrierTile(tx, ty);
        const BarrierKind kind = barrierKind[static_cast<std::size_t>(ty) * txCount + tx];
        if (kind == BarrierKind::AllClear) {
            return false;
        }
        if (kind == BarrierKind::AllBlocked) {
            return true;
        }
        return barrierMask->get(x, y);
    };

    if (isBlocked(seedX, seedY)) {
        return ES_OK;
    }

    SparseTileBitmask filledMask(txCount, tyCount);
    auto isPassable = [&](int x, int y) -> bool {
        if (x < 0 || y < 0 || x >= cw || y >= ch) {
            return false;
        }
        if (filledMask.get(x, y)) {
            return false;
        }
        return !isBlocked(x, y);
    };

    // Remplissage par lignes (scanline flood fill) avec pile explicite.
    struct Span {
        int y;
        int x0;
        int x1;
        int dy;
    };
    std::vector<Span> stack;
    stack.reserve(256);

    auto pushSeed = [&](int sx, int sy) {
        int lx = sx;
        while (lx > 0 && isPassable(lx - 1, sy)) {
            --lx;
        }
        int rx = sx;
        while (rx + 1 < cw && isPassable(rx + 1, sy)) {
            ++rx;
        }
        for (int x = lx; x <= rx; ++x) {
            filledMask.set(x, sy);
        }
        if (sy + 1 < ch) {
            stack.push_back(Span{sy + 1, lx, rx, 1});
        }
        if (sy - 1 >= 0) {
            stack.push_back(Span{sy - 1, lx, rx, -1});
        }
    };

    pushSeed(seedX, seedY);

    while (!stack.empty()) {
        const Span sp = stack.back();
        stack.pop_back();
        const int y = sp.y;
        int x = sp.x0;
        while (x <= sp.x1) {
            if (!isPassable(x, y)) {
                ++x;
                continue;
            }
            int lx = x;
            while (lx > 0 && isPassable(lx - 1, y)) {
                --lx;
            }
            int rx = x;
            while (rx + 1 < cw && isPassable(rx + 1, y)) {
                ++rx;
            }
            for (int px = lx; px <= rx; ++px) {
                filledMask.set(px, y);
            }
            if (y + sp.dy >= 0 && y + sp.dy < ch) {
                stack.push_back(Span{y + sp.dy, lx, rx, sp.dy});
            }
            if (lx < sp.x0 - 1 && y - sp.dy >= 0 && y - sp.dy < ch) {
                stack.push_back(Span{y - sp.dy, lx, sp.x0 - 2, -sp.dy});
            }
            if (rx > sp.x1 + 1 && y - sp.dy >= 0 && y - sp.dy < ch) {
                stack.push_back(Span{y - sp.dy, sp.x1 + 2, rx, -sp.dy});
            }
            x = rx + 1;
        }
    }

    // Re-dilatation de `gap_px` pour ne pas laisser de liseré sous les traits.
    std::unique_ptr<SparseTileBitmask> dilatedMask;
    const SparseTileBitmask* outputMask = &filledMask;
    if (radius > 0) {
        // Libérer barrierMask avant d'allouer dilatedMask.
        barrierMask.reset();
        barrierKind.clear();

        dilatedMask = std::make_unique<SparseTileBitmask>(txCount, tyCount);
        for (int ty = 0; ty < tyCount; ++ty) {
            const int y0 = ty * kTileSize;
            const int y1 = std::min(ch, y0 + kTileSize);
            for (int tx = 0; tx < txCount; ++tx) {
                const TileBits* srcBits = filledMask.getTile(tx, ty);
                if (srcBits == nullptr) {
                    continue;
                }
                TileBits* dstBits = dilatedMask->getOrCreateTile(tx, ty);
                std::memcpy(dstBits->words, srcBits->words, sizeof(srcBits->words));

                const int x0 = tx * kTileSize;
                const int x1 = std::min(cw, x0 + kTileSize);
                for (int y = y0; y < y1; ++y) {
                    const int ly = y - y0;
                    for (int x = x0; x < x1; ++x) {
                        const int lx = x - x0;
                        if (!srcBits->get(lx, ly)) {
                            continue;
                        }
                        bool isBoundary = false;
                        for (int ny = std::max(0, y - 1); ny <= std::min(ch - 1, y + 1) && !isBoundary; ++ny) {
                            for (int nx = std::max(0, x - 1); nx <= std::min(cw - 1, x + 1); ++nx) {
                                if (!filledMask.get(nx, ny)) {
                                    isBoundary = true;
                                    break;
                                }
                            }
                        }
                        if (!isBoundary) {
                            continue;
                        }
                        const int dx0 = std::max(0, x - radius);
                        const int dx1 = std::min(cw - 1, x + radius);
                        const int dy0 = std::max(0, y - radius);
                        const int dy1 = std::min(ch - 1, y + radius);
                        for (int qy = dy0; qy <= dy1; ++qy) {
                            const int ddy = qy - y;
                            for (int qx = dx0; qx <= dx1; ++qx) {
                                const int ddx = qx - x;
                                if (ddx * ddx + ddy * ddy <= r2) {
                                    dilatedMask->set(qx, qy);
                                }
                            }
                        }
                    }
                }
            }
        }
        outputMask = dilatedMask.get();
    }

    // « Sous le trait » : pas à pas depuis le bord de la zone, à travers les seuls pixels de barrière (le trait et son
    // lissage), peints derrière eux. Jamais dans un masque ni sous un verrou alpha.
    std::unique_ptr<SparseTileBitmask> underMask;
    if (underPx > 0 && !targetMask && !layers_[static_cast<std::size_t>(layerIdx)].alpha_lock) {
        underMask = std::make_unique<SparseTileBitmask>(txCount, tyCount);
        std::vector<std::pair<int, int>> front;
        for (int ty = 0; ty < tyCount; ++ty) {
            for (int tx = 0; tx < txCount; ++tx) {
                const TileBits* bits = outputMask->getTile(tx, ty);
                if (bits == nullptr) continue;
                for (int y = ty * kTileSize; y < std::min(ch, (ty + 1) * kTileSize); ++y) {
                    for (int x = tx * kTileSize; x < std::min(cw, (tx + 1) * kTileSize); ++x) {
                        if (bits->get(x - tx * kTileSize, y - ty * kTileSize) &&
                            ((x > 0 && !outputMask->get(x - 1, y)) || (x + 1 < cw && !outputMask->get(x + 1, y)) ||
                             (y > 0 && !outputMask->get(x, y - 1)) || (y + 1 < ch && !outputMask->get(x, y + 1)))) {
                            front.emplace_back(x, y);
                        }
                    }
                }
            }
        }
        for (int step = 0; step < underPx && !front.empty(); ++step) {
            std::vector<std::pair<int, int>> next;
            for (const auto& [x, y] : front) {
                const std::pair<int, int> around[4] = {{x - 1, y}, {x + 1, y}, {x, y - 1}, {x, y + 1}};
                for (const auto& [nx, ny] : around) {
                    if (nx < 0 || ny < 0 || nx >= cw || ny >= ch || outputMask->get(nx, ny) || underMask->get(nx, ny) ||
                        pixelMatchesAt(nx, ny)) {
                        continue;
                    }
                    underMask->set(nx, ny);
                    next.emplace_back(nx, ny);
                }
            }
            front.swap(next);
        }
    }

    const std::uint8_t fillA = static_cast<std::uint8_t>((argb >> 24) & 0xFFu);
    const std::uint8_t rawR = static_cast<std::uint8_t>((argb >> 16) & 0xFFu);
    const std::uint8_t rawG = static_cast<std::uint8_t>((argb >> 8) & 0xFFu);
    const std::uint8_t rawB = static_cast<std::uint8_t>(argb & 0xFFu);
    const std::uint8_t fillR = pixel_math::mul255(rawR, fillA);
    const std::uint8_t fillG = pixel_math::mul255(rawG, fillA);
    const std::uint8_t fillB = pixel_math::mul255(rawB, fillA);
    const bool alphaLock = layers_[static_cast<std::size_t>(layerIdx)].alpha_lock;

    // Peindre dans la sélection : la zone remplie est multipliée par la couverture (sans sélection : inchangé).
    std::unique_ptr<SelectionMaskCache> selCache;
    if (!sel.whole) {
        selCache = std::make_unique<SelectionMaskCache>(sel);
    }

    UndoEntry undoEntry;
    std::vector<std::uint32_t> modifiedTiles;

    if (targetMask) {
        const LayerState& node = layers_[static_cast<std::size_t>(layerIdx)];
        const auto level = static_cast<std::uint8_t>(maskLevelColor(argb, false) & 0xFFu);
        std::vector<std::uint8_t> coverage(kMaskTileBytes);
        bool changed = false;
        for (int ty = 0; ty < tyCount; ++ty) {
            for (int tx = 0; tx < txCount; ++tx) {
                const TileBits* bits = outputMask->getTile(tx, ty);
                if (bits == nullptr) {
                    continue;
                }
                const std::uint8_t* selMask = nullptr;
                const SelectionTileKind selKind = selCache ? selCache->get(tx, ty, selMask) : SelectionTileKind::Full;
                if (selKind == SelectionTileKind::Empty) {
                    continue;
                }
                for (std::size_t p = 0; p < kTilePixels; ++p) {
                    const bool set = bits->get(static_cast<int>(p % kTileWidth), static_cast<int>(p / kTileWidth));
                    coverage[p] = !set ? 0 : (selKind == SelectionTileKind::Partial ? selMask[p] : 255);
                }
                changed = blendMaskTile(node, tx, ty, coverage.data(), level, fillA, undoEntry) || changed;
            }
        }
        if (changed) {
            if (recordUndo) {
                undoEntry.spilled = false;
                undoStack_.push_back(std::move(undoEntry));
                redoStack_.clear();
                enforceUndoLimits();
            }
            if (updateBackend && backendReady()) {
                syncBackendLayersAndComposites();
            }
        }
        return ES_OK;
    }

    for (int ty = 0; ty < tyCount; ++ty) {
        const int y0 = ty * kTileSize;
        const int y1 = std::min(ch, y0 + kTileSize);
        for (int tx = 0; tx < txCount; ++tx) {
            const TileBits* bits = outputMask->getTile(tx, ty);
            const TileBits* under = underMask ? underMask->getTile(tx, ty) : nullptr;
            if (bits == nullptr && under == nullptr) {
                continue;
            }
            const std::uint8_t* selMask = nullptr;
            SelectionTileKind selKind = SelectionTileKind::Full;
            if (selCache) {
                selKind = selCache->get(tx, ty, selMask);
                if (selKind == SelectionTileKind::Empty) {
                    continue;   // tuile hors de la sélection : ni modification ni instantané d'annulation
                }
            }
            const TileKey key = makeTileKey(refLid, static_cast<std::uint16_t>(tx), static_cast<std::uint16_t>(ty));
            if (recordUndo) {
                UndoTileSnapshot snap = captureSnapshotFromStore(key);
                undoEntry.ramBytes +=
                    (snap.kind == UndoTileSnapshot::Kind::Uniform) ? 4u : snap.data.size();
                undoEntry.tiles.push_back(std::move(snap));
            }

            tileStore_->read(key, scratchTileA_.data());
            const int x0 = tx * kTileSize;
            const int x1 = std::min(cw, x0 + kTileSize);
            for (int y = y0; y < y1; ++y) {
                const int ly = y - y0;
                for (int x = x0; x < x1; ++x) {
                    const int lx = x - x0;
                    const bool inside = bits != nullptr && bits->get(lx, ly);
                    if (!inside && (under == nullptr || !under->get(lx, ly))) {
                        continue;
                    }
                    std::uint8_t* dst = scratchTileA_.data() +
                        (static_cast<std::size_t>(ly) * kTileSize + static_cast<std::size_t>(lx)) * 4u;
                    std::uint8_t pa = fillA;
                    std::uint8_t pr = fillR;
                    std::uint8_t pg = fillG;
                    std::uint8_t pb = fillB;
                    if (selKind == SelectionTileKind::Partial) {
                        const std::uint8_t c = selMask[static_cast<std::size_t>(ly) * kTileSize +
                                                       static_cast<std::size_t>(lx)];
                        if (c == 0) {
                            continue;
                        }
                        if (c != 255) {
                            pa = pixel_math::mul255(fillA, c);
                            pr = pixel_math::mul255(rawR, pa);
                            pg = pixel_math::mul255(rawG, pa);
                            pb = pixel_math::mul255(rawB, pa);
                        }
                    }
                    if (!inside) {   // derrière le trait : il garde sa couleur
                        const auto room = static_cast<std::uint8_t>(255u - dst[3]);
                        const std::uint8_t behind[4] = {pr, pg, pb, pa};
                        for (int c = 0; c < 4; ++c) {
                            dst[c] = static_cast<std::uint8_t>(
                                std::min(255, dst[c] + pixel_math::mul255(behind[c], room)));
                        }
                    } else if (alphaLock) {
                        pixel_math::blendSourceOverAlphaLock(dst, pr, pg, pb, pa);
                    } else {
                        pixel_math::blendSourceOver(dst, pr, pg, pb, pa);
                    }
                }
            }

            tileStore_->write(key, scratchTileA_.data());
            dirtyKeys_.insert(key);
            modifiedTiles.push_back((static_cast<std::uint32_t>(ty) << 16) | static_cast<std::uint32_t>(tx));

            if (updateBackend && backendReady() && layerId == activeLayerId_) {
                backend_->uploadActiveTile(tx, ty,
                                           tileStore_->state(key) == TileState::Empty ? nullptr : scratchTileA_.data());
            }
        }
    }

    if (recordUndo && !undoEntry.tiles.empty()) {
        undoStack_.push_back(std::move(undoEntry));
        redoStack_.clear();
        enforceUndoLimits();
    }

    if (updateBackend && backendReady() && !modifiedTiles.empty()) {
        const int activeIdx = findLayerIndex(activeLayerId_);
        if (layerId == activeLayerId_) {
            if (finalMode_) {
                for (const std::uint32_t packed : modifiedTiles) {
                    updateFinalTile(static_cast<int>(packed & 0xFFFFu), static_cast<int>(packed >> 16));
                }
            }
        } else if (layerIdx < activeIdx) {
            rebuildComposite(RenderBackend::Composite::Below);
            syncActiveClipBase();
            if (finalMode_) {
                updateFinalTilesForRect(CanvasRect{0, 0, cw, ch});
            }
        } else if (finalMode_) {
            for (const std::uint32_t packed : modifiedTiles) {
                updateFinalTile(static_cast<int>(packed & 0xFFFFu), static_cast<int>(packed >> 16));
            }
        } else {
            rebuildComposite(RenderBackend::Composite::Above);
        }
    }

    return ES_OK;
}

int Engine::fill(float cx, float cy, std::uint32_t argb, float tolerance, int gapPx, bool referenceAll) {
    if (!docOpen_ || !tileStore_ || strokeActive_ || transform_.active || !deferredReplay_.empty()) {
        return ES_ERR_STATE;
    }
    if (!std::isfinite(cx) || !std::isfinite(cy) ||
        !std::isfinite(tolerance) || tolerance < 0.0f || tolerance > 1.0f ||
        gapPx < 0) {
        return ES_ERR_ARGUMENT;
    }
    const int seedX = static_cast<int>(std::floor(cx));
    const int seedY = static_cast<int>(std::floor(cy));
    if (seedX < 0 || seedX >= static_cast<int>(cfg_.canvas_w) ||
        seedY < 0 || seedY >= static_cast<int>(cfg_.canvas_h)) {
        return ES_ERR_ARGUMENT;
    }

    const bool maskTarget = editingMask();
    const std::uint32_t carrier = maskTarget ? editCarrier() : activeLayerId_;
    if (!maskTarget && isVectorLayer(carrier)) {
        return ES_ERR_UNSUPPORTED;
    }
    if (isProjectedLayer(carrier)) return ES_ERR_UNSUPPORTED;

    flushAndCollectReadbacks();

    FillPayload fp{};
    fp.layerId = carrier;
    fp.targetMask = maskTarget;
    fp.cx = cx;
    fp.cy = cy;
    fp.argb = argb;
    fp.tolerance = tolerance;
    fp.gapPx = gapPx;
    fp.referenceAll = referenceAll;
    fp.selection = selection_;   // peindre dans la sélection : v3 du FILL si une sélection existe
    fp.underPx = maskTarget ? 0 : static_cast<std::uint8_t>(fillUnderPx_);

    std::uint64_t seq = 0;
    const int jrc = appendJournal(RecordType::FILL, encodeFill(fp), &seq);
    if (jrc != ES_OK) {
        return jrc;
    }

    const int rc = executeFill(carrier, cx, cy, argb, tolerance, gapPx, referenceAll, true, true, selection_,
                               maskTarget, fp.underPx);
    if (rc != ES_OK) {
        return rc;
    }
    lastCompletedSeq_ = seq;
    return ES_OK;
}

int Engine::selectionMagicWand(float cx, float cy, float tolerance, int gapPx, bool referenceAll, int mode) {
    if (!docOpen_ || !tileStore_ || strokeActive_ || transform_.active || !deferredReplay_.empty()) {
        return ES_ERR_STATE;
    }
    if (!std::isfinite(cx) || !std::isfinite(cy) || !std::isfinite(tolerance) ||
        tolerance < 0.0f || tolerance > 1.0f || gapPx < 0) {
        return ES_ERR_ARGUMENT;
    }
    (void)gapPx;
    const int cw = static_cast<int>(cfg_.canvas_w);
    const int ch = static_cast<int>(cfg_.canvas_h);
    const int seedX = static_cast<int>(std::floor(cx));
    const int seedY = static_cast<int>(std::floor(cy));
    if (seedX < 0 || seedX >= cw || seedY < 0 || seedY >= ch) {
        return ES_ERR_ARGUMENT;
    }

    flushAndCollectReadbacks();

    const std::int32_t refSourceId = (!referenceAll && referenceLayerId_ >= 0 && findLayerIndex(referenceLayerId_) >= 0)
        ? referenceLayerId_
        : static_cast<std::int32_t>(activeLayerId_);
    const std::uint16_t refLid = static_cast<std::uint16_t>(refSourceId);
    const float tolScaled = tolerance * 255.0f + 1e-4f;

    RefTileCache refCache(cw, ch, [this, referenceAll, refLid](int tx, int ty, std::uint8_t* dst) {
        if (referenceAll) {
            composeTile(tx, ty, dst, false);
        } else {
            const TileKey k = makeTileKey(refLid, static_cast<std::uint16_t>(tx), static_cast<std::uint16_t>(ty));
            if (tileStore_->state(k) == TileState::Empty) {
                std::memset(dst, 0, kTileBytes);
            } else {
                tileStore_->read(k, dst);
            }
        }
    });

    std::uint8_t seedPx[4]{};
    refCache.readPixel(seedX, seedY, seedPx);
    auto pixelMatchesAt = [&](int x, int y) -> bool {
        if (x < 0 || x >= cw || y < 0 || y >= ch) return false;
        std::uint8_t px[4]{};
        refCache.readPixel(x, y, px);
        const int dr = std::abs(static_cast<int>(px[0]) - static_cast<int>(seedPx[0]));
        const int dg = std::abs(static_cast<int>(px[1]) - static_cast<int>(seedPx[1]));
        const int db = std::abs(static_cast<int>(px[2]) - static_cast<int>(seedPx[2]));
        const int da = std::abs(static_cast<int>(px[3]) - static_cast<int>(seedPx[3]));
        return static_cast<float>(std::max(std::max(dr, dg), std::max(db, da))) <= tolScaled;
    };

    const int txCount = static_cast<int>(tilesX_);
    const int tyCount = static_cast<int>(tilesY_);
    SparseTileBitmask filled(txCount, tyCount);

    struct Span { int y, x0, x1; };
    std::vector<Span> stack;
    stack.reserve(256);
    auto pushSpan = [&](int y, int x0, int x1) { stack.push_back(Span{y, x0, x1}); };

    int topY = seedY;
    int leftXAtTop = seedX;
    {
        int x0 = seedX;
        while (x0 > 0 && pixelMatchesAt(x0 - 1, seedY)) --x0;
        int x1 = seedX;
        while (x1 + 1 < cw && pixelMatchesAt(x1 + 1, seedY)) ++x1;
        for (int x = x0; x <= x1; ++x) filled.set(x, seedY);
        leftXAtTop = x0;
        pushSpan(seedY, x0, x1);
    }

    while (!stack.empty()) {
        const Span sp = stack.back();
        stack.pop_back();
        for (int ny : {sp.y - 1, sp.y + 1}) {
            if (ny < 0 || ny >= ch) continue;
            int x = sp.x0;
            while (x <= sp.x1) {
                while (x <= sp.x1 && (filled.get(x, ny) || !pixelMatchesAt(x, ny))) ++x;
                if (x > sp.x1) break;
                int x0 = x;
                while (x0 > 0 && !filled.get(x0 - 1, ny) && pixelMatchesAt(x0 - 1, ny)) --x0;
                int x1 = x;
                while (x1 + 1 < cw && !filled.get(x1 + 1, ny) && pixelMatchesAt(x1 + 1, ny)) ++x1;
                for (int px = x0; px <= x1; ++px) filled.set(px, ny);
                if (ny < topY || (ny == topY && x0 < leftXAtTop)) {
                    topY = ny;
                    leftXAtTop = x0;
                }
                pushSpan(ny, x0, x1);
                x = x1 + 1;
            }
        }
    }

    // Suivi du contour extérieur (sommets de grille) en sens horaire.
    auto isIn = [&](int x, int y) -> bool {
        return x >= 0 && x < cw && y >= 0 && y < ch && filled.get(x, y);
    };
    static constexpr int dx[4] = {1, 0, -1, 0};
    static constexpr int dy[4] = {0, 1, 0, -1};
    // Pixel à droite et à gauche de la direction `dir` partant du sommet (vx, vy) :
    auto rightPixelIn = [&](int vx, int vy, int dir) -> bool {
        switch (dir) {
        case 0: return isIn(vx, vy);       // Est : droite = (vx, vy)
        case 1: return isIn(vx - 1, vy);   // Sud : droite = (vx-1, vy)
        case 2: return isIn(vx - 1, vy - 1); // Ouest : droite = (vx-1, vy-1)
        default: return isIn(vx, vy - 1);  // Nord : droite = (vx, vy-1)
        }
    };
    auto leftPixelIn = [&](int vx, int vy, int dir) -> bool {
        return rightPixelIn(vx, vy, (dir + 3) & 3);
    };

    const int startVx = leftXAtTop;
    const int startVy = topY;
    int vx = startVx;
    int vy = startVy;
    int dir = 0; // Est : pixel rempli à droite (startVx, startVy), vide à gauche
    std::vector<float> poly;
    poly.reserve(512);
    const std::size_t maxSteps = static_cast<std::size_t>(cw + ch) * 8u + 64u;
    int lastDir = -1;
    for (std::size_t step = 0; step < maxSteps; ++step) {
        if (dir != lastDir) {
            poly.push_back(static_cast<float>(vx));
            poly.push_back(static_cast<float>(vy));
            lastDir = dir;
        }
        vx += dx[dir];
        vy += dy[dir];
        if (vx == startVx && vy == startVy && dir == 0) break;
        // Choisir la prochaine direction en gardant l'intérieur à droite.
        const int leftTurn = (dir + 3) & 3;
        if (rightPixelIn(vx, vy, leftTurn) && !leftPixelIn(vx, vy, leftTurn)) {
            dir = leftTurn;
        } else if (rightPixelIn(vx, vy, dir) && !leftPixelIn(vx, vy, dir)) {
            // continuer tout droit
        } else {
            dir = (dir + 1) & 3;
        }
    }
    if (poly.size() < 6u) {
        return ES_ERR_STATE;
    }
    if (poly.size() > 16000u) {
        const std::size_t stride = (poly.size() / 2u) / 8000u + 1u;
        std::vector<float> decimated;
        decimated.reserve(16000u);
        for (std::size_t i = 0; i + 1u < poly.size(); i += stride * 2u) {
            decimated.push_back(poly[i]);
            decimated.push_back(poly[i + 1u]);
        }
        poly.swap(decimated);
    }
    return selectionLasso(poly.data(), static_cast<int>(poly.size() / 2u), mode);
}

int Engine::selectionFromLayerAlpha(int layerId, int mode) {
    if (!docOpen_ || !tileStore_ || strokeActive_ || transform_.active || !deferredReplay_.empty()) {
        return ES_ERR_STATE;
    }
    if (mode < 0 || mode > 2) {
        return ES_ERR_ARGUMENT;
    }
    const std::uint32_t targetId = layerId <= 0 ? activeLayerId_ : static_cast<std::uint32_t>(layerId);
    const int layerIdx = findLayerIndex(targetId);
    if (layerIdx < 0) {
        return ES_ERR_ARGUMENT;
    }
    const LayerState& layer = layers_[static_cast<std::size_t>(layerIdx)];
    if (layer.isGroup() || layer.kind == ES_NODE_ADJUSTMENT) {
        return ES_ERR_ARGUMENT;
    }

    flushAndCollectReadbacks();

    const int cw = static_cast<int>(cfg_.canvas_w);
    const int ch = static_cast<int>(cfg_.canvas_h);
    const int txCount = static_cast<int>(tilesX_);
    const int tyCount = static_cast<int>(tilesY_);
    const bool projected = layer.requiresRasterProjection();
    const auto lid = static_cast<std::uint16_t>(layer.id);

    SparseTileBitmask filled(txCount, tyCount);
    std::vector<std::uint8_t> tileBuf(kTileBytes);
    std::size_t filledCount = 0u;
    for (int ty = 0; ty < tyCount; ++ty) {
        const int yBase = ty * kTileSize;
        const int h = std::min(kTileSize, ch - yBase);
        for (int tx = 0; tx < txCount; ++tx) {
            const TileKey k = makeTileKey(lid, static_cast<std::uint16_t>(tx), static_cast<std::uint16_t>(ty));
            if (!projected) {
                if (tileStore_->state(k) == TileState::Empty) continue;
                if (!tileStore_->read(k, tileBuf.data())) continue;
                applyLayerMask(k, tileBuf.data());
            } else {
                projectRasterLayerTile(layer, tx, ty, tileBuf.data());
            }
            const int xBase = tx * kTileSize;
            const int w = std::min(kTileSize, cw - xBase);
            TileBits* bits = nullptr;
            for (int ly = 0; ly < h; ++ly) {
                const std::uint8_t* row =
                    tileBuf.data() + static_cast<std::size_t>(ly) * static_cast<std::size_t>(kTileSize) * 4u;
                for (int lx = 0; lx < w; ++lx) {
                    if (row[static_cast<std::size_t>(lx) * 4u + 3u] >= 128u) {
                        if (!bits) bits = filled.getOrCreateTile(tx, ty);
                        bits->set(lx, ly);
                        ++filledCount;
                    }
                }
            }
        }
    }
    if (filledCount == 0u) {
        return ES_ERR_STATE;
    }

    auto isIn = [&](int x, int y) -> bool {
        return x >= 0 && x < cw && y >= 0 && y < ch && filled.get(x, y);
    };
    auto packEdge = [](int vx, int vy, int dir) -> std::uint64_t {
        return (static_cast<std::uint64_t>(static_cast<std::uint32_t>(vx)) << 34) |
               (static_cast<std::uint64_t>(static_cast<std::uint32_t>(vy)) << 2) |
               static_cast<std::uint64_t>(dir & 3);
    };

    static constexpr int dx[4] = {1, 0, -1, 0};
    static constexpr int dy[4] = {0, 1, 0, -1};
    // Arêtes unitaires orientées avec le pixel rempli à droite (îlots en sens horaire, trous en antihoraire).
    std::unordered_set<std::uint64_t> remainingEdges;
    std::vector<std::uint64_t> edgeOrder;
    auto addEdge = [&](int vx, int vy, int dir) {
        const std::uint64_t key = packEdge(vx, vy, dir);
        remainingEdges.insert(key);
        edgeOrder.push_back(key);
    };

    for (int ty = 0; ty < tyCount; ++ty) {
        const int yBase = ty * kTileSize;
        const int h = std::min(kTileSize, ch - yBase);
        for (int tx = 0; tx < txCount; ++tx) {
            const TileBits* bits = filled.getTile(tx, ty);
            if (!bits) continue;
            const int xBase = tx * kTileSize;
            const int w = std::min(kTileSize, cw - xBase);
            for (int ly = 0; ly < h; ++ly) {
                const int y = yBase + ly;
                for (int lx = 0; lx < w; ++lx) {
                    if (!bits->get(lx, ly)) continue;
                    const int x = xBase + lx;
                    if (!isIn(x, y - 1)) addEdge(x, y, 0);
                    if (!isIn(x + 1, y)) addEdge(x + 1, y, 1);
                    if (!isIn(x, y + 1)) addEdge(x + 1, y + 1, 2);
                    if (!isIn(x - 1, y)) addEdge(x, y + 1, 3);
                }
            }
        }
    }

    struct Loop {
        std::vector<float> xy;
        double absArea2 = 0.0;
        bool isOuter = true;
    };
    std::vector<Loop> loops;
    const std::size_t maxSteps = edgeOrder.size() + 4u;
    for (std::uint64_t startKey : edgeOrder) {
        if (remainingEdges.find(startKey) == remainingEdges.end()) continue;
        const int startDir = static_cast<int>(startKey & 3u);
        const int startVy = static_cast<int>((startKey >> 2) & 0xFFFFFFFFu);
        const int startVx = static_cast<int>(startKey >> 34);
        int vx = startVx;
        int vy = startVy;
        int dir = startDir;
        int lastDir = -1;
        std::vector<float> poly;
        for (std::size_t step = 0; step < maxSteps; ++step) {
            const std::uint64_t curKey = packEdge(vx, vy, dir);
            if (!remainingEdges.erase(curKey)) break;
            if (dir != lastDir) {
                poly.push_back(static_cast<float>(vx));
                poly.push_back(static_cast<float>(vy));
                lastDir = dir;
            }
            vx += dx[dir];
            vy += dy[dir];
            if (vx == startVx && vy == startVy) {
                if (remainingEdges.find(startKey) == remainingEdges.end()) {
                    // Boucle fermée sur l'arête de départ : retirer le sommet initial s'il est colinéaire.
                    if (lastDir == startDir && poly.size() >= 8u) {
                        poly.erase(poly.begin(), poly.begin() + 2);
                    }
                    break;
                }
            }
            const int candidates[3] = {(dir + 3) & 3, dir, (dir + 1) & 3};
            int nextDir = -1;
            for (int c : candidates) {
                if (remainingEdges.find(packEdge(vx, vy, c)) != remainingEdges.end()) {
                    nextDir = c;
                    break;
                }
            }
            if (nextDir < 0) break;
            dir = nextDir;
        }
        if (poly.size() < 6u) continue;
        const std::size_t n = poly.size() / 2u;
        double area2 = 0.0;
        for (std::size_t i = 0; i < n; ++i) {
            const std::size_t j = (i + 1u) % n;
            area2 += static_cast<double>(poly[2u * i]) * static_cast<double>(poly[2u * j + 1u]) -
                     static_cast<double>(poly[2u * j]) * static_cast<double>(poly[2u * i + 1u]);
        }
        if (std::abs(area2) < 1e-3) continue;
        loops.push_back(Loop{std::move(poly), std::abs(area2), area2 > 0.0});
    }
    if (loops.empty()) {
        return ES_ERR_STATE;
    }

    // Tri par aire décroissante : garantit l'imbrication exacte (îlot > trou > îlot interne).
    std::stable_sort(loops.begin(), loops.end(), [](const Loop& a, const Loop& b) {
        return a.absArea2 > b.absArea2;
    });

    if (mode == 2 && selection_.whole) {
        return ES_OK;
    }
    const bool replaceFresh = (mode == 0 || selection_.whole);
    const std::size_t maxPolys = replaceFresh
        ? kSelectionMaxPolygons
        : (selection_.polys.size() < kSelectionMaxPolygons ? kSelectionMaxPolygons - selection_.polys.size() : 0u);
    if (maxPolys == 0u) {
        return ES_ERR_STATE;
    }
    if (loops.size() > maxPolys) {
        loops.resize(maxPolys);
    }

    const std::size_t existingPts = replaceFresh ? 0u : selection_.pointCount();
    if (existingPts >= kSelectionMaxPoints) {
        return ES_ERR_STATE;
    }
    const std::size_t pointBudget = kSelectionMaxPoints - existingPts;
    std::size_t totalPts = 0u;
    for (const Loop& lp : loops) totalPts += lp.xy.size() / 2u;
    if (totalPts > pointBudget) {
        const std::size_t perLoopCap = std::max<std::size_t>(3u, pointBudget / loops.size());
        for (Loop& lp : loops) {
            const std::size_t n = lp.xy.size() / 2u;
            if (n <= perLoopCap) continue;
            const std::size_t stride = (n + perLoopCap - 1u) / perLoopCap;
            std::vector<float> decimated;
            decimated.reserve(perLoopCap * 2u);
            for (std::size_t i = 0; i < n && decimated.size() / 2u < perLoopCap; i += stride) {
                decimated.push_back(lp.xy[2u * i]);
                decimated.push_back(lp.xy[2u * i + 1u]);
            }
            if (decimated.size() >= 6u) lp.xy.swap(decimated);
        }
        // Ultime garde-fou si des boucles très courtes dépassent encore le budget.
        std::size_t used = 0u;
        std::size_t keep = 0u;
        for (; keep < loops.size(); ++keep) {
            const std::size_t n = loops[keep].xy.size() / 2u;
            if (used + n > pointBudget) break;
            used += n;
        }
        if (keep == 0u) return ES_ERR_STATE;
        loops.resize(keep);
    }

    SelectionDesc target = replaceFresh ? SelectionDesc{} : selection_;
    target.whole = false;
    if (replaceFresh) {
        target.invert = false;
        target.featherPx = 0.0f;
        target.expandPx = 0.0f;
        target.polys.clear();
    }
    for (Loop& lp : loops) {
        SelectionPolygon p;
        // En mode 2 (retirer) sur une sélection existante, les îlots retirent ; ignorer les trous évite d'ajouter.
        if (mode == 2 && !replaceFresh && !lp.isOuter) continue;
        const bool add = (mode == 2 && !replaceFresh) ? false : lp.isOuter;
        p.mode = (add != target.invert) ? kSelectionModeAdd : kSelectionModeSubtract;
        p.xy = std::move(lp.xy);
        target.polys.push_back(std::move(p));
    }
    if (target.polys.empty()) {
        return ES_ERR_STATE;
    }
    selection_ = std::move(target);
    refreshSelectionVeil();
    return ES_OK;
}

void Engine::clearLiquifySession() noexcept {
    discardLiquifyPreview();
    liquifySessionActive_ = false;
    liquifyLayerId_ = 0;
    liquifyRefTiles_.clear();
    liquifyRefBytes_ = 0;
}

int Engine::liquifyBeginSession() {
    if (!docOpen_ || !tileStore_ || strokeActive_ || transform_.active || !deferredReplay_.empty()) {
        return ES_ERR_STATE;
    }
    if (isProjectedLayer(activeLayerId_)) return ES_ERR_UNSUPPORTED;
    const int layerIdx = findLayerIndex(activeLayerId_);
    if (layerIdx < 0 || layers_[static_cast<std::size_t>(layerIdx)].isGroup() ||
        layers_[static_cast<std::size_t>(layerIdx)].kind == ES_NODE_ADJUSTMENT) {
        return ES_ERR_STATE;
    }
    if (isVectorLayer(activeLayerId_)) {
        return ES_ERR_UNSUPPORTED;
    }
    flushAndCollectReadbacks();
    clearLiquifySession();

    const std::size_t maxBytes = std::max<std::size_t>(kTileBytes * 4u, undoRamBytesMax_);
    const std::uint16_t lid = static_cast<std::uint16_t>(activeLayerId_);
    for (std::uint16_t ty = 0; ty < tilesY_; ++ty) {
        for (std::uint16_t tx = 0; tx < tilesX_; ++tx) {
            const TileKey k = makeTileKey(lid, tx, ty);
            if (tileStore_->state(k) == TileState::Empty) {
                continue;
            }
            UndoTileSnapshot snap = captureSnapshotFromStore(k);
            const std::size_t bytes =
                (snap.kind == UndoTileSnapshot::Kind::Uniform) ? 4u : snap.data.size();
            if (liquifyRefBytes_ + bytes > maxBytes) {
                clearLiquifySession();
                return ES_ERR_MEMORY;
            }
            liquifyRefBytes_ += bytes;
            liquifyRefTiles_.emplace(k, std::move(snap));
        }
    }
    liquifySessionActive_ = true;
    liquifyLayerId_ = activeLayerId_;
    return ES_OK;
}

int Engine::liquifyEndSession() {
    clearLiquifySession();
    return ES_OK;
}

int Engine::checkLiquify(int mode, float radiusPx, float strength, const float* xy, const float* pressure,
                         int nPoints) const {
    if (!docOpen_ || !tileStore_ || strokeActive_ || transform_.active || !deferredReplay_.empty()) {
        return ES_ERR_STATE;
    }
    if (mode < 0 || mode > 4 || !std::isfinite(radiusPx) || radiusPx <= 1.0f ||
        !std::isfinite(strength) || xy == nullptr || nPoints <= 0 || nPoints > 20000) {
        return ES_ERR_ARGUMENT;
    }
    if (isProjectedLayer(activeLayerId_)) return ES_ERR_UNSUPPORTED;
    const int layerIdx = findLayerIndex(activeLayerId_);
    if (layerIdx < 0) return ES_ERR_STATE;
    if (isVectorLayer(activeLayerId_)) return ES_ERR_UNSUPPORTED;
    if (layers_[static_cast<std::size_t>(layerIdx)].alpha_lock) {
        return ES_ERR_STATE;
    }
    for (int i = 0; i < nPoints * 2; ++i) {
        if (!std::isfinite(xy[i])) return ES_ERR_ARGUMENT;
    }
    for (int i = 0; pressure != nullptr && i < nPoints; ++i) {
        if (!(pressure[i] >= 0.0f && pressure[i] <= 1.0f)) return ES_ERR_ARGUMENT;
    }
    return ES_OK;
}

int Engine::liquifyStroke(int mode, float radiusPx, float strength, const float* xy, int nPoints,
                          const float* pressure) {
    discardLiquifyPreview();
    const int checked = checkLiquify(mode, radiusPx, strength, xy, pressure, nPoints);
    if (checked != ES_OK) return checked;
    if (mode == 4 && (!liquifySessionActive_ || liquifyLayerId_ != activeLayerId_)) {
        return ES_OK;   // hors session : repli sûr sans effet
    }

    flushAndCollectReadbacks();

    LiquifyRecord rec{};
    rec.layerId = activeLayerId_;
    rec.mode = static_cast<std::uint8_t>(mode);
    rec.radiusPx = std::clamp(radiusPx, 4.0f, 512.0f);
    rec.strength = std::clamp(strength, 0.01f, 1.0f);
    rec.xy.assign(xy, xy + nPoints * 2);
    // Au doigt (pression 1 partout), l'enregistrement reste celui d'avant la pression.
    if (pressure != nullptr && std::any_of(pressure, pressure + nPoints, [](float p) { return p != 1.0f; })) {
        rec.pressure.assign(pressure, pressure + nPoints);
    }
    rec.selection = selection_;

    if (mode == 4) {
        const int cw = static_cast<int>(cfg_.canvas_w);
        const int ch = static_cast<int>(cfg_.canvas_h);
        float minX = rec.xy[0], maxX = rec.xy[0];
        float minY = rec.xy[1], maxY = rec.xy[1];
        for (int i = 1; i < nPoints; ++i) {
            minX = std::min(minX, rec.xy[2 * i]);
            maxX = std::max(maxX, rec.xy[2 * i]);
            minY = std::min(minY, rec.xy[2 * i + 1]);
            maxY = std::max(maxY, rec.xy[2 * i + 1]);
        }
        const int bx0 = std::max(0, static_cast<int>(std::floor(minX - rec.radiusPx - 2.0f)));
        const int by0 = std::max(0, static_cast<int>(std::floor(minY - rec.radiusPx - 2.0f)));
        const int bx1 = std::min(cw, static_cast<int>(std::ceil(maxX + rec.radiusPx + 2.0f)));
        const int by1 = std::min(ch, static_cast<int>(std::ceil(maxY + rec.radiusPx + 2.0f)));
        if (bx0 < bx1 && by0 < by1) {
            const int tx0 = bx0 / kTileSize;
            const int ty0 = by0 / kTileSize;
            const int tx1 = (bx1 - 1) / kTileSize;
            const int ty1 = (by1 - 1) / kTileSize;
            const std::uint16_t lid = static_cast<std::uint16_t>(activeLayerId_);
            std::vector<std::uint8_t> tmpPx;
            for (int ty = ty0; ty <= ty1; ++ty) {
                for (int tx = tx0; tx <= tx1; ++tx) {
                    const TileKey k = makeTileKey(lid, static_cast<std::uint16_t>(tx), static_cast<std::uint16_t>(ty));
                    const auto it = liquifyRefTiles_.find(k);
                    if (it == liquifyRefTiles_.end()) {
                        continue;
                    }
                    TilePatchEntry te{};
                    te.tx = static_cast<std::uint16_t>(tx);
                    te.ty = static_cast<std::uint16_t>(ty);
                    const UndoTileSnapshot& snap = it->second;
                    if (snap.kind == UndoTileSnapshot::Kind::Empty) {
                        te.kind = 0u;
                    } else if (snap.kind == UndoTileSnapshot::Kind::Uniform) {
                        te.kind = 1u;
                        te.uniform = snap.uniformColor;
                    } else if (snap.kind == UndoTileSnapshot::Kind::Compressed) {
                        te.kind = 2u;
                        te.data = snap.data;
                    } else if (snap.kind == UndoTileSnapshot::Kind::Raw) {
                        te.kind = 3u;
                        te.data = snap.data;
                    } else {
                        bool isEmpty = false;
                        if (!decodeSnapshotToPixels(snap, tmpPx, isEmpty)) {
                            return ES_ERR_CORRUPTED;
                        }
                        te.kind = isEmpty ? 0u : 3u;
                        if (!isEmpty) te.data = tmpPx;
                    }
                    rec.refTiles.push_back(std::move(te));
                }
            }
            if (rec.refTiles.empty()) {
                // Garantit version 2 au journal même si toutes les tuiles de référence étaient transparentes.
                TilePatchEntry emptyRef{};
                emptyRef.tx = static_cast<std::uint16_t>(tx0);
                emptyRef.ty = static_cast<std::uint16_t>(ty0);
                emptyRef.kind = 0u;
                rec.refTiles.push_back(emptyRef);
            }
        }
    }

    std::uint64_t seq = 0;
    const int jrc = appendJournal(RecordType::LIQUIFY, encodeLiquify(rec), &seq);
    if (jrc != ES_OK) return jrc;

    const int rc = executeLiquify(rec, true, true);
    if (rc != ES_OK) return rc;
    lastCompletedSeq_ = seq;
    return ES_OK;
}

int Engine::executeLiquify(const LiquifyRecord& rec, bool recordUndo, bool updateBackend) {
    noteSourceEdit(rec.layerId);
    const int layerIdx = findLayerIndex(rec.layerId);
    if (layerIdx < 0) return ES_ERR_CORRUPTED;
    const std::uint16_t lid = static_cast<std::uint16_t>(rec.layerId);
    const int cw = static_cast<int>(cfg_.canvas_w);
    const int ch = static_cast<int>(cfg_.canvas_h);
    const int nPts = static_cast<int>(rec.xy.size() / 2u);
    if (nPts <= 0) return ES_OK;

    float minX = rec.xy[0], maxX = rec.xy[0];
    float minY = rec.xy[1], maxY = rec.xy[1];
    for (int i = 1; i < nPts; ++i) {
        minX = std::min(minX, rec.xy[2 * i]);
        maxX = std::max(maxX, rec.xy[2 * i]);
        minY = std::min(minY, rec.xy[2 * i + 1]);
        maxY = std::max(maxY, rec.xy[2 * i + 1]);
    }
    const float R = rec.radiusPx;
    const int bx0 = std::max(0, static_cast<int>(std::floor(minX - R - 2.0f)));
    const int by0 = std::max(0, static_cast<int>(std::floor(minY - R - 2.0f)));
    const int bx1 = std::min(cw, static_cast<int>(std::ceil(maxX + R + 2.0f)));
    const int by1 = std::min(ch, static_cast<int>(std::ceil(maxY + R + 2.0f)));
    if (bx0 >= bx1 || by0 >= by1) return ES_OK;

    const int tx0 = bx0 / kTileSize;
    const int ty0 = by0 / kTileSize;
    const int tx1 = (bx1 - 1) / kTileSize;
    const int ty1 = (by1 - 1) / kTileSize;

    const int cacheCols = tx1 - tx0 + 1;
    const int cacheRows = ty1 - ty0 + 1;
    std::vector<std::vector<std::uint8_t>> srcTiles(static_cast<std::size_t>(cacheCols) * cacheRows);

    if (rec.mode == 4u) {
        if (rec.refTiles.empty() && (!liquifySessionActive_ || liquifyLayerId_ != rec.layerId)) {
            return ES_OK;
        }
        // Pour Reconstruct, srcTiles contient les tuiles de référence (avant session).
        if (!rec.refTiles.empty()) {
            for (const TilePatchEntry& te : rec.refTiles) {
                if (te.tx < tx0 || te.tx > tx1 || te.ty < ty0 || te.ty > ty1) {
                    continue;
                }
                auto& buf = srcTiles[static_cast<std::size_t>(te.ty - ty0) * cacheCols + (te.tx - tx0)];
                if (te.kind == 0u) {
                    buf.clear();
                } else if (te.kind == 1u) {
                    buf.resize(kTileBytes);
                    for (std::size_t i = 0; i < kTileBytes; i += 4u) {
                        std::memcpy(buf.data() + i, &te.uniform, 4u);
                    }
                } else if (te.kind == 2u) {
                    buf.resize(kTileBytes);
                    const int dec = LZ4_decompress_safe(
                        reinterpret_cast<const char*>(te.data.data()),
                        reinterpret_cast<char*>(buf.data()),
                        static_cast<int>(te.data.size()),
                        static_cast<int>(kTileBytes));
                    if (dec != static_cast<int>(kTileBytes)) {
                        return ES_ERR_CORRUPTED;
                    }
                } else if (te.kind == 3u && te.data.size() == kTileBytes) {
                    buf = te.data;
                } else {
                    return ES_ERR_CORRUPTED;
                }
            }
        } else {
            for (int ty = ty0; ty <= ty1; ++ty) {
                for (int tx = tx0; tx <= tx1; ++tx) {
                    const TileKey k = makeTileKey(lid, static_cast<std::uint16_t>(tx), static_cast<std::uint16_t>(ty));
                    const auto it = liquifyRefTiles_.find(k);
                    if (it == liquifyRefTiles_.end()) continue;
                    bool isEmpty = false;
                    auto& buf = srcTiles[static_cast<std::size_t>(ty - ty0) * cacheCols + (tx - tx0)];
                    if (!decodeSnapshotToPixels(it->second, buf, isEmpty)) {
                        return ES_ERR_CORRUPTED;
                    }
                    if (isEmpty) buf.clear();
                }
            }
        }
    } else {
        // Cache en lecture seule des tuiles source dans le rectangle affecté (avant modification).
        for (int ty = ty0; ty <= ty1; ++ty) {
            for (int tx = tx0; tx <= tx1; ++tx) {
                const TileKey k = makeTileKey(lid, static_cast<std::uint16_t>(tx), static_cast<std::uint16_t>(ty));
                if (tileStore_->state(k) != TileState::Empty) {
                    auto& buf = srcTiles[static_cast<std::size_t>(ty - ty0) * cacheCols + (tx - tx0)];
                    buf.resize(kTileBytes);
                    tileStore_->read(k, buf.data());
                }
            }
        }
    }

    const liquify::Job job{rec.mode, R, rec.strength, rec.xy.data(),
                           rec.pressure.empty() ? nullptr : rec.pressure.data(), nPts};
    const liquify::Window win{cw, ch, tx0, ty0, tx1, ty1};
    auto source = [&](int tx, int ty) -> const std::uint8_t* {
        const auto& buf = srcTiles[static_cast<std::size_t>(ty - ty0) * cacheCols + (tx - tx0)];
        return buf.empty() ? nullptr : buf.data();
    };

    SelectionMaskCache selCache(rec.selection);
    UndoEntry undoEntry;
    undoEntry.layerIndex = layerIdx;
    std::vector<std::uint8_t> dstTile(kTileBytes);
    std::vector<std::uint32_t> modifiedTiles;

    for (int ty = ty0; ty <= ty1; ++ty) {
        for (int tx = tx0; tx <= tx1; ++tx) {
            const std::uint8_t* selMask = nullptr;
            const SelectionTileKind sk = selCache.get(tx, ty, selMask);
            if (sk == SelectionTileKind::Empty) continue;

            const auto& orig = srcTiles[static_cast<std::size_t>(ty - ty0) * cacheCols + (tx - tx0)];
            if (rec.mode == 4u) {
                const TileKey curKey = makeTileKey(lid, static_cast<std::uint16_t>(tx), static_cast<std::uint16_t>(ty));
                if (tileStore_->state(curKey) == TileState::Empty) {
                    std::memset(dstTile.data(), 0, kTileBytes);
                } else {
                    tileStore_->read(curKey, dstTile.data());
                }
            } else if (orig.empty()) {
                std::memset(dstTile.data(), 0, kTileBytes);
            } else {
                std::memcpy(dstTile.data(), orig.data(), kTileBytes);
            }

            const int ox = tx * kTileSize;
            const int oy = ty * kTileSize;
            const int rx0 = std::max(ox, bx0) - ox;
            const int ry0 = std::max(oy, by0) - oy;
            const int rx1 = std::min(ox + kTileSize, bx1) - ox;
            const int ry1 = std::min(oy + kTileSize, by1) - oy;
            bool tileChanged = false;

            for (int ly = ry0; ly < ry1; ++ly) {
                for (int lx = rx0; lx < rx1; ++lx) {
                    const std::uint8_t sm = (sk == SelectionTileKind::Full)
                        ? 255u
                        : selMask[static_cast<std::size_t>(ly) * kTileSize + lx];
                    if (sm == 0u) continue;

                    const std::size_t p = (static_cast<std::size_t>(ly) * kTileSize + lx) * 4u;
                    std::uint8_t sampled[4];
                    static constexpr std::uint8_t kClear[4] = {0, 0, 0, 0};
                    liquify::pixel(job, win, ox + lx, oy + ly, dstTile.data() + p,
                                   orig.empty() ? kClear : orig.data() + p, sm, source, sampled);
                    if (std::memcmp(dstTile.data() + p, sampled, 4u) != 0) {
                        std::memcpy(dstTile.data() + p, sampled, 4u);
                        tileChanged = true;
                    }
                }
            }

            if (tileChanged) {
                const TileKey key = makeTileKey(lid, static_cast<std::uint16_t>(tx), static_cast<std::uint16_t>(ty));
                if (recordUndo) {
                    UndoTileSnapshot snap = captureSnapshotFromStore(key);
                    undoEntry.ramBytes +=
                        (snap.kind == UndoTileSnapshot::Kind::Uniform) ? 4u : snap.data.size();
                    undoEntry.tiles.push_back(std::move(snap));
                }
                tileStore_->write(key, dstTile.data());
                dirtyKeys_.insert(key);
                modifiedTiles.push_back((static_cast<std::uint32_t>(ty) << 16) | static_cast<std::uint32_t>(tx));
                if (updateBackend && backendReady() && rec.layerId == activeLayerId_) {
                    backend_->uploadActiveTile(
                        tx, ty, tileStore_->state(key) == TileState::Empty ? nullptr : dstTile.data());
                }
            }
        }
    }

    if (recordUndo && !undoEntry.tiles.empty()) {
        undoStack_.push_back(std::move(undoEntry));
        redoStack_.clear();
        enforceUndoLimits();
    }
    if (updateBackend && backendReady() && !modifiedTiles.empty()) {
        const int activeIdx = findLayerIndex(activeLayerId_);
        if (rec.layerId == activeLayerId_) {
            if (finalMode_) {
                for (const std::uint32_t packed : modifiedTiles) {
                    updateFinalTile(static_cast<int>(packed & 0xFFFFu), static_cast<int>(packed >> 16));
                }
            }
        } else if (layerIdx < activeIdx) {
            rebuildComposite(RenderBackend::Composite::Below);
            syncActiveClipBase();
            if (finalMode_) updateFinalTilesForRect(CanvasRect{0, 0, cw, ch});
        } else if (finalMode_) {
            for (const std::uint32_t packed : modifiedTiles) {
                updateFinalTile(static_cast<int>(packed & 0xFFFFu), static_cast<int>(packed >> 16));
            }
        } else {
            rebuildComposite(RenderBackend::Composite::Above);
        }
    }
    return ES_OK;
}

// --- Import d'image -----------------------------------------------------------------------------

int Engine::executeImportImage(const std::uint8_t* rgba, int w, int h, int mode,
                               std::uint32_t layerId, std::int32_t insertIndex, bool updateBackend, int x, int y,
                               std::uint64_t flatIndexSeq) {
    if (rgba == nullptr || w <= 0 || h <= 0) {
        return ES_ERR_ARGUMENT;
    }
    if (insertIndex < 0 || insertIndex > static_cast<std::int32_t>(layers_.size())) {
        return ES_ERR_ARGUMENT;
    }
    if (layerId == 0 || layerId > 0xFFFFu || findLayerIndex(layerId) >= 0) {
        return ES_ERR_ARGUMENT;
    }

    const int cw = static_cast<int>(cfg_.canvas_w);
    const int ch = static_cast<int>(cfg_.canvas_h);
    const bool positioned = x >= 0 && y >= 0;
    if (positioned && (w > cw || h > ch || x > cw - w || y > ch - h)) {
        return ES_ERR_ARGUMENT;
    }

    // Conversion source en prémultiplié (avec extraction du trait si demandée).
    std::vector<std::uint8_t> srcPremul(static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 4u);
    const std::size_t pxCount = static_cast<std::size_t>(w) * static_cast<std::size_t>(h);
    if (mode == ES_IMPORT_EXTRACT_LINE) {
        constexpr float kThreshold = 0.25f;
        constexpr float kDarken = 0.55f;
        for (std::size_t i = 0; i < pxCount; ++i) {
            const std::uint8_t* s = rgba + i * 4u;
            const float r = static_cast<float>(s[0]) / 255.0f;
            const float g = static_cast<float>(s[1]) / 255.0f;
            const float b = static_cast<float>(s[2]) / 255.0f;
            const float a = static_cast<float>(s[3]) / 255.0f;
            const float lum = 0.2126f * r + 0.7152f * g + 0.0722f * b;
            const float lineA = std::clamp((1.0f - lum - kThreshold) / (1.0f - kThreshold), 0.0f, 1.0f) * a;
            std::uint8_t* d = srcPremul.data() + i * 4u;
            d[0] = pixel_math::floatToByte(r * kDarken * lineA);
            d[1] = pixel_math::floatToByte(g * kDarken * lineA);
            d[2] = pixel_math::floatToByte(b * kDarken * lineA);
            d[3] = pixel_math::floatToByte(lineA);
        }
    } else {
        for (std::size_t i = 0; i < pxCount; ++i) {
            formats::straightToPremul(rgba + i * 4u, srcPremul.data() + i * 4u);
        }
    }

    LayerState ls;
    ls.id = layerId;
    ls.flat_index_seq = flatIndexSeq;
    ls.order = insertIndex;
    ls.opacity = 1.0f;
    ls.blend_mode = ES_BLEND_NORMAL;
    ls.visible = true;
    ls.alpha_lock = false;
    ls.clip = false;
    // Inséré au-dessus du calque actif : même parent que lui.
    if (insertIndex > 0 && !layers_[static_cast<std::size_t>(insertIndex - 1)].isGroup()) {
        ls.parent_id = layers_[static_cast<std::size_t>(insertIndex - 1)].parent_id;
    }
    layers_.insert(layers_.begin() + insertIndex, ls);
    normalizeLayerTree(layers_);
    nextLayerId_ = std::max(nextLayerId_, layerId + 1u);

    const double scale = std::min(static_cast<double>(cw) / static_cast<double>(w),
                                  static_cast<double>(ch) / static_cast<double>(h));
    const int dstW = positioned ? w : std::clamp(static_cast<int>(std::lround(static_cast<double>(w) * scale)), 1, cw);
    const int dstH = positioned ? h : std::clamp(static_cast<int>(std::lround(static_cast<double>(h) * scale)), 1, ch);
    const int offX = positioned ? x : (cw - dstW) / 2;
    const int offY = positioned ? y : (ch - dstH) / 2;

    const int tx0 = offX / kTileSize;
    const int ty0 = offY / kTileSize;
    const int tx1 = (offX + dstW - 1) / kTileSize;
    const int ty1 = (offY + dstH - 1) / kTileSize;
    const std::uint16_t lid = static_cast<std::uint16_t>(layerId);

    for (int ty = ty0; ty <= ty1; ++ty) {
        const int cy0 = std::max(offY, ty * kTileSize);
        const int cy1 = std::min(offY + dstH, (ty + 1) * kTileSize);
        for (int tx = tx0; tx <= tx1; ++tx) {
            const int cx0 = std::max(offX, tx * kTileSize);
            const int cx1 = std::min(offX + dstW, (tx + 1) * kTileSize);
            std::memset(scratchTileA_.data(), 0, kTileBytes);

            for (int cy = cy0; cy < cy1; ++cy) {
                const double sy = ((static_cast<double>(cy - offY) + 0.5) * static_cast<double>(h)) /
                                  static_cast<double>(dstH) - 0.5;
                const double syClamped = std::clamp(sy, 0.0, static_cast<double>(h - 1));
                const int iy0 = static_cast<int>(std::floor(syClamped));
                const int iy1 = std::min(h - 1, iy0 + 1);
                const float fy = static_cast<float>(syClamped - static_cast<double>(iy0));
                const int ly = cy - ty * kTileSize;

                for (int cx = cx0; cx < cx1; ++cx) {
                    const double sx = ((static_cast<double>(cx - offX) + 0.5) * static_cast<double>(w)) /
                                      static_cast<double>(dstW) - 0.5;
                    const double sxClamped = std::clamp(sx, 0.0, static_cast<double>(w - 1));
                    const int ix0 = static_cast<int>(std::floor(sxClamped));
                    const int ix1 = std::min(w - 1, ix0 + 1);
                    const float fx = static_cast<float>(sxClamped - static_cast<double>(ix0));
                    const int lx = cx - tx * kTileSize;

                    const std::uint8_t* p00 = srcPremul.data() + (static_cast<std::size_t>(iy0) * w + ix0) * 4u;
                    const std::uint8_t* p10 = srcPremul.data() + (static_cast<std::size_t>(iy0) * w + ix1) * 4u;
                    const std::uint8_t* p01 = srcPremul.data() + (static_cast<std::size_t>(iy1) * w + ix0) * 4u;
                    const std::uint8_t* p11 = srcPremul.data() + (static_cast<std::size_t>(iy1) * w + ix1) * 4u;

                    std::uint8_t* dst = scratchTileA_.data() +
                        (static_cast<std::size_t>(ly) * kTileSize + static_cast<std::size_t>(lx)) * 4u;
                    for (int c = 0; c < 4; ++c) {
                        const float top = static_cast<float>(p00[c]) +
                                          (static_cast<float>(p10[c]) - static_cast<float>(p00[c])) * fx;
                        const float bot = static_cast<float>(p01[c]) +
                                          (static_cast<float>(p11[c]) - static_cast<float>(p01[c])) * fx;
                        const float val = top + (bot - top) * fy;
                        dst[c] = pixel_math::clampByte(static_cast<std::uint32_t>(std::max(0.0f, val + 0.5f)));
                    }
                }
            }

            const TileKey key = makeTileKey(lid, static_cast<std::uint16_t>(tx), static_cast<std::uint16_t>(ty));
            if (!isTileAllZero(scratchTileA_.data())) {
                tileStore_->write(key, scratchTileA_.data());
            }
            dirtyKeys_.insert(key);
        }
    }

    if (positioned) {
        UndoEntry entry;
        entry.layerChange = LayerChange::Remove;
        entry.layerState.id = layerId;
        undoStack_.push_back(std::move(entry));
        redoStack_.clear();
        enforceUndoLimits();
    }

    if (updateBackend && backendReady()) {
        syncBackendLayersAndComposites();
    }
    return ES_OK;
}

int Engine::replayImportRecord(const ImportPayload& imp, std::uint64_t seq) {
    const std::string& baseDir = assetSourceDir_.empty() ? docDir_ : assetSourceDir_;
    const std::string fullPath = detail::joinPath(baseDir, imp.assetPath);
    formats::FileByteSource src(fullPath);
    if (!src.isOpen()) {
        return ES_ERR_IO;
    }

    formats::PngStreamReader reader;
    formats::FormatStatus st = reader.begin(src);
    if (!st.ok) {
        return formatErrorToEs(st.error);
    }

    const int w = reader.width();
    const int h = reader.height();
    std::vector<std::uint8_t> rgba(static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 4u);
    for (int y = 0; y < h; ++y) {
        st = reader.readRow(rgba.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(w) * 4u);
        if (!st.ok) {
            return formatErrorToEs(st.error);
        }
    }
    st = reader.finish();
    if (!st.ok) {
        return formatErrorToEs(st.error);
    }

    struct stat indexed {};
    const auto expected = "assets/import_" + std::to_string(seq) + ".png";
    const bool hasIndices = imp.assetPath == expected && ::stat((fullPath + ".indices").c_str(), &indexed) == 0 &&
                            S_ISREG(indexed.st_mode);
    return executeImportImage(rgba.data(), w, h, imp.mode, imp.layerId, imp.insertIndex,
                              backendReady(), imp.x, imp.y, hasIndices ? seq : 0);
}

int Engine::importImage(const std::uint8_t* rgba, int w, int h, int mode, int x, int y,
                        const FlatIndexHeader* indexHeader, const std::vector<std::uint8_t>* labels) {
    if (!docOpen_ || !tileStore_ || strokeActive_ || transform_.active || !deferredReplay_.empty()) {
        return ES_ERR_STATE;
    }
    if (rgba == nullptr || w <= 0 || h <= 0 ||
        static_cast<std::uint32_t>(w) > formats::kMaxImageDimension ||
        static_cast<std::uint32_t>(h) > formats::kMaxImageDimension ||
        (mode != ES_IMPORT_NORMAL && mode != ES_IMPORT_EXTRACT_LINE)) {
        return ES_ERR_ARGUMENT;
    }
    if ((x >= 0) != (y >= 0) ||
        (x >= 0 && (x > static_cast<int>(cfg_.canvas_w) - w || y > static_cast<int>(cfg_.canvas_h) - h))) {
        return ES_ERR_ARGUMENT;
    }
    if (pixelLayerCount() >= static_cast<int>(limits_.max_layers)) {
        return ES_ERR_LIMIT;
    }
    if (nextLayerId_ > 0xFFFFu) {
        return ES_ERR_MEMORY;
    }

    flushAndCollectReadbacks();

    const std::string assetsDir = detail::joinPath(docDir_, "assets");
    if (!ensureDirRecursiveLocal(assetsDir)) {
        return ES_ERR_IO;
    }

    const std::uint64_t seq = nextSeq_;
    const std::string relPath = "assets/import_" + std::to_string(seq) + ".png";
    const std::string absPath = detail::joinPath(docDir_, relPath);

    {
        formats::FileByteSink sink(absPath);
        if (!sink.isOpen()) {
            return ES_ERR_IO;
        }
        formats::PngStreamWriter writer;
        formats::FormatStatus st = writer.begin(w, h, sink, true);
        if (!st.ok) {
            return formatErrorToEs(st.error);
        }
        for (int y = 0; y < h; ++y) {
            st = writer.writeRow(rgba + static_cast<std::size_t>(y) * static_cast<std::size_t>(w) * 4u);
            if (!st.ok) {
                return formatErrorToEs(st.error);
            }
        }
        st = writer.finish();
        if (!st.ok) {
            return formatErrorToEs(st.error);
        }
        if (!sink.close()) {
            return ES_ERR_IO;
        }
    }

    const std::uint32_t newId = nextLayerId_;
    const int activeIdx = findLayerIndex(activeLayerId_);
    const std::int32_t insertIndex =
        (activeIdx >= 0) ? (activeIdx + 1) : static_cast<std::int32_t>(layers_.size());

    ImportPayload imp{};
    imp.layerId = newId;
    imp.insertIndex = insertIndex;
    imp.mode = static_cast<std::uint8_t>(mode);
    imp.assetPath = relPath;
    imp.x = x;
    imp.y = y;

    std::uint64_t writtenSeq = 0;
    const std::string indexPath = absPath + ".indices";
    if (indexHeader != nullptr && labels != nullptr) {
        const std::string temporary = indexPath + ".tmp";
        ::unlink(temporary.c_str());
        if (!writeFlatIndices(temporary, *indexHeader, *labels)) {
            return ES_ERR_IO;
        }
        if (::rename(temporary.c_str(), indexPath.c_str()) != 0) {
            ::unlink(temporary.c_str());
            return ES_ERR_IO;
        }
    } else {
        ::unlink(indexPath.c_str());
    }
    const int jrc = appendJournal(RecordType::IMPORT, encodeImport(imp), &writtenSeq);
    if (jrc != ES_OK) {
        ::unlink(indexPath.c_str());
        return jrc;
    }

    const int rc = executeImportImage(rgba, w, h, mode, newId, insertIndex, true, x, y,
                                      indexHeader != nullptr && labels != nullptr ? writtenSeq : 0);
    if (rc != ES_OK) {
        return rc;
    }
    lastCompletedSeq_ = writtenSeq;
    return static_cast<int>(newId);
}

// --- Fichiers (export ORA, PNG, JPG ; import ORA/PSD) ------------------------------------------

// Vide pour un calque à tuiles propres ; sinon rend la tuile liée ou transformée, masque compris.
std::function<void(int, int, std::uint8_t*)> Engine::exportProjection(const LayerState* layer) const {
    if (layer == nullptr || !layer->requiresRasterProjection()) return {};
    return [this, layer](int tx, int ty, std::uint8_t* out) { projectRasterLayerTile(*layer, tx, ty, out); };
}

// Calques d'une archive ORA, avec ou sans preuve ; `sources` doit survivre à l'écriture.
std::vector<formats::OraLayerExport> Engine::buildOraLayers(
    std::vector<std::unique_ptr<formats::TileSource>>& sources) {
    const int cw = static_cast<int>(cfg_.canvas_w);
    const int ch = static_cast<int>(cfg_.canvas_h);
        std::vector<formats::OraLayerExport> oraLayers;
    sources.reserve(layers_.size());
    oraLayers.reserve(layers_.size());

    for (int i = 0; i < static_cast<int>(layers_.size()); ++i) {
        const LayerState& layer = layers_[static_cast<std::size_t>(i)];
        formats::OraLayerExport entry;
        entry.name = layer.name.empty() ? ("Layer " + std::to_string(oraLayers.size() + 1u)) : layer.name;
        entry.opacity = layer.opacity;
        entry.visible = layer.visible;
        entry.blendMode = toFileBlendMode(layer.blend_mode);
        entry.isGroup = layer.isGroup();
        entry.parentIndex = layer.parent_id == 0 ? -1 : findLayerIndex(layer.parent_id);
        // La projection applique déjà le masque : l'écrire en plus le compterait deux fois.
        if (!layer.requiresRasterProjection()) entry.mask = makeFileMask(*tileStore_, layer, cw, ch);

        if (!entry.isGroup) {
            int baseIdx = findClipBaseIndex(i);
            if (baseIdx >= 0 && layers_[static_cast<std::size_t>(baseIdx)].isGroup()) {
                baseIdx = -1;
            }
            const LayerState* base = baseIdx < 0 ? nullptr : &layers_[static_cast<std::size_t>(baseIdx)];
            auto src = std::make_unique<EngineLayerTileSource>(
                cw, ch, *tileStore_, static_cast<std::uint16_t>(layer.id),
                base != nullptr, base == nullptr || base->visible,
                base == nullptr ? 0u : static_cast<std::uint16_t>(base->id),
                [this](TileKey key, std::uint8_t* pixels) { applyLayerMask(key, pixels); },
                exportProjection(&layer), exportProjection(base),
                reliefShown(layer) ? std::function<void(int, int, std::uint8_t*)>(
                                         [this, &layer](int tx, int ty, std::uint8_t* px) {
                                             applyRelief(layer, tx, ty, px);
                                         })
                                   : std::function<void(int, int, std::uint8_t*)>{});
            entry.source = src.get();
            sources.push_back(std::move(src));
        }
        oraLayers.push_back(std::move(entry));
    }
    return oraLayers;
}

int Engine::exportOra(const char* path) {
    if (!docOpen_ || !tileStore_ || strokeActive_ || !deferredReplay_.empty()) {
        return ES_ERR_STATE;
    }
    if (path == nullptr || path[0] == '\0') {
        return ES_ERR_ARGUMENT;
    }
    if (backendReady()) {
        flushAndCollectReadbacks();
    }

    const int cw = static_cast<int>(cfg_.canvas_w);
    const int ch = static_cast<int>(cfg_.canvas_h);

    std::vector<std::unique_ptr<formats::TileSource>> sources;
    const std::vector<formats::OraLayerExport> oraLayers = buildOraLayers(sources);

    formats::FileByteSink sink(path);
    if (!sink.isOpen()) {
        return ES_ERR_IO;
    }
    formats::OraDocument doc;
    doc.canvasWidth = cw;
    doc.canvasHeight = ch;
    doc.paper.colorArgb = presentOptions_.paperColor;
    doc.paper.grainStrength = presentOptions_.paperGrain;
    doc.paper.grainId = importedPaperGrainId_;
    doc.paper.present = true;

    const formats::FormatStatus st = formats::exportOra(doc, oraLayers, sink, formats::OraExportOptions{true, {}});
    if (!st.ok) {
        return formatErrorToEs(st.error);
    }
    return sink.close() ? ES_OK : ES_ERR_IO;
}

int Engine::exportPsd(const char* path) {
    if (!docOpen_ || !tileStore_ || strokeActive_ || !deferredReplay_.empty()) {
        return ES_ERR_STATE;
    }
    if (path == nullptr || path[0] == '\0') {
        return ES_ERR_ARGUMENT;
    }
    if (backendReady()) {
        flushAndCollectReadbacks();
    }
    const int cw = static_cast<int>(cfg_.canvas_w);
    const int ch = static_cast<int>(cfg_.canvas_h);

    std::vector<formats::PsdLayerExport> psdLayers;
    psdLayers.reserve(layers_.size());

    // Rangée de tuiles projetées : le PSD relit chaque bande par canal, sans ce cache 16 projections par tuile
    // (4 canaux x 4 bandes), contre 4 avec. Partagée entre calques : une seule rangée en mémoire.
    struct ProjectedRow {
        int layer = -1;
        int ty = -1;
        std::vector<std::uint8_t> pixels;
    };
    auto projectedRow = std::make_shared<ProjectedRow>();

    for (int i = 0; i < static_cast<int>(layers_.size()); ++i) {
        const LayerState& layer = layers_[static_cast<std::size_t>(i)];
        formats::PsdLayerExport entry;
        entry.name = layer.name.empty() ? ("Layer " + std::to_string(psdLayers.size() + 1u)) : layer.name;
        entry.opacity = layer.opacity;
        entry.visible = layer.visible;
        entry.alphaLock = layer.alpha_lock;
        entry.clip = layer.clip;
        entry.blendMode = toFileBlendMode(layer.blend_mode);
        entry.isGroup = layer.isGroup();
        entry.parentIndex = layer.parent_id == 0 ? -1 : findLayerIndex(layer.parent_id);
        entry.collapsed = (layer.group_flags & kNodeFlagCollapsed) != 0;
        const auto projection = exportProjection(&layer);
        if (!projection) entry.mask = makeFileMask(*tileStore_, layer, cw, ch);
        if (entry.isGroup) {
            psdLayers.push_back(std::move(entry));
            continue;
        }

        const std::uint16_t lid = static_cast<std::uint16_t>(layer.id);

        int minTx = static_cast<int>(tilesX_), maxTx = -1;
        int minTy = static_cast<int>(tilesY_), maxTy = -1;
        for (int ty = 0; ty < static_cast<int>(tilesY_); ++ty) {
            for (int tx = 0; tx < static_cast<int>(tilesX_); ++tx) {
                if (tileStore_->state(makeTileKey(lid, static_cast<std::uint16_t>(tx), static_cast<std::uint16_t>(ty))) != TileState::Empty) {
                    minTx = std::min(minTx, tx);
                    maxTx = std::max(maxTx, tx);
                    minTy = std::min(minTy, ty);
                    maxTy = std::max(maxTy, ty);
                }
            }
        }

        if (projection) {
            minTx = 0;
            minTy = 0;
            maxTx = static_cast<int>(tilesX_) - 1;
            maxTy = static_cast<int>(tilesY_) - 1;
        }

        if (maxTx >= minTx && maxTy >= minTy) {
            entry.left = minTx * kTileSize;
            entry.top = minTy * kTileSize;
            entry.right = std::min(cw, (maxTx + 1) * kTileSize);
            entry.bottom = std::min(ch, (maxTy + 1) * kTileSize);
            const int lw = entry.right - entry.left;
            const int lLeft = entry.left;
            const LayerState* lit = reliefShown(layer) ? &layer : nullptr;
            entry.readBand = [this, lid, lLeft, lw, projection, projectedRow, i, lit](int y0, int rows, std::uint8_t* outRgba) -> bool {
                std::memset(outRgba, 0, static_cast<std::size_t>(lw) * static_cast<std::size_t>(rows) * 4u);
                std::vector<std::uint8_t> tpx(kTileBytes);
                const int ty0 = y0 / kTileSize;
                const int ty1 = (y0 + rows - 1) / kTileSize;
                const int tx0 = lLeft / kTileSize;
                const int tx1 = (lLeft + lw - 1) / kTileSize;
                for (int ty = ty0; ty <= ty1; ++ty) {
                    const int ry0 = std::max(y0, ty * kTileSize);
                    const int ry1 = std::min(y0 + rows, (ty + 1) * kTileSize);
                    if (projection && (projectedRow->layer != i || projectedRow->ty != ty)) {
                        projectedRow->pixels.resize(static_cast<std::size_t>(tx1 - tx0 + 1) * kTileBytes);
                        for (int tx = tx0; tx <= tx1; ++tx) {
                            projection(tx, ty, projectedRow->pixels.data() + static_cast<std::size_t>(tx - tx0) * kTileBytes);
                        }
                        projectedRow->layer = i;
                        projectedRow->ty = ty;
                    }
                    for (int tx = tx0; tx <= tx1; ++tx) {
                        const TileKey k = makeTileKey(lid, static_cast<std::uint16_t>(tx), static_cast<std::uint16_t>(ty));
                        const std::uint8_t* tile = tpx.data();
                        if (projection) {
                            tile = projectedRow->pixels.data() + static_cast<std::size_t>(tx - tx0) * kTileBytes;
                        } else {
                            if (tileStore_->state(k) == TileState::Empty) continue;
                            tileStore_->read(k, tpx.data());
                            if (lit != nullptr) applyRelief(*lit, tx, ty, tpx.data());
                        }
                        const int rx0 = std::max(lLeft, tx * kTileSize);
                        const int rx1 = std::min(lLeft + lw, (tx + 1) * kTileSize);
                        for (int cy = ry0; cy < ry1; ++cy) {
                            const int ly = cy - ty * kTileSize;
                            for (int cx = rx0; cx < rx1; ++cx) {
                                const int lx = cx - tx * kTileSize;
                                const std::uint8_t* sp = tile + (static_cast<std::size_t>(ly) * kTileSize + lx) * 4u;
                                std::uint8_t* dp = outRgba + (static_cast<std::size_t>(cy - y0) * lw + (cx - lLeft)) * 4u;
                                formats::premulToStraight(sp, dp);
                            }
                        }
                    }
                }
                return true;
            };
        }
        psdLayers.push_back(std::move(entry));
    }

    std::vector<std::uint8_t> compTile(kTileBytes), layerTile(kTileBytes), clipTile(kTileBytes);
    // Composite : même principe, une rangée de tuiles composée par canal au lieu d'une recomposition par bande.
    std::vector<std::uint8_t> compRow;
    int compTy = -1;
    auto composeBand = [&](int y0, int rows, std::uint8_t* outRgba) -> bool {
        const std::size_t stride = static_cast<std::size_t>(cw) * 4u;
        for (int y = y0; y < y0 + rows;) {
            const int ty = y / kTileSize;
            const int top = ty * kTileSize;
            const int end = std::min(y0 + rows, top + kTileSize);
            if (ty != compTy) {
                compRow.resize(stride * static_cast<std::size_t>(kTileSize));
                composeStripRows(top, std::min(kTileSize, ch - top), true, compRow.data(), compTile, layerTile, clipTile);
                compTy = ty;
            }
            for (; y < end; ++y) {
                const std::uint8_t* src = compRow.data() + static_cast<std::size_t>(y - top) * stride;
                std::uint8_t* dst = outRgba + static_cast<std::size_t>(y - y0) * stride;
                for (std::size_t x = 0; x < stride; x += 4u) {
                    formats::premulToStraight(src + x, dst + x);
                }
            }
        }
        return true;
    };

    const formats::FormatStatus st = formats::exportPsd(path, cw, ch, psdLayers, composeBand);
    return st.ok ? ES_OK : formatErrorToEs(st.error);
}

int Engine::exportPng(const char* path, bool withPaper) {
    return exportPngRegion(path, withPaper, {0, 0, static_cast<int>(cfg_.canvas_w),
                                            static_cast<int>(cfg_.canvas_h)});
}

int Engine::exportPngRegion(const char* path, bool withPaper, CanvasRect region, int outputWidth, int outputHeight) {
    if (!docOpen_ || !tileStore_ || strokeActive_ || !deferredReplay_.empty()) {
        return ES_ERR_STATE;
    }
    if (path == nullptr || path[0] == '\0') {
        return ES_ERR_ARGUMENT;
    }
    if (backendReady()) {
        flushAndCollectReadbacks();
    }

    const int cw = static_cast<int>(cfg_.canvas_w);
    const int ch = static_cast<int>(cfg_.canvas_h);
    if (region.empty() || region.x0 < 0 || region.y0 < 0 || region.x1 > cw || region.y1 > ch) {
        return ES_ERR_ARGUMENT;
    }
    const int sourceWidth = region.x1 - region.x0;
    const int sourceHeight = region.y1 - region.y0;
    const int width = outputWidth == 0 ? sourceWidth : outputWidth;
    const int height = outputHeight == 0 ? sourceHeight : outputHeight;
    if (width <= 0 || height <= 0 || static_cast<std::uint32_t>(width) > formats::kMaxImageDimension ||
        static_cast<std::uint32_t>(height) > formats::kMaxImageDimension) {
        return ES_ERR_ARGUMENT;
    }

    formats::FileByteSink sink(path);
    if (!sink.isOpen()) {
        return ES_ERR_IO;
    }

    formats::PngStreamWriter writer;
    formats::FormatStatus st = writer.begin(width, height, sink, !withPaper);
    if (!st.ok) {
        return formatErrorToEs(st.error);
    }

    // Bande de 32 lignes (512 Ko en 4096 de large) pour borner le pic mémoire < 4 Mo.
    constexpr int kStripRows = 32;
    std::vector<std::uint8_t> stripPremul(static_cast<std::size_t>(cw) * kStripRows * 4u);
    std::vector<std::uint8_t> rowOut(static_cast<std::size_t>(width) * (withPaper ? 3u : 4u));
    std::vector<std::uint8_t> compTile(kTileBytes);
    std::vector<std::uint8_t> layerTile(kTileBytes);
    std::vector<std::uint8_t> clipTile;

    const auto sampleIndex = [](int coordinate, int sourceSize, int targetSize) {
        return static_cast<int>((2LL * coordinate + 1) * sourceSize / (2LL * targetSize));
    };
    std::vector<std::size_t> columnOffset(static_cast<std::size_t>(width));
    for (int x = 0; x < width; ++x) {
        columnOffset[x] = static_cast<std::size_t>(sampleIndex(x, sourceWidth, width)) * 4u;
    }
    int stripTop = -1;
    for (int y = 0; y < height; ++y) {
        const int cy = region.y0 + sampleIndex(y, sourceHeight, height);
        if (stripTop < 0 || cy >= stripTop + kStripRows) {
            stripTop = cy;
            composeStripRows(cy, std::min(kStripRows, region.y1 - cy), withPaper,
                             stripPremul.data(), compTile, layerTile, clipTile);
        }
        const auto* srcRow = stripPremul.data() +
            (static_cast<std::size_t>(cy - stripTop) * cw + region.x0) * 4u;
        if (withPaper) {
            for (int x = 0; x < width; ++x) {
                std::memcpy(rowOut.data() + static_cast<std::size_t>(x) * 3u, srcRow + columnOffset[x], 3u);
            }
        } else {
            for (int x = 0; x < width; ++x) {
                formats::premulToStraight(srcRow + columnOffset[x], rowOut.data() + static_cast<std::size_t>(x) * 4u);
            }
        }
        st = writer.writeRow(rowOut.data());
        if (!st.ok) return formatErrorToEs(st.error);
    }

    st = writer.finish();
    if (!st.ok) {
        return formatErrorToEs(st.error);
    }
    return sink.close() ? ES_OK : ES_ERR_IO;
}

int Engine::exportJpg(const char* path, int quality) {
    if (!docOpen_ || !tileStore_ || strokeActive_ || !deferredReplay_.empty()) {
        return ES_ERR_STATE;
    }
    if (path == nullptr || path[0] == '\0' || quality < 1 || quality > 100) {
        return ES_ERR_ARGUMENT;
    }
    if (backendReady()) {
        flushAndCollectReadbacks();
    }

    const int cw = static_cast<int>(cfg_.canvas_w);
    const int ch = static_cast<int>(cfg_.canvas_h);
    const std::uint32_t paperRgb = presentOptions_.paperColor & 0xFFFFFFu;

    formats::FileByteSink sink(path);
    if (!sink.isOpen()) {
        return ES_ERR_IO;
    }

    formats::JpegStreamWriter writer;
    formats::FormatStatus st = writer.begin(cw, ch, sink, quality);
    if (!st.ok) {
        return formatErrorToEs(st.error);
    }

    constexpr int kStripRows = 16;
    std::vector<std::uint8_t> stripPremul(static_cast<std::size_t>(cw) * kStripRows * 4u);
    std::vector<std::uint8_t> compTile(kTileBytes);
    std::vector<std::uint8_t> layerTile(kTileBytes);
    std::vector<std::uint8_t> clipTile;

    for (int cy0 = 0; cy0 < ch; cy0 += kStripRows) {
        const int rows = std::min(kStripRows, ch - cy0);
        composeStripRows(cy0, rows, true, stripPremul.data(), compTile, layerTile, clipTile);

        for (int sy = 0; sy < rows; ++sy) {
            st = writer.writeRowPremulRgba(
                stripPremul.data() + static_cast<std::size_t>(sy) * cw * 4u, paperRgb);
            if (!st.ok) {
                return formatErrorToEs(st.error);
            }
        }
    }

    st = writer.finish();
    if (!st.ok) {
        return formatErrorToEs(st.error);
    }
    return sink.close() ? ES_OK : ES_ERR_IO;
}

int Engine::importDocument(const char* srcPath, const char* destDir, int canvasMaxSide,
                           char* warnings, int warningsSize) {
    if (warnings != nullptr && warningsSize > 0) {
        warnings[0] = '\0';
    }
    if (srcPath == nullptr || srcPath[0] == '\0' ||
        destDir == nullptr || destDir[0] == '\0' ||
        canvasMaxSide <= 0) {
        return ES_ERR_ARGUMENT;
    }

    const std::string srcStr(srcPath);
    const bool isSvg = endsWithIgnoreCase(srcStr, ".svg");
    if (isSvg) {
        if (!ensureDirRecursiveLocal(destDir)) {
            return ES_ERR_IO;
        }
        return Engine::importSvgDocument(srcPath, destDir, canvasMaxSide);
    }
    const bool isOra = endsWithIgnoreCase(srcStr, ".ora");
    const bool isPsd = endsWithIgnoreCase(srcStr, ".psd");
    if (!isOra && !isPsd) {
        return ES_ERR_UNSUPPORTED;
    }

    formats::FileByteSource src(srcStr);
    if (!src.isOpen()) {
        return ES_ERR_IO;
    }

    if (!ensureDirRecursiveLocal(destDir)) {
        return ES_ERR_IO;
    }

    class DocReceiver final : public formats::OraLayerReceiver, public formats::PsdLayerReceiver,
                              private formats::MaskSink {
    public:
        DocReceiver(const std::string& dir, int maxSide)
            : dir_(dir), maxSide_(maxSide), compressScratch_(CompressedArena::kClassSizes[4]) {}

        void onCanvasSize(int width, int height) override {
            srcW_ = width;
            srcH_ = height;
            computeScaledDimensions(width, height, maxSide_, dstW_, dstH_);
            if (dstW_ != srcW_ || dstH_ != srcH_) {
                warnings_.push_back(
                    "Toile réduite de " + std::to_string(srcW_) + "x" + std::to_string(srcH_) +
                    " à " + std::to_string(dstW_) + "x" + std::to_string(dstH_));
            }
            if (tempDir_.create(dir_, ".import-cache-") &&
                cold_.open(detail::joinPath(tempDir_.path, "tiles.pack")) == DocStatus::Ok) {
                store_ = std::make_unique<TileStore>(64u, 16u * 1024u * 1024u, &cold_);
            }
        }

        void onPaper(const formats::OraPaper& paper) override {
            if (paper.present) {
                importedPaper_ = paper;
            }
        }

        formats::TileSink* beginLayer(const formats::OraLayerImport& meta) override {
            return addLayer(meta.name, meta.opacity, meta.visible, meta.blendMode);
        }

        void endLayer(const formats::OraLayerImport&, formats::TileSink*) override {
            finishCurrentLayer();
        }

        formats::TileSink* beginLayer(const formats::PsdLayerImport& meta) override {
            formats::TileSink* sink = addLayer(meta.name, meta.opacity, meta.visible, meta.blendMode);
            if (!limitExceeded_ && !layers_.empty()) {
                layers_.back().clip = meta.clip;
            }
            return sink;
        }

        void endLayer(const formats::PsdLayerImport&, formats::TileSink*) override {
            finishCurrentLayer();
        }

        int maxGroupDepth() const override { return kGroupDepthHardMax; }

        void beginGroup(const formats::OraGroupImport& meta) override {
            addGroup(meta.name, meta.opacity, meta.visible, meta.blendMode, false);
        }

        void beginGroup(const formats::PsdGroupImport& meta) override {
            addGroup(meta.name, meta.opacity, meta.visible, meta.blendMode, meta.collapsed);
        }

        void endGroup() override {
            parents_.pop_back();
        }

        formats::MaskSink* beginMask(const formats::PsdMaskImport& meta) override {
            if (limitExceeded_ || layers_.empty()) return nullptr;
            LayerState& node = layers_.back();
            node.group_flags |= kNodeFlagHasMask;
            if (meta.enabled) node.group_flags |= kNodeFlagMaskEnabled;
            node.mask_default = meta.defaultValue;
            return this;
        }

        int writeDocument(GenesisMode genesisMode) {
            if (dstW_ <= 0 || dstH_ <= 0) return ES_ERR_CORRUPTED;
            if (!store_) return ES_ERR_IO;
            if (std::none_of(layers_.begin(), layers_.end(), [](const LayerState& node) {
                    return !node.isGroup();
                })) {
                addNode("", 1.0f, true, formats::FileBlendMode::Normal);
            }
            if (limitExceeded_) return ES_ERR_LIMIT;
            if (maskReadFailed_) return ES_ERR_IO;

            // Prépare un répertoire propre pour le nouveau document.
            ::unlink(detail::joinPath(dir_, kStateFileName).c_str());
            ::unlink(detail::joinPath(dir_, "tiles.pack").c_str());
            ::unlink(detail::joinPath(dir_, "undo.pack").c_str());
            ::unlink(detail::joinPath(dir_, "journal.bin").c_str());

            {
                TilePack up;
                if (up.open(detail::joinPath(dir_, "undo.pack")) != DocStatus::Ok) return ES_ERR_IO;
                up.close();
            }

            std::sort(dirtyKeys_.begin(), dirtyKeys_.end());
            dirtyKeys_.erase(std::unique(dirtyKeys_.begin(), dirtyKeys_.end()), dirtyKeys_.end());

            DocState base;
            base.canvas_width = static_cast<std::uint32_t>(dstW_);
            base.canvas_height = static_cast<std::uint32_t>(dstH_);
            base.layers = layers_;
            base.pack_filename = "tiles.pack";

            TilePack pack;
            if (pack.open(detail::joinPath(dir_, base.pack_filename)) != DocStatus::Ok) return ES_ERR_IO;
            std::vector<std::uint8_t> tileBuf(kTileBytes), block;
            // Empreinte de l'état initial, tous calques et masques compris : kDomainPixels || w_le32 || h_le32 || 0:u8
            // (0 canal : suite de tuiles, jamais une image composée) || pour chaque tuile non vide, par clé croissante,
            // clé_le64 || taille_le32 || octets (RGBA prémultiplié, ou masque 8 bits).
            Sha256 pixels;
            pixels.update(kDomainPixels, sizeof(kDomainPixels));
            pixels.updateU32Le(base.canvas_width);
            pixels.updateU32Le(base.canvas_height);
            pixels.updateU8(0u);
            for (const TileKey key : dirtyKeys_) {
                if (store_->state(key) == TileState::Empty) continue;
                if (!store_->read(key, tileBuf.data())) return ES_ERR_IO;
                pixels.updateU64Le(key);
                pixels.updateU32Le(static_cast<std::uint32_t>(tileBytes(key)));
                pixels.update(tileBuf.data(), tileBytes(key));
                compressTileForCheckpoint(tileBuf.data(), tileBytes(key), compressScratch_, block);
                base.tile_index.emplace(key, pack.put(key, block));
            }
            if (pack.flush() != DocStatus::Ok) return ES_ERR_IO;
            pack.close();
            {
                ProvenanceGenesisPayload genesis;
                genesis.documentId = generateDocumentId();
                genesis.canvasW = base.canvas_width;
                genesis.canvasH = base.canvas_height;
                genesis.mode = genesisMode;
                genesis.initialStateHash = pixels.finalize();
                genesis.createdUtcEpochS = static_cast<std::int64_t>(std::time(nullptr));
                JournalWriter jw;
                if (jw.open(detail::joinPath(dir_, "journal.bin")) != DocStatus::Ok) return ES_ERR_IO;
                jw.setProvenanceChain(ProvenanceChain{});
                if (jw.append(RecordType::PROVENANCE_GENESIS, 1u, encodeProvenanceGenesis(genesis)) != DocStatus::Ok ||
                    jw.sync() != DocStatus::Ok) {
                    return ES_ERR_IO;
                }
                base.provenance = jw.provenanceChain();
                base.seq = base.provenance.lastSeq();
            }
            if (saveDocStateAtomic(dir_, base) != DocStatus::Ok) return ES_ERR_IO;
            const std::string paperPath = detail::joinPath(dir_, "paper.meta");
            ::unlink(paperPath.c_str());
            if (importedPaper_.present) {
                const std::string tmpPath = paperPath + ".tmp";
                FILE* pf = std::fopen(tmpPath.c_str(), "wb");
                if (pf == nullptr) return ES_ERR_IO;
                std::string grain = importedPaper_.grainId;
                if (grain.size() > 256u) grain.resize(256u);
                for (char& ch : grain) {
                    if (ch == '\n' || ch == '\r') ch = ' ';
                }
                const float strength = std::clamp(
                    std::isfinite(importedPaper_.grainStrength) ? importedPaper_.grainStrength : 0.0f, 0.0f, 1.0f);
                const int n = std::fprintf(pf, "argb=%08x\nstrength=%.6f\ngrain=%s\n",
                                           importedPaper_.colorArgb, static_cast<double>(strength), grain.c_str());
                const bool ok = n > 0 && std::fflush(pf) == 0 && std::fclose(pf) == 0;
                if (!ok) {
                    ::unlink(tmpPath.c_str());
                    return ES_ERR_IO;
                }
                if (::rename(tmpPath.c_str(), paperPath.c_str()) != 0) {
                    ::unlink(tmpPath.c_str());
                    return ES_ERR_IO;
                }
            }
            return ES_OK;
        }

        const std::vector<std::string>& warnings() const noexcept { return warnings_; }

    private:
        LayerState* addNode(const std::string& name, float opacity, bool visible, formats::FileBlendMode blend) {
            if (!store_ || nextLayerId_ > 0xFFFFu) {
                limitExceeded_ = true;
                return nullptr;
            }
            LayerState node;
            node.id = nextLayerId_++;
            node.order = static_cast<std::int32_t>(layers_.size());
            node.opacity = std::clamp(opacity, 0.0f, 1.0f);
            node.blend_mode = fromFileBlendMode(blend, name, warnings_);
            node.visible = visible;
            node.name = name;
            node.parent_id = parents_.empty() ? 0u : parents_.back();
            layers_.push_back(std::move(node));
            return &layers_.back();
        }

        void addGroup(const std::string& name, float opacity, bool visible,
                      formats::FileBlendMode blend, bool collapsed) {
            LayerState* node = addNode(name, opacity, visible, blend);
            parents_.push_back(node == nullptr ? 0u : node->id);
            if (node == nullptr) return;
            node->kind = kNodeGroup;
            if (collapsed) node->group_flags |= kNodeFlagCollapsed;
        }

        formats::TileSink* addLayer(const std::string& name, float opacity, bool visible,
                                    formats::FileBlendMode blend) {
            const LayerState* layer = addNode(name, opacity, visible, blend);
            if (layer == nullptr) return nullptr;

            curSink_ = std::make_unique<StoreLayerTileSink>(
                srcW_, srcH_, dstW_, dstH_, *store_, static_cast<std::uint16_t>(layer->id), dirtyKeys_);
            return curSink_.get();
        }

        void writeMaskTile(int tx, int ty, const std::uint8_t* src) override {
            const LayerState& node = layers_.back();
            const auto lid = static_cast<std::uint16_t>(node.id);
            if (srcW_ == dstW_ && srcH_ == dstH_) {
                const TileKey key = makeTileKey(lid, tx, ty) | kLayerMask8Plane;
                store_->write(key, src);
                dirtyKeys_.push_back(key);
                return;
            }

            // Échantillonnage inverse : les tuiles non transmises restent à mask_default.
            const auto destBound = [](int pos, int srcSize, int dstSize) {
                return static_cast<int>((static_cast<std::int64_t>(pos) * dstSize + srcSize - 1) / srcSize);
            };
            const int srcX = tx * kTileSize, srcY = ty * kTileSize;
            const int x0 = destBound(srcX, srcW_, dstW_);
            const int y0 = destBound(srcY, srcH_, dstH_);
            const int x1 = destBound(std::min(srcW_, srcX + kTileSize), srcW_, dstW_);
            const int y1 = destBound(std::min(srcH_, srcY + kTileSize), srcH_, dstH_);
            maskScratch_.resize(kMaskTileBytes);
            for (int dy = y0; dy < y1; dy = (dy / kTileSize + 1) * kTileSize) {
                for (int dx = x0; dx < x1; dx = (dx / kTileSize + 1) * kTileSize) {
                    const TileKey key = makeTileKey(lid, dx / kTileSize, dy / kTileSize) | kLayerMask8Plane;
                    if (store_->state(key) == TileState::Empty) {
                        std::fill(maskScratch_.begin(), maskScratch_.end(), node.mask_default);
                    } else if (!store_->read(key, maskScratch_.data())) {
                        maskReadFailed_ = true;
                        return;
                    }
                    const int endY = std::min(y1, (dy / kTileSize + 1) * kTileSize);
                    const int endX = std::min(x1, (dx / kTileSize + 1) * kTileSize);
                    for (int y = dy; y < endY; ++y) {
                        const auto sy = static_cast<std::int64_t>(y) * srcH_ / dstH_ - srcY;
                        for (int x = dx; x < endX; ++x) {
                            const auto sx = static_cast<std::int64_t>(x) * srcW_ / dstW_ - srcX;
                            maskScratch_[static_cast<std::size_t>(y % kTileSize) * kTileSize + x % kTileSize] =
                                src[static_cast<std::size_t>(sy) * kTileSize + static_cast<std::size_t>(sx)];
                        }
                    }
                    if (std::any_of(maskScratch_.begin(), maskScratch_.end(), [&](std::uint8_t value) {
                            return value != node.mask_default;
                        })) {
                        store_->write(key, maskScratch_.data());
                        dirtyKeys_.push_back(key);
                    }
                }
            }
        }

        void finishCurrentLayer() {
            if (curSink_) {
                curSink_->finish();
                curSink_.reset();
            }
        }

        std::string dir_;
        int maxSide_ = 0;
        int srcW_ = 0;
        int srcH_ = 0;
        int dstW_ = 0;
        int dstH_ = 0;
        std::uint32_t nextLayerId_ = 1;
        bool limitExceeded_ = false;
        bool maskReadFailed_ = false;
        std::vector<std::uint32_t> parents_;
        std::vector<std::uint8_t> maskScratch_;
        std::vector<LayerState> layers_;
        std::vector<TileKey> dirtyKeys_;
        std::vector<std::string> warnings_;
        TempDirGuard tempDir_;
        TilePack cold_;
        std::unique_ptr<TileStore> store_;
        std::unique_ptr<StoreLayerTileSink> curSink_;
        std::vector<std::uint8_t> compressScratch_;
        formats::OraPaper importedPaper_{};
    } receiver(destDir, canvasMaxSide);

    formats::OraDocument oraDoc;
    formats::FormatStatus st = isOra ? formats::importOra(src, receiver, &oraDoc)
                                     : formats::importPsd(src, receiver);
    if (!st.ok) {
        return formatErrorToEs(st.error);
    }

    const int writeRc = receiver.writeDocument(isOra ? GenesisMode::ImportedOra : GenesisMode::ImportedPsd);
    if (writeRc != ES_OK) {
        return writeRc;
    }

    if (warnings != nullptr && warningsSize > 0) {
        std::string combined;
        for (const auto& w : st.warnings) {
            if (!combined.empty()) combined.push_back('\n');
            combined += w;
        }
        for (const auto& w : receiver.warnings()) {
            if (!combined.empty()) combined.push_back('\n');
            combined += w;
        }
        const std::size_t maxCopy = static_cast<std::size_t>(warningsSize) - 1u;
        std::size_t copyLen = std::min(combined.size(), maxCopy);
        if (copyLen < combined.size()) {
            while (copyLen > 0 && (static_cast<std::uint8_t>(combined[copyLen]) & 0xC0u) == 0x80u) {
                --copyLen;
            }
        }
        if (copyLen > 0) {
            std::memcpy(warnings, combined.data(), copyLen);
        }
        warnings[copyLen] = '\0';
    }

    return ES_OK;
}

// --- Bandes et miniature ------------------------------------------------------------------------

void Engine::accumulateScaledTile(const std::uint8_t* compTile, int tx, int ty, int rStart, int rEnd, int scaledW,
                                  int scaledH, int y0, int h, std::uint64_t* acc) const {
    const int cw = static_cast<int>(cfg_.canvas_w);
    const int ch = static_cast<int>(cfg_.canvas_h);
    const int cStart = tx * kTileSize;
    const int cEnd = std::min(cw, cStart + kTileSize);
    for (int cy = rStart; cy < rEnd; ++cy) {
        const int dstY = static_cast<int>(
            (static_cast<std::uint64_t>(cy) * static_cast<std::uint64_t>(scaledH)) / static_cast<std::uint64_t>(ch));
        if (dstY < y0 || dstY >= y0 + h) {
            continue;
        }
        const int ly = cy - ty * kTileSize;
        const int localDstY = dstY - y0;
        for (int cx = cStart; cx < cEnd; ++cx) {
            const int dstX = static_cast<int>((static_cast<std::uint64_t>(cx) * static_cast<std::uint64_t>(scaledW)) /
                                              static_cast<std::uint64_t>(cw));
            const std::size_t pxIdx =
                (static_cast<std::size_t>(ly) * kTileSize + static_cast<std::size_t>(cx - cStart)) * 4u;
            const std::size_t accIdx =
                (static_cast<std::size_t>(localDstY) * static_cast<std::size_t>(scaledW) +
                 static_cast<std::size_t>(dstX)) * 5u;
            for (std::size_t c = 0; c < 4u; ++c) {
                acc[accIdx + c] += compTile[pxIdx + c];
            }
            acc[accIdx + 4u] += 1u;
        }
    }
}

void Engine::resolveScaledPixels(const std::uint64_t* acc, std::size_t pixels, std::uint8_t* outRgba) {
    for (std::size_t idx = 0; idx < pixels; ++idx) {
        const std::size_t accIdx = idx * 5u;
        const std::uint64_t cnt = acc[accIdx + 4u];
        std::uint8_t* dst = outRgba + idx * 4u;
        if (cnt == 0u) {
            std::memset(dst, 0, 4u);
            continue;
        }
        std::uint8_t premul[4];
        for (std::size_t c = 0; c < 4u; ++c) {
            premul[c] = static_cast<std::uint8_t>(std::min<std::uint64_t>(255u, (acc[accIdx + c] + cnt / 2u) / cnt));
        }
        formats::premulToStraight(premul, dst);
    }
}

int Engine::renderScaledBand(int scaledW, int scaledH, int y0, int h, std::uint8_t* outRgba,
                             std::uint64_t* outComposeNs, std::uint64_t* outDownscaleNs) const {
    const int cw = static_cast<int>(cfg_.canvas_w);
    const int ch = static_cast<int>(cfg_.canvas_h);
    if (scaledW <= 0 || scaledH <= 0 || y0 < 0 || h <= 0 || y0 + h > scaledH || outRgba == nullptr) {
        return ES_ERR_ARGUMENT;
    }

    const std::uint64_t tBand0 = (outDownscaleNs != nullptr) ? steadyNowNs() : 0u;
    std::uint64_t composeSumNs = 0u;

    const int cyStart = (y0 == 0)
        ? 0
        : static_cast<int>((static_cast<std::uint64_t>(y0) * static_cast<std::uint64_t>(ch) + scaledH - 1u) /
                           static_cast<std::uint64_t>(scaledH));
    const int cyEnd = std::min(
        ch,
        static_cast<int>((static_cast<std::uint64_t>(y0 + h) * static_cast<std::uint64_t>(ch) + scaledH - 1u) /
                         static_cast<std::uint64_t>(scaledH)));

    std::vector<std::uint64_t> acc(static_cast<std::size_t>(scaledW) * static_cast<std::size_t>(h) * 5u, 0u);
    std::vector<std::uint8_t> compTile(kTileBytes);
    std::vector<std::uint8_t> layerTile(kTileBytes);
    std::vector<std::uint8_t> clipTile;

    if (cyStart < cyEnd) {
        const int ty0 = cyStart / kTileSize;
        const int ty1 = (cyEnd - 1) / kTileSize;
        for (int ty = ty0; ty <= ty1; ++ty) {
            const int rStart = std::max(cyStart, ty * kTileSize);
            const int rEnd = std::min(cyEnd, (ty + 1) * kTileSize);
            for (int tx = 0; tx < static_cast<int>(tilesX_); ++tx) {
                const std::uint64_t tComp0 = (outComposeNs != nullptr) ? steadyNowNs() : 0u;
                composeTileRowsWithScratch(tx, ty, rStart - ty * kTileSize, rEnd - ty * kTileSize,
                                           compTile.data(), true, layerTile, clipTile);
                if (outComposeNs != nullptr) {
                    composeSumNs += (steadyNowNs() - tComp0);
                }
                accumulateScaledTile(compTile.data(), tx, ty, rStart, rEnd, scaledW, scaledH, y0, h, acc.data());
            }
        }
    }

    resolveScaledPixels(acc.data(), static_cast<std::size_t>(scaledW) * static_cast<std::size_t>(h), outRgba);
    if (outComposeNs != nullptr) {
        *outComposeNs += composeSumNs;
    }
    if (outDownscaleNs != nullptr) {
        const std::uint64_t bandTotal = steadyNowNs() - tBand0;
        *outDownscaleNs += (bandTotal > composeSumNs) ? (bandTotal - composeSumNs) : 0u;
    }
    return ES_OK;
}

int Engine::exportBand(float scale, int y0, int h, std::uint8_t* outRgba) {
    if (!docOpen_ || !tileStore_ || strokeActive_ || !deferredReplay_.empty()) {
        return ES_ERR_STATE;
    }
    if (!std::isfinite(scale) || scale <= 0.0f || scale > 1.0f || y0 < 0 || h <= 0 || outRgba == nullptr) {
        return ES_ERR_ARGUMENT;
    }
    if (backendReady()) {
        flushAndCollectReadbacks();
    }

    const int cw = static_cast<int>(cfg_.canvas_w);
    const int ch = static_cast<int>(cfg_.canvas_h);
    const int scaledW = std::clamp(
        static_cast<int>(std::lround(static_cast<double>(cw) * static_cast<double>(scale))), 1, cw);
    const int scaledH = std::clamp(
        static_cast<int>(std::lround(static_cast<double>(ch) * static_cast<double>(scale))), 1, ch);
    if (y0 + h > scaledH) {
        return ES_ERR_ARGUMENT;
    }

    return renderScaledBand(scaledW, scaledH, y0, h, outRgba);
}

int Engine::renderThumbnail(int maxSide, std::uint8_t* out, int* outW, int* outH) {
    if (!docOpen_ || !tileStore_ || strokeActive_ || !deferredReplay_.empty()) {
        return ES_ERR_STATE;
    }
    if (maxSide <= 0 || out == nullptr || outW == nullptr || outH == nullptr) {
        return ES_ERR_ARGUMENT;
    }
    if (backendReady()) {
        flushAndCollectReadbacks();
    }

    const int cw = static_cast<int>(cfg_.canvas_w);
    const int ch = static_cast<int>(cfg_.canvas_h);
    int thumbW = 0;
    int thumbH = 0;
    computeScaledDimensions(cw, ch, maxSide, thumbW, thumbH);
    *outW = thumbW;
    *outH = thumbH;

    return renderScaledBand(thumbW, thumbH, 0, thumbH, out);
}

int Engine::thumbnailStep(int maxSide, bool restart, int budgetUs, std::uint8_t* out, int* outW, int* outH) {
    // Jamais de flushAndCollectReadbacks ici : attendre le GPU ou les compressions retarderait le trait suivant.
    // Tant qu'une relecture manque au magasin, l'image est différée (es_idle les range).
    if (!docOpen_ || !tileStore_ || strokeActive_ || !deferredReplay_.empty() || !gpuDirtyKeys_.empty() ||
        !readbackQueue_.empty()) {
        liveThumbnail_.reset();
        return ES_ERR_STATE;
    }
    if (maxSide <= 0 || maxSide > 512 || out == nullptr || outW == nullptr || outH == nullptr) {
        return ES_ERR_ARGUMENT;
    }
    const auto t0 = std::chrono::steady_clock::now();
    const int cw = static_cast<int>(cfg_.canvas_w);
    const int ch = static_cast<int>(cfg_.canvas_h);
    if (restart) {
        liveThumbnail_ = std::make_unique<LiveThumbnail>();
        LiveThumbnail& fresh = *liveThumbnail_;
        fresh.maxSide = maxSide;
        computeScaledDimensions(cw, ch, maxSide, fresh.width, fresh.height);
        fresh.canvasW = cw;
        fresh.canvasH = ch;
        fresh.acc.assign(static_cast<std::size_t>(fresh.width) * static_cast<std::size_t>(fresh.height) * 5u, 0u);
        fresh.compTile.resize(kTileBytes);
        fresh.layerTile.resize(kTileBytes);
    }
    if (!liveThumbnail_ || liveThumbnail_->maxSide != maxSide || liveThumbnail_->canvasW != cw ||
        liveThumbnail_->canvasH != ch) {
        liveThumbnail_.reset();
        return ES_ERR_STATE;
    }
    LiveThumbnail& t = *liveThumbnail_;
    *outW = t.width;
    *outH = t.height;
    const int total = static_cast<int>(tilesX_) * static_cast<int>(tilesY_);
    // Au moins une tuile par appel, pour toujours avancer.
    while (t.nextTile < total) {
        const int tx = t.nextTile % static_cast<int>(tilesX_);
        const int ty = t.nextTile / static_cast<int>(tilesX_);
        const int rStart = ty * kTileSize;
        const int rEnd = std::min(ch, rStart + kTileSize);
        composeTileRowsWithScratch(tx, ty, 0, rEnd - rStart, t.compTile.data(), true, t.layerTile, t.clipTile);
        accumulateScaledTile(t.compTile.data(), tx, ty, rStart, rEnd, t.width, t.height, 0, t.height, t.acc.data());
        ++t.nextTile;
        const auto spent = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0);
        if (spent.count() >= budgetUs) {
            break;
        }
    }
    if (t.nextTile < total) {
        return 1;
    }
    resolveScaledPixels(t.acc.data(), static_cast<std::size_t>(t.width) * static_cast<std::size_t>(t.height), out);
    liveThumbnail_.reset();
    return ES_OK;
}

// --- Historique non linéaire et timelapse --------------------------------------------------------

int Engine::historyCount() {
    if (!docOpen_ || !tileStore_) {
        return ES_ERR_STATE;
    }
    const JournalReadResult jr = JournalReader::readFrom(detail::joinPath(docDir_, kJournalFileName), 0);
    if (jr.status == DocStatus::NotFound) {
        return 0;
    }
    if (jr.status != DocStatus::Ok) {
        return docStatusToEs(jr.status);
    }
    return countJournalSteps(jr.records);
}

int Engine::historyFork(int step, const char* destDir) {
    if (!docOpen_ || !tileStore_ || strokeActive_ || !deferredReplay_.empty()) {
        return ES_ERR_STATE;
    }
    if (destDir == nullptr || destDir[0] == '\0' || step < 0) {
        return ES_ERR_ARGUMENT;
    }

    flushAndCollectReadbacks();

    const JournalReadResult jr = JournalReader::readFrom(detail::joinPath(docDir_, kJournalFileName), 0);
    if (jr.status != DocStatus::Ok && jr.status != DocStatus::NotFound) {
        return docStatusToEs(jr.status);
    }
    const int totalSteps = countJournalSteps(jr.records);
    if (step > totalSteps) {
        return ES_ERR_ARGUMENT;
    }

    const std::size_t endIdx = findEndIndexForStep(jr.records, step);
    std::vector<JournalRecord> prefix(jr.records.begin(), jr.records.begin() + static_cast<std::ptrdiff_t>(endIdx));

    // Retirer un éventuel STROKE_BEGIN non fermé avant la fin.
    std::size_t cleanEnd = prefix.size();
    bool inStroke = false;
    std::size_t strokeStartIdx = 0;
    for (std::size_t i = 0; i < prefix.size(); ++i) {
        if (prefix[i].type == RecordType::STROKE_BEGIN) {
            if (!inStroke) {
                strokeStartIdx = i;
            }
            inStroke = true;
        } else if (prefix[i].type == RecordType::STROKE_END ||
                   prefix[i].type == RecordType::STROKE_CANCEL) {
            inStroke = false;
        } else if (prefix[i].type == RecordType::UNDO ||
                   prefix[i].type == RecordType::REDO ||
                   prefix[i].type == RecordType::LAYER_OP ||
                   prefix[i].type == RecordType::FILL ||
                   prefix[i].type == RecordType::IMPORT ||
                   prefix[i].type == RecordType::TRANSFORM ||
                   prefix[i].type == RecordType::SELECTION_ERASE ||
                   prefix[i].type == RecordType::SELECTION_TO_LAYER ||
                   prefix[i].type == RecordType::SELECTIVE_UNDO ||
                   prefix[i].type == RecordType::FORK_LAYER ||
                   prefix[i].type == RecordType::LAYER_EXTRA ||
                   prefix[i].type == RecordType::ADJUST_COLOR ||
                   prefix[i].type == RecordType::GRADIENT ||
                   prefix[i].type == RecordType::PATTERN ||
                   prefix[i].type == RecordType::TRANSFORM_MESH ||
                   prefix[i].type == RecordType::TEXT_LAYER) {
            inStroke = false;
        }
    }
    if (inStroke) {
        cleanEnd = strokeStartIdx;
    }
    prefix.resize(cleanEnd);

    // La variante a sa propre genèse, liée à la tête de chaîne du parent au point de bifurcation (nulle si le parent
    // n'est pas chaîné). Celle du parent n'est pas recopiée ; ses sessions le sont, avec les traits qu'elles couvrent.
    ProvenanceChain parentChain;
    for (std::size_t i = 0; i < jr.records.size() && i < std::max<std::size_t>(cleanEnd, 1u); ++i) {
        const JournalRecord& rec = jr.records[i];
        (void)parentChain.advance(rec.type, rec.seq, rec.payload.data(), rec.payload.size());
    }
    // Une retouche est déclarée en fin de journal : sa déclaration suit la variante qui contient le trait retouché.
    const std::uint64_t lastSeq = prefix.empty() ? 0u : prefix.back().seq;
    for (std::size_t i = cleanEnd; i < jr.records.size(); ++i) {
        const JournalRecord& rec = jr.records[i];
        std::uint64_t target = 0;
        if (rec.type == RecordType::PROVENANCE_SESSION &&
            decodeHistoryRewrite(rec.payload.data(), rec.payload.size(), target) && target <= lastSeq) {
            prefix.push_back(rec);
        }
    }
    return writeVariant(std::move(prefix), parentChain.chainHead(), destDir);
}

int Engine::historyRestyleFork(int step, std::uint32_t argb, float baseRadius, float opacity, const char* destDir) {
    if (!docOpen_ || !tileStore_ || strokeActive_ || transform_.active || !deferredReplay_.empty()) {
        return ES_ERR_STATE;
    }
    if (destDir == nullptr || destDir[0] == '\0' || step <= 0 || !std::isfinite(baseRadius) || !std::isfinite(opacity) ||
        opacity > 1.0f || baseRadius > 2048.0f || (argb == 0u && baseRadius <= 0.0f && opacity < 0.0f)) {
        return ES_ERR_ARGUMENT;
    }
    flushAndCollectReadbacks();
    JournalReadResult jr = JournalReader::readFrom(detail::joinPath(docDir_, kJournalFileName), 0);
    if (jr.status != DocStatus::Ok) {
        return docStatusToEs(jr.status);
    }
    std::vector<JournalRecord>& records = jr.records;
    if (step > countJournalSteps(records)) {
        return ES_ERR_ARGUMENT;
    }
    const std::size_t end = findEndIndexForStep(records, step);
    if (end == 0 || records[end - 1].type != RecordType::STROKE_END) {
        return ES_ERR_ARGUMENT;   // l'étape n'est pas un trait
    }
    std::size_t begin = end - 1;
    while (begin > 0 && records[begin].type != RecordType::STROKE_BEGIN) {
        --begin;
    }
    StrokeBeginPayload stroke;
    if (records[begin].type != RecordType::STROKE_BEGIN || !decodeStrokeBegin(records[begin].payload, stroke)) {
        return ES_ERR_CORRUPTED;
    }

    // Des tuiles calculées depuis l'ancien trait et écrites telles quelles dans le journal le feraient réapparaître :
    // refus plutôt qu'un résultat incohérent. Ce qui se recalcule au rejeu est seulement compté.
    int dependents = 0;
    for (std::size_t i = end; i < records.size(); ++i) {
        const JournalRecord& rec = records[i];
        if (rec.type == RecordType::SELECTIVE_UNDO) {
            SelectiveUndoRecord undo;
            if (!decodeSelectiveUndo(rec.payload, undo)) return ES_ERR_CORRUPTED;
            if (undo.layerId == stroke.layerId) return ES_ERR_UNSUPPORTED;
        } else if (rec.type == RecordType::FORK_LAYER) {
            ForkLayerRecord fork;
            if (!decodeForkLayer(rec.payload, fork)) return ES_ERR_CORRUPTED;
            // step 0 : copie aplatie qui peut figer d'autres calques que la source notée ; ambigu, donc refusé.
            if (!fork.external && (fork.step == 0u || fork.sourceLayerId == stroke.layerId)) return ES_ERR_UNSUPPORTED;
        } else if (rec.type == RecordType::FILL || rec.type == RecordType::LIQUIFY) {
            ++dependents;
        } else if (rec.type == RecordType::STROKE_BEGIN) {
            StrokeBeginPayload later;
            if (!decodeStrokeBegin(rec.payload, later)) return ES_ERR_CORRUPTED;
            if (later.layerId == stroke.layerId && (later.preset == static_cast<std::uint8_t>(ES_BRUSH_SMUDGE) ||
                                                    later.wetPickup > 0.0f)) {
                ++dependents;
            }
        }
    }

    ProvenanceChain parentChain;
    for (const JournalRecord& rec : records) {
        (void)parentChain.advance(rec.type, rec.seq, rec.payload.data(), rec.payload.size());
    }
    const std::uint64_t targetSeq = records[begin].seq;
    if (argb != 0u) stroke.color = argb;
    if (baseRadius > 0.0f) stroke.params.baseRadius = baseRadius;
    if (opacity >= 0.0f) stroke.opacity = opacity;
    records[begin].payload = encodeStrokeBegin(stroke);
    records.push_back({RecordType::PROVENANCE_SESSION, records.back().seq + 1u, encodeHistoryRewrite(targetSeq)});

    const int rc = writeVariant(std::move(records), parentChain.chainHead(), destDir);
    return rc != ES_OK ? rc : dependents;
}

int Engine::writeVariant(std::vector<JournalRecord> prefix, const Digest256& parentHead, const char* destDir) {
    prefix.erase(std::remove_if(prefix.begin(), prefix.end(), [](const JournalRecord& rec) {
        return rec.type == RecordType::PROVENANCE_GENESIS;
    }), prefix.end());
    if (!prefix.empty() && prefix.front().seq == 1u) {
        for (JournalRecord& rec : prefix) {
            ++rec.seq;   // parent sans genèse : seq = 1 revient à celle de la variante
            std::uint64_t target = 0;
            if (rec.type == RecordType::PROVENANCE_SESSION &&
                decodeHistoryRewrite(rec.payload.data(), rec.payload.size(), target)) {
                rec.payload = encodeHistoryRewrite(target + 1u);
            }
        }
    }

    if (!ensureDirRecursiveLocal(destDir)) {
        return ES_ERR_IO;
    }

    // Repartir d'un répertoire cible propre pour le fork.
    ::unlink(detail::joinPath(destDir, kStateFileName).c_str());
    ::unlink(detail::joinPath(destDir, kStateTmpFileName).c_str());
    ::unlink(detail::joinPath(destDir, "tiles.pack").c_str());
    ::unlink(detail::joinPath(destDir, "undo.pack").c_str());
    ::unlink(detail::joinPath(destDir, kJournalFileName).c_str());

    // Copier les assets référencés par les enregistrements IMPORT dans `destDir/assets/`.
    for (const auto& rec : prefix) {
        if (rec.type == RecordType::LAYER_OP) {
            LayerOpPayload op{};
            if (!decodeLayerOp(rec.payload, op)) return ES_ERR_CORRUPTED;
            if (op.op == LayerOpKind::DetachSheetRasterLink) {
                const auto asset = "assets/detach_" + op.name + ".tiles";
                if (!ensureDirRecursiveLocal(detail::joinPath(destDir, "assets")) ||
                    !copyFileBinary(detail::joinPath(docDir_, asset), detail::joinPath(destDir, asset))) {
                    return ES_ERR_IO;
                }
            }
        }
        // Le rejeu redessine les calques de texte depuis leur police : la variante emporte les siennes.
        if (rec.type == RecordType::TEXT_LAYER) {
            TextLayerRecord text{};
            if (!decodeTextLayer(rec.payload, text)) return ES_ERR_CORRUPTED;
            const std::string font = "fonts/" + text.fontId;
            struct stat fontInfo {};
            // Identifiant non sûr ou police absente : rien à copier, le calque reste vide comme dans le parent.
            if (isSafeFontId(text.fontId) && ::stat(detail::joinPath(docDir_, font).c_str(), &fontInfo) == 0 &&
                (!ensureDirRecursiveLocal(detail::joinPath(destDir, "fonts")) ||
                 !copyFileBinary(detail::joinPath(docDir_, font), detail::joinPath(destDir, font)))) {
                return ES_ERR_IO;
            }
        }
        if (rec.type != RecordType::IMPORT) {
            continue;
        }
        ImportPayload imp{};
        if (!decodeImport(rec.payload, imp)) {
            return ES_ERR_CORRUPTED;
        }
        if (!ensureDirRecursiveLocal(detail::joinPath(destDir, "assets"))) {
            return ES_ERR_IO;
        }
        if (!copyFileBinary(detail::joinPath(docDir_, imp.assetPath),
                            detail::joinPath(destDir, imp.assetPath))) {
            return ES_ERR_IO;
        }
        const auto sourceIndices = detail::joinPath(docDir_, imp.assetPath + ".indices");
        const auto destIndices = detail::joinPath(destDir, imp.assetPath + ".indices");
        struct stat indicesInfo {};
        if (::stat(sourceIndices.c_str(), &indicesInfo) == 0) {
            if (!copyFileBinary(sourceIndices, destIndices)) return ES_ERR_IO;
        } else if (errno == ENOENT) {
            ::unlink(destIndices.c_str());
        } else {
            return ES_ERR_IO;
        }
    }

    CpuRenderBackend tempBackend;
    Engine tempEngine(cfg_, &tempBackend);
    tempEngine.brushTips_ = brushTips_;
    tempEngine.genesisMode_ = GenesisMode::ForkedVariant;
    tempEngine.genesisStateHash_ = parentHead;
    int rc = tempEngine.glInit();
    if (rc != ES_OK) {
        return rc;
    }
    rc = tempEngine.openDocument(destDir);
    if (rc != ES_OK) {
        return rc;
    }
    tempEngine.setPresentOptions(presentOptions_.paperColor, presentOptions_.paperGrain,
                                 presentOptions_.grayscale, static_cast<int>(presentOptions_.grid),
                                 presentOptions_.gridSpacing, presentOptions_.gridColor);

    if (!prefix.empty()) {
        for (const auto& rec : prefix) {
            const DocStatus jst = tempEngine.journal_.append(rec.type, rec.seq, rec.payload);
            if (jst != DocStatus::Ok) {
                return tempEngine.docStatusToEs(jst);
            }
            tempEngine.nextSeq_ = std::max(tempEngine.nextSeq_, rec.seq + 1u);
        }
        rc = tempEngine.replayJournal(prefix);
        if (rc != ES_OK) {
            return rc;
        }
    }

    return tempEngine.closeDocument();
}

int Engine::historyPreview(int step, int maxSide, std::uint8_t* out, int* outW, int* outH) {
    if (!docOpen_ || !tileStore_ || strokeActive_ || !deferredReplay_.empty()) {
        return ES_ERR_STATE;
    }
    if (step < 0 || maxSide <= 0 || out == nullptr || outW == nullptr || outH == nullptr) {
        return ES_ERR_ARGUMENT;
    }
    flushAndCollectReadbacks();
    if (!historyPreview_) {
        historyPreview_ = std::make_unique<HistoryPreviewCache>(*this);
    }
    return historyPreview_->preview(step, maxSide, out, outW, outH);
}

void Engine::historyPreviewEnd() {
    historyPreview_.reset();
}

HistoryPreviewStats Engine::historyPreviewStats() const {
    HistoryPreviewStats out;
    if (historyPreview_) {
        const HistoryPreviewCache::Stats st = historyPreview_->stats();
        out.snapshotBytes = st.snapshotBytes;
        out.thumbBytes = st.thumbBytes;
        out.peakBytes = st.peakBytes;
        out.snapshotCount = st.snapshotCount;
        out.stride = st.stride;
        out.enginePoolBytes = st.enginePoolBytes;
    }
    return out;
}

int Engine::historyPreviewReference(int step, int maxSide, std::uint8_t* out, int* outW, int* outH) {
    if (!docOpen_ || !tileStore_ || strokeActive_ || !deferredReplay_.empty()) {
        return ES_ERR_STATE;
    }
    if (step < 0 || maxSide <= 0 || out == nullptr || outW == nullptr || outH == nullptr) {
        return ES_ERR_ARGUMENT;
    }

    flushAndCollectReadbacks();

    const JournalReadResult jr = JournalReader::readFrom(detail::joinPath(docDir_, kJournalFileName), 0);
    if (jr.status != DocStatus::Ok && jr.status != DocStatus::NotFound) {
        return docStatusToEs(jr.status);
    }
    const int totalSteps = countJournalSteps(jr.records);
    if (step > totalSteps) {
        return ES_ERR_ARGUMENT;
    }

    const std::size_t endIdx = findEndIndexForStep(jr.records, step);
    std::vector<JournalRecord> prefix(jr.records.begin(), jr.records.begin() + static_cast<std::ptrdiff_t>(endIdx));

    TempDirGuard tmpDir;
    if (!tmpDir.create(docDir_, ".tmp_preview_")) {
        return ES_ERR_IO;
    }

    es_config tempCfg = cfg_;
    tempCfg.budget_bytes = std::max(
        std::min(cfg_.budget_bytes, kMaxTimelapseBudgetBytes),
        std::min(cfg_.budget_bytes, kMinTempBudgetBytes));

    CpuRenderBackend tempBackend;
    Engine tempEngine(tempCfg, &tempBackend);
    tempEngine.brushTips_ = brushTips_;
    tempEngine.assetSourceDir_ = docDir_;
    tempEngine.provenanceEnabled_ = false;
    int rc = tempEngine.glInit();
    if (rc != ES_OK) {
        return rc;
    }
    rc = tempEngine.openDocument(tmpDir.path.c_str());
    if (rc != ES_OK) {
        return rc;
    }
    tempEngine.setPresentOptions(presentOptions_.paperColor, presentOptions_.paperGrain,
                                 presentOptions_.grayscale, static_cast<int>(presentOptions_.grid),
                                 presentOptions_.gridSpacing, presentOptions_.gridColor);

    if (!prefix.empty()) {
        rc = tempEngine.replayJournal(prefix);
        if (rc != ES_OK) {
            return rc;
        }
    }

    rc = tempEngine.renderThumbnail(maxSide, out, outW, outH);
    tempEngine.resetDocumentState();
    return rc;
}

int Engine::setTimelapseHiddenLayers(const std::int32_t* ids, int count) {
    if (count < 0 || (count > 0 && ids == nullptr)) {
        return ES_ERR_ARGUMENT;
    }
    timelapseHidden_.clear();
    for (int i = 0; i < count; ++i) {
        if (ids[i] > 0) {
            timelapseHidden_.push_back(static_cast<std::uint32_t>(ids[i]));
        }
    }
    return ES_OK;
}

int Engine::timelapseOpen(int maxSide, int strokesPerFrame) {
    return timelapseOpenRange(maxSide, strokesPerFrame, 0, -1);
}

int Engine::timelapseOpenRange(int maxSide, int strokesPerFrame, int startStep, int endStep) {
    const std::uint64_t tOpen0 = steadyNowNs();
    g_lastTimelapseStats = TimelapseStats{};
    if (!docOpen_ || !tileStore_ || strokeActive_ || !deferredReplay_.empty()) {
        return ES_ERR_STATE;
    }
    if (maxSide <= 0 || strokesPerFrame <= 0) {
        return ES_ERR_ARGUMENT;
    }
    if (timelapse_) {
        return ES_ERR_STATE;
    }

    flushAndCollectReadbacks();

    const JournalReadResult jr = JournalReader::readFrom(detail::joinPath(docDir_, kJournalFileName), 0);
    if (jr.status != DocStatus::Ok && jr.status != DocStatus::NotFound) {
        return docStatusToEs(jr.status);
    }

    std::unique_ptr<TimelapseState, TimelapseDeleter> tl(new TimelapseState());
    if (!tl->tempDir.create(docDir_, ".tmp_timelapse_")) {
        return ES_ERR_IO;
    }

    es_config tempCfg = cfg_;
    tempCfg.budget_bytes = std::max(
        std::min(cfg_.budget_bytes, kMaxTimelapseBudgetBytes),
        std::min(cfg_.budget_bytes, kMinTempBudgetBytes));

    tl->backend = std::make_unique<CpuRenderBackend>();
    tl->engine = std::make_unique<Engine>(tempCfg, tl->backend.get());
    tl->engine->assetSourceDir_ = docDir_;
    tl->engine->brushTips_ = brushTips_;
    tl->engine->provenanceEnabled_ = false;
    tl->engine->composeHidden_ = timelapseHidden_;

    int rc = tl->engine->glInit();
    if (rc != ES_OK) {
        return rc;
    }
    rc = tl->engine->openDocument(tl->tempDir.path.c_str());
    if (rc != ES_OK) {
        return rc;
    }
    tl->engine->groupHidden_ = groupHidden_;
    tl->engine->setPresentOptions(presentOptions_.paperColor, presentOptions_.paperGrain,
                                  presentOptions_.grayscale, static_cast<int>(presentOptions_.grid),
                                  presentOptions_.gridSpacing, presentOptions_.gridColor);

    tl->records = std::move(jr.records);
    tl->totalSteps = countJournalSteps(tl->records);
    tl->startStep = std::clamp(startStep, 0, tl->totalSteps);
    tl->endStep = (endStep < 0) ? tl->totalSteps : std::clamp(endStep, tl->startStep, tl->totalSteps);
    tl->completedSteps = 0;
    tl->cursor = 0;
    tl->maxSide = maxSide;
    tl->strokesPerFrame = strokesPerFrame;
    tl->finished = false;

    while (tl->completedSteps < tl->startStep && tl->cursor < tl->records.size()) {
        bool stepCompleted = false;
        const int rrc = tl->engine->replaySingleRecord(
            tl->records[tl->cursor], tl->inStroke, tl->strokeBegin, tl->strokeSamples, stepCompleted);
        ++tl->cursor;
        if (rrc != ES_OK) {
            return rrc;
        }
        if (stepCompleted) {
            ++tl->completedSteps;
        }
    }
    if (tl->startStep > 0) {
        tl->engine->flushAndCollectReadbacks();
        tl->allTilesDirty = true;
    }

    timelapse_ = std::move(tl);
    g_lastTimelapseStats.openNs += (steadyNowNs() - tOpen0);
    return ES_OK;
}

int Engine::timelapseNext(std::uint8_t* out, int* outW, int* outH) {
    if (!docOpen_ || !timelapse_) {
        return ES_ERR_STATE;
    }
    if (out == nullptr || outW == nullptr || outH == nullptr) {
        return ES_ERR_ARGUMENT;
    }
    TimelapseState& tl = *timelapse_;
    if (tl.finished) {
        return 0;
    }

    auto renderMeasuredThumb = [&]() -> int {
        const int cw = static_cast<int>(tl.engine->cfg_.canvas_w);
        const int ch = static_cast<int>(tl.engine->cfg_.canvas_h);
        const int tilesX = static_cast<int>(tl.engine->tilesX_);
        const int tilesY = static_cast<int>(tl.engine->tilesY_);

        if (!tl.initialized) {
            computeScaledDimensions(cw, ch, tl.maxSide, tl.scaledW, tl.scaledH);
            if (tl.scaledW <= 0 || tl.scaledH <= 0) {
                return ES_ERR_ARGUMENT;
            }
            tl.dstXTable.resize(static_cast<std::size_t>(cw));
            tl.dstYTable.resize(static_cast<std::size_t>(ch));
            for (int cx = 0; cx < cw; ++cx) {
                tl.dstXTable[static_cast<std::size_t>(cx)] =
                    static_cast<int>((static_cast<std::uint64_t>(cx) * static_cast<std::uint64_t>(tl.scaledW)) /
                                     static_cast<std::uint64_t>(cw));
            }
            for (int cy = 0; cy < ch; ++cy) {
                tl.dstYTable[static_cast<std::size_t>(cy)] =
                    static_cast<int>((static_cast<std::uint64_t>(cy) * static_cast<std::uint64_t>(tl.scaledH)) /
                                     static_cast<std::uint64_t>(ch));
            }

            const std::size_t numDstPixels = static_cast<std::size_t>(tl.scaledW) * static_cast<std::size_t>(tl.scaledH);
            tl.cntTable.assign(numDstPixels, 0u);
            for (int cy = 0; cy < ch; ++cy) {
                const int dy = tl.dstYTable[static_cast<std::size_t>(cy)];
                const std::size_t rowOffset = static_cast<std::size_t>(dy) * static_cast<std::size_t>(tl.scaledW);
                for (int cx = 0; cx < cw; ++cx) {
                    const int dx = tl.dstXTable[static_cast<std::size_t>(cx)];
                    tl.cntTable[rowOffset + static_cast<std::size_t>(dx)] += 1u;
                }
            }

            tl.accumulators.assign(numDstPixels * 4u, 0);
            const std::size_t numTiles = static_cast<std::size_t>(tilesX) * static_cast<std::size_t>(tilesY);
            tl.composedTiles.resize(numTiles * kTileBytes);
            tl.dirtyTileFlags.assign(numTiles, 0u);
            tl.cachedRgba.resize(numDstPixels * 4u);
            tl.scratchCompTile.resize(kTileBytes);
            tl.scratchLayerTile.resize(kTileBytes);
            tl.scratchClipTile.clear();

            const std::uint64_t tComp0 = steadyNowNs();
            for (int ty = 0; ty < tilesY; ++ty) {
                for (int tx = 0; tx < tilesX; ++tx) {
                    const std::size_t tileIdx = static_cast<std::size_t>(ty) * static_cast<std::size_t>(tilesX) + static_cast<std::size_t>(tx);
                    std::uint8_t* compTilePtr = tl.composedTiles.data() + tileIdx * kTileBytes;
                    tl.engine->composeTileRowsWithScratch(tx, ty, 0, kTileSize, compTilePtr, true,
                                                           tl.scratchLayerTile, tl.scratchClipTile);
                }
            }
            const std::uint64_t compNs = steadyNowNs() - tComp0;

            const std::uint64_t tDown0 = steadyNowNs();
            for (int ty = 0; ty < tilesY; ++ty) {
                const int rStart = ty * kTileSize;
                const int rEnd = std::min(ch, rStart + kTileSize);
                for (int tx = 0; tx < tilesX; ++tx) {
                    const std::size_t tileIdx = static_cast<std::size_t>(ty) * static_cast<std::size_t>(tilesX) + static_cast<std::size_t>(tx);
                    const std::uint8_t* compTilePtr = tl.composedTiles.data() + tileIdx * kTileBytes;
                    const int cStart = tx * kTileSize;
                    const int cEnd = std::min(cw, cStart + kTileSize);

                    for (int cy = rStart; cy < rEnd; ++cy) {
                        const int dy = tl.dstYTable[static_cast<std::size_t>(cy)];
                        const int ly = cy - rStart;
                        const std::size_t rowOffset = static_cast<std::size_t>(dy) * static_cast<std::size_t>(tl.scaledW);
                        for (int cx = cStart; cx < cEnd; ++cx) {
                            const int dx = tl.dstXTable[static_cast<std::size_t>(cx)];
                            const int lx = cx - cStart;
                            const std::size_t pxIdx = (static_cast<std::size_t>(ly) * kTileSize + static_cast<std::size_t>(lx)) * 4u;
                            const std::size_t accIdx = (rowOffset + static_cast<std::size_t>(dx)) * 4u;
                            tl.accumulators[accIdx + 0u] += compTilePtr[pxIdx + 0u];
                            tl.accumulators[accIdx + 1u] += compTilePtr[pxIdx + 1u];
                            tl.accumulators[accIdx + 2u] += compTilePtr[pxIdx + 2u];
                            tl.accumulators[accIdx + 3u] += compTilePtr[pxIdx + 3u];
                        }
                    }
                }
            }

            for (std::size_t idx = 0u; idx < numDstPixels; ++idx) {
                const std::size_t accIdx = idx * 4u;
                const std::uint32_t cnt = tl.cntTable[idx];
                std::uint8_t* dst = tl.cachedRgba.data() + idx * 4u;
                if (cnt == 0u) {
                    std::memset(dst, 0, 4u);
                } else {
                    const std::int32_t half = static_cast<std::int32_t>(cnt / 2u);
                    const std::int32_t icnt = static_cast<std::int32_t>(cnt);
                    const std::uint8_t premul[4] = {
                        static_cast<std::uint8_t>(std::clamp((tl.accumulators[accIdx + 0u] + half) / icnt, 0, 255)),
                        static_cast<std::uint8_t>(std::clamp((tl.accumulators[accIdx + 1u] + half) / icnt, 0, 255)),
                        static_cast<std::uint8_t>(std::clamp((tl.accumulators[accIdx + 2u] + half) / icnt, 0, 255)),
                        static_cast<std::uint8_t>(std::clamp((tl.accumulators[accIdx + 3u] + half) / icnt, 0, 255)),
                    };
                    formats::premulToStraight(premul, dst);
                }
            }
            const std::uint64_t downNs = steadyNowNs() - tDown0;

            tl.engine->dirtyKeys_.clear();
            tl.allTilesDirty = false;
            tl.initialized = true;

            g_lastTimelapseStats.composeNs += compNs;
            g_lastTimelapseStats.downscaleNs += downNs;
        } else {
            if (tl.allTilesDirty) {
                std::fill(tl.dirtyTileFlags.begin(), tl.dirtyTileFlags.end(), 1u);
                tl.allTilesDirty = false;
            } else {
                for (const TileKey key : tl.engine->dirtyKeys_) {
                    const int tx = static_cast<int>((key >> 16) & 0xFFFFu);
                    const int ty = static_cast<int>(key & 0xFFFFu);
                    if (tx < tilesX && ty < tilesY) {
                        tl.dirtyTileFlags[static_cast<std::size_t>(ty) * static_cast<std::size_t>(tilesX) + static_cast<std::size_t>(tx)] = 1u;
                    }
                }
            }
            tl.engine->dirtyKeys_.clear();

            std::uint64_t compNs = 0u;
            std::uint64_t downNs = 0u;

            for (int ty = 0; ty < tilesY; ++ty) {
                const int rStart = ty * kTileSize;
                const int rEnd = std::min(ch, rStart + kTileSize);
                for (int tx = 0; tx < tilesX; ++tx) {
                    const std::size_t tileIdx = static_cast<std::size_t>(ty) * static_cast<std::size_t>(tilesX) + static_cast<std::size_t>(tx);
                    if (tl.dirtyTileFlags[tileIdx] == 0u) {
                        continue;
                    }
                    tl.dirtyTileFlags[tileIdx] = 0u;

                    const std::uint64_t tComp0 = steadyNowNs();
                    tl.engine->composeTileRowsWithScratch(tx, ty, 0, kTileSize, tl.scratchCompTile.data(), true,
                                                           tl.scratchLayerTile, tl.scratchClipTile);
                    compNs += (steadyNowNs() - tComp0);

                    const std::uint64_t tDown0 = steadyNowNs();
                    std::uint8_t* oldTilePtr = tl.composedTiles.data() + tileIdx * kTileBytes;
                    const int cStart = tx * kTileSize;
                    const int cEnd = std::min(cw, cStart + kTileSize);

                    const int minDstX = tl.dstXTable[static_cast<std::size_t>(cStart)];
                    const int maxDstX = tl.dstXTable[static_cast<std::size_t>(cEnd - 1)];
                    const int minDstY = tl.dstYTable[static_cast<std::size_t>(rStart)];
                    const int maxDstY = tl.dstYTable[static_cast<std::size_t>(rEnd - 1)];

                    bool anyDiff = false;
                    for (int cy = rStart; cy < rEnd; ++cy) {
                        const int dy = tl.dstYTable[static_cast<std::size_t>(cy)];
                        const int ly = cy - rStart;
                        const std::size_t rowOffset = static_cast<std::size_t>(dy) * static_cast<std::size_t>(tl.scaledW);
                        for (int cx = cStart; cx < cEnd; ++cx) {
                            const int dx = tl.dstXTable[static_cast<std::size_t>(cx)];
                            const int lx = cx - cStart;
                            const std::size_t pxIdx = (static_cast<std::size_t>(ly) * kTileSize + static_cast<std::size_t>(lx)) * 4u;

                            const int dR = static_cast<int>(tl.scratchCompTile[pxIdx + 0u]) - static_cast<int>(oldTilePtr[pxIdx + 0u]);
                            const int dG = static_cast<int>(tl.scratchCompTile[pxIdx + 1u]) - static_cast<int>(oldTilePtr[pxIdx + 1u]);
                            const int dB = static_cast<int>(tl.scratchCompTile[pxIdx + 2u]) - static_cast<int>(oldTilePtr[pxIdx + 2u]);
                            const int dA = static_cast<int>(tl.scratchCompTile[pxIdx + 3u]) - static_cast<int>(oldTilePtr[pxIdx + 3u]);

                            if ((dR | dG | dB | dA) != 0) {
                                anyDiff = true;
                                const std::size_t accIdx = (rowOffset + static_cast<std::size_t>(dx)) * 4u;
                                tl.accumulators[accIdx + 0u] += dR;
                                tl.accumulators[accIdx + 1u] += dG;
                                tl.accumulators[accIdx + 2u] += dB;
                                tl.accumulators[accIdx + 3u] += dA;
                            }
                        }
                    }

                    if (anyDiff) {
                        std::memcpy(oldTilePtr, tl.scratchCompTile.data(), kTileBytes);
                        for (int dy = minDstY; dy <= maxDstY; ++dy) {
                            const std::size_t rowOffset = static_cast<std::size_t>(dy) * static_cast<std::size_t>(tl.scaledW);
                            for (int dx = minDstX; dx <= maxDstX; ++dx) {
                                const std::size_t idx = rowOffset + static_cast<std::size_t>(dx);
                                const std::size_t accIdx = idx * 4u;
                                const std::uint32_t cnt = tl.cntTable[idx];
                                std::uint8_t* dst = tl.cachedRgba.data() + idx * 4u;
                                if (cnt == 0u) {
                                    std::memset(dst, 0, 4u);
                                } else {
                                    const std::int32_t half = static_cast<std::int32_t>(cnt / 2u);
                                    const std::int32_t icnt = static_cast<std::int32_t>(cnt);
                                    const std::uint8_t premul[4] = {
                                        static_cast<std::uint8_t>(std::clamp((tl.accumulators[accIdx + 0u] + half) / icnt, 0, 255)),
                                        static_cast<std::uint8_t>(std::clamp((tl.accumulators[accIdx + 1u] + half) / icnt, 0, 255)),
                                        static_cast<std::uint8_t>(std::clamp((tl.accumulators[accIdx + 2u] + half) / icnt, 0, 255)),
                                        static_cast<std::uint8_t>(std::clamp((tl.accumulators[accIdx + 3u] + half) / icnt, 0, 255)),
                                    };
                                    formats::premulToStraight(premul, dst);
                                }
                            }
                        }
                    }
                    downNs += (steadyNowNs() - tDown0);
                }
            }
            g_lastTimelapseStats.composeNs += compNs;
            g_lastTimelapseStats.downscaleNs += downNs;
        }

        *outW = tl.scaledW;
        *outH = tl.scaledH;
        const std::size_t totalBytes = static_cast<std::size_t>(tl.scaledW) * static_cast<std::size_t>(tl.scaledH) * 4u;
        std::memcpy(out, tl.cachedRgba.data(), totalBytes);
        ++g_lastTimelapseStats.frames;
        return ES_OK;
    };

    if (tl.totalSteps == 0) {
        tl.finished = true;
        const int rc = renderMeasuredThumb();
        return (rc == ES_OK) ? 1 : rc;
    }

    const std::uint64_t tReplay0 = steadyNowNs();
    while (tl.cursor < tl.records.size()) {
        bool stepCompleted = false;
        const RecordType rType = tl.records[tl.cursor].type;
        const int rc = tl.engine->replaySingleRecord(
            tl.records[tl.cursor], tl.inStroke, tl.strokeBegin, tl.strokeSamples, stepCompleted);
        ++tl.cursor;
        if (rc != ES_OK) {
            g_lastTimelapseStats.replayNs += (steadyNowNs() - tReplay0);
            return rc;
        }
        // Les enregistrements autres que traits et remplissages peuvent changer la composition
        // sans passer par les tuiles sales (propriétés de calque, undo/redo, import, transformation).
        // Changer de calque actif ne modifie pas l'image : on évite alors la recomposition complète.
        if (rType == RecordType::LAYER_OP) {
            LayerOpPayload op{};
            if (!decodeLayerOp(tl.records[tl.cursor - 1u].payload, op) || op.op != LayerOpKind::SetActive) {
                tl.allTilesDirty = true;
            }
        } else if (rType == RecordType::UNDO || rType == RecordType::REDO ||
                   rType == RecordType::IMPORT || rType == RecordType::TRANSFORM ||
                   rType == RecordType::SELECTION_ERASE || rType == RecordType::SELECTION_TO_LAYER ||
                   rType == RecordType::SELECTIVE_UNDO || rType == RecordType::FORK_LAYER ||
                   rType == RecordType::LAYER_EXTRA || rType == RecordType::ADJUST_COLOR ||
                   rType == RecordType::GRADIENT || rType == RecordType::PATTERN ||
                   rType == RecordType::TRANSFORM_MESH) {
            tl.allTilesDirty = true;
        }
        if (stepCompleted) {
            ++tl.completedSteps;
            const bool isInterval = ((tl.completedSteps - tl.startStep) % tl.strokesPerFrame) == 0;
            const bool isFinal = (tl.completedSteps >= tl.endStep);
            if (isInterval || isFinal) {
                tl.engine->flushAndCollectReadbacks();
                g_lastTimelapseStats.replayNs += (steadyNowNs() - tReplay0);
                if (isFinal) {
                    tl.finished = true;
                }
                const int trc = renderMeasuredThumb();
                return (trc == ES_OK) ? 1 : trc;
            }
        }
    }
    g_lastTimelapseStats.replayNs += (steadyNowNs() - tReplay0);

    tl.finished = true;
    return 0;
}

void Engine::timelapseClose() {
    const std::uint64_t tClose0 = steadyNowNs();
    if (timelapse_) {
        if (timelapse_->engine) {
            timelapse_->engine->resetDocumentState();
        }
        timelapse_.reset();
    }
    g_lastTimelapseStats.closeNs += (steadyNowNs() - tClose0);
}

namespace {

bool decodePatchTilePixels(const TilePatchEntry& te, std::vector<std::uint8_t>& outPx) {
    outPx.resize(kTileBytes);
    if (te.kind == 0u) {
        std::fill(outPx.begin(), outPx.end(), 0u);
        return true;
    }
    if (te.kind == 1u) {
        for (std::size_t i = 0; i < kTileBytes; i += 4) {
            std::memcpy(outPx.data() + i, &te.uniform, 4);
        }
        return true;
    }
    if (te.kind == 2u) {
        const int dec = LZ4_decompress_safe(reinterpret_cast<const char*>(te.data.data()),
                                            reinterpret_cast<char*>(outPx.data()),
                                            static_cast<int>(te.data.size()),
                                            static_cast<int>(kTileBytes));
        return dec == static_cast<int>(kTileBytes);
    }
    if (te.kind == 3u && te.data.size() == kTileBytes) {
        std::memcpy(outPx.data(), te.data.data(), kTileBytes);
        return true;
    }
    return false;
}

} // namespace

int Engine::historyMarkers(es_history_marker* out, int maxCount) {
    if (!docOpen_ || !tileStore_) {
        return ES_ERR_STATE;
    }
    if (!historyPreview_) {
        historyPreview_ = std::make_unique<HistoryPreviewCache>(*this);
    }
    std::vector<es_history_marker> all;
    const int rc = historyPreview_->markers(all);
    if (rc != ES_OK) {
        return rc;
    }
    if (out == nullptr || maxCount <= 0) {
        return static_cast<int>(all.size());
    }
    const int n = std::min(maxCount, static_cast<int>(all.size()));
    for (int i = 0; i < n; ++i) {
        out[i] = all[static_cast<std::size_t>(i)];
    }
    return n;
}

int Engine::historyForkLayer(int step, int layerId) {
    if (!docOpen_ || !tileStore_ || strokeActive_ || transform_.active || !deferredReplay_.empty()) {
        return ES_ERR_STATE;
    }
    if (isGroupNode(layerId)) {
        return ES_ERR_ARGUMENT;
    }
    if (pixelLayerCount() >= static_cast<int>(limits_.max_layers)) {
        return ES_ERR_LIMIT;
    }
    flushAndCollectReadbacks();
    if (!historyPreview_) {
        historyPreview_ = std::make_unique<HistoryPreviewCache>(*this);
    }
    return historyPreview_->forkLayer(step, layerId);
}

int Engine::historyStrokeAt(float x, float y, float tolerance) {
    if (!docOpen_ || strokeActive_ || transform_.active || !deferredReplay_.empty() ||
        !std::isfinite(x) || !std::isfinite(y) || !std::isfinite(tolerance)) return 0;
    // Un trait peut longer le bord : une touche juste hors de la toile, dans la tolérance, le trouve encore.
    const float reach = std::clamp(tolerance, 0.f, 24.f);
    if (x < -reach || y < -reach || x >= cfg_.canvas_w + reach || y >= cfg_.canvas_h + reach) return 0;
    flushAndCollectReadbacks();
    if (!historyPreview_) historyPreview_ = std::make_unique<HistoryPreviewCache>(*this);
    return historyPreview_->strokeAt(x, y, reach);
}

int Engine::historyCanSelectiveUndo(int step) {
    if (!docOpen_ || !tileStore_) {
        return 0;
    }
    if (!historyPreview_) {
        historyPreview_ = std::make_unique<HistoryPreviewCache>(*this);
    }
    return historyPreview_->canSelectiveUndo(step);
}

int Engine::historyStepLayer(int step) {
    if (!docOpen_ || !tileStore_) return 0;
    if (!historyPreview_) historyPreview_ = std::make_unique<HistoryPreviewCache>(*this);
    return historyPreview_->stepLayer(step);
}

int Engine::historySelectivePreview(int step, float keep, int maxSide, std::uint8_t* out, int* outW, int* outH) {
    if (!docOpen_ || !tileStore_ || strokeActive_ || transform_.active || !deferredReplay_.empty()) {
        return ES_ERR_STATE;
    }
    if (maxSide <= 0 || out == nullptr || outW == nullptr || outH == nullptr) return ES_ERR_ARGUMENT;
    flushAndCollectReadbacks();
    if (!historyPreview_) {
        historyPreview_ = std::make_unique<HistoryPreviewCache>(*this);
    }
    return historyPreview_->selectivePreview(step, keep, maxSide, out, outW, outH);
}

int Engine::historySelectiveUndo(int step, float keep) {
    if (!docOpen_ || !tileStore_ || strokeActive_ || transform_.active || !deferredReplay_.empty()) {
        return ES_ERR_STATE;
    }
    flushAndCollectReadbacks();
    if (!historyPreview_) {
        historyPreview_ = std::make_unique<HistoryPreviewCache>(*this);
    }
    return historyPreview_->selectiveUndo(step, keep);
}

int Engine::commitForkLayer(ForkLayerRecord& rec) {
    if (rec.newLayerId == 0u || rec.newLayerId > 0xFFFFu || findLayerIndex(rec.newLayerId) >= 0) {
        return ES_ERR_STATE;
    }
    rec.name = utf8Prefix(rec.name, kMaxForkLayerNameBytes);   // au-delà, le journal ne se relit plus
    std::uint64_t seq = 0;
    const int jrc = appendJournal(RecordType::FORK_LAYER, encodeForkLayer(rec), &seq);
    if (jrc != ES_OK) {
        return jrc;
    }
    const int rc = executeForkLayer(rec, backendReady());
    if (rc != ES_OK) {
        return rc;
    }
    lastCompletedSeq_ = seq;
    return static_cast<int>(rec.newLayerId);
}

int Engine::executeForkLayer(const ForkLayerRecord& rec, bool updateBackend) {
    if (rec.newLayerId == 0u || rec.newLayerId > 0xFFFFu || findLayerIndex(rec.newLayerId) >= 0) {
        return ES_ERR_CORRUPTED;
    }
    const int insertIdx = std::clamp(rec.insertIndex, 0, static_cast<int>(layers_.size()));
    LayerState ls;
    ls.id = rec.newLayerId;
    ls.opacity = rec.opacity;
    ls.blend_mode = rec.blendMode;
    ls.visible = (rec.flags & 1u) != 0u;
    ls.alpha_lock = (rec.flags & 2u) != 0u;
    ls.clip = (rec.flags & 4u) != 0u;
    ls.name = rec.name;
    // Copie d'un calque existant (step 0) : sœur de sa source. Calque repris de la frise : à la racine.
    const int sourceIdx = rec.step == 0u ? findLayerIndex(rec.sourceLayerId) : -1;
    if (sourceIdx >= 0) {
        ls.parent_id = layers_[static_cast<std::size_t>(sourceIdx)].parent_id;
    }
    layers_.insert(layers_.begin() + insertIdx, ls);
    normalizeLayerTree(layers_);
    nextLayerId_ = std::max(nextLayerId_, rec.newLayerId + 1u);

    std::vector<std::uint8_t> px;
    const std::uint16_t nid = static_cast<std::uint16_t>(rec.newLayerId);
    for (const TilePatchEntry& te : rec.tiles) {
        if (te.tx >= tilesX_ || te.ty >= tilesY_ || !decodePatchTilePixels(te, px)) {
            return ES_ERR_CORRUPTED;
        }
        const TileKey key = makeTileKey(nid, te.tx, te.ty);
        tileStore_->write(key, px.data());
        dirtyKeys_.insert(key);
    }

    UndoEntry entry;
    entry.layerChange = LayerChange::Remove;
    entry.layerState.id = rec.newLayerId;
    entry.spilled = false;
    undoStack_.push_back(std::move(entry));
    redoStack_.clear();
    enforceUndoLimits();

    if (updateBackend && backendReady()) {
        syncBackendLayersAndComposites();
    }
    return ES_OK;
}

int Engine::setAnimationOptions(const es_animation_options& opt) {
    animationOptions_.animationMode = (opt.animation_mode != 0);
    animationOptions_.activeFrameLayer = opt.active_frame_layer;
    animationOptions_.prevFrameLayer = opt.prev_frame_layer;
    animationOptions_.nextFrameLayer = opt.next_frame_layer;
    animationOptions_.onionPrevAlpha = std::clamp(opt.onion_prev_alpha, 0.0f, 1.0f);
    animationOptions_.onionNextAlpha = std::clamp(opt.onion_next_alpha, 0.0f, 1.0f);
    animationOptions_.bgLayerId = opt.bg_layer_id;
    syncBackendLayersAndComposites();
    return ES_OK;
}

int Engine::renderAnimationFrame(int frameId, int bgLayerId, int maxSide, std::uint8_t* out, int* outW, int* outH) {
    if (frameId <= 0 || findLayerIndex(static_cast<std::uint32_t>(frameId)) < 0) return ES_ERR_ARGUMENT;
    if (backendReady()) flushAndCollectReadbacks();
    struct RestoreOptions {
        AnimationOptions& options;
        AnimationOptions saved;
        ~RestoreOptions() { options = saved; }
    } restore{animationOptions_, animationOptions_};
    animationOptions_ = AnimationOptions{};
    animationOptions_.animationMode = true;
    animationOptions_.activeFrameLayer = frameId;
    animationOptions_.bgLayerId = bgLayerId;
    return renderThumbnail(maxSide, out, outW, outH);
}

int Engine::exportAnimationGif(const char* path, int maxSide, const std::int32_t* frameLayerIds,
                               int frameCount, int bgLayerId, int fps, const std::int32_t* frameHolds) {
    if (!docOpen_ || !tileStore_) {
        return ES_ERR_STATE;
    }
    if (path == nullptr || maxSide <= 0 || frameLayerIds == nullptr || frameCount <= 0 || fps <= 0) {
        return ES_ERR_ARGUMENT;
    }
    if (frameHolds && (fps < 4 || fps > 24 ||
        std::any_of(frameHolds, frameHolds + frameCount, [](int hold) { return hold < 1 || hold > 120; }))) {
        return ES_ERR_ARGUMENT;
    }
    flushAndCollectReadbacks();

    int outW = 0;
    int outH = 0;
    std::vector<std::uint8_t> frameRgba(static_cast<std::size_t>(maxSide) * static_cast<std::size_t>(maxSide) * 4u);

    formats::GifWriter writer;
    bool opened = false;
    const int legacyDelayCs = std::max(2, (100 + fps / 2) / fps);
    std::int64_t elapsedTicks = 0;
    std::int64_t elapsedCs = 0;
    int rc = ES_OK;

    for (int i = 0; i < frameCount; ++i) {
        rc = renderAnimationFrame(frameLayerIds[i], bgLayerId, maxSide, frameRgba.data(), &outW, &outH);
        if (rc != ES_OK) {
            break;
        }
        if (!opened) {
            if (!writer.open(path, outW, outH)) {
                rc = ES_ERR_IO;
                break;
            }
            opened = true;
        }
        int delayCs = legacyDelayCs;
        if (frameHolds) {
            elapsedTicks += frameHolds[i];
            const std::int64_t endCs = (elapsedTicks * 100 + fps / 2) / fps;
            delayCs = static_cast<int>(endCs - elapsedCs);
            elapsedCs = endCs;
        }
        if (!writer.addFrame(frameRgba.data(), delayCs)) {
            rc = ES_ERR_IO;
            break;
        }
    }
    if (opened && !writer.close() && rc == ES_OK) {
        rc = ES_ERR_IO;
    }
    return rc;
}

int Engine::copyLayerGroup(const std::int32_t* ids, int count, const char* name, float opacity, int blendMode) {
    if (!docOpen_ || !tileStore_ || strokeActive_ || transform_.active || !deferredReplay_.empty()) return ES_ERR_STATE;
    if (ids == nullptr || count < 2 || count > static_cast<int>(layers_.size()) ||
        name == nullptr || name[0] == '\0' || std::strlen(name) > 240 ||
        !std::isfinite(opacity) || opacity < 0.0f || opacity > 1.0f || !isValidBlendMode(blendMode)) {
        return ES_ERR_ARGUMENT;
    }
    if (nextLayerId_ > 0xFFFEu) return ES_ERR_MEMORY;

    std::vector<int> indices;
    indices.reserve(static_cast<std::size_t>(count));
    for (int i = 0; i < count; ++i) {
        const int index = findLayerIndex(static_cast<std::uint32_t>(ids[i]));
        if (index < 0 || layers_[static_cast<std::size_t>(index)].isGroup()) return ES_ERR_ARGUMENT;
        indices.push_back(index);
    }
    std::sort(indices.begin(), indices.end());
    const int first = indices.front();
    for (int i = 0; i < count; ++i) {
        const int index = indices[static_cast<std::size_t>(i)];
        const int base = findClipBaseIndex(index);
        if (index != first + i || (base >= 0 && base < first) ||
            layers_[static_cast<std::size_t>(index)].parent_id != layers_[static_cast<std::size_t>(first)].parent_id) {
            return ES_ERR_ARGUMENT;
        }
    }
    if (pixelLayerCount() >= static_cast<int>(limits_.max_layers)) return ES_ERR_LIMIT;

    flushAndCollectReadbacks();
    ForkLayerRecord rec;
    rec.sourceLayerId = layers_[static_cast<std::size_t>(first)].id;
    rec.newLayerId = nextLayerId_;
    rec.insertIndex = first + count;
    // Même masqué, un calque non écrêté devient la base des calques écrêtés qui le suivent.
    while (rec.insertIndex < static_cast<int>(layers_.size()) && layers_[static_cast<std::size_t>(rec.insertIndex)].clip &&
           layers_[static_cast<std::size_t>(rec.insertIndex)].parent_id ==
               layers_[static_cast<std::size_t>(first)].parent_id) {
        ++rec.insertIndex;
    }
    rec.opacity = opacity;
    rec.blendMode = blendMode;
    rec.flags = 0; // Copie masquée au départ pour conserver la composition visible.
    rec.name = name;
    std::vector<std::uint8_t> tile(kTileBytes), layer(kTileBytes), clip(kTileBytes), packed(kTileBytes);
    constexpr std::size_t maxPackedBytes = 4u * 1024u * 1024u;
    std::size_t packedBytes = 0;
    for (std::uint16_t ty = 0; ty < tilesY_; ++ty) {
        for (std::uint16_t tx = 0; tx < tilesX_; ++tx) {
            composeTileRowsWithScratch(tx, ty, 0, kTileSize, tile.data(), false, layer, clip, first, first + count);
            std::uint32_t color = 0;
            std::memcpy(&color, tile.data(), sizeof(color));
            bool uniform = true;
            for (std::size_t i = 4; i < kTileBytes && uniform; i += 4) {
                uniform = std::memcmp(&color, tile.data() + i, 4) == 0;
            }
            if (uniform && color == 0) continue;
            TilePatchEntry patch;
            patch.tx = tx;
            patch.ty = ty;
            if (uniform) {
                patch.kind = 1u;
                patch.uniform = color;
            } else {
                const int n = LZ4_compress_default(reinterpret_cast<const char*>(tile.data()),
                    reinterpret_cast<char*>(packed.data()), static_cast<int>(kTileBytes), static_cast<int>(kTileBytes) - 1);
                const auto size = n > 0 ? static_cast<std::size_t>(n) : kTileBytes;
                if (size > maxPackedBytes - packedBytes) return ES_ERR_MEMORY;
                packedBytes += size;
                patch.kind = n > 0 ? 2u : 3u;
                const auto* bytes = n > 0 ? packed.data() : tile.data();
                patch.data.assign(bytes, bytes + size);
            }
            rec.tiles.push_back(std::move(patch));
        }
    }
    if (rec.tiles.empty()) return ES_ERR_STATE;
    return commitForkLayer(rec);
}

int Engine::setCopySuffix(const char* utf8) {
    if (utf8 == nullptr || utf8[0] == '\0') return ES_ERR_ARGUMENT;
    copySuffix_ = utf8;
    return ES_OK;
}

int Engine::duplicateLayer(int id) {
    if (!docOpen_ || !tileStore_ || strokeActive_ || transform_.active || !deferredReplay_.empty() || id <= 0) {
        return ES_ERR_STATE;
    }
    if (nextLayerId_ > 0xFFFEu) {
        return ES_ERR_MEMORY;
    }
    flushAndCollectReadbacks();
    const int srcIdx = findLayerIndex(static_cast<std::uint32_t>(id));
    if (srcIdx < 0) {
        return ES_ERR_ARGUMENT;
    }
    // Groupe (avec son sous-arbre), calque masqué, vectoriel, lié ou transformé : opération de structure journalisée,
    // qui recopie l'état du calque et pas seulement ses tuiles locales.
    if (layers_[static_cast<std::size_t>(srcIdx)].isGroup() ||
        layers_[static_cast<std::size_t>(srcIdx)].requiresRasterProjection() ||
        hasMask(layers_[static_cast<std::size_t>(srcIdx)]) ||
        layers_[static_cast<std::size_t>(srcIdx)].isVector()) {
        const int end = subtreeEnd(srcIdx);
        int added = 0;
        for (int i = srcIdx; i < end; ++i) {
            added += layers_[static_cast<std::size_t>(i)].isGroup() ? 0 : 1;
        }
        const bool tooDeep = layers_[static_cast<std::size_t>(srcIdx)].isGroup() &&
                             ancestorCount(srcIdx) + groupLevels(srcIdx) > static_cast<int>(limits_.max_group_depth);
        if (pixelLayerCount() + added > static_cast<int>(limits_.max_layers) || tooDeep) {
            return ES_ERR_LIMIT;
        }
        if (nextLayerId_ + static_cast<std::uint32_t>(end - srcIdx) - 1u > 0xFFFEu) {
            return ES_ERR_MEMORY;
        }
        LayerOpPayload op{};
        op.op = LayerOpKind::Duplicate;
        op.layerId = static_cast<std::uint32_t>(id);
        for (int i = 0; i < end - srcIdx; ++i) {
            op.ids.push_back(nextLayerId_ + static_cast<std::uint32_t>(i));
        }
        const int rc = commitGroupOp(op);
        return rc == ES_OK ? static_cast<int>(op.ids.front()) : rc;
    }
    if (pixelLayerCount() >= static_cast<int>(limits_.max_layers)) return ES_ERR_LIMIT;
    const LayerState& src = layers_[static_cast<std::size_t>(srcIdx)];

    ForkLayerRecord rec;
    rec.step = 0u;
    rec.sourceLayerId = src.id;
    rec.newLayerId = nextLayerId_;
    rec.insertIndex = srcIdx + 1;
    rec.opacity = src.opacity;
    rec.blendMode = src.blend_mode;
    rec.flags = static_cast<std::uint8_t>((src.visible ? 1u : 0u) |
                                          (src.alpha_lock ? 2u : 0u) |
                                          (src.clip ? 4u : 0u));
    rec.name = src.name + " (" + copySuffix_ + ")";

    std::vector<std::uint8_t> px(kTileBytes);
    std::vector<std::uint8_t> packed(kTileBytes);
    const std::uint16_t lid = static_cast<std::uint16_t>(src.id);
    for (std::uint16_t ty = 0; ty < tilesY_; ++ty) {
        for (std::uint16_t tx = 0; tx < tilesX_; ++tx) {
            const TileKey key = makeTileKey(lid, tx, ty);
            if (tileStore_->state(key) == TileState::Empty) {
                continue;
            }
            tileStore_->read(key, px.data());
            std::uint32_t first = 0;
            std::memcpy(&first, px.data(), 4);
            bool uniform = true;
            for (std::size_t i = 4; i < kTileBytes && uniform; i += 4) {
                uniform = std::memcmp(px.data() + i, px.data(), 4) == 0;
            }
            if (uniform && first == 0u) {
                continue;
            }
            TilePatchEntry te;
            te.tx = tx;
            te.ty = ty;
            if (uniform) {
                te.kind = 1u;
                te.uniform = first;
            } else {
                const int n = LZ4_compress_default(reinterpret_cast<const char*>(px.data()),
                                                   reinterpret_cast<char*>(packed.data()),
                                                   static_cast<int>(kTileBytes), static_cast<int>(kTileBytes) - 1);
                if (n > 0) {
                    te.kind = 2u;
                    te.data.assign(packed.begin(), packed.begin() + n);
                } else {
                    te.kind = 3u;
                    te.data = px;
                }
            }
            rec.tiles.push_back(std::move(te));
        }
    }
    return commitForkLayer(rec);
}

int Engine::mergeLayerDown(int id) {
    if (!docOpen_ || !tileStore_ || strokeActive_ || transform_.active || !deferredReplay_.empty() || id <= 0) {
        return ES_ERR_STATE;
    }
    flushAndCollectReadbacks();
    const int idx = findLayerIndex(static_cast<std::uint32_t>(id));
    if (idx <= 0) {
        return ES_ERR_STATE;
    }
    // Le calque du dessous doit être un frère, et un calque (pas un groupe).
    const LayerState& lower = layers_[static_cast<std::size_t>(idx - 1)];
    if (lower.parent_id != layers_[static_cast<std::size_t>(idx)].parent_id || lower.isGroup()) {
        return ES_ERR_STATE;
    }
    const LayerState& source = layers_[static_cast<std::size_t>(idx)];
    if (hasRasterLinkOutsideRange(idx, subtreeEnd(idx)) || lower.linked_raster_id != 0 ||
        source.linked_raster_id != 0 || lower.linked_sheet_layer != 0 ||
        source.linked_sheet_layer != 0) return ES_ERR_STATE;
    // La fusion écrit des tuiles locales : un calque transformé y perdrait sa matrice.
    if (source.has_raster_affine || lower.has_raster_affine) return ES_ERR_UNSUPPORTED;
    // Un membre du groupe qui reflète le calque d'en dessous lirait des pixels déjà fusionnés.
    for (int i = idx; i < subtreeEnd(idx); ++i) {
        if (layers_[static_cast<std::size_t>(i)].linked_raster_id == lower.id) return ES_ERR_STATE;
    }
    // Un groupe se fusionne avec son apparence exacte : visible, sur un calque non verrouillé en alpha.
    if (source.isGroup() && (!source.visible || lower.alpha_lock)) {
        return ES_ERR_STATE;
    }
    // Op 7 : calque écrêté sur le calque qui le reçoit, l'écrêtage est cuit.
    const std::uint8_t mergeOp = source.clip && findClipBaseIndex(idx) == idx - 1 ? 7u : 1u;
    LayerExtraRecord rec{mergeOp, static_cast<std::uint32_t>(id)};
    std::uint64_t seq = 0;
    const int jrc = appendJournal(RecordType::LAYER_EXTRA, encodeLayerExtra(rec), &seq);
    if (jrc != ES_OK) {
        return jrc;
    }
    const int rc = executeLayerExtra(rec, backendReady());
    if (rc == ES_OK) {
        lastCompletedSeq_ = seq;
    }
    return rc;
}

int Engine::clearLayer(int id) {
    if (!docOpen_ || !tileStore_ || strokeActive_ || transform_.active || !deferredReplay_.empty() || id <= 0) {
        return ES_ERR_STATE;
    }
    if (isProjectedLayer(static_cast<std::uint32_t>(id))) return ES_ERR_UNSUPPORTED;
    flushAndCollectReadbacks();
    const int idx = findLayerIndex(static_cast<std::uint32_t>(id));
    if (idx >= 0 && layers_[static_cast<std::size_t>(idx)].isGroup()) {
        return ES_ERR_ARGUMENT;
    }
    if (idx < 0 || layers_[static_cast<std::size_t>(idx)].alpha_lock) {
        return ES_ERR_STATE;
    }
    LayerExtraRecord rec{2u, static_cast<std::uint32_t>(id)};
    std::uint64_t seq = 0;
    const int jrc = appendJournal(RecordType::LAYER_EXTRA, encodeLayerExtra(rec), &seq);
    if (jrc != ES_OK) {
        return jrc;
    }
    const int rc = executeLayerExtra(rec, backendReady());
    if (rc == ES_OK) {
        lastCompletedSeq_ = seq;
    }
    return rc;
}

int Engine::flipLayer(int id, bool horizontal) {
    if (!docOpen_ || !tileStore_ || strokeActive_ || transform_.active || !deferredReplay_.empty() || id <= 0) {
        return ES_ERR_STATE;
    }
    if (isProjectedLayer(static_cast<std::uint32_t>(id))) return ES_ERR_UNSUPPORTED;
    flushAndCollectReadbacks();
    const int idx = findLayerIndex(static_cast<std::uint32_t>(id));
    if (idx < 0) {
        return ES_ERR_ARGUMENT;
    }
    if (layers_[static_cast<std::size_t>(idx)].isGroup()) {
        return ES_ERR_UNSUPPORTED;
    }
    // Ops 5 / 6 : le masque lié suit (les anciens journaux, en 3 / 4, ne le retournaient pas).
    const bool withMask = hasMask(layers_[static_cast<std::size_t>(idx)]);
    const unsigned flipOp = horizontal ? (withMask ? 5u : 3u) : (withMask ? 6u : 4u);
    LayerExtraRecord rec{static_cast<std::uint8_t>(flipOp), static_cast<std::uint32_t>(id)};
    std::uint64_t seq = 0;
    const int jrc = appendJournal(RecordType::LAYER_EXTRA, encodeLayerExtra(rec), &seq);
    if (jrc != ES_OK) {
        return jrc;
    }
    const int rc = executeLayerExtra(rec, backendReady());
    if (rc == ES_OK) {
        lastCompletedSeq_ = seq;
    }
    return rc;
}

int Engine::executeLayerExtra(const LayerExtraRecord& rec, bool updateBackend) {
    noteSourceEdit(rec.layerId);
    const int idx = findLayerIndex(rec.layerId);
    if (idx < 0) {
        return ES_ERR_CORRUPTED;
    }
    const std::uint16_t lid = static_cast<std::uint16_t>(rec.layerId);
    const std::vector<std::uint8_t> zero(kTileBytes, 0u);

    if (rec.op == 1u || rec.op == 7u) {
        // MergeDown : le résultat garde l'apparence affichée, masques cuits, et n'a pas de masque.
        if (idx <= 0) {
            return ES_ERR_CORRUPTED;
        }
        if (layers_[static_cast<std::size_t>(idx)].isGroup()) {
            return executeGroupMergeDown(idx, updateBackend);
        }
        const LayerState srcLayer = layers_[static_cast<std::size_t>(idx)];
        const LayerState dstLayer = layers_[static_cast<std::size_t>(idx - 1)];
        const std::uint16_t dstLid = static_cast<std::uint16_t>(dstLayer.id);
        const std::uint8_t opByte = pixel_math::floatToByte(std::clamp(srcLayer.opacity, 0.0f, 1.0f));
        const BlendMode mode = static_cast<BlendMode>(srcLayer.blend_mode);
        const bool dstMasked = hasActiveMask(dstLayer);

        UndoEntry entry;
        entry.layerChange = LayerChange::Insert;
        entry.layerState = srcLayer;
        entry.layerIndex = idx;
        if (dstLayer.isVector()) {
            UndoEntry::VectorLayerBackup vb;
            vb.id = dstLayer.id;
            vb.kind = dstLayer.kind;
            vb.hasVector = dstLayer.has_vector;
            vb.data = dstLayer.vector_data;
            entry.canvasVectorMetas.push_back(std::move(vb));
        }
        if (hasMask(dstLayer)) {
            entry.maskProps.push_back(MaskProps{
                dstLayer.id, static_cast<std::uint8_t>(dstLayer.group_flags & (kNodeFlagHasMask | kNodeFlagMaskEnabled)),
                dstLayer.mask_default});
        }

        std::vector<std::uint8_t> srcPx(kTileBytes);
        std::vector<std::uint8_t> dstPx(kTileBytes);
        std::vector<std::uint8_t> clipPx;
        for (std::uint16_t ty = 0; ty < tilesY_; ++ty) {
            for (std::uint16_t tx = 0; tx < tilesX_; ++tx) {
                const TileKey sk = makeTileKey(lid, tx, ty);
                const TileKey dk = makeTileKey(dstLid, tx, ty);
                const bool hasSrc = tileStore_->state(sk) != TileState::Empty;
                // La fusion cuit le masque et l'éclairage du relief dans les pixels.
                const bool bake = (dstMasked || reliefShown(dstLayer)) && tileStore_->state(dk) != TileState::Empty;
                if (hasSrc || bake) {
                    if (hasSrc) {
                        captureInto(entry, sk);
                    }
                    captureInto(entry, dk);
                    if (tileStore_->state(dk) == TileState::Empty) {
                        std::fill(dstPx.begin(), dstPx.end(), 0u);
                    } else {
                        tileStore_->read(dk, dstPx.data());
                        applyLayerMask(dk, dstPx.data());
                        applyRelief(dstLayer, tx, ty, dstPx.data());
                    }
                    const bool blend = hasSrc && opByte > 0u;
                    if (blend) {
                        tileStore_->read(sk, srcPx.data());
                        applyLayerMask(sk, srcPx.data());
                        applyRelief(srcLayer, tx, ty, srcPx.data());
                        if (rec.op == 7u) {
                            clipPx = dstPx;
                        }
                        blendTileRange(dstPx.data(), srcPx.data(), rec.op == 7u ? clipPx.data() : nullptr, opByte, mode,
                                       0, kTileBytes);
                    }
                    if (blend || bake) {
                        tileStore_->write(dk, dstPx.data());
                        dirtyKeys_.insert(dk);
                    }
                    if (hasSrc) {
                        tileStore_->write(sk, zero.data());
                        dirtyKeys_.insert(sk);
                    }
                }
                for (const TileKey mk : {sk | kLayerMask8Plane, dk | kLayerMask8Plane}) {
                    if (tileStore_->state(mk) != TileState::Empty) {
                        captureInto(entry, mk);
                        storeTile(mk, nullptr);
                        dirtyKeys_.insert(mk);
                    }
                }
                spillGrowingEntry(entry);
            }
        }
        // Les hauteurs partent après la cuisson de toutes les tuiles : l'éclairage lit les tuiles voisines.
        for (std::uint16_t ty = 0; ty < tilesY_; ++ty) {
            for (std::uint16_t tx = 0; tx < tilesX_; ++tx) {
                for (const std::uint16_t id : {lid, dstLid}) {
                    const TileKey hk = makeTileKey(id, tx, ty) | kLayerHeightPlane;
                    if (tileStore_->state(hk) != TileState::Empty) {
                        captureInto(entry, hk);
                        storeTile(hk, nullptr);
                        dirtyKeys_.insert(hk);
                    }
                }
            }
            spillGrowingEntry(entry);
        }
        LayerState& merged = layers_[static_cast<std::size_t>(idx - 1)];
        merged.group_flags = static_cast<std::uint8_t>(merged.group_flags & ~(kNodeFlagHasMask | kNodeFlagMaskEnabled));
        merged.mask_default = 255;
        if (merged.isVector()) {
            merged.kind = kNodeLayer;
            merged.has_vector = false;
            merged.vector_data = VectorLayerData{};
        }
        layers_.erase(layers_.begin() + idx);
        renumberLayers();
        if (activeLayerId_ == srcLayer.id) {
            activeLayerId_ = dstLayer.id;
        }
        entry.spilled = false;
        undoStack_.push_back(std::move(entry));
        redoStack_.clear();
        enforceUndoLimits();
    } else if (rec.op == 2u) {
        // Clear
        UndoEntry entry;
        bool hadVectorPaths = false;
        LayerState& clearLayer = layers_[static_cast<std::size_t>(idx)];
        if (clearLayer.isVector()) {
            entry.layerState.id = clearLayer.id;
            entry.layerState.kind = clearLayer.kind;
            entry.layerState.has_vector = clearLayer.has_vector;
            entry.layerState.vector_data = clearLayer.vector_data;
            hadVectorPaths = !clearLayer.vector_data.paths.empty();
            clearLayer.vector_data.paths.clear();
        }
        for (std::uint16_t ty = 0; ty < tilesY_; ++ty) {
            for (std::uint16_t tx = 0; tx < tilesX_; ++tx) {
                const TileKey k = makeTileKey(lid, tx, ty);
                if (tileStore_->state(k) == TileState::Empty) {
                    continue;
                }
                UndoTileSnapshot snap = captureSnapshotFromStore(k);
                entry.ramBytes += (snap.kind == UndoTileSnapshot::Kind::Uniform) ? 4u : snap.data.size();
                entry.tiles.push_back(std::move(snap));
                tileStore_->write(k, zero.data());
                dirtyKeys_.insert(k);
                spillGrowingEntry(entry);
            }
        }
        if (!entry.tiles.empty() || hadVectorPaths) {
            entry.spilled = false;
            undoStack_.push_back(std::move(entry));
            redoStack_.clear();
            enforceUndoLimits();
        }
    } else if (rec.op >= 3u && rec.op <= 6u) {
        // FlipH (3, 5) / FlipV (4, 6) via clé temporaire layerId = 0xFFFFu ; 5 et 6 retournent aussi le masque.
        const bool horiz = (rec.op == 3u || rec.op == 5u);
        const int cw = static_cast<int>(cfg_.canvas_w);
        const int ch = static_cast<int>(cfg_.canvas_h);
        if (layers_[static_cast<std::size_t>(idx)].isVector()) {
            LayerState& vLayer = layers_[static_cast<std::size_t>(idx)];
            UndoEntry entry;
            entry.layerState.id = vLayer.id;
            entry.layerState.kind = vLayer.kind;
            entry.layerState.has_vector = vLayer.has_vector;
            entry.layerState.vector_data = vLayer.vector_data;
            const bool hadPaths = !vLayer.vector_data.paths.empty();
            for (VectorPath& p : vLayer.vector_data.paths) {
                for (VectorNode& n : p.nodes) {
                    if (horiz) {
                        n.x = static_cast<float>(cw) - n.x;
                        n.in_x = static_cast<float>(cw) - n.in_x;
                        n.out_x = static_cast<float>(cw) - n.out_x;
                    } else {
                        n.y = static_cast<float>(ch) - n.y;
                        n.in_y = static_cast<float>(ch) - n.in_y;
                        n.out_y = static_cast<float>(ch) - n.out_y;
                    }
                }
            }
            if (hadPaths) {
                rasterizeVectorLayerTiles(rec.layerId, nullptr, &entry, false);
            }
            if (rec.op >= 5u && hasMask(vLayer)) {
                flipMask(rec.layerId, horiz, entry);
            }
            if (!entry.tiles.empty() || hadPaths) {
                entry.spilled = false;
                undoStack_.push_back(std::move(entry));
                redoStack_.clear();
                enforceUndoLimits();
            }
        } else {
        constexpr std::uint16_t kTempLid = 0xFFFFu;

        std::vector<std::uint8_t> dstPx(kTileBytes);
        std::vector<std::uint8_t> srcA(kTileBytes);
        std::vector<std::uint8_t> srcB(kTileBytes);

        for (int ty = 0; ty < static_cast<int>(tilesY_); ++ty) {
            for (int tx = 0; tx < static_cast<int>(tilesX_); ++tx) {
                std::fill(dstPx.begin(), dstPx.end(), 0u);
                const int y0 = ty * kTileSize;
                const int y1 = std::min(ch, y0 + kTileSize);
                const int x0 = tx * kTileSize;
                const int x1 = std::min(cw, x0 + kTileSize);
                bool anyNonZero = false;

                if (horiz) {
                    const int srcXMax = cw - 1 - x0;
                    const int srcXMin = cw - x1;
                    const int stx0 = srcXMin / kTileSize;
                    const int stx1 = srcXMax / kTileSize;
                    const TileKey k0 = makeTileKey(lid, static_cast<std::uint16_t>(stx0), static_cast<std::uint16_t>(ty));
                    const bool has0 = (tileStore_->state(k0) != TileState::Empty);
                    if (has0) tileStore_->read(k0, srcA.data());
                    const bool two = (stx1 != stx0);
                    const TileKey k1 = two ? makeTileKey(lid, static_cast<std::uint16_t>(stx1), static_cast<std::uint16_t>(ty)) : 0u;
                    const bool has1 = two && (tileStore_->state(k1) != TileState::Empty);
                    if (has1) tileStore_->read(k1, srcB.data());
                    if (has0 || has1) {
                        for (int cy = y0; cy < y1; ++cy) {
                            const int ly = cy - y0;
                            for (int cx = x0; cx < x1; ++cx) {
                                const int sx = cw - 1 - cx;
                                const int stx = sx / kTileSize;
                                const bool useB = (stx != stx0);
                                if ((useB && !has1) || (!useB && !has0)) continue;
                                const std::uint8_t* sp = (useB ? srcB.data() : srcA.data()) +
                                    (static_cast<std::size_t>(ly) * kTileSize + static_cast<std::size_t>(sx % kTileSize)) * 4u;
                                std::uint8_t* dp = dstPx.data() +
                                    (static_cast<std::size_t>(ly) * kTileSize + static_cast<std::size_t>(cx - x0)) * 4u;
                                std::memcpy(dp, sp, 4u);
                                if (sp[3] != 0u) anyNonZero = true;
                            }
                        }
                    }
                } else {
                    const int srcYMax = ch - 1 - y0;
                    const int srcYMin = ch - y1;
                    const int sty0 = srcYMin / kTileSize;
                    const int sty1 = srcYMax / kTileSize;
                    const TileKey k0 = makeTileKey(lid, static_cast<std::uint16_t>(tx), static_cast<std::uint16_t>(sty0));
                    const bool has0 = (tileStore_->state(k0) != TileState::Empty);
                    if (has0) tileStore_->read(k0, srcA.data());
                    const bool two = (sty1 != sty0);
                    const TileKey k1 = two ? makeTileKey(lid, static_cast<std::uint16_t>(tx), static_cast<std::uint16_t>(sty1)) : 0u;
                    const bool has1 = two && (tileStore_->state(k1) != TileState::Empty);
                    if (has1) tileStore_->read(k1, srcB.data());
                    if (has0 || has1) {
                        for (int cy = y0; cy < y1; ++cy) {
                            const int sy = ch - 1 - cy;
                            const int sty = sy / kTileSize;
                            const bool useB = (sty != sty0);
                            if ((useB && !has1) || (!useB && !has0)) continue;
                            const std::uint8_t* sp = (useB ? srcB.data() : srcA.data()) +
                                (static_cast<std::size_t>(sy % kTileSize) * kTileSize + static_cast<std::size_t>(0)) * 4u;
                            std::uint8_t* dp = dstPx.data() +
                                (static_cast<std::size_t>(cy - y0) * kTileSize) * 4u;
                            std::memcpy(dp, sp, static_cast<std::size_t>(x1 - x0) * 4u);
                            anyNonZero = true;
                        }
                    }
                }
                if (anyNonZero) {
                    tileStore_->write(makeTileKey(kTempLid, static_cast<std::uint16_t>(tx), static_cast<std::uint16_t>(ty)),
                                      dstPx.data());
                }
            }
        }

        UndoEntry entry;
        for (std::uint16_t ty = 0; ty < tilesY_; ++ty) {
            for (std::uint16_t tx = 0; tx < tilesX_; ++tx) {
                const TileKey dk = makeTileKey(lid, tx, ty);
                const TileKey tk = makeTileKey(kTempLid, tx, ty);
                const bool hadDst = (tileStore_->state(dk) != TileState::Empty);
                const bool hasTmp = (tileStore_->state(tk) != TileState::Empty);
                if (!hadDst && !hasTmp) continue;

                UndoTileSnapshot snap = captureSnapshotFromStore(dk);
                entry.ramBytes += (snap.kind == UndoTileSnapshot::Kind::Uniform) ? 4u : snap.data.size();
                entry.tiles.push_back(std::move(snap));

                if (hasTmp) {
                    tileStore_->read(tk, dstPx.data());
                    tileStore_->write(dk, dstPx.data());
                    tileStore_->write(tk, zero.data());
                } else {
                    tileStore_->write(dk, zero.data());
                }
                dirtyKeys_.insert(dk);
                spillGrowingEntry(entry);
            }
        }
        if (rec.op >= 5u && hasMask(layers_[static_cast<std::size_t>(idx)])) {
            flipMask(rec.layerId, horiz, entry);
        }
        if (!entry.tiles.empty()) {
            entry.spilled = false;
            undoStack_.push_back(std::move(entry));
            redoStack_.clear();
            enforceUndoLimits();
        }
        }
    }

    refreshEditTarget();
    if (updateBackend && backend_) {
        uploadActiveLayerToBackend(true);
        syncBackendLayersAndComposites();
    }
    return ES_OK;
}

void Engine::flipMask(std::uint32_t nodeId, bool horizontal, UndoEntry& entry) {
    const LayerState* node = findNode(nodeId);
    if (node == nullptr) {
        return;
    }
    const std::uint8_t def = node->mask_default;
    const int cw = static_cast<int>(cfg_.canvas_w);
    const int ch = static_cast<int>(cfg_.canvas_h);
    constexpr std::uint16_t kTempLid = 0xFFFFu;
    auto keyOf = [](std::uint16_t lid, int tx, int ty) {
        return makeTileKey(lid, static_cast<std::uint16_t>(tx), static_cast<std::uint16_t>(ty)) | kLayerMask8Plane;
    };
    const auto lid = static_cast<std::uint16_t>(nodeId);
    std::vector<std::uint8_t> values(kMaskTileBytes), first(kMaskTileBytes), second(kMaskTileBytes);
    for (int ty = 0; ty < static_cast<int>(tilesY_); ++ty) {
        for (int tx = 0; tx < static_cast<int>(tilesX_); ++tx) {
            const int x0 = tx * kTileSize, x1 = std::min(cw, x0 + kTileSize);
            const int y0 = ty * kTileSize, y1 = std::min(ch, y0 + kTileSize);
            // Une tuile retournée chevauche au plus deux tuiles sources.
            const int low = horizontal ? (cw - x1) / kTileSize : (ch - y1) / kTileSize;
            const int high = horizontal ? (cw - 1 - x0) / kTileSize : (ch - 1 - y0) / kTileSize;
            readMaskTile(*node, horizontal ? low : tx, horizontal ? ty : low, first.data());
            readMaskTile(*node, horizontal ? high : tx, horizontal ? ty : high, second.data());
            std::fill(values.begin(), values.end(), def);
            for (int y = y0; y < y1; ++y) {
                for (int x = x0; x < x1; ++x) {
                    const int sx = horizontal ? cw - 1 - x : x;
                    const int sy = horizontal ? y : ch - 1 - y;
                    const bool useFirst = (horizontal ? sx : sy) / kTileSize == low;
                    values[static_cast<std::size_t>(y - y0) * kTileWidth + static_cast<std::size_t>(x - x0)] =
                        (useFirst ? first : second)[static_cast<std::size_t>(sy % kTileSize) * kTileWidth +
                                                    static_cast<std::size_t>(sx % kTileSize)];
                }
            }
            if (std::any_of(values.begin(), values.end(), [def](std::uint8_t v) { return v != def; })) {
                tileStore_->write(keyOf(kTempLid, tx, ty), values.data());   // tuile de travail, hors compte
            }
        }
    }
    for (int ty = 0; ty < static_cast<int>(tilesY_); ++ty) {
        for (int tx = 0; tx < static_cast<int>(tilesX_); ++tx) {
            const TileKey dk = keyOf(lid, tx, ty);
            const TileKey tk = keyOf(kTempLid, tx, ty);
            const bool hasTemp = tileStore_->state(tk) != TileState::Empty;
            if (tileStore_->state(dk) == TileState::Empty && !hasTemp) {
                continue;
            }
            captureInto(entry, dk);
            if (hasTemp) {
                tileStore_->read(tk, values.data());
                writeMaskTile(dk, values.data(), def);
                tileStore_->erase(tk);
            } else {
                storeTile(dk, nullptr);
                dirtyKeys_.insert(dk);
            }
            spillGrowingEntry(entry);
        }
    }
}

namespace {

void rgbToHsl(float r, float g, float b, float& h, float& s, float& l) noexcept {
    const float maxC = std::max({r, g, b});
    const float minC = std::min({r, g, b});
    l = 0.5f * (maxC + minC);
    const float d = maxC - minC;
    if (d <= 1e-6f) {
        h = 0.0f;
        s = 0.0f;
        return;
    }
    s = (l > 0.5f) ? (d / (2.0f - maxC - minC)) : (d / (maxC + minC));
    if (maxC == r) {
        h = (g - b) / d + (g < b ? 6.0f : 0.0f);
    } else if (maxC == g) {
        h = (b - r) / d + 2.0f;
    } else {
        h = (r - g) / d + 4.0f;
    }
    h /= 6.0f;
}

float hueToRgb(float p, float q, float t) noexcept {
    if (t < 0.0f) t += 1.0f;
    if (t > 1.0f) t -= 1.0f;
    if (t < 1.0f / 6.0f) return p + (q - p) * 6.0f * t;
    if (t < 0.5f) return q;
    if (t < 2.0f / 3.0f) return p + (q - p) * (2.0f / 3.0f - t) * 6.0f;
    return p;
}

void hslToRgb(float h, float s, float l, float& r, float& g, float& b) noexcept {
    if (s <= 1e-6f) {
        r = g = b = l;
        return;
    }
    const float q = (l < 0.5f) ? (l * (1.0f + s)) : (l + s - l * s);
    const float p = 2.0f * l - q;
    r = hueToRgb(p, q, h + 1.0f / 3.0f);
    g = hueToRgb(p, q, h);
    b = hueToRgb(p, q, h - 1.0f / 3.0f);
}

void applyColorAdjustments(std::uint8_t& r8, std::uint8_t& g8, std::uint8_t& b8,
                           const AdjustColorRecord& adj) noexcept {
    float r = static_cast<float>(r8) / 255.0f;
    float g = static_cast<float>(g8) / 255.0f;
    float b = static_cast<float>(b8) / 255.0f;

    if (adj.hueDeg != 0.0f || adj.saturation != 0.0f) {
        float h = 0.0f, s = 0.0f, l = 0.0f;
        rgbToHsl(r, g, b, h, s, l);
        h = std::fmod(h + adj.hueDeg / 360.0f, 1.0f);
        if (h < 0.0f) h += 1.0f;
        const float satFactor = adj.saturation / 100.0f;
        if (satFactor < 0.0f) {
            s *= (1.0f + satFactor);
        } else {
            s = s + (1.0f - s) * satFactor;
        }
        s = std::clamp(s, 0.0f, 1.0f);
        hslToRgb(h, s, l, r, g, b);
    }

    if (adj.lightness != 0.0f) {
        const float lv = adj.lightness / 100.0f;
        auto softLight = [lv](float c) noexcept -> float {
            if (lv > 0.0f) return c + (1.0f - c) * lv * 0.65f;
            return c * (1.0f + lv * 0.85f);
        };
        r = softLight(r);
        g = softLight(g);
        b = softLight(b);
    }

    if (adj.contrast != 0.0f) {
        const float cf = 1.0f + (adj.contrast / 100.0f);
        const float factor = (cf <= 0.0f) ? 0.0f : (cf * cf);
        r = 0.5f + (r - 0.5f) * factor;
        g = 0.5f + (g - 0.5f) * factor;
        b = 0.5f + (b - 0.5f) * factor;
    }

    r8 = static_cast<std::uint8_t>(std::clamp(std::lround(r * 255.0f), 0L, 255L));
    g8 = static_cast<std::uint8_t>(std::clamp(std::lround(g * 255.0f), 0L, 255L));
    b8 = static_cast<std::uint8_t>(std::clamp(std::lround(b * 255.0f), 0L, 255L));
}

} // namespace

int Engine::adjustCommit(const es_adjust& adj) {
    if (!docOpen_ || !tileStore_ || strokeActive_ || transform_.active || !deferredReplay_.empty()) {
        return ES_ERR_STATE;
    }
    if (isVectorLayer(activeLayerId_)) {
        return ES_ERR_UNSUPPORTED;
    }
    if (isProjectedLayer(activeLayerId_)) return ES_ERR_UNSUPPORTED;
    flushAndCollectReadbacks();
    if (findLayerIndex(activeLayerId_) < 0) {
        return ES_ERR_STATE;
    }
    AdjustColorRecord rec;
    rec.layerId = activeLayerId_;
    rec.hueDeg = std::clamp(adj.hue_deg, -180.0f, 180.0f);
    rec.saturation = std::clamp(adj.saturation, -100.0f, 100.0f);
    rec.lightness = std::clamp(adj.lightness, -100.0f, 100.0f);
    rec.contrast = std::clamp(adj.contrast, -100.0f, 100.0f);
    rec.blurPx = std::clamp(adj.blur_px, 0.0f, 50.0f);
    rec.selection = selection_;

    if (rec.hueDeg == 0.0f && rec.saturation == 0.0f && rec.lightness == 0.0f &&
        rec.contrast == 0.0f && rec.blurPx == 0.0f) {
        return ES_OK;
    }

    std::uint64_t seq = 0;
    const int jrc = appendJournal(RecordType::ADJUST_COLOR, encodeAdjustColor(rec), &seq);
    if (jrc != ES_OK) {
        return jrc;
    }
    const int rc = executeAdjustColor(rec, backendReady());
    if (rc == ES_OK) {
        lastCompletedSeq_ = seq;
    }
    return rc;
}

int Engine::executeAdjustColor(const AdjustColorRecord& rec, bool updateBackend) {
    noteSourceEdit(rec.layerId);
    const int idx = findLayerIndex(rec.layerId);
    if (idx < 0) {
        return ES_ERR_CORRUPTED;
    }
    const bool alphaLock = layers_[static_cast<std::size_t>(idx)].alpha_lock;
    const std::uint16_t lid = static_cast<std::uint16_t>(rec.layerId);
    const int cw = static_cast<int>(cfg_.canvas_w);
    const int ch = static_cast<int>(cfg_.canvas_h);

    const float sigma = rec.blurPx * 0.5f;
    const int radius = (sigma > 0.05f) ? std::clamp(static_cast<int>(std::ceil(3.0f * sigma)), 1, 75) : 0;
    std::vector<float> kernel;
    if (radius > 0) {
        kernel.resize(static_cast<std::size_t>(2 * radius + 1));
        float sum = 0.0f;
        const float inv2s2 = 1.0f / (2.0f * sigma * sigma);
        for (int i = -radius; i <= radius; ++i) {
            const float w = std::exp(-static_cast<float>(i * i) * inv2s2);
            kernel[static_cast<std::size_t>(i + radius)] = w;
            sum += w;
        }
        for (float& w : kernel) w /= sum;
    }

    SelectionMaskCache selCache(rec.selection);
    const CanvasRect selBounds = rec.selection.whole
        ? CanvasRect{0, 0, cw, ch}
        : esquisse::selectionCoverageBounds(rec.selection, cw, ch);
    if (selBounds.empty()) {
        return ES_OK;
    }
    const int txMin = std::max(0, selBounds.x0 / kTileSize);
    const int tyMin = std::max(0, selBounds.y0 / kTileSize);
    const int txMax = std::min(static_cast<int>(tilesX_) - 1, (selBounds.x1 - 1) / kTileSize);
    const int tyMax = std::min(static_cast<int>(tilesY_) - 1, (selBounds.y1 - 1) / kTileSize);

    // Capturer les tuiles modifiées sans polluer les lectures de voisinage pendant le flou :
    // on écrit d'abord dans la clé temporaire 0xFFFFu si radius > 0, puis on transfère.
    constexpr std::uint16_t kTmpLid = 0xFFFFu;
    const bool useTemp = (radius > 0);
    std::vector<std::uint8_t> curTile(kTileBytes);
    std::vector<std::uint8_t> outTile(kTileBytes);
    std::vector<std::uint8_t> neighTile(kTileBytes);
    std::vector<float> padBuf;
    std::vector<float> tmpBuf;
    std::vector<std::pair<int, int>> touchedCoords;

    for (int ty = tyMin; ty <= tyMax; ++ty) {
        for (int tx = txMin; tx <= txMax; ++tx) {
            const std::uint8_t* selMask = nullptr;
            const SelectionTileKind selKind = selCache.get(tx, ty, selMask);
            if (selKind == SelectionTileKind::Empty) {
                continue;
            }
            const TileKey key = makeTileKey(lid, static_cast<std::uint16_t>(tx), static_cast<std::uint16_t>(ty));
            const bool curEmpty = (tileStore_->state(key) == TileState::Empty);
            if (curEmpty && radius == 0) {
                continue;
            }
            if (curEmpty) {
                std::fill(curTile.begin(), curTile.end(), 0u);
            } else {
                tileStore_->read(key, curTile.data());
            }

            if (radius > 0) {
                const int pw = kTileSize + 2 * radius;
                const int ph = kTileSize + 2 * radius;
                padBuf.assign(static_cast<std::size_t>(pw) * static_cast<std::size_t>(ph) * 4u, 0.0f);
                tmpBuf.assign(padBuf.size(), 0.0f);

                const int gx0 = tx * kTileSize - radius;
                const int gy0 = ty * kTileSize - radius;
                const int ntx0 = std::max(0, gx0 / kTileSize);
                const int nty0 = std::max(0, gy0 / kTileSize);
                const int ntx1 = std::min(static_cast<int>(tilesX_) - 1, (gx0 + pw - 1) / kTileSize);
                const int nty1 = std::min(static_cast<int>(tilesY_) - 1, (gy0 + ph - 1) / kTileSize);
                bool anyNeighbor = false;
                for (int nty = nty0; nty <= nty1; ++nty) {
                    for (int ntx = ntx0; ntx <= ntx1; ++ntx) {
                        const TileKey nk = makeTileKey(lid, static_cast<std::uint16_t>(ntx), static_cast<std::uint16_t>(nty));
                        if (tileStore_->state(nk) == TileState::Empty) continue;
                        anyNeighbor = true;
                        tileStore_->read(nk, neighTile.data());
                        const int ox0 = std::max(gx0, ntx * kTileSize);
                        const int ox1 = std::min(gx0 + pw, (ntx + 1) * kTileSize);
                        const int oy0 = std::max(gy0, nty * kTileSize);
                        const int oy1 = std::min(gy0 + ph, (nty + 1) * kTileSize);
                        for (int cy = oy0; cy < oy1; ++cy) {
                            const int ly = cy - nty * kTileSize;
                            const int py = cy - gy0;
                            for (int cx = ox0; cx < ox1; ++cx) {
                                const int lx = cx - ntx * kTileSize;
                                const int px = cx - gx0;
                                const std::size_t si = (static_cast<std::size_t>(ly) * kTileSize + lx) * 4u;
                                const std::size_t di = (static_cast<std::size_t>(py) * pw + px) * 4u;
                                padBuf[di + 0u] = static_cast<float>(neighTile[si + 0u]);
                                padBuf[di + 1u] = static_cast<float>(neighTile[si + 1u]);
                                padBuf[di + 2u] = static_cast<float>(neighTile[si + 2u]);
                                padBuf[di + 3u] = static_cast<float>(neighTile[si + 3u]);
                            }
                        }
                    }
                }
                if (!anyNeighbor) {
                    continue;
                }
                // Passe horizontale
                for (int py = 0; py < ph; ++py) {
                    for (int px = radius; px < pw - radius; ++px) {
                        float sr = 0.f, sg = 0.f, sb = 0.f, sa = 0.f;
                        for (int k = -radius; k <= radius; ++k) {
                            const float w = kernel[static_cast<std::size_t>(k + radius)];
                            const std::size_t si = (static_cast<std::size_t>(py) * pw + (px + k)) * 4u;
                            sr += padBuf[si + 0u] * w;
                            sg += padBuf[si + 1u] * w;
                            sb += padBuf[si + 2u] * w;
                            sa += padBuf[si + 3u] * w;
                        }
                        const std::size_t di = (static_cast<std::size_t>(py) * pw + px) * 4u;
                        tmpBuf[di + 0u] = sr;
                        tmpBuf[di + 1u] = sg;
                        tmpBuf[di + 2u] = sb;
                        tmpBuf[di + 3u] = sa;
                    }
                }
                // Passe verticale sur la zone [0..kTileSize) x [0..kTileSize)
                for (int ly = 0; ly < kTileSize; ++ly) {
                    const int py = ly + radius;
                    for (int lx = 0; lx < kTileSize; ++lx) {
                        const int px = lx + radius;
                        float sr = 0.f, sg = 0.f, sb = 0.f, sa = 0.f;
                        for (int k = -radius; k <= radius; ++k) {
                            const float w = kernel[static_cast<std::size_t>(k + radius)];
                            const std::size_t si = (static_cast<std::size_t>(py + k) * pw + px) * 4u;
                            sr += tmpBuf[si + 0u] * w;
                            sg += tmpBuf[si + 1u] * w;
                            sb += tmpBuf[si + 2u] * w;
                            sa += tmpBuf[si + 3u] * w;
                        }
                        const std::size_t di = (static_cast<std::size_t>(ly) * kTileSize + lx) * 4u;
                        outTile[di + 0u] = static_cast<std::uint8_t>(std::clamp(std::lround(sr), 0L, 255L));
                        outTile[di + 1u] = static_cast<std::uint8_t>(std::clamp(std::lround(sg), 0L, 255L));
                        outTile[di + 2u] = static_cast<std::uint8_t>(std::clamp(std::lround(sb), 0L, 255L));
                        outTile[di + 3u] = alphaLock
                            ? curTile[di + 3u]
                            : static_cast<std::uint8_t>(std::clamp(std::lround(sa), 0L, 255L));
                    }
                }
            } else {
                std::memcpy(outTile.data(), curTile.data(), kTileBytes);
            }

            // Couleur + sélection sur outTile
            for (int pIdx = 0; pIdx < kTileSize * kTileSize; ++pIdx) {
                const std::size_t pi = static_cast<std::size_t>(pIdx) * 4u;
                const std::uint8_t cov = (selKind == SelectionTileKind::Full) ? 255u : selMask[pIdx];
                if (cov == 0u) {
                    std::memcpy(outTile.data() + pi, curTile.data() + pi, 4u);
                    continue;
                }
                const std::uint8_t a = outTile[pi + 3u];
                if (a > 0u) {
                    std::uint8_t straight[4];
                    formats::premulToStraight(outTile.data() + pi, straight);
                    applyColorAdjustments(straight[0], straight[1], straight[2], rec);
                    if (a == 255u) {
                        outTile[pi + 0u] = straight[0];
                        outTile[pi + 1u] = straight[1];
                        outTile[pi + 2u] = straight[2];
                    } else {
                        outTile[pi + 0u] = pixel_math::mul255(straight[0], a);
                        outTile[pi + 1u] = pixel_math::mul255(straight[1], a);
                        outTile[pi + 2u] = pixel_math::mul255(straight[2], a);
                    }
                }
                if (cov < 255u) {
                    for (int c = 0; c < 4; ++c) {
                        const int v0 = curTile[pi + c];
                        const int v1 = outTile[pi + c];
                        outTile[pi + c] = static_cast<std::uint8_t>(v0 + ((v1 - v0) * cov + 127) / 255);
                    }
                }
            }

            if (std::memcmp(outTile.data(), curTile.data(), kTileBytes) == 0) {
                continue;
            }
            if (useTemp) {
                tileStore_->write(makeTileKey(kTmpLid, static_cast<std::uint16_t>(tx), static_cast<std::uint16_t>(ty)),
                                  outTile.data());
                touchedCoords.emplace_back(tx, ty);
            } else {
                UndoEntry dummy; // on empile dans un UndoEntry global ci-dessous
                touchedCoords.emplace_back(tx, ty);
                tileStore_->write(makeTileKey(kTmpLid, static_cast<std::uint16_t>(tx), static_cast<std::uint16_t>(ty)),
                                  outTile.data());
            }
        }
    }

    if (!touchedCoords.empty()) {
        UndoEntry entry;
        const std::vector<std::uint8_t> zero(kTileBytes, 0u);
        for (const auto& [tx, ty] : touchedCoords) {
            const TileKey dk = makeTileKey(lid, static_cast<std::uint16_t>(tx), static_cast<std::uint16_t>(ty));
            const TileKey tk = makeTileKey(kTmpLid, static_cast<std::uint16_t>(tx), static_cast<std::uint16_t>(ty));
            UndoTileSnapshot snap = captureSnapshotFromStore(dk);
            entry.ramBytes += (snap.kind == UndoTileSnapshot::Kind::Uniform) ? 4u : snap.data.size();
            entry.tiles.push_back(std::move(snap));
            tileStore_->read(tk, outTile.data());
            tileStore_->write(dk, outTile.data());
            tileStore_->write(tk, zero.data());
            dirtyKeys_.insert(dk);
            spillGrowingEntry(entry);
        }
        entry.spilled = false;
        undoStack_.push_back(std::move(entry));
        redoStack_.clear();
        enforceUndoLimits();
    }

    if (updateBackend && backendReady()) {
        if (rec.layerId == activeLayerId_) {
            uploadActiveLayerToBackend(true);
            if (finalMode_) {
                updateFinalTilesForRect(CanvasRect{0, 0, cw, ch});
            }
        } else {
            syncBackendLayersAndComposites();
        }
    }
    return ES_OK;
}

int Engine::commitSelectiveUndo(const SelectiveUndoRecord& rec) {
    if (findLayerIndex(rec.layerId) < 0) {
        return ES_ERR_STATE;
    }
    std::uint64_t seq = 0;
    const int jrc = appendJournal(RecordType::SELECTIVE_UNDO, encodeSelectiveUndo(rec), &seq);
    if (jrc != ES_OK) {
        return jrc;
    }
    const int rc = executeSelectiveUndo(rec, backendReady());
    if (rc != ES_OK) {
        return rc;
    }
    lastCompletedSeq_ = seq;
    return ES_OK;
}

int Engine::executeSelectiveUndo(const SelectiveUndoRecord& rec, bool updateBackend) {
    noteSourceEdit(rec.layerId);
    if (findLayerIndex(rec.layerId) < 0) {
        return ES_ERR_CORRUPTED;
    }
    UndoEntry entry;
    std::vector<std::uint8_t> px;
    const std::uint16_t lid = static_cast<std::uint16_t>(rec.layerId);
    for (const TilePatchEntry& te : rec.tiles) {
        if (te.tx >= tilesX_ || te.ty >= tilesY_ || !decodePatchTilePixels(te, px)) {
            return ES_ERR_CORRUPTED;
        }
        const TileKey key = makeTileKey(lid, te.tx, te.ty);
        UndoTileSnapshot snap = captureSnapshotFromStore(key);
        entry.ramBytes += (snap.kind == UndoTileSnapshot::Kind::Uniform) ? 4u : snap.data.size();
        entry.tiles.push_back(std::move(snap));
        tileStore_->write(key, px.data());
        dirtyKeys_.insert(key);
        spillGrowingEntry(entry);
    }
    if (!entry.tiles.empty()) {
        entry.spilled = false;
        undoStack_.push_back(std::move(entry));
        redoStack_.clear();
        enforceUndoLimits();
    }
    if (updateBackend && backendReady()) {
        if (rec.layerId == activeLayerId_) {
            uploadActiveLayerToBackend(true);
            if (finalMode_) {
                updateFinalTilesForRect(CanvasRect{0, 0, static_cast<int>(cfg_.canvas_w), static_cast<int>(cfg_.canvas_h)});
            }
        } else {
            syncBackendLayersAndComposites();
        }
    }
    return ES_OK;
}

int Engine::setReferenceLayer(int id) {
    if (!docOpen_) return ES_ERR_STATE;
    referenceLayerId_ = (id >= 0 && findLayerIndex(static_cast<std::uint32_t>(id)) >= 0 && !isGroupNode(id)) ? id : -1;
    return ES_OK;
}

int Engine::setPerspectiveGuides(int vpCount, const float* vpXy, bool snap) {
    if (vpCount < 0 || vpCount > 3 || (vpCount > 0 && vpXy == nullptr)) {
        return ES_ERR_ARGUMENT;
    }
    InputStage::PerspectiveGuides g;
    g.vpCount = vpCount;
    g.snap = snap;
    for (int i = 0; i < vpCount; ++i) {
        g.vpX[i] = vpXy[i * 2 + 0];
        g.vpY[i] = vpXy[i * 2 + 1];
    }
    input_.setPerspectiveGuides(g);
    return ES_OK;
}

int Engine::setShapeGuide(int type, float cx, float cy, float rx, float ry, float angleDeg, bool snap) {
    if (type < 0 || type > 4 || !std::isfinite(cx) || !std::isfinite(cy) ||
        !std::isfinite(rx) || !std::isfinite(ry) || !std::isfinite(angleDeg)) {
        return ES_ERR_ARGUMENT;
    }
    InputStage::ShapeGuide g;
    g.type = type;
    g.cx = cx;
    g.cy = cy;
    g.rx = std::max(4.0f, rx);
    g.ry = std::max(4.0f, ry);
    g.angleDeg = angleDeg;
    g.snap = snap;
    input_.setShapeGuide(g);
    return ES_OK;
}

int Engine::fillGradient(float x0, float y0, float x1, float y1,
                         std::uint32_t color0, std::uint32_t color1, int type) {
    if (!docOpen_ || !tileStore_ || strokeActive_ || transform_.active || !deferredReplay_.empty()) {
        return ES_ERR_STATE;
    }
    if (type < 0 || type > 1) {
        return ES_ERR_ARGUMENT;
    }
    if (isVectorLayer(activeLayerId_)) {
        return ES_ERR_UNSUPPORTED;
    }
    if (isProjectedLayer(activeLayerId_)) return ES_ERR_UNSUPPORTED;
    flushAndCollectReadbacks();
    if (findLayerIndex(activeLayerId_) < 0) {
        return ES_ERR_STATE;
    }
    GradientRecord rec;
    rec.layerId = activeLayerId_;
    rec.x0 = x0;
    rec.y0 = y0;
    rec.x1 = x1;
    rec.y1 = y1;
    rec.color0 = color0;
    rec.color1 = color1;
    rec.type = static_cast<std::uint8_t>(type);
    rec.selection = selection_;

    std::uint64_t seq = 0;
    const int jrc = appendJournal(RecordType::GRADIENT, encodeGradient(rec), &seq);
    if (jrc != ES_OK) {
        return jrc;
    }
    const int rc = executeGradient(rec, backendReady());
    if (rc == ES_OK) {
        lastCompletedSeq_ = seq;
    }
    return rc;
}

int Engine::fillPattern(int patternId, float scale, float angleDeg, std::uint32_t argb) {
    if (!docOpen_ || !tileStore_ || strokeActive_ || transform_.active || !deferredReplay_.empty()) {
        return ES_ERR_STATE;
    }
    if (patternId < 0 || patternId > 3 || scale <= 0.0f) {
        return ES_ERR_ARGUMENT;
    }
    if (isVectorLayer(activeLayerId_)) {
        return ES_ERR_UNSUPPORTED;
    }
    if (isProjectedLayer(activeLayerId_)) return ES_ERR_UNSUPPORTED;
    flushAndCollectReadbacks();
    if (findLayerIndex(activeLayerId_) < 0) {
        return ES_ERR_STATE;
    }
    PatternRecord rec;
    rec.layerId = activeLayerId_;
    rec.patternId = static_cast<std::uint8_t>(patternId);
    rec.scale = std::clamp(scale, 0.25f, 16.0f);
    rec.angleDeg = angleDeg;
    rec.argb = argb;
    rec.selection = selection_;

    std::uint64_t seq = 0;
    const int jrc = appendJournal(RecordType::PATTERN, encodePattern(rec), &seq);
    if (jrc != ES_OK) {
        return jrc;
    }
    const int rc = executePattern(rec, backendReady());
    if (rc == ES_OK) {
        lastCompletedSeq_ = seq;
    }
    return rc;
}

int Engine::executeGradient(const GradientRecord& rec, bool updateBackend) {
    noteSourceEdit(rec.layerId);
    const int idx = findLayerIndex(rec.layerId);
    if (idx < 0) {
        return ES_ERR_CORRUPTED;
    }
    const bool alphaLock = layers_[static_cast<std::size_t>(idx)].alpha_lock;
    const std::uint16_t lid = static_cast<std::uint16_t>(rec.layerId);
    const int cw = static_cast<int>(cfg_.canvas_w);
    const int ch = static_cast<int>(cfg_.canvas_h);

    SelectionMaskCache selCache(rec.selection);
    const CanvasRect bounds = rec.selection.whole
        ? CanvasRect{0, 0, cw, ch}
        : esquisse::selectionCoverageBounds(rec.selection, cw, ch);
    if (bounds.empty()) {
        return ES_OK;
    }
    const float dx = rec.x1 - rec.x0;
    const float dy = rec.y1 - rec.y0;
    const float lenSq = dx * dx + dy * dy;
    const float len = std::sqrt(lenSq);

    const float a0 = static_cast<float>((rec.color0 >> 24u) & 0xFFu);
    const float r0 = static_cast<float>((rec.color0 >> 16u) & 0xFFu);
    const float g0 = static_cast<float>((rec.color0 >> 8u) & 0xFFu);
    const float b0 = static_cast<float>(rec.color0 & 0xFFu);
    const float a1 = static_cast<float>((rec.color1 >> 24u) & 0xFFu);
    const float r1 = static_cast<float>((rec.color1 >> 16u) & 0xFFu);
    const float g1 = static_cast<float>((rec.color1 >> 8u) & 0xFFu);
    const float b1 = static_cast<float>(rec.color1 & 0xFFu);

    const int txMin = std::max(0, bounds.x0 / kTileSize);
    const int tyMin = std::max(0, bounds.y0 / kTileSize);
    const int txMax = std::min(static_cast<int>(tilesX_) - 1, (bounds.x1 - 1) / kTileSize);
    const int tyMax = std::min(static_cast<int>(tilesY_) - 1, (bounds.y1 - 1) / kTileSize);

    UndoEntry entry;
    std::vector<std::uint8_t> tile(kTileBytes);
    for (int ty = tyMin; ty <= tyMax; ++ty) {
        for (int tx = txMin; tx <= txMax; ++tx) {
            const std::uint8_t* selMask = nullptr;
            const SelectionTileKind selKind = selCache.get(tx, ty, selMask);
            if (selKind == SelectionTileKind::Empty) continue;

            const TileKey k = makeTileKey(lid, static_cast<std::uint16_t>(tx), static_cast<std::uint16_t>(ty));
            if (tileStore_->state(k) == TileState::Empty) {
                std::fill(tile.begin(), tile.end(), 0u);
            } else {
                tileStore_->read(k, tile.data());
            }
            UndoTileSnapshot snap = captureSnapshotFromStore(k);
            entry.ramBytes += (snap.kind == UndoTileSnapshot::Kind::Uniform) ? 4u : snap.data.size();
            entry.tiles.push_back(std::move(snap));

            const int y0 = ty * kTileSize;
            const int y1 = std::min(ch, y0 + kTileSize);
            const int x0 = tx * kTileSize;
            const int x1 = std::min(cw, x0 + kTileSize);
            for (int cy = y0; cy < y1; ++cy) {
                const int ly = cy - y0;
                for (int cx = x0; cx < x1; ++cx) {
                    const int lx = cx - x0;
                    const int pIdx = ly * kTileSize + lx;
                    const std::uint8_t cov = (selKind == SelectionTileKind::Full) ? 255u : selMask[pIdx];
                    if (cov == 0u) continue;
                    const std::size_t pi = static_cast<std::size_t>(pIdx) * 4u;
                    if (alphaLock && tile[pi + 3u] == 0u) continue;

                    float t = 0.0f;
                    if (lenSq > 1e-4f) {
                        if (rec.type == 0u) {
                            t = ((static_cast<float>(cx) - rec.x0) * dx +
                                 (static_cast<float>(cy) - rec.y0) * dy) / lenSq;
                        } else {
                            t = std::hypot(static_cast<float>(cx) - rec.x0,
                                           static_cast<float>(cy) - rec.y0) / len;
                        }
                        t = std::clamp(t, 0.0f, 1.0f);
                    }
                    const std::uint8_t sa = static_cast<std::uint8_t>(std::lround(a0 + (a1 - a0) * t));
                    const std::uint8_t sc = pixel_math::mul255(sa, cov);
                    if (sc == 0u) continue;
                    const std::uint8_t sr = pixel_math::mul255(static_cast<std::uint8_t>(std::lround(r0 + (r1 - r0) * t)), sc);
                    const std::uint8_t sg = pixel_math::mul255(static_cast<std::uint8_t>(std::lround(g0 + (g1 - g0) * t)), sc);
                    const std::uint8_t sb = pixel_math::mul255(static_cast<std::uint8_t>(std::lround(b0 + (b1 - b0) * t)), sc);
                    const std::uint8_t oldA = tile[pi + 3u];
                    pixel_math::blendMode(BlendMode::Normal, tile.data() + pi, sr, sg, sb, sc);
                    if (alphaLock) tile[pi + 3u] = oldA;
                }
            }
            tileStore_->write(k, tile.data());
            dirtyKeys_.insert(k);
            spillGrowingEntry(entry);
        }
    }
    if (!entry.tiles.empty()) {
        entry.spilled = false;
        undoStack_.push_back(std::move(entry));
        redoStack_.clear();
        enforceUndoLimits();
    }
    if (updateBackend && backendReady()) {
        if (rec.layerId == activeLayerId_) {
            uploadActiveLayerToBackend(true);
            if (finalMode_) {
                updateFinalTilesForRect(CanvasRect{0, 0, cw, ch});
            }
        } else {
            syncBackendLayersAndComposites();
        }
    }
    return ES_OK;
}

int Engine::executePattern(const PatternRecord& rec, bool updateBackend) {
    noteSourceEdit(rec.layerId);
    const int idx = findLayerIndex(rec.layerId);
    if (idx < 0) {
        return ES_ERR_CORRUPTED;
    }
    const bool alphaLock = layers_[static_cast<std::size_t>(idx)].alpha_lock;
    const std::uint16_t lid = static_cast<std::uint16_t>(rec.layerId);
    const int cw = static_cast<int>(cfg_.canvas_w);
    const int ch = static_cast<int>(cfg_.canvas_h);

    SelectionMaskCache selCache(rec.selection);
    const CanvasRect bounds = rec.selection.whole
        ? CanvasRect{0, 0, cw, ch}
        : esquisse::selectionCoverageBounds(rec.selection, cw, ch);
    if (bounds.empty()) {
        return ES_OK;
    }

    const float rad = rec.angleDeg * 3.14159265f / 180.0f;
    const float cosA = std::cos(rad);
    const float sinA = std::sin(rad);
    const float spacing = 12.0f * rec.scale;
    const std::uint8_t baseA = static_cast<std::uint8_t>((rec.argb >> 24u) & 0xFFu);
    const std::uint8_t baseR = static_cast<std::uint8_t>((rec.argb >> 16u) & 0xFFu);
    const std::uint8_t baseG = static_cast<std::uint8_t>((rec.argb >> 8u) & 0xFFu);
    const std::uint8_t baseB = static_cast<std::uint8_t>(rec.argb & 0xFFu);

    const int txMin = std::max(0, bounds.x0 / kTileSize);
    const int tyMin = std::max(0, bounds.y0 / kTileSize);
    const int txMax = std::min(static_cast<int>(tilesX_) - 1, (bounds.x1 - 1) / kTileSize);
    const int tyMax = std::min(static_cast<int>(tilesY_) - 1, (bounds.y1 - 1) / kTileSize);

    UndoEntry entry;
    std::vector<std::uint8_t> tile(kTileBytes);
    for (int ty = tyMin; ty <= tyMax; ++ty) {
        for (int tx = txMin; tx <= txMax; ++tx) {
            const std::uint8_t* selMask = nullptr;
            const SelectionTileKind selKind = selCache.get(tx, ty, selMask);
            if (selKind == SelectionTileKind::Empty) continue;

            const TileKey k = makeTileKey(lid, static_cast<std::uint16_t>(tx), static_cast<std::uint16_t>(ty));
            if (tileStore_->state(k) == TileState::Empty) {
                std::fill(tile.begin(), tile.end(), 0u);
            } else {
                tileStore_->read(k, tile.data());
            }
            UndoTileSnapshot snap = captureSnapshotFromStore(k);
            entry.ramBytes += (snap.kind == UndoTileSnapshot::Kind::Uniform) ? 4u : snap.data.size();
            entry.tiles.push_back(std::move(snap));

            const int y0 = ty * kTileSize;
            const int y1 = std::min(ch, y0 + kTileSize);
            const int x0 = tx * kTileSize;
            const int x1 = std::min(cw, x0 + kTileSize);
            for (int cy = y0; cy < y1; ++cy) {
                const int ly = cy - y0;
                for (int cx = x0; cx < x1; ++cx) {
                    const int lx = cx - x0;
                    const int pIdx = ly * kTileSize + lx;
                    const std::uint8_t cov = (selKind == SelectionTileKind::Full) ? 255u : selMask[pIdx];
                    if (cov == 0u) continue;
                    const std::size_t pi = static_cast<std::size_t>(pIdx) * 4u;
                    if (alphaLock && tile[pi + 3u] == 0u) continue;

                    const float u = static_cast<float>(cx) * cosA + static_cast<float>(cy) * sinA;
                    const float v = -static_cast<float>(cx) * sinA + static_cast<float>(cy) * cosA;
                    const float fu = std::fmod(std::fmod(u, spacing) + spacing, spacing) - 0.5f * spacing;
                    const float fv = std::fmod(std::fmod(v, spacing) + spacing, spacing) - 0.5f * spacing;
                    bool hit = false;
                    if (rec.patternId == 0u) {
                        hit = (fu * fu + fv * fv) <= (0.25f * spacing) * (0.25f * spacing);
                    } else if (rec.patternId == 1u) {
                        hit = std::abs(fu) <= 1.2f * rec.scale;
                    } else if (rec.patternId == 2u) {
                        hit = std::abs(fu) <= 1.0f * rec.scale || std::abs(fv) <= 1.0f * rec.scale;
                    } else {
                        hit = std::abs(fv) <= 1.2f * rec.scale;
                    }
                    if (!hit) continue;

                    const std::uint8_t sc = pixel_math::mul255(baseA, cov);
                    if (sc == 0u) continue;
                    const std::uint8_t sr = pixel_math::mul255(baseR, sc);
                    const std::uint8_t sg = pixel_math::mul255(baseG, sc);
                    const std::uint8_t sb = pixel_math::mul255(baseB, sc);
                    const std::uint8_t oldA = tile[pi + 3u];
                    pixel_math::blendMode(BlendMode::Normal, tile.data() + pi, sr, sg, sb, sc);
                    if (alphaLock) tile[pi + 3u] = oldA;
                }
            }
            tileStore_->write(k, tile.data());
            dirtyKeys_.insert(k);
            spillGrowingEntry(entry);
        }
    }
    if (!entry.tiles.empty()) {
        entry.spilled = false;
        undoStack_.push_back(std::move(entry));
        redoStack_.clear();
        enforceUndoLimits();
    }
    if (updateBackend && backendReady()) {
        if (rec.layerId == activeLayerId_) {
            uploadActiveLayerToBackend(true);
            if (finalMode_) {
                updateFinalTilesForRect(CanvasRect{0, 0, cw, ch});
            }
        } else {
            syncBackendLayersAndComposites();
        }
    }
    return ES_OK;
}

int Engine::renderText(const std::uint8_t* fontTtf, std::size_t fontSize,
                       const char* utf8Text, float x, float y, float fontPx,
                       std::uint32_t argb, int align, float angleDeg) {
    if (!docOpen_ || !tileStore_ || strokeActive_ || transform_.active || !deferredReplay_.empty()) {
        return ES_ERR_STATE;
    }
    if (!fontTtf || fontSize < 12 || !utf8Text || fontPx <= 0.5f || align < 0 || align > 2) {
        return ES_ERR_ARGUMENT;
    }
    if (isVectorLayer(activeLayerId_)) {
        return ES_ERR_UNSUPPORTED;
    }
    if (isProjectedLayer(activeLayerId_)) return ES_ERR_UNSUPPORTED;
    flushAndCollectReadbacks();
    if (findLayerIndex(activeLayerId_) < 0) {
        return ES_ERR_STATE;
    }
    RasterizedText rast;
    if (!rasterizeUtf8Text(fontTtf, fontSize, utf8Text, x, y, fontPx, align, angleDeg,
                           static_cast<int>(cfg_.canvas_w), static_cast<int>(cfg_.canvas_h), rast)) {
        return ES_ERR_ARGUMENT;
    }
    if (rast.w == 0 || rast.h == 0 || rast.alpha.empty()) {
        return ES_OK;
    }
    TextRecord rec;
    rec.layerId = activeLayerId_;
    rec.x0 = rast.x0;
    rec.y0 = rast.y0;
    rec.w = rast.w;
    rec.h = rast.h;
    rec.argb = argb;
    rec.rawBytes = static_cast<std::uint32_t>(rast.alpha.size());
    const int bound = LZ4_compressBound(static_cast<int>(rec.rawBytes));
    rec.lz4Alpha.resize(static_cast<std::size_t>(bound));
    const int compSize = LZ4_compress_default(
        reinterpret_cast<const char*>(rast.alpha.data()),
        reinterpret_cast<char*>(rec.lz4Alpha.data()),
        static_cast<int>(rec.rawBytes),
        bound);
    if (compSize <= 0) {
        return ES_ERR_STATE;
    }
    rec.lz4Alpha.resize(static_cast<std::size_t>(compSize));
    rec.selection = selection_;

    std::uint64_t seq = 0;
    const int jrc = appendJournal(RecordType::TEXT, encodeText(rec), &seq);
    if (jrc != ES_OK) {
        return jrc;
    }
    const int rc = executeText(rec, backendReady());
    if (rc == ES_OK) {
        lastCompletedSeq_ = seq;
    }
    return rc;
}

int Engine::executeText(const TextRecord& rec, bool updateBackend) {
    noteSourceEdit(rec.layerId);
    if (rec.w == 0 || rec.h == 0 || rec.rawBytes == 0) {
        return ES_OK;
    }
    const int idx = findLayerIndex(rec.layerId);
    if (idx < 0) {
        return ES_ERR_STATE;
    }
    std::vector<std::uint8_t> alpha(rec.rawBytes);
    const int dec = LZ4_decompress_safe(
        reinterpret_cast<const char*>(rec.lz4Alpha.data()),
        reinterpret_cast<char*>(alpha.data()),
        static_cast<int>(rec.lz4Alpha.size()),
        static_cast<int>(rec.rawBytes));
    if (dec != static_cast<int>(rec.rawBytes)) {
        return ES_ERR_CORRUPTED;
    }

    const bool alphaLock = layers_[static_cast<std::size_t>(idx)].alpha_lock;
    const std::uint16_t lid = static_cast<std::uint16_t>(rec.layerId);
    const int cw = static_cast<int>(cfg_.canvas_w);
    const int ch = static_cast<int>(cfg_.canvas_h);
    const int bx0 = std::max(0, static_cast<int>(rec.x0));
    const int by0 = std::max(0, static_cast<int>(rec.y0));
    const int bx1 = std::min(cw, static_cast<int>(rec.x0) + static_cast<int>(rec.w));
    const int by1 = std::min(ch, static_cast<int>(rec.y0) + static_cast<int>(rec.h));
    if (bx1 <= bx0 || by1 <= by0) {
        return ES_OK;
    }

    SelectionMaskCache selCache(rec.selection);
    const std::uint8_t baseA = static_cast<std::uint8_t>((rec.argb >> 24u) & 0xFFu);
    const std::uint8_t baseR = static_cast<std::uint8_t>((rec.argb >> 16u) & 0xFFu);
    const std::uint8_t baseG = static_cast<std::uint8_t>((rec.argb >> 8u) & 0xFFu);
    const std::uint8_t baseB = static_cast<std::uint8_t>(rec.argb & 0xFFu);

    const int txMin = bx0 / kTileSize;
    const int tyMin = by0 / kTileSize;
    const int txMax = (bx1 - 1) / kTileSize;
    const int tyMax = (by1 - 1) / kTileSize;

    UndoEntry entry;
    std::vector<std::uint8_t> tile(kTileBytes);
    for (int ty = tyMin; ty <= tyMax; ++ty) {
        for (int tx = txMin; tx <= txMax; ++tx) {
            const std::uint8_t* selMask = nullptr;
            const SelectionTileKind selKind = selCache.get(tx, ty, selMask);
            if (selKind == SelectionTileKind::Empty) continue;

            const TileKey k = makeTileKey(lid, static_cast<std::uint16_t>(tx), static_cast<std::uint16_t>(ty));
            if (tileStore_->state(k) == TileState::Empty) {
                std::fill(tile.begin(), tile.end(), 0u);
            } else {
                tileStore_->read(k, tile.data());
            }
            UndoTileSnapshot snap = captureSnapshotFromStore(k);
            entry.ramBytes += (snap.kind == UndoTileSnapshot::Kind::Uniform) ? 4u : snap.data.size();
            entry.tiles.push_back(std::move(snap));

            const int y0 = std::max(by0, ty * kTileSize);
            const int y1 = std::min(by1, (ty + 1) * kTileSize);
            const int x0 = std::max(bx0, tx * kTileSize);
            const int x1 = std::min(bx1, (tx + 1) * kTileSize);
            for (int cy = y0; cy < y1; ++cy) {
                const int ly = cy - ty * kTileSize;
                const int ay = cy - rec.y0;
                for (int cx = x0; cx < x1; ++cx) {
                    const int lx = cx - tx * kTileSize;
                    const int ax = cx - rec.x0;
                    const std::uint8_t ga = alpha[static_cast<std::size_t>(ay) * rec.w + ax];
                    if (ga == 0u) continue;
                    const int pIdx = ly * kTileSize + lx;
                    const std::uint8_t cov = (selKind == SelectionTileKind::Full) ? 255u : selMask[pIdx];
                    if (cov == 0u) continue;
                    const std::size_t pi = static_cast<std::size_t>(pIdx) * 4u;
                    if (alphaLock && tile[pi + 3u] == 0u) continue;

                    const std::uint8_t sc = pixel_math::mul255(pixel_math::mul255(baseA, ga), cov);
                    if (sc == 0u) continue;
                    const std::uint8_t sr = pixel_math::mul255(baseR, sc);
                    const std::uint8_t sg = pixel_math::mul255(baseG, sc);
                    const std::uint8_t sb = pixel_math::mul255(baseB, sc);
                    const std::uint8_t oldA = tile[pi + 3u];
                    pixel_math::blendMode(BlendMode::Normal, tile.data() + pi, sr, sg, sb, sc);
                    if (alphaLock) tile[pi + 3u] = oldA;
                }
            }
            tileStore_->write(k, tile.data());
            dirtyKeys_.insert(k);
            spillGrowingEntry(entry);
        }
    }
    if (!entry.tiles.empty()) {
        entry.spilled = false;
        undoStack_.push_back(std::move(entry));
        redoStack_.clear();
        enforceUndoLimits();
    }
    if (updateBackend && backendReady()) {
        if (rec.layerId == activeLayerId_) {
            uploadActiveLayerToBackend(true);
            if (finalMode_) {
                updateFinalTilesForRect(CanvasRect{0, 0, cw, ch});
            }
        } else {
            syncBackendLayersAndComposites();
        }
    }
    return ES_OK;
}

// --- Arbre des calques (évolution 19) ------------------------------------------------------------

bool Engine::hasGroups() const noexcept {
    return std::any_of(layers_.begin(), layers_.end(), [](const LayerState& l) { return l.isGroup(); });
}

bool Engine::isGroupNode(int id) const noexcept {
    const int idx = id > 0 ? findLayerIndex(static_cast<std::uint32_t>(id)) : -1;
    return idx >= 0 && layers_[static_cast<std::size_t>(idx)].isGroup();
}

int Engine::subtreeEnd(int index) const noexcept {
    const LayerState& root = layers_[static_cast<std::size_t>(index)];
    if (!root.isGroup()) {
        return index + 1;
    }
    // Sous-arbre contigu : on suit la pile des groupes ouverts, sans allocation.
    std::array<std::uint32_t, kGroupDepthHardMax + 1> open{};
    std::size_t depth = 0;
    open[depth++] = root.id;
    int end = index + 1;
    for (; end < static_cast<int>(layers_.size()); ++end) {
        const LayerState& node = layers_[static_cast<std::size_t>(end)];
        std::size_t level = depth;
        while (level > 0 && open[level - 1] != node.parent_id) {
            --level;
        }
        if (level == 0) {
            break;
        }
        depth = level;
        if (node.isGroup() && depth < open.size()) {
            open[depth++] = node.id;
        }
    }
    return end;
}

int Engine::ancestorCount(int index) const noexcept {
    int count = 0;
    std::uint32_t parent = layers_[static_cast<std::size_t>(index)].parent_id;
    while (parent != 0 && count <= kGroupDepthHardMax) {
        const int p = findLayerIndex(parent);
        if (p < 0) {
            break;
        }
        ++count;
        parent = layers_[static_cast<std::size_t>(p)].parent_id;
    }
    return count;
}

int Engine::groupLevels(int index) const noexcept {
    if (!layers_[static_cast<std::size_t>(index)].isGroup()) {
        return 0;
    }
    const int base = ancestorCount(index);
    const int end = subtreeEnd(index);
    int deepest = 1;
    for (int i = index + 1; i < end; ++i) {
        if (layers_[static_cast<std::size_t>(i)].isGroup()) {
            deepest = std::max(deepest, ancestorCount(i) - base + 1);
        }
    }
    return deepest;
}

int Engine::maxGroupDepthInDocument() const noexcept {
    int deepest = 0;
    for (int i = 0; i < static_cast<int>(layers_.size()); ++i) {
        if (layers_[static_cast<std::size_t>(i)].isGroup()) {
            deepest = std::max(deepest, ancestorCount(i) + 1);
        }
    }
    return deepest;
}

int Engine::pixelLayerCount() const noexcept {
    return static_cast<int>(std::count_if(layers_.begin(), layers_.end(),
                                          [](const LayerState& l) { return !l.isGroup(); }));
}

int Engine::findPixelLayerFrom(int index) const noexcept {
    const int n = static_cast<int>(layers_.size());
    for (int i = std::max(0, index); i < n; ++i) {
        if (!layers_[static_cast<std::size_t>(i)].isGroup()) {
            return i;
        }
    }
    for (int i = std::min(index, n) - 1; i >= 0; --i) {
        if (!layers_[static_cast<std::size_t>(i)].isGroup()) {
            return i;
        }
    }
    return -1;
}

std::vector<int> Engine::childIndices(std::uint32_t parentId) const {
    std::vector<int> out;
    for (int i = 0; i < static_cast<int>(layers_.size()); ++i) {
        if (layers_[static_cast<std::size_t>(i)].parent_id == parentId) {
            out.push_back(i);
        }
    }
    return out;
}

int Engine::flatPositionForChild(std::uint32_t parentId, int rank) const {
    const std::vector<int> children = childIndices(parentId);
    if (rank >= 0 && rank < static_cast<int>(children.size())) {
        return children[static_cast<std::size_t>(rank)];
    }
    const int parent = parentId == 0 ? -1 : findLayerIndex(parentId);
    return parent < 0 ? static_cast<int>(layers_.size()) : subtreeEnd(parent);
}

float Engine::effectiveLayerOpacity(const LayerState& layer, bool previewOpacity) const noexcept {
    if (previewOpacity && opacityPreviewLayerId_ != 0u && layer.id == opacityPreviewLayerId_ &&
        opacityPreviewValue_ >= 0.0f) {
        return std::clamp(opacityPreviewValue_, 0.0f, 1.0f);
    }
    return layer.opacity;
}

float Engine::ancestorOpacity(int index, bool previewOpacity) const noexcept {
    float opacity = 1.0f;
    std::uint32_t parent = index < 0 ? 0u : layers_[static_cast<std::size_t>(index)].parent_id;
    for (int guard = 0; parent != 0 && guard <= kGroupDepthHardMax; ++guard) {
        const int p = findLayerIndex(parent);
        if (p < 0) {
            break;
        }
        opacity *= effectiveLayerOpacity(layers_[static_cast<std::size_t>(p)], previewOpacity);
        parent = layers_[static_cast<std::size_t>(p)].parent_id;
    }
    return opacity;
}

// Déplace le nœud et son sous-arbre : `rank` parmi les enfants de `newParentId`, compté sans le nœud déplacé.
void Engine::moveSubtree(int index, std::uint32_t newParentId, int rank) {
    const int end = subtreeEnd(index);
    std::vector<LayerState> block(layers_.begin() + index, layers_.begin() + end);
    layers_.erase(layers_.begin() + index, layers_.begin() + end);
    const int at = flatPositionForChild(newParentId, rank);
    block.front().parent_id = newParentId;
    layers_.insert(layers_.begin() + at, block.begin(), block.end());
    renumberLayers();
}

void Engine::placeBesideSource(std::uint32_t newId, std::uint32_t sourceId) {
    const int newIdx = findLayerIndex(newId);
    if (newIdx < 0) {
        return;
    }
    LayerState node = layers_[static_cast<std::size_t>(newIdx)];
    layers_.erase(layers_.begin() + newIdx);
    const int src = findLayerIndex(sourceId);
    int at = static_cast<int>(layers_.size());
    node.parent_id = 0;
    if (src >= 0) {
        node.parent_id = layers_[static_cast<std::size_t>(src)].parent_id;
        at = src + 1;
        while (at < static_cast<int>(layers_.size()) && layers_[static_cast<std::size_t>(at)].clip &&
               layers_[static_cast<std::size_t>(at)].parent_id == node.parent_id) {
            ++at;
        }
    }
    layers_.insert(layers_.begin() + at, std::move(node));
    normalizeLayerTree(layers_);
}

// --- Composition récursive par tuiles (évolution 19, §3.2) ---------------------------------------

bool Engine::hasActiveMask(const LayerState& node) noexcept {
    constexpr std::uint8_t kBoth = kNodeFlagHasMask | kNodeFlagMaskEnabled;
    return (node.group_flags & kBoth) == kBoth;
}

bool Engine::nodeShown(const ComposeJob& job, const LayerState& node) const noexcept {
    if (!node.visible) {
        return false;
    }
    return !job.filters ||
           (!std::binary_search(groupHidden_.begin(), groupHidden_.end(), node.id) &&
            std::find(composeHidden_.begin(), composeHidden_.end(), node.id) == composeHidden_.end());
}

bool Engine::subtreeHasPixels(const ComposeJob& job, int groupIndex) const noexcept {
    const std::uint32_t id = layers_[static_cast<std::size_t>(groupIndex)].id;
    const int end = subtreeEnd(groupIndex);
    for (int i = groupIndex + 1; i < end; i = subtreeEnd(i)) {
        const LayerState& node = layers_[static_cast<std::size_t>(i)];
        if (node.parent_id != id || !nodeShown(job, node) ||
            effectiveLayerOpacity(node, job.previewOpacity) <= 0.0f) {
            continue;
        }
        if (node.isGroup()) {
            if (subtreeHasPixels(job, i)) {
                return true;
            }
        } else if ((i == job.activeOverrideIdx && job.activeOverrideTile != nullptr) ||
                   node.kind == ES_NODE_ADJUSTMENT ||
                   node.requiresRasterProjection() || tileStore_->state(makeTileKey(static_cast<std::uint16_t>(node.id),
                                                 static_cast<std::uint16_t>(job.tx),
                                                 static_cast<std::uint16_t>(job.ty))) != TileState::Empty) {
            return true;
        }
    }
    return false;
}

bool Engine::subtreeAllNormal(int groupIndex) const noexcept {
    const int end = subtreeEnd(groupIndex);
    for (int i = groupIndex + 1; i < end; ++i) {
        const LayerState& node = layers_[static_cast<std::size_t>(i)];
        if (node.visible && node.blend_mode != ES_BLEND_NORMAL && node.blend_mode != ES_BLEND_PASS_THROUGH) {
            return false;
        }
    }
    return true;
}

std::uint8_t* Engine::groupBuffer(int level) const {
    auto& buffer = groupBuffers_[static_cast<std::size_t>(std::clamp(level, 0, kGroupDepthHardMax - 1))];
    if (buffer.empty()) {
        buffer.resize(kTileBytes);
        groupBufferBytes_.fetch_add(static_cast<std::uint32_t>(kTileBytes), std::memory_order_relaxed);
    }
    return buffer.data();
}

void Engine::releaseGroupBuffers() const noexcept {
    for (auto& buffer : groupBuffers_) {
        std::vector<std::uint8_t>().swap(buffer);
    }
    std::vector<std::uint8_t>().swap(groupMaskTile_);
    std::vector<std::uint8_t>().swap(groupLayerScratch_);
    std::vector<std::uint8_t>().swap(groupClipScratch_);
    groupBufferBytes_.store(0, std::memory_order_relaxed);
}

const std::uint8_t* Engine::readGroupMask(const LayerState& group, int tx, int ty) const {
    groupMaskTile_.resize(kMaskTileBytes);
    readMaskTile(group, tx, ty, groupMaskTile_.data());
    return groupMaskTile_.data();
}

void Engine::composeSiblings(ComposeJob& job, int first, int last, std::uint8_t* acc, float opacityMul) const {
    for (int i = first; i < last; i = subtreeEnd(i)) {
        composeNode(job, i, acc, opacityMul);
    }
}

void Engine::composeNode(ComposeJob& job, int index, std::uint8_t* acc, float opacityMul) const {
    const int end = subtreeEnd(index);
    if (end <= job.lo || index >= job.hi) {
        return;
    }
    const LayerState& node = layers_[static_cast<std::size_t>(index)];
    if (!nodeShown(job, node)) {
        return;
    }
    if (!node.isGroup()) {
        composeLeaf(job, index, acc, opacityMul);
        return;
    }
    if (index < job.lo || end > job.hi) {
        // La borne de la fenêtre coupe le groupe (il contient le calque actif) : enfants composés à plat, sans
        // isolation. C'est exact pour un groupe Transmettre opaque sans masque ; sinon c'est le repli d'affichage
        // en attendant le mode final de groupe (étape 4).
        const float nodeOp = effectiveLayerOpacity(node, job.previewOpacity);
        if (!hasActiveMask(node)) {
            composeSiblings(job, index + 1, end, acc, opacityMul * nodeOp);
            return;
        }
        // Groupe masqué coupé : le masque module la part de chaque côté, comme un Transmettre partiel.
        std::uint8_t* before = groupBuffer(ancestorCount(index));
        std::memcpy(before + job.pStart, acc + job.pStart, job.pEnd - job.pStart);
        composeSiblings(job, index + 1, end, acc, opacityMul * nodeOp);
        const std::uint8_t* mask = readGroupMask(node, job.tx, job.ty);
        for (std::size_t p = job.pStart; p < job.pEnd; p += 4u) {
            const std::uint8_t k = mask[p / 4u];
            for (std::size_t c = 0; c < 4u; ++c) {
                const unsigned v = static_cast<unsigned>(pixel_math::mul255(acc[p + c], k)) +
                                   pixel_math::mul255(before[p + c], static_cast<std::uint8_t>(255u - k));
                acc[p + c] = static_cast<std::uint8_t>(std::min(v, 255u));
            }
        }
        return;
    }
    composeGroup(job, index, acc, opacityMul);
}

void Engine::composeLeaf(ComposeJob& job, int index, std::uint8_t* acc, float opacityMul) const {
    const LayerState& layer = layers_[static_cast<std::size_t>(index)];
    std::uint32_t tintRgb = 0u;
    float animOpacity = 1.0f;
    if (job.filters && !shouldComposeLayer(layer.id, tintRgb, animOpacity)) {
        return;
    }
    const float layerOp = effectiveLayerOpacity(layer, job.previewOpacity);
    const std::uint8_t opByte =
        pixel_math::floatToByte(std::clamp(layerOp * animOpacity * opacityMul, 0.0f, 1.0f));
    if (opByte == 0u || layerOp <= 0.0f) {
        return;
    }
    if (layer.kind == ES_NODE_ADJUSTMENT) {
        applyAdjustLayerToTileRange(layer, job.tx, job.ty, job.pStart, job.pEnd, acc, job.layerTile, nullptr,
                                    job.previewOpacity);
        return;
    }
    const std::uint16_t utx = static_cast<std::uint16_t>(job.tx);
    const std::uint16_t uty = static_cast<std::uint16_t>(job.ty);
    const TileKey key = makeTileKey(static_cast<std::uint16_t>(layer.id), utx, uty);
    const bool useOverride = (index == job.activeOverrideIdx && job.activeOverrideTile != nullptr);
    if (!useOverride && !layer.requiresRasterProjection() && tileStore_->state(key) == TileState::Empty) {
        return;
    }

    const std::uint8_t* clipPtr = nullptr;
    const int baseIdx = findClipBaseIndex(index);
    if (baseIdx >= 0) {
        const LayerState& base = layers_[static_cast<std::size_t>(baseIdx)];
        if (!nodeShown(job, base)) {
            return;
        }
        if (base.isGroup()) {
            // Alpha de base d'un groupe : son contenu après masque, avant opacité.
            if (!subtreeHasPixels(job, baseIdx)) {
                return;
            }
            std::uint8_t* content = groupBuffer(ancestorCount(baseIdx));
            composeGroupContent(job, baseIdx, content);
            clipPtr = content;
        } else {
            const TileKey baseKey = makeTileKey(static_cast<std::uint16_t>(base.id), utx, uty);
            const bool baseOverride = (baseIdx == job.activeOverrideIdx && job.activeOverrideTile != nullptr);
            if (!baseOverride && !base.requiresRasterProjection() && tileStore_->state(baseKey) == TileState::Empty) {
                return;
            }
            if (baseOverride) {
                std::memcpy(job.clipTile, job.activeOverrideTile, kTileBytes);
            } else if (base.requiresRasterProjection()) {
                projectRasterLayerTile(base, job.tx, job.ty, job.clipTile);
            } else {
                tileStore_->read(baseKey, job.clipTile);
            }
            if (baseOverride || !base.requiresRasterProjection()) applyLayerMask(baseKey, job.clipTile);
            clipPtr = job.clipTile;
        }
    }

    if (useOverride) {
        std::memcpy(job.layerTile, job.activeOverrideTile, kTileBytes);
    } else if (layer.requiresRasterProjection()) {
        projectRasterLayerTile(layer, job.tx, job.ty, job.layerTile);
    } else {
        tileStore_->read(key, job.layerTile);
    }
    if (useOverride || !layer.requiresRasterProjection()) applyLayerMask(key, job.layerTile);
    applyRelief(layer, job.tx, job.ty, job.layerTile, job.pStart, job.pEnd);
    if (tintRgb != 0u) {
        tintPremul(job.layerTile, job.pStart, job.pEnd, tintRgb);
    }
    blendTileRange(acc, job.layerTile, clipPtr, opByte, toBlendModeLocal(layer.blend_mode), job.pStart, job.pEnd);
    job.touched = true;
}

void Engine::composeGroupContent(ComposeJob& job, int index, std::uint8_t* out) const {
    const LayerState& group = layers_[static_cast<std::size_t>(index)];
    std::memset(out + job.pStart, 0, job.pEnd - job.pStart);
    ComposeJob content = job;
    content.lo = 0;
    content.hi = static_cast<int>(layers_.size());
    composeSiblings(content, index + 1, subtreeEnd(index), out, 1.0f);
    if (hasActiveMask(group)) {
        const std::uint8_t* mask = readGroupMask(group, job.tx, job.ty);
        for (std::size_t p = job.pStart; p < job.pEnd; p += 4u) {
            const std::uint8_t m = mask[p / 4u];
            for (std::size_t c = 0; c < 4u; ++c) {
                out[p + c] = pixel_math::mul255(out[p + c], m);
            }
        }
    }
}

void Engine::composeGroup(ComposeJob& job, int index, std::uint8_t* acc, float opacityMul) const {
    const LayerState& group = layers_[static_cast<std::size_t>(index)];
    std::uint32_t tintRgb = 0u;
    float animationOpacity = 1.0f;
    if (job.filters) shouldComposeLayer(group.id, tintRgb, animationOpacity);
    const std::uint8_t opByte = pixel_math::floatToByte(
        std::clamp(effectiveLayerOpacity(group, job.previewOpacity) * opacityMul * animationOpacity, 0.0f, 1.0f));
    if (opByte == 0u || !subtreeHasPixels(job, index)) {
        return;   // sous-arbre vide sur cette tuile : aucun tampon
    }
    job.touched = true;
    const int level = ancestorCount(index);
    const bool masked = hasActiveMask(group);
    if (group.blend_mode == ES_BLEND_PASS_THROUGH && tintRgb == 0u) {
        ComposeJob children = job;
        children.lo = 0;
        children.hi = static_cast<int>(layers_.size());
        if (opByte == 255u && !masked) {
            composeSiblings(children, index + 1, subtreeEnd(index), acc, 1.0f);
            return;
        }
        std::uint8_t* before = groupBuffer(level);   // tampon de reprise S
        std::memcpy(before + job.pStart, acc + job.pStart, job.pEnd - job.pStart);
        composeSiblings(children, index + 1, subtreeEnd(index), acc, 1.0f);
        // Le masque n'est lu qu'après les enfants : un groupe imbriqué partage le même tampon de masque.
        const std::uint8_t* mask = masked ? readGroupMask(group, job.tx, job.ty) : nullptr;
        for (std::size_t p = job.pStart; p < job.pEnd; p += 4u) {
            const std::uint8_t k = mask != nullptr ? pixel_math::mul255(opByte, mask[p / 4u]) : opByte;
            const std::uint8_t inv = static_cast<std::uint8_t>(255u - k);
            for (std::size_t c = 0; c < 4u; ++c) {
                // S + (acc − S) × k, écrit en somme de deux produits pour garder couleur <= alpha.
                const unsigned v = static_cast<unsigned>(pixel_math::mul255(acc[p + c], k)) +
                                   pixel_math::mul255(before[p + c], inv);
                acc[p + c] = static_cast<std::uint8_t>(std::min(v, 255u));
            }
        }
        return;
    }
    std::uint8_t* content = groupBuffer(level);
    composeGroupContent(job, index, content);
    if (tintRgb != 0u) tintPremul(content, job.pStart, job.pEnd, tintRgb);
    const BlendMode mode = group.blend_mode == ES_BLEND_PASS_THROUGH ? BlendMode::Normal :
                           toBlendModeLocal(group.blend_mode);
    blendTileRange(acc, content, nullptr, opByte, mode, job.pStart, job.pEnd);
}

void Engine::composeGroupedRows(int tx, int ty, std::size_t pStart, std::size_t pEnd, std::uint8_t* acc,
                                std::uint8_t* layerTile, std::uint8_t* clipTile, int lo, int hi,
                                bool filters, int activeOverrideIdx, const std::uint8_t* activeOverrideTile,
                                bool previewOpacity) const {
    ComposeJob job{tx, ty, pStart, pEnd, lo, hi, filters, layerTile, clipTile, false,
                   previewOpacity, activeOverrideIdx, activeOverrideTile};
    composeSiblings(job, 0, static_cast<int>(layers_.size()), acc, 1.0f);
}

// --- Rendu écran avec groupes ---------------------------------------------------------------------

void Engine::rebuildGroupedComposite(RenderBackend::Composite which, int activeIdx) {
    const bool below = which == RenderBackend::Composite::Below;
    const int lo = below ? 0 : activeIdx + 1;
    const int hi = below ? activeIdx : static_cast<int>(layers_.size());
    std::vector<std::uint8_t> acc(kTileBytes), layerTile(kTileBytes), clipTile(kTileBytes);

    backend_->beginComposite(which);
    if (lo < hi) {
        for (std::uint16_t ty = 0; ty < tilesY_; ++ty) {
            for (std::uint16_t tx = 0; tx < tilesX_; ++tx) {
                std::memset(acc.data(), 0, kTileBytes);
                ComposeJob job{tx, ty, 0, kTileBytes, lo, hi, true, layerTile.data(), clipTile.data(), false,
                               true, -1, nullptr};
                composeSiblings(job, 0, static_cast<int>(layers_.size()), acc.data(), 1.0f);
                if (job.touched) {
                    backend_->compositeTile(which, tx, ty, acc.data(), 1.0f, BlendMode::Normal, nullptr);
                }
            }
        }
    }
    backend_->endComposite(which);
}

// Nœuds au-dessus du calque actif, envoyés au rendu en mode final (finalTileBegin est déjà fait).
void Engine::applyGroupedFinalTile(ComposeJob& job, int first, int last, int activeIdx, float opacityMul,
                                   const std::uint8_t* activePreviewTile, bool exact) {
    const std::uint16_t utx = static_cast<std::uint16_t>(job.tx);
    const std::uint16_t uty = static_cast<std::uint16_t>(job.ty);
    for (int i = first; i < last; i = subtreeEnd(i)) {
        const int end = subtreeEnd(i);
        const LayerState& node = layers_[static_cast<std::size_t>(i)];
        const float nodeOp = effectiveLayerOpacity(node, job.previewOpacity);
        if (end <= job.lo || !nodeShown(job, node) || nodeOp <= 0.0f) {
            continue;
        }
        const float opacity = nodeOp * opacityMul;
        if (node.isGroup()) {
            std::uint32_t tintRgb = 0u;
            float animationOpacity = 1.0f;
            if (job.filters) shouldComposeLayer(node.id, tintRgb, animationOpacity);
            if (tintRgb != 0u) {
                if (!subtreeHasPixels(job, i)) continue;
                auto* content = groupBuffer(ancestorCount(i));
                composeGroupContent(job, i, content);
                tintPremul(content, job.pStart, job.pEnd, tintRgb);
                const BlendMode mode = node.blend_mode == ES_BLEND_PASS_THROUGH ? BlendMode::Normal :
                                       toBlendModeLocal(node.blend_mode);
                backend_->finalTileApply(content, opacity * animationOpacity, mode, nullptr);
                continue;
            }
            if (exact) {
                if (!(i < activeIdx && activeIdx < end) && !subtreeHasPixels(job, i)) continue;
                const bool pass = node.blend_mode == ES_BLEND_PASS_THROUGH;
                const bool masked = hasActiveMask(node);
                if (pass && opacity >= 1.0f && !masked) {
                    applyGroupedFinalTile(job, i + 1, end, activeIdx, 1.0f, activePreviewTile, true);
                    continue;
                }
                const bool pushed = pass ? backend_->finalGroupPushPassThrough() : backend_->finalGroupPush();
                if (!pushed && masked) {
                    // Conserver le masque, quitte à utiliser les pixels validés si le groupe contient l'actif.
                    auto* content = groupBuffer(ancestorCount(i));
                    composeGroupContent(job, i, content);
                    backend_->finalTileApply(content, opacity,
                                             pass ? BlendMode::Normal : toBlendModeLocal(node.blend_mode), nullptr);
                    continue;
                }
                applyGroupedFinalTile(job, i + 1, end, activeIdx, pushed ? 1.0f : opacity, activePreviewTile, true);
                if (pushed) {
                    const auto* mask = masked ? readGroupMask(node, job.tx, job.ty) : nullptr;
                    if (pass) backend_->finalGroupPopPassThrough(opacity, mask);
                    else backend_->finalGroupPop(opacity, toBlendModeLocal(node.blend_mode), nullptr, mask);
                }
                continue;
            }
            if (i < job.lo) {
                applyGroupedFinalTile(job, i + 1, end, activeIdx, opacity, activePreviewTile, false);
                continue;
            }
            if (!subtreeHasPixels(job, i)) {
                continue;
            }
            const bool passThrough = node.blend_mode == ES_BLEND_PASS_THROUGH;
            if (passThrough && ((opacity >= 1.0f && !hasActiveMask(node)) || !subtreeAllNormal(i))) {
                // Transmettre opaque : exact à plat. Transmettre partiel avec des modes : repli approché (étape 4).
                applyGroupedFinalTile(job, i + 1, end, activeIdx, opacity, activePreviewTile, false);
                continue;
            }
            // Isolé ; ou Transmettre partiel entièrement Normal, qui vaut alors un groupe Normal isolé.
            std::uint8_t* content = groupBuffer(ancestorCount(i));
            composeGroupContent(job, i, content);
            backend_->finalTileApply(content, opacity,
                                     passThrough ? BlendMode::Normal : toBlendModeLocal(node.blend_mode), nullptr);
            continue;
        }

        std::uint32_t tintRgb = 0;
        float animationOpacity = 1.0f;
        if (job.filters && !shouldComposeLayer(node.id, tintRgb, animationOpacity)) continue;
        if (exact && i == activeIdx) {
            backend_->setActiveOpacity(opacity * animationOpacity);
            backend_->setActiveBlendMode(toBlendModeLocal(node.blend_mode));
            backend_->finalApplyActive();
            applyActiveReliefOverlay(job.tx, job.ty, i, opacity * animationOpacity);
            continue;
        }
        if (node.kind == ES_NODE_ADJUSTMENT) {
            std::vector<std::uint8_t> activeWithWet(kTileBytes);
            composeActiveTileWithWet(job.tx, job.ty, activePreviewTile, activeWithWet.data());
            std::vector<std::uint8_t> adjAcc(kTileBytes), adjLayerTile(kTileBytes), adjClipTile(kTileBytes);
            composeTileRowsWithScratch(job.tx, job.ty, 0, static_cast<int>(kTileHeight), adjAcc.data(),
                                       true, adjLayerTile, adjClipTile, 0, i + 1,
                                       activeIdx, activeWithWet.data(), job.previewOpacity);
            backend_->finalTileApply(adjAcc.data(), 1.0f, BlendMode::Normal, nullptr);
            continue;
        }

        const TileKey key = makeTileKey(static_cast<std::uint16_t>(node.id), utx, uty);
        if (!node.requiresRasterProjection() && tileStore_->state(key) == TileState::Empty) {
            continue;
        }
        const std::uint8_t* clipPtr = nullptr;
        const int baseIdx = findClipBaseIndex(i);
        if (baseIdx >= 0) {
            const LayerState& base = layers_[static_cast<std::size_t>(baseIdx)];
            if (!nodeShown(job, base)) {
                continue;
            }
            const TileKey baseKey = makeTileKey(static_cast<std::uint16_t>(base.id), utx, uty);
            if (base.isGroup()) {
                if (!subtreeHasPixels(job, baseIdx)) {
                    continue;
                }
                std::uint8_t* content = groupBuffer(ancestorCount(baseIdx));
                composeGroupContent(job, baseIdx, content);
                clipPtr = content;
            } else if (baseIdx == activeIdx && activePreviewTile != nullptr) {
                std::memcpy(job.clipTile, activePreviewTile, kTileBytes);
                applyLayerMask(baseKey, job.clipTile);
                clipPtr = job.clipTile;
            } else {
                if (!base.requiresRasterProjection() && tileStore_->state(baseKey) == TileState::Empty) {
                    continue;
                }
                if (base.requiresRasterProjection()) {
                    projectRasterLayerTile(base, job.tx, job.ty, job.clipTile);
                } else {
                    tileStore_->read(baseKey, job.clipTile);
                    applyLayerMask(baseKey, job.clipTile);
                }
                clipPtr = job.clipTile;
            }
        }
        if (node.requiresRasterProjection()) {
            projectRasterLayerTile(node, job.tx, job.ty, job.layerTile);
        } else {
            tileStore_->read(key, job.layerTile);
            applyLayerMask(key, job.layerTile);
            applyRelief(node, job.tx, job.ty, job.layerTile);
        }
        if (tintRgb != 0u) tintPremul(job.layerTile, job.pStart, job.pEnd, tintRgb);
        backend_->finalTileApply(job.layerTile, opacity * animationOpacity, toBlendModeLocal(node.blend_mode), clipPtr);
    }
}

// --- Opérations de groupe ------------------------------------------------------------------------

int Engine::setLimits(const es_limits& limits) {
    limits_.max_group_depth = std::clamp<std::uint32_t>(limits.max_group_depth, 1u, kGroupDepthHardMax);
    limits_.max_layers = std::clamp<std::uint32_t>(limits.max_layers, 1u, 65534u);
    return ES_OK;
}

int Engine::nodeCount() const noexcept {
    return docOpen_ ? static_cast<int>(layers_.size()) : static_cast<int>(ES_ERR_STATE);
}

int Engine::getNodeInfo(int flatIndex, es_node_info* out) const noexcept {
    if (!docOpen_) {
        return ES_ERR_STATE;
    }
    if (out == nullptr || out->struct_size < sizeof(es_node_info) || flatIndex < 0 ||
        flatIndex >= static_cast<int>(layers_.size())) {
        return ES_ERR_ARGUMENT;
    }
    const LayerState& node = layers_[static_cast<std::size_t>(flatIndex)];
    es_node_info info{};
    info.struct_size = out->struct_size;
    info.id = static_cast<int>(node.id);
    info.kind = node.isGroup() ? ES_NODE_GROUP
              : node.isVector() ? ES_NODE_VECTOR
              : (node.kind == ES_NODE_ADJUSTMENT ? ES_NODE_ADJUSTMENT : ES_NODE_LAYER);
    info.parent_id = static_cast<int>(node.parent_id);
    info.depth = ancestorCount(flatIndex) + (node.isGroup() ? 1 : 0);
    info.expanded = node.isGroup() && (node.group_flags & kNodeFlagCollapsed) == 0 ? 1 : 0;
    info.opacity = node.opacity;
    info.blend_mode = node.blend_mode;
    info.visible = node.visible ? 1 : 0;
    info.alpha_lock = node.alpha_lock ? 1 : 0;
    info.clip = node.clip ? 1 : 0;
    info.has_mask = hasMask(node) ? 1 : 0;
    info.mask_enabled = hasActiveMask(node) ? 1 : 0;
    info.mask_default = node.mask_default;
    std::size_t length = std::min(node.name.size(), sizeof(info.name) - 1u);
    if (length < node.name.size()) {
        while (length > 0 && (static_cast<std::uint8_t>(node.name[length]) & 0xC0u) == 0x80u) {
            --length;
        }
    }
    std::memcpy(info.name, node.name.data(), length);
    *out = info;
    return ES_OK;
}

int Engine::checkGroupOpState() const noexcept {
    return (!docOpen_ || !tileStore_ || strokeActive_ || transform_.active || !deferredReplay_.empty())
               ? static_cast<int>(ES_ERR_STATE)
               : static_cast<int>(ES_OK);
}

int Engine::commitGroupOp(const LayerOpPayload& op) {
    flushAndCollectReadbacks();
    std::uint64_t seq = 0;
    const int jrc = appendJournal(RecordType::LAYER_OP, encodeLayerOp(op), &seq);
    if (jrc != ES_OK) {
        return jrc;
    }
    const int rc = applyLayerOp(op, true);
    if (rc != ES_OK) {
        return rc;
    }
    lastCompletedSeq_ = seq;
    return ES_OK;
}

int Engine::groupAdd(int parentId, int indexInParent) {
    if (const int state = checkGroupOpState(); state != ES_OK) {
        return state;
    }
    if (parentId < 0 || (parentId > 0 && !isGroupNode(parentId))) {
        return ES_ERR_ARGUMENT;
    }
    const auto parent = static_cast<std::uint32_t>(parentId);
    if (indexInParent < -1 || indexInParent > static_cast<int>(childIndices(parent).size())) {
        return ES_ERR_ARGUMENT;
    }
    const int depth = parent == 0 ? 1 : ancestorCount(findLayerIndex(parent)) + 2;
    if (depth > static_cast<int>(limits_.max_group_depth)) {
        return ES_ERR_LIMIT;
    }
    if (nextLayerId_ > 0xFFFEu) {
        return ES_ERR_MEMORY;
    }
    LayerOpPayload op{};
    op.op = LayerOpKind::GroupAdd;
    op.layerId = nextLayerId_;
    op.parentId = parent;
    op.index = indexInParent;
    const int rc = commitGroupOp(op);
    return rc == ES_OK ? static_cast<int>(op.layerId) : rc;
}

int Engine::groupWrap(const std::int32_t* ids, int count) {
    if (const int state = checkGroupOpState(); state != ES_OK) {
        return state;
    }
    if (ids == nullptr || count <= 0 || count > static_cast<int>(layers_.size())) {
        return ES_ERR_ARGUMENT;
    }
    LayerOpPayload op{};
    op.op = LayerOpKind::GroupWrap;
    std::vector<int> indices;
    for (int i = 0; i < count; ++i) {
        const int idx = ids[i] > 0 ? findLayerIndex(static_cast<std::uint32_t>(ids[i])) : -1;
        if (idx < 0 || std::find(indices.begin(), indices.end(), idx) != indices.end()) {
            return ES_ERR_ARGUMENT;
        }
        indices.push_back(idx);
    }
    std::sort(indices.begin(), indices.end());
    op.parentId = layers_[static_cast<std::size_t>(indices.front())].parent_id;
    int levels = 0;
    for (const int idx : indices) {
        const LayerState& node = layers_[static_cast<std::size_t>(idx)];
        if (node.parent_id != op.parentId) {
            return ES_ERR_ARGUMENT;
        }
        levels = std::max(levels, groupLevels(idx));
        op.ids.push_back(node.id);
    }
    const int parentDepth = op.parentId == 0 ? 0 : ancestorCount(findLayerIndex(op.parentId)) + 1;
    if (parentDepth + 1 + levels > static_cast<int>(limits_.max_group_depth)) {
        return ES_ERR_LIMIT;
    }
    if (nextLayerId_ > 0xFFFEu) {
        return ES_ERR_MEMORY;
    }
    op.layerId = nextLayerId_;
    const int rc = commitGroupOp(op);
    return rc == ES_OK ? static_cast<int>(op.layerId) : rc;
}

int Engine::reparentLayer(int id, int newParentId, int indexInParent) {
    if (const int state = checkGroupOpState(); state != ES_OK) {
        return state;
    }
    const int idx = id > 0 ? findLayerIndex(static_cast<std::uint32_t>(id)) : -1;
    if (idx < 0 || newParentId < 0 || (newParentId > 0 && !isGroupNode(newParentId))) {
        return ES_ERR_ARGUMENT;
    }
    const auto parent = static_cast<std::uint32_t>(newParentId);
    const int parentIdx = parent == 0 ? -1 : findLayerIndex(parent);
    if (parentIdx >= idx && parentIdx < subtreeEnd(idx)) {
        return ES_ERR_ARGUMENT;   // cycle : le nœud lui-même ou l'un de ses descendants
    }
    const LayerState& node = layers_[static_cast<std::size_t>(idx)];
    const std::vector<int> siblings = childIndices(parent);
    const int others = static_cast<int>(siblings.size()) - (node.parent_id == parent ? 1 : 0);
    if (indexInParent < -1 || indexInParent > others) {
        return ES_ERR_ARGUMENT;
    }
    if (node.isGroup()) {
        const int levels = groupLevels(idx);
        const int before = ancestorCount(idx) + levels;
        const int after = (parent == 0 ? 0 : ancestorCount(parentIdx) + 1) + levels;
        // Un document déjà trop profond reste réorganisable tant qu'il ne s'approfondit pas.
        if (after > static_cast<int>(limits_.max_group_depth) && after > before) {
            return ES_ERR_LIMIT;
        }
    }
    if (node.parent_id == parent) {
        const auto self = std::find(siblings.begin(), siblings.end(), idx) - siblings.begin();
        const int target = indexInParent < 0 ? others : indexInParent;
        if (target == static_cast<int>(self)) {
            return ES_OK;   // déjà à sa place : ni étape d'historique, ni enregistrement
        }
    }
    LayerOpPayload op{};
    op.op = LayerOpKind::Reparent;
    op.layerId = static_cast<std::uint32_t>(id);
    op.parentId = parent;
    op.index = indexInParent;
    return commitGroupOp(op);
}

int Engine::ungroup(int groupId) {
    if (const int state = checkGroupOpState(); state != ES_OK) {
        return state;
    }
    if (!isGroupNode(groupId)) {
        return ES_ERR_ARGUMENT;
    }
    LayerOpPayload op{};
    op.op = LayerOpKind::Ungroup;
    op.layerId = static_cast<std::uint32_t>(groupId);
    return commitGroupOp(op);
}

bool Engine::hasRasterLinkOutsideRange(int first, int end) const noexcept {
    for (int i = 0; i < static_cast<int>(layers_.size()); ++i) {
        if (i >= first && i < end) continue;
        const auto source = layers_[static_cast<std::size_t>(i)].linked_raster_id;
        if (source == 0) continue;
        const int index = findLayerIndex(source);
        if (index >= first && index < end) return true;
    }
    return false;
}

int Engine::removeGroup(int groupId) {
    if (const int state = checkGroupOpState(); state != ES_OK) {
        return state;
    }
    if (!isGroupNode(groupId)) {
        return ES_ERR_ARGUMENT;
    }
    const int idx = findLayerIndex(static_cast<std::uint32_t>(groupId));
    int removedLayers = 0;
    for (int i = idx; i < subtreeEnd(idx); ++i) {
        removedLayers += layers_[static_cast<std::size_t>(i)].isGroup() ? 0 : 1;
    }
    if (pixelLayerCount() - removedLayers < 1) {
        return ES_ERR_STATE;   // il doit rester un calque où dessiner
    }
    if (hasRasterLinkOutsideRange(idx, subtreeEnd(idx))) return ES_ERR_STATE;
    LayerOpPayload op{};
    op.op = LayerOpKind::GroupRemove;
    op.layerId = static_cast<std::uint32_t>(groupId);
    return commitGroupOp(op);
}

int Engine::flattenGroup(int groupId) {
    if (const int state = checkGroupOpState(); state != ES_OK) {
        return state;
    }
    if (!isGroupNode(groupId)) {
        return ES_ERR_ARGUMENT;
    }
    const int idx = findLayerIndex(static_cast<std::uint32_t>(groupId));
    const int end = subtreeEnd(idx);
    if (end == idx + 1) {
        return ES_ERR_STATE;   // groupe vide
    }
    int inside = 0;
    for (int i = idx + 1; i < end; ++i) {
        inside += layers_[static_cast<std::size_t>(i)].isGroup() ? 0 : 1;
    }
    if (inside == 0 && pixelLayerCount() >= static_cast<int>(limits_.max_layers)) {
        return ES_ERR_LIMIT;
    }
    if (nextLayerId_ > 0xFFFEu) {
        return ES_ERR_MEMORY;
    }
    if (hasRasterLinkOutsideRange(idx, subtreeEnd(idx))) return ES_ERR_STATE;
    LayerOpPayload op{};
    op.op = LayerOpKind::GroupFlatten;
    op.layerId = static_cast<std::uint32_t>(groupId);
    op.newLayerId = nextLayerId_;
    const int rc = commitGroupOp(op);
    return rc == ES_OK ? static_cast<int>(op.newLayerId) : rc;
}

int Engine::setGroupExpanded(int id, bool expanded) {
    if (!docOpen_) {
        return ES_ERR_STATE;
    }
    if (!isGroupNode(id)) {
        return ES_ERR_ARGUMENT;
    }
    LayerState& group = layers_[static_cast<std::size_t>(findLayerIndex(static_cast<std::uint32_t>(id)))];
    group.group_flags = static_cast<std::uint8_t>(expanded ? (group.group_flags & ~kNodeFlagCollapsed)
                                                           : (group.group_flags | kNodeFlagCollapsed));
    return ES_OK;
}

int Engine::applyGroupOp(const LayerOpPayload& op, bool updateBackend) {
    const std::uint32_t previousActive = activeLayerId_;
    UndoEntry entry;
    entry.layerChange = LayerChange::Structure;
    TreeChange& change = entry.tree;
    change.activeLayerId = activeLayerId_;
    // Images d'avant : les nœuds [first, last), contigus, précédés de anchorId.
    auto remember = [&](int first, int last) {
        change.nodes.assign(layers_.begin() + first, layers_.begin() + last);
        change.anchorIndex = first;
        change.anchorId = first > 0 ? layers_[static_cast<std::size_t>(first - 1)].id : 0u;
    };
    const int count = static_cast<int>(layers_.size());

    switch (op.op) {
    case LayerOpKind::GroupAdd: {
        if (op.layerId == 0 || op.layerId > 0xFFFFu || findLayerIndex(op.layerId) >= 0 ||
            (op.parentId != 0 && !isGroupNode(static_cast<int>(op.parentId)))) {
            return ES_ERR_ARGUMENT;
        }
        LayerState group;
        group.id = op.layerId;
        group.kind = kNodeGroup;
        group.parent_id = op.parentId;
        group.blend_mode = ES_BLEND_PASS_THROUGH;
        layers_.insert(layers_.begin() + flatPositionForChild(op.parentId, op.index), group);
        nextLayerId_ = std::max(nextLayerId_, op.layerId + 1u);
        change.takeOut.push_back(op.layerId);
        break;
    }
    case LayerOpKind::Reparent: {
        const int idx = findLayerIndex(op.layerId);
        if (idx < 0 || (op.parentId != 0 && !isGroupNode(static_cast<int>(op.parentId)))) {
            return ES_ERR_ARGUMENT;
        }
        const int parentIdx = op.parentId == 0 ? -1 : findLayerIndex(op.parentId);
        if (parentIdx >= idx && parentIdx < subtreeEnd(idx)) {
            return ES_ERR_ARGUMENT;
        }
        remember(idx, subtreeEnd(idx));
        moveSubtree(idx, op.parentId, op.index);
        break;
    }
    case LayerOpKind::Ungroup: {
        const int idx = findLayerIndex(op.layerId);
        if (idx < 0 || !layers_[static_cast<std::size_t>(idx)].isGroup()) {
            return ES_ERR_ARGUMENT;
        }
        const std::uint32_t parent = layers_[static_cast<std::size_t>(idx)].parent_id;
        remember(idx, subtreeEnd(idx));
        eraseNodeMaskTiles(op.layerId, &entry);   // le masque du groupe disparaît avec lui
        layers_.erase(layers_.begin() + idx);
        for (LayerState& node : layers_) {
            if (node.parent_id == op.layerId) {
                node.parent_id = parent;
            }
        }
        break;
    }
    case LayerOpKind::GroupWrap: {
        if (op.layerId == 0 || op.layerId > 0xFFFFu || findLayerIndex(op.layerId) >= 0 || op.ids.empty()) {
            return ES_ERR_ARGUMENT;
        }
        std::vector<int> indices;
        for (const std::uint32_t id : op.ids) {
            const int idx = findLayerIndex(id);
            if (idx < 0 || layers_[static_cast<std::size_t>(idx)].parent_id != op.parentId) {
                return ES_ERR_ARGUMENT;
            }
            indices.push_back(idx);
        }
        std::sort(indices.begin(), indices.end());
        if (std::adjacent_find(indices.begin(), indices.end()) != indices.end()) {
            return ES_ERR_ARGUMENT;
        }
        remember(indices.front(), subtreeEnd(indices.back()));
        LayerState group;
        group.id = op.layerId;
        group.kind = kNodeGroup;
        group.parent_id = op.parentId;
        group.blend_mode = ES_BLEND_PASS_THROUGH;
        std::vector<LayerState> wrapped{group};
        std::vector<LayerState> next;
        std::size_t highest = 0;
        for (int i = 0; i < count;) {
            if (i == indices.back()) {
                highest = next.size();
            }
            if (!std::binary_search(indices.begin(), indices.end(), i)) {
                next.push_back(layers_[static_cast<std::size_t>(i++)]);
                continue;
            }
            const int end = subtreeEnd(i);
            const std::size_t head = wrapped.size();
            wrapped.insert(wrapped.end(), layers_.begin() + i, layers_.begin() + end);
            wrapped[head].parent_id = op.layerId;
            i = end;
        }
        next.insert(next.begin() + static_cast<std::ptrdiff_t>(highest), wrapped.begin(), wrapped.end());
        layers_ = std::move(next);
        nextLayerId_ = std::max(nextLayerId_, op.layerId + 1u);
        change.takeOut.push_back(op.layerId);
        break;
    }
    case LayerOpKind::GroupRemove:
    case LayerOpKind::GroupFlatten: {
        const int idx = findLayerIndex(op.layerId);
        if (idx < 0 || !layers_[static_cast<std::size_t>(idx)].isGroup()) {
            return ES_ERR_ARGUMENT;
        }
        const int end = subtreeEnd(idx);
        const bool flatten = op.op == LayerOpKind::GroupFlatten;
        if (flatten && (op.newLayerId == 0 || op.newLayerId > 0xFFFFu || findLayerIndex(op.newLayerId) >= 0 ||
                        end == idx + 1)) {
            return ES_ERR_ARGUMENT;
        }
        remember(idx, end);
        const LayerState group = layers_[static_cast<std::size_t>(idx)];

        std::vector<std::uint16_t> removed;
        std::vector<std::uint16_t> subtree{static_cast<std::uint16_t>(group.id)};   // tous les nœuds (masques)
        bool activeInside = false;
        for (int i = idx + 1; i < end; ++i) {
            const LayerState& node = layers_[static_cast<std::size_t>(i)];
            subtree.push_back(static_cast<std::uint16_t>(node.id));
            if (!node.isGroup()) {
                removed.push_back(static_cast<std::uint16_t>(node.id));
                activeInside = activeInside || node.id == activeLayerId_;
            }
        }
        if (!flatten && pixelLayerCount() <= static_cast<int>(removed.size())) {
            return ES_ERR_STATE;
        }

        std::vector<std::uint8_t> flat, layerTile, clipTile;
        if (flatten) {
            flat.resize(kTileBytes);
            layerTile.resize(kTileBytes);
            clipTile.resize(kTileBytes);
            // Le masque du groupe passe au calque aplati : il n'est pas cuit dans ses pixels.
            LayerState& root = layers_[static_cast<std::size_t>(idx)];
            root.group_flags = static_cast<std::uint8_t>(root.group_flags & ~kNodeFlagMaskEnabled);
        }
        std::vector<std::uint8_t> maskTile(kMaskTileBytes);
        for (std::uint16_t ty = 0; ty < tilesY_; ++ty) {
            for (std::uint16_t tx = 0; tx < tilesX_; ++tx) {
                const TileKey groupMask =
                    makeTileKey(static_cast<std::uint16_t>(group.id), tx, ty) | kLayerMask8Plane;
                if (flatten && hasMask(group) && tileStore_->state(groupMask) != TileState::Empty) {
                    const TileKey key =
                        makeTileKey(static_cast<std::uint16_t>(op.newLayerId), tx, ty) | kLayerMask8Plane;
                    captureInto(entry, key);   // absente avant
                    tileStore_->read(groupMask, maskTile.data());
                    writeMaskTile(key, maskTile.data(), group.mask_default);
                }
                if (flatten) {
                    ComposeJob job{tx, ty, 0, kTileBytes, 0, count, false, layerTile.data(), clipTile.data(), false};
                    if (subtreeHasPixels(job, idx)) {
                        composeGroupContent(job, idx, flat.data());
                        if (!isTileAllZero(flat.data())) {
                            const TileKey key = makeTileKey(static_cast<std::uint16_t>(op.newLayerId), tx, ty);
                            UndoTileSnapshot before;
                            before.key = key;
                            before.kind = UndoTileSnapshot::Kind::Empty;
                            entry.tiles.push_back(std::move(before));
                            tileStore_->write(key, flat.data());
                            dirtyKeys_.insert(key);
                        }
                    }
                }
            }
        }
        for (std::uint16_t ty = 0; ty < tilesY_; ++ty) {
            for (std::uint16_t tx = 0; tx < tilesX_; ++tx) {
                for (const std::uint16_t lid : subtree) {
                    const TileKey color = makeTileKey(lid, tx, ty);
                    for (const TileKey key : {color, color | kLayerMask8Plane, color | kLayerHeightPlane}) {
                        if (tileStore_->state(key) == TileState::Empty) {
                            continue;
                        }
                        captureInto(entry, key);
                        storeTile(key, nullptr);
                        dirtyKeys_.insert(key);
                        spillGrowingEntry(entry);
                    }
                }
            }
        }

        layers_.erase(layers_.begin() + idx, layers_.begin() + end);
        if (flatten) {
            LayerState layer;
            layer.id = op.newLayerId;
            layer.name = group.name;
            layer.opacity = group.opacity;
            layer.visible = group.visible;
            layer.blend_mode = group.blend_mode == ES_BLEND_PASS_THROUGH ? static_cast<int>(ES_BLEND_NORMAL)
                                                                         : group.blend_mode;
            layer.parent_id = group.parent_id;
            layer.group_flags = static_cast<std::uint8_t>(group.group_flags & (kNodeFlagHasMask | kNodeFlagMaskEnabled));
            layer.mask_default = group.mask_default;
            layers_.insert(layers_.begin() + idx, std::move(layer));
            nextLayerId_ = std::max(nextLayerId_, op.newLayerId + 1u);
            change.takeOut.push_back(op.newLayerId);
            if (activeInside) {
                activeLayerId_ = op.newLayerId;
            }
        } else if (activeInside) {
            const int next = findPixelLayerFrom(std::min(idx, static_cast<int>(layers_.size()) - 1));
            activeLayerId_ = layers_[static_cast<std::size_t>(next)].id;
        }
        break;
    }
    default:
        return ES_ERR_ARGUMENT;
    }
    renumberLayers();

    change.activeAfterId = activeLayerId_;
    entry.spilled = false;
    undoStack_.push_back(std::move(entry));
    redoStack_.clear();
    enforceUndoLimits();

    if (updateBackend && backendReady()) {
        if (activeLayerId_ != previousActive) {
            uploadActiveLayerToBackend(true);
        }
        syncBackendLayersAndComposites();
    }
    return ES_OK;
}

void Engine::applyTreeChange(const TreeChange& change, TreeChange& inverse) {
    std::unordered_set<std::uint32_t> out(change.takeOut.begin(), change.takeOut.end());
    for (const LayerState& node : change.nodes) {
        out.insert(node.id);
    }

    // Retire les nœuds concernés en gardant leur état courant pour l'opération inverse.
    std::vector<LayerState> kept;
    std::unordered_map<std::uint32_t, LayerState> current;
    inverse.activeLayerId = activeLayerId_;
    inverse.anchorId = change.anchorId;
    inverse.anchorIndex = change.anchorIndex;
    for (const LayerState& node : layers_) {
        if (out.count(node.id) == 0) {
            kept.push_back(node);
            continue;
        }
        if (inverse.nodes.empty()) {
            inverse.anchorIndex = static_cast<std::int32_t>(kept.size());
            inverse.anchorId = kept.empty() ? 0u : kept.back().id;
        }
        inverse.nodes.push_back(node);
        current.emplace(node.id, node);
    }
    for (const LayerState& node : change.nodes) {
        if (current.count(node.id) == 0) {
            inverse.takeOut.push_back(node.id);
        }
    }

    std::vector<LayerState> block;
    block.reserve(change.nodes.size());
    for (const LayerState& node : change.nodes) {
        const auto it = current.find(node.id);
        if (it == current.end()) {
            block.push_back(node);
            nextLayerId_ = std::max(nextLayerId_, node.id + 1u);
        } else {
            LayerState restored = it->second;
            restored.parent_id = node.parent_id;
            block.push_back(std::move(restored));
        }
    }

    std::size_t at = 0;
    if (change.anchorId != 0) {
        const auto anchor = std::find_if(kept.begin(), kept.end(),
                                         [&](const LayerState& n) { return n.id == change.anchorId; });
        at = anchor != kept.end()
                 ? static_cast<std::size_t>(anchor - kept.begin()) + 1u
                 : std::min(kept.size(), static_cast<std::size_t>(std::max(0, change.anchorIndex)));
    }
    kept.insert(kept.begin() + static_cast<std::ptrdiff_t>(at), block.begin(), block.end());
    layers_ = std::move(kept);
    normalizeLayerTree(layers_);

    auto usable = [&](std::uint32_t id) {
        const int idx = findLayerIndex(id);
        return idx >= 0 && !layers_[static_cast<std::size_t>(idx)].isGroup();
    };
    if (usable(change.activeLayerId) && (activeLayerId_ == change.activeAfterId || !usable(activeLayerId_))) {
        activeLayerId_ = change.activeLayerId;
    } else if (!usable(activeLayerId_)) {
        const int fallback = findPixelLayerFrom(static_cast<int>(layers_.size()) - 1);
        if (fallback >= 0) {
            activeLayerId_ = layers_[static_cast<std::size_t>(fallback)].id;
        }
    }
    inverse.activeAfterId = activeLayerId_;
}

// Un calque supprimé sans retour (es_layer_remove) ne doit pas réapparaître en annulant une opération de groupe.
void Engine::scrubLayerFromStructureHistory(std::deque<UndoEntry>& stack, std::uint32_t layerId) {
    for (auto& entry : stack) {
        if (entry.layerChange != LayerChange::Structure) {
            continue;
        }
        TreeChange& tree = entry.tree;
        for (std::size_t i = 0; i < tree.nodes.size(); ++i) {
            if (tree.nodes[i].id == layerId) {
                tree.nodes.erase(tree.nodes.begin() + static_cast<std::ptrdiff_t>(i));
                break;
            }
        }
        tree.takeOut.erase(std::remove(tree.takeOut.begin(), tree.takeOut.end(), layerId), tree.takeOut.end());
        entry.tiles.erase(std::remove_if(entry.tiles.begin(), entry.tiles.end(),
                                         [layerId](const UndoTileSnapshot& t) {
                                             return ((t.key >> 32) & 0xFFFFu) == layerId;
                                         }),
                          entry.tiles.end());
    }
    stack.erase(std::remove_if(stack.begin(), stack.end(),
                               [](const UndoEntry& e) {
                                   return e.layerChange == LayerChange::Structure && e.tiles.empty() &&
                                          e.tree.nodes.empty() && e.tree.takeOut.empty();
                               }),
                stack.end());
}

// Copie d'un nœud et de son sous-arbre juste au-dessus, avec ses tuiles et ses masques.
int Engine::executeDuplicate(const LayerOpPayload& op, bool updateBackend) {
    const int idx = findLayerIndex(op.layerId);
    if (idx < 0) {
        return ES_ERR_CORRUPTED;
    }
    const int end = subtreeEnd(idx);
    if (op.ids.size() != static_cast<std::size_t>(end - idx)) {
        return ES_ERR_CORRUPTED;
    }
    std::unordered_set<std::uint32_t> fresh;
    for (const std::uint32_t id : op.ids) {
        if (id == 0 || id > 0xFFFFu || findLayerIndex(id) >= 0 || !fresh.insert(id).second) {
            return ES_ERR_CORRUPTED;
        }
    }
    std::vector<LayerState> block(layers_.begin() + idx, layers_.begin() + end);
    std::vector<std::uint32_t> sources;
    std::unordered_map<std::uint32_t, std::uint32_t> renamed;
    for (std::size_t i = 0; i < block.size(); ++i) {
        sources.push_back(block[i].id);
        renamed.emplace(block[i].id, op.ids[i]);
        block[i].id = op.ids[i];
        if (i > 0) {
            block[i].parent_id = renamed[block[i].parent_id];
        }
        block[i].name += " (" + copySuffix_ + ")";
        nextLayerId_ = std::max(nextLayerId_, op.ids[i] + 1u);
    }
    layers_.insert(layers_.begin() + end, block.begin(), block.end());
    renumberLayers();
    for (LayerState& node : layers_) {
        // Budget de hauteur : au-delà, la copie garde ses hauteurs mais relief désactivé.
        if (node.relief && fresh.count(node.id) != 0 && !reliefFits(node.id)) node.relief = false;
    }

    UndoEntry entry;
    entry.layerChange = LayerChange::Structure;
    entry.tree.takeOut = op.ids;
    entry.tree.activeLayerId = activeLayerId_;
    entry.tree.activeAfterId = activeLayerId_;
    std::vector<std::uint8_t> px(kTileBytes);
    for (std::size_t i = 0; i < sources.size(); ++i) {
        for (std::uint16_t ty = 0; ty < tilesY_; ++ty) {
            for (std::uint16_t tx = 0; tx < tilesX_; ++tx) {
                const TileKey src = makeTileKey(static_cast<std::uint16_t>(sources[i]), tx, ty);
                const TileKey dst = makeTileKey(static_cast<std::uint16_t>(op.ids[i]), tx, ty);
                for (const TileKey plane : {TileKey{0}, kLayerMask8Plane, kLayerHeightPlane}) {
                    if (tileStore_->state(src | plane) == TileState::Empty) {
                        continue;
                    }
                    captureInto(entry, dst | plane);   // absente avant
                    tileStore_->read(src | plane, px.data());
                    storeTile(dst | plane, px.data());
                    dirtyKeys_.insert(dst | plane);
                }
            }
        }
    }
    undoStack_.push_back(std::move(entry));
    redoStack_.clear();
    enforceUndoLimits();
    if (updateBackend && backendReady()) {
        syncBackendLayersAndComposites();
    }
    return ES_OK;
}

// Fusion d'un groupe sur le calque frère du dessous : composition exacte du groupe par-dessus, masques cuits.
int Engine::executeGroupMergeDown(int index, bool updateBackend) {
    const LayerState group = layers_[static_cast<std::size_t>(index)];
    const LayerState dst = layers_[static_cast<std::size_t>(index - 1)];
    if (dst.isGroup() || dst.parent_id != group.parent_id) {
        return ES_ERR_CORRUPTED;
    }
    const int end = subtreeEnd(index);
    const int count = static_cast<int>(layers_.size());
    UndoEntry entry;
    entry.layerChange = LayerChange::Structure;
    entry.tree.nodes.assign(layers_.begin() + index, layers_.begin() + end);
    entry.tree.anchorIndex = index;
    entry.tree.anchorId = dst.id;
    entry.tree.activeLayerId = activeLayerId_;
    if (hasMask(dst)) {
        entry.maskProps.push_back(MaskProps{
            dst.id, static_cast<std::uint8_t>(dst.group_flags & (kNodeFlagHasMask | kNodeFlagMaskEnabled)),
            dst.mask_default});
    }
    if (dst.isVector()) {
        entry.canvasVectorMetas.push_back(
            UndoEntry::VectorLayerBackup{dst.id, dst.kind, dst.has_vector, dst.vector_data});
    }
    bool activeInside = false;
    for (const LayerState& node : entry.tree.nodes) {
        activeInside = activeInside || node.id == activeLayerId_;
    }

    const auto dstLid = static_cast<std::uint16_t>(dst.id);
    std::vector<std::uint8_t> dstPx(kTileBytes), layerTile(kTileBytes), clipTile(kTileBytes);
    for (std::uint16_t ty = 0; ty < tilesY_; ++ty) {
        for (std::uint16_t tx = 0; tx < tilesX_; ++tx) {
            const TileKey dk = makeTileKey(dstLid, tx, ty);
            ComposeJob job{tx, ty, 0, kTileBytes, 0, count, false, layerTile.data(), clipTile.data(), false};
            const bool content = group.visible && group.opacity > 0.0f && subtreeHasPixels(job, index);
            const bool bake = (hasActiveMask(dst) || reliefShown(dst)) && tileStore_->state(dk) != TileState::Empty;
            if (content || bake) {
                captureInto(entry, dk);
                if (tileStore_->state(dk) == TileState::Empty) {
                    std::fill(dstPx.begin(), dstPx.end(), 0u);
                } else {
                    tileStore_->read(dk, dstPx.data());
                    applyLayerMask(dk, dstPx.data());
                    applyRelief(dst, tx, ty, dstPx.data());
                }
                if (content) {
                    composeGroup(job, index, dstPx.data(), 1.0f);
                }
                tileStore_->write(dk, dstPx.data());
                dirtyKeys_.insert(dk);
            }
            spillGrowingEntry(entry);
        }
    }
    for (std::uint16_t ty = 0; ty < tilesY_; ++ty) {
        for (std::uint16_t tx = 0; tx < tilesX_; ++tx) {
            const TileKey dk = makeTileKey(dstLid, tx, ty);
            const auto drop = [&](TileKey key) {
                if (tileStore_->state(key) != TileState::Empty) {
                    captureInto(entry, key);
                    storeTile(key, nullptr);
                    dirtyKeys_.insert(key);
                }
            };
            drop(dk | kLayerMask8Plane);
            drop(dk | kLayerHeightPlane);
            for (const LayerState& node : entry.tree.nodes) {
                const TileKey color = makeTileKey(static_cast<std::uint16_t>(node.id), tx, ty);
                drop(color);
                drop(color | kLayerMask8Plane);
                drop(color | kLayerHeightPlane);
            }
            spillGrowingEntry(entry);
        }
    }

    LayerState& merged = layers_[static_cast<std::size_t>(index - 1)];
    merged.group_flags = static_cast<std::uint8_t>(merged.group_flags & ~(kNodeFlagHasMask | kNodeFlagMaskEnabled));
    merged.mask_default = 255;
    if (merged.isVector()) {
        merged.kind = kNodeLayer;
        merged.has_vector = false;
        merged.vector_data = VectorLayerData{};
    }
    layers_.erase(layers_.begin() + index, layers_.begin() + end);
    renumberLayers();
    if (activeInside) {
        activeLayerId_ = dst.id;
    }
    entry.tree.activeAfterId = activeLayerId_;
    entry.spilled = false;
    undoStack_.push_back(std::move(entry));
    redoStack_.clear();
    enforceUndoLimits();

    refreshEditTarget();
    if (updateBackend && backendReady()) {
        uploadActiveLayerToBackend(true);
        syncBackendLayersAndComposites();
    }
    return ES_OK;
}

int Engine::selectionToNewLayerInTree(bool cut) {
    if (docOpen_ && pixelLayerCount() >= static_cast<int>(limits_.max_layers)) {
        return ES_ERR_LIMIT;
    }
    const std::uint32_t source = activeLayerId_;
    const std::uint32_t newId = nextLayerId_;
    const int rc = selectionToNewLayer(cut);
    if (rc >= 0 && hasGroups()) {
        placeBesideSource(newId, source);
        if (backendReady()) {
            uploadActiveLayerToBackend(true);
            syncBackendLayersAndComposites();
        }
    }
    return rc;
}

void Engine::syncGridSnapToInput() noexcept {
    GridSnapConfig g;
    g.enabled = gridSnapEnabled_ && (gridSnapType_ != ES_GRID_NONE);
    g.gridType = static_cast<GridSnapType>(gridSnapType_);
    g.spacingPx = gridSnapSpacingPx_;
    g.canvasW = static_cast<float>(cfg_.canvas_w);
    g.canvasH = static_cast<float>(cfg_.canvas_h);
    input_.setGridSnap(g);
}

int Engine::setGridSnap(bool enabled, int gridType, float spacingPx) {
    if (!docOpen_) {
        return ES_ERR_STATE;
    }
    if (gridType < ES_GRID_NONE || gridType > ES_GRID_THIRDS) {
        return ES_ERR_ARGUMENT;
    }
    gridSnapEnabled_ = enabled && (gridType != ES_GRID_NONE);
    gridSnapType_ = gridType;
    if (std::isfinite(spacingPx) && spacingPx >= 4.0f) {
        gridSnapSpacingPx_ = std::min(spacingPx, 4096.0f);
    }
    syncGridSnapToInput();
    return ES_OK;
}

void Engine::setImportedPaper(std::uint32_t argb, float strength, const std::string& grainId) {
    importedPaperPresent_ = true;
    importedPaperArgb_ = argb;
    importedPaperStrength_ = std::clamp(std::isfinite(strength) ? strength : 0.0f, 0.0f, 1.0f);
    importedPaperGrainId_ = grainId;
}

int Engine::getImportedPaper(std::uint32_t* outArgb, float* outStrength, char* outGrainId,
                             std::size_t grainCap, int* outHasPaper) const noexcept {
    if (!docOpen_) {
        return ES_ERR_STATE;
    }
    if (outHasPaper != nullptr) {
        *outHasPaper = importedPaperPresent_ ? 1 : 0;
    }
    if (outArgb != nullptr) {
        *outArgb = importedPaperArgb_;
    }
    if (outStrength != nullptr) {
        *outStrength = importedPaperStrength_;
    }
    if (outGrainId != nullptr && grainCap > 0u) {
        const std::size_t n = std::min(importedPaperGrainId_.size(), grainCap - 1u);
        if (n > 0u) {
            std::memcpy(outGrainId, importedPaperGrainId_.data(), n);
        }
        outGrainId[n] = '\0';
    }
    return ES_OK;
}

// --- Authenticité hors ligne (évolution 20) ------------------------------------------------------

namespace {

bool hashFileSha256(const std::string& path, Digest256& out) {
    std::FILE* f = std::fopen(path.c_str(), "rb");
    if (f == nullptr) {
        return false;
    }
    Sha256 sha;
    std::vector<std::uint8_t> buf(64u * 1024u);
    std::size_t n = 0;
    while ((n = std::fread(buf.data(), 1, buf.size(), f)) > 0) {
        sha.update(buf.data(), n);
    }
    const bool ok = std::ferror(f) == 0;
    std::fclose(f);
    if (ok) {
        out = sha.finalize();
    }
    return ok;
}

// Un chemin lu dans le journal ne doit pas sortir du dossier du document.
bool isSafeRelativePath(const std::string& path) {
    return !path.empty() && path.front() != '/' && path.find("..") == std::string::npos &&
           path.find('\0') == std::string::npos;
}

} // namespace

int Engine::setNextStrokeInputMeta(std::uint8_t flags, std::uint32_t monoDurationMs, std::uint32_t interStrokePauseMs) {
    if (!docOpen_) {
        return ES_ERR_STATE;
    }
    if (!strokeActive_) {
        nextStrokeMeta_ = StrokeInputMeta{flags, monoDurationMs, interStrokePauseMs};
        return ES_OK;
    }
    if (monoDurationMs != 0) {
        strokeMeta_.monoDurationMs = monoDurationMs;
    }
    if (interStrokePauseMs != 0) {
        strokeMeta_.interStrokePauseMs = interStrokePauseMs;
    }
    return ES_OK;
}

int Engine::recordProvenanceSession(int event, std::uint64_t activeSessionMs, std::int64_t wallUtcEpochS,
                                    const char* engineVersion, const char* platform) {
    if (event != kProvenanceSessionOpen && event != kProvenanceSessionClose) {
        return ES_ERR_ARGUMENT;
    }
    ProvenanceSessionPayload session;
    session.event = static_cast<std::uint8_t>(event);
    session.activeSessionMs = activeSessionMs;
    session.wallUtcEpochS = wallUtcEpochS;
    session.engineVersion = engineVersion != nullptr ? engineVersion : "";
    session.platform = platform != nullptr ? platform : "";
    if (session.engineVersion.size() > kMaxProvenanceStringBytes || session.platform.size() > kMaxProvenanceStringBytes) {
        return ES_ERR_ARGUMENT;
    }
    if (!docOpen_ || strokeActive_) {
        return ES_ERR_STATE;
    }
    if (!journal_.hasProvenanceChain()) {
        return ES_OK;
    }
    const bool opening = event == kProvenanceSessionOpen;
    if (!opening && !provenanceSessionOpen_) {
        return ES_ERR_STATE;
    }
    session.sessionIndex = provenanceSessionIndex_ + (opening ? 1u : 0u);

    JournalRecord rec;
    rec.type = RecordType::PROVENANCE_SESSION;
    rec.payload = encodeProvenanceSession(session);
    const int rc = appendJournal(rec.type, rec.payload, &rec.seq);
    if (rc != ES_OK) {
        return rc;
    }
    provenanceSessionIndex_ = session.sessionIndex;
    provenanceSessionOpen_ = opening;
    if (deferredReplay_.empty()) {
        lastCompletedSeq_ = rec.seq;
    } else {
        deferredReplay_.push_back(std::move(rec));   // le rejeu en attente reste la seule référence de lastCompletedSeq_
    }
    if (engineVersion != nullptr) {
        provenanceEngineVersion_ = std::move(session.engineVersion);
    }
    if (platform != nullptr) {
        provenancePlatform_ = std::move(session.platform);
    }
    return ES_OK;
}

int Engine::getProvenanceSummary(es_provenance_summary* out) {
    if (out == nullptr || out->struct_size < sizeof(*out)) {
        return ES_ERR_ARGUMENT;
    }
    if (!docOpen_) {
        return ES_ERR_STATE;
    }
    const std::uint32_t structSize = out->struct_size;
    *out = es_provenance_summary{};
    out->struct_size = structSize;
    if (!journal_.hasProvenanceChain()) {
        out->state = ES_PROVENANCE_LEGACY_UNCHAINED;
        return ES_OK;
    }
    const ProvenanceChain chain = journal_.provenanceChain();
    const ProvenanceStats& s = chain.stats();
    out->state = ES_PROVENANCE_CHAINED;
    out->genesis_mode = static_cast<int32_t>(chain.genesisMode());
    const std::string uuid = formatUuidV4(chain.documentId());
    std::memcpy(out->document_id, uuid.c_str(), std::min(uuid.size() + 1u, sizeof(out->document_id)));
    std::memcpy(out->initial_state_sha256, chain.initialStateHash().data(), sizeof(out->initial_state_sha256));
    std::memcpy(out->chain_head_sha256, chain.chainHead().data(), sizeof(out->chain_head_sha256));
    out->last_seq = chain.lastSeq();
    out->record_count = chain.recordCount();
    out->created_utc_epoch_s = chain.createdUtcEpochS();
    out->session_count = s.sessionCount;
    out->active_draw_duration_ms = s.activeDrawDurationMs;
    out->stroke_count = s.strokeCount;
    out->cancelled_stroke_count = s.cancelledStrokeCount;
    out->total_sample_count = s.totalSampleCount;
    out->undo_count = s.undoCount;
    out->redo_count = s.redoCount;
    out->fill_count = s.fillCount;
    out->transform_count = s.transformCount;
    out->adjust_count = s.adjustCount;
    std::copy(s.strokesByInput.begin(), s.strokesByInput.end(), out->strokes_by_input);
    out->samples_with_hardware_pressure = s.samplesWithHardwarePressure;
    out->samples_with_tilt = s.samplesWithTilt;
    out->os_verified_event_count = s.inputIntegrity.osVerifiedEventCount;
    out->accessibility_generated_count = s.inputIntegrity.accessibilityGeneratedCount;
    out->obscured_window_count = s.inputIntegrity.obscuredWindowCount;
    out->pressure_mean_milli = s.kinematics.pressureMeanMilli();
    out->pressure_stddev_milli = s.kinematics.pressureStddevMilli();
    out->speed_mean_px_s = s.kinematics.speedMeanPxS();
    out->speed_stddev_px_s = s.kinematics.speedStddevPxS();
    out->pause_p50_ms = s.kinematics.pauseP50Ms();
    out->pause_p90_ms = s.kinematics.pauseP90Ms();
    out->cancelled_rate_bps = s.cancelledRateBps();
    out->import_record_count = s.disclosures.importRecordCount;
    out->selective_undo_count = s.disclosures.selectiveUndoCount;
    out->fork_layer_count = s.disclosures.forkLayerCount;
    out->text_record_count = s.disclosures.textRecordCount;
    return ES_OK;
}

int Engine::prepareProvenanceManifest(const es_provenance_manifest_params* params, std::string& outManifest) {
    if (params == nullptr || params->struct_size < sizeof(*params) || params->artifact_format == nullptr) {
        return ES_ERR_ARGUMENT;
    }
    ProvenanceManifestInputs in;
    in.artifactFormat = params->artifact_format;
    if (in.artifactFormat != "png" && in.artifactFormat != "ora" && in.artifactFormat != "pdf") {
        return ES_ERR_ARGUMENT;
    }
    if (!docOpen_ || strokeActive_ || !deferredReplay_.empty()) {
        return ES_ERR_STATE;
    }
    if (!journal_.hasProvenanceChain()) {
        return ES_ERR_UNSUPPORTED;
    }

    // Une seule lecture du journal : empreinte du fichier, chaîne refaite depuis seq = 1 et ressources externes citées.
    ProvenanceChain rebuilt;
    std::map<std::string, ProvenanceExternalAsset> assets;   // ordre des chemins : manifeste reproductible
    std::set<std::int32_t> tipIds;
    std::uint64_t omitted = 0;
    const auto cite = [&](const char* kind, const std::string& path, std::uint64_t seq) {
        if (assets.count(path) != 0) {
            return;
        }
        if (assets.size() >= ProvenanceDisclosures::kMaxExternalAssets) {
            ++omitted;
            return;
        }
        ProvenanceExternalAsset asset;
        asset.kind = kind;
        asset.path = path;
        asset.recordSeq = seq;
        assets.emplace(path, std::move(asset));
    };
    const DocStatus st = journal_.computeFileSha256(in.journalFileSha256, [&](const JournalRecord& rec) {
        (void)rebuilt.advance(rec.type, rec.seq, rec.payload.data(), rec.payload.size());
        if (rec.type == RecordType::IMPORT) {
            ImportPayload imp{};
            if (decodeImport(rec.payload, imp)) {
                cite("import", imp.assetPath, rec.seq);
            }
        } else if (rec.type == RecordType::TEXT_LAYER) {
            TextLayerRecord text{};
            if (decodeTextLayer(rec.payload, text) && !text.fontId.empty()) {
                cite("font", detail::joinPath("fonts", text.fontId), rec.seq);
            }
        } else if (rec.type == RecordType::STROKE_BEGIN) {
            StrokeBeginPayload stroke{};
            if (decodeStrokeBegin(rec.payload, stroke) && stroke.params.bitmapTipId >= 0) {
                tipIds.insert(stroke.params.bitmapTipId);
            }
        }
    });
    if (st != DocStatus::Ok) {
        return docStatusToEs(st);
    }
    ProvenanceChain chain = journal_.provenanceChain();
    if (chain != rebuilt) {
        return ES_ERR_CORRUPTED;   // journal abîmé ou modifié derrière le moteur
    }

    ProvenanceDisclosures& d = chain.disclosures();
    d.externalAssetsOmitted = omitted;
    for (auto& [path, asset] : assets) {
        asset.resolved = isSafeRelativePath(path) && hashFileSha256(detail::joinPath(docDir_, path), asset.sha256);
        d.externalAssets.push_back(std::move(asset));
    }
    for (const std::int32_t id : tipIds) {
        const auto it = brushTips_.find(id);
        if (it == brushTips_.end() || d.customBitmapTipsSha256.size() >= ProvenanceDisclosures::kMaxBitmapTips) {
            ++d.customBitmapTipsUnresolved;
            continue;
        }
        Sha256 sha;   // largeur_le32 || hauteur_le32 || alpha
        sha.updateU32Le(static_cast<std::uint32_t>(it->second->w));
        sha.updateU32Le(static_cast<std::uint32_t>(it->second->h));
        sha.update(it->second->alpha.data(), it->second->alpha.size());
        d.customBitmapTipsSha256.push_back(sha.finalize());
    }

    in.engineVersion = params->engine_version != nullptr ? params->engine_version : provenanceEngineVersion_;
    in.platform = params->platform != nullptr ? params->platform : provenancePlatform_;
    in.canvasWidth = cfg_.canvas_w;
    in.canvasHeight = cfg_.canvas_h;
    in.withPaper = params->with_paper != 0;
    in.paperTintArgb = presentOptions_.paperColor;
    in.paperTextureCode = params->paper_texture_code;
    in.paperGrainMilli = static_cast<std::uint32_t>(
        std::lround(std::clamp(presentOptions_.paperGrain, 0.0f, 1.0f) * 1000.0f));
    std::copy_n(params->canonical_pixels_sha256, in.canonicalPixelsSha256.size(), in.canonicalPixelsSha256.begin());
    in.phash64 = params->phash_64;
    in.dhash64 = params->dhash_64;
    std::copy_n(params->artifact_sha256, in.artifactSha256.size(), in.artifactSha256.begin());
    in.hasOraEntries = params->has_ora_entries != 0;
    std::copy_n(params->ora_entries_sha256, in.oraEntriesSha256.size(), in.oraEntriesSha256.begin());
    in.sealedUtcEpochS = params->sealed_utc_epoch_s;
    outManifest = chain.buildCanonicalManifestJson(in);
    return ES_OK;
}

namespace {

class NullByteSink final : public formats::ByteSink {
public:
    bool write(const void*, std::size_t) override { return true; }
};

int invokeProvenanceSigner(const std::string& manifest, const es_provenance_export_params& params,
                           std::string& outEnvelope) {
    if (params.sign_fn == nullptr) {
        return ES_ERR_ARGUMENT;
    }
    constexpr std::size_t kMaxEnvelopeBytes = 4u * 1024u * 1024u;
    std::vector<std::uint8_t> buf(16u * 1024u);
    std::size_t outLen = 0;
    int rc = params.sign_fn(reinterpret_cast<const std::uint8_t*>(manifest.data()), manifest.size(),
                            buf.data(), buf.size(), &outLen, params.sign_user_data);
    if (rc == ES_ERR_ARGUMENT && outLen > buf.size() && outLen <= kMaxEnvelopeBytes) {
        buf.resize(outLen);
        rc = params.sign_fn(reinterpret_cast<const std::uint8_t*>(manifest.data()), manifest.size(),
                            buf.data(), buf.size(), &outLen, params.sign_user_data);
    }
    if (rc != ES_OK) {
        return rc;
    }
    if (outLen == 0 || outLen > buf.size()) {
        return ES_ERR_STATE;
    }
    outEnvelope.assign(reinterpret_cast<const char*>(buf.data()), outLen);
    return ES_OK;
}

} // namespace

int Engine::computeProvenanceDigest(
    bool withPaper, formats::PngProvenanceDigest& outDigest,
    const std::function<void(int y, const std::uint8_t* row, int bytesPerRow)>& rowCb) {
    if (!docOpen_ || !tileStore_ || strokeActive_ || !deferredReplay_.empty()) {
        return ES_ERR_STATE;
    }
    if (backendReady()) {
        flushAndCollectReadbacks();
    }
    const int cw = static_cast<int>(cfg_.canvas_w);
    const int ch = static_cast<int>(cfg_.canvas_h);
    const int channels = withPaper ? 3 : 4;

    NullByteSink sink;
    formats::PngProvenanceOptions prov;
    prov.enabled = true;
    prov.signCallback = [&](const formats::PngProvenanceDigest& d) -> std::string {
        outDigest = d;
        return {};
    };
    formats::PngStreamWriter writer;
    formats::FormatStatus st = writer.begin(cw, ch, sink, !withPaper, &prov);
    if (!st.ok) {
        return formatErrorToEs(st.error);
    }
    constexpr int kStripRows = 32;
    std::vector<std::uint8_t> stripPremul(static_cast<std::size_t>(cw) * kStripRows * 4u);
    std::vector<std::uint8_t> rowOut(static_cast<std::size_t>(cw) * static_cast<std::size_t>(channels));
    std::vector<std::uint8_t> compTile(kTileBytes);
    std::vector<std::uint8_t> layerTile(kTileBytes);
    std::vector<std::uint8_t> clipTile;
    for (int cy0 = 0; cy0 < ch; cy0 += kStripRows) {
        const int rows = std::min(kStripRows, ch - cy0);
        composeStripRows(cy0, rows, withPaper, stripPremul.data(), compTile, layerTile, clipTile);
        for (int sy = 0; sy < rows; ++sy) {
            const std::uint8_t* srcRow = stripPremul.data() + static_cast<std::size_t>(sy) * cw * 4u;
            if (withPaper) {
                for (int x = 0; x < cw; ++x) {
                    rowOut[static_cast<std::size_t>(x) * 3u + 0u] = srcRow[static_cast<std::size_t>(x) * 4u + 0u];
                    rowOut[static_cast<std::size_t>(x) * 3u + 1u] = srcRow[static_cast<std::size_t>(x) * 4u + 1u];
                    rowOut[static_cast<std::size_t>(x) * 3u + 2u] = srcRow[static_cast<std::size_t>(x) * 4u + 2u];
                }
            } else {
                for (int x = 0; x < cw; ++x) {
                    formats::premulToStraight(
                        srcRow + static_cast<std::size_t>(x) * 4u,
                        rowOut.data() + static_cast<std::size_t>(x) * 4u);
                }
            }
            if (rowCb) {
                rowCb(cy0 + sy, rowOut.data(), static_cast<int>(rowOut.size()));
            }
            st = writer.writeRow(rowOut.data());
            if (!st.ok) {
                return formatErrorToEs(st.error);
            }
        }
    }
    st = writer.finish();
    return st.ok ? ES_OK : formatErrorToEs(st.error);
}

int Engine::exportPngWithProvenance(const char* path, const es_provenance_export_params* params) {
    if (!docOpen_ || !tileStore_ || strokeActive_ || !deferredReplay_.empty()) {
        return ES_ERR_STATE;
    }
    if (path == nullptr || path[0] == '\0' || params == nullptr ||
        params->struct_size < sizeof(*params) || params->sign_fn == nullptr) {
        return ES_ERR_ARGUMENT;
    }
    if (!journal_.hasProvenanceChain()) {
        return ES_ERR_UNSUPPORTED;
    }
    if (backendReady()) {
        flushAndCollectReadbacks();
    }

    const bool withPaper = params->with_paper != 0;
    const int cw = static_cast<int>(cfg_.canvas_w);
    const int ch = static_cast<int>(cfg_.canvas_h);

    formats::FileByteSink sink(path);
    if (!sink.isOpen()) {
        return ES_ERR_IO;
    }

    int callbackErr = ES_OK;
    formats::PngProvenanceOptions prov;
    prov.enabled = true;
    prov.embedXmp = params->embed_xmp != 0;
    prov.signCallback = [&](const formats::PngProvenanceDigest& digest) -> std::string {
        es_provenance_manifest_params mp{};
        mp.struct_size = sizeof(mp);
        mp.engine_version = params->engine_version;
        mp.platform = params->platform;
        mp.with_paper = withPaper ? 1 : 0;
        mp.paper_texture_code = params->paper_texture_code;
        std::copy_n(digest.canonicalPixelsSha256.data(), 32u, mp.canonical_pixels_sha256);
        mp.phash_64 = digest.phash64;
        mp.dhash_64 = digest.dhash64;
        mp.artifact_format = "png";
        std::copy_n(digest.artifactSha256.data(), 32u, mp.artifact_sha256);
        mp.sealed_utc_epoch_s = params->sealed_utc_epoch_s;

        std::string manifest;
        callbackErr = prepareProvenanceManifest(&mp, manifest);
        if (callbackErr != ES_OK) {
            return {};
        }
        std::string envelope;
        callbackErr = invokeProvenanceSigner(manifest, *params, envelope);
        return callbackErr == ES_OK ? envelope : std::string{};
    };

    formats::PngStreamWriter writer;
    formats::FormatStatus st = writer.begin(cw, ch, sink, !withPaper, &prov);
    if (!st.ok) {
        sink.close();
        std::remove(path);
        return formatErrorToEs(st.error);
    }

    constexpr int kStripRows = 32;
    std::vector<std::uint8_t> stripPremul(static_cast<std::size_t>(cw) * kStripRows * 4u);
    std::vector<std::uint8_t> rowOut(static_cast<std::size_t>(cw) * (withPaper ? 3u : 4u));
    std::vector<std::uint8_t> compTile(kTileBytes);
    std::vector<std::uint8_t> layerTile(kTileBytes);
    std::vector<std::uint8_t> clipTile;

    for (int cy0 = 0; cy0 < ch; cy0 += kStripRows) {
        const int rows = std::min(kStripRows, ch - cy0);
        composeStripRows(cy0, rows, withPaper, stripPremul.data(), compTile, layerTile, clipTile);
        for (int sy = 0; sy < rows; ++sy) {
            const std::uint8_t* srcRow = stripPremul.data() + static_cast<std::size_t>(sy) * cw * 4u;
            if (withPaper) {
                for (int x = 0; x < cw; ++x) {
                    rowOut[static_cast<std::size_t>(x) * 3u + 0u] = srcRow[static_cast<std::size_t>(x) * 4u + 0u];
                    rowOut[static_cast<std::size_t>(x) * 3u + 1u] = srcRow[static_cast<std::size_t>(x) * 4u + 1u];
                    rowOut[static_cast<std::size_t>(x) * 3u + 2u] = srcRow[static_cast<std::size_t>(x) * 4u + 2u];
                }
            } else {
                for (int x = 0; x < cw; ++x) {
                    formats::premulToStraight(
                        srcRow + static_cast<std::size_t>(x) * 4u,
                        rowOut.data() + static_cast<std::size_t>(x) * 4u);
                }
            }
            st = writer.writeRow(rowOut.data());
            if (!st.ok) {
                sink.close();
                std::remove(path);
                return formatErrorToEs(st.error);
            }
        }
    }

    st = writer.finish();
    const bool closed = sink.close();
    if (callbackErr != ES_OK) {
        std::remove(path);
        return callbackErr;
    }
    if (!st.ok) {
        std::remove(path);
        return formatErrorToEs(st.error);
    }
    if (!closed) {
        std::remove(path);
        return ES_ERR_IO;
    }
    return ES_OK;
}

int Engine::exportOraWithProvenance(const char* path, const es_provenance_export_params* params) {
    if (!docOpen_ || !tileStore_ || strokeActive_ || !deferredReplay_.empty()) {
        return ES_ERR_STATE;
    }
    if (path == nullptr || path[0] == '\0' || params == nullptr ||
        params->struct_size < sizeof(*params) || params->sign_fn == nullptr) {
        return ES_ERR_ARGUMENT;
    }
    if (!journal_.hasProvenanceChain()) {
        return ES_ERR_UNSUPPORTED;
    }
    if (backendReady()) {
        flushAndCollectReadbacks();
    }

    const int cw = static_cast<int>(cfg_.canvas_w);
    const int ch = static_cast<int>(cfg_.canvas_h);
    const bool withPaper = params->with_paper != 0;

    std::vector<std::unique_ptr<formats::TileSource>> sources;
    const std::vector<formats::OraLayerExport> oraLayers = buildOraLayers(sources);

    formats::FileByteSink sink(path);
    if (!sink.isOpen()) {
        return ES_ERR_IO;
    }
    formats::OraDocument doc;
    doc.canvasWidth = cw;
    doc.canvasHeight = ch;
    doc.paper.colorArgb = presentOptions_.paperColor;
    doc.paper.grainStrength = presentOptions_.paperGrain;
    doc.paper.grainId = importedPaperGrainId_;
    doc.paper.present = true;

    int callbackErr = ES_OK;
    formats::OraExportOptions opts;
    opts.paperInMergedImage = withPaper;
    opts.provenanceCallback = [&](const formats::OraProvenanceDigest& digest) -> std::string {
        es_provenance_manifest_params mp{};
        mp.struct_size = sizeof(mp);
        mp.engine_version = params->engine_version;
        mp.platform = params->platform;
        mp.with_paper = withPaper ? 1 : 0;
        mp.paper_texture_code = params->paper_texture_code;
        std::copy_n(digest.canonicalPixelsSha256.data(), 32u, mp.canonical_pixels_sha256);
        mp.phash_64 = digest.phash64;
        mp.dhash_64 = digest.dhash64;
        mp.artifact_format = "ora";
        mp.has_ora_entries = 1;
        std::copy_n(digest.oraEntriesSha256.data(), 32u, mp.ora_entries_sha256);
        mp.sealed_utc_epoch_s = params->sealed_utc_epoch_s;

        std::string manifest;
        callbackErr = prepareProvenanceManifest(&mp, manifest);
        if (callbackErr != ES_OK) {
            return {};
        }
        std::string envelope;
        callbackErr = invokeProvenanceSigner(manifest, *params, envelope);
        return callbackErr == ES_OK ? envelope : std::string{};
    };

    const formats::FormatStatus st = formats::exportOra(doc, oraLayers, sink, opts);
    const bool closed = sink.close();
    if (callbackErr != ES_OK) {
        std::remove(path);
        return callbackErr;
    }
    if (!st.ok) {
        std::remove(path);
        return formatErrorToEs(st.error);
    }
    if (!closed) {
        std::remove(path);
        return ES_ERR_IO;
    }
    return ES_OK;
}

} // namespace esquisse
