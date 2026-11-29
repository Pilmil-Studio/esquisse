#include "doc/crc32.hpp"
#include "doc/journal.hpp"
#include "doc/posix_io.hpp"
#include "test_temp_dir.hpp"

#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <fcntl.h>
#include <gtest/gtest.h>
#include <mutex>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>
#include <vector>

namespace esquisse {
namespace {

std::uint64_t fileSize(const std::string& path) {
    struct stat st {};
    EXPECT_EQ(::stat(path.c_str(), &st), 0);
    return static_cast<std::uint64_t>(st.st_size);
}

std::vector<std::uint8_t> readFileBytes(const std::string& path) {
    const int fd = ::open(path.c_str(), O_RDONLY);
    EXPECT_GE(fd, 0);
    const std::uint64_t sz = fileSize(path);
    std::vector<std::uint8_t> out(static_cast<std::size_t>(sz));
    std::size_t pos = 0;
    while (pos < out.size()) {
        const ssize_t n = ::read(fd, out.data() + pos, out.size() - pos);
        EXPECT_GT(n, 0);
        pos += static_cast<std::size_t>(n);
    }
    ::close(fd);
    return out;
}

void writeFileBytes(const std::string& path, const std::vector<std::uint8_t>& bytes) {
    const int fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
    ASSERT_GE(fd, 0);
    std::size_t pos = 0;
    while (pos < bytes.size()) {
        const ssize_t n = ::write(fd, bytes.data() + pos, bytes.size() - pos);
        ASSERT_GT(n, 0);
        pos += static_cast<std::size_t>(n);
    }
    ::close(fd);
}

TEST(Crc32Test, StandardIeeeVectorAndIncremental) {
    const char* msg = "123456789";
    EXPECT_EQ(crc32(msg, 9), 0xCBF43926u);
    EXPECT_EQ(crc32(nullptr, 0), 0u);

    std::uint32_t inc = crc32Update(0u, msg, 4);
    inc = crc32Update(inc, msg + 4, 5);
    EXPECT_EQ(inc, 0xCBF43926u);
}

TEST(JournalTest, RoundTripAllRecordTypes) {
    test::TempDir dir;
    const std::string jpath = dir.file("journal.bin");

    const std::array<RecordType, 10> all_types = {
        RecordType::STROKE_BEGIN,
        RecordType::STROKE_SAMPLES,
        RecordType::STROKE_END,
        RecordType::STROKE_CANCEL,
        RecordType::UNDO,
        RecordType::REDO,
        RecordType::LAYER_OP,
        RecordType::FILL,
        RecordType::IMPORT,
        RecordType::TRANSFORM,
    };

    std::vector<JournalRecord> expected;
    JournalWriter writer;
    ASSERT_EQ(writer.open(jpath), DocStatus::Ok);

    std::uint64_t seq = 1;
    for (std::size_t i = 0; i < all_types.size(); ++i) {
        std::vector<std::uint8_t> payload(i * 7);
        for (std::size_t j = 0; j < payload.size(); ++j) {
            payload[j] = static_cast<std::uint8_t>((i * 31 + j) & 0xFFu);
        }
        ASSERT_EQ(writer.append(all_types[i], seq, payload), DocStatus::Ok);
        expected.push_back(JournalRecord{all_types[i], seq, payload});
        ++seq;
    }

    // Une séquence non strictement croissante doit être refusée.
    EXPECT_EQ(writer.append(RecordType::UNDO, seq - 1, {}), DocStatus::InvalidArgument);
    EXPECT_EQ(writer.append(RecordType::UNDO, 1, {}), DocStatus::InvalidArgument);
    writer.close();

    const JournalReadResult all_res = JournalReader::readFrom(jpath, 0);
    ASSERT_EQ(all_res.status, DocStatus::Ok);
    EXPECT_FALSE(all_res.stopped_on_corruption);
    EXPECT_TRUE(all_res.has_valid_record);
    EXPECT_EQ(all_res.valid_end_offset, fileSize(jpath));
    EXPECT_EQ(all_res.records, expected);

    const JournalReadResult from_5 = JournalReader::readFrom(jpath, 5);
    ASSERT_EQ(from_5.status, DocStatus::Ok);
    ASSERT_EQ(from_5.records.size(), 6u);
    EXPECT_EQ(from_5.records.front().seq, 5u);

    const JournalReadResult after_5 = JournalReader::readAfter(jpath, 5);
    ASSERT_EQ(after_5.status, DocStatus::Ok);
    ASSERT_EQ(after_5.records.size(), 5u);
    EXPECT_EQ(after_5.records.front().seq, 6u);
}

TEST(JournalTest, TruncatedAtEveryByteOfLastRecord) {
    test::TempDir dir;
    const std::string jpath = dir.file("journal.bin");

    JournalWriter writer;
    ASSERT_EQ(writer.open(jpath), DocStatus::Ok);
    ASSERT_EQ(writer.append(RecordType::STROKE_BEGIN, 1, {1, 2, 3}), DocStatus::Ok);
    ASSERT_EQ(writer.append(RecordType::STROKE_SAMPLES, 2, {4, 5, 6, 7, 8}), DocStatus::Ok);
    const std::uint64_t prefix_end = fileSize(jpath);
    ASSERT_EQ(writer.append(RecordType::STROKE_END, 3, {9, 10, 11, 12, 13, 14}), DocStatus::Ok);
    writer.close();

    const std::vector<std::uint8_t> full_bytes = readFileBytes(jpath);
    ASSERT_GT(full_bytes.size(), prefix_end);

    for (std::size_t cut_len = prefix_end + 1; cut_len < full_bytes.size(); ++cut_len) {
        const std::string cut_path = dir.file("cut.bin");
        std::vector<std::uint8_t> truncated(full_bytes.begin(), full_bytes.begin() + cut_len);
        writeFileBytes(cut_path, truncated);

        const JournalReadResult res = JournalReader::readFrom(cut_path, 0);
        ASSERT_EQ(res.status, DocStatus::Ok) << "cut_len=" << cut_len;
        EXPECT_TRUE(res.stopped_on_corruption) << "cut_len=" << cut_len;
        EXPECT_EQ(res.valid_end_offset, prefix_end) << "cut_len=" << cut_len;
        ASSERT_EQ(res.records.size(), 2u) << "cut_len=" << cut_len;
        EXPECT_EQ(res.records[0].seq, 1u);
        EXPECT_EQ(res.records[1].seq, 2u);
    }
}

TEST(JournalTest, ReopenAfterTornTailKeepsNewRecordsReadable) {
    test::TempDir dir;
    const std::string jpath = dir.file("journal.bin");
    {
        JournalWriter writer;
        ASSERT_EQ(writer.open(jpath), DocStatus::Ok);
        ASSERT_EQ(writer.append(RecordType::STROKE_BEGIN, 1, {1, 2, 3}), DocStatus::Ok);
        ASSERT_EQ(writer.append(RecordType::STROKE_END, 2, {4, 5}), DocStatus::Ok);
    }
    // Arrêt brutal simulé : un enregistrement à moitié écrit en fin de fichier.
    {
        const int fd = ::open(jpath.c_str(), O_WRONLY | O_APPEND);
        ASSERT_GE(fd, 0);
        const std::uint8_t torn[] = {40, 0, 0, 0, 1, 3, 0};
        ASSERT_EQ(::write(fd, torn, sizeof(torn)), static_cast<ssize_t>(sizeof(torn)));
        ::close(fd);
    }
    // Reprise : les enregistrements écrits après la reprise doivent rester lisibles.
    {
        JournalWriter writer;
        ASSERT_EQ(writer.open(jpath), DocStatus::Ok);
        ASSERT_EQ(writer.append(RecordType::STROKE_BEGIN, 3, {6}), DocStatus::Ok);
        ASSERT_EQ(writer.append(RecordType::STROKE_END, 4, {7}), DocStatus::Ok);
    }
    const JournalReadResult res = JournalReader::readFrom(jpath, 0);
    ASSERT_EQ(res.status, DocStatus::Ok);
    ASSERT_EQ(res.records.size(), 4u);
    EXPECT_EQ(res.records[2].seq, 3u);
    EXPECT_EQ(res.records[3].seq, 4u);
    EXPECT_FALSE(res.stopped_on_corruption);
}

TEST(JournalTest, CorruptedByteInMiddleStopsBeforeCorruptedRecord) {
    test::TempDir dir;
    const std::string jpath = dir.file("journal.bin");

    JournalWriter writer;
    ASSERT_EQ(writer.open(jpath), DocStatus::Ok);
    ASSERT_EQ(writer.append(RecordType::STROKE_BEGIN, 10, {1, 2, 3, 4}), DocStatus::Ok);
    const std::uint64_t end_rec1 = fileSize(jpath);
    ASSERT_EQ(writer.append(RecordType::FILL, 11, {10, 20, 30, 40, 50, 60}), DocStatus::Ok);
    const std::uint64_t end_rec2 = fileSize(jpath);
    ASSERT_EQ(writer.append(RecordType::STROKE_END, 12, {7, 8}), DocStatus::Ok);
    writer.close();

    const std::vector<std::uint8_t> original = readFileBytes(jpath);
    // Modifie un octet au milieu du deuxième enregistrement (charge utile / seq / crc).
    for (std::uint64_t pos = end_rec1; pos < end_rec2; ++pos) {
        std::vector<std::uint8_t> mutated = original;
        mutated[static_cast<std::size_t>(pos)] ^= 0x5Au;
        const std::string mpath = dir.file("mutated.bin");
        writeFileBytes(mpath, mutated);

        const JournalReadResult res = JournalReader::readFrom(mpath, 0);
        ASSERT_EQ(res.status, DocStatus::Ok) << "pos=" << pos;
        EXPECT_TRUE(res.stopped_on_corruption) << "pos=" << pos;
        EXPECT_EQ(res.valid_end_offset, end_rec1) << "pos=" << pos;
        ASSERT_EQ(res.records.size(), 1u) << "pos=" << pos;
        EXPECT_EQ(res.records[0].seq, 10u);
    }
}

TEST(JournalTest, AppendStrokeEndDoesNotBlockOnSlowSync) {
    test::TempDir dir;
    const std::string jpath = dir.file("journal.bin");

    JournalWriter writer;
    std::atomic<int> sync_count{0};
    constexpr auto kSyncDelay = std::chrono::milliseconds(100);

    writer.setSyncFnForTesting([&](int fd) {
        sync_count.fetch_add(1, std::memory_order_relaxed);
        std::this_thread::sleep_for(kSyncDelay);
        return detail::fdatasyncFd(fd);
    });

    ASSERT_EQ(writer.open(jpath), DocStatus::Ok);

    // Écrit un STROKE_BEGIN
    ASSERT_EQ(writer.append(RecordType::STROKE_BEGIN, 1, {1, 2, 3}), DocStatus::Ok);

    // Mesure le temps d'exécution de append(STROKE_END)
    const auto start = std::chrono::steady_clock::now();
    ASSERT_EQ(writer.append(RecordType::STROKE_END, 2, {4, 5, 6}), DocStatus::Ok);
    const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - start);

