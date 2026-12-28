#include "tiles/TileStore.hpp"

#include <algorithm>
#include <cassert>
#include <cstring>

#include "tiles/TileConstants.hpp"

namespace esquisse {

namespace {

std::size_t nextPow2(std::size_t v) noexcept {
    std::size_t p = 1;
    while (p < v) {
        p <<= 1;
    }
    return p;
}

enum class PixelKind : std::uint8_t {
    Empty,
    Uniform,
    Mixed
};

PixelKind classifyPixels(const std::uint8_t* pixels, std::uint32_t& outColor) noexcept {
    std::uint32_t first = 0;
    std::memcpy(&first, pixels, sizeof(first));
    for (std::size_t i = 1; i < kTilePixels; ++i) {
        std::uint32_t px = 0;
        std::memcpy(&px, pixels + i * 4, sizeof(px));
        if (px != first) {
            return PixelKind::Mixed;
        }
    }
    outColor = first;
    return first == 0 ? PixelKind::Empty : PixelKind::Uniform;
}

// Tuile de masque 8 bits : uniforme si tous les octets sont égaux (la valeur 0 comprise).
bool classifyMaskBytes(const std::uint8_t* pixels, std::uint32_t& outValue) noexcept {
    const std::uint8_t first = pixels[0];
    std::uint64_t pattern = 0;
    std::memset(&pattern, first, sizeof(pattern));
    static_assert(kMaskTileBytes % sizeof(std::uint64_t) == 0, "tuile de masque multiple de 8 octets");
    for (std::size_t i = 0; i < kMaskTileBytes; i += sizeof(std::uint64_t)) {
        std::uint64_t word = 0;
        std::memcpy(&word, pixels + i, sizeof(word));
        if (word != pattern) {
            return false;
        }
    }
    outValue = first;
    return true;
}

void fillUniformPixels(std::uint8_t* out, std::uint32_t color) noexcept {
    for (std::size_t i = 0; i < kTilePixels; ++i) {
        std::memcpy(out + i * 4, &color, sizeof(color));
    }
}

void fillUniformTile(TileKey key, std::uint8_t* out, std::uint32_t value) noexcept {
    if (tileBytes(key) == kMaskTileBytes) {
        std::memset(out, static_cast<int>(value & 0xFFu), kMaskTileBytes);
    } else {
        fillUniformPixels(out, value);
    }
}

} // namespace

TileStore::TileStore(std::size_t poolMaxSlots,
                     std::size_t arenaBudgetBytes,
                     ColdStorage* coldStorage)
    : pool_(poolMaxSlots),
      arena_(arenaBudgetBytes),
      coldStorage_(coldStorage) {
    // Pré-réservation pour éviter les allocations lors d'écritures HOT sans éviction.
    const std::size_t initialEntries = std::max<std::size_t>(poolMaxSlots * 4, 256);
    const std::size_t initialBuckets = nextPow2(initialEntries * 2);
    entries_.reserve(initialEntries);
    freeEntries_.reserve(initialEntries);
    buckets_.assign(initialBuckets, kInvalidIndex);

    atomicCounters_.poolTotal.store(pool_.capacity(), std::memory_order_relaxed);
    publishMemoryStats();
}

TileState TileStore::effectiveState(const TileEntry& e) noexcept {
    return e.gpuPending ? TileState::GpuPending : e.backingState;
}

std::size_t TileStore::hashKey(TileKey key) noexcept {
    // Mix SplitMix64 pour une distribution uniforme des clés (calque, tx, ty).
    std::uint64_t x = key;
    x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
    x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
    x = x ^ (x >> 31);
    return static_cast<std::size_t>(x);
}

std::uint32_t TileStore::findEntry(TileKey key) const noexcept {
    const std::size_t mask = buckets_.size() - 1;
    std::uint32_t idx = buckets_[hashKey(key) & mask];
    while (idx != kInvalidIndex) {
        if (entries_[idx].key == key) {
            return idx;
        }
        idx = entries_[idx].nextInBucket;
    }
    return kInvalidIndex;
}

std::uint32_t TileStore::createEntry(TileKey key) {
    if ((entryCount_ + 1) * 4 > buckets_.size() * 3) {
        rehash(buckets_.size() * 2);
    }

    std::uint32_t idx = kInvalidIndex;
    if (!freeEntries_.empty()) {
        idx = freeEntries_.back();
        freeEntries_.pop_back();
        entries_[idx] = TileEntry{};
    } else {
        idx = static_cast<std::uint32_t>(entries_.size());
        entries_.emplace_back();
    }

    TileEntry& e = entries_[idx];
    e.key = key;
    e.active = true;

    const std::size_t bucket = hashKey(key) & (buckets_.size() - 1);
    e.nextInBucket = buckets_[bucket];
    buckets_[bucket] = idx;
    ++entryCount_;

    adjustStateCount(effectiveState(e), +1);
    return idx;
}

void TileStore::destroyEntry(std::uint32_t idx) noexcept {
    TileEntry& e = entries_[idx];
    assert(e.active);
    assert(e.backingState == TileState::Empty);
    assert(e.lruPrev == kInvalidIndex && e.lruNext == kInvalidIndex);

    adjustStateCount(effectiveState(e), -1);

    const std::size_t bucket = hashKey(e.key) & (buckets_.size() - 1);
    std::uint32_t cur = buckets_[bucket];
    std::uint32_t prev = kInvalidIndex;
    while (cur != kInvalidIndex) {
        if (cur == idx) {
            if (prev == kInvalidIndex) {
                buckets_[bucket] = e.nextInBucket;
            } else {
                entries_[prev].nextInBucket = e.nextInBucket;
            }
            break;
        }
        prev = cur;
        cur = entries_[cur].nextInBucket;
    }

    e.nextInBucket = kInvalidIndex;
    e.active = false;
    freeEntries_.push_back(idx);
    --entryCount_;
}

void TileStore::rehash(std::size_t newBucketCount) {
    buckets_.assign(newBucketCount, kInvalidIndex);
    const std::size_t mask = newBucketCount - 1;
    for (std::uint32_t i = 0; i < static_cast<std::uint32_t>(entries_.size()); ++i) {
        TileEntry& e = entries_[i];
        if (!e.active) {
            continue;
        }
        const std::size_t bucket = hashKey(e.key) & mask;
        e.nextInBucket = buckets_[bucket];
        buckets_[bucket] = i;
    }
}

void TileStore::pushBackLru(LruList& list, std::uint32_t idx) noexcept {
    TileEntry& e = entries_[idx];
    e.lruPrev = list.tail;
    e.lruNext = kInvalidIndex;
    if (list.tail != kInvalidIndex) {
        entries_[list.tail].lruNext = idx;
    } else {
        list.head = idx;
    }
    list.tail = idx;
}

void TileStore::removeLru(LruList& list, std::uint32_t idx) noexcept {
    TileEntry& e = entries_[idx];
    if (e.lruPrev != kInvalidIndex) {
        entries_[e.lruPrev].lruNext = e.lruNext;
    } else {
        list.head = e.lruNext;
    }
    if (e.lruNext != kInvalidIndex) {
        entries_[e.lruNext].lruPrev = e.lruPrev;
    } else {
        list.tail = e.lruPrev;
    }
    e.lruPrev = kInvalidIndex;
    e.lruNext = kInvalidIndex;
}

void TileStore::touchLru(LruList& list, std::uint32_t idx) noexcept {
    if (list.tail == idx) {
        return;
    }
    removeLru(list, idx);
    pushBackLru(list, idx);
}

void TileStore::adjustStateCount(TileState s, std::ptrdiff_t delta) noexcept {
    const std::size_t index = static_cast<std::size_t>(s);
    assert(delta >= 0 || stateCounts_[index] >= static_cast<std::size_t>(-delta));
    stateCounts_[index] = static_cast<std::size_t>(
        static_cast<std::ptrdiff_t>(stateCounts_[index]) + delta);
    atomicCounters_.byState[index].store(stateCounts_[index], std::memory_order_relaxed);
}

void TileStore::publishMemoryStats() noexcept {
    atomicCounters_.poolUsed.store(pool_.used(), std::memory_order_relaxed);
    atomicCounters_.hotBytes.store(pool_.tileBytesInUse(), std::memory_order_relaxed);
    atomicCounters_.poolReservedBytes.store(pool_.reservedBytes(), std::memory_order_relaxed);
    atomicCounters_.arenaBytes.store(arena_.usedBytes(), std::memory_order_relaxed);
}

void TileStore::releaseBacking(std::uint32_t idx) noexcept {
    TileEntry& e = entries_[idx];
    const TileState oldEff = effectiveState(e);

    switch (e.backingState) {
    case TileState::Empty:
        break;
    case TileState::Uniform:
        e.uniformColor = 0;
        break;
    case TileState::Hot:
        removeLru(hotLru_, idx);
        pool_.release(e.hotSlot, tileBytes(e.key));
        e.hotSlot = nullptr;
        break;
    case TileState::Warm:
        removeLru(warmLru_, idx);
        arena_.release(e.warmBlock);
        break;
    case TileState::Cold:
        e.coldHandle = 0;
        break;
    case TileState::GpuPending:
        assert(false && "backingState ne peut jamais être GpuPending");
        break;
    }

    e.backingState = TileState::Empty;
    const TileState newEff = effectiveState(e);
    if (oldEff != newEff) {
        adjustStateCount(oldEff, -1);
        adjustStateCount(newEff, +1);
    }
}

std::uint8_t* TileStore::acquireHotSlot(std::size_t bytes) {
    std::uint8_t* slot = pool_.acquire(bytes);
    // Une tuile de 256 Ko peut exiger de libérer plusieurs tuiles de 64 Ko ; avec une seule taille, un tour suffit.
    while (slot == nullptr && evictOneHotToWarm()) {
        slot = pool_.acquire(bytes);
    }
    return slot;
}

void TileStore::erase(TileKey key) {
    const std::uint32_t idx = findEntry(key);
    if (idx == kInvalidIndex) {
        return;
    }
    releaseBacking(idx);
    TileEntry& e = entries_[idx];
    if (e.pinCount == 0 && !e.gpuPending) {
        destroyEntry(idx);
    }
    publishMemoryStats();
}

bool TileStore::shareSnapshot(TileKey source, TileKey destination) {
    if (source == destination || tileBytes(source) != tileBytes(destination)) {
        return false;
    }
    const auto src = findEntry(source);
    auto dst = findEntry(destination);
    if (dst != kInvalidIndex && entries_[dst].gpuPending) return false;
    if (src == kInvalidIndex) {
        erase(destination);
        return true;
    }
    if (entries_[src].gpuPending || entries_[src].pinCount != 0) return false;

    const auto backing = entries_[src].backingState;
    if (backing == TileState::Empty) {
        erase(destination);
        return true;
    }
    if (backing != TileState::Uniform && (coldStorage_ == nullptr || !coldStorage_->keepsOldHandles())) {
        return false;
    }
    if (backing == TileState::Hot || backing == TileState::Warm) {
        if (backing == TileState::Hot) demoteHotEntryToWarm(src);
        if (!demoteWarmEntryToCold(src)) {
            publishMemoryStats();
            return false;
        }
    }

    const TileState state = entries_[src].backingState;
    const auto color = entries_[src].uniformColor;
    const auto handle = entries_[src].coldHandle;
    if (dst == kInvalidIndex) dst = createEntry(destination);
    else releaseBacking(dst);

    auto& entry = entries_[dst];
    const auto before = effectiveState(entry);
    entry.backingState = state;
    entry.uniformColor = color;
    entry.coldHandle = handle;
    const auto after = effectiveState(entry);
    if (before != after) {
        adjustStateCount(before, -1);
        adjustStateCount(after, +1);
    }
    publishMemoryStats();
    return true;
}

void TileStore::write(TileKey key, const std::uint8_t* pixels) {
    assert(pixels != nullptr);

    const std::size_t bytes = tileBytes(key);
    std::uint32_t uniformColor = 0;
    PixelKind kind = PixelKind::Mixed;
    if (bytes == kMaskTileBytes) {
        // Masque 8 bits : l'octet 0 est une valeur (caché), pas une absence ; jamais Empty.
        kind = classifyMaskBytes(pixels, uniformColor) ? PixelKind::Uniform : PixelKind::Mixed;
    } else {
        kind = classifyPixels(pixels, uniformColor);
    }
    std::uint32_t idx = findEntry(key);

    if (kind == PixelKind::Empty) {
        erase(key);
        return;
    }

    if (kind == PixelKind::Uniform) {
        if (idx == kInvalidIndex) {
            idx = createEntry(key);
        } else {
            releaseBacking(idx);
        }
        TileEntry& e = entries_[idx];
        const TileState oldEff = effectiveState(e);
        e.backingState = TileState::Uniform;
        e.uniformColor = uniformColor;
        const TileState newEff = effectiveState(e);
        if (oldEff != newEff) {
            adjustStateCount(oldEff, -1);
            adjustStateCount(newEff, +1);
        }
        publishMemoryStats();
        return;
    }

    // Tuile mixte : réutiliser directement l'emplacement HOT si déjà HOT.
    if (idx != kInvalidIndex && entries_[idx].backingState == TileState::Hot) {
        std::memcpy(entries_[idx].hotSlot, pixels, bytes);
        touchLru(hotLru_, idx);
        return;
    }

    if (idx != kInvalidIndex) {
        releaseBacking(idx);
    }

    std::uint8_t* slot = acquireHotSlot(bytes);

    if (idx == kInvalidIndex) {
        idx = createEntry(key);
    }

    TileEntry& e = entries_[idx];
    const TileState oldEff = effectiveState(e);

    if (slot != nullptr) {
        std::memcpy(slot, pixels, bytes);
        e.hotSlot = slot;
        e.backingState = TileState::Hot;
        pushBackLru(hotLru_, idx);
    } else {
        // Repli si le pool est saturé de tuiles épinglées ou GPU_PENDING : stockage WARM.
        e.warmBlock = arena_.store(pixels, bytes);
        e.backingState = TileState::Warm;
        pushBackLru(warmLru_, idx);
    }

    const TileState newEff = effectiveState(e);
    if (oldEff != newEff) {
        adjustStateCount(oldEff, -1);
        adjustStateCount(newEff, +1);
    }

    if (slot == nullptr) {
        evictWarmToBudget();
    }
    publishMemoryStats();
}

bool TileStore::read(TileKey key, std::uint8_t* out) {
    assert(out != nullptr);
    const std::size_t bytes = tileBytes(key);
    const std::uint32_t idx = findEntry(key);
    if (idx == kInvalidIndex) {
        std::memset(out, 0, bytes);
        return true;
    }

    TileEntry& e = entries_[idx];
    switch (e.backingState) {
    case TileState::Empty:
        std::memset(out, 0, bytes);
        return true;
    case TileState::Uniform:
        fillUniformTile(key, out, e.uniformColor);
        return true;
    case TileState::Hot:
        std::memcpy(out, e.hotSlot, bytes);
        touchLru(hotLru_, idx);
        return true;
    case TileState::Warm: {
        const bool ok = arena_.read(e.warmBlock, out);
        touchLru(warmLru_, idx);
        return ok;
    }
    case TileState::Cold:
        if (coldStorage_ == nullptr) {
            return false;
        }
        if (!coldStorage_->get(e.coldHandle, coldReadScratch_)) {
            return false;
        }
        return CompressedArena::decompressPayload(coldReadScratch_, out, bytes);
    case TileState::GpuPending:
        assert(false);
        return false;
    }
    return false;
}

TileStore::SnapshotSource TileStore::snapshotSource(TileKey key,
                                                    std::uint32_t& uniformColor,
                                                    const std::uint8_t*& hotPixels,
                                                    std::vector<std::uint8_t>& payload) {
    hotPixels = nullptr;
    payload.clear();
    const std::uint32_t idx = findEntry(key);
    if (idx == kInvalidIndex) {
        return SnapshotSource::Empty;
    }
    TileEntry& e = entries_[idx];
    switch (e.backingState) {
    case TileState::Empty:
        return SnapshotSource::Empty;
    case TileState::Uniform:
        uniformColor = e.uniformColor;
        return SnapshotSource::Uniform;
    case TileState::Hot:
        hotPixels = e.hotSlot;
        touchLru(hotLru_, idx);
        return SnapshotSource::HotPixels;
    case TileState::Warm:
        arena_.exportPayload(e.warmBlock, payload);
        touchLru(warmLru_, idx);
        break;
    case TileState::Cold:
        if (coldStorage_ == nullptr || !coldStorage_->get(e.coldHandle, payload)) {
            payload.clear();
            return SnapshotSource::Failed;
        }
        break;
    case TileState::GpuPending:
        return SnapshotSource::Failed;
    }
    // Même contrôle que decompressPayload : brut de tileBytes(key), ou bloc LZ4 (au plus 128 Ko pour une tuile
    // RGBA ; une tuile de masque n'est compressée que si le bloc est plus petit qu'elle).
    const std::size_t bytes = tileBytes(key);
    const std::size_t maxBlock = bytes == kTileBytes ? CompressedArena::kClassSizes[4] : bytes;
    if (payload.size() == bytes || (!payload.empty() && payload.size() <= maxBlock)) {
        return SnapshotSource::Payload;
    }
    payload.clear();
    return SnapshotSource::Failed;
}

void TileStore::markGpuPending(TileKey key) {
    std::uint32_t idx = findEntry(key);
    if (idx == kInvalidIndex) {
        idx = createEntry(key);
    }
    TileEntry& e = entries_[idx];
    if (e.gpuPending) {
        return;
    }
    const TileState oldEff = effectiveState(e);
    e.gpuPending = true;
    const TileState newEff = effectiveState(e);
    if (oldEff != newEff) {
        adjustStateCount(oldEff, -1);
        adjustStateCount(newEff, +1);
    }
}

void TileStore::clearGpuPending(TileKey key) {
    const std::uint32_t idx = findEntry(key);
    if (idx == kInvalidIndex) {
        return;
    }
    TileEntry& e = entries_[idx];
    if (!e.gpuPending) {
        return;
    }
    const TileState oldEff = effectiveState(e);
    e.gpuPending = false;
    const TileState newEff = effectiveState(e);
    if (oldEff != newEff) {
        adjustStateCount(oldEff, -1);
        adjustStateCount(newEff, +1);
    }
    if (e.backingState == TileState::Empty && e.pinCount == 0) {
        destroyEntry(idx);
    }
}

void TileStore::pin(TileKey key) {
    std::uint32_t idx = findEntry(key);
    if (idx == kInvalidIndex) {
        idx = createEntry(key);
    }
    ++entries_[idx].pinCount;
}

void TileStore::unpin(TileKey key) {
    const std::uint32_t idx = findEntry(key);
    if (idx == kInvalidIndex) {
        return;
    }
    TileEntry& e = entries_[idx];
    if (e.pinCount > 0) {
        --e.pinCount;
    }
    if (e.backingState == TileState::Empty && e.pinCount == 0 && !e.gpuPending) {
        destroyEntry(idx);
    }
}

void TileStore::demoteHotEntryToWarm(std::uint32_t idx) {
    TileEntry& e = entries_[idx];
    assert(e.backingState == TileState::Hot);

    const TileState oldEff = effectiveState(e);
    removeLru(hotLru_, idx);
    const std::size_t bytes = tileBytes(e.key);
    ArenaBlock block = arena_.store(e.hotSlot, bytes);
    pool_.release(e.hotSlot, bytes);
    e.hotSlot = nullptr;
    e.warmBlock = std::move(block);
    e.backingState = TileState::Warm;
    pushBackLru(warmLru_, idx);

    const TileState newEff = effectiveState(e);
    if (oldEff != newEff) {
        adjustStateCount(oldEff, -1);
        adjustStateCount(newEff, +1);
    }
}

bool TileStore::demoteWarmEntryToCold(std::uint32_t idx) {
    if (coldStorage_ == nullptr) {
        return false;
    }
    TileEntry& e = entries_[idx];
    assert(e.backingState == TileState::Warm);

    const TileState oldEff = effectiveState(e);
    arena_.exportPayload(e.warmBlock, coldWriteScratch_);
    const ColdHandle handle = coldStorage_->put(e.key, coldWriteScratch_);
    removeLru(warmLru_, idx);
    arena_.release(e.warmBlock);
    e.coldHandle = handle;
    e.backingState = TileState::Cold;

    const TileState newEff = effectiveState(e);
    if (oldEff != newEff) {
        adjustStateCount(oldEff, -1);
        adjustStateCount(newEff, +1);
    }
    return true;
}

bool TileStore::evictOneHotToWarm() {
    std::uint32_t cur = hotLru_.head;
    while (cur != kInvalidIndex) {
        const TileEntry& e = entries_[cur];
        if (e.pinCount == 0 && !e.gpuPending) {
            demoteHotEntryToWarm(cur);
            evictWarmToBudget();
            publishMemoryStats();
            return true;
        }
        cur = e.lruNext;
    }
    return false;
}

bool TileStore::evictOneWarmToCold() {
    if (coldStorage_ == nullptr) {
        return false;
    }
    std::uint32_t cur = warmLru_.head;
    while (cur != kInvalidIndex) {
        const TileEntry& e = entries_[cur];
        if (e.pinCount == 0 && !e.gpuPending) {
            const bool ok = demoteWarmEntryToCold(cur);
            publishMemoryStats();
            return ok;
        }
        cur = e.lruNext;
    }
    return false;
}

void TileStore::evictWarmToBudget() {
    while (arena_.usedBytes() > arena_.budgetBytes()) {
        if (!evictOneWarmToCold()) {
            break;
        }
    }
}

void TileStore::trim(int level) {
    if (level <= 0) {
        return;
    }

    if (level >= 1) {
        std::uint32_t cur = hotLru_.head;
        while (cur != kInvalidIndex) {
            const std::uint32_t next = entries_[cur].lruNext;
            const TileEntry& e = entries_[cur];
            if (e.pinCount == 0 && !e.gpuPending) {
                demoteHotEntryToWarm(cur);
            }
            cur = next;
        }
        evictWarmToBudget();
    }

    if (level >= 2 && coldStorage_ != nullptr) {
        std::uint32_t cur = warmLru_.head;
        while (cur != kInvalidIndex) {
            const std::uint32_t next = entries_[cur].lruNext;
            const TileEntry& e = entries_[cur];
            if (e.pinCount == 0 && !e.gpuPending) {
                demoteWarmEntryToCold(cur);
            }
            cur = next;
        }
        // Sans cela, les tampons des tuiles parties sur disque resteraient réservés.
        arena_.releaseFreeBuffers();
    }

    publishMemoryStats();
}

std::size_t TileStore::releaseMemory() {
    trim(2);
    const std::size_t freed = pool_.releaseEmptyChunks();
    publishMemoryStats();
    return freed;
}

TileState TileStore::state(TileKey key) const noexcept {
    const std::uint32_t idx = findEntry(key);
    if (idx == kInvalidIndex) {
        return TileState::Empty;
    }
    return effectiveState(entries_[idx]);
}

TileStoreStats TileStore::stats() const noexcept {
    TileStoreStats out;
    out.poolUsed = atomicCounters_.poolUsed.load(std::memory_order_relaxed);
    out.hotBytes = atomicCounters_.hotBytes.load(std::memory_order_relaxed);
    out.poolReservedBytes = atomicCounters_.poolReservedBytes.load(std::memory_order_relaxed);
    out.poolTotal = atomicCounters_.poolTotal.load(std::memory_order_relaxed);
    out.poolBudgetBytes = out.poolTotal * kTileBytes;
    out.arenaBytes = atomicCounters_.arenaBytes.load(std::memory_order_relaxed);
    out.tilesEmpty = atomicCounters_.byState[static_cast<std::size_t>(TileState::Empty)].load(std::memory_order_relaxed);
    out.tilesUniform = atomicCounters_.byState[static_cast<std::size_t>(TileState::Uniform)].load(std::memory_order_relaxed);
    out.tilesHot = atomicCounters_.byState[static_cast<std::size_t>(TileState::Hot)].load(std::memory_order_relaxed);
    out.tilesWarm = atomicCounters_.byState[static_cast<std::size_t>(TileState::Warm)].load(std::memory_order_relaxed);
    out.tilesCold = atomicCounters_.byState[static_cast<std::size_t>(TileState::Cold)].load(std::memory_order_relaxed);
    out.tilesGpuPending = atomicCounters_.byState[static_cast<std::size_t>(TileState::GpuPending)].load(std::memory_order_relaxed);
    return out;
}

} // namespace esquisse
