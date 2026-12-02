# 13. Sélections plus riches

> Besoin : « Je veux sélectionner un rectangle, une couleur, ou adoucir le bord. »

Lire d'abord les [règles communes](README.md) et la spec 1 (sélection, livrée). Réutilise le masque par tuiles de `engine/src/selection/`.

## Comportement
- Barre de sélection : choix de l'outil **Libre / Rectangle / Ellipse / Couleur**.
  - Rectangle et Ellipse : glisser d'un coin à l'autre (ou du centre, avec un second doigt), proportions fixes avec appui long.
  - **Couleur** : un tap sélectionne la zone de couleur proche, avec le même réglage de seuil et de référence de calque que le remplissage.
- **Adoucir le bord** : curseur de 0 à 40 px.
- **Étendre / Contracter** de −20 à +20 px.
- Ajouter / Retirer fonctionnent avec tous les outils.

## Moteur
- La description de sélection s'étend : primitives rectangle et ellipse (équivalents à des polygones), masque raster venant de la sélection par couleur, adoucissement et extension appliqués au masque par tuiles (marge de voisinage, comme le flou).
- Journal : nouvelle version de la description de sélection ; les anciennes restent lisibles et se rejouent à l'identique. Le masque raster de la sélection par couleur est enregistré compressé (LZ4), pas recalculé au rejeu.
- Peindre dans la sélection, effacer, copier, transformer : fonctionnent avec les nouveaux masques sans code spécial.

## Tests
Rectangle et ellipse (couverture et anticrénelage), couleur sur une image synthétique, adoucissement (profil), extension et contraction, rejeu au pixel près, GLES ≈ CPU.

## Critère de fin
CI verte. Sur tablette : temps d'une sélection par couleur sur 2048².
