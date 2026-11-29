#include "doc/checkpointer.hpp"

#include "doc/posix_io.hpp"
#include "doc/tile_pack.hpp"

namespace esquisse {

namespace {

inline constexpr const char* kJournalFileName = "journal.bin";

void invokeStep(const CheckpointFaultHook& hook, CheckpointStep step) {
    if (hook) {
        hook(step);
    }
}

} // namespace

DocStatus Checkpointer::run(
    const std::string& doc_dir,
    const DocState& base_state,
    std::uint64_t new_seq,
    const std::vector<DirtyTile>& dirty_tiles,
    DocState& committed_state,
    const CheckpointFaultHook& fault_hook) {
    DocState next_state = base_state;
    if (next_state.pack_filename.empty()) {
        next_state.pack_filename = "tiles.pack";
    }
    next_state.seq = new_seq;

    invokeStep(fault_hook, CheckpointStep::BeforePackAppend);

    if (!dirty_tiles.empty()) {
        TilePack pack;
        const std::string pack_path = detail::joinPath(doc_dir, next_state.pack_filename);
        const DocStatus open_status = pack.open(pack_path);
        if (open_status != DocStatus::Ok) {
            return open_status;
        }

        for (const auto& dt : dirty_tiles) {
            const ColdHandle handle = pack.put(dt.key, dt.block);
            next_state.tile_index[dt.key] = handle;
        }

        invokeStep(fault_hook, CheckpointStep::AfterPackAppend);

        const DocStatus flush_status = pack.flush();
        pack.close();
        if (flush_status != DocStatus::Ok) {
            return flush_status;
        }
    } else {
        invokeStep(fault_hook, CheckpointStep::AfterPackAppend);
    }

    invokeStep(fault_hook, CheckpointStep::AfterPackFsync);

    const DocStatus state_status = saveDocStateAtomicWithHook(doc_dir, next_state, fault_hook);
    if (state_status != DocStatus::Ok) {
        return state_status;
    }

    committed_state = std::move(next_state);
    return DocStatus::Ok;
}

DocStatus Checkpointer::run(
    AsyncTilePack& pack,
    const std::string& doc_dir,
    const DocState& base_state,
    std::uint64_t new_seq,
    const std::vector<DirtyTile>& dirty_tiles,
    DocState& committed_state,
    const CheckpointFaultHook& fault_hook) {
    DocState next_state = base_state;
    if (next_state.pack_filename.empty()) {
        next_state.pack_filename = "tiles.pack";
    }
    next_state.seq = new_seq;

    invokeStep(fault_hook, CheckpointStep::BeforePackAppend);
    if (!pack.isOpen()) {
        return DocStatus::IoError;
    }
    for (const auto& dt : dirty_tiles) {
        next_state.tile_index[dt.key] = pack.put(dt.key, dt.block);
    }
    invokeStep(fault_hook, CheckpointStep::AfterPackAppend);

    const DocStatus flush_status = pack.flush();
    if (flush_status != DocStatus::Ok) {
        return flush_status;
    }
    invokeStep(fault_hook, CheckpointStep::AfterPackFsync);

    const DocStatus state_status = saveDocStateAtomicWithHook(doc_dir, next_state, fault_hook);
    if (state_status != DocStatus::Ok) {
        return state_status;
    }
    committed_state = std::move(next_state);
    return DocStatus::Ok;
}

OpenDocumentResult openDocument(const std::string& doc_dir) {
    OpenDocumentResult res;
    res.status = loadDocState(doc_dir, res.state);
    if (res.status != DocStatus::Ok) {
        return res;
    }

    const std::string journal_path = detail::joinPath(doc_dir, kJournalFileName);
    JournalReadResult jres = JournalReader::readAfter(journal_path, res.state.seq);
    if (jres.status == DocStatus::NotFound) {
        res.status = DocStatus::Ok;
        return res;
    }
    if (jres.status != DocStatus::Ok) {
        res.status = jres.status;
        return res;
    }

    res.pending_journal = std::move(jres.records);
    res.journal_valid_end_offset = jres.valid_end_offset;
    res.journal_stopped_on_corruption = jres.stopped_on_corruption;
    res.status = DocStatus::Ok;
    return res;
}

} // namespace esquisse
