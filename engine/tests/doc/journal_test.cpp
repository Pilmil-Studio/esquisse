#include "doc/crc32.hpp"
#include "doc/journal.hpp"
#include "test_temp_dir.hpp"

#include <array>
#include <cstdint>
#include <fcntl.h>
#include <gtest/gtest.h>
#include <sys/stat.h>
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

} // namespace
} // namespace esquisse
