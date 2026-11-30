# Tâches d'implémentation — test de faisabilité (Phases 0 et 1)

Chaque tâche est autonome : l'agent qui la prend n'a pas d'autre contexte que ce fichier, les documents cités et le dépôt.

**À lire avant toute tâche** :
- `../REGLES-SOUS-AGENTS.md` (règles Git, Gradle, licences, rapport final) ;
- `docs/architecture.md` (décisions, threads, contrats : **la référence en cas de doute**) ;
- les sections de `specs/fonctionnalites.md` citées par la tâche.

Ne pas changer un contrat de `docs/architecture.md` §9 dans une tâche : si un contrat pose problème, le signaler dans le rapport final.

## Ordre et parallélisme

```
T1 ──┬── T2 (tuiles) ──────┐
     ├── T3 (journal) ─────┤
     ├── T4 (entrée Kotlin)┼── T6 (rendu + écran) ── T7 (historique, persistance, cycle de vie) ── T8 (banc de mesure)
     └── T5 (brosse) ──────┘
```

T2, T3, T4 et T5 touchent des dossiers disjoints et peuvent tourner en parallèle après T1.

> **État au 28 nov. 2026** : T1 est remplacée par le prototype de ressenti (`app/`). T2 et T3 sont livrées. Après la révision de D5, le filtrage et la pression passent du Kotlin (T4) au C++ : ils font l'objet de **T5a** (`engine/src/input`), et le générateur de tampons de **T5b** (`engine/src/brush`), tous deux repris des réglages du prototype. T4 se réduit à la conversion des `MotionEvent` et à l'arbitrage trait / geste.
>
> **29 nov. 2026** : T5a et T5b livrées. Le moteur avance sans toucher au prototype, sur trois tâches parallèles : **R1** rendu CPU de référence (`engine/src/render_cpu`), **C1** cœur du moteur, soit la partie moteur de T6 et T7 (`engine/src/core` : document, trait, historique FIFO, journal, rejeu, cycle de vie), **A1** écritures disque asynchrones et pool qui rend sa mémoire. Contrats figés : `engine/include/esquisse_engine.h` (API révisée : échantillons bruts) et `engine/src/core/RenderBackend.hpp`. Restent ensuite : le rendu GLES 3.0 et l'intégration dans `app/` (T6), le repli des modes de fusion au-dessus du calque actif, le banc de mesure (T8).

---

## T1 — Squelette du projet

**But** : un projet qui compile, s'installe sur la tablette et affiche un écran vide, avec les modules natifs en place.

