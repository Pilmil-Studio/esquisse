# Feuille de route — Esquisse

Objectif : valider d'abord la **fluidité du trait sur matériel modeste** avant d'empiler des fonctionnalités.

[Feuille de route technique du trait](specs/roadmap-trait.md) — mesures, stabilité et adaptation du rendu de 60 à 144 Hz.

[Plan technique des chantiers restants](specs/plan-technique-roadmap.md) — ordre des lots, points d’intégration et critères de validation.

[Comparatif fonctionnel hors brosses](specs/comparatif-dessin-hors-brosses.md) — Esquisse, Infinite Painter et Procreate.

*État au 4 décembre 2026, établi sur `main` à [`dca5daa`](https://github.com/Pilmil-Studio/esquisse/commit/dca5daa7bbe3b6224f65173e562180b5f16ad850). Version publiée de référence : **0.5.1**. Les cases cochées correspondent à des fonctions présentes sur `main` ou à des validations documentées. Les essais sur appareil gardent leur propre case.*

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
- [ ] Valider sur des stylets S-Pen, USI et EMR la normalisation de la pression, la courbe de pression, l’inclinaison, l’orientation, le bouton latéral, la gomme arrière et la reprise après rejet de paume. Corriger les écarts par appareil, y compris les plages de pression manquantes ou dégénérées.
- [x] Adaptation automatique sans stylet actif : pression simulée (vitesse + effilement + `getTouchMajor()` + dépôt au temps de pause), modulation bimanuelle et orientation/inclinaison simulée via tangente du trait
- [x] Rejet de paume logiciel et verrouillage geste 2 doigts (éviter les traits parasites au zoom) *(un doigt immobile qui s'écrase pendant l'appui long n'est plus pris pour une paume)*
- [x] Pipette couleur par appui long avec loupe décalée au-dessus du doigt *(validée au doigt sur SM-T510)*
- [ ] Trait parfaitement régulier sous le doigt *(ajouté le 30 nov. 2026 : sur SM-T510 le trait avançait par petits sauts, car Android livre 0 à 3 points du doigt par image ; les points sont désormais densifiés par interpolation temporelle sur environ 16 ms, la prédiction de pointe prend en compte la courbure ; reste à comparer en A/B sur plusieurs tablettes et avec le nouveau lissage spatial)*

## Phase 3 — Mode *Carnet*, Onboarding & Anti-page blanche
- [x] Onboarding interactif et accès au premier dessin. L’interface compacte et les repères Croquis / Atelier sont intégrés. [PR #25](https://github.com/Pilmil-Studio/esquisse/pull/25)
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
- [x] Import et export **OpenRaster (`.ora`)** et **PSD** avec les calques et les groupes imbriqués pris en charge, depuis l’Atelier et la bibliothèque. L’arborescence, les noms, les réglages et les masques des groupes sont repris à l’import ; le moteur signale par un drapeau ce qu’il a dû modifier.
- [x] Budget mémoire adaptatif selon la RAM disponible de l'appareil, réaction à `onTrimMemory` et export en flux bande par bande *(export PNG 4096×4096 sous 4 Mo de pic dans le moteur ; PDF par vignettes et feuillets, sans grande image intermédiaire)*

## Phase 5 — Finitions & écosystème Pilmil Studio
- [x] Enregistrement timelapse local optionnel (export MP4 et export/archivage ultra-léger du journal de commandes seul) *(MP4 depuis l'Atelier, enregistrable dans Vidéos/Esquisse ou partageable via le sélecteur système)*
- [x] Export hors ligne du feuillet ouvert en PDF et du carnet entier en PDF multipage, dans l’ordre de la galerie. L’export du carnet a été validé par un test instrumenté sur SM-T510.
- [x] Sauvegarde / restauration dans le coffre `.pilmil` via `pilmil-core`
- [x] Évaluation du portage iOS / Desktop via Kotlin Multiplatform *(évaluation sur dossier dans `docs/evaluation-portage.md` : faisable, ordinateur d'abord puis iPad avec un backend Metal ; rien de planifié à court terme)*

---

## Priorités produit — ergonomie, découverte et mode Atelier

[Audit UX/UI de l’Atelier](specs/audit-ux-atelier.md) — constats, lots indépendants et scénarios de validation.

Objectif : rendre les fonctions existantes faciles à découvrir sans alourdir le mode Carnet ni transformer l'Atelier en interface permanente pleine de panneaux. Les validations se font par tests utilisateurs et retours volontaires ; aucune télémétrie n'est ajoutée à l'application.

**Régression Android sur émulateur — 26 déc. 2026.** Sur l’AVD tablette API 35, `scripts/parcours-emulateur/parcours.py` valide les 24 scénarios en 210,6 s au commit local `c539abc` ([suite #89](https://github.com/Pilmil-Studio/esquisse/pull/89), [correctif grille et symétrie #88](https://github.com/Pilmil-Studio/esquisse/pull/88), [correctif des variantes #90](https://github.com/Pilmil-Studio/esquisse/pull/90)). Le scénario 17 fait défiler le panneau de calque après ouverture des réglages d’image pour atteindre l’onglet « Basics ». Les essais P1 à P4 avec des utilisateurs, les mesures du trait sur la SM-T510 et les essais stylet restent ouverts.

### P1 — Réduire la friction dans le mode Carnet
- [ ] Tester le premier dessin avec 5 personnes découvrant l'application, sans aide orale.
- [ ] Vérifier que les actions principales restent visibles et compréhensibles : outil, gomme, couleur, annuler/rétablir et accès à l'Atelier.
- [ ] Vérifier que le passage Croquis ↔ Atelier conserve le dessin, le zoom, le cadrage, l’outil actif et la couleur, et que l’Atelier retrouve son calque ciblé.
- [ ] Revoir les libellés, icônes et indications qui ont provoqué une hésitation pendant les tests.
- [ ] Valider sur téléphone et tablette de 10–11 pouces en portrait et paysage, des deux mains et avec le texte système agrandi.

**Critères de validation**
- Au moins 4 personnes sur 5 commencent à dessiner en moins d'une minute.
- Au moins 4 personnes sur 5 trouvent seules la couleur, l'annulation et le retour au mode Carnet.
- Aucun testeur ne croit devoir ouvrir un compte ou se connecter pour enregistrer son dessin.
- Les tests ne révèlent pas de régression de fluidité ou de place disponible pour la toile.

### P2 — Clarifier la découverte et la reprise d'un dessin
- [ ] Tester le parcours complet depuis la création ou la reprise d’un dessin jusqu’à sa réouverture depuis la galerie, après une fermeture normale et après l’arrêt du processus.
- [ ] Vérifier que les amorces et fonds disponibles aident à commencer sans imposer d'étape obligatoire.
- [ ] Vérifier que la pastille d’enregistrement existante est comprise et que l’état « Enregistré » suit la confirmation d’écriture.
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
- [x] Voile léger hors sélection à contour net, limité à la feuille et visible pendant la transformation affine. [PR #35](https://github.com/Pilmil-Studio/esquisse/pull/35)
- [ ] Utiliser la couverture réelle du masque pour afficher le voile avec un contour progressif, puis le déformer avec le maillage. Branché le 28 décembre 2026 (voile dessiné par le moteur sur Android) ; à vérifier sur tablette.
- [ ] Vérifier lasso, baguette, inversion, ajouts et retraits, zones disjointes, petits contours et désélection sur des dessins clairs et sombres, avec zoom, rotation et miroir. Comparer les exports avec et sans sélection active et mesurer le coût du voile sur tablette.
- [ ] Vérifier les parcours de calque et traiter en priorité les opérations peu visibles ou manquantes : ajouter, renommer, dupliquer, réordonner, régler l'opacité, masquer, verrouiller, écrêter, vider et fusionner vers le bas. Vérifier le calque ciblé après chaque opération et l'annulation après modification. Garder les groupes et masques de fusion dans les évolutions avancées.
- [ ] Ajouter des contrôles directs sur chaque ligne de calque : pilule d'opacité glissable horizontalement avec aperçu en direct (un geste vaut une étape d'annulation), puce cliquable sur le mode de fusion, poignée explicite de réorganisation immédiate (sans attente d'appui long) et icône œil atténuée lorsqu'un dossier ou groupe parent est masqué.

**Vérification sur émulateur — 28 déc. 2026** (AVD API 35, formats forcés 393 × 851 dp et 851 × 393 dp). Lignes de calques : aperçu d'opacité en direct, mode de fusion depuis la puce, réorganisation immédiate par la poignée et œil atténué sous un groupe masqué fonctionnent. La case des contrôles directs reste ouverte : le moteur ne crée pas d'étape d'annulation pour les propriétés de calque (opacité, fusion, visibilité). Un doigt immobile plus de 500 ms sur la pilule déclenche le déplacement de la ligne. Mode téléphone : portrait, paysage, main droite et gauche, texte à 200 %. Restent ouverts : la feuille des calques en paysage (plafonnée à 55 %, une ligne n'y tient pas sans défiler), le recadrage de la toile après rotation, la tablette et un appareil réel.

### P3.2 — Découverte des fonctions de l’Atelier

- [x] Le lot intégré expose le miroir et le menu rapide depuis Outils, ajoute une astuce désactivable au premier usage, affiche le mode de fusion sur les lignes de calque et regroupe les aides au trait. Les glissers pour ouvrir les panneaux et parcourir l’historique sont disponibles. [PR #31](https://github.com/Pilmil-Studio/esquisse/pull/31)
- [ ] Observer si une personne qui découvre l’application retrouve ces commandes et comprend les glissers sans aide.
- [ ] Faire le point sur les [issues ouvertes](https://github.com/Pilmil-Studio/esquisse/issues) #6 à #12 après les essais. Consigner ce qui est validé et préciser les cas qui restent à corriger pour le cadre, le maillage, l’opacité, les poignées, le miroir, la découverte et les gestes. L’[issue #29](https://github.com/Pilmil-Studio/esquisse/issues/29) suit la suite des masques de fusion.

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

- [ ] Consolider le parcours du panneau Variantes existant. On retrouve le feuillet dans son carnet, puis son original et ses variantes dans le même panneau. Afficher la vignette, le nom, la variante ouverte et l'étape d'origine. Vérifier que le panneau reste facile à retrouver après réouverture depuis la galerie. État au 28 décembre 2026 : vignette, nom, variante ouverte, étape d’origine et coût disque sont affichés ; le parcours après réouverture depuis la galerie reste à essayer sur écran.
- [ ] Clarifier les deux points d'entrée : « Créer une variante ici » dans le panneau et « Créer une variante depuis cette étape » dans la frise. Permettre de nommer la version, de la renommer et de revenir à l'original. Expliquer les actions de comparaison et d'adoption déjà proposées, notamment leur effet sur le feuillet principal et sur les autres versions. État au 28 décembre 2026 : libellés distincts, nom demandé à la création, « Comparer » et l’adoption expliqués ; à vérifier sur écran.
- [x] Les variantes reprennent les réglages de papier. [PR #33](https://github.com/Pilmil-Studio/esquisse/pull/33)
- [x] Persister le dernier feuillet ou la variante active par carnet et revenir à l’original si la variante est supprimée. Rendre l’adoption récupérable après interruption. Vérifier l’indépendance du dessin, de la pile de calques, du papier et de l’annulation de chaque variante, puis mesurer le coût disque. Vérifié le 28 décembre 2026 : feuillet actif, repli vers l’original et adoption reprise après interruption (`ActiveSheetTest`), papier (`LibraryRepositoryTest`), dessin, calques et annulation (`VariantIndependenceTest`), coût disque affiché dans le panneau (`VariantDiskTest`).
- [ ] Comparaison côte à côte et transfert annulable d'un calque entre variantes (pixels et masque). *(30 déc. 2026 : livrés côté code et tests moteur/JVM sur `goal/esquisse-roadmap-concurrence` — aperçu du feuillet ouvert rendu sur le moteur actif et volets fermés sérialisés ; validation utilisateur et mesures sur SM-T510 restent ouvertes.)*

### Moyen terme — Grain du papier et gomme douce

- [x] Texture et intensité du grain réglables par feuillet, avec aperçu et remise au réglage par défaut.
- [ ] Selon les essais, évaluer la nécessité d’une échelle ou d’un contraste réglable.
- [ ] Expliquer la différence entre le grain du fond et le grain de la brosse. Valider la cohérence du papier entre la toile, le PNG et le PDF, ainsi que la conservation de l’alpha en PNG transparent. Trancher la représentation du papier en OpenRaster et vérifier qu’un changement de papier conserve les pixels des calques et les anciens réglages.
- [ ] Comparer la gomme standard à opacité réduite et la gomme mie de pain existante, qui combine faible opacité, bord doux et grain ancré à la toile. Tester l'allègement progressif par passages et par touches. Si la différence est peu perceptible, étudier un réglage de gomme douce en conservant la lecture des brosses enregistrées.

### Gomme de traits — Frise puis sélection sur la toile

La frise sait déjà retirer une opération passée puis rejouer les suivantes. Les calques restent raster et le journal conserve les commandes du dessin.

- [x] Mettre « Gomme de traits » à portée de main dans les outils de l’Atelier. Les tests natifs couvrent un geste annulé avant le trait ciblé et l’annulation du retrait. [PR #26](https://github.com/Pilmil-Studio/esquisse/pull/26)
- [ ] Mesurer temps de rejeu et mémoire sur tablette modeste avec des traits de peinture, des gommages, des remplissages et des transformations. Documenter les résultats possibles quand les opérations suivantes utilisent les pixels retirés.
- [x] Prototype de retrait directement sur la toile. Un toucher repère un trait récent du calque actif, avec aperçu et confirmation avant suppression annulable. La recherche est bornée aux 64 dernières étapes et s’arrête aux opérations raster ou aux traits qu’elle ne sait pas interpréter. [PR #38](https://github.com/Pilmil-Studio/esquisse/pull/38)
- [x] Tenir compte de la visibilité effective du calque, y compris celle de son dossier, du verrouillage et du contenu réellement visible. Construire un index borné par calque et par tuile, départager les traits superposés et exclure les imports raster. 28 décembre 2026 : 512 dernières étapes, calques écrêtés compris, calque à alpha verrouillé si la transparence ne change pas, verrou des dossiers (`StrokeEraserTest`, `StrokeEraserLockTest`).
- [x] Définir les cas de rejeu pris en charge après un gommage, un remplissage, une déformation ou un trait avec symétrie, sélection ou mélange humide, et refuser le reste avec un message. 28 décembre 2026 : [tableau des cas](specs/evolutions/22-gomme-de-traits.md), atténuation en plus du retrait et aperçu du résultat avant écriture (`StrokeEraserTest`) ; dialogue à vérifier sur écran.
- [ ] Mesurer le délai de l’aperçu de la gomme de traits en conditions réelles, sur tablette modeste.

---

## Phase 6 — Évolutions de l’Atelier

### Fonctions disponibles sur `main`

- [x] TSL, contraste et flou gaussien dans les propriétés du calque. La balance des couleurs et les courbes restent à planifier selon les retours sur ces réglages. [Spécification des réglages de couleur](specs/evolutions/02-reglages-couleur.md)
- [x] Distorsion à quatre coins, maillage avec aperçu en direct et outil Fluidité. [Intégration Atelier #31](https://github.com/Pilmil-Studio/esquisse/pull/31)
- [x] Guides de perspective à 1, 2 ou 3 points avec aimantation, grille isométrique, outil Texte et animation image par image avec pelure d’oignon. [Spécification](specs/evolutions/08-perspective-texte-animation.md)
- [x] Onze modes de fusion, dont Densité couleur −, Addition, Lumière douce, Teinte et Couleur. Les modes encore absents de la [spécification des calques](specs/evolutions/09-calques-complets.md) restent à prioriser selon les usages.
- [x] Sélection rectangulaire ou elliptique, baguette magique, contour progressif et poignées latérales de redimensionnement. [Intégration Atelier #31](https://github.com/Pilmil-Studio/esquisse/pull/31)
- [x] Dégradés linéaires et radiaux, trames et motifs. [Spécification](specs/evolutions/07-degrade-motif.md)
- [x] Menu rapide à six emplacements personnalisables et gestes associés configurables.
- [x] Éditeur de brosses personnelles, fichiers `.esqbrush` et pointes sèche, plate et carrée. [PR #28](https://github.com/Pilmil-Studio/esquisse/pull/28) · [PR #32](https://github.com/Pilmil-Studio/esquisse/pull/32)

### Ordre proposé pour les prochains chantiers

| Jalon | Prochaine livraison | Validation |
| --- | --- | --- |
| 0. Stabilisation | Relever la référence du trait sur tablette, vérifier les parcours tactiles et corriger la visibilité dans la gomme de traits. Le voile progressif et les essais de parcours peuvent avancer en parallèle. | Comparer au doigt la cadence, l’attaque du trait et le lissage sur toile vide puis chargée. Valider séparément les stylets réels et mesurer l’historique GPU avant activation générale. [Banc de fluidité](bancs/fluidite/README.md) · [Historique fluide](specs/evolutions/17-historique-fluide.md) |
| 1. Groupes de calques | Livrer les groupes imbriqués dans le format natif, la réorganisation annulable et la composition en direct. | Comparer le rendu pendant le trait, les vignettes et les exports, y compris l’écrêtage aux frontières des groupes. [Évolution 19](specs/evolutions/19-groupes-imbriques-et-masques.md) |
| 2. Masques de fusion | Peindre un masque 8 bits depuis le panneau des calques, y compris sur un groupe. | Vérifier le direct, les pixels sources, la duplication, la fusion, la transformation liée, l’annulation et la réouverture. [Issue #29](https://github.com/Pilmil-Studio/esquisse/issues/29) |
| 3. Formats d’échange | Préserver la hiérarchie des groupes en ORA et PSD et les masques éditables en PSD. En ORA, appliquer les masques à l’alpha des calques exportés. | Vérifier les allers-retours avec des fichiers fabriqués et comparer l’aspect dans un lecteur tiers. |
| 4. Brosses, couleur et retouche | Importer les pointes bitmap ABR, ajouter la dynamique de couleur et étendre le mélange humide pendant le trait. Livrer courbes, balance, carte de dégradé, puis calques de réglage et clonage. | Vérifier la parité entre direct et rejeu à graine fixée, la fidélité des réglages et le coût mémoire et tactile sur la SM-T510. [Brosses](specs/evolutions/04-brosses.md) · [Effets](specs/evolutions/15-effets.md) |
| 5. Précision, texte, animation et PDF | Ajouter l’aperçu des motifs raccordables, les opérations de toile et de sélection, le texte rééditable, la durée de maintien des images d’animation et l’import de PDF multipages en carnets annotables. | Vérifier la continuité des motifs aux bords, l’annulation des opérations de toile, la réédition du texte après réouverture, les durées à l’export et l’import de PDF page par page. [Toile](specs/evolutions/10-format-toile.md) · [Sélections](specs/evolutions/13-selections-avancees.md) · [Texte et animation](specs/evolutions/08-perspective-texte-animation.md) |

Pour chaque changement moteur, vérifier les anciens feuillets, l’annulation, la réouverture, le rejeu et la cohérence CPU/GLES. Pour les modifications sur le chemin du trait, mesurer aussi la latence et la mémoire sur SM-T510 en suivant les [bancs de fluidité](bancs/fluidite/README.md) et [de mémoire](bancs/memoire/README.md).

### Groupes de calques — Composition en direct

- [x] Dossiers de rangement avec visibilité par feuillet et création d’un calque composite ponctuel dont on peut choisir l’opacité et le mode de fusion. [PR #27](https://github.com/Pilmil-Studio/esquisse/pull/27) · [PR #36](https://github.com/Pilmil-Studio/esquisse/pull/36) · [PR #40](https://github.com/Pilmil-Studio/esquisse/pull/40)
- [x] Livrer les groupes imbriqués dès la première version dans le moteur, le format natif et le journal. Gérer les membres contigus, la conversion des dossiers, le déplacement et la dissolution en une étape annulable.
- [x] Composer les membres dans un tampon temporaire par tuile, puis appliquer l’opacité et le mode de fusion au rendu du groupe. Définir le mode *Transmettre* et les règles d’écrêtage aux frontières. Partager le calcul entre rendu actif, vignettes et exports. [Spécification des calques](specs/evolutions/09-calques-complets.md)
- [x] Conserver la hiérarchie à l’import et à l’export ORA et PSD après avoir stabilisé la composition.

### Masques de fusion — Lots de réalisation

- [x] Créer et remplacer un masque alpha depuis une sélection, retirer le masque, enregistrer l’opération dans le journal et l’appliquer au rendu et aux exports. [PR #34](https://github.com/Pilmil-Studio/esquisse/pull/34)
- [x] Afficher une vignette distincte et une cible d’édition du masque. Peindre pour masquer ou révéler, désactiver et réactiver avec annulation.
- [x] Fixer le comportement lors de la duplication, de la fusion et de la transformation d’un calque masqué. Maintenir l’aperçu correct pendant le trait, y compris avec opacité de groupe, modes de fusion et écrêtage.
- [x] Préserver le canal de masque à l’aller-retour PSD et documenter le rendu appliqué aux calques exportés en OpenRaster.
- [ ] Comparer CPU/GLES avec opacité et écrêtage. Mesurer la mémoire d’un document 4096 × 4096 avec masquage partiel et comparer la latence du trait et de l’édition du masque sur la SM-T510. [Issue #29](https://github.com/Pilmil-Studio/esquisse/issues/29)

### Mélange humide

- [x] Le prototype reprend du pigment encore humide au début d’un nouveau trait, dans la zone de départ et sur le même calque. L’effet décroît en trois secondes. [PR #37](https://github.com/Pilmil-Studio/esquisse/pull/37)
- [ ] Faire évoluer le mélange pendant le geste. Livré : réglage de brosse « Mélange évolutif », état par tuiles écrit dans le trait, concordance direct, annulation et rejeu testée hors ligne ([spec 22](specs/evolutions/22-melange-humide-evolutif.md), déc. 2026). Reste la vérification avec deux pigments et plusieurs délais sur la tablette témoin. [Spécification des brosses](specs/evolutions/04-brosses.md)

### Évolutions à arbitrer après le socle

- **Calques, couleur et retouche.** Aplatissement annulable du document et modes de fusion manquants. Prioriser courbes, balance des couleurs et carte de dégradé, puis évaluer un calque de réglage réversible. Clonage, flous de mouvement et radial, netteté, grain et demi-teintes réglables restent à arbitrer. [Calques](specs/evolutions/09-calques-complets.md) · [Effets](specs/evolutions/15-effets.md)
- **Toile, sélection et précision.** Recadrer, agrandir, rééchantillonner ou pivoter le document entier. Étendre ou contracter une sélection. Fiabiliser la règle et l’aimantation aux grilles, puis évaluer les formes éditables et l’aperçu de motifs raccordables en temps réel. [Format de toile](specs/evolutions/10-format-toile.md) · [Sélections avancées](specs/evolutions/13-selections-avancees.md) · [Aides au dessin](specs/evolutions/16-aide-au-dessin.md)
- **Carnet, animation et impression.** Étudier l’import et l’annotation de PDF multipages, la comparaison côte à côte et le transfert de calque entre variantes. Évaluer les durées par image et les images composées de plusieurs calques en animation. Évaluer des options Display P3 et 16 bits par canal selon les capacités mesurées de l’appareil. Les profils CMJN et ICC restent à étudier. Le portage sur iPad avec Metal est la cible directe de la phase 7. [Comparatif fonctionnel](specs/comparatif-dessin-hors-brosses.md) · [Évaluation du portage](docs/evaluation-portage.md)

### État au 20 déc. 2026 (version 1.3.0)

- Livré dans le moteur, le JNI et l'Atelier, vérifié par 459 tests moteur hôte (CI en cours) : réglages v2 (courbes, balance, carte de dégradé, flous directionnel et radial, netteté, grain, trame) et calques de réglage, clonage, aperçu raccordable, dilatation et contraction de sélection, rognage, redimensionnement, miroirs et rotations de toile, texte ré-éditable, dynamique de brosse (gigue de teinte, saturation, clarté, bruit de contour, double pointe, gamma de pression, pointes bitmap), mélange humide persistant, durée de maintien des images d'animation, papier OpenRaster.
- Reste ouvert, faute de matériel ou de testeurs : toutes les mesures sur tablette témoin, les essais utilisateurs, les essais Apple Pencil et TestFlight.
- Reste à développer : les quatre chantiers ci-dessous (séparation Carnet/Atelier, profil matériel exigeant, bibliothèque de brosses étendue, comparaison de teintes et remplissage au lasso) et la toile iOS des lots 2 et 3 (module `:shared` posé, non vérifié sur macOS).
- Stress des nouvelles fonctions : 3 séries de 500 opérations passent ; la série 36 d'un essai de 200 séries diverge de 3 niveaux sur un pixel après une réouverture brutale, cause non identifiée.

### État au 25 déc. 2026 — Évaluation « niveau pro » (1.3.1+)

Sur le périmètre fonctionnel d'illustration 2D hors ligne, le socle livré couvre l'essentiel d'une application avancée : moteur OpenGL ES par tuiles `256×256` sous budget mémoire (190,4 Mio PSS mesurés sur SM-T510), groupes imbriqués, masques 8 bits, modes de fusion W3C, calques de réglage et retouches (courbes, balance, carte de dégradé, TSL, flous, netteté, clonage multi-calques, Fluidité avec session et reconstruction, déformations), éditeur `.esqbrush` + pointes ABR + mélange humide persistant, perspective 1–3 points, texte ré-éditable avec polices locales `.ttf`/`.otf`, animation avec pelure d'oignon et timelapse MP4, import/export `.ora`/`.psd`/PDF multipage, frise d'historique non linéaire avec variantes, palette flottante ambidextre, thème sombre Studio sans Force Dark, 14 langues complètes et adaptation téléphone (`screenWidthDp < 600`).

Reste à valider pour atteindre le niveau pro en usage réel :

- [ ] **Validation terrain du trait et de l'ergonomie.** Mesurer la latence et la régularité du trait au doigt sur la tablette témoin (SM-T510), éprouver les stylets actifs (S-Pen, USI, EMR, Apple Pencil), dérouler TalkBack et mener les essais utilisateurs P1 à P4.
- [x] **Fiabilité sous contrainte.** Divergence de la série 36 résolue par l'unification et la persistance atomique de `wetTiles_` dans `state.bin`, `UndoEntry::canvasTextMetas`, le rejeu `executeLiquify` (`recordUndo = true`) et le registre des pointes bitmap transmis aux rejeux ; l'essai complet de **200 séries** (`100 000` opérations, `4 862` comparaisons, `1 202` checkpoints, `215` réouvertures propres, `195` arrêts brutaux, pic mémoire `72 Mo`) passe avec **0 divergence de pixel**. *(30 déc. 2026 : bug distinct de `redo` après `es_doc_checkpoint` suivi d'un arrêt brutal corrigé sans changer `state.bin` pour les étapes pixels/masque représentables — sans tronquer l'historique sur les étapes structurelles ; suite déterministe `BrutalReopenRegressionTest` ajoutée à la CI `ctest -E Stress100k`. La reprise brutale après `redo` d'une étape structurelle reste suivie à part.)*
- [ ] **Finition Atelier et portage iPad.** Le code Android (séparation Carnet/Atelier, profils matériels réactifs, familles de brosses, comparaison de teintes, lasso remplir/effacer, mode téléphone, 14 langues) et le socle iOS/Metal/KMP sont livrés sur la branche d'intégration ; restent la validation complète sur `macos-15` (Metal XCTests, compilation Swift/KMP) et les essais sur iPad réel.

### Séparation Carnet / Atelier et profils matériels

- [x] **Séparer plus nettement les espaces Carnet et Atelier.** Frontière pilotée par `WorkspaceFeature` et `WorkspaceTool` (outils filtrés par `availableIn(workspaceMode)`, entrée non bloquante « Nouvelle illustration (Atelier) » en galerie, préservation de la brosse et nettoyage de sélection/clonage/motif dans `onExitAtelier()`, divulgation progressive en 3 sections fermées par défaut dans `SettingsPopover` — issue #55).
- [x] **Adapter automatiquement le mode Atelier aux tablettes exigeantes.** Flux réactifs `DeviceProfile.resolvedClassFlow`, `sessionCapacityFlow`, `MemoryBudget.sessionBudgetFlow` et `SheetOps.capabilitiesFlow()` (branché au flux de budget dynamique), avec cache d'historique (8/24/64 Mio), calques conseillés (8/16/32/64 selon RAM 2–12 Go+) et toiles HD, exposés dans « Profil matériel » et « À propos ». La cadence demandée pendant le tracé reste la fréquence maximale de l'écran (tout plafonnement demandera une mesure `scripts/mesure-trait.sh`).
- [x] **Proposer une bibliothèque de brosses étendue en mode Atelier.** Jeu léger de 7 brosses en accès direct côté Carnet (8 autres essentielles repliées) et 16 brosses étendues (4 par famille : croquis/fusain, encrage, aquarelle/gouache, textures/tampons) côté Atelier hors classe modeste, avec préservation de l'ancien format `.esqbrush` v1 et import en lot.
- [x] **Compléter les gestes rapides de couleur et de remplissage.** Comparaison directe entre teinte précédente et teinte active (valeurs HEX à contraste garanti et retour haptique), mémoire rapide des 8 nuances récentes dans `ColorPopover`, et outils **Lasso Remplir / Lasso Effacer en un geste** avec aperçu translucide en direct, raccourcis clavier et menu rapide.
- [ ] **Variantes côte à côte, transfert annulable et avertissement pré-export PSD/ORA.** Comparateur `VariantSideBySideDialog` (volets synchronisés rendus sur le moteur actif pour le feuillet ouvert / rideau haptique / boutons zoom `-`/`+`), transfert autonome et annulable d'un calque entre variantes (pixels et masque, `VariantLayerTransfer` + `AtelierController.transferLayerFromVariant`), et audit pré-export `ExchangeExportAudit` / `ExchangeExportWarningDialog` signalant calques vectoriels, réglages, textes, liens, masques, groupes *Transmettre* et modes non natifs avant écriture. *(Livré côté code et tests ; validation terrain sur tablette réelle, détection étendue des instances liées / transformations non destructives / verrou alpha ORA, lecteurs PSD/ORA tiers et testeurs humains restent ouverts.)*

### Pistes produit, optimisation et communauté (post-1.3.1)

- [ ] **Mode téléphone Android dédié (`screenWidthDp < 600`).** Chrome visuel affiné (`32–36.dp`) avec cibles `48.dp`, barre basse au pouce en *Carnet* portrait, curseurs taille/opacité escamotables, panneaux *Atelier* en feuille basse (40–55 % de hauteur) et auto-masquage pendant le trait livrés côté code ; reste à valider en usage réel sur smartphone. Garder l'iPad avant l'iPhone en phase 7.
- [ ] **Import de brosses en lot et packs autonomes.** `OpenMultipleDocuments()` est livré côté code ; restent l'extraction multi-brosses complète des `.abr` complexes et un format `.esqpack` autonome (`.esqbrush` + pointes PNG embarquées).
- [ ] **Inspirations ciblées d'Infinite Painter.** Évaluer les formes géométriques ré-éditables par poignées après tracé et des guides spécialisés (rapporteur, guides courbes) ; l'aperçu de motif sans raccord par axe est déjà intégré.
- [x] **Authenticité et preuve de création humaine hors ligne.** (2026-12-26, PR [#97](https://github.com/Pilmil-Studio/esquisse/pull/97) et vérificateur web sans stockage sur le site Pilmil PR [#20](https://github.com/Pilmil-Studio/Pilmil-Studio.github.io/pull/20)). Spécification `specs/evolutions/20-authenticite-cryptographique.md` implémentée en option discrète (export, XMP et attestation matérielle désactivés par défaut, aucun bouton ajouté à la pilule Carnet) : chaînage SHA-256 (`state.bin` v8), cinématique agrégée hors chemin de tracé, alignement C2PA v2.2 / IPTC, empreintes perceptuelles `pHash`/`dHash` (`ESQ-SB1`), export PNG `esQp` et ORA, rejeu déterministe Niveau 2, CLI `esquisse-verify`, identité d'artiste à 2 niveaux hors ligne (Clé d'atelier P-256 dérivée de 12 mots BIP-39 en 9 langues MIT + fiche PDF A4 avec QR public seul + `.esqkey-backup` chiffré + sceau matériel `AndroidKeyStore`/`Secure Enclave` + révocation post-perte + nom d'artiste dans le QR `ESQKEY1|…`), vérificateur intégré en 14 langues et vérificateur web local sans stockage (`connect-src 'none'`). Restent à valider sur appareil réel (tablette 2 Go, TalkBack, iPad) ; ce dispositif n'a pas valeur de certification « garanti sans IA ».
- [ ] **Optimisations latence et fluidité (expérimentation A/B `mesure`).** En place (28 déc. 2026), désactivé par défaut, lignes de `diag.txt` : `lod_geste=1` (grain du papier omis à l'écran pendant le trait, rétabli au lever ; pixels du document identiques, testé) et `mipmaps_pointes=1` (mipmaps des pointes bitmap sur GLES ; change les pixels déposés, à ne pas activer sur un dessin à conserver). Atlas de pointes sans objet, vérifié le 28 déc. 2026 : `applyDynamics` (`GlesRenderBackend.cpp`) lie une seule texture de pointe par lot, celle de l'unique `bitmapTipId` du trait, et la double pointe est une forme calculée dans le shader ; il n'y a aucun changement de texture à économiser. Calibration guidée en 10 secondes livrée côté code ([spec](specs/evolutions/26-calibration-historique.md)). Restent la mesure de latence et de rendu sur SM-T510 et l'essai de la calibration au doigt et au stylet sur appareil.
- [x] **Élision des tuiles uniformes.** Déjà dans `TileStore` (état `Uniform`, 4 octets sans tampon), prouvé par `engine/tests/tiles/TileStoreTest.cpp` ; constaté le 28 déc. 2026.
- [ ] **Optimisations mémoire et stockage (expérimentation A/B `mesure`).** En place (28 déc. 2026), désactivé par défaut : `lz4_calques=1` compresse en LZ4, pendant le travail de fond, les tuiles des calques inactifs (sans perte, testé sur l'hôte). Restent la mesure de mémoire et de latence au changement de calque sur SM-T510, L'historique hybride a été évalué le 28 déc. 2026 ([spec](specs/evolutions/26-calibration-historique.md)) : journal et points de reprise existent ; seuls des instantanés de frise persistés manquent, non implémentés.
- [x] **Timelapse incrémental par tuiles sales.** Déjà dans `timelapseNext` ; images identiques à une recomposition complète (`ExperimentsTest.IncrementalTimelapseFramesMatchFullRecomposition`, 28 déc. 2026). Les opérations de calque, annulations et réglages recomposent toute la toile.
- [ ] **Fonctions différenciantes à coût réduit.** Étudier la comparaison en pelure d'oignon entre variantes ou étapes de frise.
- [ ] [Planche de variantes commentée](specs/evolutions/atelier-differenciation/SPEC.md) accessible depuis Frise → Variantes. Vérifier la réouverture, l’ordre et le PDF sur appareil.
- [ ] [Calques liés entre feuillets](specs/evolutions/atelier-avance/SPEC.md) depuis le panneau Calques. Pont natif vérifié sur émulateur ; restent le parcours tactile, la vignette de galerie après modification de la source et les mesures sur SM-T510.
- [ ] [Images d’animation liées](specs/evolutions/atelier-avance/SPEC.md) dans la frise d’animation. Vérifier la modification de la source, le détachement et la réouverture sur appareil.
- [ ] **Oracle CI de parité CPU / GLES / Metal.** Catalogue commun dans `engine/tests/parity/`, rendu CPU en référence, joué par GLES (étape dédiée de `ci.yml`) et par Metal (`ios.yml`), seuil par scène avec son motif. Divergences relevées le 28 déc. 2026, annoncées et plafonnées par le catalogue, à corriger :
  - calque actif en mode autre que Normal : affiché en Normal tant qu'il reste actif (`Engine::needsFinalMode` ignore son mode), alors que l'export applique le mode ; jusqu'à 141 niveaux sur GLES ;
  - mélange pigmentaire sur une frange presque transparente : la couleur du dessous pèse autant quel que soit son alpha, CPU et GPU donnent des teintes différentes ; jusqu'à 131 niveaux ;
  - Metal seulement : l'estompe ignore le motif raccordable (`stampDirect`), jusqu'à 119 niveaux au bord de la toile ;
  - masque humide : accumulation R16F sur GLES contre 16 bits entiers sur CPU, 17 niveaux après 500 tampons superposés ;
  - piles de calques à opacité partielle (11 niveaux) et gigue de couleur en pigment (7 niveaux) : cumul d'arrondis sur 8 bits.

### Pistes d'innovation (Atelier & moteur)

Une case n'est cochée que si la fonction est utilisable dans l'appli. Les modules de `engine/src/innovations/` et `shared/.../innovations/` sont testés seuls ; seules la gomme d'intersection et l'aide à l'ombrage écrivent dans le journal (28 décembre 2026), aucune ne change `state.bin`.

- [x] **1. Mélange pigmentaire spectral (Kubelka-Munk 4 bandes).** Modèle corrigé (une couleur mêlée à elle-même ne change plus) et proposé par brosse (« Mélange pigmentaire »), à la fusion, en CPU, GLES et Metal. La latence reste à mesurer sur tablette (déc. 2026).
- [ ] **2. Journal vivant et historique non linéaire.** Recolorer ou retailler un trait passé depuis la frise crée une variante rejouée ([spec 24](specs/evolutions/24-retoucher-un-trait.md)) ; le retrait relève de la gomme de traits. Essai sur tablette à faire ; restent le changement d'outil et les références de branches.
- [ ] **3. Timelapse à cadrage fixe et *process-book*.** Process-book en PDF (étapes clés rejouées et palette) livré dans le panneau Atelier ; l'export de timelapse ne se sert pas encore de `WorkshopCamera::planFixedFrame`.
- [x] **4. Guides inférés du geste.** (2026-12-28) Deux fuyantes tracées en surimpression (hors document) règlent un point de fuite des guides de perspective, depuis Atelier → Toile. L'inférence d'ellipse, fausse pour une ellipse inclinée et non utilisée, a été retirée. Essai au doigt et au stylet sur tablette à faire.
- [x] **5. Papier actif et gomme mie-de-pain.** La gomme mie de pain applique à la fusion la courbe de `ActivePaper::kneadedErase` (rendue continue) sur le grain de la feuille, ancré à la toile : les sommets partent d’abord, les creux quand on appuie. Aucun second grain ; `ActivePaper::grainHeight` et `capillaryBleed` ne sont pas utilisés. Anciens dessins inchangés. Essai sur tablette à faire (déc. 2026).
- [x] **6. Rétroviseur d'atelier.** Noir et blanc, miroir, négatif, tiers et nombre d'or calés sur la feuille dans le panneau Atelier. Le document et les exports ne changent pas.
- [x] **7. Menu radial.** Huit actions placées chacune dans la direction du geste qui la choisit, avec un appui comme équivalent (`BlindRadialOverlay`, panneau Atelier). Essai au doigt sur tablette à faire.
- [x] **8. Palette de la toile et harmonies.** Couleurs dominantes de la toile suivies d'une harmonie Zorn, triade, complémentaire ou analogue (`InnovationsController`).
- [x] **9. Remplissage « sous le trait » tolérant les brèches.** La tolérance aux brèches existait (`gap_px`) et couvrait le liseré seulement quand elle était non nulle. Le choix « Sous le trait » glisse le remplissage de 2 px derrière le bord lissé du trait, sans le repeindre (`es_set_fill_under`, `FILL` v5). `GapTolerantFloodFill` (`:shared`) reste inutilisé (déc. 2026).
- [x] **10. Brosses à accumulation sèche et grattage.** Réglage de brosse « Accumulation sèche » : le dépôt suit le temps passé sur place (`DryAccumulation::dwellFactor`) et le grain de la feuille ; les passages s’accumulent. Le grattage n’est pas ajouté : la gomme à grain en tient lieu. Essai sur tablette à faire (déc. 2026).
- [ ] **11. Planches de bande dessinée et pré-contrôle d'impression.** Planche calée sur la feuille (cases numérotées dans le sens de lecture, occidental ou manga, fond perdu et gouttière en millimètres), enregistrée avec le feuillet ; reste la simulation papier.
- [x] **12. Relief d'empâtement 2,5D.** Bascule « Relief » par calque de pixels (désactivée par défaut) : chaque trait de brosse dépose de l’épaisseur au lever, la gomme en retire, éclairage fixe cuit dans les exports ([spec](specs/evolutions/25-empatement.md), `es_layer_set_relief`, `LAYER_OP` 27, `state.bin` 16). Restent l’essai sur tablette (coût au lever, mémoire), la bascule sur iPad et le suivi de la hauteur par les transformations (déc. 2026).
- [ ] **13. Atelier à deux hors ligne.** « Fusionner copie » reprend d'une archive `.esqj` ce que l'autre copie a changé, en calques ajoutés ([spec 23](specs/evolutions/23-atelier-a-deux.md)). Essai sur tablette avec deux appareils à faire.
- [x] **14. Séances de croquis chronométrés.** Minuteur, une pose par image de la planche (cinq poses avec une seule image ou aucune) et planche contact des références en fin de séance (28 décembre 2026).
  - [ ] Essai d'une séance sur appareil.
- [x] **15. Symétrie organique.** Curseur dans le panneau des guides : les branches reflétées varient en largeur et en dépôt (`OrganicSymmetry`, graine du trait, identique en direct, en prédiction et au rejeu) ; la branche sous le doigt ne change pas. Sans effet sur un calque vectoriel (déc. 2026).
- [ ] **16. Vignette de lisibilité en direct.** Vignette codée, désactivée par défaut : calculée par tranches après la levée du trait, différée tant que le GPU a des relectures en attente, abandonnée dès qu’on redessine. Restent à mesurer son effet sur le trait suivant et sa durée sur tablette.
- [x] **17. Gomme d'intersection d'encrage.** Sur calque vectoriel : un appui efface la portion comprise entre les deux intersections voisines, courbes de Bézier découpées, annulable et rejouée. Essai au doigt sur tablette à faire.
- [x] **18. Mode mosaïque plein écran.** Avec l'aperçu de motif raccordable, la feuille est répétée à l'écran (3 × 3 en X+Y, 3 × 1 en X, 1 × 3 en Y). Fluidité à mesurer sur tablette.
- [x] **19. Règles parallèles et lignes de vitesse.** (2026-12-28) Deux guides aimantés de plus dans Atelier → Toile, branchés sur `RulerConstraints` : chaque trait suit sa parallèle, ou le rayon depuis un foyer déplaçable. Essai sur tablette à faire.
- [x] **20. Aide à l'ombrage par direction de lumière.** Cadran de lumière et portée dans le panneau Atelier ; l'ombre portée de l'encrage est calculée tuile par tuile sur un nouveau calque en mode produit. Essai sur l'appareil à 2 Go à faire.
- [x] **21. Finition de pointe à la levée.** Réglage de brosse « Pointe à la levée » : `LiftOffTaper` effile ce qui a été tracé dans les 80 dernières ms (6 rayons au plus) quand le trait est levé en mouvement ; journalisé (`STROKE_BEGIN` v11). Essai au doigt sur tablette à faire (déc. 2026).
- [x] **22. Mini-planche multi-références.** Jusqu'à six images par feuillet dans la fenêtre de référence, affichées une par une ou en grille ; incluses dans la sauvegarde de carnet (28 décembre 2026).
  - [ ] Essai du choix d'images, de la grille et de la reprise d'un ancien feuillet sur appareil.

---

## Phase 7 — Portage iOS (KMP + Compose Multiplatform)

La première cible est l’iPad avec Apple Pencil. Partager la logique et l’interface via Kotlin Multiplatform et Compose Multiplatform, avec le moteur C++17 et Metal pour la toile. Les documents Android et iPad doivent circuler hors ligne. Valider le parcours sur iPad avant d’étendre la distribution à l’iPhone.

**Validation CI — 26 déc. 2026.** Le contrôle macOS de la [PR #92](https://github.com/Pilmil-Studio/esquisse/pull/92) passe sur `9afc459` pour Metal, le XCFramework, le module partagé et le simulateur iPad. Restent les essais sur iPad avec Apple Pencil, l’ouverture des mêmes feuillets sur les deux plateformes, la récupération après interruption, les exports et la diffusion TestFlight sur demande. [Résultat CI iOS](https://github.com/Pilmil-Studio/esquisse/actions/runs/51750513368/job/160690343765)

**Écrans iPad — 28 déc. 2026.** La [PR #119](https://github.com/Pilmil-Studio/esquisse/pull/119) ajoute en SwiftUI, sur l’API C : carnets multiples, pipette, remplissage, sélection et transformation, symétrie, réglages de brosse, masques et groupes, texte rééditable, variantes, réglages de la feuille, coffre `.pilmil` et chaînes fr/en. Restent le vectoriel, l’animation, la preuve, les réglages de couleur, l’image de référence, la comparaison de variantes, et les essais sur iPad.

- [ ] **Lot 1 — Backend Metal et XCFramework.** Compiler le socle sur macOS et vérifier la parité avec le CPU pour les modes de fusion, les groupes, les masques, la sélection et le mélange pigmentaire. Vérifier la relecture asynchrone et le coût des tampons par tuile.
- [ ] **Lot 2 — Module partagé et interopérabilité C.** Extraire d’abord la logique pure vers `:shared`, puis partager les écrans. Relier le moteur via `cinterop` et brancher le stockage, le sélecteur de fichiers, PDFKit et l’export vidéo sur iPadOS. Vérifier l’ouverture des mêmes feuillets sur les deux plateformes.
- [ ] **Lot 3 — Toile Metal et Apple Pencil.** Intégrer la toile via `UIKitView`, transmettre les échantillons coalescés, la pression, l’inclinaison et l’azimut. Vérifier sur iPad le rejet de paume, le tracé prédit, la cadence jusqu’à 120 Hz sur matériel compatible et les gestes pris en charge par le stylet.
- [ ] **Lot 4 — CI macOS et TestFlight.** Valider la chaîne XcodeGen et la CI sur `macos-15`, puis tester l’ouverture, le dessin, la récupération après interruption et les exports sur un iPad. La diffusion TestFlight se déclenche sur demande.

Le plafond de 200 Mio PSS reste un critère d’acceptation sur l’appareil témoin Android de 2 Go de RAM. Les options de capacité ou de qualité supérieure se débloquent selon le budget et les fonctions mesurés sur chaque profil. Le Carnet garde un réglage sRGB 8 bits par défaut. Mesurer la mémoire et la latence avec la même toile et les mêmes gestes avant et après chaque évolution du tracé.
---

## Priorités transversales — Illustration avancée et mémoire

Le Carnet vise le plafond de 200 Mio PSS déjà défini pour la tablette témoin de 2 Go. Sur les appareils plus capables, l’Atelier augmente les budgets de cache, de calques, de résolution et d’aperçu en fonction de mesures. Comparer les mêmes documents et gestes sur les deux profils. Relever le pic PSS, la latence du trait, les images manquées et les temps de reprise et d’export. Avant une opération lourde, afficher le coût ou la limite utile et préserver le document si l’opération échoue. [Limites de toile de Procreate](https://help.procreate.com/articles/dabqrn-maximum-canvas-size) · [Mémoire et stockage dans Krita](https://docs.krita.org/en/reference_manual/preferences/performance_settings.html)

- [ ] **Trait au doigt et au stylet.** Calibrer la stabilisation selon la cadence tactile et la vitesse. Comparer la première pointe, les diagonales lentes et les angles avant/après sur SM-T510, puis valider pression, inclinaison et rejet de paume sur les appareils listés aux phases 2 et 7.
- [ ] **Variantes de projet.** À partir de la frise existante, ouvrir deux versions côte à côte ou en superposition, puis transférer un calque avec annulation. Réutiliser les données communes quand c’est possible et mesurer le coût disque et mémoire des comparaisons. Ce lot suit la consolidation du panneau Variantes.
- [ ] **Gomme de traits sur la toile.** Prévisualiser le retrait ou l’atténuation d’un geste sur le calque ciblé, puis permettre l’annulation. Valider d’abord les traits indépendants et documenter les cas où un remplissage, un mélange ou une transformation dépend du trait retiré. Mesurer le coût du rejeu sur tablette modeste.
- [ ] **Atelier continu et édition réversible.** Conserver cadrage, zoom, outil, couleur et calque ciblé entre Carnet et Atelier. Donner un accès direct à l’opacité, à la fusion et au réordonnancement sur les lignes de calque. Valider groupes, masques, écrêtage et réglages réversibles sur une illustration à plusieurs calques. [Calques et masques dans Krita](https://docs.krita.org/en/user_manual/layers_and_masks.html) · [Parcours avancés de Clip Studio Paint](https://www.clipstudio.net/en/function_ex/)
- [ ] **Projet portable, récupérable et multiformat.** Tester le même feuillet sur Android et iPad, y compris après interruption. Vérifier les allers-retours PSD et OpenRaster sur des fichiers de référence et annoncer avant export les groupes, masques, modes ou éléments qui seront aplatis ou perdus. Vérifier séparément la transparence PNG, la pagination PDF et la fidélité des exports en flux. Suivre le SVG hybride comme évolution distincte et mesurer le coût des ressources incorporées.

### Pistes à valider avec des utilisateurs

- [ ] **Formats de toile et adaptation à l’écran.** Compléter les préréglages portrait écran, carré, A4 et les dimensions personnalisées avec des profils téléphone et tablette en portrait et paysage, ainsi qu’A5, A4, A3 et affiche. Pour l’impression, choisir les dimensions en mm et la résolution, afficher la taille en pixels et la capacité estimée avant création, puis vérifier les dimensions physiques du PDF. Pour l’écran, choisir un ratio et une taille en pixels. Tester le même feuillet sur téléphone et tablette, en portrait et paysage, avec conservation du cadrage et accès aux outils. Valider le budget mémoire et l’export en flux des grandes affiches sur les profils compatibles.

- **Reprise de projet.** Prototyper un historique des brosses et couleurs propre au feuillet et un panneau de références locales avec pipette. Tester la reprise d’une illustration après plusieurs jours. [Demandes Krita Artists](https://krita-artists.org/t/brush-colour-history-that-saves-to-the-kra-file/117009) · [Demandes Procreate](https://www.reddit.com/r/ProCreate/comments/1ddd402) · [Références dans Infinite Painter](https://docs.infinitestudio.art/painter/projects/?lang=en)
- **Encrage hybride.** Évaluer des formes et traits rééditables par poignées, avec remplissage guidé par le calque d’encrage. Vérifier sur un dessin complet que les corrections et l’export SVG préservent les formes prises en charge à un coût mémoire borné. [Calques vectoriels dans Clip Studio Paint](https://www.clipstudio.net/en/design/features-resources/) · [Demandes Procreate](https://www.reddit.com/r/ProCreate/comments/1lds1dm)

### Ordre de réalisation et critères de suivi

1. **Formats écran et impression.** Valider la [spec de toile](specs/evolutions/10-format-toile.md#c-formats-écran-et-impression--proposition-à-valider), puis livrer les préréglages, la persistance et le PDF. Vérifier sur émulateur téléphone et tablette, puis sur appareils réels.
2. **Trait et Atelier.** Mesurer le trait au doigt et au stylet avant de changer le moteur. En parallèle, vérifier que les groupes imbriqués, masques, écrêtages et réglages restent faciles à trouver, réversibles par annulation et prévisibles à l’export. Tester la continuité du dessin entre Carnet et Atelier. [Krita](https://docs.krita.org/en/user_manual/layers_and_masks.html) · [Infinite Painter](https://play.google.com/store/apps/details?id=com.brakefield.painter) · [Communauté Procreate](https://www.reddit.com/r/ProCreate/comments/1lds1dm)
3. **Reprise et variantes.** Retrouver par feuillet les brosses, couleurs et références locales après fermeture. Vérifier que les versions sont simples à créer, comparer et rouvrir, puis prototyper le transfert de calque et la gomme de gestes avec aperçu et annulation.
4. **Encrage hybride.** Prototyper sur une même planche la correction de traits par poignées, le remplissage depuis le calque de référence, la peinture raster et la réouverture du SVG compatible. Mesurer l’impact sur le trait et la mémoire avant d’étendre le périmètre.
5. **Projet portable et bureau.** Vérifier d’abord le transfert Android ↔ iPad et la récupération après interruption. Étudier ensuite une application de bureau hors ligne qui ouvre le même projet. Commencer par un prototype d’ouverture, de sauvegarde et de saisie avec pression, puis choisir l’OS pilote selon la disponibilité du matériel et le résultat de l’étude. [Évaluation du portage](docs/evaluation-portage.md)

## Hors périmètre assumé *(ce qu'on ne fait pas)*
- **Peinture 3D (`.obj` / `.usdz`) et galerie AR** : hors cible pour une appli de dessin 2D légère sur matériel modeste (2 Go de RAM).
- **Effets lourds décoratifs** (aberration chromatique, *bloom*, *glitch*) : hors cible ; on privilégie un jeu de brosses essentielles en mode *Carnet* et une bibliothèque étendue optionnelle en mode *Atelier* selon le matériel.
- **Import du format propriétaire `.brushset` (Procreate)** : format fermé ; on privilégie des réglages ouverts et l'import de grains/tampons PNG.
- **Fonctions cloud, comptes ou partage réseau intégré** : contraire au principe 100 % hors-ligne sans permission `INTERNET`.
