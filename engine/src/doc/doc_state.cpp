#include "doc/doc_state.hpp"

#include "core/RecordCodec.hpp"

#include "doc/crc32.hpp"
#include "doc/posix_io.hpp"
#include "esquisse_engine.h"
#include "selection/TransformSampler.hpp"

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstring>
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

bool usesExtendedFields(const DocState& state) noexcept {
    if (!state.wet_tiles.empty()) {
        return true;
    }
    return std::any_of(state.layers.begin(), state.layers.end(), [](const LayerState& l) {
        return l.has_adjust || l.has_text;
    });
}

// Mêmes bornes que le journal (RecordCodec) : NaN est refusé aussi.
bool validLetterSpacing(float v) noexcept {
    return v >= kMinLetterSpacing && v <= kMaxLetterSpacing;
}

bool usesTextSpacing(const DocState& state) noexcept {
    return std::any_of(state.layers.begin(), state.layers.end(), [](const LayerState& l) {
               return l.has_text && l.text.letter_spacing != 0.0f;
           }) ||
           std::any_of(state.undo_history.begin(), state.undo_history.end(), [](const UndoEntryIndex& e) {
               return std::any_of(e.canvas_text_metas.begin(), e.canvas_text_metas.end(),
                                  [](const auto& meta) { return meta.second.letter_spacing != 0.0f; });
           });
}

// La version 6 n'est écrite que si un calque de réglage porte un champ étendu, si l'historique garde une étape de
// toile ou si l'état porte la source de clonage ou le compteur d'identifiants : les autres documents restent octet pour octet en version 5 ou antérieure.
bool needsAdjustFullVersion(const DocState& state) noexcept {
    return state.has_clone_source || state.next_layer_id != 0 ||
           std::any_of(state.layers.begin(), state.layers.end(),
                       [](const LayerState& l) { return l.has_adjust && l.adjust.hasExtendedFields(); }) ||
           std::any_of(state.undo_history.begin(), state.undo_history.end(),
                       [](const UndoEntryIndex& e) { return e.has_canvas_resize || !e.canvas_text_metas.empty(); }) ||
           std::any_of(state.wet_tiles.begin(), state.wet_tiles.end(),
                       [](const WetTileEntry& w) { return w.has_timestamp; });
}

bool usesVectorVersion(const DocState& state) noexcept {
    return std::any_of(state.layers.begin(), state.layers.end(),
                       [](const LayerState& l) { return l.isVector() || l.has_vector; });
}

constexpr std::size_t kWetTileEntrySerializedBytes = 8 + 4 + 4 + 8;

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

