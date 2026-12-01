# 14. Déformation : perspective, maillage et fluidité

> Besoin : « Je veux plier, étirer en perspective, ou pousser une forme pour la corriger. »

Lire d'abord les [règles communes](README.md). S'appuie sur la transformation livrée (spec 1). Trois parties.

## A. Perspective
- Dans la barre de transformation : **Perspective** : les 4 coins se déplacent librement (homographie). Aperçu GPU, calcul final CPU par tuiles avec échantillonnage bilinéaire et pré-filtre ; refuser les quadrilatères croisés.
- Journal : TRANSFORM en nouvelle version avec la matrice 3×3.

## B. Maillage
- **Maillage 4×4** : déplacer les points d'une grille, interpolation bicubique des tuiles de destination (carte inverse par subdivision). Réinitialiser, valider, annuler.
- Journal : points de contrôle (16 × 2 × f32), version propre.

## C. Fluidité (pousser les pixels)
- Outil avec brosse ronde : **Pousser**, **Tourbillonner**, **Gonfler**, **Pincer**, **Reconstruire**. Taille et intensité.
- Le champ de déplacement est stocké à résolution réduite (par exemple 1 point tous les 4 px) et **borné à la zone touchée** ; appliqué par tuiles à la validation.
- Journal : liste des gestes (type, points, paramètres) pour un rejeu déterministe.

## Tests
Homographie identité et translation exactes, quadrilatère croisé refusé, maillage neutre = identité, Fluidité : champ nul = identité, rejeu au pixel près, GLES ≈ CPU pour l'aperçu.

## Critère de fin
CI verte. Mesure mémoire : pic inférieur à 20 Mo sur un calque de 4096². Sur tablette : fluidité de l'aperçu à 30 images/s au moins.
