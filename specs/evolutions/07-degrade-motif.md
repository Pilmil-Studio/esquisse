# 7. Dégradé et remplissage par motif

> Besoin : « Je veux un fond en dégradé, ou une trame de points ou de hachures, sans y passer une heure. »

Lire d'abord les [règles communes](README.md). À faire après la spec 1 si possible : les deux outils respectent la sélection active.

## A. Dégradé

**Interface**
- Outil **Dégradé** dans le popover Atelier, Actions. Une feuille compacte propose :
  - le type : **Linéaire** ou **Radial** ;
  - les couleurs : **Couleur active → transparent** (par défaut), **Couleur active → seconde couleur**, ou **deux couleurs choisies**. La seconde couleur se choisit avec le même popover Couleur.
- On place le dégradé en glissant un doigt du point de départ au point d'arrivée. Pendant le geste, un aperçu en direct s'affiche avec deux poignées.
- Après le geste, les poignées restent déplaçables. **Valider** ou **Annuler** ; changer d'outil valide.
- Le dégradé remplit **la sélection active** (spec 1) ou tout le calque actif.
- Il se pose **par-dessus** le contenu du calque (composition « par-dessus »). Le verrou alpha est respecté : avec lui, le dégradé ne colore que les pixels existants.

**Moteur**
```c
int es_gradient_preview(es_engine* e, int type, float x0, float y0, float x1, float y1, uint32_t argb0, uint32_t argb1);
int es_gradient_preview_stop(es_engine* e);
int es_gradient_commit(es_engine* e, int type, float x0, float y0, float x1, float y1, uint32_t argb0, uint32_t argb1); /* 1 étape */
```
- L'interpolation se fait dans un espace perceptuel (OkLab), pour éviter le gris boueux au milieu. L'alpha est interpolé linéairement.
- Un **tramage léger** (dithering ordonné ou bruit bleu déterministe, de ±0,5 niveau) évite les bandes visibles en 8 bits.
- L'aperçu passe par un shader ; la validation se calcule sur le CPU par tuiles, de façon déterministe (le tramage dépend des coordonnées de toile).
- **Journal** : enregistrement GRADIENT (type, points, couleurs, calque, sélection).

## B. Remplissage par motif (trames)

**Interface**
- Dans la feuille du remplissage existant, une option **Motif** propose :
  - **Points** (trame de BD) ;
  - **Hachures** ;
  - **Hachures croisées** ;
  - **Lignes**.
- Deux curseurs : **Espacement** (4 à 40 px de toile) et **Angle** (0 à 180°). La couleur est la couleur active.
- Le motif s'applique là où le remplissage classique aurait rempli : même tolérance, même fermeture des interstices, même référence de calque. Le motif remplace la couleur unie.

**Moteur**
- Extension de `es_fill` : nouvelle fonction `es_fill_pattern` avec les paramètres du motif, ou paramètres optionnels selon ce qui reste lisible.
- Le motif est généré de façon procédurale à partir des coordonnées de toile, avec un anticrénelage analytique pour les points et les lignes.
- **Journal** : enregistrement FILL en nouvelle version, ou FILL_PATTERN.

## Tests
- Dégradé linéaire de noir à blanc : valeurs monotones le long de l'axe, sans bande (aucun palier de plus de N px, avec N défini par la longueur du dégradé).
- Radial : symétrie.
- Avec sélection : extérieur intact.
- Avec verrou alpha : alpha inchangé.
- Trame de points : densité moyenne conforme à la géométrie (±5 %), angle vérifié par une mesure.
- Rejeu au pixel près pour les deux outils, annuler et rétablir.
- Aperçu GLES ≈ CPU.

## Critère de fin
CI verte. À essayer sur tablette : placement du dégradé au doigt, et lisibilité des trames à différents zooms.
