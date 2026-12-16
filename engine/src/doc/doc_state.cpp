#include "doc/doc_state.hpp"

#include "doc/crc32.hpp"
#include "doc/posix_io.hpp"
#include "esquisse_engine.h"

#include <algorithm>
#include <cerrno>
#include <fcntl.h>
#include <unistd.h>
#include <unordered_map>
#include <unordered_set>

namespace esquisse {

namespace {

constexpr std::size_t kLayerSerializedBytesV1 = 4 + 4 + 4 + 4 + 1;
constexpr std::size_t kLayerSerializedMinBytesV2 = kLayerSerializedBytesV1 + 4;
constexpr std::size_t kLayerSerializedMinBytesV4 = kLayerSerializedMinBytesV2 + 1 + 4 + 1 + 1;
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

// Couples d'historique qui décrivent les drapeaux d'un masque et non une tuile (Engine::kMaskPropsPlane).
bool isMaskPropsKey(TileKey key) noexcept {
    return (key >> 50) != 0;
}

bool usesTreeFields(const LayerState& layer) noexcept {
    return layer.kind != kNodeLayer || layer.parent_id != 0 || layer.group_flags != 0 || layer.mask_default != 255;
}

template <typename Predicate>
bool anyTileKey(const DocState& state, Predicate&& predicate) {
    return std::any_of(state.tile_index.begin(), state.tile_index.end(),
                       [&](const auto& entry) { return predicate(entry.first); }) ||
           std::any_of(state.undo_history.begin(), state.undo_history.end(), [&](const UndoEntryIndex& entry) {
               return std::any_of(entry.tiles.begin(), entry.tiles.end(),
                                  [&](const UndoTileRef& tile) { return predicate(tile.key); });
           });
}

} // namespace

void normalizeLayerTree(std::vector<LayerState>& layers) {
    const std::size_t n = layers.size();
    std::unordered_map<std::uint32_t, std::size_t> groups;
    for (std::size_t i = 0; i < n; ++i) {
        if (layers[i].isGroup()) {
            groups.emplace(layers[i].id, i);
        }
    }
    std::vector<std::vector<std::size_t>> children(n);
    std::vector<std::size_t> roots;
    for (std::size_t i = 0; i < n; ++i) {
        const std::uint32_t parent = layers[i].parent_id;
        const auto it = parent == 0 ? groups.end() : groups.find(parent);
        if (it == groups.end() || it->second == i) {
            layers[i].parent_id = 0;
            roots.push_back(i);
        } else {
            children[it->second].push_back(i);
        }
    }

    std::vector<std::size_t> order;
    order.reserve(n);
    std::vector<bool> visited(n, false);
    std::vector<std::size_t> pending;
    auto emit = [&](std::size_t root) {
        pending.push_back(root);
        while (!pending.empty()) {
            const std::size_t i = pending.back();
            pending.pop_back();
            if (visited[i]) {
                continue;
            }
            visited[i] = true;
            order.push_back(i);
            for (auto it = children[i].rbegin(); it != children[i].rend(); ++it) {
                pending.push_back(*it);
            }
        }
    };
    for (const std::size_t root : roots) {
        emit(root);
    }
    // Ce qui reste est pris dans un cycle : le premier nœud rencontré remonte à la racine.
    for (std::size_t i = 0; i < n; ++i) {
        if (!visited[i]) {
            layers[i].parent_id = 0;
            emit(i);
        }
    }

    std::vector<LayerState> sorted;
    sorted.reserve(n);
    for (const std::size_t i : order) {
        sorted.push_back(std::move(layers[i]));
    }
    for (std::size_t i = 0; i < n; ++i) {
        sorted[i].order = static_cast<std::int32_t>(i);
    }
    layers = std::move(sorted);
}

std::uint32_t repairLayerTree(std::vector<LayerState>& layers, const std::map<TileKey, ColdHandle>& tileIndex) {
    std::unordered_set<std::uint32_t> withPixels;
    for (const auto& [key, handle] : tileIndex) {
        (void)handle;
        if (!isLayerMaskKey(key) && !isLayerMask8Key(key)) {
            withPixels.insert(static_cast<std::uint32_t>((key >> 32) & 0xFFFFu));
        }
    }

    std::uint32_t repairs = 0;
    std::vector<std::uint32_t> open;  // groupes ouverts à cet endroit de la liste, du plus extérieur au plus proche
    for (LayerState& layer : layers) {
        if (layer.isGroup() && withPixels.count(layer.id) != 0) {
            // Un groupe ne porte aucun pixel : le redevenir calque est la seule façon de ne rien perdre.
            layer.kind = kNodeLayer;
            if (layer.blend_mode == ES_BLEND_PASS_THROUGH) {
                layer.blend_mode = ES_BLEND_NORMAL;
            }
            layer.parent_id = 0;
            ++repairs;
        }
        if (layer.parent_id == 0) {
            open.clear();
        } else {
            const auto it = std::find(open.begin(), open.end(), layer.parent_id);
            const std::size_t depth = static_cast<std::size_t>(it - open.begin()) + 1u;  // nombre d'ancêtres
            const bool tooDeep = layer.isGroup() && depth + 1u > static_cast<std::size_t>(kGroupDepthHardMax);
            if (it == open.end() || tooDeep) {
                layer.parent_id = 0;
                open.clear();
                ++repairs;
            } else {
                open.erase(it + 1, open.end());
            }
        }
        if (layer.isGroup()) {
            if (layer.alpha_lock || layer.clip) {
                layer.alpha_lock = false;
                layer.clip = false;
                ++repairs;
            }
            open.push_back(layer.id);
        }
    }
    return repairs;
}

std::vector<std::uint8_t> serializeDocState(const DocState& state) {
    std::size_t namesBytes = 0;
    for (const auto& layer : state.layers) {
        namesBytes += layer.name.size();
    }
    std::vector<std::uint8_t> buf;
    buf.reserve(64 + state.pack_filename.size() +
                state.layers.size() * kLayerSerializedMinBytesV4 + namesBytes +
                state.tile_index.size() * kTileEntrySerializedBytes);

    // Version 2 sans groupe ni masque (octet pour octet comme avant l'évolution 19), 4 sinon. La version 3 n'est
    // plus écrite : elle reste lue, et son plan de masque est migré à l'ouverture (Engine::openDocument). Des
    // instantanés d'historique hérités peuvent subsister dans une version 4.
    std::uint8_t version = kDocStateVersion;
    if (std::any_of(state.layers.begin(), state.layers.end(), usesTreeFields) || anyTileKey(state, isLayerMask8Key) ||
        anyTileKey(state, isLayerMaskKey) || anyTileKey(state, isMaskPropsKey)) {
        version = kDocStateVersionWithGroups;
    }
    detail::appendU8(buf, version);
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
        if (version >= kDocStateVersionWithGroups) {
            detail::appendU8(buf, layer.kind);
            detail::appendU32Le(buf, layer.parent_id);
            detail::appendU8(buf, layer.group_flags);
            detail::appendU8(buf, layer.mask_default);
        }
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

DocStatus deserializeDocState(const std::uint8_t* data, std::size_t size, DocState& out, std::uint8_t maxVersion) {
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
    if (version < kDocStateVersionV1 || version > std::min(maxVersion, kDocStateVersionWithGroups)) {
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
        (version == kDocStateVersionV1) ? kLayerSerializedBytesV1
        : (version >= kDocStateVersionWithGroups) ? kLayerSerializedMinBytesV4
                                                  : kLayerSerializedMinBytesV2;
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
        if (version >= kDocStateVersionWithGroups) {
            if (!cursor.readU8(layer.kind) || !cursor.readU32Le(layer.parent_id) ||
                !cursor.readU8(layer.group_flags) || !cursor.readU8(layer.mask_default) ||
                layer.kind > kNodeGroup || (layer.group_flags & ~0x07u) != 0u) {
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
            (isLayerMaskKey(key) && version < kDocStateVersionWithMasks) ||
            (isLayerMask8Key(key) && version < kDocStateVersionWithGroups)) {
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
                (isLayerMaskKey(tiles[j].key) && version < kDocStateVersionWithMasks) ||
                ((isLayerMask8Key(tiles[j].key) || isMaskPropsKey(tiles[j].key)) &&
                 version < kDocStateVersionWithGroups)) {
                return DocStatus::Corrupted;
            }
        }
    }

    if (cursor.remaining() != 0) {
        return DocStatus::Corrupted;
    }

    if (version >= kDocStateVersionWithGroups) {
        std::stable_sort(parsed.layers.begin(), parsed.layers.end(),
                         [](const LayerState& a, const LayerState& b) { return a.order < b.order; });
        parsed.tree_repairs = repairLayerTree(parsed.layers, parsed.tile_index);
        for (std::size_t i = 0; i < parsed.layers.size(); ++i) {
            parsed.layers[i].order = static_cast<std::int32_t>(i);
        }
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
