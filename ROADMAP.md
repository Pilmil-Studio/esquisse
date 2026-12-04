# Feuille de route — Esquisse

Objectif : valider d'abord la **fluidité du trait sur matériel modeste** avant d'empiler des fonctionnalités.

[Plan technique des chantiers restants](specs/plan-technique-roadmap.md) — ordre des lots, points d’intégration et critères de validation.

[Comparatif fonctionnel hors brosses](specs/comparatif-dessin-hors-brosses.md) — Esquisse, Infinite Painter et Procreate.

*État au 4 déc. 2026, version de référence **0.5.1**. Les cases cochées correspondent à des fonctions accessibles sur `main` ou à des validations documentées. Les PR en brouillon et les essais sur appareil sont indiqués séparément.*

---

## Phase 0 — Cadrage & maquettes UX
- [ ] Valider les gabarits d'interface (10" paysage et portrait, option droitier/gaucher) *(partiel : disposition droitier/gaucher et curseurs latéraux en place ; pas de validation sur maquettes multi-formats)*
- [x] Définir les écrans du parcours d'onboarding (voir `specs/ux-onboarding.md`)
- [x] Adopter le moteur OpenGL ES par tuiles (`256×256`) et `GLFrontBufferedRenderer` ([architecture](docs/architecture.md)).
- [x] Initialiser le squelette Android / KMP avec `pilmil-core` (zéro permission `INTERNET`)

## Phase 1 — Noyau graphique « Trait pur » *(Vertical Slice)*
- [x] Canevas par tuiles `256×256` RGBA8888 (allocation paresseuse des tuiles non vides)
- [x] Rendu basse latence (front-buffer pendant `ACTION_MOVE`, validation au `ACTION_UP`)
- [x] Navigation fluide à 2 doigts : zoom, pan et rotation libre de la toile
- [x] 1 brosse ronde douce paramétrable (taille, opacité) + gomme
- [x] Historique Annuler / Rétablir par deltas de tuiles compressés (LZ4), gestes tap 2/3 doigts
- [x] Pool de tuiles en mémoire native et budget calculé sur la mémoire disponible (aucune allocation pendant un tracé)
- [x] Journal d'écriture continu + sauvegarde atomique + libération des ressources GL à `onStop` (test : tuer l'appli en plein dessin avec `adb shell am kill`, rien ne doit être perdu sauf le trait en cours)
- [ ] Compléter la validation de la latence et du début du trait sur matériel modeste (2 Go RAM, `armeabi-v7a`, Android 11). Le [banc de fluidité](bancs/fluidite/README.md) fournit le protocole et le script d’analyse. La comparaison au doigt reste à faire.
- [x] [Scénario mémoire scripté](bancs/memoire/README.md) exécuté sur SM-T510 le 2 déc. 2026. Le pic relevé est de 190,4 Mio PSS, dans le budget de 200 Mio. [Relevé](bancs/memoire/2026-12-02-SM-T510.csv)

