# Audit UX/UI — Dessiner, régler ses outils et organiser l’Atelier

Revue du 13 décembre 2026 sur Android, base `ca24824`. **Priorité immédiate** — garder le bon calque sous le pinceau, rendre les commandes accessibles sur téléphone et permettre d’essayer un réglage sans perdre le précédent.

Revue statique du [code Android](../app/src/main/kotlin/fr/pilmil/esquisse/) et des captures versionnées du [Carnet](../docs/img/2_dessin.png), de [l’Atelier](../docs/img/5_atelier.png) et des [brosses sur téléphone](../app/src/test/snapshots/images/fr.pilmil.esquisse.screenshots_PhoneScreenshotsFrTest_capture3Brosses.png). Les captures peuvent dater d’une version antérieure. Aucun test utilisateur, TalkBack ou appareil réel dans cet audit. Les conséquences sur les usages restent à mesurer.

La barre compacte du Carnet laisse une grande surface de dessin. Préserver cet avantage en plaçant les nouvelles commandes dans le panneau concerné. Garder les gestes rapides pour les habitués et offrir une action visible pour les découvrir.

## Répartition des travaux

Chaque ligne constitue une mission indépendante dans la première vague. Ouvrir une branche et un worktree par lot selon [AGENTS.md](../AGENTS.md). Les chemins de production sont relatifs à `app/src/main/kotlin/fr/pilmil/esquisse/`. Chaque lot possède aussi ses nouveaux tests et, si nécessaire, ses ressources `res/values*/ux_<lot>.xml` traduites avec des clés préfixées par lot. Réserver les fichiers communs et la mise à jour des cases à l’intégration.

| Lot | Priorité | Fichiers à modifier | Départ |
| --- | --- | --- | --- |
| A · Cible du trait | P0 | `atelier/AtelierController.kt`, `atelier/LayerListModel.kt`, test existant `AtelierModelsTest.kt` | Immédiat |
| B · Brosses | P1 | `ui/BrushPopover.kt` | Immédiat |
| C · Menu rapide | P1 | `ui/QuickMenuOverlay.kt` | Immédiat |
| D · Calques et accessibilité | P1 | `ui/AtelierPopover.kt` | Immédiat, conserver les signatures du contrôleur |
| E · Pression | P1 | `ui/PressureCurveEditor.kt` | Immédiat, conserver les callbacks |
| F · Profils personnels | P2 | `prefs/UserPreferences.kt`, `ui/SettingsPopover.kt`, nouveau panneau de profils | Après E et validation du parcours |
| G · Espace de travail | P2 | Nouveau prototype isolé puis intégration dans les panneaux concernés | Après B–F et essai utilisateur |

## A — Conserver la cible du prochain trait

**Constat dans le code.** Dans `AtelierController.removeLayer` (301–314), toute suppression réussie sélectionne un voisin. Le calcul ignore le calque actif. Avec la liste moteur [A, B, C], A actif, supprimer C sélectionne B. Le prochain trait risque d’atterrir sur B. La commande par balayage complet appelle directement cette méthode, la corbeille passe par une confirmation. Le chemin de succès prévoit déjà une annulation.

- [ ] Écrire d’abord le test [A, B, C]. Conserver l’identifiant actif s’il survit. Si la cible disparaît, choisir un voisin valide dans l’ordre moteur. Traiter le premier élément sans réutiliser son ancien index dans la liste d’origine.
- [ ] Vérifier la concordance moteur, surbrillance et destination du prochain trait après confirmation et balayage. En cas de refus, conserver la sélection. Tester dernier calque, dossier filtré, suppression du calque actif, annuler puis rétablir. Préserver le refus de dessin sur cible verrouillée.

**Acceptation** — Aucun changement de cible lors de la suppression d’un autre calque. Le test doit échouer sur la version initiale et passer après correction.

## B — Créer et retrouver une brosse sur téléphone

