# Feuille de route — Esquisse

Objectif : valider d'abord la **fluidité du trait sur matériel modeste** avant d'empiler des fonctionnalités.

*État au 30 nov. 2026 (version 0.1) : une case n'est cochée que si la fonction est réellement utilisable dans l'appli et couverte par du code ou des tests. « Partiel » signale une fonction branchée mais pas encore validée sur appareil ou sur tout le parcours.*

---

## Phase 0 — Cadrage & maquettes UX
- [ ] Valider les gabarits d'interface (10" paysage et portrait, option droitier/gaucher) *(partiel : disposition droitier/gaucher et curseurs latéraux en place ; pas de validation sur maquettes multi-formats)*
- [x] Définir les écrans du parcours d'onboarding (voir `specs/ux-onboarding.md`)
- [ ] Choisir le socle de rendu : moteur custom OpenGL ES par tuiles (`256×256`) + `GLFrontBufferedRenderer` vs prototype `androidx.ink` — *décidé sur le papier (moteur maison, voir `docs/architecture.md`)*
- [x] Initialiser le squelette Android / KMP avec `pilmil-core` (zéro permission `INTERNET`)

## Phase 1 — Noyau graphique « Trait pur » *(Vertical Slice)*
- [x] Canevas par tuiles `256×256` RGBA8888 (allocation paresseuse des tuiles non vides)
- [x] Rendu basse latence (front-buffer pendant `ACTION_MOVE`, validation au `ACTION_UP`)
- [x] Navigation fluide à 2 doigts : zoom, pan et rotation libre de la toile
- [x] 1 brosse ronde douce paramétrable (taille, opacité) + gomme
- [x] Historique Annuler / Rétablir par deltas de tuiles compressés (LZ4), gestes tap 2/3 doigts
- [x] Pool de tuiles en mémoire native et budget calculé sur la mémoire disponible (aucune allocation pendant un tracé)
- [x] Journal d'écriture continu + sauvegarde atomique + libération des ressources GL à `onStop` (test : tuer l'appli en plein dessin avec `adb shell am kill`, rien ne doit être perdu sauf le trait en cours)
- [ ] Banc de test sur matériel modeste réel (2 Go RAM, `armeabi-v7a`, Android 11) *(partiel : latence, début de trait, mémoire et arrêt brutal relevés à la main sur SM-T510 ; pas de banc de mesure reproductible)*
- [ ] Scénario mémoire scripté sur `SM-T510` (calques, centaines de traits, import photo, export) avec relevé `dumpsys meminfo` : comparer au budget de `docs/conception.md` (section 8, cible 200 Mo PSS)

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
- [ ] Import / Export **OpenRaster (`.ora`)** complet (`stack.xml`, calques PNG, miniature) + **Import PSD** (calques, opacité, modes de fusion, pour reprendre un dessin exporté en `.psd` depuis une autre application)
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

### Long terme — Étudier le retrait d'un trait

L'annulation courante remonte les opérations dans l'ordre. Le journal conserve les commandes et les échantillons filtrés des traits, tandis que les calques sont raster. Retirer un trait ancien tout en gardant les suivants demande donc une opération distincte.

- [ ] Prototyper « Retirer ce trait » dans une variante jetable, depuis une étape de la frise. Commencer par un trait de peinture simple et rejouer les commandes après un point de reprise en omettant ce trait. Vérifier les traits suivants, l'annulation du retrait et l'intégrité de l'original.
- [ ] Mesurer temps de rejeu et mémoire sur tablette modeste, puis étudier les outils qui dépendent des pixels déjà posés : gomme, remplissage, estompe, mélange, sélections et transformations. Définir lesquels sont compatibles et comment expliquer les effets en cascade.
- [ ] Évaluer une gomme par traits seulement après ce prototype. Prévisualiser le trait visé parmi les traits superposés et le retirer en une opération annulable. Définir le comportement avec les calques verrouillés, les dessins importés et les zones dépourvues de commandes de traits. Reporter l'édition de chaque trait comme objet et la fusion de variantes à une étude ultérieure.

