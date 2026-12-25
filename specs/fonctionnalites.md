# Spécification des fonctionnalités — Esquisse

L'interface repose sur le principe de **divulgation progressive** : simple à l'ouverture, complète quand on déplie les outils.

---

## 1. Les deux modes d'interface

### Mode *Carnet* (par défaut)
Conçu pour dessiner immédiatement sans charge cognitive :
- Toile occupant ~90–95 % de l'écran, barres semi-transparentes qui s'effacent pendant le tracé.
- **2 curseurs verticaux** sur le bord (gauche pour droitier, droit pour gaucher) :
  - Haut : **Taille** du trait
  - Bas : **Opacité**
- **5 actions visibles maximum** :
  1. Outil actif (Crayon / Feutre / Pinceau / Estompe)
  2. Gomme
  3. Couleur active (ouvre un popover roue/carré TSL + historique récent)
  4. Annuler / Rétablir (en plus des gestes 2/3 doigts)
  5. Bascule vers le **Mode *Atelier*** + menu Carnet

### Mode *Atelier* (dépliable en 1 tap)
Ajoute les outils d'illustration sans encombrer le mode par défaut :
- **Panneau Calques** (popover flottant) :
  - Ajout, suppression, duplication, fusion vers le bas, réorganisation par glisser-déposer
  - Opacité du calque, visibilité
  - Verrouillage alpha (*Alpha Lock*)
  - Masque d'écrêtage (*Clipping Mask*)
  - Modes de fusion essentiels : Normal, Produit, Superposition, Incrustation, Éclaircir, Assombrir
- **Guides, grilles & vérification visuelle** :
  - Symétrie verticale, horizontale, radiale
  - Règle droite / ellipse rapide (ou maintien en fin de trait pour redresser une ligne/cercle)
  - Grilles discrètes en superposition légère (points, carreaux, isométrique, règle des tiers)
  - **Miroir horizontal instantané** (*Flip Canvas* en 1 tap) et **aperçu niveaux de gris** (shader sur le rendu final pour vérifier les valeurs)
