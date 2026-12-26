#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "doc/sha256.hpp"
#include "formats/FormatTypes.hpp"

namespace esquisse::formats {

// Convention des groupes, d'après la spécification OpenRaster « Layer Stack »
// (https://www.openraster.org/baseline/layer-stack-spec.html) :
// - un groupe est un <stack> imbriqué (name, opacity, visibility, composite-op, isolation), les
//   éléments étant listés du haut vers le bas ; la pile racine n'est pas un groupe ;
// - `isolation` vaut "isolate" (valeur par défaut) ou "auto" ; sur une pile "auto", `composite-op`
//   est ignoré. Esquisse écrit "auto" pour Transmettre et "isolate" pour un groupe isolé, et relit
//   de même : un <stack> sans attribut est donc isolé ;
// - pour une pile "auto" d'opacité < 1, la spécification combine l'opacité calque par calque, alors
//   qu'Esquisse interpole le résultat du groupe entier : l'export le signale par un avertissement.
//   mergedimage.png reprend le calcul d'Esquisse ;
// - "svg:exclusion" ne figure pas dans la liste de la spécification : un autre lecteur peut l'ignorer ;
// - OpenRaster n'a pas de masques : ils sont cuits dans l'alpha des PNG (un masque de groupe dans
//   chacun de ses calques), avec avertissement, sans attribut propriétaire.

/// Description d'un nœud (calque ou groupe) à exporter dans un fichier OpenRaster (.ora).
/// La liste est ordonnée de bas en haut (indice 0 = calque du fond) ; un groupe précède
/// immédiatement son sous-arbre.
struct OraLayerExport {
    std::string name;
    TileSource* source = nullptr;
    int x = 0;
    int y = 0;
    float opacity = 1.0f;
    bool visible = true;
    FileBlendMode blendMode = FileBlendMode::Normal;
    bool isGroup = false;  ///< Groupe : `source`, `x` et `y` sont ignorés.
    int parentIndex = -1;  ///< Indice du groupe parent dans la liste, -1 = racine.
    MaskExport mask;       ///< Calque ou groupe.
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

/// Métadonnées d'un groupe lu depuis un fichier OpenRaster (.ora).
struct OraGroupImport {
    std::string name;
    float opacity = 1.0f;
    bool visible = true;
    FileBlendMode blendMode = FileBlendMode::PassThrough;
};

/// Métadonnées de papier d'un document OpenRaster (attributs `esquisse:paper-*` sur la pile racine).
struct OraPaper {
    std::uint32_t colorArgb = 0xFFF7F4EEu;
    std::string grainId;
    float grainStrength = 0.0f;
    bool present = false;
};

/// Métadonnées d'un document OpenRaster exporté ou importé.
struct OraDocument {
    int canvasWidth = 0;
    int canvasHeight = 0;
    OraPaper paper;
};

/// Résumé cryptographique et perceptuel calculé lors de l'export OpenRaster.
struct OraProvenanceDigest {
    int width = 0;
    int height = 0;
    Digest256 canonicalPixelsSha256{};
    std::uint64_t phash64 = 0;
    std::uint64_t dhash64 = 0;
    std::string isccStyleVisualId;
    Digest256 oraEntriesSha256{};
};

/// Options d'export OpenRaster.
struct OraExportOptions {
    /// Compose `mergedimage.png` et la miniature sur le papier (couleur et grain d'Esquisse, comme l'export PNG avec
    /// papier) au lieu d'un fond transparent. Sans effet si `OraPaper::present` est faux.
    bool paperInMergedImage = false;
    /// Optionnel : appelé avant la fermeture de l'archive ZIP. Si la chaîne retournée est non vide,
    /// elle est écrite dans l'entrée ZIP `META-INF/esquisse-proof.json`.
    std::function<std::string(const OraProvenanceDigest&)> provenanceCallback;
};

/// Résultat d'inspection d'une archive OpenRaster (.ora) avec ou sans preuve embarquée.
struct OraProvenanceInspection {
    FormatStatus status;
    int width = 0;
    int height = 0;
    Digest256 canonicalPixelsSha256{};
    Digest256 oraEntriesSha256{};
    std::uint64_t phash64 = 0;
    std::uint64_t dhash64 = 0;
    std::string isccStyleVisualId;
    bool hasProof = false;
    std::string proofJson;
};

/// Récepteur en flux des calques lors de l'import OpenRaster.
class OraLayerReceiver {
public:
    virtual ~OraLayerReceiver() = default;
    virtual void onCanvasSize(int /*width*/, int /*height*/) {}
    virtual void onPaper(const OraPaper& /*paper*/) {}
    /// Retourne un TileSink* pour recevoir les tuiles du calque (en coordonnées de toile),
    /// ou nullptr pour ignorer les pixels de ce calque.
    virtual TileSink* beginLayer(const OraLayerImport& meta) = 0;
    virtual void endLayer(const OraLayerImport& /*meta*/, TileSink* /*sink*/) {}
    /// Profondeur de groupes acceptée. 0 (défaut) : tout est aplati, l'opacité et la visibilité des
    /// groupes étant reportées sur les calques. Sinon les groupes plus profonds sont aplatis au
    /// niveau autorisé, avec avertissement.
    virtual int maxGroupDepth() const { return 0; }
    /// Ouvre un groupe : les calques et groupes reçus jusqu'à endGroup() en sont les enfants.
    virtual void beginGroup(const OraGroupImport& /*meta*/) {}
    virtual void endGroup() {}
};

/// Exporte un document multi-calques au format OpenRaster (.ora) en flux :
/// - `mimetype` en premier, non compressé (`image/openraster`)
/// - `stack.xml` (spécification OpenRaster, du haut vers le bas, un <stack> par groupe)
/// - `data/layerN.png` en flux depuis chaque TileSource
/// - `mergedimage.png` aplati par rangée de tuiles avec modes de fusion prémultipliés
/// - `Thumbnails/thumbnail.png` (<= 256 px de côté), réduit pendant le même passage.
FormatStatus exportOra(int canvasWidth, int canvasHeight,
                       const std::vector<OraLayerExport>& layersBottomToTop,
                       ByteSink& sink,
                       const OraPaper& paper = {},
                       const OraExportOptions& options = {});

inline FormatStatus exportOra(const OraDocument& doc,
                              const std::vector<OraLayerExport>& layersBottomToTop,
                              ByteSink& sink,
                              const OraExportOptions& options = {}) {
    return exportOra(doc.canvasWidth, doc.canvasHeight, layersBottomToTop, sink, doc.paper, options);
}

/// Importe un fichier OpenRaster (.ora) en flux.
/// Les calques sont transmis de bas en haut au récepteur ; les piles imbriquées deviennent des
/// groupes (voir OraLayerReceiver::maxGroupDepth).
FormatStatus importOra(ByteSource& source, OraLayerReceiver& receiver,
                       OraDocument* outDoc = nullptr);

/// Inspecte une archive OpenRaster sur disque : contrôle ZIP, entrées triées (`oraEntriesSha256`),
/// décode `mergedimage.png` (`canonicalPixelsSha256`, `phash64`, `dhash64`) et extrait
/// `META-INF/esquisse-proof.json` si présent.
OraProvenanceInspection inspectOraProvenance(const std::string& path);

/// Surcharge flux aléatoire de `inspectOraProvenance`.
OraProvenanceInspection inspectOraProvenance(ByteSource& source);

} // namespace esquisse::formats
