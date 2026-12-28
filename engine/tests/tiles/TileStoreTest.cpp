#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <map>
#include <new>
#include <random>
#include <thread>
#include <vector>

#include <gtest/gtest.h>

#include "../doc/test_temp_dir.hpp"
#include "doc/tile_pack.hpp"
#include "lz4/lz4.h"
#include "tiles/ColdStorage.hpp"
#include "tiles/CompressedArena.hpp"
#include "tiles/InMemoryColdStorage.hpp"
#include "tiles/TileConstants.hpp"
#include "tiles/TilePool.hpp"
#include "tiles/TileStore.hpp"

namespace {

std::atomic<bool> g_trackAllocs{false};
std::atomic<std::size_t> g_allocCount{0};

struct AllocScope {
    AllocScope() noexcept {
        g_allocCount.store(0, std::memory_order_relaxed);
        g_trackAllocs.store(true, std::memory_order_release);
    }
    ~AllocScope() noexcept {
        g_trackAllocs.store(false, std::memory_order_release);
    }
    std::size_t count() const noexcept {
        return g_allocCount.load(std::memory_order_acquire);
    }
};

} // namespace

void* operator new(std::size_t size) {
    if (g_trackAllocs.load(std::memory_order_relaxed)) {
        g_allocCount.fetch_add(1, std::memory_order_relaxed);
    }
    if (size == 0) {
        size = 1;
    }
    void* ptr = std::malloc(size);
    if (ptr == nullptr) {
        throw std::bad_alloc();
    }
    return ptr;
}

void operator delete(void* ptr) noexcept {
    std::free(ptr);
}

void operator delete(void* ptr, std::size_t) noexcept {
    std::free(ptr);
}

void* operator new[](std::size_t size) {
    return ::operator new(size);
}

void operator delete[](void* ptr) noexcept {
    std::free(ptr);
}

void operator delete[](void* ptr, std::size_t) noexcept {
    std::free(ptr);
}

