#pragma once

#include "brush/BrushParams.hpp"
#include "doc/journal.hpp"
#include "selection/SelectionMask.hpp"
#include "input/InputStage.hpp"
#include "vector/VectorTypes.hpp"

#include <array>
#include <map>
#include <cstdint>
#include <string>
#include <vector>

namespace esquisse {

inline constexpr std::uint8_t kRecordPayloadVersionV1 = 1;
inline constexpr std::uint8_t kRecordPayloadVersion = 2;
inline constexpr std::uint8_t kSelectionRecordVersion = 1;

/*
 * Encodage binaire petit-boutiste des charges utiles du journal (`journal.bin`).
 * Chaque charge utile commence par un octet de version (`kRecordPayloadVersion = 2` ;
 * la lecture de la version 1 reste prise en charge).
 *
 * 1. STROKE_BEGIN (v1 : 75 octets, v2 : 88 octets, v3 : 92, v4 : 94, v5 : 98) :
 *    - version:u8 (= 1 à 5)
 *    - layer_id:u32
 *    - preset:u8 (0=Pencil..3=Eraser, 4=Marker, 5=Soft, 6=Watercolor, 7=Smudge)
 *    - color:u32 (0xAARRGGBB)
 *    - opacity:f32
 *    - seed:u64
 *    - BrushParams (53 octets) :
 *        baseRadius:f32, minRadiusFactor:f32, maxRadiusFactor:f32,
 *        minOpacityFactor:f32, maxOpacityFactor:f32, hardness:f32,
 *        grainStrength:f32, spacingRatio:f32, taperLengthPx:f32,
 *        speedSensitivity:f32, dwellBoost:f32, erase:u8 (0|1),
 *        scatter:f32, angleJitter:f32
 *    - v2 uniquement (+13 octets) :
 *        symmetryMode:u8 (0..4), symmetryCx:f32, symmetryCy:f32, symmetryRadialCount:i32 (u32)
 *    - v3 uniquement (+4 octets) : stabilization:f32
 *    - v4 uniquement (+2 octets) : startStyle:u8, endStyle:u8 (0=Legacy, 1=Round, 2=Soft, 3=Tapered) ;
 *      absents en v1 à v3 : Legacy (comportement d'avant les styles de trait)
 *    - v6 (v5 + bloc « sélection », voir 7) : la sélection active pendant le trait. Les traits, la gomme, l'estompe
 *      et l'aquarelle sont limités à sa couverture (peindre dans la sélection, partie C). Écrite seulement si une
 *      sélection existe : sans sélection la charge utile reste en v5, octet pour octet (anciens journaux inchangés).
 *      Choix : la description complète est répétée dans chaque STROKE_BEGIN / FILL concerné (plutôt qu'un
 *      enregistrement SELECTION_STATE à état) : comme SELECTION_ERASE / TRANSFORM, chaque enregistrement se rejoue seul,
 *      sans dépendre de ce qui précède (point de reprise, aperçu de la frise, rejeu partiel). Coût : un trait sous
 *      sélection pèse ~8 octets par point de contour de plus dans le journal.
 *    - v5 (+4 octets) : tiltResponse:f32 (0..1, réponse du tampon à l'inclinaison) ; absent en v1 à v4 : 0, donc
 *      l'inclinaison n'a aucun effet et les anciens journaux se rejouent au pixel près.
 *
 *    Mode ombrage (inclinaison virtuelle au doigt) : AUCUN champ dédié. Le moteur applique l'inclinaison
 *    virtuelle et l'azimut simulé (état lissé par 1€ filter, donc dépendant de l'historique du trait) AVANT
 *    d'écrire les STROKE_SAMPLES : les échantillons journalisés portent déjà `tilt` et `orientation` transformés,
 *    comme ils portent déjà la sortie de l'étage d'entrée (filtre, pression simulée). Le rejeu applique
 *    buildStroke(params avec tiltResponse, échantillons) et obtient exactement les mêmes tampons que le direct,
 *    sans connaître l'option ni refaire le lissage.
 *
 * 2. STROKE_SAMPLES (5 + 24*N octets) :
 *    - version:u8 (= 1 ou 2)
 *    - count:u32
 *    - count × StrokeSample (24 octets chacun) :
 *        x:f32, y:f32, t:f32, pressure:f32, tilt:f32, orientation:f32
 *
 * 3. STROKE_END / STROKE_CANCEL / UNDO / REDO (1 octet) :
 *    - version:u8 (= 1 ou 2)
 *
 * 4. LAYER_OP :
 *    - version:u8 (= 1 ou 2)
 *    - op:u8 (1=Add, 2=Remove, 3=SetActive, 4=SetProps, 5=Move [v2], 6=SetName [v2])
 *    - layer_id:u32
 *    - selon op :
 *      - Add (1) / Move (5) : index:i32 (encodé u32)      -> 10 octets
 *      - Remove (2) / SetActive (3) : (rien)             ->  6 octets
 *      - SetProps (4) : opacity:f32, blend_mode:i32,
 *                       flags:u8 (b0=visible, b1=alpha_lock, b2=clip) -> 15 octets
 *      - SetName (6) : name_len:u32, utf8[name_len]
 *
 * 5. FILL (26 octets, v3 : 26 + bloc sélection) :
 *    - version:u8 (= 2 ou 3)
 *    - layer_id:u32, cx:f32, cy:f32, argb:u32, tolerance:f32, gap_px:i32 (u32), reference_all:u8 (0|1)
 *    - v3 uniquement : bloc « sélection » (voir 7) : la sélection active ; le remplissage est multiplié par sa couverture.
 *      Écrite seulement si une sélection existe : sans sélection la charge utile reste en v2, octet pour octet.
 *
 *    - v5 : v2 + under_px:u8 (1..8) + bloc sélection (toujours présent) + target:u8 ; écrite seulement si under_px > 0.
 *
 * 6. IMPORT (14 + path_len octets) :
 *    - version:u8 (= 2)
 *    - layer_id:u32, insert_index:i32 (u32), mode:u8, path_len:u32, utf8[path_len]
 *
 * 7. Enregistrements v3 (sélection et transformation), version propre `kSelectionRecordVersion = 1`.
 *    Bloc « sélection » commun (la description COMPLÈTE, le rejeu n'a besoin d'aucun état) :
 *      - whole:u8 (1 = pas de sélection, tout le calque : rien d'autre dans le bloc)
 *      - sinon : invert:u8 (0|1), polygon_count:u32, puis polygon_count × {
 *          mode:u8 (1 = ajouter, 2 = retirer), n:u32 (>= 3), n × (x:f32, y:f32) }
 *      Le drapeau d'inversion s'applique après tous les polygones ; règle non-nul, voir selection/SelectionMask.hpp.
 *    - SELECTION_ERASE (11) : version:u8, layer_id:u32, bloc sélection
 *    - SELECTION_TO_LAYER (12) : version:u8, layer_id:u32, new_layer_id:u32, cut:u8 (0|1), bloc sélection
 *      (le nouveau calque est inséré au-dessus de layer_id, nom « Sélection » ; new_layer_id fixé pour le rejeu)
 *    - TRANSFORM (10) : version:u8, layer_id:u32, m:6 × f32 (a, b, c, d, tx, ty ; x' = a·x + c·y + tx, y' = b·x + d·y + ty),
 *      bloc sélection
 *    Les journaux antérieurs n'ont aucun de ces enregistrements : ils restent lisibles tels quels.
 *
 * 8. Masques 8 bits (évolution 19). Chaque nouveauté n'est écrite que lorsqu'elle sert : sans masque, les charges
 *    utiles restent celles d'avant, octet pour octet.
 *    - STROKE_BEGIN v7 : v5 + bloc sélection (toujours présent) + target:u8 (1 = masque ; layer_id = nœud porteur).
 *    - FILL v4 : v2 + bloc sélection (toujours présent) + target:u8.
 *    - SELECTION_ERASE version 2 : version 1 + target:u8.
 *    - TRANSFORM et TRANSFORM_MESH version 2 : version 1 + with_mask:u8.
 *    - LAYER_OP version 3 : MaskAdd (node_id, mode:u8, bloc sélection), MaskRemove (node_id, apply:u8),
 *      MaskInvert (node_id), MaskEnable (node_id, enabled:u8), Duplicate (source_id, count:u32, ids:u32[count]).
 *    - LAYER_EXTRA : op 5 / 6 = miroir horizontal / vertical avec le masque ; op 7 = fusion vers le bas d'un calque
 *      écrêté sur sa base (écrêtage cuit).
 *
 * 9. Authenticité (évolution 20). Écrits seulement dans un document chaîné ; sans information, les versions précédentes
 *    restent produites, octet pour octet.
 *    - STROKE_BEGIN v9 : champs de la version 5 (98 octets) + input_source_flags:u8 (décalage 98, voir kInput* dans
 *      doc/provenance_chain.hpp) + bloc sélection (toujours présent) + target:u8 + la même fin étendue facultative
 *      qu'aux versions 5 à 7. Écrite seulement si input_source_flags est non nul (0 = source inconnue).
 *    - STROKE_END v3 : voir StrokeEndPayload (doc/journal.hpp).
 *    - PROVENANCE_GENESIS (28) et PROVENANCE_SESSION (29) : doc/journal.hpp.
 *
 * 10. Historique des réglages de calque : un enregistrement STROKE_SAMPLES écrit HORS de tout trait, juste après le
 *    LAYER_OP SetProps qu'il qualifie. Tous les lecteurs publiés ignorent un tel enregistrement sans le décoder (et la
 *    v1.3.1 tronque les types au-delà de 26). Charge utile : marque:u8 (= 0x50), sorte:u8 (1 = étape, 2 = annulation,
 *    3 = rétablissement), layer_id:u32, puis les réglages (opacity:f32, blend_mode:i32, flags:u8) : ceux d'avant
 *    pour une étape, ceux d'avant puis d'après pour un rétablissement (le point de reprise ne garde pas la pile de
 *    rétablissement : la marque doit suffire à refaire l'étape). Sans marque, un SetProps n'est pas une étape (anciens journaux). Annuler ou rétablir un réglage
 *    n'écrit jamais UNDO / REDO, seulement un SetProps et sa marque : la pile d'un ancien lecteur, qui ne connaît pas
 *    ces étapes, reste alignée.
 * 11. STROKE_BEGIN v11, réglages facultatifs (écrite seulement si l'un d'eux sert ; la version 10 est réservée) :
 *    champs de la version 5 + input_source_flags:u8 (0 permis) + réglages:u32 (masque de bits, non nul) + données dans
 *    l'ordre des bits + bloc sélection (toujours présent) + target:u8 + la même fin étendue facultative.
 *    - bit 0 : liftTaper:f32 (finition de pointe à la levée, ]0, 1])
 *    - bit 5 : n:u16 (1..256), n × (tx:u16, ty:u16, humidité:u8) — mélange humide évolutif (évolution 22)
 *    - bit 4 : dryAccumulation (aucune donnée)
 *    - bit 3 : spectralMix (aucune donnée : mélange pigmentaire spectral à la fusion)
 *    - bit 2 : grainLift (aucune donnée : gomme « mie de pain » grainée à la fusion)
 *    - bit 1 : symmetryOrganic:f32 (symétrie organique, ]0, 1] ; graine = celle du trait)
 */


// Tuile encore humide du calque au départ d'un trait à mélange évolutif (humidité effective sur 255).
struct WetSpot {
    std::uint16_t tx = 0;
    std::uint16_t ty = 0;
    std::uint8_t wetness = 0;
};
inline constexpr std::size_t kMaxWetSpots = 256;

struct StrokeBeginPayload {
    std::uint32_t layerId = 0;
    std::uint8_t preset = 0;
    std::uint32_t color = 0xFF000000u;
    float opacity = 1.0f;
    std::uint64_t seed = 0;
    BrushParams params{};
    std::uint8_t symmetryMode = 0;
    float symmetryCx = 0.0f;
    float symmetryCy = 0.0f;
    std::int32_t symmetryRadialCount = 0;
    float symmetryOrganic = 0.0f; // v11 : variation des branches reflétées (0..1)
    float stabilization = 0.0f; // v3 : niveau de stabilisation [0,1] (0 pour les anciens journaux)
    SelectionDesc selection{};  // v6 : sélection active pendant le trait (whole = pas de sélection : charge utile v5)
    bool targetMask = false;    // v7 : trait dans le masque du nœud layerId (absent = pixels)
    std::uint8_t tileableMode = 0; // v8 : 0=off, 1=X+Y, 2=X seul, 3=Y seul
    float wetPickup = 0.0f;     // v8 : reprise de peinture humide (0..1)
    double timestampMs = 0.0;   // horodatage du début du trait (mélange humide déterministe)
    float wetSampleX = 0.0f;    // point d'échantillonnage humide exact (coordonnées de toile)
    float wetSampleY = 0.0f;
    bool hasWetSamplePos = false;
    std::vector<WetSpot> wetMap; // v11 : non vide = le mélange évolue le long du geste
    float smudgeStrength = 0.6f;
    std::uint8_t inputSourceFlags = 0; // v9 : source et intégrité de l'entrée, sans effet sur les pixels
    bool vectorCut = false;            // gomme sur calque vectoriel : couper au lieu de supprimer les chemins
};

struct PropsMarkRecord {
    enum class Kind : std::uint8_t { Step = 1, Undo = 2, Redo = 3 };
    Kind kind = Kind::Step;
    std::uint32_t layerId = 0;
    LayerSettings before; // Step et Redo
    LayerSettings after;  // Redo seulement
};

enum class LayerOpKind : std::uint8_t {
    Add = 1,
    Remove = 2,
    SetActive = 3,
    SetProps = 4,
    Move = 5,
    SetName = 6,
    SetMask = 7,
    // Évolution 19 (charge utile en version 3). Les valeurs 14 à 17 sont réservées aux masques.
    GroupAdd = 8,
    Reparent = 9,
    Ungroup = 10,
    GroupRemove = 11,
    GroupFlatten = 12,
    GroupWrap = 13,
    MaskAdd = 14,      // layerId = nœud, maskMode, mask (sélection)
    MaskRemove = 15,   // maskFlag = appliquer aux pixels
    MaskInvert = 16,
    MaskEnable = 17,   // maskFlag = activé
    Duplicate = 18,    // calque masqué ou groupe : layerId = source, ids = nouveaux ids du sous-arbre
    SetVisibility = 19,
    SetRasterAffine = 20,
    AddRasterLink = 21,
    DetachRasterLink = 22,
    RecolorFlat = 23,
    AddSheetRasterLink = 24,
    DetachSheetRasterLink = 25,
    ShadePass = 26,  // layerId = encrage, newLayerId = calque d'ombre créé au-dessus
    SetRelief = 27   // évolution 25 : maskFlag = relief activé
};

struct LayerOpPayload {
    LayerOpKind op = LayerOpKind::Add;
    std::uint32_t layerId = 0;
    std::int32_t index = 0;
    float opacity = 1.0f;
    std::int32_t blendMode = 0;
    bool visible = true;
    bool alphaLock = false;
    bool clip = false;
    std::string name;
    std::map<std::uint32_t, bool> visibility;
    std::uint8_t flatLabel = 0;
    std::uint32_t flatFrom = 0;
    std::uint32_t flatTo = 0;
    std::array<float, 6> rasterAffine{1.f, 0.f, 0.f, 1.f, 0.f, 0.f};
    SelectionDesc mask{}; // whole retire le masque, autrement la sélection donne la couverture à conserver
    // Groupes : layerId désigne le nœud (ou le groupe créé) ; index est un rang parmi les frères (-1 = au-dessus).
    std::uint32_t parentId = 0;
    std::uint32_t newLayerId = 0;        // GroupFlatten : calque créé
    std::vector<std::uint32_t> ids;      // GroupWrap : nœuds rangés dans le groupe ; Duplicate : nouveaux ids
    std::uint8_t maskMode = 0;           // MaskAdd : ES_MASK_*
    bool maskFlag = false;               // MaskRemove : appliquer ; MaskEnable : activé
    std::int32_t shadeStepX = 0;         // ShadePass : pas unitaire vers la lumière (Q16)
    std::int32_t shadeStepY = 0;
    std::uint32_t shadeDistance = 0;     // portée en pixels
    std::uint32_t shadeArgb = 0;
};

struct FillPayload {
    std::uint32_t layerId = 0;
    float cx = 0.0f;
    float cy = 0.0f;
    std::uint32_t argb = 0;
    float tolerance = 0.0f;
    std::int32_t gapPx = 0;
    bool referenceAll = false;
    SelectionDesc selection{};  // v3 : sélection active pendant le remplissage (whole = pas de sélection : charge utile v2)
    bool targetMask = false;    // v4 : remplissage du masque du nœud layerId
    std::uint8_t underPx = 0;   // v5 : débordement glissé sous le trait (destination-over), 0 = aucun
};

struct ImportPayload {
    std::uint32_t layerId = 0;
    std::int32_t insertIndex = 0;
    std::uint8_t mode = 0;
    std::string assetPath;
    int x = -1;
    int y = -1;
};

struct SelectionEraseRecord {
    std::uint32_t layerId = 0;
    SelectionDesc selection;
    bool targetMask = false;   // version 2 : effacement dans le masque du nœud layerId
};

struct SelectionToLayerRecord {
    std::uint32_t layerId = 0;
    std::uint32_t newLayerId = 0;
    bool cut = false;
    SelectionDesc selection;
};

struct TransformRecord {
    std::uint32_t layerId = 0;
    float m[6] = {1.f, 0.f, 0.f, 1.f, 0.f, 0.f};
    SelectionDesc selection;
    bool withMask = false;   // version 2 : le masque lié suit (absent : un ancien rejeu ne le transforme pas)
};

struct TilePatchEntry {
    std::uint16_t tx = 0;
    std::uint16_t ty = 0;
    std::uint8_t kind = 0;   // 0=Empty, 1=Uniform(4B), 2=Lz4, 3=Raw
    std::uint32_t uniform = 0;
    std::vector<std::uint8_t> data;
};

struct SelectiveUndoRecord {
    std::uint32_t targetStep = 0;
    std::uint32_t layerId = 0;
    float keep = 0.f;   // part d'opacité conservée ; 0 = trait retiré (format d'origine, version 1)
    std::vector<TilePatchEntry> tiles;
};

inline constexpr std::size_t kMaxForkLayerNameBytes = 4096;

/// Plus long préfixe de `text` d'au plus `maxBytes` octets qui ne coupe pas un caractère UTF-8.
inline std::string utf8Prefix(const std::string& text, std::size_t maxBytes) {
    if (text.size() <= maxBytes) {
        return text;
    }
    std::size_t end = maxBytes;
    while (end > 0 && (static_cast<unsigned char>(text[end]) & 0xC0u) == 0x80u) {
        --end;
    }
    return text.substr(0, end);
}

struct ForkLayerRecord {
    std::uint32_t step = 0;
    std::uint32_t sourceLayerId = 0;
    std::uint32_t newLayerId = 0;
    std::int32_t insertIndex = 0;
    float opacity = 1.0f;
    std::int32_t blendMode = 0;
    std::uint8_t flags = 1u;   // visible=1
    std::string name;
    std::vector<TilePatchEntry> tiles;
    bool external = false;   // version 2 : contenu venu d'un pair (specs/evolutions/23)
};

struct LayerExtraRecord {
    std::uint8_t op = 0;       // 1=MergeDown, 2=Clear, 3=FlipH, 4=FlipV
    std::uint32_t layerId = 0;
};

struct AdjustColorRecord {
    std::uint32_t layerId = 0;
    float hueDeg = 0.0f;
    float saturation = 0.0f;
    float lightness = 0.0f;
    float contrast = 0.0f;
    float blurPx = 0.0f;
    SelectionDesc selection;
};

struct GradientRecord {
    std::uint32_t layerId = 0;
    float x0 = 0.0f, y0 = 0.0f, x1 = 0.0f, y1 = 0.0f;
    std::uint32_t color0 = 0;
    std::uint32_t color1 = 0;
    std::uint8_t type = 0;   // 0=linéaire, 1=radial
    SelectionDesc selection;
};

struct PatternRecord {
    std::uint32_t layerId = 0;
    std::uint8_t patternId = 0;
    float scale = 1.0f;
    float angleDeg = 0.0f;
    std::uint32_t argb = 0;
    SelectionDesc selection;
};

struct TransformMeshRecord {
    std::uint32_t layerId = 0;
    float xy[18]{};
    SelectionDesc selection;
    bool withMask = false;   // version 2, comme TRANSFORM
};

struct TextRecord {
    std::uint32_t layerId = 0;
    std::int32_t x0 = 0;
    std::int32_t y0 = 0;
    std::uint32_t w = 0;
    std::uint32_t h = 0;
    std::uint32_t argb = 0;
    std::uint32_t rawBytes = 0;
    std::vector<std::uint8_t> lz4Alpha;
    SelectionDesc selection;
};

struct LiquifyRecord {
    std::uint32_t layerId = 0;
    std::uint8_t mode = 0; // 0=Push, 1=Bloat, 2=Pinch, 3=Swirl, 4=Reconstruct
    float radiusPx = 60.0f;
    float strength = 0.5f;
    std::vector<float> xy;
    std::vector<float> pressure; // v3 : une valeur 0..1 par point ; vide = 1 partout (v1/v2)
    SelectionDesc selection;
    std::vector<TilePatchEntry> refTiles; // v2 (mode == 4) : tuiles de référence pour rejeu déterministe
};

struct AdjustV2Record {
    std::uint32_t layerId = 0;
    float hueDeg = 0.0f;
    float saturation = 0.0f;
    float lightness = 0.0f;
    float contrast = 0.0f;
    float blurPx = 0.0f;
    std::array<std::uint8_t, 256> curvesLuma{};
    std::array<std::uint8_t, 256> curvesR{};
    std::array<std::uint8_t, 256> curvesG{};
    std::array<std::uint8_t, 256> curvesB{};
    float balShadows[3] = {0.0f, 0.0f, 0.0f};
    float balMidtones[3] = {0.0f, 0.0f, 0.0f};
    float balHighlights[3] = {0.0f, 0.0f, 0.0f};
    bool gradientMapEnabled = false;
    std::uint32_t gradColor0 = 0;
    std::uint32_t gradColor1 = 0;
    float motionBlurPx = 0.0f;
    float motionAngleDeg = 0.0f;
    float radialBlurPx = 0.0f;
    float radialCx = 0.0f;
    float radialCy = 0.0f;
    float sharpenAmount = 0.0f;
    float grainAmount = 0.0f;
    float halftonePx = 0.0f;
    SelectionDesc selection{};
};

/** Identifiant de police utilisable comme nom de fichier sous `fonts/` : sans chemin ni remontée. */
inline bool isSafeFontId(const std::string& id) noexcept {
    if (id.empty() || id.size() > 63u || id.find("..") != std::string::npos) {
        return false;
    }
    for (const char c : id) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                        c == '.' || c == '_' || c == '-';
        if (!ok) {
            return false;
        }
    }
    return true;
}