## Phase 2 — Confort tactile, stylet actif & adaptation sans capteur
- [x] Interpolation Catmull-Rom / Bézier à partir de `MotionEvent.getHistoricalX/Y`
- [x] Stabilisation adaptative *1€ Filter* avec préservation automatique des sommets + mode optionnel « corde tirée » (*string-pull*) *(lissage et corde tirée réglables dans les Réglages ; première passe validée à la main, à éprouver plus largement)*
- [ ] Support natif pression et inclinaison (`getPressure()` normalisé via `MotionRange`, `AXIS_TILT`, `AXIS_ORIENTATION`) avec courbe globale réglable, boutons stylet (`BUTTON_STYLUS_PRIMARY`), gomme arrière (`TOOL_TYPE_ERASER`) et rejet de paume natif — validation sur S-Pen/USI/EMR réels
- [x] Adaptation automatique sans stylet actif : pression simulée (vitesse + effilement + `getTouchMajor()` + dépôt au temps de pause), modulation bimanuelle et orientation/inclinaison simulée via tangente du trait
- [x] Rejet de paume logiciel et verrouillage geste 2 doigts (éviter les traits parasites au zoom) *(un doigt immobile qui s'écrase pendant l'appui long n'est plus pris pour une paume)*
- [x] Pipette couleur par appui long avec loupe décalée au-dessus du doigt *(validée au doigt sur SM-T510)*
- [ ] Trait parfaitement régulier sous le doigt *(ajouté le 30 nov. 2026 : sur SM-T510 le trait avançait par petits sauts, car Android livre 0 à 3 points du doigt par image ; les points sont désormais densifiés par interpolation temporelle sur environ 16 ms, la prédiction de pointe prend en compte la courbure ; reste à comparer en A/B sur plusieurs tablettes et avec le nouveau lissage spatial)*

## Phase 3 — Mode *Carnet*, Onboarding & Anti-page blanche
- [x] Onboarding interactif de première ouverture (choix main/outil + mini bac à sable des gestes)
- [x] Bibliothèque visuelle de carnets et feuillets (sauvegarde locale automatique, vignettes des feuillets)
- [x] Fonds papier teintés, textures légères et grilles discrètes (points, carreaux, isométrique, tiers) par défaut (éviter le `#FFFFFF` brut) *(papier chaud teinté et grain par défaut ; grilles activables dans les options du feuillet)*
- [x] Set de brosses essentielles : crayon graphite, feutre fin, pinceau doux, aquarelle/lavis simple, estompe *(sept brosses + gomme (crayon, plume, pinceau, marqueur, pinceau doux, aquarelle, estompe))*
- [x] Mélange de pigments réaliste en fragment shader (LUT spectrale légère) + gammes chromatiques guidées *(Kubelka-Munk approché par canal, sans LUT spectrale, appliqué automatiquement au pinceau et au mélangeur ; gammes chromatiques visibles dans la roue TSL)*
- [x] Bouton optionnel « Échauffement / Amorces » hors-ligne et mode « Croquis libre / Sans gomme » (2–5 min) contre le perfectionnisme

## Phase 4 — Mode *Atelier* & Formats ouverts
- [x] Gestion des calques : ajout, réorganisation, opacité, visibilité, verrouillage alpha
- [x] Modes de fusion essentiels (Normal, Produit, Superposition, Éclaircir, Incrustation)
- [x] Masques d'écrêtage (*clipping masks*)
- [x] Symétrie axiale / radiale, règle droite / ellipse simple, miroir horizontal instantané (*Flip Canvas*) et aperçu niveaux de gris *(symétries, miroir de la vue, niveaux de gris ; règle simple encore à fiabiliser)*
- [x] Remplissage intelligent (*Flood Fill* avec tolérance, *gap closing* et référence de calque) + import photo « Extraire le trait » par shader
- [x] Historique non linéaire léger : curseur de frise pour forker une variante depuis n'importe quelle étape du journal de commandes *(aperçus incrémentaux et points de reprise : reculer vers une étape donnée, puis créer une variante sans toucher à l'original)*
- [x] Import et export **OpenRaster (`.ora`)** et **PSD** avec les calques pris en charge, depuis l’Atelier. Les imports de fichiers avec groupes les aplatissent. La conservation de la hiérarchie suit le chantier des groupes en phase 6.
- [x] Budget mémoire adaptatif selon la RAM disponible de l'appareil, réaction à `onTrimMemory` et export en flux bande par bande *(export PNG 4096×4096 sous 4 Mo de pic dans le moteur ; PDF par vignettes et feuillets, sans grande image intermédiaire)*

