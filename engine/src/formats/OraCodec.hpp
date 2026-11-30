#pragma once

#include <string>
#include <vector>

#include "formats/FormatTypes.hpp"

namespace esquisse::formats {

/// Description d'un calque à exporter dans un fichier OpenRaster (.ora).
/// La liste est ordonnée de bas en haut (indice 0 = calque du fond).
struct OraLayerExport {
    std::string name;
    TileSource* source = nullptr;
    int x = 0;
    int y = 0;
    float opacity = 1.0f;
    bool visible = true;
    FileBlendMode blendMode = FileBlendMode::Normal;
};

/// Métadonnées d'un calque lu depuis un fichier OpenRaster (.ora).
struct OraLayerImport {
    std::string name;
    int x = 0;
    int y = 0;
    float opacity = 1.0f;
    bool visible = true;
    FileBlendMode blendMode = FileBlendMode::Normal;
};

/// Récepteur en flux des calques lors de l'import OpenRaster.
class OraLayerReceiver {
public:
    virtual ~OraLayerReceiver() = default;
    virtual void onCanvasSize(int /*width*/, int /*height*/) {}
    /// Retourne un TileSink* pour recevoir les tuiles du calque (en coordonnées de toile),
    /// ou nullptr pour ignorer les pixels de ce calque.
    virtual TileSink* beginLayer(const OraLayerImport& meta) = 0;
    virtual void endLayer(const OraLayerImport& /*meta*/, TileSink* /*sink*/) {}
};

/// Exporte un document multi-calques au format OpenRaster (.ora) en flux :
/// - `mimetype` en premier, non compressé (`image/openraster`)
/// - `stack.xml` (spécification OpenRaster, calques du haut vers le bas)
/// - `data/layerN.png` en flux depuis chaque TileSource
/// - `mergedimage.png` aplati par rangée de tuiles avec modes de fusion prémultipliés
/// - `Thumbnails/thumbnail.png` (<= 256 px de côté), réduit pendant le même passage.
FormatStatus exportOra(int canvasWidth, int canvasHeight,
                       const std::vector<OraLayerExport>& layersBottomToTop,
                       ByteSink& sink);

/// Importe un fichier OpenRaster (.ora) en flux.
/// Les calques sont transmis de bas en haut au récepteur ; les piles imbriquées sont aplaties.
FormatStatus importOra(ByteSource& source, OraLayerReceiver& receiver);

} // namespace esquisse::formats