struct TextLayerRecord {
    std::uint8_t op = 0; // 1=Add, 2=Update
    std::uint32_t layerId = 0;
    std::uint32_t parentId = 0;
    std::int32_t indexInParent = -1;
    float x = 0.0f;
    float y = 0.0f;
    float fontPx = 24.0f;
    float angleDeg = 0.0f;
    std::uint32_t argb = 0xFF000000u;
    std::int32_t align = 0;
    std::string fontId;
    std::string utf8Text;
    float letterSpacing = 0.0f; // en fraction de fontPx ; écrit après le texte seulement s'il est non nul
};

inline constexpr float kMinLetterSpacing = -0.25f;
inline constexpr float kMaxLetterSpacing = 2.0f;

struct CanvasOpRecord {
    std::uint8_t op = 0; // 1=Crop, 2=Resize, 3=Transform
    std::int32_t x = 0;
    std::int32_t y = 0;
    std::int32_t width = 0;
    std::int32_t height = 0;
    std::int32_t anchor = 0;
    std::int32_t resample = 0;
    std::int32_t transformOp = 0;
};

struct CloneSourceRecord {
    bool active = false; // false = clear source, true = set source
    float srcX = 0.0f;
    float srcY = 0.0f;
    std::int32_t layerId = 0;
    bool aligned = true;
};

