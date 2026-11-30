#include <cstdint>
#include <cstring>
#include <random>
#include <vector>

#include <gtest/gtest.h>

#include "tiles/InMemoryColdStorage.hpp"
#include "tiles/TileConstants.hpp"
#include "tiles/TilePool.hpp"
#include "tiles/TileStore.hpp"

namespace esquisse {
namespace {

std::vector<std::uint8_t> makeNoiseTile(std::uint32_t seed) {
    std::mt19937 rng(seed);
    std::vector<std::uint8_t> buf(kTileBytes);
    for (std::size_t i = 0; i < kTileBytes; i += 4) {
        const std::uint32_t v = rng();
        std::memcpy(buf.data() + i, &v, 4);
    }
    return buf;
}

TEST(TilePoolReleaseTest, ReleasesEmptyChunksAndReallocatesOnDemandWithinCapacity) {
    constexpr std::size_t kMaxSlots = 32; // 2 blocs de 4 Mo (16 emplacements chacun)
    TilePool pool(kMaxSlots);

    ASSERT_EQ(pool.capacity(), kMaxSlots);
    ASSERT_EQ(pool.chunkCount(), 2u);
    ASSERT_EQ(pool.used(), 0u);
    ASSERT_EQ(pool.available(), kMaxSlots);

    // Tous les blocs sont vides : les deux blocs de 4 Mo sont rendus.
    EXPECT_EQ(pool.releaseEmptyChunks(), 2u * kPoolChunkBytes);
    EXPECT_EQ(pool.chunkCount(), 0u);
    EXPECT_EQ(pool.used(), 0u);
    EXPECT_EQ(pool.available(), kMaxSlots);

    // Un deuxième appel ne rend rien de plus.
    EXPECT_EQ(pool.releaseEmptyChunks(), 0u);

    // Réallocation à la demande jusqu'au maximum sans le dépasser.
    std::vector<std::uint8_t*> slots;
    slots.reserve(kMaxSlots);
    for (std::size_t i = 0; i < kMaxSlots; ++i) {
        std::uint8_t* p = pool.acquire();
        ASSERT_NE(p, nullptr) << "i=" << i;
        slots.push_back(p);
    }
    EXPECT_EQ(pool.acquire(), nullptr);
    EXPECT_EQ(pool.chunkCount(), 2u);
    EXPECT_EQ(pool.used(), kMaxSlots);
    EXPECT_EQ(pool.available(), 0u);

    // Libérer les 16 emplacements d'un seul bloc : un seul bloc doit être rendu.
    // On libère tous sauf le premier emplacement acquis (qui appartient à un des deux blocs).
    for (std::size_t i = 1; i < kMaxSlots; ++i) {
        pool.release(slots[i]);
    }
    EXPECT_EQ(pool.used(), 1u);
    EXPECT_EQ(pool.available(), kMaxSlots - 1);

    const std::size_t partial_freed = pool.releaseEmptyChunks();
    EXPECT_EQ(partial_freed, kPoolChunkBytes);
    EXPECT_EQ(pool.chunkCount(), 1u);
    EXPECT_EQ(pool.used(), 1u);
    EXPECT_EQ(pool.available(), kMaxSlots - 1);

    // Libérer le dernier emplacement permet de rendre le dernier bloc.
    pool.release(slots[0]);
    EXPECT_EQ(pool.releaseEmptyChunks(), kPoolChunkBytes);
    EXPECT_EQ(pool.chunkCount(), 0u);
    EXPECT_EQ(pool.used(), 0u);
    EXPECT_EQ(pool.available(), kMaxSlots);
}

TEST(TilePoolReleaseTest, StoreTrim2ThenReleaseEmptyChunksAndRewrite) {
    InMemoryColdStorage cold;
    constexpr std::size_t kPoolSlots = 20; // 2 blocs de 4 Mo (16 + 4 emplacements)
    TileStore store(kPoolSlots, 512 * 1024, &cold);

    ASSERT_EQ(store.poolChunkCount(), 2u);

    std::vector<TileKey> keys;
    std::vector<std::vector<std::uint8_t>> tiles;
    for (std::uint16_t i = 0; i < kPoolSlots; ++i) {
        const TileKey k = makeTileKey(0, i, 0);
        auto t = makeNoiseTile(100u + i);
        store.write(k, t.data());
        keys.push_back(k);
        tiles.push_back(std::move(t));
    }
    EXPECT_EQ(store.stats().poolUsed, kPoolSlots);
    EXPECT_EQ(store.poolChunkCount(), 2u);

    // trim(2) évince toutes les tuiles en COLD, puis releaseMemory() rend tous les blocs.
    store.trim(2);
    EXPECT_EQ(store.stats().poolUsed, 0u);
    EXPECT_EQ(store.stats().tilesCold, kPoolSlots);
    EXPECT_EQ(store.poolChunkCount(), 2u);

    const std::size_t freed = store.releaseMemory();
    EXPECT_EQ(freed, 2u * kPoolChunkBytes);
    EXPECT_EQ(store.poolChunkCount(), 0u);
    EXPECT_EQ(store.stats().poolUsed, 0u);
    EXPECT_EQ(store.stats().poolTotal, kPoolSlots);

    // De nouvelles écritures fonctionnent ensuite et les anciennes tuiles restent lisibles.
    std::vector<TileKey> new_keys;
    std::vector<std::vector<std::uint8_t>> new_tiles;
    for (std::uint16_t i = 0; i < 24; ++i) {
        const TileKey k = makeTileKey(1, i, 0);
        auto t = makeNoiseTile(500u + i);
        store.write(k, t.data());
        new_keys.push_back(k);
        new_tiles.push_back(std::move(t));
    }
    EXPECT_LE(store.poolChunkCount(), 2u);
    EXPECT_EQ(store.stats().poolUsed, kPoolSlots);

    std::vector<std::uint8_t> out(kTileBytes);
    for (std::size_t i = 0; i < keys.size(); ++i) {
        ASSERT_TRUE(store.read(keys[i], out.data()));
        EXPECT_EQ(out, tiles[i]);
    }
    for (std::size_t i = 0; i < new_keys.size(); ++i) {
        ASSERT_TRUE(store.read(new_keys[i], out.data()));
        EXPECT_EQ(out, new_tiles[i]);
    }
}

TEST(TilePoolReleaseTest, ReleaseMemoryDirectlyRespectsPinnedAndFreesAllAfterUnpin) {
    InMemoryColdStorage cold;
    constexpr std::size_t kPoolSlots = 20; // 2 blocs de 4 Mo
    TileStore store(kPoolSlots, 512 * 1024, &cold);

    const TileKey pinned = makeTileKey(0, 0, 0);
    const auto pinned_data = makeNoiseTile(1);
    store.write(pinned, pinned_data.data());
    store.pin(pinned);

    for (std::uint16_t i = 1; i < kPoolSlots; ++i) {
        const auto data = makeNoiseTile(10u + i);
        store.write(makeTileKey(0, i, 0), data.data());
    }
    EXPECT_EQ(store.poolChunkCount(), 2u);

    // releaseMemory() exécute trim(2) puis rend uniquement le bloc qui n'a aucune tuile épinglée.
    EXPECT_EQ(store.releaseMemory(), kPoolChunkBytes);
    EXPECT_EQ(store.poolChunkCount(), 1u);
    EXPECT_EQ(store.stats().poolUsed, 1u);
    EXPECT_EQ(store.state(pinned), TileState::Hot);

    store.unpin(pinned);
    EXPECT_EQ(store.releaseMemory(), kPoolChunkBytes);
    EXPECT_EQ(store.poolChunkCount(), 0u);
    EXPECT_EQ(store.stats().poolUsed, 0u);
    EXPECT_EQ(store.state(pinned), TileState::Cold);

    std::vector<std::uint8_t> out(kTileBytes);
    ASSERT_TRUE(store.read(pinned, out.data()));
    EXPECT_EQ(out, pinned_data);
}

} // namespace
} // namespace esquisse
