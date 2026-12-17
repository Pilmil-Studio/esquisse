#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

#include "tiles/TileConstants.hpp"

namespace esquisse::formats {

/// Dimension maximale acceptée pour toute image importée ou exportée.
inline constexpr std::uint32_t kMaxImageDimension = 16384u;

/// Couleur papier chaude par défaut (#F7F4EE, 0xRRGGBB).
inline constexpr std::uint32_t kDefaultPaperRgb = 0xF7F4EEu;

/// Modes de fusion d'échange (OpenRaster / PSD), évolution 19 §3.4.
/// Les valeurs sont celles des constantes ES_BLEND_* du contrat C.
/// Le moteur fait la correspondance de son côté.
enum class FileBlendMode {
    Normal = 0,
    Multiply = 1,
    Screen = 2,
    Overlay = 3,
    Darken = 4,
    Lighten = 5,
    ColorDodge = 6,
    Add = 7,
    SoftLight = 8,
    Hue = 9,
    Color = 10,
    ColorBurn = 11,
    HardLight = 12,
    Difference = 13,
    Exclusion = 14,
    Saturation = 15,
    Luminosity = 16,
    PassThrough = 32  ///< « Transmettre » : groupes seulement.
};

/// Codes d'erreur des codecs de fichiers.
enum class FormatError {
    Ok = 0,
    InvalidArgument,
    IoError,
    Corrupted,
    Unsupported,
    MemoryLimit,
    LimitExceeded
};

/// Résultat d'une opération d'import ou d'export, avec avertissements non bloquants éventuels.
struct FormatStatus {
    bool ok = true;
    FormatError error = FormatError::Ok;
    std::string message;
    std::vector<std::string> warnings;

    static FormatStatus success() { return FormatStatus{}; }

    static FormatStatus fail(FormatError err, std::string msg) {
        FormatStatus s;
        s.ok = false;
        s.error = err;
        s.message = std::move(msg);
        return s;
    }

    void addWarning(std::string w) { warnings.push_back(std::move(w)); }
};

/// Source d'image par tuiles 256×256 RGBA8 prémultipliées.
class TileSource {
public:
    virtual ~TileSource() = default;
    virtual int width() const = 0;
    virtual int height() const = 0;
    /// Remplit `rgbaPremul256x256` (kTileBytes octets). Retourne false uniquement en cas d'erreur.
    virtual bool readTile(int tx, int ty, std::uint8_t* rgbaPremul256x256) = 0;
};

/// Destination d'image par tuiles 256×256 RGBA8 prémultipliées.
class TileSink {
public:
    virtual ~TileSink() = default;
    virtual void writeTile(int tx, int ty, const std::uint8_t* rgbaPremul) = 0;
};

/// Masque de fusion 8 bits à exporter (255 = révélé, 0 = caché), en coordonnées de toile.
struct MaskExport {
    bool present = false;
    bool enabled = true;
    std::uint8_t defaultValue = 255;  ///< Valeur hors du rectangle.
    /// Union alignée sur les tuiles des tuiles de masque allouées ; rectangle nul = aucune tuile.
    int left = 0;
    int top = 0;
    int right = 0;
    int bottom = 0;
    /// Remplit la tuile de toile (tx, ty) : 256×256 octets. Appelée seulement pour les tuiles qui
    /// recoupent le rectangle. Retourne false uniquement en cas d'erreur.
    std::function<bool(int tx, int ty, std::uint8_t* gray256x256)> readTile;

