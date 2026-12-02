# 11. Dépôt de couleur

> Besoin : « Je glisse la couleur sur une zone et elle se remplit, sans ouvrir un menu. »

Lire d'abord les [règles communes](README.md). Réutilise `es_fill` (tolérance, interstices, référence de calque) : **pas de nouvelle opération de moteur**, sauf l'aperçu.

## Comportement
- Appuyer sur la pastille de couleur et la **glisser** sur la toile : un repère suit le doigt (décalé au-dessus, comme la loupe de la pipette). Lâcher remplit à cet endroit.
- Après le lâcher, un curseur « Seuil » apparaît quelques secondes en haut : le glisser relance le remplissage (annule puis refait) avec la nouvelle tolérance, sans empiler les étapes d'historique.
- Maintenir le doigt 700 ms avant de lâcher : le seuil se règle en glissant horizontalement, avec aperçu en direct.
- Un tap simple sur la pastille ouvre le popover Couleur comme aujourd'hui.
- Remplit la sélection active s'il y en a une ; le seuil est mémorisé.

## Moteur
- Aperçu : `es_fill_preview(e, ...)` qui calcule le masque sans écrire (affichage seul), ou annulation + `es_fill` si assez rapide sur 2048² (mesurer, choisir, documenter).
- Un seul enregistrement FILL au journal pour le geste complet.

## Tests
Arbitre des gestes (glisser depuis la pastille ≠ tap ≠ trait), une seule étape d'historique après plusieurs réglages, rejeu au pixel près, seuil mémorisé (JUnit).

## Critère de fin
CI verte. Sur tablette : fluidité du réglage sur un calque plein.
