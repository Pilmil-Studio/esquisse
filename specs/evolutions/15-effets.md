# 15. Effets et réglages avancés

> Besoin : « Courbes, balance des couleurs, flou de mouvement, grain : retoucher sans quitter l'appli. »

Lire d'abord les [règles communes](README.md) et la spec 2 : **mêmes mécanisme d'aperçu et de validation** (`es_adjust`), même respect de la sélection.

## Effets, chacun avec un ou deux curseurs
- **Courbes** : courbe à points pour la luminance et les canaux rouge, vert, bleu (table de 256 valeurs).
- **Balance des couleurs** : ombres, tons moyens, hautes lumières.
- **Carte de dégradé** : la luminance devient une couleur d'un dégradé (réutilise le dégradé de la spec 7).
- **Flou de mouvement** (angle, longueur) et **flou radial**.
- **Netteté** (masque flou).
- **Grain / bruit** déterministe (graine), monochrome ou coloré.
- **Trame de points** (demi-teintes) : pas et angle.

## Moteur
- Chaque effet : formule documentée, CPU par tuiles (marge de voisinage pour les flous), aperçu GPU ; déterminisme obligatoire.
- Enregistrement ADJUST en nouvelle version avec un type d'effet et ses paramètres ; anciens journaux inchangés.
- Interface : liste d'effets avec aperçu en direct, avant/après par appui long.

## Tests
Valeur neutre = identité pour chaque effet, valeurs de référence calculées dans le test, bruit identique au rejeu, continuité aux jointures de tuiles, rejeu au pixel près.

## Critère de fin
CI verte. Sur tablette : durée de la validation de chaque effet sur 2048².
