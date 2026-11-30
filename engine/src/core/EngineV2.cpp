#include "core/Engine.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <errno.h>
#include <memory>
#include <sys/stat.h>
#include <unistd.h>
#include <unordered_map>
#include <vector>

#include "doc/checkpointer.hpp"
#include "doc/posix_io.hpp"
#include "core/HistoryPreview.hpp"
#include "formats/FormatTypes.hpp"
#include "formats/JpegWriter.hpp"
#include "formats/OraCodec.hpp"
#include "formats/PngCodec.hpp"
#include "formats/Premul.hpp"
#include "formats/PsdReader.hpp"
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
    default: return BlendMode::Normal;
    }
}

formats::FileBlendMode toFileBlendMode(int mode) noexcept {
    switch (mode) {
    case ES_BLEND_MULTIPLY: return formats::FileBlendMode::Multiply;
    case ES_BLEND_SCREEN: return formats::FileBlendMode::Screen;
    case ES_BLEND_OVERLAY: return formats::FileBlendMode::Overlay;
    case ES_BLEND_DARKEN: return formats::FileBlendMode::Darken;
    case ES_BLEND_LIGHTEN: return formats::FileBlendMode::Lighten;
    default: return formats::FileBlendMode::Normal;
    }
}

int fromFileBlendMode(formats::FileBlendMode mode, const std::string& layerName,
                      std::vector<std::string>& warnings) {
    switch (mode) {
    case formats::FileBlendMode::Normal: return ES_BLEND_NORMAL;
    case formats::FileBlendMode::Multiply: return ES_BLEND_MULTIPLY;
    case formats::FileBlendMode::Screen: return ES_BLEND_SCREEN;
    case formats::FileBlendMode::Overlay: return ES_BLEND_OVERLAY;
    case formats::FileBlendMode::Darken: return ES_BLEND_DARKEN;
    case formats::FileBlendMode::Lighten: return ES_BLEND_LIGHTEN;
    default:
        warnings.push_back("Mode de fusion non pris en charge sur '" + layerName + "', repli sur Normal");
        return ES_BLEND_NORMAL;
    }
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

void compressTileForCheckpoint(const std::uint8_t* pixels, std::vector<std::uint8_t>& scratch,
                               std::vector<std::uint8_t>& outBlock) {
    const int maxCompressed = static_cast<int>(CompressedArena::kClassSizes[4]);
    const int compressedSize = LZ4_compress_default(
        reinterpret_cast<const char*>(pixels),
        reinterpret_cast<char*>(scratch.data()),
        static_cast<int>(kTileBytes),
        maxCompressed);
    if (compressedSize > 0) {
        outBlock.assign(scratch.data(), scratch.data() + compressedSize);
    } else {
        outBlock.assign(pixels, pixels + kTileBytes);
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
                return i + 1;
            }
        }
    }
    return records.size();
}

// --- TileSources et TileSinks pour les formats ---------------------------------------------------

class EngineLayerTileSource final : public formats::TileSource {
public:
    EngineLayerTileSource(int cw, int ch, TileStore& store, std::uint16_t lid,
                          bool clipped, bool baseVisible, std::uint16_t baseLid)
        : cw_(cw), ch_(ch), store_(store), lid_(lid),
          clipped_(clipped), baseVisible_(baseVisible), baseLid_(baseLid),
          clipScratch_(clipped ? kTileBytes : 0u) {}

    int width() const override { return cw_; }
    int height() const override { return ch_; }