    // append ne doit pas être bloqué par les 100 ms de synchronisation lente
    EXPECT_LT(elapsed.count(), 40);

    writer.close();
    EXPECT_GE(sync_count.load(), 1);

    const JournalReadResult res = JournalReader::readFrom(jpath, 0);
    ASSERT_EQ(res.status, DocStatus::Ok);
    ASSERT_EQ(res.records.size(), 2u);
    EXPECT_EQ(res.records[0].type, RecordType::STROKE_BEGIN);
    EXPECT_EQ(res.records[1].type, RecordType::STROKE_END);
}

TEST(JournalTest, CoalescesMultiplePendingSyncRequests) {
    test::TempDir dir;
    const std::string jpath = dir.file("journal.bin");

    JournalWriter writer;
    std::atomic<int> sync_invocations{0};
    std::atomic<bool> first_sync_entered{false};
    std::mutex block_mutex;
    std::condition_variable block_cv;
    bool hold_sync = true;

    writer.setSyncFnForTesting([&](int fd) {
        const int count = sync_invocations.fetch_add(1, std::memory_order_relaxed);
        if (count == 0) {
            first_sync_entered.store(true, std::memory_order_release);
            std::unique_lock<std::mutex> lock(block_mutex);
            block_cv.wait(lock, [&] { return !hold_sync; });
        }
        return detail::fdatasyncFd(fd);
    });

    ASSERT_EQ(writer.open(jpath), DocStatus::Ok);

    // Déclenche la première synchronisation qui va bloquer dans sync_fn
    ASSERT_EQ(writer.append(RecordType::STROKE_END, 1, {1}), DocStatus::Ok);

    // Attend que le thread de fond soit entré dans la première synchronisation
    while (!first_sync_entered.load(std::memory_order_acquire)) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

    // Ajoute plusieurs STROKE_END pendant que la synchronisation est bloquée
    ASSERT_EQ(writer.append(RecordType::STROKE_END, 2, {2}), DocStatus::Ok);
    ASSERT_EQ(writer.append(RecordType::STROKE_END, 3, {3}), DocStatus::Ok);
    ASSERT_EQ(writer.append(RecordType::STROKE_END, 4, {4}), DocStatus::Ok);

    // Débloque la première synchronisation
    {
        std::lock_guard<std::mutex> lock(block_mutex);
        hold_sync = false;
    }
    block_cv.notify_all();

    // sync() attend que toutes les demandes en attente soient synchronisées
    ASSERT_EQ(writer.sync(), DocStatus::Ok);

    // Les requêtes 2, 3 et 4 doivent avoir été fusionnées en une seule synchronisation supplémentaire
    EXPECT_EQ(sync_invocations.load(), 2);

    writer.close();

    const JournalReadResult res = JournalReader::readFrom(jpath, 0);
    ASSERT_EQ(res.status, DocStatus::Ok);
    ASSERT_EQ(res.records.size(), 4u);
    for (std::size_t i = 0; i < 4; ++i) {
        EXPECT_EQ(res.records[i].seq, static_cast<std::uint64_t>(i + 1));
    }
}

TEST(JournalTest, CloseSynchronizesData) {
    test::TempDir dir;
    const std::string jpath = dir.file("journal.bin");

    std::atomic<int> sync_count{0};
    {
        JournalWriter writer;
        writer.setSyncFnForTesting([&](int fd) {
            sync_count.fetch_add(1, std::memory_order_relaxed);
            return detail::fdatasyncFd(fd);
        });

        ASSERT_EQ(writer.open(jpath), DocStatus::Ok);

        // Écrit sans STROKE_END (aucune synchro automatique en arrière-plan)
        ASSERT_EQ(writer.append(RecordType::STROKE_BEGIN, 1, {1, 2}), DocStatus::Ok);
        ASSERT_EQ(writer.append(RecordType::STROKE_SAMPLES, 2, {3, 4, 5}), DocStatus::Ok);

        EXPECT_EQ(sync_count.load(), 0);

        // La fermeture doit synchroniser les données écrites
        writer.close();
        EXPECT_GE(sync_count.load(), 1);
    }

    const JournalReadResult res = JournalReader::readFrom(jpath, 0);
    ASSERT_EQ(res.status, DocStatus::Ok);
    EXPECT_FALSE(res.stopped_on_corruption);
    ASSERT_EQ(res.records.size(), 2u);
    EXPECT_EQ(res.records[0].seq, 1u);
    EXPECT_EQ(res.records[1].seq, 2u);
}

TEST(JournalTest, SyncWaitsForInProgressSync) {
    test::TempDir dir;
    const std::string jpath = dir.file("journal.bin");

    JournalWriter writer;
    std::atomic<bool> in_sync{false};
    std::atomic<bool> sync_finished{false};

    writer.setSyncFnForTesting([&](int fd) {
        in_sync.store(true, std::memory_order_release);
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        in_sync.store(false, std::memory_order_release);
        sync_finished.store(true, std::memory_order_release);
        return detail::fdatasyncFd(fd);
    });

    ASSERT_EQ(writer.open(jpath), DocStatus::Ok);
    ASSERT_EQ(writer.append(RecordType::STROKE_END, 1, {42}), DocStatus::Ok);

    // Attendre que la synchro ait démarré
    while (!in_sync.load(std::memory_order_acquire) && !sync_finished.load(std::memory_order_acquire)) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

    // writer.sync() doit attendre la fin de la synchronisation en cours
    ASSERT_EQ(writer.sync(), DocStatus::Ok);
    EXPECT_TRUE(sync_finished.load(std::memory_order_acquire));
    EXPECT_FALSE(in_sync.load(std::memory_order_acquire));

    writer.close();
}

TEST(JournalTest, RecordOrderPreservedWithConcurrentBackgroundSync) {
    test::TempDir dir;
    const std::string jpath = dir.file("journal.bin");

    JournalWriter writer;
    writer.setSyncFnForTesting([&](int fd) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
        return detail::fdatasyncFd(fd);
    });

