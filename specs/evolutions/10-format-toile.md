# 10. Format de la toile

> Besoin : « Je veux dessiner au format A4, en bannière ou en carré, et recadrer ensuite. »

Lire d'abord les [règles communes](README.md).

## A. À la création d'un feuillet
- Formats proposés : Écran, Carré, A4 portrait et paysage (en pixels, à 200 ppp), Bannière 3:1, Personnalisé (largeur × hauteur).
- Limite calculée avec `MemoryBudget` selon la mémoire de l'appareil ; au-delà, le champ explique la limite et propose le maximum. Plafond absolu 4096 px.
- La dernière taille est mémorisée. Les anciens feuillets gardent la leur.

## B. Recadrer, agrandir, redimensionner
```c
int es_canvas_crop(es_engine* e, int x, int y, int w, int h);       /* nouvelle taille ; agrandit si le rectangle dépasse */
int es_canvas_resize(es_engine* e, int w, int h);                    /* rééchantillonne le contenu (bilinéaire, pré-filtre en réduction) */
int es_canvas_transform(es_engine* e, int op);                       /* 0 miroir H, 1 miroir V, 2 rotation +90°, 3 rotation −90° */
```
- Interface : Atelier > Toile. Le recadrage se règle avec un rectangle à poignées (réutiliser celui de la transformation).
- Opération sur **tous** les calques, par tuiles, une étape d'historique, journalisée. Un point de reprise est écrit après pour que la frise reste cohérente ; documenter l'effet sur l'historique antérieur (le moins destructeur possible).
- Recadrer : confirmation indiquant que le contenu hors cadre sera supprimé (annulable).
- Vue (`SavedView`), symétrie, guides, sélection : remis à l'échelle ou réinitialisés, à documenter.

## Tests
Recadrage et agrandissement au pixel près, rotation quatre fois = identité, miroir deux fois = identité, rééchantillonnage borné, annuler, rejeu après réouverture, refus au-delà du budget mémoire.

## Critère de fin
CI verte. Sur tablette : recadrage au doigt, durée sur une toile de 2048² à 6 calques.
