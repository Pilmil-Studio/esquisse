# 24. Retoucher un trait passé

Piste 2 de la ROADMAP. Le retrait et l'atténuation d'un trait sont traités par l'évolution 22 (gomme de traits) ; celle-ci ne couvre que le changement de couleur, de taille ou d'opacité.

## Règle

Le journal d'un dessin ne se réécrit pas. Retoucher un trait crée une **variante** : le journal est rejoué avec le seul `STROKE_BEGIN` visé modifié. L'original reste tel quel, ce qui tient lieu d'annulation : il suffit de supprimer la variante.

La variante a sa propre genèse, liée à la tête de chaîne de l'original (`forked_variant`), et se termine par la déclaration de retouche : un enregistrement `PROVENANCE_SESSION` en version 2 (u8 = 2, `seq` u64 de l'enregistrement modifié). La chaîne de provenance la compte avec les retraits après coup (`selective_undo_count`). Une variante créée ensuite à partir d'une étape qui contient le trait garde la déclaration.

Aucun type d'enregistrement n'est ajouté : un lecteur de journal arrête la lecture au premier type qu'il ne connaît pas puis tronque le fichier à cet endroit. Les lecteurs qui connaissent déjà les types 28 et 29 (provenance) lisent une variante retouchée en entier et ignorent la déclaration ; leur compteur de retouches ne la voit donc pas. La compatibilité ne va pas au-delà : la v1.3.1 publiée s'arrête au type 26 et tronque déjà tout journal qui porte une genèse ou une session, avec ou sans retouche.

## Dépendances

Tout ce qui suit le trait est rejoué : remplissages, estompes, aquarelle mouillée et liquéfaction se recalculent sur le trait modifié. Leur nombre est renvoyé et affiché.

Refus explicite quand un enregistrement postérieur contient des pixels calculés depuis l'ancien trait et recopiés tels quels : retrait ou atténuation après coup (`SELECTIVE_UNDO`) sur le même calque, copie de ce calque depuis la frise, ou toute copie aplatie de calques (`FORK_LAYER`, dont les autres sources ne sont pas notées).

## API et interface

`es_history_restyle_fork(engine, step, argb, base_radius, opacity, dest_dir)`. Dans la frise, « Recolorer » applique la couleur courante au trait de l'étape choisie, « Retailler » la taille courante. L'opacité n'a pas de bouton.

## Non couvert

Changer d'outil, déplacer un trait, retoucher plusieurs traits à la fois.
