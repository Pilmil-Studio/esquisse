# Architecture du moteur — Esquisse

Ce document fixe les choix techniques du noyau graphique C++17 / OpenGL ES 3.0 et les contrats entre modules.

---

## 1. Décisions

| # | Décision | Raison | Alternative écartée |
| :--- | :--- | :--- | :--- |
| D1 | **Moteur raster maison** (C++17, NDK) | Contrôle total de la mémoire (pool de tuiles hors tas Java), testable sur PC, réutilisable plus tard sur iOS via KMP `cinterop` | `androidx.ink` : modèle de traits vectoriels avec son propre rendu, sans magasin de tuiles, sans estompe ni mélange de pigments |
| D2 | **Rendu OpenGL ES 3.0 minimum**, en C++ | Instanciation (tampons de brosse en un appel), PBO pour la relecture asynchrone, textures 16 bits pour le masque humide. Présent sur la quasi-totalité des tablettes visées (Mali-G71 sur la `SM-T510`) | GLES 2.0 : pas de PBO ni d'instanciation, double travail pour un parc devenu marginal ; Vulkan : pilotes instables sur l'entrée de gamme |
| D3 | **`androidx.graphics:graphics-core`** (`GLFrontBufferedRenderer`) sur une `SurfaceView` intégrée à Compose par `AndroidView` | Rendu *front-buffer* basse latence sans écrire de gestion EGL | `GLSurfaceView` seule : latence d'une à deux images de plus |
| D4 | **Interface en Kotlin + Jetpack Compose**, avec `pilmil-core` en build composite, comme les autres applis Pilmil | Cohérence de l'écosystème, chemin KMP déjà documenté | — |
| D5 | **Deux étages dans le moteur C++** : `engine/src/input` décide *ce que la main a voulu tracer* (1€ Filter, préservation des sommets, pression réelle ou simulée) ; `engine/src/brush` décide *comment l'encre se dépose* (courbe, rééchantillonnage, dynamique, effilements, tampons). Kotlin ne fait que convertir les `MotionEvent` et arbitrer trait / geste. *(Révisé le 28 nov. 2026 : le prototype de ressenti a tout écrit en C++, et ses réglages se reprennent tels quels.)* | Le journal enregistre la **sortie de l'étage `input`** : le rejeu ne dépend ni du filtre ni de ses réglages. Les deux étages se testent sur PC et resteront communs à un futur portage iOS | Filtrage et pression en Kotlin : obligerait à réécrire le prototype et à dupliquer la logique pour iOS |
| D6 | **Le GPU est un cache, jamais la source de vérité** | Tout contenu GPU doit pouvoir être reconstruit à partir du magasin de tuiles. Permet de libérer le contexte GL en arrière-plan et de survivre à sa perte | — |
| D7 | **8 bits par canal, alpha prémultiplié, mélange en espace sRGB** (v1) | Budget mémoire ; c'est le comportement attendu par la plupart des dessinateurs | Espace linéaire ou flottant : double la mémoire |
| D8 | **minSdk 29** | Couvre l'appareil témoin (Android 11) et les tablettes livrées sous Android 10 | minSdk 26 des autres applis : sans intérêt si l'API de rendu ne le permet pas |

Bibliothèques tierces prévues, toutes compatibles avec la MPL-2.0 : **LZ4** (BSD-2, fichiers `lz4.c`/`lz4.h` embarqués avec leur licence dans `licences/`), **zlib** du NDK (export PNG), **GoogleTest** (BSD-3, tests sur PC uniquement). Aucun code repris de Krita, MyPaint (moteur), Drawpile ni GIMP (licences GPL).

---

## 2. Modules et arborescence

```
esquisse/
├── app/                      Kotlin/Compose : écrans, gestes, cycle de vie
│   └── src/main/java/.../
│       ├── input/            Pipeline d'entrée (section 5), Kotlin pur, testable sur JVM
│       ├── engine/           EsquisseEngine.kt : enveloppe JNI du moteur
│       └── canvas/           SurfaceView + GLFrontBufferedRenderer
├── engine/                   C++17, sans dépendance Android ni GL : testable sur PC
│   ├── include/esquisse_engine.h   API C publique (section 9)
│   ├── src/tiles/            Pool, magasin de tuiles, compression, éviction
│   ├── src/doc/              Document, calques, journal, checkpoints, historique
│   ├── src/input/            1€ Filter, sommets, pression réelle ou simulée (sortie = échantillons du journal)
│   ├── src/brush/            Courbe, rééchantillonnage, dynamique, génération des tampons
│   ├── third_party/lz4/
│   └── tests/                GoogleTest, lancés par CTest sur la machine de dev
├── render/                   C++17 + GLES 3.0 : textures, shaders, composition
└── pilmil-core/              sous-module (build composite)
```

