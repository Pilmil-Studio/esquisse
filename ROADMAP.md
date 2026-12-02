# Feuille de route — Esquisse

Objectif : valider d'abord la **fluidité du trait sur matériel modeste** avant d'empiler des fonctionnalités.

*État au 30 nov. 2026 (version 0.1) : une case n'est cochée que si la fonction est réellement utilisable dans l'appli et couverte par du code ou des tests. « Partiel » signale une fonction branchée dont une partie reste à faire, ou une fonction faite dans le moteur (`engine/`) mais pas encore exposée dans l'interface. Appareil témoin : Samsung SM-T510 (2 Go, `armeabi-v7a`, Android 11, doigt seulement).*

---

## Phase 0 — Cadrage & maquettes UX
- [ ] Valider les gabarits d'interface (10" paysage et portrait, option droitier/gaucher) *(partiel : disposition droitier/gaucher et curseurs latéraux en place ; pas de validation sur maquettes ni de gabarit 10" distinct)*
- [x] Définir les écrans du parcours d'onboarding (voir `specs/ux-onboarding.md`)
- [ ] Choisir le socle de rendu : moteur custom OpenGL ES par tuiles (`256×256`) + `GLFrontBufferedRenderer` vs prototype `androidx.ink` — *décidé sur le papier (moteur maison, voir `docs/architecture.md` §1), à confirmer par les critères de §10* *(partiel : moteur maison GLES 3.0 par tuiles et `GLFrontBufferedRenderer` en service ; première image d'un trait en 4 à 30 ms sur SM-T510 ; sur Android 11 la bibliothèque n'a pas de vrai front buffer, d'où 1 à 2 rafraîchissements de latence incompressible ; pas de prototype `androidx.ink` comparé)*
- [x] Initialiser le squelette Android / KMP avec `pilmil-core` (zéro permission `INTERNET`)

## Phase 1 — Noyau graphique « Trait pur » *(Vertical Slice)*
- [x] Canevas par tuiles `256×256` RGBA8888 (allocation paresseuse des tuiles non vides)
- [x] Rendu basse latence (front-buffer pendant `ACTION_MOVE`, validation au `ACTION_UP`)
- [x] Navigation fluide à 2 doigts : zoom, pan et rotation libre de la toile
- [x] 1 brosse ronde douce paramétrable (taille, opacité) + gomme
- [x] Historique Annuler / Rétablir par deltas de tuiles compressés (LZ4), gestes tap 2/3 doigts
- [x] Pool de tuiles en mémoire native et budget calculé sur la mémoire disponible (aucune allocation pendant un tracé)
- [x] Journal d'écriture continu + sauvegarde atomique + libération des ressources GL à `onStop` (test : tuer l'appli en plein dessin avec `adb shell am kill`, rien ne doit être perdu sauf le trait en cours) *(SM-T510 : reprise après `am kill` avec image identique au pixel, vue et outil restaurés ; PC : 20 arrêts brutaux simulés ; synchronisation disque du journal hors du thread de rendu)*
- [ ] Banc de test sur matériel modeste réel (2 Go RAM, `armeabi-v7a`, Android 11) *(partiel : latence, début de trait, mémoire et arrêt brutal relevés à la main sur SM-T510 ; pas de banc de fluidité automatisé)*
- [ ] Scénario mémoire scripté sur `SM-T510` (calques, centaines de traits, import photo, export) avec relevé `dumpsys meminfo` : comparer au budget de `docs/conception.md` (section 8, cible 200 Mo de PSS) et le corriger avec les valeurs mesurées ; à rejouer avant chaque version *(partiel : relevé manuel de la version publiable sur un feuillet chargé, 114 Mo de PSS ; la version de débogage affiche environ 210 Mo, dont 67 Mo de code non compressé ; scénario rejouable écrit (test instrumenté `ScenarioMemoireInstrumentedTest` : 6 calques, 400 traits, import photo, annuler/rétablir, exports PNG et ORA, relevé à chaque étape ; script `scripts/scenario-memoire.sh`, APK de test produit par la CI), pas encore exécuté sur SM-T510)*