    ASSERT_EQ(writer.open(jpath), DocStatus::Ok);

    std::vector<JournalRecord> expected;
    std::uint64_t seq = 1;

    for (int stroke = 0; stroke < 20; ++stroke) {
        const std::vector<std::uint8_t> p_begin = {static_cast<std::uint8_t>(stroke), 1};
        ASSERT_EQ(writer.append(RecordType::STROKE_BEGIN, seq, p_begin), DocStatus::Ok);
        expected.push_back({RecordType::STROKE_BEGIN, seq, p_begin});
        ++seq;

        const std::vector<std::uint8_t> p_samples = {static_cast<std::uint8_t>(stroke), 2, 3};
        ASSERT_EQ(writer.append(RecordType::STROKE_SAMPLES, seq, p_samples), DocStatus::Ok);
        expected.push_back({RecordType::STROKE_SAMPLES, seq, p_samples});
        ++seq;

        const std::vector<std::uint8_t> p_end = {static_cast<std::uint8_t>(stroke), 4};
        ASSERT_EQ(writer.append(RecordType::STROKE_END, seq, p_end), DocStatus::Ok);
        expected.push_back({RecordType::STROKE_END, seq, p_end});
        ++seq;
    }

    writer.close();

    const JournalReadResult res = JournalReader::readFrom(jpath, 0);
    ASSERT_EQ(res.status, DocStatus::Ok);
    EXPECT_FALSE(res.stopped_on_corruption);
    EXPECT_EQ(res.records.size(), expected.size());
    EXPECT_EQ(res.records, expected);
}

} // namespace
} // namespace esquisse
