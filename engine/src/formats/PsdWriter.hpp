#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "formats/FormatTypes.hpp"

namespace esquisse::formats {

/// Calque ou groupe à exporter. La liste est ordonnée de bas en haut ; un groupe précède
/// immédiatement son sous-arbre (l'écrivain produit l'ordre PSD : marqueur de fin, enfants, en-tête).
struct PsdLayerExport {
    std::string name;
    int left = 0;
    int top = 0;
    int right = 0;
    int bottom = 0;
    float opacity = 1.0f;
    bool visible = true;
    bool alphaLock = false;
    bool clip = false;
    FileBlendMode blendMode = FileBlendMode::Normal;
    /// Lit une bande [y0, y0 + rows) dans [left, right) en RGBA8888 non prémultiplié.
    std::function<bool(int y0, int rows, std::uint8_t* outRgba)> readBand;
    /// Groupe : bornes, `readBand`, `alphaLock` et `clip` sont ignorés.
    bool isGroup = false;
    int parentIndex = -1;     ///< Indice du groupe parent dans la liste, -1 = racine.
    bool collapsed = false;   ///< Groupe replié (lsct 2).
    MaskExport mask;          ///< Calque ou groupe ; écrit dans le canal -2.
};

/// Exporte un document au format PSD v1 (8 bits, RGB, RLE PackBits, en flux).
/// Groupes en blocs `lsct`, masques 8 bits en canal -2 avec « layer mask data ».
/// [composeBand] fournit l'image aplatie sur papier par bandes [y0, y0 + rows) en RGBA8888.
FormatStatus exportPsd(
    const char* path,
    int width,
    int height,
    const std::vector<PsdLayerExport>& layers,
    const std::function<bool(int y0, int rows, std::uint8_t* outRgba)>& composeBand);

} // namespace esquisse::formats