**Constat visuel et code.** La capture française affiche « + Nouvelle bro… ». Dans `BrushPopover.kt` (405–438), Importer garde sa largeur et la création reçoit le reste sur une ligne. Le nom de brosse dispose de 114 dp (491–505). Modifier et dupliquer sont accessibles par maintien sur une brosse personnalisée (346–372).

- [ ] Mesurer la largeur disponible et passer à deux lignes de commandes si les deux libellés complets ne tiennent pas. Conserver l’aperçu du trait, autoriser deux lignes pour le nom et exposer le nom complet aux lecteurs d’écran.
- [ ] Ajouter un bouton « Options de la brosse » aux brosses personnelles. Réutiliser le menu existant et conserver le maintien. Ouvrir les options ne doit pas sélectionner une autre brosse.

**Acceptation** — Créer, importer puis dupliquer sans appui long à 320 et 360 dp. Distinguer deux noms ayant le même préfixe. Vérifier les libellés français et allemands et des cibles tactiles d’au moins 48 dp.

## C — Personnaliser les six raccourcis sans geste caché

**Constat dans le code.** `QuickMenuOverlay.kt` (83–212) affiche une indication de maintien. Seul le maintien ouvre le choix d’affectation depuis une case. La liste de choix est une colonne de paires sans défilement explicite. Le risque de choix inaccessibles en paysage est à reproduire.

- [ ] Ajouter « Modifier » puis « Terminer ». En édition, toucher une case ouvre le sélecteur sans exécuter l’action. Garder le maintien direct et nommer son action pour TalkBack.
- [ ] Rendre les choix défilables et passer à une colonne quand les libellés ne tiennent plus. Maintenir une sortie accessible. Réutiliser les six affectations persistées.

**Acceptation** — Atteindre la dernière action en paysage avec texte à 200 %, l’affecter à la sixième case et vérifier après redémarrage. Retour depuis le sélecteur conserve l’affectation précédente. En mode normal un toucher exécute exactement une fois.

## D — Réordonner les calques sans glisser

**Constat dans le code.** `AtelierPopover.kt` (420–432, 625–641) utilise un glissement vertical et une description vide sur le conteneur de la poignée. L’icône enfant possède un libellé. Vérifier l’arbre sémantique fusionné. Dans le même fichier, `AtelierChip` (1602 et suivantes) indique la sélection par couleur et bordure sans publier l’état sélectionné.

- [ ] Ajouter « Monter » et « Descendre » dans les options du calque et comme actions d’accessibilité. Réutiliser la conversion de la liste filtrée vers la liste complète du glissement. Désactiver les directions impossibles et conserver le focus sur le calque déplacé.
- [ ] Distinguer les puces de choix des boutons d’action. Exposer l’état sélectionné uniquement pour les choix, avec un indice visuel indépendant de la couleur. Conserver la compatibilité des appels des lots C et E.

**Acceptation** — Au clavier et avec TalkBack, déplacer le calque central d’une pile de trois, vérifier l’ordre après réouverture et comparer au glissement dans un dossier filtré. Une commande ponctuelle ne doit pas être annoncée comme désélectionnée.

## E — Régler la pression avec ou sans glissement

**Constat dans le code.** `PressureCurveEditor.kt` (61–151) offre déjà trois préréglages, une remise à zéro, deux bornes et une zone d’essai. Les quatre commandes partagent une ligne. Le point de contrôle du graphique de 160 dp se déplace au doigt. Les curseurs de bornes ne permettent pas d’éditer ce point.

- [ ] Faire revenir les commandes à la ligne selon la place. Ajouter sous « Ajuster précisément » deux contrôles accessibles pour les coordonnées du point. Réutiliser `PressureCurve.movedTo` et les mêmes bornes que le graphique.
- [ ] Vérifier que les préréglages, le déplacement et les contrôles numériques mettent à jour le même aperçu. Garder les mises à jour temporaires dans l’éditeur pendant le geste.

