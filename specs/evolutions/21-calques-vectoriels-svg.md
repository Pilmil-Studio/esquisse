# 21. Calques vectoriels et SVG hybride (Options B + A)

> Besoin : pouvoir dessiner en pixel ou en vectoriel (SVG), y compris en mélangeant les deux types de calques dans un même feuillet, éditer les courbes après coup et importer/exporter du `.svg` hors ligne sans dépasser 200 Mio PSS sur 2 Go de RAM.

Lire d'abord les [règles communes](README.md).

## Modèle hybride

Le document conserve son moteur raster par tuiles `256×256` RGBA8888 (CPU, GLES 3.0, Metal) et introduit un nouveau type de nœud : `ES_NODE_VECTOR = 3` (`kNodeVector = 3`).

Un feuillet peut donc être entièrement pixel, entièrement vectoriel (créé en mode « Vectoriel (SVG) » ou importé depuis un `.svg`), ou hybride (calques pixels, groupes, calques de réglage, texte et calques vectoriels dans le même arbre).

Les calques vectoriels stockent la géométrie exacte (chemins de Bézier cubiques à largeur constante ou variable) et maintiennent un cache tuilé rastérisé `256×256` afin que la composition, les masques, l'écrêtage, les modes de fusion et les backends GPU GLES/Metal fonctionnent sans changement structurel ni allocation pleine toile.

## Format et persistance

`state.bin` passe à la version `kDocStateVersionWithVector = 7` **uniquement** lorsqu'au moins un calque du document est vectoriel ou porte des données vectorielles ; les documents sans vecteur restent écrits octet pour octet en v2–v6.

Le journal ajoute `RecordType::VECTOR_OP = 27` pour enregistrer création de calque vectoriel, ajout/mise à jour/suppression/translation de chemin, suppression en lot par gomme vectorielle et rastérisation vers un calque pixel.

Toutes les structures vectorielles sont bornées (`kMaxVectorPathsPerLayer = 8192`, `kMaxVectorNodesPerPath = 4096`), et tous les flottants lus sont vérifiés finis.

## Tracé, édition et opérations de toile

Sur un calque vectoriel (hors cible Masque), `Engine::endStroke()` ajuste les échantillons finaux (y compris `QuickShape` et symétries) en courbes de Bézier cubiques par simplification Ramer-Douglas-Peucker avec préservation des angles vifs (> 50°) et des variations de pression, puis re-rastérise uniquement les tuiles intersectées.

La gomme (`ES_BRUSH_ERASER`, `ES_BRUSH_KNEADED_ERASER`) supprime les chemins intersectés par le geste en une seule étape annulable.

Les opérations de toile (`crop`, `resize`, `transform`) transforment mathématiquement les nœuds (et les épaisseurs en cas de mise à l'échelle) avant de re-rastériser proprement à la nouvelle résolution, sans flou ni perte.

Dupliquer un calque vectoriel copie sa géométrie ; fusionner vers le bas produit un calque pixel standard ; convertir en pixels (`es_vector_layer_rasterize`) retire la géométrie en conservant les tuiles existantes.

## Export SVG hybride (Options B + A)

`es_export_svg(e, path, flags)` écrit un fichier SVG en flux sans tampon pleine toile, piloté par les drapeaux `ES_SVG_EXPORT_WITH_PAPER (1)`, `ES_SVG_EXPORT_VECTORIZE_JOURNAL (2)` et `ES_SVG_EXPORT_EMBED_RASTER (4)`.

Les calques `ES_NODE_VECTOR` (Option B) sont exportés en `<path>` exacts (largeur constante en `M/C/Z` ou contour ruban fermé pour `variable_width`, plus les attributs de méta-données de calque), les groupes en `<g>` avec opacité et mode de fusion, et les calques texte en `<text>` échappés XML.

Pour les calques pixels `ES_NODE_LAYER`, si `ES_SVG_EXPORT_VECTORIZE_JOURNAL` est actif (Option A) et que le journal contient les traits complets actifs de ce calque sans opération raster destructive (import photo, remplissage, liquify, réglage, aquarelle/estompe, compaction), les traits sont reconstruits en `<path>` SVG natifs ; sinon, si `ES_SVG_EXPORT_EMBED_RASTER` est actif, la boîte englobante non vide du calque est encodée en `<image href="data:image/png;base64,..."/>` puis libérée aussitôt.

## Import SVG sécurisé

`es_import_svg_layer(e, path)` ajoute un calque vectoriel depuis un fichier `.svg` et `es_import_document` accepte désormais l'extension `.svg` pour créer un document natif vectoriel.

Le parseur XML/SVG C++17 dédié ignore `<!DOCTYPE>` / `<!ENTITY>` (aucune expansion XXE), plafonne la taille du fichier à 8 Mio, la profondeur à 16, le nombre de chemins à 8 192 et le nombre de nœuds par chemin à 4 096.

Éléments gérés : `<svg>` (`viewBox`, `width`, `height`), `<g>`, `<path>` (`M/m`, `L/l`, `H/h`, `V/v`, `C/c`, `S/s`, `Q/q`, `T/t`, `A/a`, `Z/z`), `<line>`, `<polyline>`, `<polygon>`, `<rect>` (coins arrondis), `<circle>`, `<ellipse>`, `transform` (`translate`, `scale`, `rotate`, `matrix`, `skewX`, `skewY`), `style`, `fill`, `stroke`, `stroke-width`, `opacity`, `fill-opacity`, `stroke-opacity`, `stroke-linecap`, `stroke-linejoin` et couleurs `#RGB`/`#RRGGBB`/`rgb()`/noms CSS courants/`none`.

## Budget mémoire et vérification

Rastérisation strictement tuile par tuile (`256×256`, 256 Ko max par tuile de travail), aucune allocation pleine toile, aucune dépendance réseau.

Vérifié par gtest (`VectorLayerTest`, `SvgCodecTest`), parité GLES/CPU (`GlesRenderBackendTest`), ASan/UBSan, `JniContractTest`, `LocalizationCompletenessTest` (14 langues) et CI complète (moteur, Android, iOS).
