#include "doc/doc_state.hpp"

#include "doc/crc32.hpp"
#include "doc/posix_io.hpp"

#include <algorithm>
#include <cerrno>
#include <fcntl.h>
#include <unistd.h>

namespace esquisse {

namespace {

constexpr std::size_t kLayerSerializedBytesV1 = 4 + 4 + 4 + 4 + 1;
constexpr std::size_t kLayerSerializedMinBytesV2 = kLayerSerializedBytesV1 + 4;
constexpr std::size_t kTileEntrySerializedBytes = 8 + 8;

struct ScopedFd {
    int fd = -1;
    ~ScopedFd() {
        if (fd >= 0) {
            ::close(fd);
        }
    }
    void closeNow() {
        if (fd >= 0) {
            ::close(fd);
            fd = -1;
        }
    }
};

void invokeHook(const CheckpointFaultHook& hook, CheckpointStep step) {
    if (hook) {
        hook(step);
    }
}

} // namespace

std::vector<std::uint8_t> serializeDocState(const DocState& state) {
    std::size_t namesBytes = 0;
    for (const auto& layer : state.layers) {
        namesBytes += layer.name.size();
    }
    std::vector<std::uint8_t> buf;
    buf.reserve(64 + state.pack_filename.size() +
                state.layers.size() * kLayerSerializedMinBytesV2 + namesBytes +
                state.tile_index.size() * kTileEntrySerializedBytes);

    const bool hasMasks = std::any_of(state.tile_index.begin(), state.tile_index.end(),
        [](const auto& entry) { return isLayerMaskKey(entry.first); }) ||
        std::any_of(state.undo_history.begin(), state.undo_history.end(), [](const UndoEntryIndex& entry) {
            return std::any_of(entry.tiles.begin(), entry.tiles.end(),
                [](const UndoTileRef& tile) { return isLayerMaskKey(tile.key); });
        });
    detail::appendU8(buf, hasMasks ? kDocStateVersionWithMasks : kDocStateVersion);
    detail::appendU32Le(buf, state.canvas_width);
    detail::appendU32Le(buf, state.canvas_height);
    detail::appendU64Le(buf, state.seq);

    detail::appendU32Le(buf, static_cast<std::uint32_t>(state.pack_filename.size()));
    buf.insert(buf.end(), state.pack_filename.begin(), state.pack_filename.end());

    detail::appendU32Le(buf, static_cast<std::uint32_t>(state.layers.size()));
    for (const auto& layer : state.layers) {
        detail::appendU32Le(buf, layer.id);
        detail::appendU32Le(buf, static_cast<std::uint32_t>(layer.order));
        detail::appendF32Le(buf, layer.opacity);
        detail::appendU32Le(buf, static_cast<std::uint32_t>(layer.blend_mode));
        const std::uint8_t flags =
            (layer.visible ? 1u : 0u) |
            (layer.alpha_lock ? 2u : 0u) |
            (layer.clip ? 4u : 0u);
        detail::appendU8(buf, flags);
        detail::appendU32Le(buf, static_cast<std::uint32_t>(layer.name.size()));
        buf.insert(buf.end(), layer.name.begin(), layer.name.end());
    }

    detail::appendU32Le(buf, static_cast<std::uint32_t>(state.tile_index.size()));
    for (const auto& [key, handle] : state.tile_index) {
        detail::appendU64Le(buf, key);
        detail::appendU64Le(buf, handle);
    }

    detail::appendU32Le(buf, static_cast<std::uint32_t>(state.undo_history.size()));
    for (const auto& entry : state.undo_history) {
        detail::appendU32Le(buf, static_cast<std::uint32_t>(entry.tiles.size()));
        for (const auto& ref : entry.tiles) {
            detail::appendU64Le(buf, ref.key);
            detail::appendU64Le(buf, ref.handle);
        }
    }

    const std::uint32_t crc = crc32(buf.data(), buf.size());
    detail::appendU32Le(buf, crc);
    return buf;
}

DocStatus deserializeDocState(const std::uint8_t* data, std::size_t size, DocState& out) {
    if (data == nullptr || size < 1 + 4) {
        return DocStatus::Corrupted;
    }

    const std::size_t payload_size = size - 4;
    const std::uint32_t expected_crc = detail::decodeU32Le(data + payload_size);
    const std::uint32_t actual_crc = crc32(data, payload_size);
    if (actual_crc != expected_crc) {
        return DocStatus::Corrupted;
    }

    detail::ByteCursor cursor(data, payload_size);

    std::uint8_t version = 0;
    if (!cursor.readU8(version)) {
        return DocStatus::Corrupted;
    }
    if (version != kDocStateVersionV1 && version != kDocStateVersion && version != kDocStateVersionWithMasks) {
        return DocStatus::UnsupportedVersion;
    }

    DocState parsed;
    if (!cursor.readU32Le(parsed.canvas_width) ||
        !cursor.readU32Le(parsed.canvas_height) ||
        !cursor.readU64Le(parsed.seq)) {
        return DocStatus::Corrupted;
    }

    std::uint32_t pack_name_len = 0;
    if (!cursor.readU32Le(pack_name_len) || cursor.remaining() < pack_name_len) {
        return DocStatus::Corrupted;
    }
    parsed.pack_filename.resize(pack_name_len);
    if (pack_name_len > 0 && !cursor.readBytes(&parsed.pack_filename[0], pack_name_len)) {
        return DocStatus::Corrupted;
    }

    const std::size_t minLayerBytes =
        (version == kDocStateVersionV1) ? kLayerSerializedBytesV1 : kLayerSerializedMinBytesV2;
    std::uint32_t layer_count = 0;
    if (!cursor.readU32Le(layer_count) ||
        static_cast<std::size_t>(layer_count) > cursor.remaining() / minLayerBytes) {
        return DocStatus::Corrupted;
    }
    parsed.layers.resize(layer_count);
    for (std::uint32_t i = 0; i < layer_count; ++i) {
        auto& layer = parsed.layers[i];
        std::uint32_t raw_order = 0;
        std::uint32_t raw_blend = 0;
        std::uint8_t flags = 0;
        if (!cursor.readU32Le(layer.id) ||
            !cursor.readU32Le(raw_order) ||
            !cursor.readF32Le(layer.opacity) ||
            !cursor.readU32Le(raw_blend) ||
            !cursor.readU8(flags)) {
            return DocStatus::Corrupted;
        }
        if ((flags & ~0x07u) != 0u) {
            return DocStatus::Corrupted;
        }
        layer.order = static_cast<std::int32_t>(raw_order);
        layer.blend_mode = static_cast<std::int32_t>(raw_blend);
        layer.visible = (flags & 1u) != 0u;
        layer.alpha_lock = (flags & 2u) != 0u;
        layer.clip = (flags & 4u) != 0u;
        if (version >= 2u) {
            std::uint32_t name_len = 0;
            if (!cursor.readU32Le(name_len) || cursor.remaining() < name_len) {
                return DocStatus::Corrupted;
            }
            layer.name.resize(name_len);
            if (name_len > 0 && !cursor.readBytes(&layer.name[0], name_len)) {
                return DocStatus::Corrupted;
            }
        }
    }

    std::uint32_t tile_count = 0;
    if (!cursor.readU32Le(tile_count) ||
        static_cast<std::size_t>(tile_count) > cursor.remaining() / kTileEntrySerializedBytes) {
        return DocStatus::Corrupted;
    }
    for (std::uint32_t i = 0; i < tile_count; ++i) {
        TileKey key = 0;
        ColdHandle handle = 0;
        if (!cursor.readU64Le(key) || !cursor.readU64Le(handle) ||
            (isLayerMaskKey(key) && version < kDocStateVersionWithMasks)) {
            return DocStatus::Corrupted;
        }
        parsed.tile_index[key] = handle;
    }

    std::uint32_t undo_count = 0;
    if (!cursor.readU32Le(undo_count) ||
        static_cast<std::size_t>(undo_count) > cursor.remaining() / 4u) {
        return DocStatus::Corrupted;
    }
    parsed.undo_history.resize(undo_count);
    for (std::uint32_t i = 0; i < undo_count; ++i) {
        std::uint32_t ref_count = 0;
        if (!cursor.readU32Le(ref_count) ||
            static_cast<std::size_t>(ref_count) > cursor.remaining() / kTileEntrySerializedBytes) {
            return DocStatus::Corrupted;
        }
        auto& tiles = parsed.undo_history[i].tiles;
        tiles.resize(ref_count);
        for (std::uint32_t j = 0; j < ref_count; ++j) {
            if (!cursor.readU64Le(tiles[j].key) || !cursor.readU64Le(tiles[j].handle) ||
                (isLayerMaskKey(tiles[j].key) && version < kDocStateVersionWithMasks)) {
                return DocStatus::Corrupted;
            }
        }
    }

    if (cursor.remaining() != 0) {
        return DocStatus::Corrupted;
    }

    out = std::move(parsed);
    return DocStatus::Ok;
}

DocStatus saveDocStateAtomic(const std::string& doc_dir, const DocState& state) {
    return saveDocStateAtomicWithHook(doc_dir, state, {});
}

DocStatus saveDocStateAtomicWithHook(
    const std::string& doc_dir,
    const DocState& state,
    const CheckpointFaultHook& fault_hook) {
    const std::string tmp_path = detail::joinPath(doc_dir, kStateTmpFileName);
    const std::string final_path = detail::joinPath(doc_dir, kStateFileName);
    const std::vector<std::uint8_t> encoded = serializeDocState(state);

    invokeHook(fault_hook, CheckpointStep::BeforeStateTmpWrite);

    ScopedFd tmp_fd;
    do {
        tmp_fd.fd = ::open(tmp_path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
    } while (tmp_fd.fd < 0 && errno == EINTR);

    if (tmp_fd.fd < 0) {
        return DocStatus::IoError;
    }

    if (!detail::writeAll(tmp_fd.fd, encoded.data(), encoded.size())) {
        tmp_fd.closeNow();
        ::unlink(tmp_path.c_str());
        return DocStatus::IoError;
    }

    invokeHook(fault_hook, CheckpointStep::AfterStateTmpWrite);

    if (!detail::fsyncFd(tmp_fd.fd)) {
        tmp_fd.closeNow();
        ::unlink(tmp_path.c_str());
        return DocStatus::IoError;
    }
    tmp_fd.closeNow();

    invokeHook(fault_hook, CheckpointStep::AfterStateTmpFsync);

    if (::rename(tmp_path.c_str(), final_path.c_str()) != 0) {
        ::unlink(tmp_path.c_str());
        return DocStatus::IoError;
    }

    invokeHook(fault_hook, CheckpointStep::AfterStateRename);

    if (!detail::fsyncDir(doc_dir)) {
        return DocStatus::IoError;
    }

    invokeHook(fault_hook, CheckpointStep::AfterDirFsync);
    return DocStatus::Ok;
}

DocStatus loadDocState(const std::string& doc_dir, DocState& out) {
    const std::string path = detail::joinPath(doc_dir, kStateFileName);
    int fd = -1;
    do {
        fd = ::open(path.c_str(), O_RDONLY);
    } while (fd < 0 && errno == EINTR);

    if (fd < 0) {
        return (errno == ENOENT) ? DocStatus::NotFound : DocStatus::IoError;
    }

    std::uint64_t size = 0;
    if (!detail::fileSizeFd(fd, size)) {
        ::close(fd);
        return DocStatus::IoError;
    }

    // Taille maximale raisonnable pour state.bin (protection contre allocations démesurées).
    constexpr std::uint64_t kMaxStateBytes = 256ull * 1024ull * 1024ull;
    if (size > kMaxStateBytes) {
        ::close(fd);
        return DocStatus::Corrupted;
    }

    std::vector<std::uint8_t> buffer(static_cast<std::size_t>(size));
    std::size_t bytes_read = 0;
    const bool read_ok = detail::readUpTo(fd, buffer.data(), buffer.size(), bytes_read);
    ::close(fd);

    if (!read_ok || bytes_read != buffer.size()) {
        return DocStatus::IoError;
    }

    return deserializeDocState(buffer.data(), buffer.size(), out);
}

} // namespace esquisse
