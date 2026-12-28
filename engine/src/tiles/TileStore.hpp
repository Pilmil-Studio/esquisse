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
    std::size_t poolUsed = 0;          // emplacements de 256 Ko réservés (un emplacement découpé en masques compte pour un)
    std::size_t poolTotal = 0;         // budget HOT, en emplacements de 256 Ko
    std::size_t hotBytes = 0;          // octets de tuiles HOT (256 Ko par tuile RGBA, 64 Ko par tuile de masque)
    std::size_t poolReservedBytes = 0; // octets réservés dans le pool (poolUsed * 256 Ko)
    std::size_t poolBudgetBytes = 0;   // budget HOT en octets (poolTotal * 256 Ko)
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
//
// Deux tailles de tuile, selon la clé (tileBytes(key)) : 256 Ko (RGBA8, plan du calque et plan de masque hérité)
// et 64 Ko (plan de masque 8 bits, kLayerMask8Plane). Le budget HOT est un seul budget en octets partagé.
// Une tuile de masque 8 bits uniforme (tous les octets égaux, y compris 0) reste à l'état Uniform : l'octet
// répété est stocké dans uniformColor ; elle n'est jamais Empty, car 0 y est une valeur (caché), pas une absence.
// Pour retirer une tuile quelle que soit sa taille, utiliser erase().
class TileStore {
public:
    TileStore(std::size_t poolMaxSlots,
              std::size_t arenaBudgetBytes,
              ColdStorage* coldStorage = nullptr);

    TileStore(const TileStore&) = delete;
    TileStore& operator=(const TileStore&) = delete;
    TileStore(TileStore&&) = delete;
    TileStore& operator=(TileStore&&) = delete;

    // Écrit une tuile de tileBytes(key) octets (RGBA8 prémultiplié, ou 8 bits pour le plan de masque 8 bits).
    // Une tuile RGBA entièrement nulle retire la tuile ; une tuile de masque 8 bits nulle reste une tuile Uniform(0).
    void write(TileKey key, const std::uint8_t* pixels);

    // Retire la tuile (tout état, toute taille). Sans effet si elle est absente ; une tuile épinglée ou
    // GPU_PENDING garde son entrée mais plus de contenu.
    void erase(TileKey key);

    // Lit une tuile dans out (tileBytes(key) octets), quel que soit son état ; zéros si absente.
    bool read(TileKey key, std::uint8_t* out);

    // Partage le bloc froid immuable d'une tuile. Les écritures suivantes divergent.
    // Les deux clés doivent désigner le même format de pixels.
    bool shareSnapshot(TileKey source, TileKey destination);

    // Source d'un instantané d'historique, lue sans décompresser ni recompresser.
    enum class SnapshotSource : std::uint8_t {
        Empty,      // tuile absente ou vide
        Uniform,    // uniformColor rempli (pixel RGBA, ou octet répété d'une tuile de masque 8 bits)
        HotPixels,  // hotPixels pointe sur la tuile en clair, tileBytes(key) octets (valable jusqu'au prochain appel non const)
        Payload,    // payload : tileBytes(key) octets bruts, ou bloc LZ4 brut (même format que l'arène)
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

    // Passe en WARM (LZ4) jusqu'à maxTiles tuiles HOT d'autres calques que activeLayer, les plus anciennes d'abord,
    // puis rend les blocs du pool devenus vides. Renvoie le nombre de tuiles compressées.
    std::size_t compressInactive(std::uint16_t activeLayer, std::size_t maxTiles);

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
        std::atomic<std::size_t> hotBytes{0};
        std::atomic<std::size_t> poolReservedBytes{0};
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

    std::uint8_t* acquireHotSlot(std::size_t bytes);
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
