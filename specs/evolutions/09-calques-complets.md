# 9. Calques complets

> Besoin : « Je veux dupliquer un calque, en fusionner deux, les ranger en groupes. »

Lire d'abord les [règles communes](README.md). **Comble un écart avec `specs/fonctionnalites.md`** (duplication et fusion vers le bas, prévues et absentes). À livrer en trois parties.

## A. Dupliquer, fusionner, aplatir, effacer
API :
```c
int es_layer_duplicate(es_engine* e, int id);        /* renvoie l'id du nouveau calque, au-dessus, avec ses propriétés */
int es_layer_merge_down(es_engine* e, int id);       /* fusion avec le calque du dessous (mode, opacité et écrêtage appliqués) */
int es_layer_flatten(es_engine* e);                  /* un seul calque, apparence identique */
int es_layer_clear(es_engine* e, int id);            /* vide le calque (respecte la sélection) */
```
- Une opération = une étape d'historique et un enregistrement de journal, rejouables au pixel près.
- Fusion : le résultat a l'apparence exacte de l'affichage ; calque du dessous verrouillé en alpha : refuser avec un message ; calque masqué : refuser.
- Calculs par tuiles ; le budget de mémoire du moteur est respecté (refus clair si la duplication dépasse le budget de calques).
- Interface : menu d'appui long sur la ligne d'un calque (Dupliquer, Fusionner avec le dessous, Vider, Supprimer) et « Aplatir » avec confirmation.

## B. Modes de fusion supplémentaires
Ajouter : Densité couleur +, Densité couleur −, Lumière douce, Lumière crue, Différence, Exclusion, Teinte, Saturation, Couleur, Luminosité, Assombrir, Éclaircir (vérifier ceux déjà présents), Addition.
- Mêmes formules CPU et GPU (celles du standard W3C Compositing, à citer), GLES ≈ CPU testé pour chacun.
- ORA et PSD : table de correspondance dans les deux sens ; mode non pris en charge à l'import = Normal avec avertissement.
- La liste s'affiche par familles (Assombrir, Éclaircir, Contraste, Couleur) avec l'aperçu en direct.

## C. Groupes de calques
- Un seul niveau de groupe. Groupe : nom, opacité, visibilité, mode « Transmettre » ou un mode de fusion, repliable.
- Glisser un calque sur un groupe l'y range. Les groupes sont enregistrés dans `state.bin` (nouvelle version, anciens documents lisibles), le journal, ORA (groupes ORA) et PSD.
- Composition d'un groupe non « Transmettre » : tampon de tuiles temporaire, jamais pleine toile.

## Tests
Duplication et fusion au pixel près (avec modes et écrêtage), annuler/rétablir, rejeu après réouverture, chaque mode de fusion contre des valeurs de référence calculées dans le test, allers-retours ORA/PSD des groupes.

## Critère de fin
CI verte. Sur tablette : fusion d'un calque plein en moins de 2 s, menu d'appui long au doigt.
