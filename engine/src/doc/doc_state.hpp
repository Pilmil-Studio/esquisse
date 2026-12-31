#pragma once

#include "doc/doc_types.hpp"
#include "doc/provenance_chain.hpp"
#include "tiles/ColdStorage.hpp"
#include "vector/VectorTypes.hpp"

#include <array>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace esquisse {

/// Nature d'un nœud de l'arbre des calques (`LayerState::kind`).
inline constexpr std::uint8_t kNodeLayer = 0;
inline constexpr std::uint8_t kNodeGroup = 1;
inline constexpr std::uint8_t kNodeVector = 3;

/// Bits de `LayerState::group_flags`.
inline constexpr std::uint8_t kNodeFlagCollapsed = 1u;     // groupe replié dans le panneau
inline constexpr std::uint8_t kNodeFlagHasMask = 2u;       // masque 8 bits présent
inline constexpr std::uint8_t kNodeFlagMaskEnabled = 4u;   // masque pris en compte à la composition

/// Limite de format de la profondeur des groupes (indépendante du palier matériel).
inline constexpr int kGroupDepthHardMax = 16;

/// Courbe identité (LUT 256 entrées).
inline std::array<std::uint8_t, 256> identityCurve() noexcept {
    std::array<std::uint8_t, 256> c{};
    for (std::size_t i = 0; i < c.size(); ++i) {
        c[i] = static_cast<std::uint8_t>(i);
    }
    return c;
}

/// Paramètres d'un calque de réglage (Jalon 4/5). Les champs après `grad_color1` suivent `es_adjust_v2` et ne sont
/// persistés qu'à partir de la version 6 de `state.bin`.
struct AdjustLayerParams {
    float hue_deg = 0.0f;
    float saturation = 0.0f;
    float lightness = 0.0f;
    float contrast = 0.0f;
    float blur_px = 0.0f;
    float sharpen_amount = 0.0f;
    float grain_amount = 0.0f;
    float halftone_px = 0.0f;
    bool gradient_map_enabled = false;
    std::uint32_t grad_color0 = 0;
    std::uint32_t grad_color1 = 0;
    std::array<std::uint8_t, 256> curves_luma = identityCurve();
    std::array<std::uint8_t, 256> curves_r = identityCurve();
    std::array<std::uint8_t, 256> curves_g = identityCurve();
    std::array<std::uint8_t, 256> curves_b = identityCurve();
    std::array<float, 3> bal_shadows{};
    std::array<float, 3> bal_midtones{};
    std::array<float, 3> bal_highlights{};
    float motion_blur_px = 0.0f;
    float motion_angle_deg = 0.0f;
    float radial_blur_px = 0.0f;
    float radial_cx = 0.0f;
    float radial_cy = 0.0f;

    /// Vrai si un champ propre à la version 6 s'écarte de sa valeur par défaut.
    bool hasExtendedFields() const {
        const AdjustLayerParams d;
        return curves_luma != d.curves_luma || curves_r != d.curves_r || curves_g != d.curves_g ||
               curves_b != d.curves_b || bal_shadows != d.bal_shadows || bal_midtones != d.bal_midtones ||
               bal_highlights != d.bal_highlights || motion_blur_px != d.motion_blur_px ||
               motion_angle_deg != d.motion_angle_deg || radial_blur_px != d.radial_blur_px ||
               radial_cx != d.radial_cx || radial_cy != d.radial_cy;
    }

