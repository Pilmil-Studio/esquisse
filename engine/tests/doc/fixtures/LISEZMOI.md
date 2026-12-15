# Fixtures de compatibilité de `state.bin`

Documents fabriqués (aucune donnée d'utilisateur), toile 300 × 128, produits par le moteur d'avant l'évolution 19 : ne pas les régénérer, ils servent justement de témoin.
Chaque dossier est un document complet (`state.bin`, `tiles.pack`, `undo.pack`, `journal.bin`) ; le test en copie un dans un dossier temporaire avant de l'ouvrir.

`doc_v2` : deux calques (le second, « Ombre », en Produit à 50 %), un remplissage et trois traits, quatre entrées d'historique.
`doc_v1` : le même document, avec un `state.bin` réécrit en version 1 (sans noms de calques) ; les autres fichiers sont identiques.
`doc_v3_masque` : `doc_v2` plus deux masques hérités successifs sur le calque 1 (plan `kLayerMaskPlane`, RGBA), donc deux entrées d'historique qui touchent ce plan et un `state.bin` en version 3.

Les valeurs de référence de la composition (empreinte FNV-1a et pixels témoins) sont inscrites dans `../state_compat_test.cpp`.
