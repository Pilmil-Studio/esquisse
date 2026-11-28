#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace esquisse::detail {

/// Écrit exactement `size` octets sur `fd` (gère EINTR et écritures partielles).
bool writeAll(int fd, const void* data, std::size_t size);

/// Lit jusqu'à `size` octets depuis `fd` (gère EINTR et lectures partielles).
/// Renvoie false sur erreur E/S ; `bytes_read` contient le nombre d'octets lus.
bool readUpTo(int fd, void* data, std::size_t size, std::size_t& bytes_read);

/// Lit exactement `size` octets à la position `offset` via pread (gère EINTR).
bool preadExact(int fd, void* data, std::size_t size, std::uint64_t offset);

/// Récupère la taille actuelle du fichier associé à `fd`.
bool fileSizeFd(int fd, std::uint64_t& out_size);

/// Appelle fsync sur un descripteur (gère EINTR).
bool fsyncFd(int fd);

/// Appelle fdatasync sur un descripteur (gère EINTR).
bool fdatasyncFd(int fd);

/// Synchronise les entrées du répertoire `dir_path` sur disque.
bool fsyncDir(const std::string& dir_path);

/// Joint proprement un chemin de répertoire et un nom de fichier.
std::string joinPath(const std::string& dir, const std::string& name);

// --- Encodage petit-boutiste ---

void encodeU32Le(std::uint8_t* dst, std::uint32_t v);
void encodeU64Le(std::uint8_t* dst, std::uint64_t v);

std::uint32_t decodeU32Le(const std::uint8_t* src);
std::uint64_t decodeU64Le(const std::uint8_t* src);

void appendU8(std::vector<std::uint8_t>& buf, std::uint8_t v);
void appendU32Le(std::vector<std::uint8_t>& buf, std::uint32_t v);
void appendU64Le(std::vector<std::uint8_t>& buf, std::uint64_t v);
void appendF32Le(std::vector<std::uint8_t>& buf, float v);

class ByteCursor {
public:
    ByteCursor(const std::uint8_t* data, std::size_t size)
        : data_(data), size_(size), pos_(0) {}

    std::size_t remaining() const { return size_ - pos_; }
    std::size_t position() const { return pos_; }

    bool readU8(std::uint8_t& out);
    bool readU32Le(std::uint32_t& out);
    bool readU64Le(std::uint64_t& out);
    bool readF32Le(float& out);
    bool readBytes(void* dst, std::size_t len);

private:
    const std::uint8_t* data_;
    std::size_t size_;
    std::size_t pos_;
};

} // namespace esquisse::detail
