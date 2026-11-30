# 2. Réglages de couleur et flou sur un calque

> Besoin : « Ma couleur est trop terne, ou trop sombre : je veux la corriger sans tout repeindre. »

Lire d'abord les [règles communes](README.md).

## Comportement

**Où.** Popover Atelier, ligne du calque actif : un bouton **Réglages** ouvre un panneau flottant compact, ancré en bas et transparent au-dessus de la toile, pour qu'on voie l'effet.

**Réglages proposés**, chacun avec un curseur, une valeur neutre au centre et un double tap pour revenir à zéro :
- **Teinte** (−180° à +180°) ;
- **Saturation** (−100 à +100 %) ;
- **Luminosité** (−100 à +100 %) ;
- **Contraste** (−100 à +100 %) ;
- **Flou** (0 à 50 px de toile, flou gaussien).

**Aperçu en direct**
- Bouger un curseur met à jour l'aperçu tout de suite : au moins 30 images par seconde sur la vue courante.
- Le calcul se fait dans un shader appliqué au seul calque actif au moment de la composition. Le calque n'est pas modifié tant qu'on ne valide pas.
- Le flou en aperçu peut se calculer à résolution réduite. Sa version finale est exacte.

**Fin du réglage**
- **Valider** écrit le résultat dans le calque, en une seule étape d'annulation.
- **Annuler** ou fermer le panneau ne change rien.
- Si une sélection est active (spec 1), le réglage ne touche que la sélection, pondéré par la couverture.
- Le verrouillage alpha est respecté de fait : on ne change que la couleur, jamais l'alpha (sauf pour le flou, qui étale l'alpha). Avec le verrou alpha, le flou garde l'alpha d'origine.

## Moteur

API, section « réglages de calque » :
```c
typedef struct { float hue_deg, saturation, lightness, contrast, blur_px; } es_adjust;
int es_adjust_preview(es_engine* e, const es_adjust* a);   /* NULL = arrêter l'aperçu */
int es_adjust_commit(es_engine* e, const es_adjust* a);    /* calque actif (× sélection) ; 1 étape */
```

**Formules**, à documenter et à appliquer de façon identique sur le CPU et le GPU :
- Travail sur les couleurs dé-prémultipliées.
- Teinte et saturation dans l'espace HSL, ou mieux dans un espace perceptuel simple comme OkLCh : choisir et justifier. La saturation négative va jusqu'au gris.
- Luminosité additive douce : courbe en S, sans écrêtage brutal.
- Contraste autour de 0,5.
- **L'ordre d'application est fixé** : flou, puis teinte et saturation, puis luminosité, puis contraste.

**Validation calculée sur le CPU par tuiles**
- Le flou lit une marge de 3σ autour de chaque tuile, à partir des tuiles voisines. Il est séparable, en deux passes, dans des tampons de la taille d'une tuile plus sa marge.
- Résultat quantifié en 8 bits de façon déterministe, pour que le rejeu soit identique au pixel.
- Le GPU sert seulement à l'aperçu.

**Journal.** Enregistrement ADJUST : id du calque, les 5 valeurs et la description de la sélection si la spec 1 est livrée.

## Tests
- Réglage neutre : calque inchangé au pixel près.
- Teinte +120° sur du rouge pur : vert pur (±1).
- Saturation −100 % : gris de même luminance (la luminance est à définir).
- Flou d'un point isolé : profil gaussien symétrique, somme de l'alpha conservée à ±1 %, continuité aux jointures de tuiles.
- Avec le verrou alpha : alpha inchangé.
- Rejeu au pixel près, annuler et rétablir.
- GLES (Mesa) : aperçu ≈ CPU, sauf pour le flou (tolérance plus large, documentée).

## Hors périmètre
Courbes, niveaux, balance des couleurs, filtres de netteté et de bruit. Ce sont des suites possibles avec le même mécanisme d'aperçu et de validation.

## Critère de fin
CI verte. À essayer sur tablette : fluidité de l'aperçu sur une toile de 2048², et durée de la validation du flou maximal sur un calque plein (objectif : moins de 3 s, avec une barre de progression au-delà de 500 ms).
