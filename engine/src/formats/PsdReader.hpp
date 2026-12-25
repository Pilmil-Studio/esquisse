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
    bool clip = false;  ///< Écrêté sur le calque du dessous (« clipping mask »).
    FileBlendMode blendMode = FileBlendMode::Normal;
};

/// Métadonnées d'un groupe PSD (bloc `lsct`).
struct PsdGroupImport {
    std::string name;
    float opacity = 1.0f;
    bool visible = true;
    FileBlendMode blendMode = FileBlendMode::PassThrough;
    bool collapsed = false;
};

/// Masque utilisateur 8 bits (canal -2), 255 = révélé. Une inversion (drapeau obsolète) est déjà
/// appliquée. Rectangle en coordonnées de toile ; hors de lui, le masque vaut `defaultValue`.
struct PsdMaskImport {
    bool enabled = true;
    std::uint8_t defaultValue = 255;
    int left = 0;
    int top = 0;
    int right = 0;
    int bottom = 0;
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
    /// Profondeur de groupes acceptée. 0 (défaut) : tout est aplati, l'opacité et la visibilité des
    /// groupes étant reportées sur les calques. Sinon les groupes plus profonds sont aplatis au
    /// niveau autorisé, avec avertissement.
    virtual int maxGroupDepth() const { return 0; }
    /// Ouvre un groupe : les calques et groupes reçus jusqu'à endGroup() en sont les enfants.
    virtual void beginGroup(const PsdGroupImport& /*meta*/) {}
    virtual void endGroup() {}
    /// Masque du calque ou du groupe qui vient d'être ouvert : appelé après les pixels et avant
    /// endLayer(), ou juste après beginGroup(). Seules les tuiles différentes de `defaultValue`
    /// sont écrites. nullptr (défaut) : masque ignoré avec avertissement.
    virtual MaskSink* beginMask(const PsdMaskImport& /*meta*/) { return nullptr; }
};

/// Importe un fichier PSD en flux (8 bits RGB/RGBA uniquement).
/// - Calques raster bruts ou RLE (PackBits), opacité, visibilité, écrêtage, modes de fusion.
/// - Écrêtage d'un groupe entier ignoré avec avertissement (sans équivalent dans Esquisse).
/// - Groupes (`lsct`, imbriqués, mode `pass`) et masques utilisateur 8 bits (canal -2) de calques et
///   de groupes, selon ce qu'accepte le récepteur. Masque vectoriel (-3) ignoré avec avertissement.
/// - 16/32 bits, CMYK, Lab -> FormatError::Unsupported clair.
/// - Sans calques -> lecture de l'image composite.
FormatStatus importPsd(ByteSource& source, PsdLayerReceiver& receiver);

} // namespace esquisse::formats
