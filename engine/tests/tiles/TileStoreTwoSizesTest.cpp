// Magasin de tuiles à deux tailles (évolution 19, étape 0) : tuiles RGBA de 256 Ko et tuiles de masque
// 8 bits de 64 Ko (plan kLayerMask8Plane), dans un même budget HOT compté en octets.
#include <cstdint>
#include <cstring>
#include <random>
#include <vector>

#include <gtest/gtest.h>

#include "tiles/ColdStorage.hpp"
#include "tiles/CompressedArena.hpp"
#include "tiles/InMemoryColdStorage.hpp"
#include "tiles/TileConstants.hpp"
#include "tiles/TilePool.hpp"
#include "tiles/TileStore.hpp"

namespace esquisse {
namespace {

constexpr std::size_t kKiB = 1024;

TileKey rgbaKey(std::uint16_t layer, std::uint16_t tx, std::uint16_t ty = 0) {
    return makeTileKey(layer, tx, ty);
}

TileKey maskKey(std::uint16_t layer, std::uint16_t tx, std::uint16_t ty = 0) {
    return makeTileKey(layer, tx, ty) | kLayerMask8Plane;
}

std::vector<std::uint8_t> makeNoiseRgba(std::uint32_t seed) {
    std::mt19937 rng(seed);
    std::vector<std::uint8_t> buf(kTileBytes);
    for (std::size_t i = 0; i < kTileBytes; i += 4) {
        const std::uint32_t v = rng() | 0x01000000u; // jamais tout à zéro
        std::memcpy(buf.data() + i, &v, 4);
    }
    return buf;
}

// Bruit incompressible : le bloc LZ4 serait plus gros que la tuile.
std::vector<std::uint8_t> makeNoiseMask(std::uint32_t seed) {
    std::mt19937 rng(seed);
    std::vector<std::uint8_t> buf(kMaskTileBytes);
    for (auto& b : buf) {
        b = static_cast<std::uint8_t>(rng());
    }
    return buf;
}

// Masque lisse : disque plein de valeur `inside` sur fond `outside` (un coup de pinceau typique).
std::vector<std::uint8_t> makeDiscMask(int cx, int cy, int r, std::uint8_t inside, std::uint8_t outside) {
    std::vector<std::uint8_t> buf(kMaskTileBytes, outside);
    for (int y = 0; y < static_cast<int>(kTileHeight); ++y) {
        for (int x = 0; x < static_cast<int>(kTileWidth); ++x) {
            if ((x - cx) * (x - cx) + (y - cy) * (y - cy) <= r * r) {
                buf[static_cast<std::size_t>(y) * kTileWidth + static_cast<std::size_t>(x)] = inside;
            }
        }
    }
    return buf;
}

std::vector<std::uint8_t> makeUniformMask(std::uint8_t v) {
    return std::vector<std::uint8_t>(kMaskTileBytes, v);
}

// --- Constantes -----------------------------------------------------------------------------------------------

TEST(TileKeySizesTest, TileBytesFollowsThePlane) {
    EXPECT_EQ(kMaskTileBytes, 65536u);
    EXPECT_EQ(kMaskTileBytes, 64u * kKiB);
    EXPECT_EQ(kTileBytes, 256u * kKiB);
    EXPECT_EQ(kLayerMask8Plane, TileKey{1} << 49);

    const TileKey base = makeTileKey(3, 4, 5);
    EXPECT_EQ(tileBytes(base), kTileBytes);
    EXPECT_EQ(tileBytes(base | kLayerMaskPlane), kTileBytes); // plan hérité : RGBA, 256 Ko
    EXPECT_EQ(tileBytes(base | kLayerMask8Plane), kMaskTileBytes);

    // Les deux plans sont indépendants et ne chevauchent ni le calque ni les coordonnées.
    EXPECT_FALSE(isLayerMaskKey(base | kLayerMask8Plane));
    EXPECT_TRUE(isLayerMask8Key(base | kLayerMask8Plane));
    EXPECT_FALSE(isLayerMask8Key(base | kLayerMaskPlane));
    EXPECT_EQ(kLayerMaskPlane & kLayerMask8Plane, TileKey{0});
    EXPECT_EQ(makeTileKey(0xFFFF, 0xFFFF, 0xFFFF) & (kLayerMaskPlane | kLayerMask8Plane), TileKey{0});
}

// --- TilePool : deux classes d'emplacements -------------------------------------------------------------------

TEST(TilePoolTwoSizesTest, FourMaskTilesShareOneSlotAndBudgetIsCountedInBytes) {
    TilePool pool(4);
    ASSERT_EQ(pool.capacityBytes(), 4u * kTileBytes);

    std::vector<std::uint8_t*> small;
    for (int i = 0; i < 4; ++i) {
        std::uint8_t* p = pool.acquireSmall();
        ASSERT_NE(p, nullptr);
        small.push_back(p);
    }
    EXPECT_EQ(pool.used(), 1u);                          // un seul emplacement de 256 Ko réservé
    EXPECT_EQ(pool.reservedBytes(), kTileBytes);
    EXPECT_EQ(pool.tileBytesInUse(), 4u * kMaskTileBytes);

    // Les quatre parts sont disjointes et contiguës dans le même emplacement.
    for (int i = 0; i < 4; ++i) {
        std::memset(small[static_cast<std::size_t>(i)], 0x10 + i, kMaskTileBytes);
    }
    for (int i = 0; i < 4; ++i) {
        const std::uint8_t* p = small[static_cast<std::size_t>(i)];
        EXPECT_EQ(p[0], 0x10 + i);
        EXPECT_EQ(p[kMaskTileBytes - 1], 0x10 + i);
    }

    // La cinquième ouvre un deuxième emplacement.
    std::uint8_t* fifth = pool.acquireSmall();
    ASSERT_NE(fifth, nullptr);
    EXPECT_EQ(pool.used(), 2u);
    EXPECT_EQ(pool.tileBytesInUse(), 4u * kMaskTileBytes + kMaskTileBytes);
    EXPECT_EQ(pool.reservedBytes(), 2u * kTileBytes);

    // Un emplacement RGBA prend un emplacement entier du même budget.
    std::uint8_t* large = pool.acquire();
    ASSERT_NE(large, nullptr);
    EXPECT_EQ(pool.used(), 3u);
    EXPECT_EQ(pool.tileBytesInUse(), 5u * kMaskTileBytes + kTileBytes);

    pool.release(large);
    pool.releaseSmall(fifth);
    EXPECT_EQ(pool.used(), 1u);
    for (std::uint8_t* p : small) {
        pool.releaseSmall(p);
    }
    EXPECT_EQ(pool.used(), 0u);
    EXPECT_EQ(pool.tileBytesInUse(), 0u);
    EXPECT_EQ(pool.available(), 4u);
}

TEST(TilePoolTwoSizesTest, BudgetIsSharedBetweenBothClasses) {
    TilePool pool(2);                       // 512 Ko au total
    std::vector<std::uint8_t*> small;
    for (int i = 0; i < 5; ++i) {           // 5 x 64 Ko = 2 emplacements découpés (le deuxième à moitié rempli)
        std::uint8_t* p = pool.acquireSmall();
        ASSERT_NE(p, nullptr) << i;
        small.push_back(p);
    }
    EXPECT_EQ(pool.used(), 2u);
    EXPECT_EQ(pool.acquire(), nullptr);     // plus aucun emplacement entier
    for (int i = 0; i < 3; ++i) {           // les trois parts restantes du deuxième emplacement
        std::uint8_t* p = pool.acquireSmall();
        ASSERT_NE(p, nullptr) << i;
        small.push_back(p);
    }
    EXPECT_EQ(pool.acquireSmall(), nullptr); // 8 tuiles de 64 Ko : le budget de 512 Ko est épuisé
    EXPECT_EQ(pool.tileBytesInUse(), 2u * kTileBytes);

    // Libérer les quatre parts du premier emplacement le rend entier : un RGBA y tient de nouveau.
    for (int i = 0; i < 4; ++i) {
        pool.releaseSmall(small[static_cast<std::size_t>(i)]);
    }
    std::uint8_t* large = pool.acquire();
    ASSERT_NE(large, nullptr);
    EXPECT_EQ(pool.acquire(), nullptr);
    std::memset(large, 0xAB, kTileBytes);   // écrase tout l'emplacement : ne doit toucher aucune autre part
    for (std::size_t i = 4; i < small.size(); ++i) {
        std::memset(small[i], static_cast<int>(i), kMaskTileBytes);
    }
    for (std::size_t i = 0; i < kTileBytes; ++i) {
        ASSERT_EQ(large[i], 0xAB) << i;
    }
    pool.release(large);
    for (std::size_t i = 4; i < small.size(); ++i) {
        pool.releaseSmall(small[i]);
    }
    EXPECT_EQ(pool.used(), 0u);
    EXPECT_EQ(pool.available(), 2u);
    // Tout est de nouveau disponible, dans les deux tailles.
    std::uint8_t* a = pool.acquire();
    std::uint8_t* b = pool.acquire();
    EXPECT_NE(a, nullptr);
    EXPECT_NE(b, nullptr);
    pool.release(a);
    pool.release(b);
}

TEST(TilePoolTwoSizesTest, PartiallyUsedSplitSlotKeepsItsChunkAliveAndFreedPartsAreReused) {
    TilePool pool(16);
    std::uint8_t* a = pool.acquireSmall();
    std::uint8_t* b = pool.acquireSmall();
    ASSERT_NE(a, nullptr);
    ASSERT_NE(b, nullptr);
    EXPECT_EQ(pool.used(), 1u);

    pool.releaseSmall(a);
    EXPECT_EQ(pool.used(), 1u);                  // b occupe encore l'emplacement
    EXPECT_EQ(pool.releaseEmptyChunks(), 0u);    // le bloc n'est pas vide
    EXPECT_EQ(pool.chunkCount(), 1u);
    std::uint8_t* c = pool.acquireSmall();       // réutilise la part libérée, sans nouvel emplacement
    EXPECT_NE(c, nullptr);
    EXPECT_EQ(pool.used(), 1u);

    pool.releaseSmall(b);
    pool.releaseSmall(c);
    EXPECT_EQ(pool.used(), 0u);
    EXPECT_EQ(pool.releaseEmptyChunks(), kPoolChunkBytes);
    EXPECT_EQ(pool.chunkCount(), 0u);

    // Réallocation à la demande du bloc rendu, dans les deux tailles.
    std::uint8_t* s = pool.acquireSmall();
    ASSERT_NE(s, nullptr);
    EXPECT_EQ(pool.chunkCount(), 1u);
    std::uint8_t* l = pool.acquire();
    ASSERT_NE(l, nullptr);
    pool.releaseSmall(s);
    pool.release(l);
    EXPECT_EQ(pool.used(), 0u);
}

TEST(TilePoolTwoSizesTest, RgbaOnlyUsageIsUnchanged) {
    TilePool pool(20);
    EXPECT_EQ(pool.chunkCount(), 2u);
    std::vector<std::uint8_t*> slots;
    for (int i = 0; i < 20; ++i) {
        slots.push_back(pool.acquire());
        ASSERT_NE(slots.back(), nullptr);
    }
    EXPECT_EQ(pool.acquire(), nullptr);
    EXPECT_EQ(pool.acquireSmall(), nullptr);
    EXPECT_EQ(pool.used(), 20u);
    EXPECT_EQ(pool.tileBytesInUse(), 20u * kTileBytes);
    EXPECT_EQ(pool.reservedBytes(), 20u * kTileBytes);
    for (std::uint8_t* p : slots) {
        pool.release(p);
    }
    EXPECT_EQ(pool.available(), 20u);
}

// --- CompressedArena : tuile de 64 Ko -------------------------------------------------------------------------

TEST(CompressedArenaMaskTest, SmoothMaskCompressesAndNoiseMaskIsStoredRawInTheSmallestClass) {
    CompressedArena arena(1024 * kKiB);

    const auto disc = makeDiscMask(100, 100, 40, 255, 0);
    ArenaBlock smooth = arena.store(disc.data(), kMaskTileBytes);
    ASSERT_TRUE(static_cast<bool>(smooth));
    EXPECT_TRUE(smooth.compressed);
    EXPECT_EQ(smooth.rawBytes, kMaskTileBytes);
    EXPECT_LE(smooth.dataSize, 8u * kKiB);
    EXPECT_EQ(smooth.sizeClass, 0u);
    std::vector<std::uint8_t> out(kMaskTileBytes);
    ASSERT_TRUE(arena.read(smooth, out.data()));
    EXPECT_EQ(out, disc);

    const auto noise = makeNoiseMask(7);
    ArenaBlock raw = arena.store(noise.data(), kMaskTileBytes);
    ASSERT_TRUE(static_cast<bool>(raw));
    EXPECT_FALSE(raw.compressed);
    EXPECT_EQ(raw.dataSize, kMaskTileBytes);
    EXPECT_EQ(raw.sizeClass, 3u);                 // classe de 64 Ko, pas 256 Ko ni 128 Ko
    ASSERT_TRUE(arena.read(raw, out.data()));
    EXPECT_EQ(out, noise);

    EXPECT_EQ(arena.usedBytes(), 8u * kKiB + 64u * kKiB);

    std::vector<std::uint8_t> payload;
    arena.exportPayload(raw, payload);
    EXPECT_EQ(payload.size(), kMaskTileBytes);
    std::vector<std::uint8_t> decoded(kMaskTileBytes);
    EXPECT_TRUE(CompressedArena::decompressPayload(payload, decoded.data(), kMaskTileBytes));
    EXPECT_EQ(decoded, noise);
    arena.exportPayload(smooth, payload);
    EXPECT_LT(payload.size(), kMaskTileBytes);
    EXPECT_TRUE(CompressedArena::decompressPayload(payload, decoded.data(), kMaskTileBytes));
    EXPECT_EQ(decoded, disc);

    arena.release(smooth);
    arena.release(raw);
    EXPECT_EQ(arena.usedBytes(), 0u);

    // Les blocs RGBA restent inchangés : bloc brut de 256 Ko, tuile en clair de 256 Ko.
    const auto rgba = makeNoiseRgba(3);
    ArenaBlock rgbaBlock = arena.store(rgba.data());
    EXPECT_EQ(rgbaBlock.rawBytes, kTileBytes);
    std::vector<std::uint8_t> rgbaOut(kTileBytes);
    ASSERT_TRUE(arena.read(rgbaBlock, rgbaOut.data()));
    EXPECT_EQ(rgbaOut, rgba);
    arena.release(rgbaBlock);
}

// --- TileStore : tuiles de 64 Ko et de 256 Ko mélangées -------------------------------------------------------

TEST(TileStoreMixedSizesTest, HotBudgetIsCountedInBytes) {
    InMemoryColdStorage cold;
    TileStore store(4, 4 * 1024 * kKiB, &cold);   // 4 emplacements = 1 Mio de HOT

    const auto rgbaA = makeNoiseRgba(1);
    const auto rgbaB = makeNoiseRgba(2);
    store.write(rgbaKey(1, 0), rgbaA.data());
    store.write(rgbaKey(1, 1), rgbaB.data());
    std::vector<std::vector<std::uint8_t>> masks;
    for (std::uint32_t i = 0; i < 4; ++i) {
        masks.push_back(makeNoiseMask(100 + i));
        store.write(maskKey(1, static_cast<std::uint16_t>(i)), masks.back().data());
    }

    TileStoreStats st = store.stats();
    EXPECT_EQ(st.tilesHot, 6u);
    EXPECT_EQ(st.hotBytes, 2u * kTileBytes + 4u * kMaskTileBytes);          // 768 Ko
    EXPECT_EQ(st.poolReservedBytes, 3u * kTileBytes);                       // 2 RGBA + 1 emplacement de 4 masques
    EXPECT_EQ(st.poolUsed, 3u);
    EXPECT_EQ(st.poolTotal, 4u);
    EXPECT_EQ(st.poolBudgetBytes, 4u * kTileBytes);

    // Une cinquième tuile de masque ouvre un quatrième emplacement : plus aucun emplacement RGBA libre.
    const auto fifth = makeNoiseMask(200);
    store.write(maskKey(1, 4), fifth.data());
    st = store.stats();
    EXPECT_EQ(st.hotBytes, 2u * kTileBytes + 5u * kMaskTileBytes);          // 832 Ko
    EXPECT_EQ(st.poolReservedBytes, 4u * kTileBytes);
    EXPECT_EQ(st.tilesHot, 7u);

    // Tout se relit exactement, chaque taille dans son propre tampon.
    std::vector<std::uint8_t> out(kTileBytes);
    ASSERT_TRUE(store.read(rgbaKey(1, 0), out.data()));
    EXPECT_EQ(out, rgbaA);
    ASSERT_TRUE(store.read(rgbaKey(1, 1), out.data()));
    EXPECT_EQ(out, rgbaB);
    std::vector<std::uint8_t> mout(kMaskTileBytes);
    for (std::uint16_t i = 0; i < 4; ++i) {
        ASSERT_TRUE(store.read(maskKey(1, i), mout.data()));
        EXPECT_EQ(mout, masks[i]);
    }
    ASSERT_TRUE(store.read(maskKey(1, 4), mout.data()));
    EXPECT_EQ(mout, fifth);
}

TEST(TileStoreMixedSizesTest, WritingARgbaTileEvictsOldestMaskTilesUntilASlotIsFree) {
    InMemoryColdStorage cold;
    TileStore store(2, 4 * 1024 * kKiB, &cold);   // 512 Ko de HOT

    std::vector<std::vector<std::uint8_t>> masks;
    for (std::uint32_t i = 0; i < 8; ++i) {       // 8 x 64 Ko : le budget est plein
        masks.push_back(makeNoiseMask(10 + i));
        store.write(maskKey(2, static_cast<std::uint16_t>(i)), masks.back().data());
    }
    EXPECT_EQ(store.stats().tilesHot, 8u);
    EXPECT_EQ(store.stats().hotBytes, 2u * kTileBytes);

    const auto rgba = makeNoiseRgba(5);
    store.write(rgbaKey(2, 0), rgba.data());      // exige 256 Ko : les quatre plus anciennes tuiles de masque partent en WARM
    const TileStoreStats st = store.stats();
    EXPECT_EQ(st.tilesHot, 5u);
    EXPECT_EQ(st.tilesWarm, 4u);
    EXPECT_EQ(st.hotBytes, kTileBytes + 4u * kMaskTileBytes);
    EXPECT_EQ(store.state(rgbaKey(2, 0)), TileState::Hot);
    for (std::uint16_t i = 0; i < 4; ++i) {
        EXPECT_EQ(store.state(maskKey(2, i)), TileState::Warm) << i;
    }
    for (std::uint16_t i = 4; i < 8; ++i) {
        EXPECT_EQ(store.state(maskKey(2, i)), TileState::Hot) << i;
    }

    // Aucune perte.
    std::vector<std::uint8_t> mout(kMaskTileBytes);
    for (std::uint16_t i = 0; i < 8; ++i) {
        ASSERT_TRUE(store.read(maskKey(2, i), mout.data())) << i;
        EXPECT_EQ(mout, masks[i]) << i;
    }
    std::vector<std::uint8_t> out(kTileBytes);
    ASSERT_TRUE(store.read(rgbaKey(2, 0), out.data()));
    EXPECT_EQ(out, rgba);

    // Et l'inverse : une tuile de masque dans un budget plein de tuiles RGBA évince une tuile RGBA.
    TileStore store2(1, 4 * 1024 * kKiB, &cold);
    store2.write(rgbaKey(3, 0), rgba.data());
    store2.write(maskKey(3, 0), masks[0].data());
    EXPECT_EQ(store2.state(rgbaKey(3, 0)), TileState::Warm);
    EXPECT_EQ(store2.state(maskKey(3, 0)), TileState::Hot);
    EXPECT_EQ(store2.stats().hotBytes, kMaskTileBytes);
    ASSERT_TRUE(store2.read(rgbaKey(3, 0), out.data()));
    EXPECT_EQ(out, rgba);
}

TEST(TileStoreMixedSizesTest, HotWarmColdAndBackAgainForBothSizes) {
    InMemoryColdStorage cold;
    TileStore store(8, 8 * 1024 * kKiB, &cold);

    const auto rgba = makeNoiseRgba(11);
    const auto noiseMask = makeNoiseMask(12);
    const auto discMask = makeDiscMask(128, 128, 60, 200, 30);
    const TileKey kRgba = rgbaKey(1, 0);
    const TileKey kNoise = maskKey(1, 0);
    const TileKey kDisc = maskKey(1, 1);
    store.write(kRgba, rgba.data());
    store.write(kNoise, noiseMask.data());
    store.write(kDisc, discMask.data());
    ASSERT_EQ(store.state(kRgba), TileState::Hot);
    ASSERT_EQ(store.state(kNoise), TileState::Hot);
    ASSERT_EQ(store.state(kDisc), TileState::Hot);

    store.trim(1); // HOT -> WARM
    EXPECT_EQ(store.state(kRgba), TileState::Warm);
    EXPECT_EQ(store.state(kNoise), TileState::Warm);
    EXPECT_EQ(store.state(kDisc), TileState::Warm);
    TileStoreStats st = store.stats();
    EXPECT_EQ(st.tilesHot, 0u);
    EXPECT_EQ(st.hotBytes, 0u);
    EXPECT_EQ(st.poolUsed, 0u);
    EXPECT_EQ(st.poolReservedBytes, 0u);

    std::vector<std::uint8_t> out(kTileBytes);
    std::vector<std::uint8_t> mout(kMaskTileBytes);
    ASSERT_TRUE(store.read(kRgba, out.data()));
    EXPECT_EQ(out, rgba);
    ASSERT_TRUE(store.read(kNoise, mout.data()));
    EXPECT_EQ(mout, noiseMask);
    ASSERT_TRUE(store.read(kDisc, mout.data()));
    EXPECT_EQ(mout, discMask);

    store.trim(2); // WARM -> COLD
    EXPECT_EQ(store.state(kRgba), TileState::Cold);
    EXPECT_EQ(store.state(kNoise), TileState::Cold);
    EXPECT_EQ(store.state(kDisc), TileState::Cold);
    EXPECT_EQ(store.stats().tilesCold, 3u);
    EXPECT_EQ(store.stats().arenaBytes, 0u);

    ASSERT_TRUE(store.read(kRgba, out.data()));
    EXPECT_EQ(out, rgba);
    ASSERT_TRUE(store.read(kNoise, mout.data()));
    EXPECT_EQ(mout, noiseMask);
    ASSERT_TRUE(store.read(kDisc, mout.data()));
    EXPECT_EQ(mout, discMask);

    // Réécriture d'une tuile COLD : repasse en HOT à la bonne taille.
    store.write(kDisc, noiseMask.data());
    EXPECT_EQ(store.state(kDisc), TileState::Hot);
    EXPECT_EQ(store.stats().hotBytes, kMaskTileBytes);
    ASSERT_TRUE(store.read(kDisc, mout.data()));
    EXPECT_EQ(mout, noiseMask);

    // Un tampon plus grand que nécessaire n'est jamais écrit au-delà de 64 Ko pour une tuile de masque.
    std::vector<std::uint8_t> guarded(kMaskTileBytes + 64, 0x5A);
    ASSERT_TRUE(store.read(kNoise, guarded.data()));
    EXPECT_EQ(std::memcmp(guarded.data(), noiseMask.data(), kMaskTileBytes), 0);
    for (std::size_t i = kMaskTileBytes; i < guarded.size(); ++i) {
        ASSERT_EQ(guarded[i], 0x5A) << i;
    }
}

TEST(TileStoreMixedSizesTest, ColdPayloadOfAMaskTileDecodesWithMaskSize) {
    InMemoryColdStorage cold;
    TileStore store(2, 4 * 1024 * kKiB, &cold);
    const auto disc = makeDiscMask(60, 60, 30, 255, 0);
    const TileKey key = maskKey(4, 2, 1);
    store.write(key, disc.data());
    store.trim(2);
    ASSERT_EQ(store.state(key), TileState::Cold);

    std::uint32_t uniform = 0;
    const std::uint8_t* hot = nullptr;
    std::vector<std::uint8_t> payload;
    ASSERT_EQ(store.snapshotSource(key, uniform, hot, payload), TileStore::SnapshotSource::Payload);
    EXPECT_LT(payload.size(), kMaskTileBytes);
    std::vector<std::uint8_t> decoded(kMaskTileBytes);
    EXPECT_TRUE(CompressedArena::decompressPayload(payload, decoded.data(), kMaskTileBytes));
    EXPECT_EQ(decoded, disc);
}

// --- TileStore : tuile de masque uniforme ---------------------------------------------------------------------

TEST(TileStoreMaskUniformTest, UniformMaskTileStoresTheRepeatedByte) {
    InMemoryColdStorage cold;
    TileStore store(2, 1024 * kKiB, &cold);

    const TileKey k255 = maskKey(1, 0);
    const TileKey k128 = maskKey(1, 1);
    const TileKey k000 = maskKey(1, 2);
    store.write(k255, makeUniformMask(255).data());
    store.write(k128, makeUniformMask(128).data());
    store.write(k000, makeUniformMask(0).data());

    // Aucune n'occupe de pool ; 0 est une valeur (tout caché), pas une absence : la tuile existe.
    EXPECT_EQ(store.state(k255), TileState::Uniform);
    EXPECT_EQ(store.state(k128), TileState::Uniform);
    EXPECT_EQ(store.state(k000), TileState::Uniform);
    TileStoreStats st = store.stats();
    EXPECT_EQ(st.tilesUniform, 3u);
    EXPECT_EQ(st.tilesEmpty, 0u);
    EXPECT_EQ(st.poolUsed, 0u);
    EXPECT_EQ(st.hotBytes, 0u);

    std::vector<std::uint8_t> out(kMaskTileBytes, 0x77);
    ASSERT_TRUE(store.read(k255, out.data()));
    EXPECT_EQ(out, makeUniformMask(255));
    ASSERT_TRUE(store.read(k128, out.data()));
    EXPECT_EQ(out, makeUniformMask(128));
    ASSERT_TRUE(store.read(k000, out.data()));
    EXPECT_EQ(out, makeUniformMask(0));

    std::uint32_t uniform = 0;
    const std::uint8_t* hot = nullptr;
    std::vector<std::uint8_t> payload;
    ASSERT_EQ(store.snapshotSource(k128, uniform, hot, payload), TileStore::SnapshotSource::Uniform);
    EXPECT_EQ(uniform, 128u);
    ASSERT_EQ(store.snapshotSource(k000, uniform, hot, payload), TileStore::SnapshotSource::Uniform);
    EXPECT_EQ(uniform, 0u);

    // trim ne les touche pas (rien à évincer).
    store.trim(2);
    EXPECT_EQ(store.state(k128), TileState::Uniform);
    ASSERT_TRUE(store.read(k128, out.data()));
    EXPECT_EQ(out, makeUniformMask(128));

    // Uniforme -> mixte -> uniforme : le contenu suit, l'emplacement HOT est rendu.
    const auto disc = makeDiscMask(50, 50, 20, 255, 128);
    store.write(k128, disc.data());
    EXPECT_EQ(store.state(k128), TileState::Hot);
    EXPECT_EQ(store.stats().hotBytes, kMaskTileBytes);
    ASSERT_TRUE(store.read(k128, out.data()));
    EXPECT_EQ(out, disc);
    store.write(k128, makeUniformMask(200).data());
    EXPECT_EQ(store.state(k128), TileState::Uniform);
    EXPECT_EQ(store.stats().hotBytes, 0u);
    EXPECT_EQ(store.stats().poolUsed, 0u);
    ASSERT_TRUE(store.read(k128, out.data()));
    EXPECT_EQ(out, makeUniformMask(200));

    // Une tuile RGBA nulle reste « absente », comme avant.
    const TileKey kRgba = rgbaKey(1, 0);
    store.write(kRgba, makeNoiseRgba(1).data());
    EXPECT_EQ(store.state(kRgba), TileState::Hot);
    store.write(kRgba, std::vector<std::uint8_t>(kTileBytes, 0).data());
    EXPECT_EQ(store.state(kRgba), TileState::Empty);
}

TEST(TileStoreMaskUniformTest, EraseRemovesATileOfEitherSizeAndAbsentTilesReadAsZero) {
    InMemoryColdStorage cold;
    TileStore store(2, 1024 * kKiB, &cold);
    const TileKey kUni = maskKey(5, 0);
    const TileKey kHot = maskKey(5, 1);
    const TileKey kRgba = rgbaKey(5, 0);
    store.write(kUni, makeUniformMask(0).data());
    store.write(kHot, makeNoiseMask(3).data());
    store.write(kRgba, makeNoiseRgba(3).data());
    EXPECT_EQ(store.stats().hotBytes, kTileBytes + kMaskTileBytes);

    store.erase(kUni);
    store.erase(kHot);
    EXPECT_EQ(store.state(kUni), TileState::Empty);
    EXPECT_EQ(store.state(kHot), TileState::Empty);
    EXPECT_EQ(store.stats().hotBytes, kTileBytes);
    EXPECT_EQ(store.stats().tilesEmpty, 0u);
    store.erase(kUni);                        // sans effet
    store.erase(maskKey(9, 9));               // clé inconnue : sans effet

    std::vector<std::uint8_t> out(kMaskTileBytes, 0x33);
    ASSERT_TRUE(store.read(kUni, out.data()));
    EXPECT_EQ(out, makeUniformMask(0));       // absente : zéros ; l'appelant distingue l'absence par state()

    store.erase(kRgba);
    EXPECT_EQ(store.state(kRgba), TileState::Empty);
    EXPECT_EQ(store.stats().hotBytes, 0u);
    EXPECT_EQ(store.stats().poolUsed, 0u);

    // Une tuile épinglée garde son entrée mais plus de contenu.
    store.write(kHot, makeNoiseMask(4).data());
    store.pin(kHot);
    store.erase(kHot);
    EXPECT_EQ(store.state(kHot), TileState::Empty);
    store.unpin(kHot);
    EXPECT_EQ(store.stats().hotBytes, 0u);
}

// --- TileStore : instantané d'historique d'une tuile de 64 Ko -------------------------------------------------

TEST(TileStoreMaskSnapshotTest, SnapshotSourceUsesTheMaskTileSize) {
    InMemoryColdStorage cold;
    TileStore store(4, 4 * 1024 * kKiB, &cold);

    const auto disc = makeDiscMask(90, 70, 35, 255, 0);
    const auto noise = makeNoiseMask(21);
    const TileKey kDisc = maskKey(1, 0);
    const TileKey kNoise = maskKey(1, 1);
    const TileKey kAbsent = maskKey(1, 2);
    store.write(kDisc, disc.data());
    store.write(kNoise, noise.data());

    std::uint32_t uniform = 0;
    const std::uint8_t* hot = nullptr;
    std::vector<std::uint8_t> payload;

    EXPECT_EQ(store.snapshotSource(kAbsent, uniform, hot, payload), TileStore::SnapshotSource::Empty);

    // HOT : pointeur sur les 64 Ko en clair, sans copie.
    ASSERT_EQ(store.snapshotSource(kDisc, uniform, hot, payload), TileStore::SnapshotSource::HotPixels);
    ASSERT_NE(hot, nullptr);
    EXPECT_EQ(std::memcmp(hot, disc.data(), kMaskTileBytes), 0);
    EXPECT_TRUE(payload.empty());

    // WARM : le bloc lisse est compressé (bien moins de 64 Ko), le bruit est rendu brut sur exactement 64 Ko.
    store.trim(1);
    ASSERT_EQ(store.snapshotSource(kDisc, uniform, hot, payload), TileStore::SnapshotSource::Payload);
    EXPECT_EQ(hot, nullptr);
    EXPECT_GT(payload.size(), 0u);
    EXPECT_LT(payload.size(), kMaskTileBytes / 4);
    std::vector<std::uint8_t> decoded(kMaskTileBytes);
    EXPECT_TRUE(CompressedArena::decompressPayload(payload, decoded.data(), kMaskTileBytes));
    EXPECT_EQ(decoded, disc);

    ASSERT_EQ(store.snapshotSource(kNoise, uniform, hot, payload), TileStore::SnapshotSource::Payload);
    EXPECT_EQ(payload.size(), kMaskTileBytes);
    EXPECT_EQ(std::memcmp(payload.data(), noise.data(), kMaskTileBytes), 0);

    // COLD : même bloc, relu du stockage froid.
    store.trim(2);
    ASSERT_EQ(store.state(kDisc), TileState::Cold);
    ASSERT_EQ(store.snapshotSource(kDisc, uniform, hot, payload), TileStore::SnapshotSource::Payload);
    EXPECT_TRUE(CompressedArena::decompressPayload(payload, decoded.data(), kMaskTileBytes));
    EXPECT_EQ(decoded, disc);
    ASSERT_EQ(store.snapshotSource(kNoise, uniform, hot, payload), TileStore::SnapshotSource::Payload);
    EXPECT_EQ(payload.size(), kMaskTileBytes);
    EXPECT_EQ(std::memcmp(payload.data(), noise.data(), kMaskTileBytes), 0);
}

TEST(TileStoreMaskSnapshotTest, CorruptColdBlockOfAMaskTileIsReportedAsFailed) {
    // Un bloc COLD de la taille d'une tuile RGBA ne peut pas être celui d'une tuile de masque.
    class BadCold final : public ColdStorage {
    public:
        ColdHandle put(TileKey, const std::vector<std::uint8_t>&) override { return 1; }
        bool get(ColdHandle, std::vector<std::uint8_t>& out) override {
            out.assign(kTileBytes, 0x11);
            return true;
        }
    } cold;
    TileStore store(2, 4 * 1024 * kKiB, &cold);
    const TileKey key = maskKey(1, 0);
    store.write(key, makeNoiseMask(1).data());
    store.trim(2);
    ASSERT_EQ(store.state(key), TileState::Cold);

    std::uint32_t uniform = 0;
    const std::uint8_t* hot = nullptr;
    std::vector<std::uint8_t> payload;
    EXPECT_EQ(store.snapshotSource(key, uniform, hot, payload), TileStore::SnapshotSource::Failed);
    EXPECT_TRUE(payload.empty());
    std::vector<std::uint8_t> out(kMaskTileBytes);
    EXPECT_FALSE(store.read(key, out.data()));
}

TEST(TileStoreMixedSizesTest, PinnedAndGpuPendingMaskTilesAreNotEvicted) {
    InMemoryColdStorage cold;
    TileStore store(1, 4 * 1024 * kKiB, &cold);
    const auto m0 = makeNoiseMask(1);
    const auto m1 = makeNoiseMask(2);
    store.write(maskKey(1, 0), m0.data());
    store.write(maskKey(1, 1), m1.data());
    store.pin(maskKey(1, 0));
    store.markGpuPending(maskKey(1, 1));

    store.trim(2);
    EXPECT_EQ(store.state(maskKey(1, 0)), TileState::Hot);
    EXPECT_EQ(store.state(maskKey(1, 1)), TileState::GpuPending);
    EXPECT_EQ(store.stats().hotBytes, 2u * kMaskTileBytes);

    // Pool saturé de tuiles non évinçables : une tuile RGBA se replie en WARM, sans toucher aux autres.
    const auto rgba = makeNoiseRgba(9);
    store.write(rgbaKey(1, 0), rgba.data());
    EXPECT_EQ(store.state(rgbaKey(1, 0)), TileState::Warm);
    EXPECT_EQ(store.stats().hotBytes, 2u * kMaskTileBytes);
    std::vector<std::uint8_t> out(kTileBytes);
    ASSERT_TRUE(store.read(rgbaKey(1, 0), out.data()));
    EXPECT_EQ(out, rgba);

    store.unpin(maskKey(1, 0));
    store.clearGpuPending(maskKey(1, 1));
    store.trim(1);
    EXPECT_EQ(store.stats().hotBytes, 0u);
    std::vector<std::uint8_t> mout(kMaskTileBytes);
    ASSERT_TRUE(store.read(maskKey(1, 0), mout.data()));
    EXPECT_EQ(mout, m0);
    ASSERT_TRUE(store.read(maskKey(1, 1), mout.data()));
    EXPECT_EQ(mout, m1);
}

TEST(TileStoreMixedSizesTest, RandomMixedWorkloadMatchesReference) {
    InMemoryColdStorage cold;
    TileStore store(3, 256 * kKiB, &cold);     // budget serré : évictions HOT/WARM/COLD fréquentes
    std::mt19937 rng(2024);
    std::vector<std::vector<std::uint8_t>> expected(24);
    std::vector<std::uint8_t> out(kTileBytes);
    auto keyOf = [](std::size_t i) { return i < 12 ? rgbaKey(1, static_cast<std::uint16_t>(i)) : maskKey(1, static_cast<std::uint16_t>(i - 12)); };

    for (int step = 0; step < 600; ++step) {
        const std::size_t i = rng() % expected.size();
        const TileKey key = keyOf(i);
        const std::size_t bytes = tileBytes(key);
        switch (rng() % 6) {
        case 0:
        case 1:
        case 2: { // écriture mixte
            expected[i] = bytes == kTileBytes ? makeNoiseRgba(rng()) : makeNoiseMask(rng());
            store.write(key, expected[i].data());
            break;
        }
        case 3: { // écriture lisse (compressible)
            expected[i] = bytes == kTileBytes ? std::vector<std::uint8_t>(kTileBytes, 0) : makeDiscMask(rng() % 256, rng() % 256, 20 + rng() % 40, 255, 0);
            if (bytes == kTileBytes) {
                for (std::size_t p = 0; p < kTileBytes; p += 4) { expected[i][p] = static_cast<std::uint8_t>(p >> 12); expected[i][p + 3] = 255; }
            }
            store.write(key, expected[i].data());
            break;
        }
        case 4:
            store.trim(1 + static_cast<int>(rng() % 2));
            break;
        default:
            if (rng() % 3 == 0) {
                expected[i].clear();
                store.erase(key);
            }
            break;
        }
        // Relecture d'une tuile au hasard.
        const std::size_t j = rng() % expected.size();
        const TileKey kj = keyOf(j);
        ASSERT_TRUE(store.read(kj, out.data())) << "step=" << step;
        const std::size_t nb = tileBytes(kj);
        if (expected[j].empty()) {
            for (std::size_t b = 0; b < nb; ++b) {
                ASSERT_EQ(out[b], 0) << "step=" << step << " b=" << b;
            }
        } else {
            ASSERT_EQ(std::memcmp(out.data(), expected[j].data(), nb), 0) << "step=" << step << " tile=" << j;
        }
        const TileStoreStats st = store.stats();
        ASSERT_LE(st.poolReservedBytes, st.poolBudgetBytes) << "step=" << step;
        ASSERT_LE(st.hotBytes, st.poolReservedBytes) << "step=" << step;
    }
}

} // namespace
} // namespace esquisse