## Phase 2 — Confort tactile, stylet actif & adaptation sans capteur
- [x] Interpolation Catmull-Rom / Bézier à partir de `MotionEvent.getHistoricalX/Y`
- [x] Stabilisation adaptative *1€ Filter* avec préservation automatique des sommets + mode optionnel « corde tirée » (*string-pull*) *(lissage et corde tirée réglables dans les Réglages ; coupe-bande de tremblement ; rattrapage du trait quand le doigt s'immobilise)*
- [ ] Support natif pression et inclinaison (`getPressure()` normalisé via `MotionRange`, `AXIS_TILT`, `AXIS_ORIENTATION`) avec courbe globale réglable, boutons stylet (`BUTTON_STYLUS_PRIMARY`), `TOOL_TYPE_ERASER` et mode « Stylet uniquement pour tracer » *(partiel : pression, inclinaison, gomme arrière, bouton stylet, mode « stylet uniquement » et courbe de pression réglable (éditeur à points dans les Réglages) en service et testés sur PC ; non validé sur un appareil à stylet actif, la SM-T510 n'en a pas)*
- [x] Adaptation automatique sans stylet actif : pression simulée (vitesse + effilement + `getTouchMajor()` + dépôt au temps de pause), modulation bimanuelle et orientation/inclinaison simulée (azimut lissé + mode ombrage) *(pression simulée par la vitesse, effilement et dépôt au temps de pause dans le moteur ; `getTouchMajor()` pour le rejet de paume ; azimut déduit de la direction du trait (lissé par filtre 1€, figé à l'arrêt) et réglage « Coucher la mine (doigt) » de 30 à 75° : crayon, pinceau doux et estompe s'élargissent et s'éclaircissent comme une mine couchée, rejeu identique au direct. Choix assumé : pas de modulation bimanuelle, le second doigt sert déjà au zoom, à l'annulation et à la contrainte QuickShape ; non essayé sur SM-T510)*
- [x] Rejet de paume logiciel et verrouillage geste 2 doigts (éviter les traits parasites au zoom) *(un doigt immobile qui s'écrase pendant l'appui long n'est plus pris pour une paume)*
- [x] Pipette couleur par appui long avec loupe décalée au-dessus du doigt *(validée au doigt sur SM-T510)*
- [ ] Trait parfaitement régulier sous le doigt *(ajouté le 30 nov. 2026 : sur SM-T510 le trait avançait par petits sauts, car Android livre 0 à 3 points du doigt par image ; les points sont désormais rééchantillonnés au rythme de l'affichage (environ 10 ms de retard), validé par un banc de régularité en CI ; reste à confirmer au doigt sur SM-T510)*

## Phase 3 — Mode *Carnet*, Onboarding & Anti-page blanche
- [x] Onboarding interactif de première ouverture (choix main/outil + mini bac à sable des gestes)
- [x] Bibliothèque visuelle de carnets et feuillets (sauvegarde locale automatique, vignettes des feuillets)
- [x] Fonds papier teintés, textures légères et grilles discrètes (points, carreaux, isométrique, tiers) par défaut (éviter le `#FFFFFF` brut) *(papier chaud teinté et grain par défaut ; grilles au choix à la création et dans l'Atelier. Choix assumé : aucune grille imposée par défaut, une trame gêne le croquis libre ; l'objectif « pas de blanc brut » est tenu par le papier teinté)*
- [x] Set de brosses essentielles : crayon graphite, feutre fin, pinceau doux, aquarelle/lavis simple, estompe *(sept brosses + gomme (crayon, plume, pinceau, marqueur, pinceau doux, aquarelle, estompe), chacune avec sa plage de taille, sa taille mémorisée et son style de début et de fin de trait : doux pour le crayon, effilé pour la plume, rond pour le marqueur)*
- [x] Mélange de pigments réaliste en fragment shader (LUT spectrale légère) + gammes chromatiques guidées *(Kubelka-Munk approché par canal, sans LUT spectrale, appliqué automatiquement à l'aquarelle ; plus de liseré sombre quand le trait repasse sur lui-même ; harmonies de couleurs dans l'interface)*
- [x] Bouton optionnel « Échauffement / Amorces » hors-ligne et mode « Croquis libre / Sans gomme » (2–5 min) contre le perfectionnisme

## Phase 4 — Mode *Atelier* & Formats ouverts
- [x] Gestion des calques : ajout, réorganisation, opacité, visibilité, verrouillage alpha
- [x] Modes de fusion essentiels (Normal, Produit, Superposition, Éclaircir, Incrustation)
- [x] Masques d'écrêtage (*clipping masks*)
- [x] Symétrie axiale / radiale, règle droite / ellipse simple, miroir horizontal instantané (*Flip Canvas*) et aperçu niveaux de gris *(symétries, miroir de la vue, niveaux de gris ; règle et ellipse par QuickShape, comme le prévoit `specs/fonctionnalites.md` (« ou maintien en fin de trait ») : ligne, arc, cercle, ellipse, rectangle, triangle et ligne brisée apparaissent après une seconde d'arrêt et se modifient en gardant l'appui. Pas d'outil règle posé sur la toile : il doublerait QuickShape et ajouterait un mode à gérer)*
- [x] Remplissage intelligent (*Flood Fill* avec tolérance, *gap closing* et référence de calque) + import photo « Extraire le trait » par shader
- [x] Historique non linéaire léger : curseur de frise pour forker une variante depuis n'importe quelle étape du journal de commandes *(aperçus incrémentaux et points de reprise : reculer vers une étape jamais vue est 22 à 38 fois plus rapide que le rejeu complet)*
- [ ] Import / Export **OpenRaster (`.ora`)** complet (`stack.xml`, calques PNG, miniature) + **Import PSD** (calques, opacité, modes de fusion, pour reprendre un dessin exporté en `.psd` depuis une autre appli) + export PNG/JPG *(partiel : boutons d'import ORA/PSD et d'export ORA, PNG, JPG dans l'Atelier ; PNG/JPG enregistrables dans Images/Esquisse ; formats testés dans le moteur (fuzzing, vérification externe avec Pillow) mais pas encore essayés sur appareil)*
- [x] Budget mémoire adaptatif selon la RAM disponible de l'appareil, réaction à `onTrimMemory` et export en flux bande par bande *(export PNG 4096×4096 sous 4 Mo de pic dans le moteur ; PDF par bandes ; `onTrimMemory` reçu et transmis au moteur sur SM-T510)*

## Phase 5 — Finitions & écosystème Pilmil Studio
- [x] Enregistrement timelapse local optionnel (export MP4 et export/archivage ultra-léger du journal de commandes seul) *(MP4 depuis l'Atelier, enregistrable dans Vidéos/Esquisse ou partageable ; reconstruction 84,6 s → 5,6 s sur SM-T510 pour 331 étapes ; archive `.esqj` du journal seul, exportable et réimportable, testée sur PC)*
- [x] Export d'un carnet complet en PDF multi-pages hors-ligne *(test instrumenté validé sur SM-T510)*
- [x] Sauvegarde / restauration dans le coffre `.pilmil` via `pilmil-core`
- [x] Évaluation du portage iOS / Desktop via Kotlin Multiplatform *(évaluation sur dossier dans `docs/evaluation-portage.md` : faisable, ordinateur d'abord puis iPad avec un backend Metal ; rien de compilé hors Android)*

---

## Phase 6 — Évolutions atelier *(écarts retenus face à Procreate)*
- [ ] Réglages de couleur et flous : TSL (teinte / saturation / luminosité), balance des couleurs, courbes et flou gaussien (`specs/evolutions/02-reglages-couleur.md`)
- [ ] Déformation avancée : distorsion libre (4 coins), déformation par grille (*Warp*) et outil Fluidité (*Liquify*)
- [ ] Guides de perspective (1, 2, 3 points de fuite + isométrique) avec tracé assisté / magnétisme (`specs/evolutions/08-perspective-texte-animation.md`)
- [ ] Gestion avancée des calques : groupes/dossiers, dupliquer, fusionner vers le bas, vider le calque, masque de fusion non destructif et calque de référence pour le remplissage
- [ ] Modes de fusion complémentaires : *Color Dodge* (Densité couleur -), *Add* (Addition), *Soft Light* (Lumière tamisée) et Teinte/Couleur
- [ ] Sélections complémentaires : rectangle / ellipse, sélection automatique (baguette magique) et contour progressif (*Feather*)
- [ ] Outil dégradé (linéaire / radial) et trames / motifs (`specs/evolutions/07-degrade-motif.md`)
- [ ] Export `.psd` avec calques (`specs/evolutions/06-export-psd.md`) et outil Texte (`specs/evolutions/08-perspective-texte-animation.md`)
- [ ] Menu rapide personnalisable (*QuickMenu* sur geste ou appui configurable pour les actions favorites)

---

## Hors périmètre assumé *(ce qu'on ne fait pas)*
- **Peinture 3D (`.obj` / `.usdz`) et galerie AR** : hors cible pour une appli de dessin 2D légère sur matériel modeste (2 Go de RAM).
- **Effets lourds décoratifs** (aberration chromatique, *bloom*, *glitch*) et **bibliothèque de 200+ brosses préinstallées** : on privilégie un jeu de brosses essentielles et l'éditeur local.
- **Import du format propriétaire `.brushset` (Procreate)** : format fermé ; on privilégie des réglages ouverts et l'import de grains/tampons PNG.
- **Fonctions cloud, comptes ou partage réseau intégré** : contraire au principe 100 % hors-ligne sans permission `INTERNET`.

---

## Phase 6 — Attentes récurrentes des utilisateurs exigeants *(suivi produit)*

Points fréquemment remontés sur les applications de dessin sur tablette (hors éléments déjà traités en Phases 1 à 5 : journalisation continue, budget mémoire, rejet de paume, stabilisation, courbe de pression, calques/écrêtage, remplissage avec tolérance, formats ouverts sans compte ni abonnement) :

- [ ] **Brosses étendues & créateur intégré** *(partiel : 9 nouvelles brosses — fusain, encre au pinceau, gouache, aérographe, G-Pen, porte-mine HB, plume biseautée, gomme mie de pain, éclaboussures — et éditeur/créateur `.esqbrush` codés ; reste à valider après résolution des chantiers en cours sur l'arbre de travail et essai sur appareil)*
- [ ] **Embout de brosse non circulaire & peinture humide (Phase 2 brosses)** : masque d'embout texturé (pinceau plat à poils, pastel carré, brosse sèche) et mélange humide persistant (huile/acrylique)
- [ ] **Outils de construction avancés** : guides de perspective (1, 2 et 3 points), outil texte et animation image par image (*onion skin*, voir `specs/evolutions/08-perspective-texte-animation.md`)
- [ ] **Export `.psd` complet** : écriture de fichiers `.psd` avec calques préservés en plus de l'import déjà en place (voir `specs/evolutions/06-export-psd.md`)
- [ ] **Ergonomie sur écran 10–11" & gestes** : garder l'interface peu encombrante (masquage de l'interface, raccourcis 2/3 doigts fiables) et éviter tout flou lors des transformations répétées d'une sélection
- [ ] **Validation sur stylet actif** : vérifier pression, inclinaison, bouton latéral et gomme arrière sur un appareil équipé d'un stylet actif (la `SM-T510` témoin n'en a pas)