**À faire**
1. Premier commit du dépôt (le dépôt n'en a aucun) avec les fichiers de documentation existants.
2. Projet Gradle sur le modèle de `../sillon` : `settings.gradle.kts` avec `includeBuild("pilmil-core")`, sous-module `pilmil-core` (même URL que dans `../sillon/.gitmodules`), `namespace` et `applicationId` = `fr.pilmil.esquisse`, `compileSdk` et `targetSdk` 36, licence MPL-2.0 (fichier `LICENSE` copié de `../sillon`).
3. **minSdk** : vérifier dans la documentation AndroidX (recherche web autorisée pour ce point seulement) le niveau d'API exigé par `androidx.graphics.lowlatency.GLFrontBufferedRenderer` ; fixer `minSdk` à ce niveau, sans descendre sous 29. Écrire le niveau retenu et la source dans le rapport.
4. Manifeste **sans** permission `INTERNET` ; `android:largeHeap` absent ; `<uses-feature android:glEsVersion="0x00030000" android:required="true"/>`.
5. NDK + CMake : une bibliothèque `esquisse` construite depuis `engine/src/**` et `render/src/**` (`file(GLOB_RECURSE)` par dossier, pour que les tâches suivantes ajoutent des fichiers sans toucher au CMake), ABI `armeabi-v7a` et `arm64-v8a`, C++17 avec exceptions activées (pas de `-fno-exceptions`) : le moteur les rattrape toutes à la frontière de l'API.
6. Build **sur PC** séparé pour les tests : `engine/CMakeLists.txt` utilisable seul, GoogleTest récupéré par `FetchContent` (BSD-3), cible `ctest`. Un test trivial qui passe.
7. En-tête `engine/include/esquisse_engine.h` reprenant exactement l'API de `docs/architecture.md` §9.2 (déclarations seulement) ; implémentation vide qui renvoie `-4` partout, pour que l'appli lie.
8. `app/` : une activité Compose qui affiche un fond `#F7F4EE` plein écran.

**Vérification** : `./gradlew :app:assembleDebug` réussit ; `cmake -S engine -B build-host && cmake --build build-host && ctest --test-dir build-host` réussit ; l'APK s'installe sur la tablette branchée (`adb install`) et s'ouvre. `aapt dump permissions` ne montre aucune permission réseau.

**Fin** : les trois vérifications passent, commits faits.

---

## T2 — Pool et magasin de tuiles (C++, `engine/src/tiles/`)

**Référence** : `docs/architecture.md` §4.1, §4.4.

**À faire**
- `TilePool` : emplacements de 256 Ko réservés par blocs de 4 Mo, nombre maximal fixé à la construction ; `acquire()` / `release()` en O(1) par liste libre ; **aucune allocation après la construction**.
- `CompressedArena` : classes de taille 8, 16, 32, 64, 128, 256 Ko, plafond en octets ; compression LZ4 (embarquer `lz4.c`/`lz4.h` dans `engine/third_party/lz4/` avec `LICENSE`, et la licence dans `licences/LZ4-BSD-2.txt`).
- `TileStore` : clé `u64` = `(calque:u16, tx:u16, ty:u16)` ; états `EMPTY`, `UNIFORM`, `HOT`, `WARM`, `COLD`, `GPU_PENDING` ; `write(key, pixels)` détecte `EMPTY` et `UNIFORM` ; `read(key, out)` décompresse si besoin ; épinglage ; éviction LRU `HOT → WARM` puis `WARM → COLD`.
- `COLD` : interface `ColdStorage` abstraite (`put(key, bloc) → handle`, `get(handle) → bloc`) ; fournir une implémentation **en mémoire** pour les tests. L'implémentation fichier est faite en T3.
- `trim(level)` selon §4.4.
- Compteurs atomiques pour `es_mem_stats`.

**Tests sur PC** (au minimum) : aller-retour LZ4 sur tuile vide, uniforme, bruit, dessin au trait synthétique ; détection `EMPTY`/`UNIFORM` ; éviction quand le pool est plein, sans perte de contenu ; une tuile `GPU_PENDING` ou épinglée n'est jamais évincée ; 100 000 écritures/lectures aléatoires sous un budget de 8 emplacements sans fuite (comparer à un modèle de référence simple en `std::map`) ; aucune allocation pendant `write` une fois le pool construit (compteur d'allocation dans le test).

**Fin** : `ctest` passe ; rapport avec le taux de compression mesuré sur les tuiles synthétiques.

---

## T3 — Journal, checkpoints et récupération (C++, `engine/src/doc/`)

**Référence** : `docs/architecture.md` §7.

**À faire**
- Écrivain et lecteur du **journal** : format `[longueur:u32][type:u8][seq:u64][charge][crc32:u32]`, petit-boutiste, types de §7.2. Le lecteur s'arrête au premier enregistrement tronqué ou au CRC invalide, sans erreur.
- `TilePack` : fichier en ajout seulement de blocs de tuile, implémentation fichier de l'interface `ColdStorage` définie en T2 (si T2 n'est pas encore livrée, déclarer l'interface à l'identique : `put(key, bloc) → handle`, `get(handle) → bloc`, handle = position `u64`).
- `state.bin` : sérialisation des métadonnées, des calques, de l'index des tuiles, de l'index de l'historique et de la `seq` couverte ; écriture **atomique** (`state.tmp`, `fsync`, `rename`, `fsync` du dossier).
- Récupération : charger `state.bin`, puis rendre la liste des enregistrements du journal postérieurs à la `seq` (le rejeu lui-même est fait en T7).
- Thread IO interne : file de travaux, `fdatasync` du journal sur `STROKE_END`.
- Compactage de `tiles.pack` (§7.5).

**Tests sur PC** : aller-retour de chaque type d'enregistrement ; journal coupé à **chaque octet** du dernier enregistrement → la lecture rend tous les enregistrements complets précédents ; **injection de panne** dans le checkpoint (arrêt simulé après chaque étape : avant `fsync`, après `state.tmp`, après `rename`) → à la réouverture, l'état est toujours soit l'ancien soit le nouveau checkpoint, jamais un mélange ; compactage sans perte.

**Fin** : `ctest` passe.

---

## T4 — Pipeline d'entrée (Kotlin pur, `app/src/main/java/fr/pilmil/esquisse/input/`)

