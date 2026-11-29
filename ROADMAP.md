# Feuille de route — Esquisse

Objectif : valider d'abord la **fluidité du trait sur matériel modeste** avant d'empiler des fonctionnalités.

*État au 29 nov. 2026 (version 0.1) : une case n'est cochée que si la fonction est réellement utilisable dans l'appli et couverte par du code ou des tests. « Partiel » signale en général une fonction faite et testée dans le moteur (`engine/`) mais pas encore branchée à l'interface.*

---

## Phase 0 — Cadrage & maquettes UX
- [ ] Valider les gabarits d'interface (10" paysage et portrait, option droitier/gaucher) *(partiel : disposition droitier/gaucher et curseurs latéraux en place ; pas de validation sur maquettes ni de gabarit 10" distinct)*
- [x] Définir les écrans du parcours d'onboarding (voir `specs/ux-onboarding.md`)
- [ ] Choisir le socle de rendu : moteur custom OpenGL ES par tuiles (`256×256`) + `GLFrontBufferedRenderer` vs prototype `androidx.ink` — *décidé sur le papier (moteur maison, voir `docs/architecture.md` §1), à confirmer par les critères de §10* *(partiel : moteur maison GLES 3.0 par tuiles et `GLFrontBufferedRenderer` en place, latences relevées sur SM-T510 ; les critères de `docs/architecture.md` §10 ne sont pas tous mesurés, pas de prototype `androidx.ink` comparé)*
- [x] Initialiser le squelette Android / KMP avec `pilmil-core` (zéro permission `INTERNET`)

