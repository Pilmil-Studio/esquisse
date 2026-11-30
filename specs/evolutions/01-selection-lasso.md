# 1. Sélection au lasso, transformation et peinture dans la sélection

> Besoin : « Je veux entourer une partie de mon dessin pour la déplacer, l'agrandir, la tourner ou la copier, et pouvoir colorier à l'intérieur sans déborder. »

Lire d'abord les [règles communes](README.md). Trois parties, à livrer dans l'ordre : **A** (moteur), **B** (interface), **C** (peindre dans la sélection).

## A. Moteur : sélection et transformation

API C, section « v3 : sélection et transformation » (coordonnées en pixels de toile) :
```c
int es_selection_lasso(es_engine* e, const float* xy, int n_points, int mode); /* 0 remplacer, 1 ajouter, 2 retirer */
int es_selection_all(es_engine* e);
int es_selection_invert(es_engine* e);
int es_selection_clear(es_engine* e);
int es_selection_bounds(es_engine* e, float out_xywh[4]);   /* 1 si non vide */
int es_selection_erase(es_engine* e);                       /* 1 étape */
int es_selection_to_new_layer(es_engine* e, int cut);       /* renvoie l'id du nouveau calque ; 1 étape */
int es_transform_begin(es_engine* e);                       /* sélection du calque actif, ou tout le calque */
int es_transform_update(es_engine* e, const float m[6]);    /* affine toile → toile, aperçu seulement */
int es_transform_commit(es_engine* e);                      /* 1 étape */
int es_transform_cancel(es_engine* e);
int es_transform_active(es_engine* e);
```

**Sélection**
- Elle se décrit par une liste de polygones (avec leur mode) et un drapeau d'inversion. Elle n'est pas une étape d'historique.
- Le masque est une couverture 8 bits anticrénelée, calculée **par tuile à la demande**, avec un cache borné.

**Effacer, copier ou couper vers un nouveau calque**
- Ces opérations travaillent sur les pixels prémultipliés × couverture.
- Chacune forme une seule étape d'annulation.

**Transformation**
- L'aperçu montre le calque avec la zone vidée, et le contenu soulevé dessiné par-dessus en quadrilatère texturé. La texture est réduite si le contenu dépasse environ 2048 px de côté.
- La validation est calculée **sur le CPU, tuile de destination par tuile de destination** :
  - échantillonnage bilinéaire par la matrice inverse ;
  - pré-filtre quand l'échelle est < 0,5 ;
  - copie exacte pour une translation entière.
- Pendant une transformation, un trait, un remplissage, une annulation ou un changement de calque renvoient `ES_ERR_STATE`.

**Journal**
- Trois enregistrements : SELECTION_ERASE, SELECTION_TO_LAYER et TRANSFORM.
- Chacun contient la description complète de la sélection, l'id du calque et la matrice (pour TRANSFORM).
- La frise d'historique, les points de reprise et le timelapse les rejouent.

**Tests** : masque (bords, jointures de tuiles, ajout, retrait, inversion), effacer, copier et couper avec annuler et rétablir, translation exacte, rotation de 90°, réduction sans crénelage, rejeu au pixel près, et aperçu GLES ≈ CPU.

## B. Interface

**Où.** Un outil « Sélection » dans le popover Atelier, section Actions. Une fois activé, il remplace l'outil de dessin jusqu'à la sortie du mode.

**Tracer**
- Un doigt (ou le stylet) dessine le contour à main levée. Le tracé reste affiché pendant le geste et se ferme tout seul au lever.
- Un contour de moins de 3 points, ou d'aire quasi nulle, est ignoré.
- Le contour retenu s'affiche en pointillés animés (« fourmis ») au-dessus de la toile. Le dessin se fait côté Compose, à partir des polygones gardés par l'appli et projetés par `ViewTransform`. Les fourmis s'arrêtent quand l'animation est réduite dans le système.
- Le zoom et le déplacement à deux doigts restent possibles pendant la sélection.

**Barre d'actions de sélection** (en bas, flottante, cibles ≥ 48 dp, icône + libellé court) :
- mode : **Nouveau / Ajouter / Retirer** (bascule à trois états, « Nouveau » par défaut) ;
- **Tout**, **Inverser**, **Désélectionner** ;
- **Transformer**, **Copier sur un calque**, **Couper vers un calque**, **Effacer** ;
- **Terminer** (retour à l'outil de dessin ; la sélection reste active pour la partie C).

**Transformer**
- Le contenu se soulève, et un cadre s'affiche avec 4 poignées d'angle et une poignée de rotation.
- Un doigt dans le cadre déplace. Deux doigts, n'importe où, agrandissent et tournent ensemble ; ils agissent sur la sélection, pas sur la vue.
- Une poignée d'angle agrandit en gardant les proportions ; avec un appui long sur la poignée, la mise à l'échelle devient libre.
- Boutons : **Miroir horizontal**, **Miroir vertical**, **Valider**, **Annuler**.
- L'appli calcule la matrice et appelle `es_transform_update` à chaque image, avec au plus une demande en attente, comme les traits.
- Quitter l'Atelier, changer de feuillet ou mettre l'appli en arrière-plan valide la transformation. C'est le choix le moins destructeur : rien ne se perd. Ce choix est indiqué dans un commentaire.

**Annuler et rétablir** fonctionnent normalement après Valider. Pendant une transformation, les gestes d'annulation (tape à 2 ou 3 doigts) correspondent au bouton Annuler.

**Arbitrage des gestes.** Ajouter le mode « sélection » dans `input/GestureArbiter.kt` : le tracé du lasso n'est pas un trait. Ajouter aussi le mode « transformation ». Tests JUnit des transitions.

**Textes.** Pas de jargon. On dit « Sélection » et « Transformer » ; on évite « lasso » dans l'interface, sauf l'icône.

## C. Peindre dans la sélection

**Comportement**
- Quand une sélection est active et l'outil de dessin revenu, **les traits, la gomme, l'estompe et le remplissage ne touchent que l'intérieur**, multipliés par la couverture.
- Les fourmis restent visibles, et un petit badge « Dans la sélection » avec une croix (Désélectionner) s'affiche près de la pilule.

**Moteur**
- La couverture de sélection s'applique au moment où le trait est fusionné dans le calque, et dans l'aperçu front.
- Côté GPU, le masque par tuile est envoyé en texture R8 pour les tuiles touchées ; côté CPU, même multiplication.
- La couche humide de l'aquarelle est masquée elle aussi.
- STROKE_BEGIN et FILL enregistrent la description de la sélection active : nouvelle version d'enregistrement, ou un enregistrement SELECTION_STATE émis quand la sélection change. Choisir et documenter. Le rejeu doit être exact.

**Tests** : un trait qui traverse le bord d'une sélection rectangulaire laisse l'extérieur intact, avec une transition anticrénelée ; même chose pour le remplissage et l'aquarelle ; rejeu au pixel près ; sans sélection, rendu identique à avant.

## Hors périmètre
Sélection par couleur (baguette magique), sélection rectangulaire et elliptique (le lasso suffit pour une première version), déformation par maillage, sélection persistante après fermeture du feuillet.

## Critère de fin
CI verte, et, dans le compte rendu, la liste des essais à faire sur tablette :
- fluidité de l'aperçu de transformation sur un calque plein ;
- tracé du lasso au doigt ;
- conflit avec les gestes de navigation.
