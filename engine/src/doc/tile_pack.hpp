#pragma once

#include "doc/doc_types.hpp"
#include "tiles/ColdStorage.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace esquisse {

/// Stockage froid sur fichier (`tiles.pack`, `undo.pack`) au format :
/// `[clé:u64][longueur:u32][crc32:u32][bloc]`, petit-boutiste, en ajout seul.
/// ATTENTION : non thread-safe ; ne doit être utilisé que depuis le thread IO (`IoWorker`).
class TilePack final : public ColdStorage {
public:
    TilePack() = default;
    ~TilePack() override;

    TilePack(const TilePack&) = delete;
    TilePack& operator=(const TilePack&) = delete;

    /// Ouvre ou crée le fichier pack. Positionne la fin d'écriture à la taille actuelle.
    DocStatus open(const std::string& path);
    DocStatus openReadOnly(const std::string& path);
    void close();
    bool isOpen() const { return fd_ >= 0; }

    bool keepsOldHandles() const noexcept override { return true; }

    /// Ajoute un bloc en fin de fichier et renvoie sa position (handle).
    /// Lève `std::runtime_error` en cas d'erreur d'E/S ou d'argument invalide.
    ColdHandle put(TileKey key, const std::vector<std::uint8_t>& block) override;

    /// Relit le bloc à la position `handle` et vérifie le CRC32.
    bool get(ColdHandle handle, std::vector<std::uint8_t>& out) override;

    /// Relit la clé et le bloc à la position `handle` et vérifie le CRC32.
    bool getWithKey(ColdHandle handle, TileKey& key_out, std::vector<std::uint8_t>& out);

    /// Relit uniquement la taille du bloc (sans le charger) si l'en-tête tient dans le fichier.
    bool readEntrySize(ColdHandle handle, std::uint32_t& block_len_out) const;

    /// Force l'écriture sur disque via `fsync`.
    DocStatus flush();

    std::uint64_t fileSize() const { return write_offset_; }
    const std::string& path() const { return path_; }

    static constexpr std::uint64_t kHeaderSize = 16; // clé(8) + longueur(4) + crc32(4)

private:
    int fd_ = -1;
    std::uint64_t write_offset_ = 0;
    bool read_only_ = false;
    std::string path_;
};

} // namespace esquisse