Règle de dépendance : `render` dépend de `engine`, jamais l'inverse. `engine` ne contient aucun appel GL ni Android, pour rester testable sur PC et réutilisable.

Pour cela, `engine` définit une interface **`RenderBackend`** (envoyer une tuile, tamponner dans `wet` ou `active`, fusionner `wet`, recomposer un rectangle, relire une tuile, reconstruire `below`/`above`) et ne parle au GPU que par elle. `render` l'implémente en GLES 3.0. Les tests sur PC utilisent un **backend factice** qui enregistre les appels et rend des tuiles calculées sur CPU : c'est ce qui permet de tester l'historique, le rejeu et le cycle de vie sans tablette. Un futur portage iOS n'aurait qu'un backend Metal à écrire.

---

## 3. Threads et propriété des données

| Thread | Rôle | Possède |
| :--- | :--- | :--- |
| **UI** (principal) | `MotionEvent`, pipeline d'entrée Kotlin, Compose | état d'interface |
| **GL** (créé par `GLFrontBufferedRenderer`) | toutes les fonctions `es_*` du moteur, rendu, commits | **le magasin de tuiles, le document, l'historique** |
| **IO** (interne au moteur, `std::thread`) | ajouts au journal, écriture et lecture des tuiles froides, checkpoints | aucune donnée partagée : reçoit des copies |