struct AdjustLayerRecord {
    std::uint8_t op = 0; // 1=Add, 2=Set
    std::uint32_t layerId = 0;
    std::uint32_t parentId = 0;
    std::int32_t indexInParent = -1;
    AdjustV2Record adjust{};
};

/// Opérations vectorielles persistées dans `journal.bin` (`RecordType::VECTOR_OP = 27`).
/// op : 1=AddLayer, 2=AddPath, 3=UpdatePath, 4=RemovePath, 5=TranslatePath, 6=Rasterize, 7=ReplaceLayerData.
struct VectorOpRecord {
    std::uint8_t op = 0;
    std::uint32_t layerId = 0;
    std::uint32_t parentId = 0;
    std::int32_t indexInParent = -1;
    std::int32_t pathIndex = -1;
    float dx = 0.0f;
    float dy = 0.0f;
    VectorPath path{};
    VectorLayerData layerData{};
    std::vector<VectorPath> pieces{};   // op 8 : morceaux qui remplacent le chemin pathIndex
};

std::vector<std::uint8_t> encodeNamedSelection(const SelectionDesc& selection);
bool decodeNamedSelection(const std::vector<std::uint8_t>& bytes, SelectionDesc& selection);
std::vector<std::uint8_t> encodeSelectionErase(const SelectionEraseRecord& in);
bool decodeSelectionErase(const std::vector<std::uint8_t>& buf, SelectionEraseRecord& out);
std::vector<std::uint8_t> encodeSelectionToLayer(const SelectionToLayerRecord& in);
bool decodeSelectionToLayer(const std::vector<std::uint8_t>& buf, SelectionToLayerRecord& out);
std::vector<std::uint8_t> encodeTransform(const TransformRecord& in);
bool decodeTransform(const std::vector<std::uint8_t>& buf, TransformRecord& out);
std::vector<std::uint8_t> encodeSelectiveUndo(const SelectiveUndoRecord& in);
bool decodeSelectiveUndo(const std::vector<std::uint8_t>& buf, SelectiveUndoRecord& out);
std::vector<std::uint8_t> encodeForkLayer(const ForkLayerRecord& in);
bool decodeForkLayer(const std::vector<std::uint8_t>& buf, ForkLayerRecord& out);
std::vector<std::uint8_t> encodeLayerExtra(const LayerExtraRecord& in);
bool decodeLayerExtra(const std::vector<std::uint8_t>& buf, LayerExtraRecord& out);
std::vector<std::uint8_t> encodeAdjustColor(const AdjustColorRecord& in);
bool decodeAdjustColor(const std::vector<std::uint8_t>& buf, AdjustColorRecord& out);
std::vector<std::uint8_t> encodeGradient(const GradientRecord& in);
bool decodeGradient(const std::vector<std::uint8_t>& buf, GradientRecord& out);
std::vector<std::uint8_t> encodePattern(const PatternRecord& in);
bool decodePattern(const std::vector<std::uint8_t>& buf, PatternRecord& out);
std::vector<std::uint8_t> encodeTransformMesh(const TransformMeshRecord& in);
bool decodeTransformMesh(const std::vector<std::uint8_t>& buf, TransformMeshRecord& out);
std::vector<std::uint8_t> encodeText(const TextRecord& in);
bool decodeText(const std::vector<std::uint8_t>& buf, TextRecord& out);
std::vector<std::uint8_t> encodeLiquify(const LiquifyRecord& in);
bool decodeLiquify(const std::vector<std::uint8_t>& buf, LiquifyRecord& out);
std::vector<std::uint8_t> encodeAdjustV2(const AdjustV2Record& in);
bool decodeAdjustV2(const std::vector<std::uint8_t>& buf, AdjustV2Record& out);
std::vector<std::uint8_t> encodeTextLayer(const TextLayerRecord& in);
bool decodeTextLayer(const std::vector<std::uint8_t>& buf, TextLayerRecord& out);
std::vector<std::uint8_t> encodeCanvasOp(const CanvasOpRecord& in);
bool decodeCanvasOp(const std::vector<std::uint8_t>& buf, CanvasOpRecord& out);
std::vector<std::uint8_t> encodeCloneSource(const CloneSourceRecord& in);
bool decodeCloneSource(const std::vector<std::uint8_t>& buf, CloneSourceRecord& out);
std::vector<std::uint8_t> encodeAdjustLayer(const AdjustLayerRecord& in);
bool decodeAdjustLayer(const std::vector<std::uint8_t>& buf, AdjustLayerRecord& out);
std::vector<std::uint8_t> encodeVectorOp(const VectorOpRecord& in);
bool decodeVectorOp(const std::vector<std::uint8_t>& buf, VectorOpRecord& out);

