#pragma once

#include "doc/doc_types.hpp"
#include "doc/io_worker.hpp"
#include "doc/tile_pack.hpp"
#include "tiles/ColdStorage.hpp"

#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace esquisse {

/// Stockage froid asynchrone sur fichier (`tiles.pack`), compatible octet par octet
/// avec `TilePack` (`[clé:u64][longueur:u32][crc32:u32][bloc]`).
///
/// L'appelant (thread GL) réserve immédiatement la position en fin de fichier lors de
/// `put()` et récupère le handle sans attendre l'écriture disque, qui est confiée à un
/// `IoWorker` via `pwrite`. `get()` sert les blocs encore en attente depuis la mémoire
/// et relit les autres via `pread` avec vérification CRC32.
class AsyncTilePack final : public ColdStorage {
public:
    AsyncTilePack();
    explicit AsyncTilePack(IoWorker& worker);
    ~AsyncTilePack() override;

    AsyncTilePack(const AsyncTilePack&) = delete;
    AsyncTilePack& operator=(const AsyncTilePack&) = delete;

    /// Ouvre ou crée le fichier pack. Positionne la fin d'écriture à la taille actuelle.
    DocStatus open(const std::string& path);

    /// Attend la fin des écritures en file puis ferme le descripteur de fichier.
    void close();

    bool isOpen() const;

    bool keepsOldHandles() const noexcept override { return true; }

    /// Réserve immédiatement la position en fin de fichier, confie l'écriture à `IoWorker`
    /// et renvoie le handle sans attendre. Lève `std::runtime_error` si fermé ou invalide.
    ColdHandle put(TileKey key, const std::vector<std::uint8_t>& block) override;

    /// Relit le bloc depuis la file d'attente s'il n'est pas encore écrit, sinon depuis
    /// le disque (`pread`) avec vérification du CRC32.
    bool get(ColdHandle handle, std::vector<std::uint8_t>& out) override;

    /// Variante retournant aussi la clé stockée dans l'en-tête.
    bool getWithKey(ColdHandle handle, TileKey& key_out, std::vector<std::uint8_t>& out);

    /// Attend la fin de toutes les écritures en file puis exécute `fsync`.
    DocStatus flush();

    std::uint64_t fileSize() const { return write_offset_; }
    const std::string& path() const { return path_; }
    std::size_t pendingCount() const;

    static constexpr std::uint64_t kHeaderSize = TilePack::kHeaderSize;

private:
    struct PendingEntry {
        TileKey key = 0;
        std::vector<std::uint8_t> block;
    };

    void writeEntry(ColdHandle handle, const PendingEntry& entry);
    void waitPendingWritesLocked(std::unique_lock<std::mutex>& lock);

    std::unique_ptr<IoWorker> owned_worker_;
    IoWorker* worker_ = nullptr;

    int fd_ = -1;
    std::uint64_t write_offset_ = 0;
    std::string path_;

    mutable std::mutex mutex_;
    std::condition_variable cv_;
    std::unordered_map<ColdHandle, std::shared_ptr<const PendingEntry>> pending_;
    std::size_t pending_ops_ = 0;
    std::uint64_t disk_end_offset_ = 0;
    bool io_error_ = false;
};

} // namespace esquisse
