#include "doc/async_tile_pack.hpp"
#include "doc/io_worker.hpp"
#include "doc/tile_pack.hpp"
#include "test_temp_dir.hpp"

#include <chrono>
#include <cstdint>
#include <fcntl.h>
#include <future>
#include <gtest/gtest.h>
#include <stdexcept>
#include <thread>
#include <unistd.h>
#include <vector>

namespace esquisse {
namespace {

std::vector<std::uint8_t> makeBlock(std::uint32_t seed, std::size_t len) {
    std::vector<std::uint8_t> out(len);
    for (std::size_t i = 0; i < len; ++i) {
        out[i] = static_cast<std::uint8_t>((seed * 31u + i * 17u) & 0xFFu);
    }
    return out;
}

TEST(AsyncTilePackTest, ThousandPutsImmediateAndAfterFlushAndTilePackInterop) {
    test::TempDir dir;
    const std::string pack_path = dir.file("tiles.pack");

    constexpr std::size_t kCount = 1000;
    std::vector<TileKey> keys;
    std::vector<std::vector<std::uint8_t>> blocks;
    std::vector<ColdHandle> handles;
    keys.reserve(kCount);
    blocks.reserve(kCount);
    handles.reserve(kCount);

    for (std::size_t i = 0; i < kCount; ++i) {
        keys.push_back(makeTileKey(
            static_cast<std::uint16_t>(i % 4),
            static_cast<std::uint16_t>(i % 32),
            static_cast<std::uint16_t>(i / 32)));
        // Inclure un bloc vide (i == 0) et des tailles variées.
        const std::size_t len = (i == 0) ? 0u : (64u + (i * 19u) % 2048u);
        blocks.push_back(makeBlock(static_cast<std::uint32_t>(i + 1), len));
    }

    IoWorker worker;
    {
        AsyncTilePack async_pack(worker);
        ASSERT_EQ(async_pack.open(pack_path), DocStatus::Ok);

        // Bloque le worker brièvement afin que la majorité des 1000 get immédiats
        // soient servis depuis la file d'attente avant écriture disque.
        std::promise<void> release_worker;
        std::shared_future<void> gate = release_worker.get_future().share();
        ASSERT_TRUE(worker.post([gate]() { gate.wait(); }));

        for (std::size_t i = 0; i < kCount; ++i) {
            handles.push_back(async_pack.put(keys[i], blocks[i]));
        }

        // Vérifie que les handles sont strictement croissants et déterministes.
        ColdHandle expected_offset = 0;
        for (std::size_t i = 0; i < kCount; ++i) {
            EXPECT_EQ(handles[i], expected_offset);
            expected_offset += AsyncTilePack::kHeaderSize + blocks[i].size();
        }
        EXPECT_EQ(async_pack.fileSize(), expected_offset);
        EXPECT_EQ(async_pack.pendingCount(), kCount);

        // 1000 get immédiats avant écriture sur disque.
        std::vector<std::uint8_t> out;
        for (std::size_t i = 0; i < kCount; ++i) {
            TileKey got_key = 0;
            ASSERT_TRUE(async_pack.getWithKey(handles[i], got_key, out)) << "i=" << i;
            EXPECT_EQ(got_key, keys[i]);
            EXPECT_EQ(out, blocks[i]);
        }

        release_worker.set_value();
        ASSERT_EQ(async_pack.flush(), DocStatus::Ok);
        EXPECT_EQ(async_pack.pendingCount(), 0u);

        // 1000 get après flush (relus depuis le disque via pread + CRC).
        for (std::size_t i = 0; i < kCount; ++i) {
            ASSERT_TRUE(async_pack.get(handles[i], out)) << "i=" << i;
            EXPECT_EQ(out, blocks[i]);
        }
    }

    // Relecture complète par TilePack aux mêmes handles.
    TilePack sync_pack;
    ASSERT_EQ(sync_pack.open(pack_path), DocStatus::Ok);
    for (std::size_t i = 0; i < kCount; ++i) {
        TileKey got_key = 0;
        std::vector<std::uint8_t> out;
        ASSERT_TRUE(sync_pack.getWithKey(handles[i], got_key, out)) << "i=" << i;
        EXPECT_EQ(got_key, keys[i]);
        EXPECT_EQ(out, blocks[i]);
    }
}

TEST(AsyncTilePackTest, AppendsToExistingTilePackFileAndMatchesHandles) {
    test::TempDir dir;
    const std::string pack_path = dir.file("mixed.pack");

    const auto b1 = makeBlock(11, 256);
    const auto b2 = makeBlock(22, 512);
    const auto b3 = makeBlock(33, 384);

    ColdHandle h1 = 0;
    ColdHandle h2 = 0;
    ColdHandle h3 = 0;

    {
        TilePack sync_pack;
        ASSERT_EQ(sync_pack.open(pack_path), DocStatus::Ok);
        h1 = sync_pack.put(makeTileKey(0, 1, 1), b1);
        ASSERT_EQ(sync_pack.flush(), DocStatus::Ok);
    }

    {
        AsyncTilePack async_pack;
        ASSERT_EQ(async_pack.open(pack_path), DocStatus::Ok);
        h2 = async_pack.put(makeTileKey(0, 1, 2), b2);
        h3 = async_pack.put(makeTileKey(0, 1, 3), b3);
        ASSERT_EQ(async_pack.flush(), DocStatus::Ok);

        std::vector<std::uint8_t> out;
        ASSERT_TRUE(async_pack.get(h1, out));
        EXPECT_EQ(out, b1);
        ASSERT_TRUE(async_pack.get(h2, out));
        EXPECT_EQ(out, b2);
        ASSERT_TRUE(async_pack.get(h3, out));
        EXPECT_EQ(out, b3);
    }

    // Les handles produits par AsyncTilePack doivent être identiques à ceux d'un ajout TilePack.
    EXPECT_EQ(h2, TilePack::kHeaderSize + b1.size());
    EXPECT_EQ(h3, h2 + TilePack::kHeaderSize + b2.size());

    TilePack verify_pack;
    ASSERT_EQ(verify_pack.open(pack_path), DocStatus::Ok);
    std::vector<std::uint8_t> out;
    ASSERT_TRUE(verify_pack.get(h1, out));
    EXPECT_EQ(out, b1);
    ASSERT_TRUE(verify_pack.get(h2, out));
    EXPECT_EQ(out, b2);
    ASSERT_TRUE(verify_pack.get(h3, out));
    EXPECT_EQ(out, b3);
}

TEST(AsyncTilePackTest, CorruptedBlockOnDiskReturnsFalseAndPreservesOut) {
    test::TempDir dir;
    const std::string pack_path = dir.file("corrupt.pack");

    const auto b1 = makeBlock(7, 512);
    const auto b2 = makeBlock(9, 512);
    ColdHandle h1 = 0;
    ColdHandle h2 = 0;

    {
        AsyncTilePack pack;
        ASSERT_EQ(pack.open(pack_path), DocStatus::Ok);
        h1 = pack.put(makeTileKey(1, 0, 0), b1);
        h2 = pack.put(makeTileKey(1, 0, 1), b2);
        ASSERT_EQ(pack.flush(), DocStatus::Ok);
    }

    // Corrompt un octet dans les données du premier bloc sur disque.
    const int fd = ::open(pack_path.c_str(), O_RDWR);
    ASSERT_GE(fd, 0);
    std::uint8_t byte = 0;
    const off_t corrupt_offset = static_cast<off_t>(h1 + AsyncTilePack::kHeaderSize + 20);
    ASSERT_EQ(::pread(fd, &byte, 1, corrupt_offset), 1);
    byte ^= 0xFFu;
    ASSERT_EQ(::pwrite(fd, &byte, 1, corrupt_offset), 1);
    ::close(fd);

    AsyncTilePack pack;
    ASSERT_EQ(pack.open(pack_path), DocStatus::Ok);
    std::vector<std::uint8_t> out = {42};
    EXPECT_FALSE(pack.get(h1, out));
    EXPECT_EQ(out, std::vector<std::uint8_t>({42}));

    // Un handle hors bornes renvoie aussi false sans modifier out.
    EXPECT_FALSE(pack.get(pack.fileSize() + 16, out));
    EXPECT_EQ(out, std::vector<std::uint8_t>({42}));

    // Le deuxième bloc reste sain.
    EXPECT_TRUE(pack.get(h2, out));
    EXPECT_EQ(out, b2);
}

TEST(AsyncTilePackTest, PutDoesNotBlockBehindSlowIoWorkerTask) {
    test::TempDir dir;
    const std::string pack_path = dir.file("nonblocking.pack");

    IoWorker worker;
    AsyncTilePack pack(worker);
    ASSERT_EQ(pack.open(pack_path), DocStatus::Ok);

    // Injecte une tâche lente de 80 ms dans l'IoWorker avant les put().
    ASSERT_TRUE(worker.post([]() {
        std::this_thread::sleep_for(std::chrono::milliseconds(80));
    }));

    constexpr std::size_t kPutCount = 100;
    std::vector<std::vector<std::uint8_t>> blocks;
    blocks.reserve(kPutCount);
    for (std::size_t i = 0; i < kPutCount; ++i) {
        blocks.push_back(makeBlock(static_cast<std::uint32_t>(i), 4096));
    }

    std::vector<ColdHandle> handles;
    handles.reserve(kPutCount);

    const auto t0 = std::chrono::steady_clock::now();
    for (std::size_t i = 0; i < kPutCount; ++i) {
        handles.push_back(pack.put(makeTileKey(0, static_cast<std::uint16_t>(i), 0), blocks[i]));
    }
    const auto t1 = std::chrono::steady_clock::now();
    const auto elapsed_us = std::chrono::duration_cast<std::chrono::microseconds>(t1 - t0).count();

    EXPECT_LT(elapsed_us, 5000) << "100 put() ont pris " << elapsed_us << " us";

    ASSERT_EQ(pack.flush(), DocStatus::Ok);

    TilePack verify;
    ASSERT_EQ(verify.open(pack_path), DocStatus::Ok);
    for (std::size_t i = 0; i < kPutCount; ++i) {
        std::vector<std::uint8_t> out;
        ASSERT_TRUE(verify.get(handles[i], out));
        EXPECT_EQ(out, blocks[i]);
    }
}

TEST(AsyncTilePackTest, ClosedPackThrowsOnPutAndFailsFlush) {
    AsyncTilePack pack;
    EXPECT_FALSE(pack.isOpen());
    EXPECT_EQ(pack.flush(), DocStatus::IoError);
    EXPECT_THROW(pack.put(makeTileKey(0, 0, 0), {1, 2, 3}), std::runtime_error);
}

} // namespace
} // namespace esquisse
