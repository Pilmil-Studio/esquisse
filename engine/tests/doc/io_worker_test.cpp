#include "doc/io_worker.hpp"
#include "doc/journal.hpp"
#include "doc/tile_pack.hpp"
#include "test_temp_dir.hpp"

#include <atomic>
#include <cstdint>
#include <gtest/gtest.h>
#include <vector>

namespace esquisse {
namespace {

TEST(IoWorkerTest, ExecutesTenThousandTasksInOrderAndStopsCleanly) {
    constexpr int kTaskCount = 10000;
    std::vector<int> observed;
    observed.reserve(kTaskCount);

    {
        IoWorker worker;
        for (int i = 0; i < kTaskCount; ++i) {
            ASSERT_TRUE(worker.post([&observed, i]() { observed.push_back(i); }));
        }
        worker.stop();
        // Après stop(), aucun nouveau travail n'est accepté.
        EXPECT_FALSE(worker.post([]() {}));
        // stop() est idempotent.
        worker.stop();
    }

    ASSERT_EQ(observed.size(), static_cast<std::size_t>(kTaskCount));
    for (int i = 0; i < kTaskCount; ++i) {
        EXPECT_EQ(observed[static_cast<std::size_t>(i)], i);
    }
}

TEST(IoWorkerTest, DrivesJournalAndTilePackFromIoThread) {
    test::TempDir dir;
    const std::string jpath = dir.file("journal.bin");
    const std::string ppath = dir.file("tiles.pack");

    JournalWriter journal;
    TilePack pack;
    std::atomic<ColdHandle> handle{0};

    {
        IoWorker worker;
        ASSERT_TRUE(worker.post([&]() {
            ASSERT_EQ(journal.open(jpath), DocStatus::Ok);
            ASSERT_EQ(pack.open(ppath), DocStatus::Ok);
        }));
        ASSERT_TRUE(worker.post([&]() {
            ASSERT_EQ(journal.append(RecordType::STROKE_BEGIN, 1, {1, 2}), DocStatus::Ok);
            ASSERT_EQ(journal.append(RecordType::STROKE_END, 2, {3, 4}), DocStatus::Ok);
            handle.store(pack.put(makeTileKey(0, 0, 0), {10, 20, 30}));
            ASSERT_EQ(pack.flush(), DocStatus::Ok);
        }));
        ASSERT_TRUE(worker.post([&]() {
            journal.close();
            pack.close();
        }));
        worker.stop();
    }

    const JournalReadResult jr = JournalReader::readFrom(jpath, 0);
    ASSERT_EQ(jr.status, DocStatus::Ok);
    ASSERT_EQ(jr.records.size(), 2u);
    EXPECT_EQ(jr.records[0].seq, 1u);
    EXPECT_EQ(jr.records[1].seq, 2u);

    TilePack verify_pack;
    ASSERT_EQ(verify_pack.open(ppath), DocStatus::Ok);
    std::vector<std::uint8_t> out;
    ASSERT_TRUE(verify_pack.get(handle.load(), out));
    EXPECT_EQ(out, (std::vector<std::uint8_t>{10, 20, 30}));
}

} // namespace
} // namespace esquisse
