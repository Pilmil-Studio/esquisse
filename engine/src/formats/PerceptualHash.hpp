#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <string_view>

namespace esquisse::formats {

/// Seuils calibrés par défaut pour la correspondance perceptuelle sur copies recompressées.
inline constexpr int kDefaultPhashMaxDist = 8;
inline constexpr int kDefaultDhashMaxDist = 10;

/// Paire d'empreintes perceptuelles 64 bits calculées en flux lors de l'export.
struct PerceptualHashes {
    std::uint64_t phash64 = 0;
    std::uint64_t dhash64 = 0;
};

/// Accumulateur en flux à mémoire constante (~13 Ko, aucun tampon image complet) calculant
/// simultanément `phash_64` et `dhash_64` afin de permettre une reproduction exacte en JS
/// (`verifier.js`) à précision double IEEE-754 identique.
///
/// Spécification mathématique normative (parité C++17 / JS IEEE-754) :
///
/// 1. Luminance entière par pixel (canaux non prémultipliés) :
///    - Si `channels == 4` (R, G, B, A dans [0, 255]), composition sur blanc #FFFFFF :
///        c_out = (c * A + 255 * (255 - A) + 127) / 255   (division entière tronquée)
///      pour c dans {R, G, B}.
///    - Si `channels == 3` (R, G, B dans [0, 255]) :
///        c_out = c.
///    - Luminance BT.601 entière exacte dans [0, 255] :
///        Y = (299 * R_out + 587 * G_out + 114 * B_out + 500) / 1000
///
/// 2. Sous-échantillonnage boîte (box filter) vers une grille (GW, GH) :
///    - `phash_64` utilise (GW = 32, GH = 32).
///    - `dhash_64` utilise (GW = 9,  GH = 8).
///    - Sur chaque axe (W pour X avec GW, H pour Y avec GH) :
///      - Si W >= GW : la cellule bx in [0, GW) couvre l'intervalle entier semi-ouvert
///          [floor(bx * W / GW), floor((bx + 1) * W / GW))
///        (chaque pixel source x appartient à une unique cellule bx).
///      - Si W < GW : la cellule bx in [0, GW) échantillonne l'unique pixel le plus proche
///          sx = floor((bx + 0.5) * W / GW) = ((2 * bx + 1) * W) / (2 * GW).
///      - Règle symétrique en Y avec H et GH.
///    - Valeur double IEEE-754 de la cellule (bx, by) :
///        g[by][bx] = double(sum_Y) / double(count).
///
/// 3. Calcul de `phash_64` (DCT-II 2D séparable non normalisée en `double`) :
///    - Constante pi = 3.14159265358979323846 (identique à `Math.PI`).
///    - Passe 1 (lignes, y = 0..31, u = 0..7) :
///        rowDct[y][u] = sum_{x=0..31} g32[y][x] * cos(pi * (2 * x + 1) * u / 64.0)
///    - Passe 2 (colonnes, v = 0..7, u = 0..7) :
///        dct[v][u] = sum_{y=0..31} rowDct[y][u] * cos(pi * (2 * y + 1) * v / 64.0)
///    - Extraction des 63 coefficients AC du bloc 8x8 (v = 0..7, u = 0..7, sauf (u=0, v=0)),
///      tri par ordre croissant `ac[0..62]`, médiane exacte = `ac[31]` (élément central d'indice 31).
///    - Encodage sur 64 bits :
///      - bit 0 ((0, 0) DC) forcé à 0 ;
///      - pour tout (u, v) != (0, 0) : bit (v * 8 + u) mis à 1 si `dct[v][u] > median`, sinon 0.
///
/// 4. Calcul de `dhash_64` (sur la grille 9x8 réduite directement depuis les pixels source) :
///    - Pour y = 0..7, x = 0..7 :
///        bit (y * 8 + x) mis à 1 si `g9x8[y][x] > g9x8[y][x + 1]`, sinon 0.
class PerceptualHashAccumulator {
public:
    PerceptualHashAccumulator() noexcept = default;

    /// Initialise ou réinitialise l'accumulateur pour une image width x height à 3 ou 4 canaux.
    bool begin(int width, int height, int channels) noexcept;

    /// Ajoute la ligne suivante (width * channels octets, dans l'ordre y = 0 .. height - 1).
    bool addRow(const std::uint8_t* rowPixels) noexcept;

    /// Retourne true si toutes les `height` lignes ont été fournies.
    bool isComplete() const noexcept { return active_ && rowsAdded_ == height_; }

    /// Finalise `phash_64` et `dhash_64`. Retourne false si l'image est incomplète.
    bool finalize(PerceptualHashes& out) const noexcept;

private:
    int width_ = 0;
    int height_ = 0;
    int channels_ = 0;
    int rowsAdded_ = 0;
    bool active_ = false;

    std::array<std::uint64_t, 32u * 32u> phashSum_{};
    std::array<std::uint32_t, 32u * 32u> phashCount_{};
    std::array<std::uint64_t, 9u * 8u> dhashSum_{};
    std::array<std::uint32_t, 9u * 8u> dhashCount_{};
};

/// Calcule en une passe les empreintes perceptuelles d'un tampon image complet (RGB8 ou RGBA8 non prémultiplié).
bool computePerceptualHashes(const std::uint8_t* pixels, int width, int height, int channels,
                             PerceptualHashes& out) noexcept;

/// Distance de Hamming entre deux empreintes 64 bits.
int hammingDistance64(std::uint64_t a, std::uint64_t b) noexcept;

/// Formate un entier 64 bits en 16 chiffres hexadécimaux minuscules.
std::string formatHex64(std::uint64_t value);

/// Analyse une chaîne hexadécimale de 16 caractères en uint64_t.
bool parseHex64(std::string_view hex, std::uint64_t& out) noexcept;

/// Formate l'identifiant visuel Soft-Binding : "ESQ-SB1:<16 hex phash>:<16 hex dhash>".
std::string isccStyleVisualId(std::uint64_t phash, std::uint64_t dhash);

} // namespace esquisse::formats