---

## Phase 6 — Évolutions atelier *(écarts retenus face à Procreate)*
- [ ] Réglages de couleur et flous : TSL (teinte / saturation / luminosité), balance des couleurs, courbes et flou gaussien (`specs/evolutions/02-reglages-couleur.md`)
- [ ] Déformation avancée : distorsion libre (4 coins), déformation par grille (*Warp*) et outil Fluidité (*Liquify*)
- [ ] Guides de perspective (1, 2, 3 points de fuite + isométrique) avec tracé assisté / magnétisme (`specs/evolutions/08-perspective-texte-animation.md`)
- [ ] Gestion avancée des calques : groupes/dossiers et masques de fusion non destructifs
- [ ] Modes de fusion complémentaires : *Color Dodge* (Densité couleur -), *Add* (Addition), *Soft Light* (Lumière tamisée) et Teinte/Couleur
- [ ] Sélections complémentaires : rectangle / ellipse, sélection automatique (baguette magique) et contour progressif (*Feather*)
- [ ] Outil dégradé (linéaire / radial) et trames / motifs (`specs/evolutions/07-degrade-motif.md`)
- [ ] Export `.psd` avec calques (`specs/evolutions/06-export-psd.md`) et outil Texte (`specs/evolutions/08-perspective-texte-animation.md`)
- [ ] Menu rapide personnalisable (*QuickMenu* sur geste ou appui configurable pour les actions favorites)

---

## Hors périmètre assumé *(ce qu'on ne fait pas)*
- **Peinture 3D (`.obj` / `.usdz`) et galerie AR** : hors cible pour une appli de dessin 2D légère sur matériel modeste (2 Go de RAM).
- **Effets lourds décoratifs** (aberration chromatique, *bloom*, *glitch*) et **bibliothèque de 200+ brosses préinstallées** : on privilégie un jeu de brosses essentielles et l'éditeur local/importable.
- **Import du format propriétaire `.brushset` (Procreate)** : format fermé ; on privilégie des réglages ouverts et l'import de grains/tampons PNG.
- **Fonctions cloud, comptes ou partage réseau intégré** : contraire au principe 100 % hors-ligne sans permission `INTERNET`.

---

## Phase 6 — Attentes récurrentes des utilisateurs exigeants *(suivi produit)*

Points fréquemment remontés sur les applications de dessin sur tablette (hors éléments déjà traités en Phases 1 à 5 : journalisation continue, budget mémoire, rejet de paume, stabilisation au doigt, gestes d'annulation et transformations simples).

- [ ] **Brosses étendues & créateur intégré** *(partiel : 9 nouvelles brosses — fusain, encre au pinceau, gouache, aérographe, G-Pen, porte-mine HB, plume biseautée, gomme mie de pain, écriture — architecture de composition Tip × Texture × Dynamique ; éditeur non finalisé)*
- [ ] **Embout de brosse non circulaire & peinture humide (Phase 2 brosses)** : masque d'embout texturé (pinceau plat à poils, pastel carré, brosse sèche) et mélange humide persistant (huile/aquarelle avec diffusion pigmentaire autour du trait).
- [ ] **Outils de construction avancés** : guides de perspective (1, 2 et 3 points), outil texte et animation image par image (*onion skin*, voir `specs/evolutions/08-perspective-texte-animation.md`).
- [ ] **Export `.psd` complet** : écriture de fichiers `.psd` avec calques préservés en plus de l'import déjà en place (voir `specs/evolutions/06-export-psd.md`).
- [ ] **Ergonomie sur écran 10–11" & gestes** : garder l'interface peu encombrante (masquage de l'interface, raccourcis 2/3 doigts fiables) et éviter tout flou lors des transformations répétées.
- [ ] **Validation sur stylet actif** : vérifier pression, inclinaison, bouton latéral et gomme arrière sur un appareil équipé d'un stylet actif (la `SM-T510` témoin n'en a pas).