## Phase 5 — Finitions & écosystème Pilmil Studio
- [x] Enregistrement timelapse local optionnel (export MP4 et export/archivage ultra-léger du journal de commandes seul) *(MP4 depuis l'Atelier, enregistrable dans Vidéos/Esquisse ou partageable via le sélecteur système)*
- [x] Export d'un carnet complet en PDF multi-pages hors-ligne *(test instrumenté validé sur SM-T510)*
- [x] Sauvegarde / restauration dans le coffre `.pilmil` via `pilmil-core`
- [x] Évaluation du portage iOS / Desktop via Kotlin Multiplatform *(évaluation sur dossier dans `docs/evaluation-portage.md` : faisable, ordinateur d'abord puis iPad avec un backend Metal ; rien de planifié à court terme)*

---

## Priorités produit — ergonomie, découverte et mode Atelier

Objectif : rendre les fonctions existantes faciles à découvrir sans alourdir le mode Carnet ni transformer l'Atelier en interface permanente pleine de panneaux. Les validations se font par tests utilisateurs et retours volontaires ; aucune télémétrie n'est ajoutée à l'application.

### P1 — Réduire la friction dans le mode Carnet
- [ ] Tester le premier dessin avec 5 personnes découvrant l'application, sans aide orale.
- [ ] Vérifier que les actions principales restent visibles et compréhensibles : outil, gomme, couleur, annuler/rétablir et accès à l'Atelier.
- [ ] Vérifier que le passage Carnet ↔ Atelier conserve le dessin, le zoom, l'outil actif et la couleur.
- [ ] Revoir les libellés, icônes et indications qui ont provoqué une hésitation pendant les tests.
- [ ] Valider séparément l'interface en portrait/paysage et pour droitier/gaucher sur une tablette de 10–11 pouces.

**Critères de validation**
- Au moins 4 personnes sur 5 commencent à dessiner en moins d'une minute.
- Au moins 4 personnes sur 5 trouvent seules la couleur, l'annulation et le retour au mode Carnet.
- Aucun testeur ne croit devoir ouvrir un compte ou se connecter pour enregistrer son dessin.
- Les tests ne révèlent pas de régression de fluidité ou de place disponible pour la toile.

### P2 — Clarifier la découverte et la reprise d'un dessin
- [ ] Tester le parcours complet : ouvrir l'application, créer ou reprendre un dessin, retrouver la galerie, puis rouvrir le dessin.
- [ ] Vérifier que les amorces et fonds disponibles aident à commencer sans imposer d'étape obligatoire.
- [ ] Rendre explicite l'enregistrement local et automatique, avec une confirmation discrète au moment opportun.
- [ ] Vérifier que les actions « nouveau dessin », « reprendre » et « exporter » sont distinctes et compréhensibles.
- [ ] Ajouter ou ajuster les aides contextuelles uniquement là où les tests révèlent un blocage ; ne pas ajouter de tutoriel obligatoire.

**Critères de validation**
- Au moins 4 personnes sur 5 savent créer un dessin, revenir à la galerie et le rouvrir sans aide.
- Aucun dessin de test n'est perdu après fermeture normale ou reprise de l'application.
- Les amorces restent facultatives et ne bloquent pas l'accès à une toile vierge.
- L'utilisateur comprend où se trouve son dessin et comment l'exporter.

### P3 — Fluidifier les parcours courants du mode Atelier
- [ ] Cartographier les étapes et changements de panneau nécessaires pour ajouter/réorganiser un calque, transformer une sélection, utiliser la symétrie, remplir une zone et exporter un dessin.
- [ ] Tester ces parcours avec des personnes qui utilisent déjà des calques dans une application de dessin, sans leur expliquer l'interface.
- [ ] Conserver le contexte de travail à l'ouverture et à la fermeture des panneaux : outil actif, calque ciblé, zoom et position de la toile.
- [ ] Afficher les réglages utiles selon l'outil actif, sans présenter tous les réglages en permanence.
- [ ] Vérifier la lisibilité de l'outil actif, du calque ciblé et des actions terminées.
- [ ] Corriger en priorité les hésitations et les allers-retours observés ; ne pas ajouter de nouvelles familles d'outils avant cette validation.

**Critères de validation**
- Au moins 4 testeurs sur 5 accomplissent les tâches testées sans consigne orale.
- Les testeurs retrouvent facilement l'outil actif et le calque ciblé.
- Ouvrir ou fermer un panneau ne fait pas perdre le contexte de la toile.
- Les commandes fréquentes restent accessibles au doigt en portrait et en paysage.
- La toile demeure la zone visuellement dominante de l'Atelier.

### P3.1 — Premier lot Atelier et retour visuel de sélection

- [ ] Rendre le calque ciblé lisible au premier regard et rapprocher ses actions courantes. Montrer les réglages de l'outil actif, l'état de la symétrie et les commandes utiles pendant une transformation. Garder l'annulation accessible pour les actions réversibles.
- [ ] Prototyper un voile léger hors sélection. Conserver les couleurs et la luminosité d'origine à l'intérieur, pendant la transformation et jusqu'à la désélection. Le voile est un repère temporaire à l'écran.
- [ ] Vérifier le lasso, les ajouts et retraits de zone, les petits contours, le zoom et la désélection sur des dessins clairs et sombres. Comparer les exports avec et sans sélection active et vérifier la fluidité sur la tablette témoin.
- [ ] Vérifier les parcours de calque et traiter en priorité les opérations peu visibles ou manquantes : ajouter, renommer, dupliquer, réordonner, régler l'opacité, masquer, verrouiller, écrêter, vider et fusionner vers le bas. Vérifier le calque ciblé après chaque opération et l'annulation après modification. Garder les groupes et masques de fusion dans les évolutions avancées.

### P3.2 — Découverte des fonctions de l’Atelier

Le premier lot de l’[issue #11](https://github.com/Pilmil-Studio/esquisse/issues/11) est proposé dans la [PR #19](https://github.com/Pilmil-Studio/esquisse/pull/19). L’accès visible au menu rapide et au miroir est proposé dans la [PR #18](https://github.com/Pilmil-Studio/esquisse/pull/18).

- [ ] Relire l’inventaire et valider l’accès au menu rapide depuis Outils.
- [ ] Ajouter une indication discrète au premier usage du menu rapide, affichée une seule fois et désactivable.
- [ ] Afficher le mode de fusion sur chaque ligne de calque et permettre d’ouvrir son réglage depuis la ligne.
- [ ] Regrouper QuickShape, stabilisation, guides et aimantation sous « Aides au trait » dans l’Atelier.
- [ ] Faire essayer chaque lot avant le suivant. Vérifier ensuite qu’une personne qui découvre l’application retrouve seule les commandes.

### P4 — Accélérer les actions répétées dans l'Atelier
- [ ] Recueillir, pendant les tests, les outils et actions utilisés le plus souvent.
- [ ] Proposer un accès rapide uniquement aux actions récurrentes observées.
- [ ] Vérifier que cet accès rapide ne duplique pas les commandes existantes et reste compréhensible sans tutoriel.
- [ ] Tester les gestes et commandes avec des utilisateurs gauchers et sur une tablette de 10–11 pouces.

**Critères de validation**
- Les actions ajoutées à l'accès rapide sont demandées ou utilisées par plusieurs testeurs.
- L'accès rapide ne masque pas les outils essentiels et peut être ignoré sans gêner l'usage normal.
- Aucun geste ne provoque fréquemment un trait involontaire ou une action destructive.

### Ordre de réalisation
1. P1 : repérer et corriger les frictions du mode Carnet.
2. P2 : valider la création, la reprise et la sauvegarde d'un dessin.
3. P3 : fluidifier les parcours Atelier existants à partir des résultats de tests.
4. P4 : ajouter un accès rapide seulement si les tests confirment un besoin récurrent.
5. Rejouer les tests sur matériel modeste après toute modification importante de l'interface ou du rendu.

---

## Évolutions du dessin — variantes, papier et traits

### Moyen terme — Retrouver et régler les variantes d'un feuillet

- [ ] Consolider le parcours du panneau Variantes existant. On retrouve le feuillet dans son carnet, puis son original et ses variantes dans le même panneau. Afficher la vignette, le nom, la variante ouverte et l'étape d'origine. Vérifier que le panneau reste facile à retrouver après réouverture depuis la galerie.
- [ ] Clarifier les deux points d'entrée : « Créer une variante ici » dans le panneau et « Créer une variante depuis cette étape » dans la frise. Permettre de nommer la version, de la renommer et de revenir à l'original. Expliquer les actions de comparaison et d'adoption déjà proposées, notamment leur effet sur le feuillet principal et sur les autres versions.
- [ ] Vérifier l'indépendance du dessin, de la pile de calques, du papier et de l'annulation de chaque variante. À la réouverture, retrouver le feuillet et la variante active, et vérifier que créer, adopter ou supprimer une variante conserve les autres dessins et leurs liens. Étudier le coût disque avant d'envisager de partager les données de départ.
- [ ] Remettre à plus tard la comparaison côte à côte et le transfert de calque entre variantes. Examiner leur utilité après les essais du panneau et de la comparaison existante.

### Moyen terme — Grain du papier et gomme douce

- [ ] Développer les réglages de texture et d'intensité existants dans les options du feuillet. Évaluer un aperçu immédiat, une remise au réglage par défaut et, selon les essais, une échelle ou un contraste réglable.
- [ ] Expliquer la différence entre le grain du papier, lié au fond du feuillet, et le grain déposé par la brosse. Vérifier qu'un changement de papier conserve les pixels des calques, les anciens dessins et leurs réglages. Définir le rendu du papier en PNG, PDF et OpenRaster, y compris le cas d'un export transparent.
- [ ] Comparer la gomme standard à opacité réduite et la gomme mie de pain existante, qui combine faible opacité, bord doux et grain ancré à la toile. Tester l'allègement progressif par passages et par touches. Si la différence est peu perceptible, étudier un réglage de gomme douce en conservant la lecture des brosses enregistrées.

### Gomme de traits — Frise puis sélection sur la toile

La frise sait déjà retirer une opération passée puis rejouer les suivantes. Les calques restent raster et le journal conserve les commandes du dessin.

- [x] Mettre « Gomme de traits » à portée de main dans les outils de l’Atelier. Les tests natifs couvrent un geste annulé avant le trait ciblé et l’annulation du retrait. [PR #26](https://github.com/Pilmil-Studio/esquisse/pull/26)
- [ ] Mesurer temps de rejeu et mémoire sur tablette modeste avec des traits de peinture, des gommages, des remplissages et des transformations. Documenter les résultats possibles quand les opérations suivantes utilisent les pixels retirés.
- [ ] Prototyper le retrait sous le doigt ou le stylet après la validation de la frise. Présenter un aperçu du trait sélectionné avant confirmation. Filtrer les candidats selon le calque, sa visibilité et son verrouillage, et exclure les pixels importés sans commande de trait.

---

## Phase 6 — Évolutions de l’Atelier

### Fonctions disponibles sur `main`

- [x] TSL, contraste et flou gaussien dans les propriétés du calque. La balance des couleurs et les courbes restent à planifier selon les retours sur ces réglages. [Spécification des réglages de couleur](specs/evolutions/02-reglages-couleur.md)
- [x] Distorsion à quatre coins, transformation par maillage et outil Fluidité. L’aperçu en direct du maillage fait l’objet de la [PR #15](https://github.com/Pilmil-Studio/esquisse/pull/15).
- [x] Guides de perspective à 1, 2 ou 3 points avec aimantation, grille isométrique, outil Texte et animation image par image avec pelure d’oignon. [Spécification](specs/evolutions/08-perspective-texte-animation.md)
- [x] Onze modes de fusion, dont Densité couleur −, Addition, Lumière douce, Teinte et Couleur. Les modes encore absents de la [spécification des calques](specs/evolutions/09-calques-complets.md) restent à prioriser selon les usages.
- [x] Sélection rectangulaire ou elliptique, baguette magique et contour progressif. Les poignées latérales font l’objet de la [PR #17](https://github.com/Pilmil-Studio/esquisse/pull/17).
- [x] Dégradés linéaires et radiaux, trames et motifs. [Spécification](specs/evolutions/07-degrade-motif.md)
- [x] Menu rapide à six emplacements personnalisables et gestes associés configurables. Les nouveaux glissers font l’objet de la [PR #20](https://github.com/Pilmil-Studio/esquisse/pull/20).
- [x] Éditeur de brosses personnelles et échange local de fichiers `.esqbrush`. Les embouts texturés et le mélange humide persistant sont prévus ci-dessous.

### Ordre proposé pour les prochains chantiers

L’ordre est indicatif. Chaque jalon s’appuie sur les validations du précédent lorsqu’ils partagent le rendu, l’historique ou le format de document.

| Jalon | Étapes et dépendances | Validation avant livraison |
| --- | --- | --- |
| 0. Stabiliser l’Atelier | La [correction de l’opacité du calque actif](https://github.com/Pilmil-Studio/esquisse/pull/16) est fusionnée. Relire les autres [PR de stabilisation](https://github.com/Pilmil-Studio/esquisse/pulls), terminer les lots de découverte P3.2 et comparer le lissage au doigt avec le [banc de fluidité](bancs/fluidite/README.md). | CI verte, essais en portrait et paysage sur la SM-T510 avec la main droite et la main gauche. Valider séparément la pression, l’inclinaison et les boutons sur un appareil à stylet actif. |
| 1. Groupes de calques | Les [dossiers de rangement](https://github.com/Pilmil-Studio/esquisse/pull/27) sont livrés. Le dossier peut être masqué sans changer la visibilité de ses calques. Une commande crée aussi un calque composite ponctuel avec une opacité et un mode de fusion choisis à la création. Implémenter l’opacité et la composition en direct des groupes, puis préserver leur hiérarchie dans les échanges ORA et PSD. [Spécification des calques](specs/evolutions/09-calques-complets.md) | Les anciens documents s’ouvrent avec le même rendu. Réorganisation annulable lors de l’introduction des groupes dans le moteur, rejeu au pixel près et composition par tuiles dans le budget mémoire. |
| 2. Masques de fusion | Suivre les lots ci-dessous, en commençant par un masque alpha par calque et son édition dans l’Atelier. | Les pixels du calque restent intacts. Réouverture, annulation et rejeu produisent le même résultat. Vérifier le rendu à l’écran et à l’export avec opacité et écrêtage. |
| 3. Brosses avancées | La [pointe sèche](https://github.com/Pilmil-Studio/esquisse/pull/28) est disponible dans l’éditeur et les fichiers `.esqbrush`. Ajouter les pointes plates et carrées, puis prototyper le mélange humide persistant par tuiles. [Spécification des brosses](specs/evolutions/04-brosses.md) | Anciennes brosses et anciens journaux lisibles, rejeu déterministe, comparaison de la latence et mesure du PSS sur la tablette témoin. |
| 4. Gomme de traits | Le [retrait sélectif](https://github.com/Pilmil-Studio/esquisse/pull/26) est accessible dans l’Atelier. Valider le rejeu avant de proposer le choix du trait directement sur la toile. Voir [Gomme de traits](#gomme-de-traits--frise-puis-sélection-sur-la-toile). | Le retrait reste annulable. L’utilisateur peut identifier le trait visé et comprend l’effet sur les opérations suivantes. |

### Masques de fusion — Lots de réalisation

1. **Stockage et historique.** Associer un masque alpha à l’identifiant stable du calque. Stocker les tuiles modifiées, avec une couverture de 100 % pour les tuiles absentes. Journaliser création, activation, suppression et modifications. Vérifier anciens fichiers, réouverture, annulation, rejeu et variantes.
2. **Composition et exports.** Multiplier l’alpha du calque par la couverture du masque avant mélange et écrêtage dans les rendus CPU et GLES. Couvrir le tampon humide pendant le trait, les aperçus, les vignettes et les exports aplatis. Préserver le masque à l’aller-retour PSD pour les cas pris en charge et documenter le rendu aplati en OpenRaster.
3. **Édition tactile.** Afficher une vignette de masque distincte dans le panneau Calques. Permettre d’ajouter un masque depuis une sélection, d’alterner entre peinture du calque et peinture du masque, et de masquer ou révéler le contenu. Ajouter les commandes de désactivation et de suppression avec annulation.
4. **Validation.** Comparer CPU/GLES sur un document avec opacité, modes de fusion et écrêtage. Mesurer la mémoire pour un document 4096 × 4096 en masquage partiel et comparer la latence du trait et de l’édition du masque sur la tablette témoin.

---

## Hors périmètre assumé *(ce qu'on ne fait pas)*
- **Peinture 3D (`.obj` / `.usdz`) et galerie AR** : hors cible pour une appli de dessin 2D légère sur matériel modeste (2 Go de RAM).
- **Effets lourds décoratifs** (aberration chromatique, *bloom*, *glitch*) et **bibliothèque de 200+ brosses préinstallées** : on privilégie un jeu de brosses essentielles et l'éditeur local/importable.
- **Import du format propriétaire `.brushset` (Procreate)** : format fermé ; on privilégie des réglages ouverts et l'import de grains/tampons PNG.
- **Fonctions cloud, comptes ou partage réseau intégré** : contraire au principe 100 % hors-ligne sans permission `INTERNET`.
