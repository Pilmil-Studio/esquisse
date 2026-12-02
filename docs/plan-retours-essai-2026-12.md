# Plan : retours d'essai du 2 décembre 2026

Essai d'Esquisse par un ami de Quentin. Ce document fixe ce qu'on corrige, comment, et dans quel ordre. Branche : `retours-essai-dec-2026`.

Principe : d'abord ce qui gêne le dessin (bugs, sensations), ensuite ce qui rend l'appli lisible (retours visuels, explications), enfin les fonctions nouvelles. Chaque lot se termine par une CI verte.

## Lot 1. Sensations et bugs

| Retour | Cause trouvée dans le code | Correction |
|---|---|---|
| Le trait lent au stylet a un retard qu'il n'y a pas en trait rapide | Filtre 1€ (`engine/src/input/OneEuroFilter.hpp`) : coupure basse de ~1 Hz au doigt, soit ~130 ms de traîne au ralenti, même profil pour le stylet | Coupure basse propre au stylet (`InputProfile::stylusMinCutoffHz`, 10 Hz à 0 %, 6 Hz à 25 %), coupe-bande atténué ; test `SlowStylusLineLagIsSmallerThanFinger` |
| La gomme déborde hors de la feuille, l'extérieur devient blanc | Les tampons prédits (`present`, étape 3) étaient peints couleur papier sans limite à la feuille | Le shader `kPresentDabsFrag` écarte tout fragment hors de la feuille |
| La notif « stylet détecté » revient trop | La vue du canevas, créée une fois par feuillet, lisait `preferences.stylusAutoDetected` figé à sa création | Lecture par `rememberUpdatedState` et message une seule fois par séance |
| QuickShape qui gère l'overlap | Une forme fermée tracée en repassant sur son début (plus de ~15 % de tour en trop) n'était plus reconnue | Second essai en coupant le tracé au premier retour près du départ ; test `ClosedShapesDrawnWithOverlapAreRecognized` |
| Sélection ellipse qui passe en cercle après appui | Absent | Garder le doigt immobile ~0,5 s pendant le tracé d'une ellipse (ou d'un rectangle) contraint en cercle (ou carré), avec vibration |

## Lot 2. Comprendre ce qui se passe : retours visuels

| Retour | Correction |
|---|---|
| Créer des animations pour indiquer le résultat de l'action ; ajouter des retours quand on fait des actions | Bandeau de confirmation animé avec icône (`ActionFeedback`), branché sur les actions des calques, de l'historique, des variantes, des palettes, des exports |
| Mini animation pour valider un QuickShape | Contour de la forme qui pulse brièvement quand QuickShape s'applique, avec vibration légère |
| Logo enregistrer | Pastille d'enregistrement dans la barre : point qui pulse pendant l'écriture, coche « Enregistré » ensuite ; un appui force l'enregistrement |
| Option/action pas au même endroit | Toutes les actions d'un calque au même endroit (glissement sur la ligne, détail du calque) ; menu Outils unique (lot 4) |

## Lot 3. Historique et variantes (point central de l'essai)

Constat : la frise d'historique, l'export MP4 d'un passage et « Créer une variante » existent, mais rien n'explique ce qu'ils font ni ce qui s'est passé après un appui.

1. **Explications** : bouton « ? » dans la frise qui ouvre une page courte : revoir le dessin pas à pas, rejouer en vidéo, repartir d'une étape sans rien perdre. Libellés réécrits (« Début du clip », « Fin du clip », « Exporter le passage en vidéo »), passage choisi surligné sur la frise.
2. **Nudges** : à la première ouverture de la frise, une bulle explique le geste principal ; après un certain nombre d'étapes, une bulle unique propose l'historique depuis l'Atelier. Chaque bulle ne s'affiche qu'une fois (préférences).
3. **Retours** : chaque bouton de la frise répond (variante créée depuis l'étape N, original intact ; calque copié ; étape retirée ; clip en cours d'export).
4. **Variantes façon Git** : une variante garde son origine (`parentId`, `forkStep`, `branchName` dans `meta.json`). Panneau **Variantes** sur le feuillet : arbre original → variantes avec vignettes, l'actuelle en évidence ; passer d'une branche à l'autre (checkout), renommer, supprimer, **adopter** une variante (elle remplace l'original, l'ancien état reste comme variante « avant adoption »). Dans la galerie, les variantes sont regroupées sous leur original avec un badge.

## Lot 4. Calques