    bool readTile(int tx, int ty, std::uint8_t* rgbaPremul256x256) override {
        if (clipped_ && !baseVisible_) {
            std::memset(rgbaPremul256x256, 0, kTileBytes);
            return true;
        }
        const TileKey key = makeTileKey(lid_, static_cast<std::uint16_t>(tx), static_cast<std::uint16_t>(ty));
        if (store_.state(key) == TileState::Empty) {
            std::memset(rgbaPremul256x256, 0, kTileBytes);
            return true;
        }
        if (clipped_) {
            const TileKey bKey = makeTileKey(baseLid_, static_cast<std::uint16_t>(tx), static_cast<std::uint16_t>(ty));
            if (store_.state(bKey) == TileState::Empty) {
                std::memset(rgbaPremul256x256, 0, kTileBytes);
                return true;
            }
            store_.read(key, rgbaPremul256x256);
            store_.read(bKey, clipScratch_.data());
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
        store_.read(key, rgbaPremul256x256);
        return true;
    }

private:
    int cw_ = 0;
    int ch_ = 0;
    TileStore& store_;
    std::uint16_t lid_ = 0;
    bool clipped_ = false;
    bool baseVisible_ = true;
    std::uint16_t baseLid_ = 0;
    std::vector<std::uint8_t> clipScratch_;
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
                                        std::vector<std::uint8_t>& clipTile) const {
    const int r0 = std::clamp(ly0, 0, kTileSize);
    const int r1 = std::clamp(ly1, r0, kTileSize);
    if (r0 >= r1) {
        return;
    }
    const std::size_t pStart = static_cast<std::size_t>(r0) * kTileWidth * 4u;
    const std::size_t pEnd = static_cast<std::size_t>(r1) * kTileWidth * 4u;

    if (withPaper) {
        const std::uint8_t pr = static_cast<std::uint8_t>((presentOptions_.paperColor >> 16) & 0xFFu);
        const std::uint8_t pg = static_cast<std::uint8_t>((presentOptions_.paperColor >> 8) & 0xFFu);
        const std::uint8_t pb = static_cast<std::uint8_t>(presentOptions_.paperColor & 0xFFu);
        for (std::size_t i = pStart; i < pEnd; i += 4u) {
            outPremul[i + 0u] = pr;
            outPremul[i + 1u] = pg;
            outPremul[i + 2u] = pb;
            outPremul[i + 3u] = 255u;
        }
    } else {
        std::memset(outPremul + pStart, 0, pEnd - pStart);
    }

    if (!tileStore_ || tx < 0 || ty < 0 || tx >= static_cast<int>(tilesX_) || ty >= static_cast<int>(tilesY_)) {
        return;
    }

    if (layerTile.size() < kTileBytes) {
        layerTile.resize(kTileBytes);
    }

    const std::uint16_t utx = static_cast<std::uint16_t>(tx);
    const std::uint16_t uty = static_cast<std::uint16_t>(ty);

    for (int i = 0; i < static_cast<int>(layers_.size()); ++i) {
        const LayerState& layer = layers_[static_cast<std::size_t>(i)];
        if (!layer.visible || layer.opacity <= 0.0f) {
            continue;
        }
        const std::uint8_t opByte = pixel_math::floatToByte(layer.opacity);
        if (opByte == 0u) {
            continue;
        }

        const TileKey key = makeTileKey(static_cast<std::uint16_t>(layer.id), utx, uty);
        if (tileStore_->state(key) == TileState::Empty) {
            continue;
        }

        const int baseIdx = findClipBaseIndex(i);
        const std::uint8_t* clipPtr = nullptr;
        if (baseIdx >= 0) {
            const LayerState& baseLayer = layers_[static_cast<std::size_t>(baseIdx)];
            if (!baseLayer.visible) {
                continue;
            }
            const TileKey bKey = makeTileKey(static_cast<std::uint16_t>(baseLayer.id), utx, uty);
            if (tileStore_->state(bKey) == TileState::Empty) {
                continue;
            }
            if (clipTile.size() < kTileBytes) {
                clipTile.resize(kTileBytes);
            }
            tileStore_->read(bKey, clipTile.data());
            clipPtr = clipTile.data();
        }

        tileStore_->read(key, layerTile.data());
        const BlendMode mode = toBlendModeLocal(layer.blend_mode);

        for (std::size_t p = pStart; p < pEnd; p += 4u) {
            std::uint8_t sr = layerTile[p + 0u];
            std::uint8_t sg = layerTile[p + 1u];
            std::uint8_t sb = layerTile[p + 2u];
            std::uint8_t sa = layerTile[p + 3u];
            if (clipPtr != nullptr) {
                const std::uint8_t baseA = clipPtr[p + 3u];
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
            pixel_math::blendMode(mode, outPremul + p, sr, sg, sb, sa);
        }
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

    for (int i = 0; i < static_cast<int>(layers_.size()); ++i) {
        const LayerState& layer = layers_[static_cast<std::size_t>(i)];
        if (!layer.visible || layer.opacity <= 0.0f) {
            continue;
        }
        const std::uint8_t opByte = pixel_math::floatToByte(layer.opacity);
        if (opByte == 0u) {
            continue;
        }
        const TileKey key = makeTileKey(static_cast<std::uint16_t>(layer.id), utx, uty);
        if (tileStore_->state(key) == TileState::Empty) {
            continue;
        }

        std::uint8_t baseA = 255u;
        const int baseIdx = findClipBaseIndex(i);
        if (baseIdx >= 0) {
            const LayerState& baseLayer = layers_[static_cast<std::size_t>(baseIdx)];
            if (!baseLayer.visible) {
                continue;
            }
            const TileKey bKey = makeTileKey(static_cast<std::uint16_t>(baseLayer.id), utx, uty);
            if (tileStore_->state(bKey) == TileState::Empty) {
                continue;
            }
            tileStore_->read(bKey, scratchTileB_.data());
            baseA = scratchTileB_[pxOff + 3u];
            if (baseA == 0u) {
                continue;
            }
        }

        tileStore_->read(key, scratchTileA_.data());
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
                        bool recordUndo, bool updateBackend, const SelectionDesc& sel) {
    const int layerIdx = findLayerIndex(layerId);
    if (layerIdx < 0) {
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

    const std::uint16_t refLid = static_cast<std::uint16_t>(layerId);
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

    for (int ty = 0; ty < tyCount; ++ty) {
        const int y0 = ty * kTileSize;
        const int y1 = std::min(ch, y0 + kTileSize);
        for (int tx = 0; tx < txCount; ++tx) {
            const TileBits* bits = outputMask->getTile(tx, ty);
            if (bits == nullptr) {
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
                    if (!bits->get(lx, ly)) {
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
                    if (alphaLock) {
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

    flushAndCollectReadbacks();

    FillPayload fp{};
    fp.layerId = activeLayerId_;
    fp.cx = cx;
    fp.cy = cy;
    fp.argb = argb;
    fp.tolerance = tolerance;
    fp.gapPx = gapPx;
    fp.referenceAll = referenceAll;
    fp.selection = selection_;   // peindre dans la sélection : v3 du FILL si une sélection existe

    std::uint64_t seq = 0;
    const int jrc = appendJournal(RecordType::FILL, encodeFill(fp), &seq);
    if (jrc != ES_OK) {
        return jrc;
    }

    const int rc = executeFill(activeLayerId_, cx, cy, argb, tolerance, gapPx, referenceAll, true, true, selection_);
    if (rc != ES_OK) {
        return rc;
    }
    lastCompletedSeq_ = seq;
    return ES_OK;
}

// --- Import d'image -----------------------------------------------------------------------------

int Engine::executeImportImage(const std::uint8_t* rgba, int w, int h, int mode,
                               std::uint32_t layerId, std::int32_t insertIndex, bool updateBackend) {
    if (rgba == nullptr || w <= 0 || h <= 0) {
        return ES_ERR_ARGUMENT;
    }
    if (insertIndex < 0 || insertIndex > static_cast<std::int32_t>(layers_.size())) {
        return ES_ERR_ARGUMENT;
    }
    if (layerId == 0 || layerId > 0xFFFFu || findLayerIndex(layerId) >= 0) {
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
    ls.order = insertIndex;
    ls.opacity = 1.0f;
    ls.blend_mode = ES_BLEND_NORMAL;
    ls.visible = true;
    ls.alpha_lock = false;
    ls.clip = false;
    layers_.insert(layers_.begin() + insertIndex, ls);
    renumberLayers();
    nextLayerId_ = std::max(nextLayerId_, layerId + 1u);

    const int cw = static_cast<int>(cfg_.canvas_w);
    const int ch = static_cast<int>(cfg_.canvas_h);
    const double scale = std::min(static_cast<double>(cw) / static_cast<double>(w),
                                  static_cast<double>(ch) / static_cast<double>(h));
    const int dstW = std::clamp(static_cast<int>(std::lround(static_cast<double>(w) * scale)), 1, cw);
    const int dstH = std::clamp(static_cast<int>(std::lround(static_cast<double>(h) * scale)), 1, ch);
    const int offX = (cw - dstW) / 2;
    const int offY = (ch - dstH) / 2;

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

    if (updateBackend && backendReady()) {
        syncBackendLayersAndComposites();
    }
    return ES_OK;
}

int Engine::replayImportRecord(const ImportPayload& imp) {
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

    return executeImportImage(rgba.data(), w, h, imp.mode, imp.layerId, imp.insertIndex, backendReady());
}

int Engine::importImage(const std::uint8_t* rgba, int w, int h, int mode) {
    if (!docOpen_ || !tileStore_ || strokeActive_ || transform_.active || !deferredReplay_.empty()) {
        return ES_ERR_STATE;
    }
    if (rgba == nullptr || w <= 0 || h <= 0 ||
        static_cast<std::uint32_t>(w) > formats::kMaxImageDimension ||
        static_cast<std::uint32_t>(h) > formats::kMaxImageDimension ||
        (mode != ES_IMPORT_NORMAL && mode != ES_IMPORT_EXTRACT_LINE)) {
        return ES_ERR_ARGUMENT;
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

    std::uint64_t writtenSeq = 0;
    const int jrc = appendJournal(RecordType::IMPORT, encodeImport(imp), &writtenSeq);
    if (jrc != ES_OK) {
        return jrc;
    }

    const int rc = executeImportImage(rgba, w, h, mode, newId, insertIndex, true);
    if (rc != ES_OK) {
        return rc;
    }
    lastCompletedSeq_ = writtenSeq;
    return static_cast<int>(newId);
}

// --- Fichiers (export ORA, PNG, JPG ; import ORA/PSD) ------------------------------------------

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

    std::vector<std::unique_ptr<EngineLayerTileSource>> sources;
    std::vector<formats::OraLayerExport> oraLayers;
    sources.reserve(layers_.size());
    oraLayers.reserve(layers_.size());

    for (int i = 0; i < static_cast<int>(layers_.size()); ++i) {
        const LayerState& layer = layers_[static_cast<std::size_t>(i)];
        const int baseIdx = findClipBaseIndex(i);
        const bool clipped = (baseIdx >= 0);
        const bool baseVisible = clipped ? layers_[static_cast<std::size_t>(baseIdx)].visible : true;
        const std::uint16_t baseLid = clipped
            ? static_cast<std::uint16_t>(layers_[static_cast<std::size_t>(baseIdx)].id)
            : 0u;

        auto src = std::make_unique<EngineLayerTileSource>(
            cw, ch, *tileStore_, static_cast<std::uint16_t>(layer.id),
            clipped, baseVisible, baseLid);

        formats::OraLayerExport entry;
        entry.name = layer.name.empty() ? ("Calque " + std::to_string(i + 1)) : layer.name;
        entry.source = src.get();
        entry.x = 0;
        entry.y = 0;
        entry.opacity = layer.opacity;
        entry.visible = layer.visible;
        entry.blendMode = toFileBlendMode(layer.blend_mode);

        sources.push_back(std::move(src));
        oraLayers.push_back(std::move(entry));
    }

    formats::FileByteSink sink(path);
    if (!sink.isOpen()) {
        return ES_ERR_IO;
    }
    const formats::FormatStatus st = formats::exportOra(cw, ch, oraLayers, sink);
    if (!st.ok) {
        return formatErrorToEs(st.error);
    }
    return sink.close() ? ES_OK : ES_ERR_IO;
}

int Engine::exportPng(const char* path, bool withPaper) {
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

    formats::FileByteSink sink(path);
    if (!sink.isOpen()) {
        return ES_ERR_IO;
    }

    formats::PngStreamWriter writer;
    formats::FormatStatus st = writer.begin(cw, ch, sink, !withPaper);
    if (!st.ok) {
        return formatErrorToEs(st.error);
    }

    // Bande de 32 lignes (512 Ko en 4096 de large) pour borner le pic mémoire < 4 Mo.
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
        composeStripRows(cy0, rows, false, stripPremul.data(), compTile, layerTile, clipTile);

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

    class DocReceiver final : public formats::OraLayerReceiver, public formats::PsdLayerReceiver {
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
            store_ = std::make_unique<TileStore>(64u, 16u * 1024u * 1024u, nullptr);
        }

        formats::TileSink* beginLayer(const formats::OraLayerImport& meta) override {
            return addLayer(meta.name, meta.opacity, meta.visible, meta.blendMode);
        }

        void endLayer(const formats::OraLayerImport&, formats::TileSink*) override {
            finishCurrentLayer();
        }

        formats::TileSink* beginLayer(const formats::PsdLayerImport& meta) override {
            return addLayer(meta.name, meta.opacity, meta.visible, meta.blendMode);
        }

        void endLayer(const formats::PsdLayerImport&, formats::TileSink*) override {
            finishCurrentLayer();
        }

        int writeDocument() {
            if (dstW_ <= 0 || dstH_ <= 0 || !store_) {
                return ES_ERR_CORRUPTED;
            }
            if (layers_.empty()) {
                layers_.push_back(LayerState{1u, 0, 1.0f, ES_BLEND_NORMAL, true, false, false, ""});
            }

            // Prépare un répertoire propre pour le nouveau document.
            ::unlink(detail::joinPath(dir_, kStateFileName).c_str());
            ::unlink(detail::joinPath(dir_, "tiles.pack").c_str());
            ::unlink(detail::joinPath(dir_, "undo.pack").c_str());
            ::unlink(detail::joinPath(dir_, "journal.bin").c_str());

            {
                TilePack tp;
                if (tp.open(detail::joinPath(dir_, "tiles.pack")) != DocStatus::Ok) return ES_ERR_IO;
                tp.close();
                TilePack up;
                if (up.open(detail::joinPath(dir_, "undo.pack")) != DocStatus::Ok) return ES_ERR_IO;
                up.close();
                JournalWriter jw;
                if (jw.open(detail::joinPath(dir_, "journal.bin")) != DocStatus::Ok) return ES_ERR_IO;
                jw.close();
            }

            std::sort(dirtyKeys_.begin(), dirtyKeys_.end());
            dirtyKeys_.erase(std::unique(dirtyKeys_.begin(), dirtyKeys_.end()), dirtyKeys_.end());

            std::vector<DirtyTile> dirtyTiles;
            dirtyTiles.reserve(dirtyKeys_.size());
            std::vector<std::uint8_t> tileBuf(kTileBytes);
            for (const TileKey key : dirtyKeys_) {
                if (store_->state(key) == TileState::Empty) {
                    continue;
                }
                store_->read(key, tileBuf.data());
                DirtyTile dt;
                dt.key = key;
                compressTileForCheckpoint(tileBuf.data(), compressScratch_, dt.block);
                dirtyTiles.push_back(std::move(dt));
            }

            DocState base;
            base.canvas_width = static_cast<std::uint32_t>(dstW_);
            base.canvas_height = static_cast<std::uint32_t>(dstH_);
            base.layers = layers_;
            base.pack_filename = "tiles.pack";

            DocState committed;
            const DocStatus st = Checkpointer::run(dir_, base, 0, dirtyTiles, committed);
            return (st == DocStatus::Ok) ? ES_OK : ES_ERR_IO;
        }

        const std::vector<std::string>& warnings() const noexcept { return warnings_; }

    private:
        formats::TileSink* addLayer(const std::string& name, float opacity, bool visible,
                                    formats::FileBlendMode blend) {
            if (!store_ || nextLayerId_ > 0xFFFFu) {
                return nullptr;
            }
            const std::uint32_t lid = nextLayerId_++;
            LayerState ls;
            ls.id = lid;
            ls.order = static_cast<std::int32_t>(layers_.size());
            ls.opacity = std::clamp(opacity, 0.0f, 1.0f);
            ls.blend_mode = fromFileBlendMode(blend, name, warnings_);
            ls.visible = visible;
            ls.alpha_lock = false;
            ls.clip = false;
            ls.name = name;
            layers_.push_back(std::move(ls));

            curSink_ = std::make_unique<StoreLayerTileSink>(
                srcW_, srcH_, dstW_, dstH_, *store_, static_cast<std::uint16_t>(lid), dirtyKeys_);
            return curSink_.get();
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
        std::vector<LayerState> layers_;
        std::vector<TileKey> dirtyKeys_;
        std::vector<std::string> warnings_;
        std::unique_ptr<TileStore> store_;
        std::unique_ptr<StoreLayerTileSink> curSink_;
        std::vector<std::uint8_t> compressScratch_;
    } receiver(destDir, canvasMaxSide);

    formats::FormatStatus st = isOra ? formats::importOra(src, receiver)
                                     : formats::importPsd(src, receiver);
    if (!st.ok) {
        return formatErrorToEs(st.error);
    }

    const int writeRc = receiver.writeDocument();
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
                const int cStart = tx * kTileSize;
                const int cEnd = std::min(cw, cStart + kTileSize);
                const std::uint64_t tComp0 = (outComposeNs != nullptr) ? steadyNowNs() : 0u;
                composeTileRowsWithScratch(tx, ty, rStart - ty * kTileSize, rEnd - ty * kTileSize,
                                           compTile.data(), true, layerTile, clipTile);
                if (outComposeNs != nullptr) {
                    composeSumNs += (steadyNowNs() - tComp0);
                }

                for (int cy = rStart; cy < rEnd; ++cy) {
                    const int dstY = static_cast<int>(
                        (static_cast<std::uint64_t>(cy) * static_cast<std::uint64_t>(scaledH)) /
                        static_cast<std::uint64_t>(ch));
                    if (dstY < y0 || dstY >= y0 + h) {
                        continue;
                    }
                    const int ly = cy - ty * kTileSize;
                    const int localDstY = dstY - y0;
                    for (int cx = cStart; cx < cEnd; ++cx) {
                        const int dstX = static_cast<int>(
                            (static_cast<std::uint64_t>(cx) * static_cast<std::uint64_t>(scaledW)) /
                            static_cast<std::uint64_t>(cw));
                        const int lx = cx - cStart;
                        const std::size_t pxIdx =
                            (static_cast<std::size_t>(ly) * kTileSize + static_cast<std::size_t>(lx)) * 4u;
                        const std::size_t accIdx =
                            (static_cast<std::size_t>(localDstY) * static_cast<std::size_t>(scaledW) +
                             static_cast<std::size_t>(dstX)) * 5u;
                        acc[accIdx + 0u] += compTile[pxIdx + 0u];
                        acc[accIdx + 1u] += compTile[pxIdx + 1u];
                        acc[accIdx + 2u] += compTile[pxIdx + 2u];
                        acc[accIdx + 3u] += compTile[pxIdx + 3u];
                        acc[accIdx + 4u] += 1u;
                    }
                }
            }
        }
    }

    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < scaledW; ++x) {
            const std::size_t idx =
                static_cast<std::size_t>(y) * static_cast<std::size_t>(scaledW) + static_cast<std::size_t>(x);
            const std::size_t accIdx = idx * 5u;
            const std::uint64_t cnt = acc[accIdx + 4u];
            std::uint8_t* dst = outRgba + idx * 4u;
            if (cnt == 0u) {
                std::memset(dst, 0, 4u);
            } else {
                const std::uint8_t premul[4] = {
                    static_cast<std::uint8_t>(std::min<std::uint64_t>(255u, (acc[accIdx + 0u] + cnt / 2u) / cnt)),
                    static_cast<std::uint8_t>(std::min<std::uint64_t>(255u, (acc[accIdx + 1u] + cnt / 2u) / cnt)),
                    static_cast<std::uint8_t>(std::min<std::uint64_t>(255u, (acc[accIdx + 2u] + cnt / 2u) / cnt)),
                    static_cast<std::uint8_t>(std::min<std::uint64_t>(255u, (acc[accIdx + 3u] + cnt / 2u) / cnt))
                };
                formats::premulToStraight(premul, dst);
            }
        }
    }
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
                   prefix[i].type == RecordType::SELECTION_TO_LAYER) {
            inStroke = false;
        }
    }
    if (inStroke) {
        cleanEnd = strokeStartIdx;
    }
    prefix.resize(cleanEnd);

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
    }

    CpuRenderBackend tempBackend;
    Engine tempEngine(cfg_, &tempBackend);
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
    tempEngine.assetSourceDir_ = docDir_;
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

int Engine::timelapseOpen(int maxSide, int strokesPerFrame) {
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

    int rc = tl->engine->glInit();
    if (rc != ES_OK) {
        return rc;
    }
    rc = tl->engine->openDocument(tl->tempDir.path.c_str());
    if (rc != ES_OK) {
        return rc;
    }
    tl->engine->setPresentOptions(presentOptions_.paperColor, presentOptions_.paperGrain,
                                  presentOptions_.grayscale, static_cast<int>(presentOptions_.grid),
                                  presentOptions_.gridSpacing, presentOptions_.gridColor);

    tl->records = std::move(jr.records);
    tl->totalSteps = countJournalSteps(tl->records);
    tl->completedSteps = 0;
    tl->cursor = 0;
    tl->maxSide = maxSide;
    tl->strokesPerFrame = strokesPerFrame;
    tl->finished = false;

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
                   rType == RecordType::SELECTION_ERASE || rType == RecordType::SELECTION_TO_LAYER) {
            tl.allTilesDirty = true;
        }
        if (stepCompleted) {
            ++tl.completedSteps;
            const bool isInterval = (tl.completedSteps % tl.strokesPerFrame) == 0;
            const bool isFinal = (tl.completedSteps >= tl.totalSteps);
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

} // namespace esquisse
