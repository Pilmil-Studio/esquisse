#include "doc/compactor.hpp"

#include "doc/checkpointer.hpp"
#include "doc/posix_io.hpp"
#include "doc/tile_pack.hpp"

#include <cerrno>
#include <fcntl.h>
#include <map>
#include <unistd.h>
#include <vector>

namespace esquisse {

namespace {

std::string chooseNextPackFilename(const std::string& current) {
    if (current == "tiles.pack") {
        return "tiles.tmp";
    }
    return "tiles.pack";
}

} // namespace

DocStatus analyzeTilePack(
    const std::string& doc_dir,
    const DocState& state,
    CompactionStats& out) {
    out = CompactionStats{};
    const std::string pack_name = state.pack_filename.empty() ? "tiles.pack" : state.pack_filename;
    const std::string pack_path = detail::joinPath(doc_dir, pack_name);

    int fd = -1;
    do {
        fd = ::open(pack_path.c_str(), O_RDONLY);
    } while (fd < 0 && errno == EINTR);

    if (fd < 0) {
        if (errno == ENOENT && state.tile_index.empty()) {
            return DocStatus::Ok;
        }
        return (errno == ENOENT) ? DocStatus::NotFound : DocStatus::IoError;
    }
    ::close(fd);

    TilePack pack;
    const DocStatus open_status = pack.open(pack_path);
    if (open_status != DocStatus::Ok) {
        return open_status;
    }

    out.total_file_bytes = pack.fileSize();
    std::uint64_t live = 0;
    for (const auto& [key, handle] : state.tile_index) {
        (void)key;
        std::uint32_t block_len = 0;
        if (!pack.readEntrySize(handle, block_len)) {
            return DocStatus::Corrupted;
        }
        live += TilePack::kHeaderSize + static_cast<std::uint64_t>(block_len);
    }

    out.live_bytes = live;
    out.obsolete_bytes = (out.total_file_bytes > live) ? (out.total_file_bytes - live) : 0;
    out.should_compact = (out.total_file_bytes > 0) && (out.obsolete_bytes * 2 > out.total_file_bytes);
    return DocStatus::Ok;
}

DocStatus compactTilePack(
    const std::string& doc_dir,
    DocState& state,
    const CheckpointFaultHook& fault_hook) {
    const std::string old_pack_name = state.pack_filename.empty() ? "tiles.pack" : state.pack_filename;
    const std::string new_pack_name = chooseNextPackFilename(old_pack_name);

    const std::string old_pack_path = detail::joinPath(doc_dir, old_pack_name);
    const std::string new_pack_path = detail::joinPath(doc_dir, new_pack_name);

    // Nettoie un éventuel fichier temporaire orphelin issu d'un compactage interrompu.
    ::unlink(new_pack_path.c_str());

    TilePack new_pack;
    const DocStatus new_open = new_pack.open(new_pack_path);
    if (new_open != DocStatus::Ok) {
        return new_open;
    }

    std::map<TileKey, ColdHandle> new_index;
    if (!state.tile_index.empty()) {
        TilePack old_pack;
        const DocStatus old_open = old_pack.open(old_pack_path);
        if (old_open != DocStatus::Ok) {
            new_pack.close();
            ::unlink(new_pack_path.c_str());
            return old_open;
        }

        std::vector<std::uint8_t> block;
        for (const auto& [key, old_handle] : state.tile_index) {
            TileKey read_key = 0;
            if (!old_pack.getWithKey(old_handle, read_key, block) || read_key != key) {
                old_pack.close();
                new_pack.close();
                ::unlink(new_pack_path.c_str());
                return DocStatus::Corrupted;
            }
            const ColdHandle new_handle = new_pack.put(key, block);
            new_index[key] = new_handle;
        }
        old_pack.close();
    }

    const DocStatus flush_status = new_pack.flush();
    new_pack.close();
    if (flush_status != DocStatus::Ok) {
        ::unlink(new_pack_path.c_str());
        return flush_status;
    }

    DocState next_state = state;
    next_state.tile_index = std::move(new_index);
    next_state.pack_filename = new_pack_name;

    DocState committed_state;
    const DocStatus ckpt_status = Checkpointer::run(
        doc_dir, next_state, next_state.seq, {}, committed_state, fault_hook);
    if (ckpt_status != DocStatus::Ok) {
        return ckpt_status;
    }

    // L'ancien fichier n'est supprimé qu'après la bascule atomique du checkpoint.
    ::unlink(old_pack_path.c_str());
    detail::fsyncDir(doc_dir);

    state = std::move(committed_state);
    return DocStatus::Ok;
}

} // namespace esquisse