**Acceptation** — Reproduire la même courbe au clavier et au toucher, réinitialiser et retrouver la courbe linéaire. Couvrir les extrêmes avec les tests de `PressureCurve`. Vérifier les quatre libellés avec texte agrandi.

## F — Essayer « Mon geste » avant de l’adopter

**Constat dans le code.** `SettingsPopover.kt` (90–190) regroupe dans un panneau défilant jusqu’à 460 dp de haut le stylet, les gestes, la latéralité et la langue. `UserPreferences.kt` (217–229, 375–391) expose une stabilisation et une courbe communes. L’intérêt de plusieurs profils par personne reste à valider.

- [ ] Prototyper trois rubriques « Dessin », « Gestes » et « Interface ». Dans Dessin, proposer un brouillon local avec « Comparer », « Annuler » et « Adopter ». Comparer sur le même tracé synthétique. Garder la zone d’essai hors du document et de son historique.
- [ ] Migrer les réglages existants vers un profil par défaut et proposer des variantes nommées pour doigt et stylet. Masquer la pression matérielle si elle est indisponible. Garder langue et latéralité globales. Changer de profil entre deux traits uniquement.
- [ ] Après validation du prototype, tester une calibration facultative par ligne, spirale et variation de pression. Présenter une suggestion explicable. Ne conserver que les paramètres acceptés, localement. Réserver les changements de filtre au chantier moteur.

**Acceptation** — Migration sans changement du premier trait, abandon sans écriture, adoption persistante après redémarrage et restauration du réglage précédent. Passer du doigt au stylet sans modifier le profil de l’autre outil.

## G — Décider si un Atelier modulable vaut sa complexité

**Hypothèse produit.** Comparer l’interface actuelle à un prototype qui mémorise uniquement les raccourcis, les favoris et un panneau épinglé. Séparer ces préférences du profil de geste et du document. Sur téléphone, replier le panneau en feuille temporaire. Sur tablette, préserver le cadrage et proposer de changer de côté. Prévoir « Restaurer la disposition ».

- [ ] Faire réaliser le même enchaînement dans les deux versions en alternant l’ordre des essais. Choisir une brosse, changer de couleur, créer un calque, revenir à la brosse et reprendre le dessin. Compter les ouvertures de panneaux, les erreurs de cible et les gestes involontaires.
- [ ] Ne généraliser les espaces nommés, les palettes détachables ou le mode immersif que si le prototype réduit les manipulations sans dégrader la découverte, la surface utile ou la fluidité.

## Vérification commune et compte rendu

1. **Tests ciblés** — Initialiser le sous-module avant Gradle. Lancer `./gradlew --no-daemon detekt :app:testDebugUnitTest` pour les changements Kotlin. Ajouter les tests Compose pertinents dans `app/src/androidTest` et identifier séparément ceux exécutés sur appareil. Éviter les modifications de moteur et les recompositions de toute la toile pendant un geste.
2. **Matrice** — Téléphone compact et tablette 10–11 pouces, portrait et paysage, texte à 100 % et 200 %, français et allemand, gaucher et droitier. Vérifier Retour, rotation, TalkBack et navigation clavier. Utiliser uniquement des documents synthétiques.
3. **Essai sans aide** — Avec cinq personnes découvrant l’application, reprendre les objectifs de la [roadmap](../ROADMAP.md). Au moins quatre commencent à dessiner en moins d’une minute et retrouvent couleur, annulation et Carnet. Mesurer séparément combien modifient un raccourci et retrouvent le calque actif sans aide. Noter les hésitations sans télémétrie.
4. **Livraison** — Joindre au lot les étapes de reproduction, une capture avant/après, les tests passés et les cas non vérifiés. Si le changement touche le dessin en cours, comparer avant/après avec le [banc de fluidité](../bancs/fluidite/README.md) sur SM-T510. À l’intégration, rejouer A avec D et C avec E pour vérifier les composants partagés.