**Référence** : `docs/architecture.md` §5 et §9.1 ; `specs/fonctionnalites.md` §2 et §3.

**À faire**
- Type `RawSample(x, y, tMillis, pressure, touchMajor, toolType, pointerId)` et convertisseur `MotionEvent → List<RawSample>` incluant **tous** les points historiques (seule partie qui touche aux API Android, à isoler dans un fichier).
- `OneEuroFilter` (implémentation propre d'après l'article de Casiez, Roussel et Vogel, CHI 2012 : ne pas copier de code existant), avec préservation des sommets (§5, point 5).
- `PressureModel` : stylet actif (normalisation par plage + courbe) et simulé (vitesse + surface de contact).
- `GestureArbiter` : machine d'états *provisoire → trait confirmé* ou *→ geste* (fenêtre de 40 ms configurable), sorties : `StrokeBegin`, `StrokeSamples(FloatArray)`, `StrokeCancel`, `StrokeEnd`, `Gesture(Pan/Zoom/Rotate/Undo/Redo)`.
- Sortie au format §9.1 (6 `float` par échantillon, coordonnées de toile : la matrice de vue inverse est un paramètre).
- Tous les seuils dans une classe `InputTuning` avec les valeurs de §5, pour pouvoir les régler sans toucher au code.

**Tests JVM** : le filtre réduit le bruit d'un tracé lent bruité synthétique et ne retarde pas un tracé rapide au-delà d'un seuil ; un angle droit reste un angle (distance au sommet bornée) ; second doigt à 20 ms → `StrokeCancel` puis `Gesture` ; second doigt à 80 ms → trait conservé ; tap à deux doigts → `Undo`, à trois → `Redo`.

**Vérification** : `./gradlew :app:testDebugUnitTest --tests "fr.pilmil.esquisse.input.*"`.

**Fin** : tests passent.

---

## T5 — Générateur de tampons de brosse (C++, `engine/src/brush/`)

**Référence** : `docs/architecture.md` §6.2, §6.3, §7.2 ; `specs/fonctionnalites.md` §4.

**À faire**
- Entrée : échantillons §9.1. Sortie : tableau de `Stamp { x, y, rayon, opacité, angle }` prêt pour un appel instancié.
- Courbe **Catmull-Rom centripète** entre échantillons, puis **rééchantillonnage à abscisse curviligne constante** (espacement = pourcentage du diamètre courant, paramètre de brosse).
- Dynamique : taille et opacité en fonction de la pression par courbes de brosse ; effilement de début (longueur paramétrable) ; **effilement de fin** calculé seulement à `end()`, par une fonction `restampFull()` qui regénère tout le trait.
- Mode incrémental : `add(samples)` rend uniquement les nouveaux tampons depuis le dernier appel, en gardant le dernier segment ouvert (Catmull-Rom a besoin du point suivant).
- Aléa (dispersion, rotation) par un générateur **à graine** (`seed` de `es_stroke_begin`), aucune autre source d'aléa.
- Deux brosses de démonstration : rond doux (opacité gaussienne) et gomme ronde.

**Tests sur PC** : **déterminisme** (même entrée, même graine → tampons identiques au bit près, sur deux exécutions) ; incrémental puis `restampFull()` sans effilement = même ensemble de tampons que le calcul en une fois ; espacement mesuré entre tampons consécutifs à ±5 % de la consigne sur un cercle et sur une spirale ; aucun tampon en double au raccord de deux lots.

**Fin** : `ctest` passe.

---

## T6 — Rendu GLES et écran de dessin

**Dépend de** : T1, T2, T4, T5.
**Référence** : `docs/architecture.md` §3, §6 (sauf §6.4 et §6.5), §9.

**À faire**
- `render/src/` : création des textures `below`, `active`, `wet` (`R8`), `above` à la taille de toile ; shaders de tampon instancié vers `wet` ; recomposition du rectangle modifié avec `glScissor` ; tampons prédits à l'écran seulement ; fusion de `wet` dans `active` à la fin du trait ; gomme en *destination-out*.
- Définir dans `engine` l'interface `RenderBackend` (`docs/architecture.md` §2) et un backend factice pour les tests sur PC ; `render` l'implémente en GLES.
- Implémenter dans `engine` les fonctions `es_engine_create`, `es_gl_init`, `es_gl_release`, `es_stroke_*`, `es_render_front`, `es_render_full`, `es_mem_stats_get` (un seul calque à ce stade).
- `app/.../engine/EsquisseEngine.kt` : JNI, assertion de thread GL en debug.
- `app/.../canvas/` : `SurfaceView` dans Compose par `AndroidView`, `GLFrontBufferedRenderer` ; branchement du pipeline T4 ; gestes zoom, déplacement, rotation à deux doigts (transformation de vue, rendu par `es_render_full`).
- Écran minimal : la toile plein écran, deux curseurs (taille, opacité) sur le bord gauche, un bouton gomme. Textes d'interface dans toutes les langues du dépôt (au départ `values/` en français et `values-en/`).