## Phase 1 — Noyau graphique « Trait pur » *(Vertical Slice)*
- [x] Canevas par tuiles `256×256` RGBA8888 (allocation paresseuse des tuiles non vides)
- [x] Rendu basse latence (front-buffer pendant `ACTION_MOVE`, validation au `ACTION_UP`)
- [x] Navigation fluide à 2 doigts : zoom, pan et rotation libre de la toile
- [x] 1 brosse ronde douce paramétrable (taille, opacité) + gomme
- [x] Historique Annuler / Rétablir par deltas de tuiles compressés (LZ4), gestes tap 2/3 doigts
- [x] Pool de tuiles en mémoire native et budget calculé sur la mémoire disponible (aucune allocation pendant un tracé)
- [ ] Journal d'écriture continu + sauvegarde atomique + libération des ressources GL à `onStop` (test : tuer l'appli en plein dessin avec `adb shell am kill`, rien ne doit être perdu sauf le trait en cours) *(partiel : journal, sauvegarde atomique et récupération testés sur PC, dont 20 arrêts brutaux simulés ; le test `adb shell am kill` sur appareil n'est pas fait)*
- [ ] Banc de test sur matériel modeste réel (2 Go RAM, `armeabi-v7a`, Android 11) *(partiel : latence et début de trait relevés sur SM-T510 ; pas de banc de fluidité, de mémoire ni d'arrêt brutal sur appareil)*
- [ ] Scénario mémoire scripté sur `SM-T510` (calques, centaines de traits, import photo, export) avec relevé `dumpsys meminfo` : comparer au budget de `docs/conception.md` (section 8, cible 200 Mo de PSS) et le corriger avec les valeurs mesurées ; à rejouer avant chaque version *(non fait : aucun script ni relevé `dumpsys meminfo`)*

## Phase 2 — Confort tactile, stylet actif & adaptation sans capteur
- [x] Interpolation Catmull-Rom / Bézier à partir de `MotionEvent.getHistoricalX/Y`
- [ ] Stabilisation adaptative *1€ Filter* avec préservation automatique des sommets + mode optionnel « corde tirée » (*string-pull*) *(partiel : filtre 1€ et préservation des sommets en service ; la corde tirée existe dans le moteur (`es_set_input_options`) mais n'est pas branchée à l'interface)*
- [ ] Support natif pression et inclinaison (`getPressure()` normalisé via `MotionRange`, `AXIS_TILT`, `AXIS_ORIENTATION`) avec courbe globale réglable, boutons stylet (`BUTTON_STYLUS_PRIMARY`), `TOOL_TYPE_ERASER` et mode « Stylet uniquement pour tracer » *(partiel : pression, inclinaison, gomme arrière, bouton stylet et mode « stylet uniquement » en service ; pas de courbe de pression réglable dans l'interface)*
- [ ] Adaptation automatique sans stylet actif : pression simulée (vitesse + effilement + `getTouchMajor()` + dépôt au temps de pause), modulation bimanuelle et orientation/inclinaison simulée (azimut lissé + mode ombrage) *(partiel : pression simulée par la vitesse, `getTouchMajor()` et dépôt à l'arrêt limité en service ; ni modulation bimanuelle, ni orientation/inclinaison simulée, ni mode ombrage)*
- [x] Rejet de paume logiciel et verrouillage geste 2 doigts (éviter les traits parasites au zoom)
- [ ] Pipette couleur par appui long avec loupe décalée au-dessus du doigt *(partiel : `es_pick_color` et `es_read_composite_patch` dans le moteur, testés ; pas d'appui long ni de loupe dans l'interface)*

## Phase 3 — Mode *Carnet*, Onboarding & Anti-page blanche
- [x] Onboarding interactif de première ouverture (choix main/outil + mini bac à sable des gestes)
- [x] Bibliothèque visuelle de carnets et feuillets (sauvegarde locale automatique)
- [ ] Fonds papier teintés, textures légères et grilles discrètes (points, carreaux, isométrique, tiers) par défaut (éviter le `#FFFFFF` brut) *(partiel : teinte et grille se choisissent à la création du feuillet et sont enregistrées ; le moteur les rend (`es_set_present_options`, testé) mais la toile de l'appli ne les applique pas encore)*
- [ ] Set de brosses essentielles : crayon graphite, feutre fin, pinceau doux, aquarelle/lavis simple, estompe *(partiel : les sept brosses sont dans le menu et le moteur sait les dessiner (testé sur PC) ; l'appli ne branche que les quatre brosses v1 : feutre → plume, pinceau doux, aquarelle et estompe → pinceau)*
- [ ] Mélange de pigments réaliste en fragment shader (LUT spectrale légère) + gammes chromatiques guidées *(partiel : mélange pigmentaire (Kubelka-Munk approché par canal, sans LUT spectrale) dans le rendu CPU et GLES, testé ; non branché dans l'appli ; les harmonies de couleurs sont dans l'interface)*
- [x] Bouton optionnel « Échauffement / Amorces » hors-ligne et mode « Croquis libre / Sans gomme » (2–5 min) contre le perfectionnisme

## Phase 4 — Mode *Atelier* & Formats ouverts
- [ ] Gestion des calques : ajout, réorganisation, opacité, visibilité, verrouillage alpha *(partiel : calques, opacité, visibilité, verrou alpha et réorganisation dans le moteur, testés ; aucune interface de calques)*
- [ ] Modes de fusion essentiels (Normal, Produit, Superposition, Éclaircir, Incrustation) *(partiel : six modes dans le moteur, identiques entre rendus CPU et GLES, testés ; aucun sélecteur dans l'interface)*
- [ ] Masques d'écrêtage (*clipping masks*) *(partiel : écrêtage dans le moteur, testé ; pas d'interface)*
- [ ] Symétrie axiale / radiale, règle droite / ellipse simple, miroir horizontal instantané (*Flip Canvas*) et aperçu niveaux de gris *(partiel : symétrie verticale, horizontale, double et radiale (`es_set_symmetry`), redressement ligne/arc/ellipse au maintien (`QuickShape`) et aperçu en niveaux de gris (`es_set_present_options`) testés dans le moteur ; pas de règle/ellipse interactive, de miroir horizontal ni d'interface)*
- [ ] Remplissage intelligent (*Flood Fill* avec tolérance, *gap closing* et référence de calque) + import photo « Extraire le trait » par shader *(partiel : remplissage avec tolérance, fermeture d'interstices et référence de calque, et import d'image avec extraction du trait, dans le moteur et testés ; pas d'interface)*
- [ ] Historique non linéaire léger : curseur de frise pour forker une variante depuis n'importe quelle étape du journal de commandes *(partiel : `es_history_count`, `es_history_preview` et `es_history_fork` dans le moteur, testés ; pas de frise dans l'interface)*
- [ ] Import / Export **OpenRaster (`.ora`)** complet (`stack.xml`, calques PNG, miniature) + **Import PSD** (calques, opacité, modes de fusion, pour reprendre un dessin exporté en `.psd` depuis une autre appli) + export PNG/JPG *(partiel : ORA, PNG, JPG, import ORA et PSD dans le moteur, testés dont fuzzing et vérification externe avec Pillow ; aucun bouton d'import ou d'export dans l'interface)*
- [ ] Budget mémoire adaptatif selon la RAM disponible de l'appareil, réaction à `onTrimMemory` et export en flux bande par bande *(partiel : budget selon la RAM et réaction à `onTrimMemory` en service ; l'export par bandes existe dans le moteur et `PdfNotebookExporter`, mais n'est pas encore branché à l'interface)*

## Phase 5 — Finitions & écosystème Pilmil Studio
- [ ] Enregistrement timelapse local optionnel (export MP4 et export/archivage ultra-léger du journal de commandes seul) *(partiel : rejeu du journal dans le moteur et encodeur MP4 dans l'appli (test instrumenté) ; pas de commande dans l'interface, pas d'archivage du journal seul)*
- [ ] Export d'un carnet complet en PDF multi-pages hors-ligne *(partiel : `PdfNotebookExporter` écrit dans l'appli (test instrumenté) ; pas de commande dans l'interface)*
- [x] Sauvegarde / restauration dans le coffre `.pilmil` via `pilmil-core`
- [ ] Évaluation du portage iOS / Desktop via Kotlin Multiplatform *(non fait)*
