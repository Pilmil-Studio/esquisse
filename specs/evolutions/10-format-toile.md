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

## C. Formats écran et impression — proposition à valider

Séparer les préréglages de création en Écran et Impression. Écran propose des ratios téléphone et tablette en portrait et paysage, ainsi que les dimensions personnalisées en pixels. Proposer 9:19,5 pour le téléphone et 4:3 pour la tablette comme points de départ. Le feuillet garde ses dimensions lorsqu’on change d’appareil ou qu’on tourne l’écran. La présentation de l’Atelier s’adapte à l’espace disponible et conserve le cadrage, le zoom et l’outil courant.

Impression propose A5, A4, A3 et une affiche A2, dans les deux orientations, avec une taille personnalisable en mm. Afficher la résolution choisie et les dimensions raster correspondantes avant création. Proposer une résolution compatible avec l’appareil, conserver la résolution choisie si elle est autorisée et expliquer les options disponibles lorsqu’une limite est atteinte. Par exemple, A2 à 150 ppp doit être proposé uniquement si la toile calculée respecte le budget. Le plafond moteur existant et le budget par profil s’appliquent à tous les points d’entrée.

Conserver avec le feuillet les dimensions physiques et la résolution lorsque le format est choisi à la création. Garder les dimensions en pixels et le comportement PDF historique des anciens feuillets. Le PDF utilise les dimensions physiques du nouveau feuillet, y compris dans un carnet mélangeant différentes tailles de page. Garder l’export par bandes et vérifier le comportement après retouche de la taille de toile, reprise, duplication et création de variante.

### Lots et preuves

- [ ] **Catalogue et limites.** Couvrir les correspondances mm/ppp/pixels, les orientations, les entrées invalides et le refus hors budget par des tests JVM ciblés. Afficher la résolution réalisable et la capacité estimée avant création.
- [ ] **Création et interface.** Réutiliser la création de feuillet depuis la galerie. Capturer sur émulateur téléphone et tablette en portrait et paysage, en clair et sombre, puis vérifier un changement d’orientation en cours de dessin et une réouverture depuis la galerie.
- [ ] **Persistance et PDF.** Vérifier les feuillets anciens, la duplication et les variantes. Contrôler les dimensions des pages d’un carnet à formats mixtes. Mesurer l’export avec une affiche autorisée et vérifier le refus explicite d’une taille hors budget.
- [ ] **Appareils réels.** Refaire les parcours sur téléphone et tablette, dont la SM-T510. Mesurer les pics PSS sur la création, la reprise et l’export, puis comparer au budget de l’appareil.

## Tests
Recadrage et agrandissement au pixel près, rotation quatre fois = identité, miroir deux fois = identité, rééchantillonnage borné, annuler, rejeu après réouverture, refus au-delà du budget mémoire.

## Critère de fin
CI verte. Sur tablette : recadrage au doigt, durée sur une toile de 2048² à 6 calques.
