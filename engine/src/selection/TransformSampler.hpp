#pragma once
// Transformation affine du contenu soulevé (v3) : échantillonnage CPU par bloc de destination.
// Pur et déterministe (calculs en double, arrondis fixes) : direct et rejeu donnent les mêmes pixels.
//
// Convention : (x', y') = (a·x + c·y + tx, b·x + d·y + ty), coordonnées de pixel continues (le centre du pixel (i, j)
// est (i + 0,5 ; j + 0,5)). Pour chaque pixel de destination, on lit la source en M⁻¹(centre) par interpolation
// bilinéaire sur des pixels prémultipliés ; hors de la boîte source, la source est transparente.
// Sous l'échelle 0,5, la source est d'abord réduite par moyennes de boîte 2×2 répétées (niveau L, cellules de 2^L px
// alignées sur la grille absolue de la toile : pas de raccord visible entre blocs) puis échantillonnée.
// Translation entière pure : les poids bilinéaires valent exactement 0 ou 1, la copie est exacte au pixel.
#include <array>
#include <cstdint>
#include <vector>

#include "core/RenderBackend.hpp"

namespace esquisse {

struct Affine {
    double a = 1.0, b = 0.0, c = 0.0, d = 1.0, tx = 0.0, ty = 0.0;

    bool isIdentity() const noexcept { return a == 1.0 && b == 0.0 && c == 0.0 && d == 1.0 && tx == 0.0 && ty == 0.0; }
};

inline constexpr double kTransformMinScale = 1.0 / 256.0;
inline constexpr double kTransformMaxScale = 256.0;
inline constexpr int kTransformMaxMipLevel = 8;
// Surface maximale (en pixels source, niveau 0) lue en une fois pour un bloc de destination : 1 Mpx = 4 Mo.
inline constexpr long kTransformMaxWindowPixels = 1L << 20;

Affine affineFromFloats(const float m[6]) noexcept;
bool invertAffine(const Affine& m, Affine& out) noexcept;
// Valeurs singulières de la partie linéaire (min <= max). Faux si la matrice n'est pas finie.
bool affineScales(const Affine& m, double& sMin, double& sMax) noexcept;
// Matrice utilisable : finie, inversible, échelles dans [kTransformMinScale, kTransformMaxScale].
bool isUsableAffine(const Affine& m) noexcept;
// Niveau de pré-filtre : 0 si l'échelle minimale est >= 0,5, sinon le plus grand L tel que 2^L <= 1 / s.
int transformMipLevel(const Affine& m) noexcept;
// Boîte englobante entière (arrondie vers l'extérieur) de l'image d'un rectangle ; non rognée.
CanvasRect transformedBounds(const Affine& m, const CanvasRect& r) noexcept;

// Fournisseur des pixels d'origine (déjà multipliés par la couverture de la sélection).
class LiftedSource {
public:
    virtual ~LiftedSource() = default;
    // Écrit w×h×4 octets prémultipliés pour le rectangle de toile [x0, x0 + w) × [y0, y0 + h) ; 0 hors de la
    // zone soulevée.
    virtual void readRegion(int x0, int y0, int w, int h, std::uint8_t* out) = 0;
};

class TransformRenderer {
public:
    // srcBox : zone soulevée (tout ce qui est hors de cette boîte est transparent).
    TransformRenderer(const Affine& m, const CanvasRect& srcBox, LiftedSource& src);

    bool valid() const noexcept { return valid_; }
    // Rend le rectangle de destination `dst` (w×h×4 octets prémultipliés dans `out`, ligne par ligne).
    void render(const CanvasRect& dst, std::uint8_t* out);

private:
    void renderBlock(const CanvasRect& dst, const CanvasRect& blk, std::uint8_t* out);

    Affine m_{};
    Affine inv_{};
    CanvasRect srcBox_{};
    LiftedSource& src_;
    int level_ = 0;
    bool valid_ = false;
    std::vector<std::uint8_t> win_;
    std::vector<std::uint8_t> mip_;
};

/// Grille 3×3 de points de contrôle (en coordonnées continues de toile) pour la déformation par maillage.
struct MeshGrid3x3 {
    float x[9]{};
    float y[9]{};
};

CanvasRect meshBounds(const MeshGrid3x3& mesh) noexcept;

/// Échantillonneur CPU déterministe pour la déformation par maillage 3×3 (4 quadrilatères).
class MeshRenderer {
public:
    MeshRenderer(const MeshGrid3x3& mesh, const CanvasRect& srcBox, LiftedSource& src);

    bool valid() const noexcept { return valid_; }
    void render(const CanvasRect& dst, std::uint8_t* out);

private:
    struct SourceTile {
        int x = -1;
        int y = -1;
        unsigned lastUse = 0;
        std::vector<std::uint8_t> pixels;
    };

    const std::uint8_t* sourcePixel(int x, int y);
    std::array<SourceTile, 8> sourceTiles_{};
    unsigned useCount_ = 0;
    MeshGrid3x3 mesh_{};
    CanvasRect srcBox_{};
    LiftedSource& src_;
    bool valid_ = false;
};

} // namespace esquisse