    bool hasRect() const noexcept { return right > left && bottom > top; }
    bool valid() const noexcept { return !present || !hasRect() || static_cast<bool>(readTile); }
};

/// Destination des tuiles de masque 8 bits (256×256 octets, coordonnées de toile).
class MaskSink {
public:
    virtual ~MaskSink() = default;
    virtual void writeMaskTile(int tx, int ty, const std::uint8_t* gray256x256) = 0;
};

/// Copie la zone [x0, x0 + w) × [y0, y0 + h) de la toile dans `out` (w × h octets).
/// Hors du rectangle du masque : `defaultValue`. `scratch` sert de tampon de tuile.
inline bool readMaskRegion(const MaskExport& mask, int x0, int y0, int w, int h,
                           std::uint8_t* out, std::vector<std::uint8_t>& scratch) {
    std::memset(out, mask.defaultValue, static_cast<std::size_t>(w) * static_cast<std::size_t>(h));
    const int rx0 = std::max({x0, mask.left, 0});
    const int ry0 = std::max({y0, mask.top, 0});
    const int rx1 = std::min(x0 + w, mask.right);
    const int ry1 = std::min(y0 + h, mask.bottom);
    if (rx0 >= rx1 || ry0 >= ry1) {
        return true;
    }
    if (!mask.readTile) {
        return false;
    }
    constexpr int kSide = static_cast<int>(kTileWidth);
    scratch.resize(kTilePixels);
    for (int ty = ry0 / kSide; ty <= (ry1 - 1) / kSide; ++ty) {
        for (int tx = rx0 / kSide; tx <= (rx1 - 1) / kSide; ++tx) {
            if (!mask.readTile(tx, ty, scratch.data())) {
                return false;
            }
            const int cx0 = std::max(rx0, tx * kSide);
            const int cx1 = std::min(rx1, (tx + 1) * kSide);
            const int cy1 = std::min(ry1, (ty + 1) * kSide);
            for (int cy = std::max(ry0, ty * kSide); cy < cy1; ++cy) {
                std::memcpy(out + static_cast<std::size_t>(cy - y0) * static_cast<std::size_t>(w) +
                                static_cast<std::size_t>(cx0 - x0),
                            scratch.data() + static_cast<std::size_t>(cy - ty * kSide) * kTileWidth +
                                static_cast<std::size_t>(cx0 - tx * kSide),
                            static_cast<std::size_t>(cx1 - cx0));
            }
        }
    }
    return true;
}

/// Flux d'octets séquentiel en lecture.
class SequentialSource {
public:
    virtual ~SequentialSource() = default;
    /// Lit jusqu'à `size` octets. Retourne le nombre d'octets lus (< size en fin de flux ou erreur).
    virtual std::size_t read(void* dst, std::size_t size) = 0;
    virtual bool hasError() const { return false; }

    /// Lit exactement `size` octets, retourne false si fin de flux prématurée ou erreur.
    bool readExact(void* dst, std::size_t size) {
        auto* out = static_cast<std::uint8_t*>(dst);
        std::size_t done = 0;
        while (done < size) {
            const std::size_t n = read(out + done, size - done);
            if (n == 0) {
                return false;
            }
            done += n;
        }
        return !hasError();
    }
};

/// Flux d'octets en lecture avec positionnement aléatoire (requis pour ZIP et PSD).
class ByteSource : public SequentialSource {
public:
    virtual bool seek(std::uint64_t offset) = 0;
    virtual std::uint64_t tell() const = 0;
    virtual std::uint64_t size() const = 0;
};

/// Flux d'octets séquentiel en écriture.
class ByteSink {
public:
    virtual ~ByteSink() = default;
    virtual bool write(const void* data, std::size_t size) = 0;
};

/// Puits mémoire simple (pour tests et petits tampons).
class MemoryByteSink final : public ByteSink {
public:
    explicit MemoryByteSink(std::vector<std::uint8_t>* target = nullptr)
        : external_(target) {}

    bool write(const void* data, std::size_t size) override {
        if (size == 0) {
            return true;
        }
        if (!data) {
            return false;
        }
        auto& dst = external_ ? *external_ : owned_;
        const auto* p = static_cast<const std::uint8_t*>(data);
        dst.insert(dst.end(), p, p + size);
        return true;
    }