std::vector<std::uint8_t> encodeStrokeBegin(const StrokeBeginPayload& in);
bool decodeStrokeBegin(const std::vector<std::uint8_t>& buf, StrokeBeginPayload& out);

std::vector<std::uint8_t> encodeStrokeSamples(const std::vector<StrokeSample>& samples);
bool decodeStrokeSamples(const std::vector<std::uint8_t>& buf, std::vector<StrokeSample>& out);

std::vector<std::uint8_t> encodeEmptyRecordPayload();
bool decodeEmptyRecordPayload(const std::vector<std::uint8_t>& buf);

/// Version 3, ou charge utile vide (version 2) si tous les champs sont nuls.
std::vector<std::uint8_t> encodeStrokeEnd(const StrokeEndPayload& in);
bool decodeStrokeEnd(const std::vector<std::uint8_t>& buf, StrokeEndPayload& out);

std::vector<std::uint8_t> encodeLayerOp(const LayerOpPayload& in);
bool decodeLayerOp(const std::vector<std::uint8_t>& buf, LayerOpPayload& out);
std::vector<std::uint8_t> encodePropsMark(const PropsMarkRecord& in);
/// Faux pour tout autre contenu, dont de vrais échantillons (leur premier octet vaut 1 ou 2).
bool decodePropsMark(const std::vector<std::uint8_t>& buf, PropsMarkRecord& out);

std::vector<std::uint8_t> encodeFill(const FillPayload& in);
bool decodeFill(const std::vector<std::uint8_t>& buf, FillPayload& out);

std::vector<std::uint8_t> encodeImport(const ImportPayload& in);
bool decodeImport(const std::vector<std::uint8_t>& buf, ImportPayload& out);

} // namespace esquisse
