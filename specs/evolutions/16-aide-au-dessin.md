# 16. Aide au dessin : guides et trait assisté

> Besoin : « Je veux des traits droits, des carreaux isométriques, ou des formes nettes sans y passer des heures. »

Lire d'abord les [règles communes](README.md) et la spec 8-A (perspective). Compléments à QuickShape, déjà en place.

## Guides
- **Grille 2D** et **isométrique** réglables (pas, angle, couleur, opacité), déjà affichables en grille de fond : ajouter l'**aimantation**.
- **Droite assistée** : le trait s'aligne sur la direction la plus proche de la grille (0/90° ou 30/90/150°), avec la même logique que la perspective (observation des 12 premiers px, écart > 20° = libre). Interrupteur dans Atelier > Guides.
- **Symétrie** existante conservée ; l'assistance s'applique avant la symétrie.

## Moteur
- Projection dans `InputStage`, comme la corde tirée ; les échantillons projetés sont journalisés (rejeu exact sans les guides).
- Aucune allocation pendant le trait.

## Tests
Choix de direction, projection exacte, trait libre au-delà du seuil, rejeu au pixel près, sérialisation des réglages (JUnit).

## Critère de fin
CI verte. Sur tablette : aimantation au doigt sans gêner les traits libres.