    const std::vector<std::uint8_t>& data() const { return external_ ? *external_ : owned_; }
    std::vector<std::uint8_t>& mutableData() { return external_ ? *external_ : owned_; }

private:
    std::vector<std::uint8_t> owned_;
    std::vector<std::uint8_t>* external_ = nullptr;
};

/// Source mémoire avec lecture et seek.
class MemoryByteSource final : public ByteSource {
public:
    MemoryByteSource(const void* data, std::size_t size)
        : data_(static_cast<const std::uint8_t*>(data)), size_(size) {}

    explicit MemoryByteSource(const std::vector<std::uint8_t>& buf)
        : data_(buf.data()), size_(buf.size()) {}

    std::size_t read(void* dst, std::size_t count) override {
        if (pos_ >= size_ || count == 0 || !dst || !data_) {
            return 0;
        }
        const std::size_t avail = static_cast<std::size_t>(size_ - pos_);
        const std::size_t n = std::min(count, avail);
        std::memcpy(dst, data_ + pos_, n);
        pos_ += n;
        return n;
    }

    bool seek(std::uint64_t offset) override {
        if (offset > size_) {
            return false;
        }
        pos_ = offset;
        return true;
    }

    std::uint64_t tell() const override { return pos_; }
    std::uint64_t size() const override { return size_; }

private:
    const std::uint8_t* data_ = nullptr;
    std::uint64_t size_ = 0;
    std::uint64_t pos_ = 0;
};

/// Puits fichier standard (FILE*).
class FileByteSink final : public ByteSink {
public:
    explicit FileByteSink(const std::string& path) {
        file_ = std::fopen(path.c_str(), "wb");
    }

    ~FileByteSink() override { close(); }

    FileByteSink(const FileByteSink&) = delete;
    FileByteSink& operator=(const FileByteSink&) = delete;

    bool isOpen() const { return file_ != nullptr; }

    bool write(const void* data, std::size_t size) override {
        if (!file_) {
            return false;
        }
        if (size == 0) {
            return true;
        }
        return std::fwrite(data, 1, size, file_) == size;
    }

    bool close() {
        if (!file_) {
            return true;
        }
        const bool ok = std::fclose(file_) == 0;
        file_ = nullptr;
        return ok;
    }

private:
    std::FILE* file_ = nullptr;
};

/// Source fichier standard (FILE*) avec seek 64 bits.
class FileByteSource final : public ByteSource {
public:
    explicit FileByteSource(const std::string& path) {
        file_ = std::fopen(path.c_str(), "rb");
        if (file_) {
            if (::fseeko(file_, 0, SEEK_END) == 0) {
                const off_t end = ::ftello(file_);
                if (end >= 0) {
                    size_ = static_cast<std::uint64_t>(end);
                } else {
                    error_ = true;
                }
                ::fseeko(file_, 0, SEEK_SET);
            } else {
                error_ = true;
            }
        } else {
            error_ = true;
        }
    }

    ~FileByteSource() override {
        if (file_) {
            std::fclose(file_);
            file_ = nullptr;
        }
    }

    FileByteSource(const FileByteSource&) = delete;
    FileByteSource& operator=(const FileByteSource&) = delete;

    bool isOpen() const { return file_ != nullptr && !error_; }
    bool hasError() const override { return error_; }

    std::size_t read(void* dst, std::size_t count) override {
        if (!file_ || error_ || count == 0 || !dst) {
            return 0;
        }
        const std::size_t n = std::fread(dst, 1, count, file_);
        pos_ += n;
        if (n < count && std::ferror(file_)) {
            error_ = true;
        }
        return n;
    }

    bool seek(std::uint64_t offset) override {
        if (!file_ || offset > size_) {
            return false;
        }
        if (::fseeko(file_, static_cast<off_t>(offset), SEEK_SET) != 0) {
            error_ = true;
            return false;
        }
        pos_ = offset;
        return true;
    }

    std::uint64_t tell() const override { return pos_; }
    std::uint64_t size() const override { return size_; }

private:
    std::FILE* file_ = nullptr;
    std::uint64_t size_ = 0;
    std::uint64_t pos_ = 0;
    bool error_ = false;
};

} // namespace esquisse::formats