- **Remplissage intelligent (*Flood Fill*)** : tolérance réglable, fermeture des petits interstices (*gap closing*) et remplissage par **référence de calque** (remplir sur un calque de couleur sous le calque d'encrage).
- **Import de croquis papier (« Extraire le trait »)** : importer une photo de carnet papier et convertir la luminance claire en transparence via shader (sans OpenCV lourd) pour coloriser en dessous.
- **Réglage de stabilisation** : curseur rapide (0 % = brut, 100 % = encrage lissé).
- **Transformation simple et maillage** : sélection lasso/rectangle, déplacement, mise à l'échelle, rotation d'un calque, et déformation par maillage (*mesh warp* / perspective).
- **Fenêtre de référence flottante** : épingler une image modèle dans un coin de la toile (zoomable + pipette directe dessus) pour dessiner d'après photo ou modèle sans quitter la feuille.
- **Journal de commandes rejouable** : enregistrer les traits sous forme de flux de commandes compact plutôt qu'en vidéo live, permettant de générer un **timelapse local** à la demande sans coût CPU/batterie pendant le dessin.

### Frontière Carnet / Atelier et adaptation téléphone

La frontière entre *Carnet* et *Atelier* s'appuie sur `WorkspaceFeature` comme source unique côté code, sans retirer les outils déjà accessibles depuis le menu *Outils* en mode *Carnet*.

| Aspect | Mode *Carnet* | Mode *Atelier* |
| :--- | :--- | :--- |
| Point d'entrée | Ouverture directe ou bouton `+ Nouveau feuillet` | Bascule en un appui depuis la toile ou entrée non bloquante « Nouvelle illustration (Atelier) » dans la galerie |
| Outils et panneaux | Essentiels de dessin et menu *Outils* existant conservé | Familles de brosses étendues, studio de dynamique, calques/groupes/masques, sélection avancée (lasso remplir/effacer, baguette magique), clonage, motifs par axe, Fluidité (`RECONSTRUCT`), format de toile et import/export avancé |
| Sortie (`onExitAtelier()`) | Conserve le cadrage, la couleur et la brosse active | Valide ou efface proprement la sélection en cours et désactive le clonage et l'aperçu motif |
| Téléphone (`screenWidthDp < 600`) | Barre basse au pouce en portrait, chrome visuel affiné (`32–36 dp` sur cibles `48 dp`), curseurs taille/opacité escamotables, auto-masquage pendant le trait | Panneaux ouverts en feuille basse (`40–55 %` de la hauteur, largeur bornée à l'écran) |
| Tablette (`screenWidthDp >= 600`) | Barres latérales et curseurs selon la latéralité | Panneaux flottants ou ancrés selon le profil matériel réactif |

---

## 2. Gestuelle tactile standardisée

| Geste | Action |
| :--- | :--- |
| **1 doigt / stylet** | Dessiner / gommer |
| **Tap 2 doigts** | Annuler (*Undo*) |
| **Tap 3 doigts** | Rétablir (*Redo*) |
| **Pincer + pivoter à 2 doigts** | Zoomer, déplacer et faire pivoter la toile |
| **Double-pincement rapide** *(optionnel)* | Réinitialiser le zoom et l'angle à 100 % |
| **Appui long 1 doigt** | Pipette couleur avec loupe décalée au-dessus du doigt |
| **Maintien en fin de tracé** | Redresser une ligne droite, un arc ou une ellipse *(QuickShape)* |

---

## 3. Moteur de tracé : pression/inclinaison natives & adaptation sans stylet actif

Le moteur de brosses repose sur une **interface unifiée de dynamique du trait** (`StrokeSample(x, y, t, pressure, tilt, orientation)`), alimentée automatiquement selon les capacités matérielles détectées :

### Cas 1 — Tablette avec stylet actif (S-Pen, USI, EMR…)
- Exploitation directe des axes matériels Android :
  - **Pression** (`MotionEvent.getPressure()`) normalisée par `InputDevice.getMotionRange(AXIS_PRESSURE)` avec courbe de sensibilité globale réglable (douce, linéaire, ferme ou courbe personnalisée).
  - **Inclinaison et orientation** (`AXIS_TILT`, `AXIS_ORIENTATION`) pour l'ombrage au crayon couché, le fusain ou la calligraphie à plume plate.
- **Confort stylet actif** :
  - **Mode « Stylet uniquement pour tracer »** : rejette la paume et empêche les doigts de dessiner (`TOOL_TYPE_STYLUS` exclusif pour le tracé ; les doigts restent dédiés au zoom, à la rotation et aux gestes 2/3 doigts).
  - **Boutons & gomme arrière** : support de `BUTTON_STYLUS_PRIMARY` (raccourci gomme/pipette maintenu ou bascule) et `TOOL_TYPE_ERASER`.

### Cas 2 — Tablette sans stylet actif (doigt ou stylet capacitif passif)
Détection automatique (ex. `TOOL_TYPE_FINGER` ou stylet à pression constante sans plage dynamique) avec bascule transparente vers une **simulation cinématique et tactile** :
- **Pression simulée** :
  - Variation d'épaisseur et/ou d'opacité pilotée par la **vitesse du tracé** (lenteur = appui fort ou trait fin selon le profil de brosse) + **effilement (*taper*)** en début et fin de trait.
  - **Surface de contact au doigt (`MotionEvent.getTouchMajor()` / `getSize()`)** : en mode doigt (sur dalles compatibles), l'élargissement de la pulpe du doigt sous l'appui fournit un signal analogique de pression complémentaire après lissage.
  - **Modulation bimanuelle en direct** : possibilité de faire varier l'épaisseur ou l'opacité à la volée avec le pouce de la main non dominante sur le curseur latéral *pendant* le tracé (ou via un modificateur tactile maintenu).
- **Inclinaison / orientation simulée** :
  - **Azimut lissé par la tangente du tracé** : angle de brosse dérivé de la direction du mouvement et lissé par le *1€ Filter* pour éviter les rotations brusques sur les micro-tremblements (plumes calligraphiques, brosses plates, marqueurs biseautés).
  - Exploitation de `MotionEvent.getOrientation()` (ellipse de contact au doigt) lorsque la dalle la remonte.
  - Option rapide « **Mode ombrage** » (inclinaison virtuelle fixe ou réglable en 1 geste) pour coucher la mine d'un crayon/fusain sans capteur d'inclinaison.

### Traitement du signal & détection d'intention (commun aux deux cas)
- **Interpolation Catmull-Rom** sur les points historiques (`MotionEvent.getHistoricalX/Y`).
- **Filtrage adaptatif *1€ Filter* avec préservation des sommets** : lissage fort à basse vitesse, latence quasi nulle à haute vitesse, et coupure d'inertie lors d'un micro-arrêt ou changement brusque de direction pour ne pas arrondir les angles vifs ; option **corde tirée** (*string-pull*) pour l'encrage.
- **Dépôt progressif au temps de pause** : en mode crayon/fusain sans capteur de pression, insister ou ralentir sur une zone dépose progressivement plus de grain et de matière.
- **Prédiction tactile courte** (`MotionPredictor` d'AndroidX) pour réduire la latence perçue pendant le tracé en *front-buffer*.

---

## 4. Moteur de brosses, couleurs & bibliothèque

- **Architecture combinatoire légère (< 3 Mo d'assets)** :
  - Séparation **Pointe (*Tip*) × Grain papier (*Texture*) × Dynamique** : ~10 pointes en niveaux de gris (`128×128` / `256×256`) + ~6 grains sans couture (*seamless tileable*) suffisent pour produire 30 à 40 brosses distinctes.
  - **Pointes procédurales dans le shader** : feutre fin anti-aliasé, aérographe à courbe de dureté réglable et plume calligraphique générés mathématiquement (zéro asset, netteté parfaite à tout zoom).
- **Mélange de pigments réaliste en shader** :
  - Modèle soustractif / Kubelka-Munk léger via **LUT spectrale en fragment shader** (quelques Ko) pour éviter les mélanges RVB ternes (ex. bleu + jaune = vert franc).
- **Curation par défaut (12 à 18 brosses prêtes à l'emploi)** :
  - *Croquis* : Crayon HB, Crayon 4B (grain + mode ombrage), Fusain.
  - *Encrage* : Feutre fin uniforme, Plume G (effilement fort), Pinceau encre.
  - *Couleur & peinture* : Marqueur, Pinceau plat poils, Aquarelle/Lavis doux, Gouache opaque.
  - *Finitions* : Estompe/Mélange, Aérographe doux, 1–2 textures papier.
- **Sources libres & formats ouverts** :
  - Appui sur **`mypaint-brushes` (licence CC0)** et textures papier libres (CC0 / CC-BY avec attribution).
  - Import communautaire prévu en v2 : pointes PNG en niveaux de gris, **`.gbr`** (GIMP Brush) et **`.myb`** (MyPaint).
- **Couleurs, harmonie & déblocage créatif** :
  - Roue / carré TSL + palettes prêtes à l'emploi (inspiré de Sketchbook) + **masques de gamme chromatique** SVG sur la roue (complémentaire, triade, tétrade — inspiré de Drawpile).
  - **Mode « Croquis libre / Sans gomme »** (minuteur optionnel 2–5 min) : masque l'interface et l'annulation temporairement pour encourager la spontanéité.

---

## 5. Architecture graphique, mémoire & performance (toutes tablettes)

- **Socle OpenGL ES 2.0/3.0 + `androidx.graphics:graphics-core`** (`GLFrontBufferedRenderer`) pour le rendu *front-buffer* basse latence.
- **Optimisation GPU mobile** : utilisation de **`ARM/EXT_shader_framebuffer_fetch`** (avec repli FBO ping-pong standard) pour le mélange et l'estompe en une seule passe shader sans recopier de texture à chaque tampon.
- **Canevas par tuiles `256×256` px** : seules les tuiles touchées sont allouées.
- **Historique différentiel compressé & non linéaire léger** :
  - Chaque étape d'annulation ne sauvegarde que les tuiles modifiées, compressées en LZ4.
  - **Fork depuis l'historique** : curseur sur la frise du journal de commandes permettant de créer une variante (nouveau calque ou feuillet) depuis n'importe quel point passé sans perdre les traits suivants.
- **Profil adaptatif au démarrage & multi-fenêtre** :
  - Détection de la RAM disponible pour borner le nombre maximal de calques recommandés et la taille du cache GPU (sans éviction disque sur les appareils 6–12 Go+, avec cache LRU LZ4 sur 2 Go).
  - Préréglages de toile sensés (`1920×1200` / `2048×2048` par défaut sur 2 Go de RAM ; `4096×4096` et A4 300 DPI avec 20–40+ calques sur tablettes récentes).
  - Adaptation fluide aux écrans **120 Hz** et au **mode multi-fenêtre / écran partagé** (redimensionnement de la surface OpenGL sans perte d'état).

### Discipline mémoire (éviter les OOM)
Contraintes mesurées sur l'appareil témoin `SM-T510` : tas Java plafonné à **192 Mo** (`dalvik.vm.heapgrowthlimit`), **~450 Mo** de RAM libre seulement une fois le système chargé, espace d'adressage 32 bits.
- **Pixels hors du tas Java** : tuiles en mémoire native (`ByteBuffer.allocateDirect` ou allocateur C++) et en textures GL, jamais en `Bitmap` par tuile ; le tas Java ne garde que l'interface et les métadonnées.
- **Pool de tuiles de taille fixe** (256 Ko par tuile RGBA8) préalloué selon le budget : aucune allocation ni ramasse-miettes pendant un tracé (pas de saccade), et pas de fragmentation de l'espace d'adressage 32 bits par de grosses allocations contiguës.
- **Budget calculé sur la mémoire réellement disponible** (`ActivityManager.getMemoryClass()`, `MemoryInfo.availMem`, `isLowRamDevice()`), pas sur la RAM totale. La mémoire GPU est partagée avec la RAM sur les puces mobiles : les textures comptent dans le même budget.
- **Historique borné en octets, pas en nombre d'étapes** : les deltas anciens partent sur disque (LZ4) au lieu d'être supprimés ; l'annulation reste longue sans peser en RAM.
- **Réaction aux alertes système** (`onTrimMemory` / `ComponentCallbacks2`) : par paliers, vider le cache de miniatures, évincer les tuiles hors écran et les calques inactifs vers le disque, puis réduire la part de l'historique en RAM.
- **Points chauds d'OOM traités un par un** :
  - *Import photo* : décodage directement à la taille utile (`ImageDecoder.setTargetSize` / `inSampleSize`), jamais l'image pleine résolution de l'appareil photo.
  - *Export PNG / `.ora`* : écriture en flux, bande par bande à partir des tuiles, sans aplatir une image géante en mémoire (une toile `4096×4096` aplatie pèse 64 Mo).
  - *Galerie* : lire seulement `Thumbnails/thumbnail.png` dans l'archive, jamais le dessin complet ; cache de miniatures borné.
- **Dégradation calme plutôt que crash** : à l'approche du plafond, refuser proprement un calque de plus avec une explication et une solution (« fusionner deux calques »), au lieu de laisser le système tuer l'appli.

---

## 6. Formats, export & confidentialité

- **Enregistrement interne rapide** + **Export / Import OpenRaster (`.ora`)** :
  - Archive ZIP standard (`mimetype`, `stack.xml`, `Thumbnails/thumbnail.png`, `mergedimage.png`, `data/layer*.png`).
  - Ouverture directe dans Krita et GIMP.
- **Import PSD** : lecture des calques raster, opacités et modes de fusion standards des fichiers `.psd`. C'est le format natif de Photoshop et le format d'export proposé par la plupart des applis de dessin (ibisPaint X, Procreate, Sketchbook, Infinite Painter, Krita) : on peut donc reprendre dans Esquisse un dessin **exporté en PSD** depuis l'une d'elles. Les formats natifs de ces applis (`.ipv`, `.procreate`, `.kra`…) ne sont pas lus.
- **Export image, carnet & processus** : PNG (avec ou sans transparence), JPG, **export d'un carnet complet en PDF multi-pages hors-ligne**, timelapse MP4 local et **export ultra-léger du journal de commandes seul** (quelques Ko, archivage possible dans le coffre `.pilmil`).
- **Zéro réseau** : aucune permission `INTERNET`, aucun traceur, aucun compte.
- **Aucune permission de stockage** : stockage interne de l'appli pour les carnets, sélecteur système (SAF) pour importer et exporter, partage par `Intent`.

---

## 7. Cycle de vie, sauvegarde & vraies fermetures

Sur 2 Go de RAM, Android tue les applis en arrière-plan sans prévenir (`onDestroy` n'est pas garanti). Le dessin doit survivre à ça sans que l'utilisateur ne s'en aperçoive.
- **Journal d'écriture continu** : chaque trait validé est ajouté au journal de commandes sur disque (écriture courte en ajout). Après un arrêt brutal, on recharge le dernier checkpoint et on rejoue les traits suivants : au pire, on perd le trait en cours.
- **Écriture atomique** : toute sauvegarde passe par un fichier temporaire puis un renommage ; une coupure (batterie vide, appli tuée) pendant l'écriture ne peut pas corrompre un dessin existant.
- **Sauvegarde dans `onStop`**, pas dans `onDestroy`.
- **Vraie mise en veille en arrière-plan** : à `onStop`, vider les tampons, libérer le contexte GL, les textures et les caches pour ne garder qu'un état minimal. Une appli légère en arrière-plan est moins souvent tuée ; le contexte GL perdu est reconstruit à partir des tuiles au retour.
- **Rien après la fermeture** : aucun service d'arrière-plan, aucune tâche planifiée. Fermer un carnet = vider le journal sur disque et libérer sa mémoire.
- **Reprise exacte** : rouvrir sur le dernier feuillet, avec le même outil, le même zoom et le même angle de toile.