Règles :
1. **Un seul propriétaire** : seul le thread GL modifie les tuiles, le document et l'historique. Pas de verrou sur les données de pixels.
2. Le thread IO reçoit des **blocs compressés immuables** (copie au moment de l'éviction) et renvoie les lectures par une file vers le thread GL.
3. Le thread UI ne touche jamais au moteur directement : il passe des lots d'échantillons par `renderFrontBufferedLayer(lot)`, qui les transmet au thread GL.
4. Seule exception : `es_mem_stats` peut être lu depuis n'importe quel thread (compteurs atomiques).

---

## 4. Mémoire

### 4.1 Magasin de tuiles

Une tuile fait `256×256` pixels RGBA8 prémultipliés, soit 256 Ko décompressée. Clé : `(calque:u16, tx:u16, ty:u16)` empaquetée en `u64`.

Chaque tuile est dans un de ces états :

| État | Contenu | Coût |
| :--- | :--- | :--- |
| `EMPTY` | rien (entièrement transparente) | 0 |
| `UNIFORM` | une seule couleur `u32` | 4 octets |
| `HOT` | emplacement dans le pool décompressé | 256 Ko |
| `WARM` | bloc LZ4 dans l'arène compressée en RAM | taille compressée |
| `COLD` | position dans `tiles.pack` sur disque | 0 en RAM |
| `GPU_PENDING` | contenu à jour seulement sur le GPU, relecture en cours (§6.4) | ne peut pas être évincée |

- **Pool décompressé** : emplacements de 256 Ko réservés par blocs de 4 Mo au démarrage, selon le budget (§4.2). Aucune allocation pendant un tracé. Liste libre des emplacements.
- **Arène compressée** : classes de taille fixes (8, 16, 32, 64, 128 et 256 Ko) pour éviter la fragmentation dans l'espace d'adressage 32 bits. Une tuile qui se compresse mal (> 128 Ko) reste en classe 256 Ko sans compression.
- **Détection à la relecture** : une tuile entièrement transparente devient `EMPTY`, une tuile d'une seule couleur devient `UNIFORM` (boucle simple, vectorisable plus tard en NEON).
- **Éviction LRU** à deux niveaux : `HOT → WARM` quand le pool est plein, `WARM → COLD` quand l'arène dépasse son budget. Les tuiles du calque actif dans la zone visible sont épinglées.

### 4.2 Budget cible sur la `SM-T510` (révise `docs/conception.md` §8)

L'architecture ajoute trois postes au budget initial : le masque de trait humide, l'anneau de relecture et les tuiles de travail. Le pool est réduit d'autant (29 nov. 2026 : masque passé en 16 bits, +4 Mo pris sur le pool).

| Poste | Mo |
| :--- | ---: |
| Base de l'appli | ~60 |
| Tampons d'affichage | ~28 |
| Composite « dessous » + composite « dessus » (RGBA8 `2048²`) | 32 |
| Calque actif (RGBA8 `2048²`) | 16 |
| **Masque de trait humide** (16 bits `2048²`, §6.2) | 8 |
| **Anneau de relecture** (8 PBO de tuile) | 2 |
| **Tuiles de travail GPU** (composition tuile par tuile) | 1 |
| Pool décompressé | 22 |
| Arène compressée | 16 |
| Historique en RAM | 8 |
| Brosses et textures | 5 |
| **Total** | **~198** |

Le composite « dessus » n'est pas alloué si le calque actif est le plus haut (16 Mo économisés).

### 4.3 Calcul du budget au démarrage

`budget = min(200 Mo, 0,45 × MemoryInfo.availMem, 0,8 × memoryClass_large)` *(coefficients à mesurer)*, moins la base mesurée de l'appli. Le reste est réparti dans l'ordre : textures GPU (imposées par la taille de toile), puis pool, puis arène, puis historique. Si le reste ne couvre pas les textures d'une toile `2048²`, la toile par défaut descend à la taille de l'écran (`1920×1200`).

### 4.4 Réaction à `onTrimMemory`

| Niveau reçu | Action |
| :--- | :--- |
| `TRIM_MEMORY_RUNNING_LOW` | vider le cache de miniatures, `HOT → WARM` pour tout ce qui est hors écran |
| `TRIM_MEMORY_RUNNING_CRITICAL` | en plus : `WARM → COLD` hors calque actif, historique en RAM → disque |
| `TRIM_MEMORY_UI_HIDDEN` et au-delà | traité par le passage en arrière-plan (§8) |

---

## 5. Pipeline d'entrée (Kotlin pour les étapes 1 à 4 et 7, `engine/src/input` pour les étapes 5 et 6)

Ordre de traitement d'un `MotionEvent` :

1. **`requestUnbufferedDispatch`** au `ACTION_DOWN` pour recevoir les événements sans attendre la synchronisation de l'affichage.
2. **Lecture des points historiques** (`getHistoricalX/Y/Pressure/EventTime`) : tous les échantillons, pas seulement le dernier.
3. **Classification** : outil (`TOOL_TYPE_STYLUS`, `ERASER`, `FINGER`), paume (`getTouchMajor()` au-delà d'un seuil *(à mesurer sur la dalle)*), mode « stylet uniquement ».
4. **Désambiguïsation des gestes** : le trait démarre en état **provisoire**. Si un deuxième doigt ou une paume arrive dans les **40 ms** *(à régler)*, le trait est annulé (`es_stroke_cancel`, sans entrée d'historique) et l'événement part au détecteur de gestes (zoom, rotation, annuler).
5. **1€ Filter** sur x et y, par profil :
   - doigt : `fcmin` 1,0 Hz, `beta` 0,02 (unités : px de toile / s) *(à régler)* ;
   - stylet actif : `fcmin` 3,0 Hz, `beta` 0,05 *(à régler)* ;
   - `dcutoff` 1 Hz.
   Préservation des sommets : si la direction tourne de plus de ~60° entre deux segments courts, ou si la vitesse passe sous un seuil (micro-arrêt), l'état du filtre est remis sur le point brut pour ne pas arrondir l'angle.
6. **Pression** :
   - stylet actif : `getPressure()` normalisé par `InputDevice.getMotionRange(AXIS_PRESSURE)`, puis courbe globale ;
   - sans stylet : `p = mix(p_vitesse, p_contact, w)` avec `p_vitesse = 1 − smoothstep(v_bas, v_haut, v)` (lent = appui fort), `v` lissé, et `p_contact` issu de `getTouchMajor()` normalisé par plage observée pendant la session (si la dalle le remonte). Les seuils sont *(à régler)*.
   - **Pas de gros point à l'arrêt** (règles ajoutées le 29 nov. 2026, testées dans `engine/tests/input/`) : (a) **zone morte** de 1 dp à l'écran autour du dernier point émis, pour qu'un doigt immobile qui tremble ne fasse pas repasser le trait sur place ; (b) la pression simulée ne peut **monter que de 0,02 par dp parcouru** : ralentir en fin de trait ou rester appuyé ne fait plus gonfler le trait, alors que la baisse (accélération) reste immédiate. Le rendu, de son côté, plafonne la couverture d'un trait à son opacité (§6.2) : un passage répété ne fonce pas.
7. **Prédiction** : `MotionEventPredictor` d'AndroidX. Les points prédits sont envoyés **à part** : ils ne sont jamais enregistrés ni commités.
8. **Envoi** : lot `FloatArray` d'échantillons au format `StrokeSample` (§9) vers `renderFrontBufferedLayer`.

Côté Kotlin, les étapes 1 à 4 et 7 travaillent sur un type d'échantillon propre (pas de `MotionEvent` après l'étape 2), testable sur JVM. Les étapes 5 et 6 (filtre et pression) sont dans `engine/src/input`, en C++, testées sur PC.

---

## 6. Rendu (C++, thread GL)

### 6.1 Ce que le GPU contient
- `below` : composite de tous les calques sous le calque actif ;
- `active` : le calque actif ;
- `wet` : masque 16 bits du trait en cours ;
- `above` : composite de tous les calques au-dessus du calque actif ;
- les textures de brosse (pointes et grains).

Le nombre de calques ne change pas la mémoire GPU.

**Limite connue** : un composite « dessus » autonome n'est juste que si **tous les calques au-dessus du calque actif sont en mode Normal** (le mode Normal est associatif, Produit ou Superposition ne le sont pas). Si un calque au-dessus utilise un autre mode, le moteur recompose la zone modifiée tuile par tuile à partir du magasin à chaque image (plus coûteux, *à mesurer*). Même traitement pour un calque actif écrêté (*clipping mask*) : le moteur garde en plus le masque alpha de la base du groupe (`R8`, 4 Mo).

### 6.2 Trait en cours : le masque humide
Pour les brosses à couleur uniforme (crayon, feutre, encre, aquarelle simple, gomme) :
1. Les tampons du trait sont dessinés en **un appel instancié par image** dans `wet` (accumulation de couverture, plafonnée par l'opacité du trait). Le recouvrement des tampons d'un même trait ne fonce donc pas le trait.
2. L'affichage recompose **seulement le rectangle modifié** : `below`, puis `active` combiné à `wet` × couleur, puis `above`, avec la transformation de vue (zoom, rotation), limité par `glScissor`.
3. Les tampons **prédits** sont dessinés par-dessus, à l'écran seulement. L'image suivante recompose aussi le rectangle de la prédiction précédente : elle disparaît d'elle-même.
4. **Annuler un trait provisoire** = effacer `wet` sur sa zone et recomposer. Rien à restaurer.
5. **Masque en 16 bits** (décision du 29 nov. 2026) : en 8 bits, l'accumulation `wet + (1 − wet) × c` arrondie cessait de progresser avant le plein aux faibles flows (~254/255 à 0,3, ~245/255 à 0,05) : le cœur du trait restait sous l'opacité demandée. Le masque passe en 16 bits (`R16F` ou `R16` normalisé sur GPU, `uint16` dans le rendu CPU), pour 4 Mo de plus en `2048²`, pris sur le pool. Testé dans `engine/tests/render_cpu/`.

Brosses à **mélange** (estompe, mélange de pigments, gouache qui tire la couleur) : tampons appliqués directement dans `active`, avec lecture du pixel existant par `EXT/ARM_shader_framebuffer_fetch` si disponible, sinon copie de la zone dans une tuile de travail avant chaque lot (FBO ping-pong). L'annulation provisoire recharge alors la zone depuis le magasin, qui contient encore l'état d'avant le trait.

Fusion du masque humide, variantes facultatives (journalisées dans `STROKE_BEGIN` v11, sans coût quand elles sont inactives) : `StrokeStyle::spectral` mélange avec le dessous par `pixel_math::spectralMix` (CPU, GLES et Metal, même formule) ; `StrokeStyle::grainLift` fait passer l'opacité de gommage par `pixel_math::grainLift` sur le grain de la feuille au pixel de toile (les tampons n'appliquent alors aucun grain). Le mélange humide évolutif ne change pas le rendu : le moteur met la part de mélange locale dans le `flow` des tampons de l'estompe.

### 6.3 Fin du trait (`es_stroke_end`)
1. **Effilement final** : la fin du trait n'est connue qu'au lever du doigt. Le moteur efface `wet` sur la zone du trait et **retamponne le trait complet** avec l'effilement de fin. Coût : un appel instancié de quelques milliers de tampons.
2. Fusion de `wet` dans `active` (couleur, opacité, mode ; gomme = *destination-out*), sur la zone du trait.
3. Effacement de `wet` sur cette zone.
4. Les tuiles touchées passent en `GPU_PENDING` et entrent dans la file de relecture.

### 6.4 Relecture vers le magasin
- Anneau de **8 PBO d'une tuile** : `glReadPixels` vers un PBO, `glFenceSync`, lecture de la tuile quelques images plus tard sans bloquer.
- Les relectures sont traitées **dans l'ordre de commit (FIFO)**. Quand une tuile relue arrive, le magasin contient encore la version précédente : c'est elle qui part dans l'entrée d'historique. L'ordre FIFO garantit que l'historique est juste même si un deuxième trait commence avant la fin des relectures du premier.
- Avant tout `undo`, `redo`, checkpoint ou libération GL, la file est **vidée** (attente bloquante acceptable : rare et courte).

### 6.5 Changement de calque actif, modification d'un calque inactif
Les composites `below` et `above` sont reconstruits **tuile par tuile** : pour chaque emplacement de tuile non vide, les tuiles des calques concernés sont envoyées une à une dans une tuile de travail GPU et fusionnées dans le composite avec leur mode et leur opacité. La mémoire reste bornée quel que soit le nombre de calques. Durée attendue : quelques centaines de ms pour 10 calques en `2048²` *(à mesurer)*.

### 6.6 Déplacement, zoom et rotation de la toile
Rendu complet de la couche multi-tampons : trois quadrilatères texturés (`below`, `active`, `above`) avec filtrage linéaire. v1 : pas de mipmaps (+33 % de mémoire). Si le crénelage gêne sous 50 % de zoom, prévoir un composite réduit au quart, reconstruit à la demande.

### 6.7 Sélection et transformation (v3)

La sélection suit le modèle du remplissage : opération CPU sur les tuiles du calque, une entrée d'historique par instantanés de tuiles, un enregistrement au journal (`SELECTION_ERASE`, `SELECTION_TO_LAYER`, `TRANSFORM`, voir `RecordCodec.hpp`) qui contient la description complète de la sélection, donc rejouable à l'identique.

- **Voile hors sélection** : dessiné par le moteur (`es_selection_set_veil`, 0,18 sur Android) à partir de la couverture réelle, contour progressif et maillage compris ; affichage seul. GPU : une texture R8 de la taille de la toile tant qu’une sélection existe (4 Mo à 2048², 16 Mo à 4096²), et à chaque image un accès par pixel affiché (quatre sous 100 % de zoom).
- **Masque** : couverture 8 bits par tuile 256×256, calculée à la demande (`engine/src/selection/SelectionMask.*`) : règle non-nul, 8 sous-échantillons verticaux, couverture horizontale exacte, cache LRU de 32 tuiles (2 Mo). Jamais de tampon pleine toile.
- **Transformation** : `begin` n'écrit rien. L'aperçu envoie au rendu les tuiles du calque vidées de la sélection et une texture réduite (≤ 2048 px de côté, texel = 1 ou 2 px) du contenu soulevé, dessinée par le shader d'affichage (bilinéaire par `texelFetch`) par-dessus le calque actif, en Normal et pleine opacité (comme le calque actif ; après `above` en mode final). `commit` recalcule tout sur le CPU, tuile de destination par tuile (`TransformSampler.*`), depuis les pixels d'origine (relus dans les instantanés d'historique pour les tuiles déjà réécrites).
- **Mémoire** (calque 4096² entier) : masque 2 Mo + fenêtre source 4 Mo et pyramide ~1,4 Mo + 4 tuiles de travail 1 Mo + au plus ~4 Mo d'instantanés en RAM (le reste part dans `undo.pack` au fil de l'eau), soit ~13 Mo côté CPU ; GPU : texture d'aperçu 16 Mo au plus.
- **Interface (appli)** : `atelier/SelectionModel` garde la description côté appli (mise à jour seulement après un ES_OK du moteur), `atelier/TransformGesture` recompose la matrice absolue à partir de paramètres (centre, échelles, angle, miroir ; jamais de produit d'incréments), `atelier/SelectionController` orchestre moteur et état Compose. `input/GestureArbiter` a deux modes de plus (`InteractionMode.SELECT` : le lasso n'est jamais un trait, deux doigts naviguent ; `TRANSFORM` : un doigt déplace ou tire une poignée, deux doigts transforment la sélection, tape 2 ou 3 doigts = annuler). L'aperçu demande `es_transform_update` puis un rendu complet, une seule mise à jour en attente. Sortie de l'Atelier, changement de feuillet ou arrière-plan pendant une transformation valident (`commit`).
- **Peindre dans la sélection (partie C)** : la sélection active au début d'un trait ou d'un remplissage le limite jusqu'à sa fin. Le moteur la copie (`strokeSelection_`), calcule sa couverture par tuile (même `SelectionMaskCache`, mêmes octets qu'`effacer`) et la fournit au rendu, **avant** de tamponner, pour les seules tuiles touchées (`RenderBackend::setSelectionActive` / `setSelectionTile`, une fois par tuile et par trait). Le rendu multiplie le masque humide à la fusion (`commitWet`), à l'affichage (`present`, `finalTileBegin`, tampons provisoires dessinés à l'écran seulement) et le coefficient k de l'estompe : wet' = wet × couverture / 255. La gomme, l'aquarelle (couche humide pigmentaire) et les traits passent donc par le même chemin. CPU : tuiles de 64 Ko dans une table ; GPU : texture R8 de la taille de la toile (4 Mo pour 2048², 16 Mo pour 4096²), allouée à la première utilisation, tuiles envoyées par `glTexSubImage2D`, unité 7 ; une tuile jamais fournie compte pour 0. Remplissage : la zone calculée est multipliée par la couverture (alpha recalculé, tuiles hors sélection sans instantané d'annulation). Sans sélection (ou après désélection) aucun code supplémentaire ne s'exécute : mêmes octets qu'avant. **Journal** : STROKE_BEGIN v6 et FILL v3 portent la description complète de la sélection (voir `RecordCodec.hpp`), écrits seulement si une sélection existe ; chaque enregistrement se rejoue seul (point de reprise, frise, rejeu partiel). Choix retenu plutôt qu'un SELECTION_STATE à état.
- **Masque de fusion depuis une sélection** — Le plan `1 << 48` des clés du magasin porte la couverture masquée dans le canal alpha. Les tuiles absentes laissent tout le calque visible et les tuiles entièrement masquées utilisent le stockage uniforme. Le checkpoint passe en v3 quand le magasin ou l’annulation contient ces clés. `LAYER_OP / SetMask` journalise la sélection d’origine, les deltas du magasin permettent l’annulation, et les points de reprise capturent les deux plans. Le calque actif utilise la texture R8 d’écrêtage pour la couverture combinée masque × base d’écrêtage. Les exports ORA et PSD appliquent la couverture au contenu exporté. Les masques de fusion 8 bits de l’évolution 19 ont depuis ajouté l’édition au pinceau (cible Masque) et l’aller-retour PSD par le canal `-2` ; l’export ORA les cuit dans les pixels (issue #29).

- **Checkpoint** : `state.bin` ne porte pas les changements de calque ; l'historique antérieur à la dernière étape « vers un nouveau calque » est abandonné au checkpoint.

---

## 7. Persistance

### 7.1 Fichiers d'un feuillet

```
carnets/<carnet>/<feuillet>/
├── state.bin      métadonnées, calques, index des tuiles, index de l'historique, position du journal
├── tiles.pack     tuiles compressées, en ajout seulement
├── journal.bin    commandes, en ajout seulement, jamais tronqué
├── undo.pack      entrées d'historique déchargées de la RAM
├── assets/        images importées (photos, références), référencées par le journal
└── thumb.png      miniature pour la galerie
```

### 7.2 Journal (`journal.bin`)
Enregistrement : `[longueur:u32][type:u8][seq:u64][charge utile][crc32:u32]`.

Types : `STROKE_BEGIN` (calque, brosse et paramètres complets, couleur, graine aléatoire), `STROKE_SAMPLES`, `STROKE_END`, `STROKE_CANCEL`, `UNDO`, `REDO`, `LAYER_OP` (ajout, suppression, ordre, opacité, mode, visibilité, verrou), `FILL`, `IMPORT` (chemin dans `assets/`), `TRANSFORM`.

- Le journal enregistre les **échantillons déjà filtrés** sortis de l'étage `engine/src/input` (D5). Le rejeu ne dépend donc ni du filtre ni de ses réglages.
- La génération des tampons est **déterministe** : graine aléatoire enregistrée par trait, aucun appel à l'horloge ni à un aléa global.
- Écriture par le thread IO, `fdatasync` à chaque `STROKE_END` (quelques ms sur eMMC, hors du thread GL).
- Le journal **n'est jamais tronqué**, sauf pour une seule chose : à la réouverture, l'enregistrement coupé par un arrêt brutal est retiré avant tout nouvel ajout (sinon les traits suivants seraient écrits derrière lui et deviendraient illisibles). Il sert aussi au timelapse et à l'historique non linéaire. Taille attendue : ~2 à 3 Ko par trait, soit quelques Mo pour un dessin de mille traits.

### 7.3 Checkpoint
Déclenché tous les **50 traits**, toutes les **30 s** d'activité, et à chaque passage en arrière-plan :
1. Vider la file de relecture (§6.4).
2. Ajouter les tuiles modifiées depuis le dernier checkpoint à `tiles.pack`, `fsync`.
3. Écrire `state.tmp` (avec la position `seq` du journal couverte par ce checkpoint), `fsync`, **renommer** en `state.bin`, `fsync` du dossier.

Le renommage est l'unique point de bascule : avant, l'ancien `state.bin` est valide ; après, le nouveau. Aucune coupure ne peut produire un état mélangé.

### 7.4 Récupération à l'ouverture
1. Lire `state.bin` (toujours cohérent).
2. Rejouer les enregistrements du journal dont `seq` est postérieur au checkpoint, en s'arrêtant au premier CRC invalide (écriture interrompue).
3. Perte maximale : le trait qui était en cours au moment de l'arrêt.

### 7.5 Compactage
À la fermeture d'un feuillet, si plus de la moitié de `tiles.pack` est obsolète : réécriture dans `tiles.tmp`, puis bascule par un checkpoint qui pointe vers le nouveau fichier.

### 7.6 Historique
- Entrée = liste de `(clé, ancienne tuile)` avec l'ancienne tuile en `EMPTY`, `UNIFORM` ou bloc LZ4.
- RAM limitée à 8 Mo (§4.2), au-delà déchargée dans `undo.pack`. Limite totale : 200 étapes ou 64 Mo sur disque *(à régler)*, les plus anciennes sont abandonnées.
- L'historique **survit à un arrêt brutal** : la partie antérieure au checkpoint est dans `undo.pack` (indexée par `state.bin`), la partie postérieure est reconstruite par le rejeu.

---

## 8. Cycle de vie

| Événement | Action |
| :--- | :--- |
| `onStart` | recréer le contexte GL si besoin, renvoyer les tuiles du calque actif dans `active`, reconstruire `below` et `above`, restaurer outil, zoom et angle |
| `onStop` | vider la relecture, **checkpoint**, puis libérer textures, contexte GL, pool au-delà de la zone visible et caches. L'appli en arrière-plan ne garde que le document compressé et l'état d'interface |
| Process tué par le système | rien à faire : le dernier checkpoint plus le journal suffisent (§7.4) |
| Perte de contexte GL | même chemin que `onStart` (D6) |
| Fermeture d'un feuillet | checkpoint, compactage éventuel, miniature, libération de sa mémoire |

Aucun service d'arrière-plan, aucune tâche planifiée.

---

## 9. Contrats entre modules

### 9.1 Échantillon (Kotlin → C++, et journal)
Six `float` consécutifs dans un `FloatArray` :

| Champ | Unité |
| :--- | :--- |
| `x`, `y` | pixels de toile (transformation de vue déjà inversée côté Kotlin) |
| `t` | ms depuis le début du trait |
| `pressure` | 0..1, déjà réelle ou simulée |
| `tilt` | radians, 0 = vertical (0 si inconnu) |
| `orientation` | radians (0 si inconnu) |

### 9.2 API C du moteur et interface de rendu

Les deux contrats sont écrits en code et **font foi** :
- **`engine/include/esquisse_engine.h`** : l'API C appelée par Kotlin (JNI). Révisée le 29 nov. 2026 après D5 : le trait reçoit des **échantillons bruts d'écran** (`es_raw_sample`) avec la matrice de vue, et le moteur fait le filtrage et la pression lui-même. Le rendu est fourni à `es_engine_create`.
- **`engine/src/core/RenderBackend.hpp`** : l'interface entre le cœur du moteur et un rendu (CPU de référence pour les tests, GLES 3.0 sur Android, plus tard Metal). Masque humide, fusion, relecture asynchrone, composites tuile par tuile, affichage.

Codes de retour : `0` = succès, négatif = erreur. Aucune exception C++ ne traverse l'API.

Côté Kotlin, `EsquisseEngine` expose les mêmes fonctions en `external fun` et vérifie qu'elles sont appelées sur le thread GL (assertion en debug).

---

## 10. Critères de réussite du test de faisabilité (`SM-T510`)

Le projet continue si **toutes** ces conditions sont remplies :

| Critère | Seuil | Mesure |
| :--- | :--- | :--- |
| Fluidité pendant un trait | 60 images/s sans saut sur 30 s de hachures rapides | `dumpsys gfxinfo` (images lentes < 1 %) |
| Latence perçue | aucune « traîne » visible au doigt *(seuil chiffré à fixer après une première mesure au ralenti 240 i/s)* | vidéo au ralenti d'un téléphone |
| Mémoire | PSS ≤ 200 Mo avec 10 calques et 500 traits en `2048²` | `dumpsys meminfo` |
| Survie à l'arrêt brutal | rien de perdu sauf le trait en cours, historique utilisable | `adb shell am kill` en plein dessin, 20 fois |
| Changement de calque | ≤ 500 ms avec 10 calques | chronométrage dans le moteur |

Si la latence ou la fluidité échouent alors que la mémoire tient, chercher d'abord du côté de `GLFrontBufferedRenderer` sous Android 11 avant de remettre en cause l'architecture.

---

## 11. Journal des décisions

*29 nov. 2026.* Choix faits après la rédaction initiale, avec la mesure ou le test qui les a motivés. Les mesures « SM-T510 » ont été relevées sur la tablette de référence (images filmées ou journaux de l'appli en debug) ; les autres sont des tests sur PC.

- **Contrat v2** (`engine/include/esquisse_engine.h`, `engine/src/core/RenderBackend.hpp`) : l'API C et l'interface de rendu sont étendues aux calques (6 modes de fusion, verrou alpha, écrêtage, mode final), à la symétrie, à la pipette, au remplissage, à l'import d'image, aux fichiers ORA/PNG/JPG/PSD, à l'historique non linéaire et au timelapse. *Mesure : aucune, décision de périmètre pour les phases 2 à 5 ; la couverture est celle des tests `EngineV2Test`, `EngineTest` et `CpuRenderBackendTest`.* Au 29 nov., le JNI de l'appli n'expose encore que les fonctions v1 et les calques de base, et `es_idle` (v2.1) est un bouchon qui renvoie 0 (`engine/src/core/es_idle_stub.cpp`).
- **Masque humide en 16 bits** : en 8 bits, l'accumulation arrondie cessait de progresser avant le plein (~254/255 à flow 0,3, ~245/255 à flow 0,05) ; 16 bits coûtent 4 Mo de plus en `2048²`, pris sur le pool. Test : `CpuRenderBackendTest.LowFlowReachesFullOpacityWith16BitMask` ; budget de l'appli à 14 octets par pixel (`MemoryBudget.kt`).
- **Retournement vertical des tampons de `GLFrontBufferedRenderer`** : l'image du tracé apparaissait en miroir vertical sur SM-T510 ; la matrice de vue est composée avec un retournement `[1 0 0; 0 -1 h; 0 0 1]` pour la couche front (`computeEffectiveCanvasToScreen`, `CanvasSurface.kt`).
- **Regroupement des points par image, rendu demandé une fois par image** : les points arrivés entre deux images sont mis en file, vidés ensemble sur le thread GL, et un seul rendu front est demandé tant que le précédent n'est pas passé (drapeau `frontRequested`) ; la cadence suit donc celle de `GLFrontBufferedRenderer` et de l'affichage. Mesure SM-T510 : latence de rendu de 300–750 ms ramenée à environ 10 ms.
- **`commit()` différé au calme** (400 ms après le lever, `IDLE_COMMIT_DELAY_MS`) : fait à chaque lever, il retardait la première image du trait suivant et le rangement des tuiles relues tombait au début de ce trait. Mesure SM-T510 : première image à 31–36 ms au lieu de 60–90 ms.
- **Prédiction désactivée au doigt** (`USE_MOTION_PREDICTION = false`) : `MotionEventPredictor` est bruité au doigt. Filmé sur SM-T510 : écart-type de la vitesse apparente de la pointe 0,32 px/ms avec prédiction contre 0,10 px/ms sans, et 4 reculs sur un trait de 2 s contre aucun. Gain perdu : environ une image. Révise l'étape 7 du §5 ; le code de prédiction reste en place.
- **Filtre 1€ initialisé sur le premier mouvement réel** : la dérivée du filtre partait de zéro (lissée à 1 Hz) et le trait rampait environ 300 ms derrière le doigt avant de le rattraper. Mesure (`InputStageTest.StrokeStartLagIsSmall`, doigt partant du repos à 0,5 px/ms) : retard de 16 px à 50 ms avant, 8 px après (régime établi : 9 px).
- **Zone morte et montée de pression limitée** : un doigt immobile tremble d'environ 1 px et repassait sur place ; ralentir faisait gonfler la pression simulée. Zone morte de 1 dp, segments de 3 dp minimum pour la détection des sommets (recalage sur le point brut seulement après une pause de plus de 50 ms), pression du premier point plafonnée à 0,6, puis montée de 0,02 par dp parcouru. Tests : `StillFingerWithTremorEmitsNothing`, `HoldDoesNotInflateSimulatedPressure`, `FirstPointPressureFollowsGestureSpeed`. *Mesure chiffrée : aucune, défauts observés sur SM-T510 (zigzag en fin de rond, tas au début).*
- **Attaque du trait selon la vitesse de départ** (3 premiers échantillons, `StrokeBuilder`) : un départ rapide donne une pointe longue et fine, un départ lent un bout rond, jamais plus épais que le corps. Test : `StrokeBuilderTest.AttackShapeDependsOnStartSpeed`. Motif : début de trait épais quelle que soit la vitesse, constaté sur SM-T510 (*pas de chiffre relevé*).
- Le partage d’un bloc froid entre deux clés exige un stockage en ajout seul qui conserve les anciens handles. Les écritures ultérieures attribuent de nouveaux blocs à la clé modifiée.
- **Stockage froid de test borné** : le test de charge du magasin de tuiles montait à 1,2 Go ; le stockage froid en mémoire utilisé par les tests est désormais borné.