    bool operator==(const AdjustLayerParams& other) const {
        return hue_deg == other.hue_deg &&
               saturation == other.saturation &&
               lightness == other.lightness &&
               contrast == other.contrast &&
               blur_px == other.blur_px &&
               sharpen_amount == other.sharpen_amount &&
               grain_amount == other.grain_amount &&
               halftone_px == other.halftone_px &&
               gradient_map_enabled == other.gradient_map_enabled &&
               grad_color0 == other.grad_color0 &&
               grad_color1 == other.grad_color1 &&
               curves_luma == other.curves_luma &&
               curves_r == other.curves_r &&
               curves_g == other.curves_g &&
               curves_b == other.curves_b &&
               bal_shadows == other.bal_shadows &&
               bal_midtones == other.bal_midtones &&
               bal_highlights == other.bal_highlights &&
               motion_blur_px == other.motion_blur_px &&
               motion_angle_deg == other.motion_angle_deg &&
               radial_blur_px == other.radial_blur_px &&
               radial_cx == other.radial_cx &&
               radial_cy == other.radial_cy;
    }
    bool operator!=(const AdjustLayerParams& other) const { return !(*this == other); }
};

/// Métadonnées d'un calque texte (Jalon 4/5).
struct TextLayerMeta {
    float x = 0.0f;
    float y = 0.0f;
    float font_px = 24.0f;
    float angle_deg = 0.0f;
    std::uint32_t argb = 0xFF000000u;
    std::int32_t align = 0;
    std::string font_id;
    std::string utf8_text;
    float letter_spacing = 0.0f;   // fraction de font_px (state.bin version 13)

    bool operator==(const TextLayerMeta& other) const {
        return x == other.x &&
               y == other.y &&
               font_px == other.font_px &&
               angle_deg == other.angle_deg &&
               argb == other.argb &&
               align == other.align &&
               font_id == other.font_id &&
               utf8_text == other.utf8_text &&
               letter_spacing == other.letter_spacing;
    }
    bool operator!=(const TextLayerMeta& other) const { return !(*this == other); }
};

/// État d'humidité persisté pour une tuile (mélange humide continu).
struct WetTileEntry {
    std::uint64_t tile_key = 0;
    float wetness = 0.0f;
    std::uint32_t pigment_argb = 0;
    std::uint64_t last_touch_seq = 0;
    double deposited_ms = 0.0;
    bool has_timestamp = false;

    bool operator==(const WetTileEntry& other) const {
        return tile_key == other.tile_key &&
               wetness == other.wetness &&
               pigment_argb == other.pigment_argb &&
               last_touch_seq == other.last_touch_seq &&
               has_timestamp == other.has_timestamp &&
               (!has_timestamp || deposited_ms == other.deposited_ms);
    }
    bool operator!=(const WetTileEntry& other) const { return !(*this == other); }
};

