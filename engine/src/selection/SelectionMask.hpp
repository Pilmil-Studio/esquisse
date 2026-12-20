#pragma once
// Sélection au lasso : description géométrique et masque de couverture 8 bits par tuile (v3).
// Tout est pur et déterministe : la couverture d'une tuile ne dépend que de la description et de (tx, ty), ce qui
// garantit que le rejeu du journal redonne exactement les pixels du direct.
//
// Modèle :
// - description = liste de polygones (mode « ajouter » ou « retirer ») puis un drapeau d'inversion appliqué à la fin ;
// - couverture d'un polygone : règle de remplissage NON-NUL (un lasso qui se recoupe sélectionne tout ce qu'il
//   entoure, quel que soit le sens des boucles), kSelectionSubsamples sous-échantillons verticaux par pixel et
//   couverture horizontale exacte (pas de crénelage visible sur les bords) ;
// - combinaison dans l'ordre des polygones : ajouter = somme saturée à 255, retirer = différence saturée à 0 ;
//   inversion finale : 255 − couverture ;
// - `whole` = « pas de sélection » : couverture 255 partout (tout le calque).
#include <cstddef>
#include <cstdint>
#include <vector>

#include "core/RenderBackend.hpp"

namespace esquisse {

inline constexpr int kSelectionTileSize = 256;
inline constexpr int kSelectionSubsamples = 8;
inline constexpr std::size_t kSelectionTilePixels =
    static_cast<std::size_t>(kSelectionTileSize) * static_cast<std::size_t>(kSelectionTileSize);
inline constexpr std::uint8_t kSelectionModeAdd = 1;
inline constexpr std::uint8_t kSelectionModeSubtract = 2;
// Bornes de la description (protègent le journal et le rejeu).
inline constexpr std::size_t kSelectionMaxPolygons = 256;
inline constexpr std::size_t kSelectionMaxPoints = 200000;   // total, tous polygones confondus

struct SelectionPolygon {
    std::uint8_t mode = kSelectionModeAdd;
    std::vector<float> xy;   // x0, y0, x1, y1... (polygone fermé implicitement)

    bool operator==(const SelectionPolygon& o) const { return mode == o.mode && xy == o.xy; }
};

struct SelectionDesc {
    bool whole = true;       // pas de sélection : tout le calque
    bool invert = false;
    float featherPx = 0.0f;  // adoucissement des bords (0 = net)
    float expandPx = 0.0f;   // extension (> 0) / contraction (< 0) en px [-20, +20]
    std::vector<SelectionPolygon> polys;

    bool operator==(const SelectionDesc& o) const {
        return whole == o.whole && invert == o.invert && featherPx == o.featherPx &&
               expandPx == o.expandPx && polys == o.polys;
    }
    std::size_t pointCount() const noexcept;
    void expand(float deltaPx) noexcept;
};

namespace SelectionMask {
// Dilatation (deltaPx > 0) ou érosion (deltaPx < 0) morphologique circulaire (-20..+20 px)
// sur un masque de couverture 8 bits de dimensions `w x h` et pas `stride` octets.
void expand(std::uint8_t* mask, int w, int h, int stride, float deltaPx);
} // namespace SelectionMask

// Boîte englobante (bornes entières, incluses-exclues) du support de la sélection, rognée à la toile.
// Toute la toile si `whole` ou `invert` ; vide si aucun polygone « ajouter » n'est dans la toile.
CanvasRect selectionBounds(const SelectionDesc& desc, int canvasW, int canvasH);

// Support complet de la couverture : selectionBounds élargie de la dilatation et du rayon d'adoucissement (la
// couverture déborde des polygones, jusque dans les tuiles voisines). À utiliser pour traiter des pixels.
CanvasRect selectionCoverageBounds(const SelectionDesc& desc, int canvasW, int canvasH);

enum class SelectionTileKind : std::uint8_t { Empty, Full, Partial };

// Couverture d'une tuile (256×256 octets, ligne par ligne) : écrit toujours les 65 536 octets.
// Renvoie Empty / Full si la tuile est entièrement à 0 / 255 (out est alors rempli quand même).
SelectionTileKind computeSelectionMaskTile(const SelectionDesc& desc, int tx, int ty, std::uint8_t* out);

// Cache de tuiles de masque (LRU, 32 tuiles par défaut = 2 Mo) pour une description donnée, qui ne doit pas changer
// pendant la vie du cache. Le pointeur renvoyé pour une tuile « Partial » reste valable jusqu'au prochain get().
class SelectionMaskCache {
public:
    explicit SelectionMaskCache(const SelectionDesc& desc, std::size_t capacity = 32);

    SelectionTileKind get(int tx, int ty, const std::uint8_t*& mask);
    std::size_t computeCount() const noexcept { return computeCount_; }

private:
    struct Slot {
        int tx = -1;
        int ty = -1;
        std::uint64_t lastUse = 0;
        SelectionTileKind kind = SelectionTileKind::Empty;
        std::vector<std::uint8_t> data;   // alloué à la première utilisation de l'emplacement
    };

    const SelectionDesc& desc_;
    std::size_t capacity_;
    std::uint64_t clock_ = 0;
    std::size_t computeCount_ = 0;
    std::vector<Slot> slots_;
};

} // namespace esquisse
