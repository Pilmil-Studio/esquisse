#pragma once

#include "doc/doc_types.hpp"
#include "tiles/ColdStorage.hpp"

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace esquisse {

/// État persisté d'un calque dans `state.bin`.
struct LayerState {
    std::uint32_t id = 0;
    std::int32_t order = 0;
    float opacity = 1.0f;
    std::int32_t blend_mode = 0;
    bool visible = true;
    bool alpha_lock = false;
    bool clip = false;
    std::string name;

    bool operator==(const LayerState& other) const {
        return id == other.id &&
               order == other.order &&
               opacity == other.opacity &&
               blend_mode == other.blend_mode &&
               visible == other.visible &&
               alpha_lock == other.alpha_lock &&
               clip == other.clip &&
               name == other.name;
    }
    bool operator!=(const LayerState& other) const { return !(*this == other); }
};

/// Référence vers une ancienne tuile sauvegardée dans `undo.pack`.
struct UndoTileRef {
    TileKey key = 0;
    ColdHandle handle = 0;

    bool operator==(const UndoTileRef& other) const {
        return key == other.key && handle == other.handle;
    }
    bool operator!=(const UndoTileRef& other) const { return !(*this == other); }
};

/// Entrée d'historique persistée : liste de couples `(TileKey, ColdHandle)` dans `undo.pack`.
struct UndoEntryIndex {
    std::vector<UndoTileRef> tiles;

    bool operator==(const UndoEntryIndex& other) const { return tiles == other.tiles; }
    bool operator!=(const UndoEntryIndex& other) const { return !(*this == other); }
};

/// État complet d'un document sérialisé dans `state.bin`.
struct DocState {
    std::uint32_t canvas_width = 0;
    std::uint32_t canvas_height = 0;
    std::vector<LayerState> layers;
    std::map<TileKey, ColdHandle> tile_index;
    std::vector<UndoEntryIndex> undo_history;
    std::uint64_t seq = 0;
    std::string pack_filename = "tiles.pack";

    bool operator==(const DocState& other) const {
        return canvas_width == other.canvas_width &&
               canvas_height == other.canvas_height &&
               layers == other.layers &&
               tile_index == other.tile_index &&
               undo_history == other.undo_history &&
               seq == other.seq &&
               pack_filename == other.pack_filename;
    }
    bool operator!=(const DocState& other) const { return !(*this == other); }
};

inline constexpr std::uint8_t kDocStateVersionV1 = 1;
inline constexpr std::uint8_t kDocStateVersion = 2;
inline constexpr std::uint8_t kDocStateVersionWithMasks = 3;
inline constexpr const char* kStateFileName = "state.bin";
inline constexpr const char* kStateTmpFileName = "state.tmp";

/// Sérialise `state` en format binaire versionné (version en tête, CRC32 final).
std::vector<std::uint8_t> serializeDocState(const DocState& state);

/// Désérialise un tampon binaire en `DocState`. Refuse un CRC invalide sans planter.
DocStatus deserializeDocState(const std::uint8_t* data, std::size_t size, DocState& out);

/// Écrit `state.bin` de façon atomique (`state.tmp` -> `fsync` -> `rename` -> `fsync` du dossier).
DocStatus saveDocStateAtomic(const std::string& doc_dir, const DocState& state);

/// Variante avec point d'injection de panne entre chaque sous-étape d'écriture de `state.bin`.
DocStatus saveDocStateAtomicWithHook(
    const std::string& doc_dir,
    const DocState& state,
    const CheckpointFaultHook& fault_hook);

/// Charge `<doc_dir>/state.bin`. Renvoie `DocStatus::Corrupted` si le CRC est invalide.
DocStatus loadDocState(const std::string& doc_dir, DocState& out);

} // namespace esquisse
