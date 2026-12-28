#pragma once
// Contrat partagé entre le magasin de tuiles (T2) et le fichier tiles.pack (T3).
// Ne pas modifier sans mettre à jour docs/architecture.md.
#include <cstdint>
#include <vector>

namespace esquisse {

using TileKey = std::uint64_t;      // (calque:u16 << 32) | (tx:u16 << 16) | ty:u16
using ColdHandle = std::uint64_t;   // position opaque dans le stockage froid

inline TileKey makeTileKey(std::uint16_t layer, std::uint16_t tx, std::uint16_t ty) {
    return (static_cast<TileKey>(layer) << 32) | (static_cast<TileKey>(tx) << 16) | ty;
}

// Bit de plan dans l'espace libre d'une clé. Une tuile absente laisse le calque visible.
inline constexpr TileKey kLayerMaskPlane = TileKey{1} << 48;
inline constexpr bool isLayerMaskKey(TileKey key) noexcept { return (key & kLayerMaskPlane) != 0; }

// Plan de masque 8 bits (évolution 19) : une tuile = 256 x 256 octets (kMaskTileBytes), 255 = révélé.
// Distinct du plan hérité ci-dessus (RGBA, 256 Ko) : isLayerMaskKey() ne le reconnaît pas.
inline constexpr TileKey kLayerMask8Plane = TileKey{1} << 49;
inline constexpr bool isLayerMask8Key(TileKey key) noexcept { return (key & kLayerMask8Plane) != 0; }
// Hauteur d'empâtement (évolution 25) : plan 8 bits, au même format que le masque (bit 49) et distingué par le
// bit 51. Le bit 50 est pris par les drapeaux de masque de l'historique.
inline constexpr TileKey kLayerHeightPlane = kLayerMask8Plane | (TileKey{1} << 51);

// Stockage froid des tuiles déjà compressées (blocs opaques pour lui).
class ColdStorage {
public:
    virtual ~ColdStorage() = default;
    // Vrai lorsque les handles restent valides après un nouvel enregistrement de la même clé.
    virtual bool keepsOldHandles() const noexcept { return false; }
    // Enregistre un bloc et renvoie son handle. Ne garde pas de pointeur sur `block`.
    virtual ColdHandle put(TileKey key, const std::vector<std::uint8_t>& block) = 0;
    // Relit le bloc. Renvoie false si le handle est inconnu ou le bloc corrompu.
    virtual bool get(ColdHandle handle, std::vector<std::uint8_t>& out) = 0;
};

} // namespace esquisse