**Vérification** : build et tests précédents toujours verts ; sur la tablette : tracer, gommer, zoomer et pivoter sans plantage ; `adb shell dumpsys gfxinfo fr.pilmil.esquisse` après 30 s de hachures, nombre d'images lentes dans le rapport.

**Fin** : le trait s'affiche pendant le geste, la fin du trait est effilée, un second doigt posé tout de suite ne laisse pas de point.

---

## T7 — Historique, persistance et cycle de vie

**Dépend de** : T3, T6.
**Référence** : `docs/architecture.md` §6.4, §6.5, §7, §8.

**À faire**
- Anneau de 8 PBO de relecture, file FIFO, états `GPU_PENDING` ; entrées d'historique construites à l'arrivée des relectures ; `es_undo` / `es_redo` (vider la file d'abord) ; déchargement dans `undo.pack` au-delà de 8 Mo.
- Plusieurs calques : `es_layer_*`, reconstruction de `below` et `above` tuile par tuile (§6.5), modes Normal et Produit au minimum, repli de §6.1 si un calque non Normal est au-dessus.
- Persistance : enregistrement de chaque commande au journal, checkpoints (§7.3), **rejeu** à l'ouverture (§7.4) avec le générateur T5.
- Cycle de vie (§8) : checkpoint et libération à `onStop`, reconstruction à `onStart`, réaction à `onTrimMemory` (`es_trim`), restauration de l'outil, du zoom et de l'angle.
- Tap à deux doigts = annuler, à trois = rétablir.
- **Points relevés à la relecture de T2 et T3** :
  - `TileStore` appelle `ColdStorage::put` de façon synchrone, donc sur le thread GL : brancher un `ColdStorage` qui renvoie le handle tout de suite (la position dans `tiles.pack` est connue d'avance) et écrit sur le thread IO, en servant `get` depuis la file d'attente tant que l'écriture n'est pas faite (`docs/architecture.md` §3, règle 2) ;
  - `trim` ne rend pas les blocs du `TilePool` au système : le passage en arrière-plan (§8) doit détruire et recréer le pool, ou `TilePool` doit savoir rendre ses blocs de 4 Mo vides.

**Vérification** :
- tests sur PC, avec le backend factice (`docs/architecture.md` §2) : le rejeu d'un journal synthétique de 200 traits (avec annulations et changements de calque) produit exactement la même séquence d'appels au backend que le tracé direct ; même chose après un arrêt simulé à un point aléatoire puis récupération ;
- sur la tablette : hachage de chaque tuile après le tracé direct = hachage après réouverture et rejeu ;
- sur la tablette : script `tools/kill-test.sh` qui ouvre l'appli, envoie des traits par `adb shell input swipe`, la tue par `adb shell am kill fr.pilmil.esquisse` à un moment aléatoire, la rouvre, et compare une capture d'écran attendue ; 20 itérations sans perte au-delà du trait en cours.

**Fin** : les deux vérifications passent ; temps de changement de calque avec 10 calques indiqué dans le rapport.

---

## T8 — Banc de mesure

**Dépend de** : T7.
**Référence** : `docs/architecture.md` §4.2 et §10.

**À faire**
- `tools/bench-memory.sh` : scénario par `adb shell input` (10 calques, 500 traits, changement de calque, annulations), relevé `dumpsys meminfo fr.pilmil.esquisse` (PSS total, natif, graphique) à chaque étape, sortie CSV dans `bench/`.
- `tools/bench-frames.sh` : 30 s de hachures automatiques, `dumpsys gfxinfo` avant et après (`reset`).
- Écran caché de diagnostic (appui long sur le titre en build debug uniquement) affichant `es_mem_stats` en direct.
- Remplacer les valeurs *(à mesurer)* de `docs/architecture.md` §4.2 par les mesures, en gardant l'estimation entre parenthèses.

**Fin** : tableau §10 rempli avec les valeurs mesurées et le résultat (réussi ou non) de chaque critère.