inline bool validLinkedSheetId(const std::string& id) noexcept {
    if (id.empty() || id.size() > 128) return false;
    for (const char c : id) {
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '_' || c == '-')) return false;
    }
    return true;
}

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
    // Version 5 (Jalon 4/5) : calques de réglage et de texte.
    bool has_adjust = false;
    AdjustLayerParams adjust{};
    bool has_text = false;
    TextLayerMeta text{};
    // Version 7 (évolution 21) : calques vectoriels natifs éditables.
    bool has_vector = false;
    VectorLayerData vector_data{};
    std::array<float, 6> raster_affine{1.f, 0.f, 0.f, 1.f, 0.f, 0.f};
    bool has_raster_affine = false;
    std::uint32_t linked_raster_id = 0;
    std::uint64_t flat_index_seq = 0;
    std::string linked_sheet_id;
    std::uint32_t linked_sheet_layer = 0;

    // Version 16 (évolution 25) : relief d'empâtement affiché et déposé sur ce calque.
    bool relief = false;

    bool requiresRasterProjection() const noexcept { return has_raster_affine || linked_raster_id != 0 || linked_sheet_layer != 0; }

    bool isGroup() const noexcept { return kind == kNodeGroup; }
    bool isVector() const noexcept { return kind == kNodeVector; }

    bool operator==(const LayerState& other) const {
        return id == other.id &&
               order == other.order &&
               opacity == other.opacity &&
               blend_mode == other.blend_mode &&
               visible == other.visible &&
               alpha_lock == other.alpha_lock &&
               clip == other.clip &&
               relief == other.relief &&
               name == other.name &&
               kind == other.kind &&
               parent_id == other.parent_id &&
               group_flags == other.group_flags &&
               mask_default == other.mask_default &&
               has_adjust == other.has_adjust &&
               adjust == other.adjust &&
               has_text == other.has_text &&
               text == other.text &&
               has_vector == other.has_vector &&
               (!has_vector || vector_data == other.vector_data) &&
               linked_raster_id == other.linked_raster_id &&
               flat_index_seq == other.flat_index_seq &&
               linked_sheet_id == other.linked_sheet_id && linked_sheet_layer == other.linked_sheet_layer &&
               has_raster_affine == other.has_raster_affine &&
               (!has_raster_affine || raster_affine == other.raster_affine);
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
    // Version 6 : étape de redimensionnement de la toile (tailles avant / après) et métadonnées texte.
    bool has_canvas_resize = false;
    std::uint32_t prev_canvas_w = 0;
    std::uint32_t prev_canvas_h = 0;
    std::uint32_t next_canvas_w = 0;
    std::uint32_t next_canvas_h = 0;
    std::vector<std::pair<std::uint32_t, TextLayerMeta>> canvas_text_metas;
    // Version 14 : étape de réglages de calque (sans tuile).
    bool has_props = false;
    LayerPropsStep props;

    bool operator==(const UndoEntryIndex& other) const {
        return tiles == other.tiles && has_canvas_resize == other.has_canvas_resize &&
               prev_canvas_w == other.prev_canvas_w && prev_canvas_h == other.prev_canvas_h &&
               next_canvas_w == other.next_canvas_w && next_canvas_h == other.next_canvas_h &&
               canvas_text_metas == other.canvas_text_metas &&
               has_props == other.has_props && (!has_props || props == other.props);
    }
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
    std::vector<WetTileEntry> wet_tiles;
    // Version 6 : source de clonage (le journal qui la portait est vidé au checkpoint) et prochain identifiant de
    // calque quand il dépasse le plus grand identifiant présent (un calque annulé ne doit pas voir son id réutilisé).
    bool has_clone_source = false;
    float clone_src_x = 0.0f;
    float clone_src_y = 0.0f;
    std::int32_t clone_layer_id = 0;
    bool clone_aligned = true;
    bool clone_offset_set = false;   // décalage d'un clonage aligné déjà fixé
    float clone_offset_x = 0.0f;
    float clone_offset_y = 0.0f;
    std::uint32_t next_layer_id = 0;   // 0 = pas de valeur persistée
    // Version 8 : chaîne du journal au moment du checkpoint. Inactive pour un document antérieur (PROVENANCE_LEGACY_UNCHAINED).
    ProvenanceChain provenance;
    // Diagnostic (non persisté, hors comparaison) : nœuds réparés à la lecture d'un arbre invalide.
    std::uint32_t tree_repairs = 0;

    bool operator==(const DocState& other) const {
        return canvas_width == other.canvas_width &&
               canvas_height == other.canvas_height &&
               layers == other.layers &&
               tile_index == other.tile_index &&
               undo_history == other.undo_history &&
               seq == other.seq &&
               pack_filename == other.pack_filename &&
               wet_tiles == other.wet_tiles &&
               has_clone_source == other.has_clone_source &&
               (!has_clone_source || (clone_src_x == other.clone_src_x && clone_src_y == other.clone_src_y &&
                                      clone_layer_id == other.clone_layer_id &&
                                      clone_aligned == other.clone_aligned &&
                                      clone_offset_set == other.clone_offset_set &&
                                      (!clone_offset_set || (clone_offset_x == other.clone_offset_x &&
                                                             clone_offset_y == other.clone_offset_y)))) &&
               next_layer_id == other.next_layer_id &&
               provenance == other.provenance;
    }
    bool operator!=(const DocState& other) const { return !(*this == other); }
};

