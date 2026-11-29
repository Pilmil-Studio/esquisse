#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "tiles/TileConstants.hpp"

namespace esquisse::formats {

/// Dimension maximale acceptée pour toute image importée ou exportée.
inline constexpr std::uint32_t kMaxImageDimension = 16384u;

/// Couleur papier chaude par défaut (#F7F4EE, 0xRRGGBB).
inline constexpr std::uint32_t kDefaultPaperRgb = 0xF7F4EEu;

/// Modes de fusion d'échange (OpenRaster / PSD).
/// Le moteur n'en exécute qu'un sous-ensemble à l'écran ; la correspondance se fait côté moteur.
enum class FileBlendMode {
    Normal = 0,
    Multiply,
    Screen,
    Overlay,
    Darken,
    Lighten,
    ColorDodge,
    ColorBurn,
    HardLight,
    SoftLight,
    Difference,
    Exclusion,
    Hue,
    Saturation,
    Color,
    Luminosity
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
