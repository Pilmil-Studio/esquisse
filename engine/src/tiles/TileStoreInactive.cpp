#include "tiles/TileStore.hpp"

namespace esquisse {

std::size_t TileStore::compressInactive(std::uint16_t activeLayer, std::size_t maxTiles) {
    std::size_t done = 0;
    for (std::uint32_t cur = hotLru_.head; cur != kInvalidIndex && done < maxTiles;) {
        const std::uint32_t next = entries_[cur].lruNext;
        const TileEntry& e = entries_[cur];
        const auto layer = static_cast<std::uint16_t>(e.key >> 32);
        if (layer != activeLayer && e.pinCount == 0 && !e.gpuPending) {
            demoteHotEntryToWarm(cur);
            ++done;
        }
        cur = next;
    }
    if (done != 0) {
        evictWarmToBudget();
        pool_.releaseEmptyChunks();
        publishMemoryStats();
    }
    return done;
}

} // namespace esquisse
