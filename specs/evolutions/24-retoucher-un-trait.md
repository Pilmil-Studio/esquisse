# 24. Retoucher un trait passé

Piste 2 de la ROADMAP. Le retrait et l'atténuation d'un trait sont traités par l'évolution 22 (gomme de traits) ; celle-ci ne couvre que le changement de couleur, de taille ou d'opacité.

## Règle

Le journal d'un dessin ne se réécrit pas. Retoucher un trait crée une **variante** : le journal est rejoué avec le seul `STROKE_BEGIN` visé modifié. L'original reste tel quel, ce qui tient lieu d'annulation : il suffit de supprimer la variante.

La variante a sa propre genèse, liée à la tête de chaîne de l'original (`forked_variant`), et se termine par `HISTORY_REWRITE` (type 30 : version u8 = 1, `seq` u64 de l'enregistrement modifié). La chaîne de provenance le compte avec les retraits après coup (`selective_undo_count`). Une version antérieure de l'appli ne relit pas une variante retouchée ; les autres documents sont inchangés.

## Dépendances

Tout ce qui suit le trait est rejoué : remplissages, estompes, aquarelle mouillée et liquéfaction se recalculent sur le trait modifié. Leur nombre est renvoyé et affiché.

Refus explicite quand un enregistrement postérieur contient des pixels calculés depuis l'ancien trait et recopiés tels quels : retrait ou atténuation après coup (`SELECTIVE_UNDO`) sur le même calque, copie de calque depuis la frise (`FORK_LAYER`).

## API et interface

`es_history_restyle_fork(engine, step, argb, base_radius, opacity, dest_dir)`. Dans la frise, « Recolorer » applique la couleur courante au trait de l'étape choisie, « Retailler » la taille courante. L'opacité n'a pas de bouton.

## Non couvert

Changer d'outil, déplacer un trait, retoucher plusieurs traits à la fois.
