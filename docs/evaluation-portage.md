# Évaluation du portage iOS et ordinateur (Kotlin Multiplatform)

*Évaluation sur dossier (lecture du code et de la documentation des plateformes, 30 nov. 2026). Rien n'a encore été compilé ni mesuré hors Android : les efforts sont relatifs (S, M, L) et les points incertains sont signalés.*

## En bref
Le portage est faisable : le moteur C++ et la logique Kotlin sans dépendance Android portent l'essentiel de la valeur, et l'architecture l'avait prévu (API C `engine/include/esquisse_engine.h`, interface `RenderBackend`, backend CPU déjà présent). Les deux vrais chantiers sont **le rendu GPU** et **la saisie stylet** sur chaque plateforme. Ordre recommandé : **ordinateur d'abord** pour valider le découpage multiplateforme à moindre coût, puis **iPad**, cible la plus utile pour le dessin mais la plus coûteuse.

## État du dépôt
- L'appli est un module Android seul (`com.android.application`, Compose via le BOM AndroidX, `androidx.graphics:graphics-core` pour `GLFrontBufferedRenderer`). `pilmil-core` est déjà multiplateforme (Android + iOS), sans cible ordinateur (JVM) pour l'instant.
- Environ 16 des 43 fichiers Kotlin de `app/src/main/kotlin` importent directement Android (`CanvasSurface`, `UserPreferences`, `TimelapseEncoder`, `PdfNotebookExporter`, `MediaStoreSaver`, `MainActivity`…). Comptage par les imports : les usages indirects (`Context`, ressources `R`) n'y figurent pas.
- Le moteur (`engine/`) ne dépend que de C++17, LZ4 embarqué, zlib et POSIX. Le pont JNI (`app/src/main/cpp/jni/esquisse_jni.cpp`) est le seul lien avec Android. Le backend GLES n'utilise que `GLES3/gl3.h` (PBO, `glFenceSync`), sans EGL.

## Ce qui se porte tel quel
- Tout `engine/` : tuiles, document, journal, brosses, filtre 1€, formats ORA/PNG/JPG. Les en-têtes POSIX sont à vérifier si Windows est visé.
- La logique Kotlin pure, à déplacer en `commonMain` en remplaçant `java.io`/`java.util` là où Kotlin/Native les exige : `input/` (arbitre de gestes, courbe de pression, rééchantillonnage, transformation de vue), `color/`, `library/`, `backup/`, `atelier/`, `prompts/`.

## Ce qu'il faut abstraire (`expect`/`actual`)
| Bloc | iOS | Ordinateur | Effort |
|---|---|---|---|
| Pont moteur (`EsquisseEngine.kt`) | cinterop sur l'API C | JNI existant (ou FFM, JDK 22+) | M |
| Surface de dessin (`CanvasSurface`) | vue UIKit + couche Metal | fenêtre GL | L |
| Conversion des événements (`MotionEventConverter`) | `UITouch` | événements stylet natifs | M |
| Préférences (DataStore) | DataStore multiplateforme | idem | S |
| Enregistrement et PDF | sélecteur de documents, PDFKit | fichiers, PDFBox ou équivalent | M |
| Timelapse (MediaCodec) | `AVAssetWriter` | encodeur externe (à choisir) | M |
| Interface Compose | Compose Multiplatform (migration surtout mécanique) | idem | M |

## Rendu GPU
- **Ordinateur** : porter le backend GLES vers OpenGL 3.3 (shaders très proches, PBO et barrières disponibles), ou passer par ANGLE. Intégrer une surface GL dans Compose Desktop est délicat (superposition Skia/Swing). Effort M. Repli possible : le backend CPU pour valider vite, sans doute trop lent pour l'usage (non mesuré).
- **iOS** : OpenGL ES y est déprécié. Trois voies :
  1. ANGLE sur Metal (maturité sur iOS incertaine) ;
  2. un backend Metal dédié, implémentant `RenderBackend` (shaders MSL, relecture asynchrone par `MTLBuffer`), effort L mais pérenne ;
  3. OpenGL ES natif pour un prototype jetable seulement.
  Recommandation : le backend Metal.
- **Latence** : `GLFrontBufferedRenderer` n'a pas d'équivalent. Sur iOS, `CAMetalLayer` avec les touches coalescées et prédites joue ce rôle ; sur ordinateur, tout dépend de la boucle de rendu (à mesurer).

## Saisie stylet
- **iOS** : UIKit fournit tout (force, altitude, azimut, touches coalescées et prédites, propriétés estimées mises à jour). Il n'est pas établi que Compose iOS expose les touches coalescées et prédites ; le plus sûr est une `UIView` dédiée insérée par `UIKitView`. Effort M.
- **Ordinateur** : AWT/Swing ne donne pas la pression. Options : bibliothèque tierce à évaluer (par exemple `compose-stylus`, support Wacom non vérifié) ou code natif par système (XInput2 sous Linux, `WM_POINTER` sous Windows, NSEvent sous macOS). Effort M à L selon les systèmes visés.

## Risques
- Passage des artefacts Compose AndroidX aux artefacts JetBrains : changements d'API possibles.
- Superposition d'une vue GPU native dans Compose (`UIKitView`, `SwingPanel`) : latence et artefacts non vérifiés.
- Le budget mémoire est calibré pour une tablette Android de 2 Go : `MemoryBudget` devra avoir une politique par plateforme.
- La compilation iOS exige macOS et Xcode.

## Feuille de route proposée
1. **Étape 0 (S)** : faire de `app` un module multiplateforme (`commonMain` + `androidMain`) sans changer le comportement, et y déplacer la logique pure.
2. **Ordinateur** : moteur via le JNI existant, backend OpenGL 3.3 (ou CPU pour démarrer), Compose Desktop. Valide le découpage sans matériel Apple.
3. **iPad** : un court essai Metal + `UITouch` tôt pour lever le risque principal, puis le backend Metal et l'interface.

## Sources
- Compose Multiplatform iOS stable (1.8.0) : https://blog.jetbrains.com/kotlin/2025/05/compose-multiplatform-1-8-0-released-compose-multiplatform-for-ios-is-stable-and-production-ready/
- Nouveautés Compose Multiplatform 1.9 et 1.10 : https://kotlinlang.org/docs/multiplatform/whats-new-compose-190.html, https://kotlinlang.org/docs/multiplatform/whats-new-compose-110.html
- Touches coalescées et prédites, Apple Pencil : https://developer.apple.com/documentation/uikit/getting-high-fidelity-input-with-coalesced-touches, https://developer.apple.com/documentation/uikit/minimizing-latency-with-predicted-touches, https://developer.apple.com/documentation/uikit/handling-input-from-apple-pencil
- compose-stylus : https://klibs.io/project/MohamedRejeb/compose-stylus
- Superposition `SwingPanel` : https://github.com/jetbrains/compose-multiplatform/issues/4934
- ANGLE sur Metal : https://groups.google.com/g/angleproject/c/DkD0rdMQCbM, https://www.github.com/kakashidinho/metalangle/blob/master/src/libANGLE/renderer/metal/README.md
