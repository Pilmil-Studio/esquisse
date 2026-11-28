# Feuille de route — Esquisse

Objectif : valider d'abord la **fluidité du trait sur matériel modeste** avant d'empiler des fonctionnalités.

---

## Phase 0 — Cadrage & maquettes UX
- [ ] Valider les gabarits d'interface (10" paysage et portrait, option droitier/gaucher)
- [ ] Définir les écrans du parcours d'onboarding (voir `specs/ux-onboarding.md`)
- [ ] Choisir le socle de rendu : moteur custom OpenGL ES par tuiles (`256×256`) + `GLFrontBufferedRenderer` vs prototype `androidx.ink` — *décidé sur le papier (moteur maison, voir `docs/architecture.md` §1), à confirmer par les critères de §10*
- [ ] Initialiser le squelette Android / KMP avec `pilmil-core` (zéro permission `INTERNET`)

## Phase 1 — Noyau graphique « Trait pur » *(Vertical Slice)*
- [ ] Canevas par tuiles `256×256` RGBA8888 (allocation paresseuse des tuiles non vides)
- [ ] Rendu basse latence (front-buffer pendant `ACTION_MOVE`, validation au `ACTION_UP`)
- [ ] Navigation fluide à 2 doigts : zoom, pan et rotation libre de la toile
- [ ] 1 brosse ronde douce paramétrable (taille, opacité) + gomme
- [ ] Historique Annuler / Rétablir par deltas de tuiles compressés (LZ4), gestes tap 2/3 doigts
- [ ] Pool de tuiles en mémoire native et budget calculé sur la mémoire disponible (aucune allocation pendant un tracé)
- [ ] Journal d'écriture continu + sauvegarde atomique + libération des ressources GL à `onStop` (test : tuer l'appli en plein dessin avec `adb shell am kill`, rien ne doit être perdu sauf le trait en cours)
- [ ] Banc de test sur matériel modeste réel (2 Go RAM, `armeabi-v7a`, Android 11)
- [ ] Scénario mémoire scripté sur `SM-T510` (calques, centaines de traits, import photo, export) avec relevé `dumpsys meminfo` : comparer au budget de `docs/conception.md` (section 8, cible 200 Mo de PSS) et le corriger avec les valeurs mesurées ; à rejouer avant chaque version

## Phase 2 — Confort tactile, stylet actif & adaptation sans capteur
- [ ] Interpolation Catmull-Rom / Bézier à partir de `MotionEvent.getHistoricalX/Y`
- [ ] Stabilisation adaptative *1€ Filter* avec préservation automatique des sommets + mode optionnel « corde tirée » (*string-pull*)
- [ ] Support natif pression et inclinaison (`getPressure()` normalisé via `MotionRange`, `AXIS_TILT`, `AXIS_ORIENTATION`) avec courbe globale réglable, boutons stylet (`BUTTON_STYLUS_PRIMARY`), `TOOL_TYPE_ERASER` et mode « Stylet uniquement pour tracer »
- [ ] Adaptation automatique sans stylet actif : pression simulée (vitesse + effilement + `getTouchMajor()` + dépôt au temps de pause), modulation bimanuelle et orientation/inclinaison simulée (azimut lissé + mode ombrage)
- [ ] Rejet de paume logiciel et verrouillage geste 2 doigts (éviter les traits parasites au zoom)
- [ ] Pipette couleur par appui long avec loupe décalée au-dessus du doigt

## Phase 3 — Mode *Carnet*, Onboarding & Anti-page blanche
- [ ] Onboarding interactif de première ouverture (choix main/outil + mini bac à sable des gestes)
- [ ] Bibliothèque visuelle de carnets et feuillets (sauvegarde locale automatique)
- [ ] Fonds papier teintés, textures légères et grilles discrètes (points, carreaux, isométrique, tiers) par défaut (éviter le `#FFFFFF` brut)
- [ ] Set de brosses essentielles : crayon graphite, feutre fin, pinceau doux, aquarelle/lavis simple, estompe
- [ ] Mélange de pigments réaliste en fragment shader (LUT spectrale légère) + gammes chromatiques guidées
- [ ] Bouton optionnel « Échauffement / Amorces » hors-ligne et mode « Croquis libre / Sans gomme » (2–5 min) contre le perfectionnisme

## Phase 4 — Mode *Atelier* & Formats ouverts
- [ ] Gestion des calques : ajout, réorganisation, opacité, visibilité, verrouillage alpha
- [ ] Modes de fusion essentiels (Normal, Produit, Superposition, Éclaircir, Incrustation)
- [ ] Masques d'écrêtage (*clipping masks*)
- [ ] Symétrie axiale / radiale, règle droite / ellipse simple, miroir horizontal instantané (*Flip Canvas*) et aperçu niveaux de gris
- [ ] Remplissage intelligent (*Flood Fill* avec tolérance, *gap closing* et référence de calque) + import photo « Extraire le trait » par shader
- [ ] Historique non linéaire léger : curseur de frise pour forker une variante depuis n'importe quelle étape du journal de commandes
- [ ] Import / Export **OpenRaster (`.ora`)** complet (`stack.xml`, calques PNG, miniature) + **Import PSD** (calques, opacité, modes de fusion, pour reprendre un dessin exporté en `.psd` depuis une autre appli) + export PNG/JPG
- [ ] Budget mémoire adaptatif selon la RAM disponible de l'appareil, réaction à `onTrimMemory` et export en flux bande par bande

## Phase 5 — Finitions & écosystème Pilmil Studio
- [ ] Enregistrement timelapse local optionnel (export MP4 et export/archivage ultra-léger du journal de commandes seul)
- [ ] Export d'un carnet complet en PDF multi-pages hors-ligne
- [ ] Sauvegarde / restauration dans le coffre `.pilmil` via `pilmil-core`
- [ ] Évaluation du portage iOS / Desktop via Kotlin Multiplatform
