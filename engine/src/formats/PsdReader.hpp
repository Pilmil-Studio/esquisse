#pragma once

#include <string>

#include "formats/FormatTypes.hpp"

namespace esquisse::formats {

/// Métadonnées d'un calque lu depuis un fichier PSD (8 bits RGB/RGBA).
struct PsdLayerImport {
    std::string name;
    int left = 0;
    int top = 0;
    int right = 0;
    int bottom = 0;
    float opacity = 1.0f;
    bool visible = true;
    FileBlendMode blendMode = FileBlendMode::Normal;
};

/// Récepteur en flux des calques lors de l'import PSD.
class PsdLayerReceiver {
public:
    virtual ~PsdLayerReceiver() = default;
    virtual void onCanvasSize(int /*width*/, int /*height*/) {}
    /// Retourne un TileSink* pour recevoir les tuiles du calque (en coordonnées de toile),
    /// ou nullptr pour ignorer les pixels de ce calque.
    virtual TileSink* beginLayer(const PsdLayerImport& meta) = 0;
    virtual void endLayer(const PsdLayerImport& /*meta*/, TileSink* /*sink*/) {}
};

/// Importe un fichier PSD en flux (8 bits RGB/RGBA uniquement).
/// - Calques raster bruts ou RLE (PackBits), opacité, visibilité, modes de fusion.
/// - Masques de calque ignorés avec avertissement, groupes aplatis.
/// - 16/32 bits, CMYK, Lab -> FormatError::Unsupported clair.
/// - Sans calques -> lecture de l'image composite.
FormatStatus importPsd(ByteSource& source, PsdLayerReceiver& receiver);

} // namespace esquisse::formats