namespace esquisse {
namespace {

std::vector<std::uint8_t> makeEmptyTile() {
    return std::vector<std::uint8_t>(kTileBytes, 0);
}

std::vector<std::uint8_t> makeUniformTile(std::uint8_t r,
                                          std::uint8_t g,
                                          std::uint8_t b,
                                          std::uint8_t a) {
    std::vector<std::uint8_t> buf(kTileBytes);
    for (std::size_t i = 0; i < kTilePixels; ++i) {
        buf[i * 4 + 0] = r;
        buf[i * 4 + 1] = g;
        buf[i * 4 + 2] = b;
        buf[i * 4 + 3] = a;
    }
    return buf;
}

std::vector<std::uint8_t> makeNoiseTile(std::uint32_t seed) {
    std::mt19937 rng(seed);
    std::vector<std::uint8_t> buf(kTileBytes);
    for (std::size_t i = 0; i < kTileBytes; i += 4) {
        const std::uint32_t v = rng();
        std::memcpy(buf.data() + i, &v, 4);
    }
    return buf;
}

void drawThickSegment(std::vector<std::uint8_t>& buf,
                      int x0,
                      int y0,
                      int x1,
                      int y1,
                      int radius,
                      std::uint8_t r,
                      std::uint8_t g,
                      std::uint8_t b,
                      std::uint8_t a) {
    const int steps = std::max(std::abs(x1 - x0), std::abs(y1 - y0)) * 2 + 1;
    for (int s = 0; s <= steps; ++s) {
        const int cx = x0 + (x1 - x0) * s / steps;
        const int cy = y0 + (y1 - y0) * s / steps;
        for (int dy = -radius; dy <= radius; ++dy) {
            for (int dx = -radius; dx <= radius; ++dx) {
                if (dx * dx + dy * dy > radius * radius) {
                    continue;
                }
                const int px = cx + dx;
                const int py = cy + dy;
                if (px < 0 || px >= static_cast<int>(kTileWidth) ||
                    py < 0 || py >= static_cast<int>(kTileHeight)) {
                    continue;
                }
                const std::size_t off =
                    (static_cast<std::size_t>(py) * kTileWidth + static_cast<std::size_t>(px)) * 4;
                buf[off + 0] = r;
                buf[off + 1] = g;
                buf[off + 2] = b;
                buf[off + 3] = a;
            }
        }
    }
}

std::vector<std::uint8_t> makeLineDrawingTile() {
    std::vector<std::uint8_t> buf(kTileBytes, 0);
    drawThickSegment(buf, 16, 24, 240, 220, 4, 20, 20, 25, 255);
    drawThickSegment(buf, 30, 210, 215, 35, 3, 180, 40, 30, 255);
    drawThickSegment(buf, 40, 128, 220, 128, 5, 10, 60, 120, 200);
    drawThickSegment(buf, 128, 20, 128, 236, 2, 0, 0, 0, 255);
    return buf;
}

TEST(TilePoolTest, PreallocatedChunksAndO1AcquireRelease) {
    TilePool pool(20);
    EXPECT_EQ(pool.capacity(), 20u);
    EXPECT_EQ(pool.chunkCount(), 2u); // 2 blocs de 4 Mo pour 20 emplacements
    EXPECT_EQ(pool.available(), 20u);
    EXPECT_EQ(pool.used(), 0u);

    std::vector<std::uint8_t*> slots;
    slots.reserve(20);

    std::size_t allocs = 0;
    {
        AllocScope scope;
        for (int i = 0; i < 20; ++i) {
            slots.push_back(pool.acquire());
        }
        EXPECT_EQ(pool.acquire(), nullptr);
        for (std::uint8_t* p : slots) {
            pool.release(p);
        }
        allocs = scope.count();
    }
    EXPECT_EQ(allocs, 0u);
    EXPECT_EQ(pool.available(), 20u);
    EXPECT_EQ(pool.used(), 0u);
}

TEST(CompressedArenaTest, CompressionClassesReuseAndRatios) {
    CompressedArena arena(1024 * 1024);

    const auto lineTile = makeLineDrawingTile();
    const auto noiseTile = makeNoiseTile(42);

    ArenaBlock lineBlk = arena.store(lineTile.data());
    EXPECT_TRUE(lineBlk.compressed);
    EXPECT_LT(lineBlk.dataSize, 128u * 1024u);

    ArenaBlock noiseBlk = arena.store(noiseTile.data());
    EXPECT_FALSE(noiseBlk.compressed);
    EXPECT_EQ(noiseBlk.sizeClass, 5u);
    EXPECT_EQ(noiseBlk.dataSize, kTileBytes);

    // Mesure informative pour le rapport (dessin au trait et bruit avec LZ4).
    std::vector<char> lz4Scratch(static_cast<std::size_t>(LZ4_compressBound(static_cast<int>(kTileBytes))));
    const int lineLz4 = LZ4_compress_default(
        reinterpret_cast<const char*>(lineTile.data()),
        lz4Scratch.data(),
        static_cast<int>(kTileBytes),
        static_cast<int>(lz4Scratch.size()));
    const int noiseLz4 = LZ4_compress_default(
        reinterpret_cast<const char*>(noiseTile.data()),
        lz4Scratch.data(),
        static_cast<int>(kTileBytes),
        static_cast<int>(lz4Scratch.size()));
    ASSERT_GT(lineLz4, 0);
    ASSERT_GT(noiseLz4, 0);
    std::cout << "[LZ4] trait=" << lineLz4 << "/" << kTileBytes
              << " octets (" << (100.0 * lineLz4 / kTileBytes) << "%), "
              << "bruit=" << noiseLz4 << "/" << kTileBytes
              << " octets (" << (100.0 * noiseLz4 / kTileBytes) << "%)\n";

    std::vector<std::uint8_t> out(kTileBytes);
    EXPECT_TRUE(arena.read(lineBlk, out.data()));
    EXPECT_EQ(out, lineTile);

    EXPECT_TRUE(arena.read(noiseBlk, out.data()));
    EXPECT_EQ(out, noiseTile);

    // Vérifier la réutilisation d'un bloc libéré de même classe.
    const std::uint8_t lineClass = lineBlk.sizeClass;
    arena.release(lineBlk);
    EXPECT_EQ(arena.freeListCount(lineClass), 1u);

    std::size_t reuseAllocs = 0;
    ArenaBlock reused;
    {
        AllocScope scope;
        reused = arena.store(lineTile.data());
        reuseAllocs = scope.count();
    }
    EXPECT_EQ(reuseAllocs, 0u);
    EXPECT_EQ(arena.freeListCount(lineClass), 0u);

    arena.release(reused);
    arena.release(noiseBlk);
    EXPECT_EQ(arena.usedBytes(), 0u);
}

TEST(TileStoreTest, SharesColdSnapshotAndRewritesIndependently) {
    esquisse::test::TempDir dir;
    TilePack cold;
    ASSERT_EQ(cold.open(dir.file("shared.pack")), DocStatus::Ok);
    TileStore store(4, 1024 * 1024, &cold);
    const auto source = makeTileKey(1, 0, 0);
    const auto copy = makeTileKey(2, 0, 0);
    const auto first = makeNoiseTile(41);
    const auto second = makeNoiseTile(52);
    store.write(source, first.data());
    ASSERT_TRUE(store.shareSnapshot(source, copy));
    EXPECT_EQ(store.state(source), TileState::Cold);
    EXPECT_EQ(store.state(copy), TileState::Cold);

    store.write(source, second.data());
    store.trim(2);
    std::vector<std::uint8_t> pixels(kTileBytes);
    ASSERT_TRUE(store.read(copy, pixels.data()));
    EXPECT_EQ(pixels, first);
    ASSERT_TRUE(store.read(source, pixels.data()));
    EXPECT_EQ(pixels, second);
}

TEST(TileStoreTest, ExactRoundTripAllTileKinds) {
    InMemoryColdStorage cold;
    TileStore store(8, 1024 * 1024, &cold);

    const TileKey kEmpty = makeTileKey(0, 0, 0);
    const TileKey kUniform = makeTileKey(0, 1, 0);
    const TileKey kNoise = makeTileKey(0, 2, 0);
    const TileKey kLine = makeTileKey(0, 3, 0);

    const auto empty = makeEmptyTile();
    const auto uniform = makeUniformTile(12, 34, 56, 200);
    const auto noise = makeNoiseTile(1337);
    const auto line = makeLineDrawingTile();

    store.write(kEmpty, empty.data());
    store.write(kUniform, uniform.data());
    store.write(kNoise, noise.data());
    store.write(kLine, line.data());

    EXPECT_EQ(store.state(kEmpty), TileState::Empty);
    EXPECT_EQ(store.state(kUniform), TileState::Uniform);
    EXPECT_EQ(store.state(kNoise), TileState::Hot);
    EXPECT_EQ(store.state(kLine), TileState::Hot);

    // EMPTY et UNIFORM ne consomment aucun emplacement du pool.
    const TileStoreStats st = store.stats();
    EXPECT_EQ(st.poolUsed, 2u);
    EXPECT_EQ(st.tilesHot, 2u);
    EXPECT_EQ(st.tilesUniform, 1u);
    EXPECT_EQ(st.tilesEmpty, 0u);

    std::vector<std::uint8_t> out(kTileBytes);
    ASSERT_TRUE(store.read(kEmpty, out.data()));
    EXPECT_EQ(out, empty);

    ASSERT_TRUE(store.read(kUniform, out.data()));
    EXPECT_EQ(out, uniform);

    ASSERT_TRUE(store.read(kNoise, out.data()));
    EXPECT_EQ(out, noise);

    ASSERT_TRUE(store.read(kLine, out.data()));
    EXPECT_EQ(out, line);
}

TEST(TileStoreTest, SnapshotSourceGivesStoredBlockWithoutRecompression) {
    InMemoryColdStorage cold;
    TileStore store(8, 1024 * 1024, &cold);

    const TileKey kAbsent = makeTileKey(0, 0, 0);
    const TileKey kUniform = makeTileKey(0, 1, 0);
    const TileKey kNoise = makeTileKey(0, 2, 0);   // incompressible : brut en WARM
    const TileKey kLine = makeTileKey(0, 3, 0);    // compressible : LZ4 en WARM
    const auto uniform = makeUniformTile(12, 34, 56, 200);
    const auto noise = makeNoiseTile(4242);
    const auto line = makeLineDrawingTile();
    store.write(kUniform, uniform.data());
    store.write(kNoise, noise.data());
    store.write(kLine, line.data());

    // Décode ce que snapshotSource rend et le compare à read().
    auto check = [&](TileKey key, const char* label, TileStore::SnapshotSource& src) {
        std::uint32_t color = 0;
        const std::uint8_t* hot = nullptr;
        std::vector<std::uint8_t> payload;
        src = store.snapshotSource(key, color, hot, payload);
        std::vector<std::uint8_t> decoded(kTileBytes, 0);
        switch (src) {
        case TileStore::SnapshotSource::Empty:
            break;
        case TileStore::SnapshotSource::Uniform:
            for (std::size_t p = 0; p < kTilePixels; ++p) {
                std::memcpy(decoded.data() + p * 4u, &color, 4);
            }
            break;
        case TileStore::SnapshotSource::HotPixels:
            ASSERT_NE(hot, nullptr) << label;
            std::memcpy(decoded.data(), hot, kTileBytes);
            break;
        case TileStore::SnapshotSource::Payload:
            if (payload.size() == kTileBytes) {
                decoded = payload;
            } else {
                ASSERT_EQ(LZ4_decompress_safe(reinterpret_cast<const char*>(payload.data()),
                                              reinterpret_cast<char*>(decoded.data()),
                                              static_cast<int>(payload.size()), static_cast<int>(kTileBytes)),
                          static_cast<int>(kTileBytes)) << label;
            }
            break;
        case TileStore::SnapshotSource::Failed:
            FAIL() << label << " : lecture impossible";
        }
        std::vector<std::uint8_t> expected(kTileBytes, 0);
        ASSERT_TRUE(store.read(key, expected.data())) << label;
        EXPECT_EQ(decoded, expected) << label;
    };
    TileStore::SnapshotSource src{};

    check(kAbsent, "absente", src);
    EXPECT_EQ(src, TileStore::SnapshotSource::Empty) << "absente";
    check(kUniform, "uniforme", src);
    EXPECT_EQ(src, TileStore::SnapshotSource::Uniform) << "uniforme";
    check(kNoise, "HOT bruit", src);
    EXPECT_EQ(src, TileStore::SnapshotSource::HotPixels) << "HOT bruit";
    check(kLine, "HOT trait", src);
    EXPECT_EQ(src, TileStore::SnapshotSource::HotPixels) << "HOT trait";

    store.trim(1);
    ASSERT_EQ(store.state(kLine), TileState::Warm);
    check(kNoise, "WARM bruit", src);
    EXPECT_EQ(src, TileStore::SnapshotSource::Payload) << "WARM bruit";
    check(kLine, "WARM trait", src);
    EXPECT_EQ(src, TileStore::SnapshotSource::Payload) << "WARM trait";

    store.trim(2);
    ASSERT_EQ(store.state(kLine), TileState::Cold);
    check(kNoise, "COLD bruit", src);
    EXPECT_EQ(src, TileStore::SnapshotSource::Payload) << "COLD bruit";
    check(kLine, "COLD trait", src);
    EXPECT_EQ(src, TileStore::SnapshotSource::Payload) << "COLD trait";
}

TEST(TileStoreTest, LruEvictionHotToWarmToColdWithoutLoss) {
    InMemoryColdStorage cold;
    // Pool de 2 emplacements, arène de 256 Ko (1 bloc brut max en WARM).
    TileStore store(2, 256 * 1024, &cold);

    const TileKey k1 = makeTileKey(0, 0, 0);
    const TileKey k2 = makeTileKey(0, 1, 0);
    const TileKey k3 = makeTileKey(0, 2, 0);
    const TileKey k4 = makeTileKey(0, 3, 0);

    const auto t1 = makeNoiseTile(1);
    const auto t2 = makeNoiseTile(2);
    const auto t3 = makeNoiseTile(3);
    const auto t4 = makeNoiseTile(4);

    store.write(k1, t1.data());
    store.write(k2, t2.data());

    // Lire k1 pour le rendre plus récent que k2.
    std::vector<std::uint8_t> out(kTileBytes);
    ASSERT_TRUE(store.read(k1, out.data()));

    // Écrire k3 : k2 (LRU) doit passer en WARM.
    store.write(k3, t3.data());
    EXPECT_EQ(store.state(k2), TileState::Warm);
    EXPECT_EQ(store.state(k1), TileState::Hot);
    EXPECT_EQ(store.state(k3), TileState::Hot);

    // Écrire k4 : k1 passe en WARM, l'arène dépasse 256 Ko -> k2 (LRU WARM) passe en COLD.
    store.write(k4, t4.data());
    EXPECT_EQ(store.state(k2), TileState::Cold);
    EXPECT_EQ(store.state(k1), TileState::Warm);
    EXPECT_EQ(store.state(k3), TileState::Hot);
    EXPECT_EQ(store.state(k4), TileState::Hot);
    EXPECT_EQ(cold.entryCount(), 1u);

    ASSERT_TRUE(store.read(k1, out.data()));
    EXPECT_EQ(out, t1);
    ASSERT_TRUE(store.read(k2, out.data()));
    EXPECT_EQ(out, t2);
    ASSERT_TRUE(store.read(k3, out.data()));
    EXPECT_EQ(out, t3);
    ASSERT_TRUE(store.read(k4, out.data()));
    EXPECT_EQ(out, t4);
}

TEST(TileStoreTest, PinnedAndGpuPendingNeverEvictedEvenUnderTrim2) {
    InMemoryColdStorage cold;
    TileStore store(4, 512 * 1024, &cold);

    const TileKey kPinnedHot = makeTileKey(0, 0, 0);
    const TileKey kPendingHot = makeTileKey(0, 1, 0);
    const TileKey kFreeHot = makeTileKey(0, 2, 0);
    const TileKey kPinnedWarm = makeTileKey(0, 3, 0);

    const auto t0 = makeLineDrawingTile();
    const auto t1 = makeNoiseTile(10);
    const auto t2 = makeNoiseTile(20);
    const auto t3 = makeLineDrawingTile();

    store.write(kPinnedHot, t0.data());
    store.write(kPendingHot, t1.data());
    store.write(kFreeHot, t2.data());
    store.write(kPinnedWarm, t3.data());

    store.pin(kPinnedHot);
    store.markGpuPending(kPendingHot);

    // trim(1) : kFreeHot et kPinnedWarm passent en WARM ; kPinnedHot reste HOT ; kPendingHot reste GPU_PENDING.
    store.trim(1);
    EXPECT_EQ(store.state(kPinnedHot), TileState::Hot);
    EXPECT_EQ(store.state(kPendingHot), TileState::GpuPending);
    EXPECT_EQ(store.state(kFreeHot), TileState::Warm);
    EXPECT_EQ(store.state(kPinnedWarm), TileState::Warm);

    store.pin(kPinnedWarm);

    // trim(2) : seul kFreeHot passe en COLD.
    store.trim(2);
    EXPECT_EQ(store.state(kPinnedHot), TileState::Hot);
    EXPECT_EQ(store.state(kPendingHot), TileState::GpuPending);
    EXPECT_EQ(store.state(kPinnedWarm), TileState::Warm);
    EXPECT_EQ(store.state(kFreeHot), TileState::Cold);

    const TileStoreStats st = store.stats();
    EXPECT_EQ(st.poolUsed, 2u);
    EXPECT_EQ(st.tilesHot, 1u);
    EXPECT_EQ(st.tilesGpuPending, 1u);
    EXPECT_EQ(st.tilesWarm, 1u);
    EXPECT_EQ(st.tilesCold, 1u);

    store.clearGpuPending(kPendingHot);
    EXPECT_EQ(store.state(kPendingHot), TileState::Hot);
    store.unpin(kPinnedHot);
    store.unpin(kPinnedWarm);
    store.trim(2);

    EXPECT_EQ(store.state(kPinnedHot), TileState::Cold);
    EXPECT_EQ(store.state(kPendingHot), TileState::Cold);
    EXPECT_EQ(store.state(kPinnedWarm), TileState::Cold);
    EXPECT_EQ(store.stats().poolUsed, 0u);
    EXPECT_EQ(store.stats().arenaBytes, 0u);
    // trim(2) doit aussi rendre la RAM des tampons libres, pas seulement les vider.
    EXPECT_EQ(store.arenaBackingBytes(), 0u);
}

TEST(TileStoreTest, ZeroAllocationDuringHotWriteWithoutEviction) {
    InMemoryColdStorage cold;
    TileStore store(8, 1024 * 1024, &cold);

    const auto tLine = makeLineDrawingTile();
    const auto tNoise = makeNoiseTile(99);
    const TileKey k1 = makeTileKey(1, 2, 3);
    const TileKey k2 = makeTileKey(1, 2, 4);

    std::size_t allocsNewHot = 0;
    {
        AllocScope scope;
        store.write(k1, tLine.data());
        store.write(k2, tNoise.data());
        allocsNewHot = scope.count();
    }
    EXPECT_EQ(allocsNewHot, 0u);

    std::size_t allocsOverwriteHot = 0;
    {
        AllocScope scope;
        store.write(k1, tNoise.data());
        store.write(k2, tLine.data());
        allocsOverwriteHot = scope.count();
    }
    EXPECT_EQ(allocsOverwriteHot, 0u);
}

TEST(TileStoreTest, Stress100kRandomOpsMatchesReference) {
    InMemoryColdStorage cold;
    TileStore store(8, 1024 * 1024, &cold);

    constexpr std::size_t kNumKeys = 200;
    constexpr int kNumOps = 100000;

    // Préparer un petit jeu de motifs réalistes + bruit pour varier les classes LZ4.
    std::vector<std::vector<std::uint8_t>> patterns;
    patterns.push_back(makeEmptyTile());
    patterns.push_back(makeUniformTile(255, 255, 255, 255));
    patterns.push_back(makeUniformTile(40, 80, 120, 255));
    patterns.push_back(makeLineDrawingTile());
    patterns.push_back(makeNoiseTile(777));
    for (int p = 0; p < 5; ++p) {
        auto tile = makeEmptyTile();
        drawThickSegment(tile, 10 + p * 20, 10, 240 - p * 15, 240, 4,
                         static_cast<std::uint8_t>(30 * p), 100, 200, 255);
        patterns.push_back(std::move(tile));
    }

    std::vector<TileKey> keys(kNumKeys);
    for (std::size_t i = 0; i < kNumKeys; ++i) {
        keys[i] = makeTileKey(static_cast<std::uint16_t>(i / 64),
                              static_cast<std::uint16_t>(i % 16),
                              static_cast<std::uint16_t>((i / 16) % 4));
    }

    std::map<TileKey, std::vector<std::uint8_t>> ref;
    std::mt19937 rng(20261128);
    std::vector<std::uint8_t> readBuf(kTileBytes);
    const std::vector<std::uint8_t> zeros(kTileBytes, 0);

    // Vérifier aussi la lecture concurrente de stats() depuis un autre thread.
    std::atomic<bool> stopReader{false};
    std::thread statsReader([&] {
        while (!stopReader.load(std::memory_order_relaxed)) {
            const TileStoreStats s = store.stats();
            EXPECT_LE(s.poolUsed, s.poolTotal);
        }
    });

    for (int op = 0; op < kNumOps; ++op) {
        const std::size_t keyIdx = rng() % kNumKeys;
        const TileKey key = keys[keyIdx];
        const unsigned action = rng() % 100;

        if (action < 45) {
            const auto& pat = patterns[rng() % patterns.size()];
            store.write(key, pat.data());
            ref[key] = pat;
        } else if (action < 95) {
            ASSERT_TRUE(store.read(key, readBuf.data()));
            const auto it = ref.find(key);
            if (it == ref.end()) {
                EXPECT_EQ(readBuf, zeros) << "op=" << op;
            } else {
                EXPECT_EQ(readBuf, it->second) << "op=" << op;
            }
        } else {
            store.trim((rng() % 2) + 1);
        }
    }

    stopReader.store(true, std::memory_order_relaxed);
    statsReader.join();

    // Vérification finale complète sur toutes les 200 clés.
    for (const TileKey key : keys) {
        ASSERT_TRUE(store.read(key, readBuf.data()));
        const auto it = ref.find(key);
        if (it == ref.end()) {
            EXPECT_EQ(readBuf, zeros);
        } else {
            EXPECT_EQ(readBuf, it->second);
        }
    }
}

} // namespace
} // namespace esquisse