static bool versionHasTextSpacing(std::uint8_t version) noexcept {
    return version == kDocStateVersionWithTextSpacing || version == kDocStateVersionWithTextSpacingAndProps ||
           version == kDocStateVersionWithRelief;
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
    if (std::any_of(state.layers.begin(), state.layers.end(), [](const LayerState& layer) { return layer.relief; }) ||
        anyTileKey(state, [](TileKey key) { return (key & kLayerHeightPlane) == kLayerHeightPlane; })) {
        version = kDocStateVersionWithRelief;
    } else if (usesTextSpacing(state)) {
        version = kDocStateVersionWithTextSpacing;
    } else if (std::any_of(state.layers.begin(), state.layers.end(), [](const LayerState& layer) {
            return layer.linked_sheet_layer != 0;
        })) {
        version = kDocStateVersionWithSheetLinks;
    } else if (std::any_of(state.layers.begin(), state.layers.end(), [](const LayerState& layer) {
            return layer.flat_index_seq != 0;
        })) {
        version = kDocStateVersionWithFlatIndices;
    } else if (std::any_of(state.layers.begin(), state.layers.end(), [](const LayerState& layer) {
            return layer.linked_raster_id != 0;
        })) {
        version = kDocStateVersionWithRasterLinks;
    } else if (std::any_of(state.layers.begin(), state.layers.end(), [](const LayerState& layer) {
            return layer.has_raster_affine;
        })) {
        version = kDocStateVersionWithRasterAffine;
    } else if (state.provenance.active) {
        version = kDocStateVersionWithProvenance;
    } else if (usesVectorVersion(state)) {
        version = kDocStateVersionWithVector;
    } else if (needsAdjustFullVersion(state)) {
        version = kDocStateVersionWithAdjustFull;
    } else if (usesExtendedFields(state)) {
        version = kDocStateVersionWithExtended;
    } else if (std::any_of(state.layers.begin(), state.layers.end(), usesTreeFields) ||
               anyTileKey(state, isLayerMask8Key) ||
               anyTileKey(state, isLayerMaskKey) || anyTileKey(state, isMaskPropsKey)) {
        version = kDocStateVersionWithGroups;
    }
    const auto propsCount = static_cast<std::uint32_t>(std::count_if(
        state.undo_history.begin(), state.undo_history.end(), [](const UndoEntryIndex& e) { return e.has_props; }));
    if (propsCount != 0 && version != kDocStateVersionWithRelief) {
        version = versionHasTextSpacing(version) ? kDocStateVersionWithTextSpacingAndProps
                                                  : kDocStateVersionWithPropsHistory;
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
            (layer.clip ? 4u : 0u) |
            (layer.relief ? 8u : 0u);
        detail::appendU8(buf, flags);
        detail::appendU32Le(buf, static_cast<std::uint32_t>(layer.name.size()));
        buf.insert(buf.end(), layer.name.begin(), layer.name.end());
        if (version >= kDocStateVersionWithGroups) {
            detail::appendU8(buf, layer.kind);
            detail::appendU32Le(buf, layer.parent_id);
            detail::appendU8(buf, layer.group_flags);
            detail::appendU8(buf, layer.mask_default);
        }
        if (version >= kDocStateVersionWithExtended) {
            const std::uint8_t extFlags =
                (layer.has_adjust ? 1u : 0u) |
                (layer.has_text ? 2u : 0u) |
                ((version >= kDocStateVersionWithVector && layer.has_vector) ? 4u : 0u) |
                ((version >= kDocStateVersionWithRasterAffine && layer.has_raster_affine) ? 8u : 0u) |
                ((version >= kDocStateVersionWithRasterLinks && layer.linked_raster_id != 0) ? 16u : 0u) |
                ((version >= kDocStateVersionWithFlatIndices && layer.flat_index_seq != 0) ? 32u : 0u) |
                ((version >= kDocStateVersionWithSheetLinks && layer.linked_sheet_layer != 0) ? 64u : 0u);
            detail::appendU8(buf, extFlags);
            if (layer.has_adjust) {
                detail::appendF32Le(buf, layer.adjust.hue_deg);
                detail::appendF32Le(buf, layer.adjust.saturation);
                detail::appendF32Le(buf, layer.adjust.lightness);
                detail::appendF32Le(buf, layer.adjust.contrast);
                detail::appendF32Le(buf, layer.adjust.blur_px);
                detail::appendF32Le(buf, layer.adjust.sharpen_amount);
                detail::appendF32Le(buf, layer.adjust.grain_amount);
                detail::appendF32Le(buf, layer.adjust.halftone_px);
                detail::appendU8(buf, layer.adjust.gradient_map_enabled ? 1u : 0u);
                detail::appendU32Le(buf, layer.adjust.grad_color0);
                detail::appendU32Le(buf, layer.adjust.grad_color1);
                if (version >= kDocStateVersionWithAdjustFull) {
                    for (const auto* curve : {&layer.adjust.curves_luma, &layer.adjust.curves_r,
                                              &layer.adjust.curves_g, &layer.adjust.curves_b}) {
                        buf.insert(buf.end(), curve->begin(), curve->end());
                    }
                    for (const auto* bal : {&layer.adjust.bal_shadows, &layer.adjust.bal_midtones,
                                            &layer.adjust.bal_highlights}) {
                        for (const float v : *bal) {
                            detail::appendF32Le(buf, v);
                        }
                    }
                    detail::appendF32Le(buf, layer.adjust.motion_blur_px);
                    detail::appendF32Le(buf, layer.adjust.motion_angle_deg);
                    detail::appendF32Le(buf, layer.adjust.radial_blur_px);
                    detail::appendF32Le(buf, layer.adjust.radial_cx);
                    detail::appendF32Le(buf, layer.adjust.radial_cy);
                }
            }
            if (layer.has_text) {
                detail::appendF32Le(buf, layer.text.x);
                detail::appendF32Le(buf, layer.text.y);
                detail::appendF32Le(buf, layer.text.font_px);
                detail::appendF32Le(buf, layer.text.angle_deg);
                detail::appendU32Le(buf, layer.text.argb);
                detail::appendU32Le(buf, static_cast<std::uint32_t>(layer.text.align));
                detail::appendU32Le(buf, static_cast<std::uint32_t>(layer.text.font_id.size()));
                buf.insert(buf.end(), layer.text.font_id.begin(), layer.text.font_id.end());
                detail::appendU32Le(buf, static_cast<std::uint32_t>(layer.text.utf8_text.size()));
                buf.insert(buf.end(), layer.text.utf8_text.begin(), layer.text.utf8_text.end());
                if (versionHasTextSpacing(version)) {
                    detail::appendF32Le(buf, layer.text.letter_spacing);
                }
            }
            if (version >= kDocStateVersionWithVector && layer.has_vector) {
                vector_io::appendLayerData(buf, layer.vector_data);
            }
            if (version >= kDocStateVersionWithRasterAffine && layer.has_raster_affine) {
                for (float value : layer.raster_affine) detail::appendF32Le(buf, value);
            }
            if (version >= kDocStateVersionWithRasterLinks && layer.linked_raster_id != 0) {
                detail::appendU32Le(buf, layer.linked_raster_id);
            }
            if (version >= kDocStateVersionWithFlatIndices && layer.flat_index_seq != 0) {
                detail::appendU64Le(buf, layer.flat_index_seq);
            }
            if (version >= kDocStateVersionWithSheetLinks && layer.linked_sheet_layer != 0) {
                detail::appendU32Le(buf, layer.linked_sheet_layer);
                detail::appendU8(buf, static_cast<std::uint8_t>(layer.linked_sheet_id.size()));
                buf.insert(buf.end(), layer.linked_sheet_id.begin(), layer.linked_sheet_id.end());
            }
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
        if (version >= kDocStateVersionWithAdjustFull) {
            detail::appendU8(buf, entry.has_canvas_resize ? 1u : 0u);
            if (entry.has_canvas_resize) {
                detail::appendU32Le(buf, entry.prev_canvas_w);
                detail::appendU32Le(buf, entry.prev_canvas_h);
                detail::appendU32Le(buf, entry.next_canvas_w);
                detail::appendU32Le(buf, entry.next_canvas_h);
            }
        }
    }

    if (version >= kDocStateVersionWithExtended) {
        const std::size_t wetCount = std::min(state.wet_tiles.size(), kMaxPersistedWetTiles);
        detail::appendU32Le(buf, static_cast<std::uint32_t>(wetCount));
        for (std::size_t i = 0; i < wetCount; ++i) {
            const auto& wt = state.wet_tiles[i];
            detail::appendU64Le(buf, wt.tile_key);
            detail::appendF32Le(buf, wt.wetness);
            detail::appendU32Le(buf, wt.pigment_argb);
            detail::appendU64Le(buf, wt.last_touch_seq);
        }
    }

    if (version >= kDocStateVersionWithAdjustFull) {
        detail::appendU8(buf, state.has_clone_source ? 1u : 0u);
        if (state.has_clone_source) {
            detail::appendF32Le(buf, state.clone_src_x);
            detail::appendF32Le(buf, state.clone_src_y);
            detail::appendU32Le(buf, static_cast<std::uint32_t>(state.clone_layer_id));
            detail::appendU8(buf, state.clone_aligned ? 1u : 0u);
            detail::appendU8(buf, state.clone_offset_set ? 1u : 0u);
            if (state.clone_offset_set) {
                detail::appendF32Le(buf, state.clone_offset_x);
                detail::appendF32Le(buf, state.clone_offset_y);
            }
        }
        detail::appendU32Le(buf, state.next_layer_id);

        const bool hasTextMetas = std::any_of(state.undo_history.begin(), state.undo_history.end(),
                                              [](const UndoEntryIndex& e) { return !e.canvas_text_metas.empty(); });
        const std::size_t wetCount = std::min(state.wet_tiles.size(), kMaxPersistedWetTiles);
        const bool hasWetTimestamps = std::any_of(state.wet_tiles.begin(),
                                                  state.wet_tiles.begin() + static_cast<std::ptrdiff_t>(wetCount),
                                                  [](const WetTileEntry& w) { return w.has_timestamp; });
        if (hasTextMetas || hasWetTimestamps || version >= kDocStateVersionWithProvenance) {
            const std::uint8_t tailFlags = (hasTextMetas ? 1u : 0u) | (hasWetTimestamps ? 2u : 0u);
            detail::appendU8(buf, tailFlags);
            if (hasTextMetas) {
                std::uint32_t entryCount = 0;
                for (const auto& entry : state.undo_history) {
                    if (!entry.canvas_text_metas.empty()) {
                        ++entryCount;
                    }
                }
                detail::appendU32Le(buf, entryCount);
                for (std::size_t idx = 0; idx < state.undo_history.size(); ++idx) {
                    const auto& metas = state.undo_history[idx].canvas_text_metas;
                    if (metas.empty()) {
                        continue;
                    }
                    detail::appendU32Le(buf, static_cast<std::uint32_t>(idx));
                    detail::appendU32Le(buf, static_cast<std::uint32_t>(metas.size()));
                    for (const auto& [layerId, tm] : metas) {
                        detail::appendU32Le(buf, layerId);
                        detail::appendF32Le(buf, tm.x);
                        detail::appendF32Le(buf, tm.y);
                        detail::appendF32Le(buf, tm.font_px);
                        detail::appendF32Le(buf, tm.angle_deg);
                        detail::appendU32Le(buf, tm.argb);
                        detail::appendU32Le(buf, static_cast<std::uint32_t>(tm.align));
                        detail::appendU32Le(buf, static_cast<std::uint32_t>(tm.font_id.size()));
                        buf.insert(buf.end(), tm.font_id.begin(), tm.font_id.end());
                        detail::appendU32Le(buf, static_cast<std::uint32_t>(tm.utf8_text.size()));
                        buf.insert(buf.end(), tm.utf8_text.begin(), tm.utf8_text.end());
                        if (versionHasTextSpacing(version)) {
                            detail::appendF32Le(buf, tm.letter_spacing);
                        }
                    }
                }
            }
            if (hasWetTimestamps) {
                for (std::size_t i = 0; i < wetCount; ++i) {
                    const auto& wt = state.wet_tiles[i];
                    detail::appendU8(buf, wt.has_timestamp ? 1u : 0u);
                    if (wt.has_timestamp) {
                        std::uint64_t bits = 0;
                        std::memcpy(&bits, &wt.deposited_ms, sizeof(bits));
                        detail::appendU64Le(buf, bits);
                    }
                }
            }
        }
    }

    if (version >= kDocStateVersionWithProvenance) {
        std::vector<std::uint8_t> block;
        if (state.provenance.active) state.provenance.serialize(block);
        detail::appendU32Le(buf, static_cast<std::uint32_t>(block.size()));
        buf.insert(buf.end(), block.begin(), block.end());
    }

    if (version >= kDocStateVersionWithPropsHistory) {
        detail::appendU32Le(buf, propsCount);
        for (std::size_t idx = 0; idx < state.undo_history.size(); ++idx) {
            const UndoEntryIndex& entry = state.undo_history[idx];
            if (!entry.has_props) continue;
            detail::appendU32Le(buf, static_cast<std::uint32_t>(idx));
            detail::appendU32Le(buf, entry.props.layerId);
            for (const LayerSettings* s : {&entry.props.before, &entry.props.after}) {
                detail::appendF32Le(buf, s->opacity);
                detail::appendU32Le(buf, static_cast<std::uint32_t>(s->blendMode));
                detail::appendU8(buf, s->flags());
            }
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
    if (version < kDocStateVersionV1 || version > std::min(maxVersion, kDocStateVersionWithRelief)) {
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
        if ((flags & ~(version >= kDocStateVersionWithRelief ? 0x0Fu : 0x07u)) != 0u) {
            return DocStatus::Corrupted;
        }
        layer.order = static_cast<std::int32_t>(raw_order);
        layer.blend_mode = static_cast<std::int32_t>(raw_blend);
        layer.visible = (flags & 1u) != 0u;
        layer.alpha_lock = (flags & 2u) != 0u;
        layer.clip = (flags & 4u) != 0u;
        layer.relief = (flags & 8u) != 0u;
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
                layer.kind > (version >= kDocStateVersionWithVector ? kNodeVector : 2u) ||
                (layer.group_flags & ~0x07u) != 0u) {
                return DocStatus::Corrupted;
            }
        }
        if (version >= kDocStateVersionWithExtended) {
            std::uint8_t extFlags = 0;
            const std::uint8_t validExtMask = version >= kDocStateVersionWithSheetLinks ? 0x7Fu :
                version >= kDocStateVersionWithFlatIndices ? 0x3Fu :
                version >= kDocStateVersionWithRasterLinks ? 0x1Fu :
                version >= kDocStateVersionWithRasterAffine ? 0x0Fu :
                (version >= kDocStateVersionWithVector ? 0x07u : 0x03u);
            if (!cursor.readU8(extFlags) || (extFlags & ~validExtMask) != 0u) {
                return DocStatus::Corrupted;
            }
            layer.has_adjust = (extFlags & 1u) != 0u;
            layer.has_text = (extFlags & 2u) != 0u;
            layer.has_vector = (extFlags & 4u) != 0u;
            layer.has_raster_affine = (extFlags & 8u) != 0u;
            if (layer.has_adjust) {
                std::uint8_t gradFlag = 0;
                if (!cursor.readF32Le(layer.adjust.hue_deg) ||
                    !cursor.readF32Le(layer.adjust.saturation) ||
                    !cursor.readF32Le(layer.adjust.lightness) ||
                    !cursor.readF32Le(layer.adjust.contrast) ||
                    !cursor.readF32Le(layer.adjust.blur_px) ||
                    !cursor.readF32Le(layer.adjust.sharpen_amount) ||
                    !cursor.readF32Le(layer.adjust.grain_amount) ||
                    !cursor.readF32Le(layer.adjust.halftone_px) ||
                    !cursor.readU8(gradFlag) || gradFlag > 1u ||
                    !cursor.readU32Le(layer.adjust.grad_color0) ||
                    !cursor.readU32Le(layer.adjust.grad_color1)) {
                    return DocStatus::Corrupted;
                }
                layer.adjust.gradient_map_enabled = gradFlag != 0u;
                if (version >= kDocStateVersionWithAdjustFull) {
                    for (auto* curve : {&layer.adjust.curves_luma, &layer.adjust.curves_r, &layer.adjust.curves_g,
                                        &layer.adjust.curves_b}) {
                        if (!cursor.readBytes(curve->data(), curve->size())) {
                            return DocStatus::Corrupted;
                        }
                    }
                    for (auto* bal : {&layer.adjust.bal_shadows, &layer.adjust.bal_midtones,
                                      &layer.adjust.bal_highlights}) {
                        for (float& v : *bal) {
                            if (!cursor.readF32Le(v)) {
                                return DocStatus::Corrupted;
                            }
                        }
                    }
                    if (!cursor.readF32Le(layer.adjust.motion_blur_px) ||
                        !cursor.readF32Le(layer.adjust.motion_angle_deg) ||
                        !cursor.readF32Le(layer.adjust.radial_blur_px) ||
                        !cursor.readF32Le(layer.adjust.radial_cx) ||
                        !cursor.readF32Le(layer.adjust.radial_cy)) {
                        return DocStatus::Corrupted;
                    }
                }
            }
            if (layer.has_text) {
                std::uint32_t rawAlign = 0;
                std::uint32_t fontLen = 0;
                std::uint32_t textLen = 0;
                if (!cursor.readF32Le(layer.text.x) ||
                    !cursor.readF32Le(layer.text.y) ||
                    !cursor.readF32Le(layer.text.font_px) ||
                    !cursor.readF32Le(layer.text.angle_deg) ||
                    !cursor.readU32Le(layer.text.argb) ||
                    !cursor.readU32Le(rawAlign) ||
                    !cursor.readU32Le(fontLen) || cursor.remaining() < fontLen) {
                    return DocStatus::Corrupted;
                }
                layer.text.align = static_cast<std::int32_t>(rawAlign);
                layer.text.font_id.resize(fontLen);
                if (fontLen > 0 && !cursor.readBytes(&layer.text.font_id[0], fontLen)) {
                    return DocStatus::Corrupted;
                }
                if (!cursor.readU32Le(textLen) || cursor.remaining() < textLen) {
                    return DocStatus::Corrupted;
                }
                layer.text.utf8_text.resize(textLen);
                if (textLen > 0 && !cursor.readBytes(&layer.text.utf8_text[0], textLen)) {
                    return DocStatus::Corrupted;
                }
                if (versionHasTextSpacing(version) &&
                    (!cursor.readF32Le(layer.text.letter_spacing) || !validLetterSpacing(layer.text.letter_spacing))) {
                    return DocStatus::Corrupted;
                }
            }
            if (version >= kDocStateVersionWithVector && layer.has_vector) {
                const std::uint8_t* ptr = data + (payload_size - cursor.remaining());
                std::size_t rem = cursor.remaining();
                if (!vector_io::readLayerData(ptr, rem, layer.vector_data)) {
                    return DocStatus::Corrupted;
                }
                const std::size_t consumed = cursor.remaining() - rem;
                std::vector<std::uint8_t> skip(consumed);
                if (consumed > 0 && !cursor.readBytes(skip.data(), consumed)) {
                    return DocStatus::Corrupted;
                }
            }
            if (layer.has_raster_affine) {
                if (layer.kind != kNodeLayer || layer.has_adjust || layer.has_text || layer.has_vector) {
                    return DocStatus::Corrupted;
                }
                for (float& value : layer.raster_affine) {
                    if (!cursor.readF32Le(value)) return DocStatus::Corrupted;
                }
                if (!isUsableAffine(affineFromFloats(layer.raster_affine.data()))) {
                    return DocStatus::Corrupted;
                }
            }
            if ((extFlags & 16u) != 0u &&
                (!cursor.readU32Le(layer.linked_raster_id) || layer.linked_raster_id == 0)) {
                return DocStatus::Corrupted;
            }
            if ((extFlags & 32u) != 0u &&
                (!cursor.readU64Le(layer.flat_index_seq) || layer.flat_index_seq == 0 || layer.kind != kNodeLayer)) {
                return DocStatus::Corrupted;
            }
            if ((extFlags & 64u) != 0u) {
                std::uint8_t nameSize = 0;
                if (!cursor.readU32Le(layer.linked_sheet_layer) || layer.linked_sheet_layer == 0 ||
                    layer.linked_sheet_layer > 0xFFFFu || !cursor.readU8(nameSize) ||
                    nameSize == 0 || nameSize > 128 || layer.linked_raster_id != 0 ||
                    layer.kind != kNodeLayer || layer.has_adjust || layer.has_text || layer.has_vector) {
                    return DocStatus::Corrupted;
                }
                layer.linked_sheet_id.resize(nameSize);
                if (!cursor.readBytes(layer.linked_sheet_id.data(), nameSize) ||
                    !validLinkedSheetId(layer.linked_sheet_id)) return DocStatus::Corrupted;
            }

        }
    }

    if (version >= kDocStateVersionWithRasterLinks) {
        const auto plainRaster = [](const LayerState& layer) {
            return layer.kind == kNodeLayer && !layer.has_adjust && !layer.has_text && !layer.has_vector;
        };
        std::unordered_set<std::uint32_t> sources;
        for (const auto& layer : parsed.layers) {
            if (plainRaster(layer) && layer.linked_raster_id == 0) sources.insert(layer.id);
        }
        for (const auto& layer : parsed.layers) {
            if (layer.linked_raster_id != 0 &&
                (!plainRaster(layer) || sources.count(layer.linked_raster_id) == 0)) {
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
        if (version >= kDocStateVersionWithAdjustFull) {
            auto& idx = parsed.undo_history[i];
            std::uint8_t resizeFlag = 0;
            if (!cursor.readU8(resizeFlag) || resizeFlag > 1u) {
                return DocStatus::Corrupted;
            }
            idx.has_canvas_resize = resizeFlag != 0u;
            if (idx.has_canvas_resize &&
                (!cursor.readU32Le(idx.prev_canvas_w) || !cursor.readU32Le(idx.prev_canvas_h) ||
                 !cursor.readU32Le(idx.next_canvas_w) || !cursor.readU32Le(idx.next_canvas_h))) {
                return DocStatus::Corrupted;
            }
        }
    }

    if (version >= kDocStateVersionWithExtended) {
        std::uint32_t wetCount = 0;
        if (!cursor.readU32Le(wetCount) ||
            wetCount > kMaxPersistedWetTiles ||
            static_cast<std::size_t>(wetCount) > cursor.remaining() / kWetTileEntrySerializedBytes) {
            return DocStatus::Corrupted;
        }
        parsed.wet_tiles.resize(wetCount);
        for (std::uint32_t i = 0; i < wetCount; ++i) {
            auto& wt = parsed.wet_tiles[i];
            if (!cursor.readU64Le(wt.tile_key) ||
                !cursor.readF32Le(wt.wetness) ||
                !cursor.readU32Le(wt.pigment_argb) ||
                !cursor.readU64Le(wt.last_touch_seq)) {
                return DocStatus::Corrupted;
            }
        }
    }

    if (version >= kDocStateVersionWithAdjustFull) {
        std::uint8_t hasClone = 0;
        if (!cursor.readU8(hasClone) || hasClone > 1u) {
            return DocStatus::Corrupted;
        }
        parsed.has_clone_source = hasClone != 0u;
        if (parsed.has_clone_source) {
            std::uint32_t layerId = 0;
            std::uint8_t aligned = 0;
            std::uint8_t offsetSet = 0;
            if (!cursor.readF32Le(parsed.clone_src_x) || !cursor.readF32Le(parsed.clone_src_y) ||
                !cursor.readU32Le(layerId) || !cursor.readU8(aligned) || aligned > 1u ||
                !cursor.readU8(offsetSet) || offsetSet > 1u) {
                return DocStatus::Corrupted;
            }
            parsed.clone_offset_set = offsetSet != 0u;
            if (parsed.clone_offset_set &&
                (!cursor.readF32Le(parsed.clone_offset_x) || !cursor.readF32Le(parsed.clone_offset_y))) {
                return DocStatus::Corrupted;
            }
            parsed.clone_layer_id = static_cast<std::int32_t>(layerId);
            parsed.clone_aligned = aligned != 0u;
        }
        if (!cursor.readU32Le(parsed.next_layer_id)) {
            return DocStatus::Corrupted;
        }
        // En version 6/7, la fin n'existe que si elle sert ; en version 8, ses drapeaux sont toujours écrits.
        const bool withProvenance = version >= kDocStateVersionWithProvenance;
        if (withProvenance || cursor.remaining() > 0) {
            std::uint8_t tailFlags = 0;
            if (!cursor.readU8(tailFlags) || (tailFlags == 0u && !withProvenance) || (tailFlags & ~0x03u) != 0u) {
                return DocStatus::Corrupted;
            }
            if ((tailFlags & 1u) != 0u) {
                std::uint32_t entryCount = 0;
                if (!cursor.readU32Le(entryCount) || entryCount > parsed.undo_history.size()) {
                    return DocStatus::Corrupted;
                }
                for (std::uint32_t e = 0; e < entryCount; ++e) {
                    std::uint32_t undoIdx = 0;
                    std::uint32_t metaCount = 0;
                    if (!cursor.readU32Le(undoIdx) || undoIdx >= parsed.undo_history.size() ||
                        !cursor.readU32Le(metaCount) || metaCount > cursor.remaining() / 28u) {
                        return DocStatus::Corrupted;
                    }
                    auto& dst = parsed.undo_history[undoIdx].canvas_text_metas;
                    dst.resize(metaCount);
                    for (std::uint32_t m = 0; m < metaCount; ++m) {
                        std::uint32_t rawAlign = 0, fontLen = 0, textLen = 0;
                        auto& [lid, tm] = dst[m];
                        if (!cursor.readU32Le(lid) ||
                            !cursor.readF32Le(tm.x) || !cursor.readF32Le(tm.y) ||
                            !cursor.readF32Le(tm.font_px) || !cursor.readF32Le(tm.angle_deg) ||
                            !cursor.readU32Le(tm.argb) || !cursor.readU32Le(rawAlign) ||
                            !cursor.readU32Le(fontLen) || cursor.remaining() < fontLen) {
                            return DocStatus::Corrupted;
                        }
                        tm.align = static_cast<std::int32_t>(rawAlign);
                        tm.font_id.resize(fontLen);
                        if (fontLen > 0 && !cursor.readBytes(&tm.font_id[0], fontLen)) {
                            return DocStatus::Corrupted;
                        }
                        if (!cursor.readU32Le(textLen) || cursor.remaining() < textLen) {
                            return DocStatus::Corrupted;
                        }
                        tm.utf8_text.resize(textLen);
                        if (textLen > 0 && !cursor.readBytes(&tm.utf8_text[0], textLen)) {
                            return DocStatus::Corrupted;
                        }
                        if (versionHasTextSpacing(version) &&
                            (!cursor.readF32Le(tm.letter_spacing) || !validLetterSpacing(tm.letter_spacing))) {
                            return DocStatus::Corrupted;
                        }
                    }
                }
            }
            if ((tailFlags & 2u) != 0u) {
                for (auto& wt : parsed.wet_tiles) {
                    std::uint8_t hasTs = 0;
                    if (!cursor.readU8(hasTs) || hasTs > 1u) {
                        return DocStatus::Corrupted;
                    }
                    wt.has_timestamp = (hasTs != 0u);
                    if (wt.has_timestamp) {
                        std::uint64_t bits = 0;
                        if (!cursor.readU64Le(bits)) {
                            return DocStatus::Corrupted;
                        }
                        std::memcpy(&wt.deposited_ms, &bits, sizeof(bits));
                        if (!std::isfinite(wt.deposited_ms)) {
                            return DocStatus::Corrupted;
                        }
                    }
                }
            }
        }
    }

    if (version >= kDocStateVersionWithProvenance) {
        std::uint32_t blockLen = 0;
        if (!cursor.readU32Le(blockLen) || blockLen > kMaxProvenanceBlockBytes || cursor.remaining() < blockLen) {
            return DocStatus::Corrupted;
        }
        std::vector<std::uint8_t> block(blockLen);
        // Un bloc vide n'existe qu'au-delà de la version 8 : dessin sans chaîne portant un champ de l'atelier.
        const bool noChain = blockLen == 0 && version > kDocStateVersionWithProvenance;
        if (!cursor.readBytes(block.data(), block.size()) ||
            (!noChain && !parsed.provenance.deserialize(block.data(), block.size()))) {
            return DocStatus::Corrupted;
        }
    }

    if (version >= kDocStateVersionWithPropsHistory) {
        std::uint32_t count = 0;
        if (!cursor.readU32Le(count) || count > parsed.undo_history.size()) {
            return DocStatus::Corrupted;
        }
        for (std::uint32_t i = 0; i < count; ++i) {
            std::uint32_t idx = 0;
            std::uint32_t layerId = 0;
            if (!cursor.readU32Le(idx) || idx >= parsed.undo_history.size() || !cursor.readU32Le(layerId)) {
                return DocStatus::Corrupted;
            }
            UndoEntryIndex& entry = parsed.undo_history[idx];
            entry.has_props = true;
            entry.props.layerId = layerId;
            for (LayerSettings* s : {&entry.props.before, &entry.props.after}) {
                std::uint32_t blend = 0;
                std::uint8_t flags = 0;
                if (!cursor.readF32Le(s->opacity) || !cursor.readU32Le(blend) || !cursor.readU8(flags)) {
                    return DocStatus::Corrupted;
                }
                s->blendMode = static_cast<std::int32_t>(blend);
                s->setFlags(flags);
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

std::vector<std::uint8_t> serializeWetTiles(const std::vector<WetTileEntry>& tiles) {
    const std::size_t count = std::min(tiles.size(), kMaxPersistedWetTiles);
    std::vector<std::uint8_t> buf;
    buf.reserve(4 + 4 + count * kWetTileEntrySerializedBytes + 4);
    detail::appendU32Le(buf, 1u); // version 1
    detail::appendU32Le(buf, static_cast<std::uint32_t>(count));
    for (std::size_t i = 0; i < count; ++i) {
        const auto& wt = tiles[i];
        detail::appendU64Le(buf, wt.tile_key);
        detail::appendF32Le(buf, wt.wetness);
        detail::appendU32Le(buf, wt.pigment_argb);
        detail::appendU64Le(buf, wt.last_touch_seq);
    }
    const std::uint32_t crc = crc32(buf.data(), buf.size());
    detail::appendU32Le(buf, crc);
    return buf;
}

DocStatus deserializeWetTiles(const std::uint8_t* data, std::size_t size, std::vector<WetTileEntry>& out) {
    if (data == nullptr || size < 8 + 4) {
        return DocStatus::Corrupted;
    }
    const std::size_t payloadSize = size - 4;
    if (crc32(data, payloadSize) != detail::decodeU32Le(data + payloadSize)) {
        return DocStatus::Corrupted;
    }
    detail::ByteCursor cursor(data, payloadSize);
    std::uint32_t version = 0;
    std::uint32_t count = 0;
    if (!cursor.readU32Le(version) || !cursor.readU32Le(count)) {
        return DocStatus::Corrupted;
    }
    if (version != 1u) {
        return DocStatus::UnsupportedVersion;
    }
    if (count > kMaxPersistedWetTiles ||
        static_cast<std::size_t>(count) > cursor.remaining() / kWetTileEntrySerializedBytes) {
        return DocStatus::Corrupted;
    }
    std::vector<WetTileEntry> parsed(count);
    for (std::uint32_t i = 0; i < count; ++i) {
        if (!cursor.readU64Le(parsed[i].tile_key) ||
            !cursor.readF32Le(parsed[i].wetness) ||
            !cursor.readU32Le(parsed[i].pigment_argb) ||
            !cursor.readU64Le(parsed[i].last_touch_seq)) {
            return DocStatus::Corrupted;
        }
    }
    if (cursor.remaining() != 0) {
        return DocStatus::Corrupted;
    }
    out = std::move(parsed);
    return DocStatus::Ok;
}

DocStatus saveWetTilesAtomic(const std::string& doc_dir, const std::vector<WetTileEntry>& tiles) {
    const std::string tmpPath = detail::joinPath(doc_dir, kWetTilesTmpFileName);
    const std::string finalPath = detail::joinPath(doc_dir, kWetTilesFileName);
    const std::vector<std::uint8_t> encoded = serializeWetTiles(tiles);

    ScopedFd tmpFd;
    do {
        tmpFd.fd = ::open(tmpPath.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
    } while (tmpFd.fd < 0 && errno == EINTR);
    if (tmpFd.fd < 0) {
        return DocStatus::IoError;
    }
    if (!detail::writeAll(tmpFd.fd, encoded.data(), encoded.size()) || !detail::fsyncFd(tmpFd.fd)) {
        tmpFd.closeNow();
        ::unlink(tmpPath.c_str());
        return DocStatus::IoError;
    }
    tmpFd.closeNow();
    if (::rename(tmpPath.c_str(), finalPath.c_str()) != 0 || !detail::fsyncDir(doc_dir)) {
        ::unlink(tmpPath.c_str());
        return DocStatus::IoError;
    }
    return DocStatus::Ok;
}

DocStatus loadWetTiles(const std::string& doc_dir, std::vector<WetTileEntry>& out) {
    const std::string path = detail::joinPath(doc_dir, kWetTilesFileName);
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
    if (size > 1024ull * 1024ull) {
        ::close(fd);
        return DocStatus::Corrupted;
    }
    std::vector<std::uint8_t> buffer(static_cast<std::size_t>(size));
    std::size_t bytesRead = 0;
    const bool ok = detail::readUpTo(fd, buffer.data(), buffer.size(), bytesRead);
    ::close(fd);
    if (!ok || bytesRead != buffer.size()) {
        return DocStatus::IoError;
    }
    return deserializeWetTiles(buffer.data(), buffer.size(), out);
}

} // namespace esquisse