inline constexpr std::uint8_t kDocStateVersionV1 = 1;
inline constexpr std::uint8_t kDocStateVersion = 2;
inline constexpr std::uint8_t kDocStateVersionWithMasks = 3;
inline constexpr std::uint8_t kDocStateVersionWithGroups = 4;
inline constexpr std::uint8_t kDocStateVersionWithExtended = 5;
// Version 6 : calques de réglage complets (courbes, balance, flous directionnel et radial) et toile redimensionnée
// dans l'index d'historique. Écrite seulement si le document en a besoin ; la version 5 reste lue.
inline constexpr std::uint8_t kDocStateVersionWithAdjustFull = 6;
// Version 7 (évolution 21) : calques vectoriels (écrite uniquement si un calque vectoriel est présent).
inline constexpr std::uint8_t kDocStateVersionWithVector = 7;
// Version 8 : tout le contenu de la version 7, puis le bloc de provenance (longueur:u32, octets). Écrite seulement si
// `provenance.active` ; les versions 1 à 7 restent lues et réécrites telles quelles.
inline constexpr std::uint8_t kDocStateVersionWithProvenance = 8;
inline constexpr std::size_t kMaxProvenanceBlockBytes = 64u * 1024u;
// Versions 9 à 12 (atelier avancé) : contenu de la version 8, bloc de provenance compris (longueur 0 sans chaîne),
// plus les champs de calque désignés par leur nom.
inline constexpr std::uint8_t kDocStateVersionWithRasterAffine = 9;
inline constexpr std::uint8_t kDocStateVersionWithRasterLinks = 10;
inline constexpr std::uint8_t kDocStateVersionWithFlatIndices = 11;
inline constexpr std::uint8_t kDocStateVersionWithSheetLinks = 12;
// Version 13 : espacement des lettres des calques texte, écrite seulement si l'un d'eux en a un.
inline constexpr std::uint8_t kDocStateVersionWithTextSpacing = 13;
// 14 : historique des réglages de calque.
inline constexpr std::uint8_t kDocStateVersionWithPropsHistory = 14;
// 15 : espacement du texte et historique des réglages dans le même état.
inline constexpr std::uint8_t kDocStateVersionWithTextSpacingAndProps = 15;
// 16 : relief ; contient aussi l’espacement du texte et l’historique des réglages.
inline constexpr std::uint8_t kDocStateVersionWithRelief = 16;
inline constexpr std::size_t kMaxPersistedWetTiles = 512;
inline constexpr const char* kStateFileName = "state.bin";
inline constexpr const char* kStateTmpFileName = "state.tmp";
inline constexpr const char* kWetTilesFileName = "wet_tiles.bin";
inline constexpr const char* kWetTilesTmpFileName = "wet_tiles.tmp";

/// Sérialise `state` en format binaire versionné (version en tête, CRC32 final).
std::vector<std::uint8_t> serializeDocState(const DocState& state);

/// Désérialise un tampon binaire en `DocState`. Refuse un CRC invalide sans planter.
/// `maxVersion` plafonne les versions acceptées (tests de compatibilité : lecteur antérieur à la version 4).
/// En version 4+, un arbre invalide est réparé (voir repairLayerTree), jamais refusé.
DocStatus deserializeDocState(const std::uint8_t* data, std::size_t size, DocState& out,
                              std::uint8_t maxVersion = kDocStateVersionWithRelief);

/// Sérialise / désérialise et persiste atomiquement `wet_tiles.bin` (borné à `kMaxPersistedWetTiles`).
std::vector<std::uint8_t> serializeWetTiles(const std::vector<WetTileEntry>& tiles);
DocStatus deserializeWetTiles(const std::uint8_t* data, std::size_t size, std::vector<WetTileEntry>& out);
DocStatus saveWetTilesAtomic(const std::string& doc_dir, const std::vector<WetTileEntry>& tiles);
DocStatus loadWetTiles(const std::string& doc_dir, std::vector<WetTileEntry>& out);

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
