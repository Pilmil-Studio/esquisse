#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "tiles/ColdStorage.hpp"
#include "tiles/CompressedArena.hpp"
#include "tiles/TilePool.hpp"

namespace esquisse {

// États possibles d'une tuile dans le magasin.
enum class TileState : std::uint8_t {
    Empty = 0,
    Uniform,
    Hot,
    Warm,
    Cold,
    GpuPending
};

// Instantané des compteurs mémoire du magasin de tuiles.
struct TileStoreStats {
    std::size_t poolUsed = 0;
    std::size_t poolTotal = 0;
    std::size_t arenaBytes = 0;
    std::size_t tilesEmpty = 0;
    std::size_t tilesUniform = 0;
    std::size_t tilesHot = 0;
    std::size_t tilesWarm = 0;
    std::size_t tilesCold = 0;
    std::size_t tilesGpuPending = 0;
};

// Magasin de tuiles à trois niveaux (HOT -> WARM -> COLD), mono-thread (thread GL),
// à l'exception de stats() qui peut être appelé depuis n'importe quel thread.
class TileStore {
public:
    TileStore(std::size_t poolMaxSlots,
              std::size_t arenaBudgetBytes,
              ColdStorage* coldStorage = nullptr);

    TileStore(const TileStore&) = delete;
    TileStore& operator=(const TileStore&) = delete;
    TileStore(TileStore&&) = delete;
    TileStore& operator=(TileStore&&) = delete;

    // Écrit une tuile de kTileBytes octets (RGBA8 prémultiplié).
    void write(TileKey key, const std::uint8_t* pixels);

    // Lit une tuile dans out (kTileBytes octets), quel que soit son état.
    bool read(TileKey key, std::uint8_t* out);

    // Source d'un instantané d'historique, lue sans décompresser ni recompresser.
    enum class SnapshotSource : std::uint8_t {
        Empty,      // tuile absente ou vide
        Uniform,    // uniformColor rempli
        HotPixels,  // hotPixels pointe sur la tuile en clair (valable jusqu'au prochain appel non const)
        Payload,    // payload : kTileBytes octets bruts, ou bloc LZ4 brut (même format que l'arène)
        Failed      // lecture impossible (COLD illisible...) : l'appelant repasse par read()
    };

    // Décrit le stockage d'une tuile pour l'historique. Les tuiles HOT ne sont jamais vides ni uniformes
    // (write() les range autrement) ; WARM et COLD rendent leur bloc tel quel.
    SnapshotSource snapshotSource(TileKey key,
                                  std::uint32_t& uniformColor,
                                  const std::uint8_t*& hotPixels,
                                  std::vector<std::uint8_t>& payload);

    void markGpuPending(TileKey key);
    void clearGpuPending(TileKey key);

    void pin(TileKey key);
    void unpin(TileKey key);

    // level 1 : HOT non épinglées/non GPU_PENDING -> WARM.
    // level 2 : en plus, WARM non épinglées/non GPU_PENDING -> COLD.
    void trim(int level);

    // Passage en arrière-plan : trim(2) puis libération des blocs de 4 Mo vides du pool.
    // Renvoie le nombre d'octets rendus au système par le pool.
    std::size_t releaseMemory();

    TileState state(TileKey key) const noexcept;

    // Lecture sans verrou des compteurs atomiques (appelable depuis tout thread).
    TileStoreStats stats() const noexcept;

    // Mémoire réellement réservée par l'arène, tampons libres compris (thread GL).
    std::size_t arenaBackingBytes() const noexcept { return arena_.backingBytes(); }

    // Nombre de blocs de 4 Mo actuellement alloués par le pool (thread GL).
    std::size_t poolChunkCount() const noexcept { return pool_.chunkCount(); }

private:
    static constexpr std::uint32_t kInvalidIndex = 0xFFFFFFFFu;

    struct TileEntry {
        TileKey key = 0;
        std::uint32_t nextInBucket = kInvalidIndex;
        std::uint32_t lruPrev = kInvalidIndex;
        std::uint32_t lruNext = kInvalidIndex;
        TileState backingState = TileState::Empty;
        std::uint32_t uniformColor = 0;
        std::uint8_t* hotSlot = nullptr;
        ArenaBlock warmBlock{};
        ColdHandle coldHandle = 0;
        std::uint32_t pinCount = 0;
        bool gpuPending = false;
        bool active = false;
    };

    struct LruList {
        std::uint32_t head = kInvalidIndex; // LRU (plus ancien)
        std::uint32_t tail = kInvalidIndex; // MRU (plus récent)
    };

    struct AtomicCounters {
        std::atomic<std::size_t> poolUsed{0};
        std::atomic<std::size_t> poolTotal{0};
        std::atomic<std::size_t> arenaBytes{0};
        std::array<std::atomic<std::size_t>, 6> byState{};
    };

    static TileState effectiveState(const TileEntry& e) noexcept;
    static std::size_t hashKey(TileKey key) noexcept;

    std::uint32_t findEntry(TileKey key) const noexcept;
    std::uint32_t createEntry(TileKey key);
    void destroyEntry(std::uint32_t idx) noexcept;
    void rehash(std::size_t newBucketCount);

    void pushBackLru(LruList& list, std::uint32_t idx) noexcept;
    void removeLru(LruList& list, std::uint32_t idx) noexcept;
    void touchLru(LruList& list, std::uint32_t idx) noexcept;

    void releaseBacking(std::uint32_t idx) noexcept;
    void demoteHotEntryToWarm(std::uint32_t idx);
    bool demoteWarmEntryToCold(std::uint32_t idx);
    bool evictOneHotToWarm();
    bool evictOneWarmToCold();
    void evictWarmToBudget();

    void adjustStateCount(TileState s, std::ptrdiff_t delta) noexcept;
    void publishMemoryStats() noexcept;

    TilePool pool_;
    CompressedArena arena_;
    ColdStorage* coldStorage_ = nullptr;

    std::vector<TileEntry> entries_;
    std::vector<std::uint32_t> freeEntries_;
    std::vector<std::uint32_t> buckets_;
    std::size_t entryCount_ = 0;

    LruList hotLru_{};
    LruList warmLru_{};

    std::vector<std::uint8_t> coldWriteScratch_;
    std::vector<std::uint8_t> coldReadScratch_;

    std::array<std::size_t, 6> stateCounts_{};
    AtomicCounters atomicCounters_{};
};

} // namespace esquisse
