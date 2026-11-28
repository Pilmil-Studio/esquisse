#include "doc/checkpointer.hpp"
#include "doc/compactor.hpp"
#include "doc/journal.hpp"
#include "doc/tile_pack.hpp"
#include "test_temp_dir.hpp"

#include <array>
#include <cstdint>
#include <gtest/gtest.h>
#include <stdexcept>
#include <sys/stat.h>
#include <vector>

namespace esquisse {
namespace {

struct SimulatedCrash : public std::runtime_error {
    SimulatedCrash() : std::runtime_error("Panne simulée") {}
};

std::vector<std::uint8_t> makeTileData(std::uint8_t tag, std::size_t len) {
    std::vector<std::uint8_t> v(len);
    for (std::size_t i = 0; i < len; ++i) {
        v[i] = static_cast<std::uint8_t>((tag * 17 + i) & 0xFFu);
    }
    return v;
}

TEST(CheckpointRecoveryTest, FaultInjectionAtEveryStepProducesConsistentState) {
    const std::array<CheckpointStep, 8> all_steps = {
        CheckpointStep::BeforePackAppend,
        CheckpointStep::AfterPackAppend,
        CheckpointStep::AfterPackFsync,
        CheckpointStep::BeforeStateTmpWrite,
        CheckpointStep::AfterStateTmpWrite,
        CheckpointStep::AfterStateTmpFsync,
        CheckpointStep::AfterStateRename,
        CheckpointStep::AfterDirFsync,
    };

    const TileKey kTile1 = makeTileKey(0, 0, 0);
    const TileKey kTile2 = makeTileKey(0, 1, 0);
    const std::vector<std::uint8_t> old_t1 = makeTileData(1, 256);
    const std::vector<std::uint8_t> new_t1 = makeTileData(2, 300);
    const std::vector<std::uint8_t> new_t2 = makeTileData(3, 512);

    for (const CheckpointStep fail_step : all_steps) {
        test::TempDir dir;

        // 1. État initial + premier checkpoint à seq=2.
        DocState initial_state;
        initial_state.canvas_width = 1024;
        initial_state.canvas_height = 1024;
        initial_state.layers = {LayerState{1, 0, 1.0f, 0, true, false, false}};

        DocState old_committed;
        ASSERT_EQ(
            Checkpointer::run(
                dir.path(),
                initial_state,
                2,
                {DirtyTile{kTile1, old_t1}},
                old_committed),
            DocStatus::Ok);

        // 2. Journalise les enregistrements 1..5.
        JournalWriter jw;
        ASSERT_EQ(jw.open(dir.file("journal.bin")), DocStatus::Ok);
        ASSERT_EQ(jw.append(RecordType::STROKE_BEGIN, 1, {1}), DocStatus::Ok);
        ASSERT_EQ(jw.append(RecordType::STROKE_END, 2, {2}), DocStatus::Ok);
        ASSERT_EQ(jw.append(RecordType::STROKE_BEGIN, 3, {3}), DocStatus::Ok);
        ASSERT_EQ(jw.append(RecordType::STROKE_SAMPLES, 4, {4}), DocStatus::Ok);
        ASSERT_EQ(jw.append(RecordType::STROKE_END, 5, {5}), DocStatus::Ok);
        jw.close();

        // 3. Lance un checkpoint vers seq=4 avec panne injectée à `fail_step`.
        DocState candidate = old_committed;
        candidate.layers.push_back(LayerState{2, 1, 0.5f, 1, true, false, false});
        DocState new_committed;

        EXPECT_THROW(
            Checkpointer::run(
                dir.path(),
                candidate,
                4,
                {DirtyTile{kTile1, new_t1}, DirtyTile{kTile2, new_t2}},
                new_committed,
                [fail_step](CheckpointStep step) {
                    if (step == fail_step) {
                        throw SimulatedCrash();
                    }
                }),
            SimulatedCrash);

        // 4. Réouverture : l'état est soit exactement l'ancien, soit exactement le nouveau.
        const OpenDocumentResult reopened = openDocument(dir.path());
        ASSERT_EQ(reopened.status, DocStatus::Ok);

        TilePack pack;
        ASSERT_EQ(pack.open(dir.file(reopened.state.pack_filename)), DocStatus::Ok);

        const bool before_rename =
            (fail_step != CheckpointStep::AfterStateRename &&
             fail_step != CheckpointStep::AfterDirFsync);

        if (before_rename) {
            EXPECT_EQ(reopened.state.seq, 2u);
            EXPECT_EQ(reopened.state.layers.size(), 1u);
            EXPECT_EQ(reopened.state.tile_index.size(), 1u);
            ASSERT_EQ(reopened.state.tile_index.count(kTile1), 1u);

            std::vector<std::uint8_t> block;
            ASSERT_TRUE(pack.get(reopened.state.tile_index.at(kTile1), block));
            EXPECT_EQ(block, old_t1);

            ASSERT_EQ(reopened.pending_journal.size(), 3u);
            EXPECT_EQ(reopened.pending_journal[0].seq, 3u);
            EXPECT_EQ(reopened.pending_journal[1].seq, 4u);
            EXPECT_EQ(reopened.pending_journal[2].seq, 5u);
        } else {
            EXPECT_EQ(reopened.state.seq, 4u);
            EXPECT_EQ(reopened.state.layers.size(), 2u);
            EXPECT_EQ(reopened.state.tile_index.size(), 2u);

            std::vector<std::uint8_t> block1;
            std::vector<std::uint8_t> block2;
            ASSERT_TRUE(pack.get(reopened.state.tile_index.at(kTile1), block1));
            ASSERT_TRUE(pack.get(reopened.state.tile_index.at(kTile2), block2));
            EXPECT_EQ(block1, new_t1);
            EXPECT_EQ(block2, new_t2);

            ASSERT_EQ(reopened.pending_journal.size(), 1u);
            EXPECT_EQ(reopened.pending_journal[0].seq, 5u);
        }
    }
}

TEST(CompactorTest, RewritesReferencedTilesAndShrinksPack) {
    test::TempDir dir;
    DocState state;
    state.canvas_width = 2048;
    state.canvas_height = 2048;

    const TileKey k1 = makeTileKey(0, 0, 0);
    const TileKey k2 = makeTileKey(0, 1, 0);
    const TileKey k3 = makeTileKey(0, 2, 0);

    // Ajoute plusieurs générations obsolètes pour que >50 % du pack soit obsolète.
    for (int round = 1; round <= 5; ++round) {
        std::vector<DirtyTile> dirty = {
            DirtyTile{k1, makeTileData(static_cast<std::uint8_t>(round), 512)},
            DirtyTile{k2, makeTileData(static_cast<std::uint8_t>(round + 10), 512)},
            DirtyTile{k3, makeTileData(static_cast<std::uint8_t>(round + 20), 512)},
        };
        DocState next;
        ASSERT_EQ(Checkpointer::run(dir.path(), state, static_cast<std::uint64_t>(round), dirty, next),
                  DocStatus::Ok);
        state = std::move(next);
    }

    const std::string old_pack_path = dir.file(state.pack_filename);
    struct stat st_before {};
    ASSERT_EQ(::stat(old_pack_path.c_str(), &st_before), 0);

    CompactionStats stats;
    ASSERT_EQ(analyzeTilePack(dir.path(), state, stats), DocStatus::Ok);
    EXPECT_TRUE(stats.should_compact);
    EXPECT_GT(stats.obsolete_bytes * 2, stats.total_file_bytes);

    ASSERT_EQ(compactTilePack(dir.path(), state), DocStatus::Ok);

    // L'ancien fichier doit avoir été supprimé après la bascule.
    struct stat st_old {};
    EXPECT_NE(::stat(old_pack_path.c_str(), &st_old), 0);

    const std::string new_pack_path = dir.file(state.pack_filename);
    struct stat st_after {};
    ASSERT_EQ(::stat(new_pack_path.c_str(), &st_after), 0);
    EXPECT_LT(st_after.st_size, st_before.st_size);

    // Toutes les tuiles référencées se relisent identiques après réouverture.
    const OpenDocumentResult reopened = openDocument(dir.path());
    ASSERT_EQ(reopened.status, DocStatus::Ok);
    EXPECT_EQ(reopened.state.pack_filename, state.pack_filename);

    TilePack pack;
    ASSERT_EQ(pack.open(dir.file(reopened.state.pack_filename)), DocStatus::Ok);
    std::vector<std::uint8_t> block;
    ASSERT_TRUE(pack.get(reopened.state.tile_index.at(k1), block));
    EXPECT_EQ(block, makeTileData(5, 512));
    ASSERT_TRUE(pack.get(reopened.state.tile_index.at(k2), block));
    EXPECT_EQ(block, makeTileData(15, 512));
    ASSERT_TRUE(pack.get(reopened.state.tile_index.at(k3), block));
    EXPECT_EQ(block, makeTileData(25, 512));
}

} // namespace
} // namespace esquisse
