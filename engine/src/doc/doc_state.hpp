#pragma once

#include "doc/doc_types.hpp"
#include "tiles/ColdStorage.hpp"

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace esquisse {

/// Nature d'un nœud de l'arbre des calques (`LayerState::kind`).
inline constexpr std::uint8_t kNodeLayer = 0;
inline constexpr std::uint8_t kNodeGroup = 1;

/// Bits de `LayerState::group_flags`.
inline constexpr std::uint8_t kNodeFlagCollapsed = 1u;     // groupe replié dans le panneau
inline constexpr std::uint8_t kNodeFlagHasMask = 2u;       // masque 8 bits présent
inline constexpr std::uint8_t kNodeFlagMaskEnabled = 4u;   // masque pris en compte à la composition

/// Limite de format de la profondeur des groupes (indépendante du palier matériel).
inline constexpr int kGroupDepthHardMax = 16;

/// État persisté d'un nœud (calque ou groupe) dans `state.bin`. Liste plate du bas vers le haut ; le sous-arbre
/// d'un groupe est contigu et commence au groupe lui-même.
struct LayerState {
    std::uint32_t id = 0;
    std::int32_t order = 0;
    float opacity = 1.0f;
    std::int32_t blend_mode = 0;
    bool visible = true;
    bool alpha_lock = false;
    bool clip = false;
    std::string name;
    // Évolution 19 (version 4) : arbre et masque.
    std::uint8_t kind = kNodeLayer;
    std::uint32_t parent_id = 0;      // 0 = racine
    std::uint8_t group_flags = 0;     // kNodeFlag*
    std::uint8_t mask_default = 255;  // valeur du masque là où aucune tuile n'existe

    bool isGroup() const noexcept { return kind == kNodeGroup; }

    bool operator==(const LayerState& other) const {
        return id == other.id &&
               order == other.order &&
               opacity == other.opacity &&
               blend_mode == other.blend_mode &&
               visible == other.visible &&
               alpha_lock == other.alpha_lock &&
               clip == other.clip &&
               name == other.name &&
               kind == other.kind &&
               parent_id == other.parent_id &&
               group_flags == other.group_flags &&
               mask_default == other.mask_default;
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
    // Diagnostic (non persisté, hors comparaison) : nœuds réparés à la lecture d'un arbre invalide.
    std::uint32_t tree_repairs = 0;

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
inline constexpr std::uint8_t kDocStateVersionWithGroups = 4;
inline constexpr const char* kStateFileName = "state.bin";
inline constexpr const char* kStateTmpFileName = "state.tmp";

/// Sérialise `state` en format binaire versionné (version en tête, CRC32 final).
std::vector<std::uint8_t> serializeDocState(const DocState& state);

/// Désérialise un tampon binaire en `DocState`. Refuse un CRC invalide sans planter.
/// `maxVersion` plafonne les versions acceptées (tests de compatibilité : lecteur antérieur à la version 4).
/// En version 4, un arbre invalide est réparé (voir repairLayerTree), jamais refusé.
DocStatus deserializeDocState(const std::uint8_t* data, std::size_t size, DocState& out,
                              std::uint8_t maxVersion = kDocStateVersionWithGroups);

/// Remet la liste plate en ordre d'arbre à partir des `parent_id` (l'ordre relatif des frères est conservé).
/// Parent inconnu, parent qui n'est pas un groupe ou cycle : le nœud remonte à la racine. Sans effet sur un
/// arbre valide.
void normalizeLayerTree(std::vector<LayerState>& layers);

/// Répare un arbre lu sur disque sans perdre de pixels : un « groupe » qui porte des tuiles de pixels redevient un
/// calque ; un nœud dont le parent est inconnu, cyclique, non contigu ou trop profond remonte à la racine avec son
/// sous-arbre. Renvoie le nombre de nœuds modifiés.
std::uint32_t repairLayerTree(std::vector<LayerState>& layers, const std::map<TileKey, ColdHandle>& tileIndex);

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