| Retour | Correction |
|---|---|
| Verrouillage par calque et pas pour tous les calques | Vrai verrou par calque (en plus du verrou alpha) : un calque verrouillé refuse le dessin, la gomme, le remplissage, avec un message ; cadenas visible sur la ligne |
| Swapper les calques pour verrouiller, supprimer, dupliquer | Glisser une ligne vers la gauche révèle Verrouiller, Dupliquer, Supprimer ; suppression annulable par le bandeau |
| Pouvoir rester appuyé sur la puce pour la déplacer | Appui long n'importe où sur la ligne pour la déplacer (la poignée reste) |
| Masquer dans le timelapse (par calque) | Option « Masquer dans le timelapse » par calque, appliquée par le moteur au rendu du MP4 |
| Mode oignon pour décalquer | Décalque : un autre feuillet du carnet (par défaut l'original d'une variante ou le feuillet précédent) affiché en transparence par-dessus la toile, à l'écran seulement, opacité réglable |

## Lot 5. Outils et toile

| Retour | Correction |
|---|---|
| Avoir un menu outil | Bouton Outils dans la barre : grille de tous les outils (sélection, remplissage, dégradé, texte, fluidité, règle, perspective, symétrie, décalque, repères) au lieu de les chercher dans l'Atelier |
| Avoir des repères | Repères horizontaux et verticaux posés depuis la toile, déplaçables, retirés en les glissant hors de la feuille |
| Gestion de palette avec paramètres | Réglages par palette : trier par teinte ou clarté, retirer les doublons, taille des pastilles |
| Configuration plus profonde du papier (grammage, texture) | Réglages du papier : grain (intensité) et texture (lisse, vélin, grain fin, grain fort), mémorisés par feuillet |
| Motion gestures pour actions rapides | Gestes configurables dans les Réglages : tap à 4 doigts, glisser à 3 doigts vers le bas, appui long à 2 doigts ; chacun lié à une action du menu rapide |

## Lot 6. Carnet et export

| Retour | Correction |
|---|---|
| Export PDF par feuille dans la feuille, par carnet dans le menu | « Exporter ce feuillet en PDF » dans le feuillet ; « Exporter le carnet en PDF » dans le menu du carnet de la galerie |
| Organiser les feuilles par date, nom, et réorganisation manuelle | Tri des feuillets d'un carnet : modifiés récemment, création, nom, ordre manuel ; en ordre manuel, déplacement par appui long ; ordre repris par l'export PDF du carnet |

## Lot 7. Glissements (ajout du 3 décembre)

Composant commun `SwipeRevealRow` (`ui/SwipeReveal.kt`), d'après les pratiques Compose (`AnchoredDraggable`, 1 à 3 actions par côté, glissement complet avec annulation) :
- deux sens : vers la gauche les actions de gestion, vers la droite les bascules ;
- ressort selon distance et vitesse, une seule ligne ouverte à la fois ;
- glissement complet au-delà de 60 % : action principale directe (supprimer), annulable depuis le bandeau ;
- icônes qui grossissent en apparaissant, fond qui se colore au-delà du seuil, vibration au passage du seuil.

Appliqué aux calques (gauche : verrouiller, dupliquer, supprimer ; droite : visible, timelapse) et aux variantes (droite : comparer ; gauche : supprimer). Les palettes (pastilles trop petites) gardent l'appui long ; la réorganisation des feuillets utilise l'appui long et la poignée.

## Lot 8. Retours communs dans `pilmil-core` (ajout du 3 décembre)

Branche `retours-haptiques-visuels` de `pilmil-core` :
- `HapticFeedback` gagne un vocabulaire : `tick`, `confirm`, `reject`, `snap`, `dragStart`, `drop` (implémentations par défaut, rien ne casse) ; Android par primitives de composition, effets prédéfinis ou impulsion courte ; iOS par générateurs UIKit ; `ViewHapticFeedback` sans permission VIBRATE.
- `core-designsystem` : `PilmilFeedbackHost` (bandeau animé avec coche dessinée et Annuler), `pilmilPressScale`, `pilmilShake`, `PilmilHalo`, `PilmilDrawnCheck`.
- Esquisse s'en sert : crans des curseurs et de l'historique, confirmation, refus avec secousse, accroche (QuickShape, seuil de glissement, sélection contrainte), prise et dépose des calques.
- Lunaison (branche `retours-visuels`) avait déjà les crans de sélection et la confirmation à l'enregistrement ; ajout du rebond du point « jour noté » dans le calendrier.

## Vérification

- Moteur : `ctest` complet (tests ajoutés pour le stylet, QuickShape, le masquage timelapse).
- Appli : CI GitHub (`detekt`, `assembleDebug`, tests unitaires), tests unitaires ajoutés pour les modèles (variantes, tri, verrou, gestes).
- À valider sur tablette : sensation du stylet au ralenti, lisibilité des bulles et des bandeaux, intensité des vibrations.
- Traductions : les nouveaux textes existent en français et en anglais ; les 11 autres langues affichent l'anglais en attendant.
