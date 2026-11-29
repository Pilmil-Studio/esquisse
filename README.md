# Esquisse

Application libre de dessin et de croquis sur tablette et mobile (Android), conçue pour être **hors-ligne, sans publicité, sans traceur et sans compte**.

Développée par **Pilmil Studio** (France).

---

## Pourquoi Esquisse ?

Sur Android, l'offre de dessin se résume souvent à trois impasses :
- Des applications freemium chargées de publicités, d'abonnements et de fonctions sociales intrusives (**ibisPaint X**, **HiPaint**).
- Des portages de logiciels de bureau très complets mais lourds et peu ergonomiques au doigt sur un écran 10" ou avec 2 Go de RAM (**Krita**).
- Des applications libres trop basiques pour l'illustration (**Fossify Paint**, **Pocket Paint**).

**Esquisse** vise le créneau manquant : un **carnet de dessin tactile, léger et souverain**, inspiré des meilleurs codes ergonomiques des tablettes (toile quasi plein écran, gestes directs, curseurs latéraux au pouce) et utilisable **même sur des tablettes modestes sans stylet actif**.

---

## État du projet (version 0.1.0, 29 nov. 2026)

Version de travail, pas encore publiée. Le trait, la navigation et la bibliothèque de carnets sont utilisables ; une partie du moteur est écrite et testée mais **pas encore branchée à l'interface** (voir « Pas encore dans l'interface »).

### Fonctionne dans l'appli
- **Trait** : crayon, plume, pinceau et gomme (taille, opacité), filtre de lissage 1€, effilement selon la vitesse, pression simulée au doigt, rendu GLES 3.0 à faible latence (`GLFrontBufferedRenderer`).
- **Stylet** : pression, inclinaison, gomme arrière, bouton du stylet, mode « stylet uniquement », rejet de paume réglable.
- **Toile** : zoom, déplacement et rotation à deux doigts ; annuler (tap à 2 doigts) et rétablir (tap à 3 doigts), historique par tuiles compressées (LZ4) ; journal d'écriture et récupération après arrêt brutal (testée sur PC).
- **Bibliothèque** : carnets et feuillets locaux (portrait, carré, A4, format personnalisé), miniatures, renommer, dupliquer, supprimer.
- **Couleurs** : palettes, harmonies, couleurs récentes.
- **Démarrage** : onboarding (main, outil, bac à sable de gestes), idées de croquis, amorce effaçable, « croquis libre » minuté (2, 3 ou 5 min).
- **Coffre `.pilmil`** : sauvegarde chiffrée d'un carnet par phrase secrète et restauration (via `pilmil-core`).
- **Mémoire** : budget calculé sur la RAM disponible, réaction à `onTrimMemory`.
- Français et anglais ; aucune permission sauf la vibration ; aucun accès réseau.

### Pas encore dans l'interface
Le moteur (`engine/`) sait faire, avec des tests, ce que l'interface n'expose pas encore :
- calques (opacité, verrou alpha, écrêtage) et 6 modes de fusion ; symétrie ; remplissage ; pipette et loupe ; corde tirée et redressement de formes ;
- import d'image et extraction du trait ; export ORA, PNG, JPG ; import ORA et PSD ; historique non linéaire (frise) ; rejeu timelapse ;
- brosses feutre, pinceau doux, aquarelle et estompe : elles figurent dans le menu, mais l'appli ne branche que les quatre brosses de base (feutre dessine comme la plume, les trois autres comme le pinceau) ;
- teinte du papier et grille : choisies à la création du feuillet et enregistrées, mais pas encore appliquées à la toile.

L'encodeur MP4 du timelapse (`app/.../timelapse/`) et l'export PDF (`app/.../export/`) existent aussi dans l'appli, sans commande pour les lancer. Le détail est dans [`ROADMAP.md`](ROADMAP.md). Le travail de fond par tranches (`es_idle`) est un bouchon qui ne fait rien.

---

## Principes directeurs

- **Hors-ligne** : aucune permission réseau dans le manifeste, aucune télémétrie, aucun compte tiers. La seule permission de l'APK est `VIBRATE`.
- **Frugalité universelle** : architecture par tuiles et budget mémoire adaptatif pour tourner proprement dès 2 Go de RAM (y compris `armeabi-v7a` / Android 11+), tout en profitant des écrans 120 Hz sur matériel récent.
- **Pensé pour le doigt et le stylet passif** : stabilisation du trait, effilement cinématique (*taper* selon la vitesse) et rejet de paume logiciel.
- **Divulgation progressive** :
  - **Mode *Carnet*** par défaut (épuré, anti-page blanche, 4–5 outils immédiats).
  - **Mode *Atelier*** dépliable en un geste. Aujourd'hui il ne contient que les réglages de stylet, de main et de vue et le « croquis libre » ; calques, écrêtage et symétrie sont prévus (moteur prêt).
- **Formats ouverts** *(objectif ; le moteur les écrit et les lit, l'interface ne les propose pas encore)* : **OpenRaster (`.ora`)** compatible Krita/GIMP, import PSD, export PNG/JPG.

---

## Documentation du projet

- [Feuille de route (`ROADMAP.md`)](ROADMAP.md)
- [Spécification des fonctionnalités (`specs/fonctionnalites.md`)](specs/fonctionnalites.md)
- [UX & Onboarding première utilisation (`specs/ux-onboarding.md`)](specs/ux-onboarding.md)
- [Dossier de conception & recherche (`docs/conception.md`)](docs/conception.md)
- [Architecture du moteur (`docs/architecture.md`)](docs/architecture.md)
- [Tâches du test de faisabilité (`docs/taches-phase1.md`)](docs/taches-phase1.md)

---

## Construire

Prérequis : JDK 17 ou plus, SDK Android avec le NDK `28.2.13676358` et CMake `4.1.2` (`local.properties` : `sdk.dir`). Le dépôt inclut `pilmil-core/` comme build composite.

```sh
./gradlew :app:assembleDebug          # APK de debug (avec journaux de diagnostic)
./gradlew :app:testDebugUnitTest      # tests Kotlin (JVM)
./gradlew :app:assembleMesure         # variante de mesure, voir ci-dessous
RELEASE_KEYSTORE=/chemin/cle.jks RELEASE_STORE_PASSWORD=… RELEASE_KEY_ALIAS=… \
  ./gradlew :app:assembleRelease      # APK release (R8, ressources réduites), signé par votre clé
```

- **Release** : la clé n'est jamais dans le dépôt ; sans `RELEASE_KEYSTORE`, `assembleRelease` s'arrête avec un message explicite. `RELEASE_KEY_PASSWORD` est facultatif (par défaut, le mot de passe du keystore). `ESQUISSE_VERSION_CODE` et `ESQUISSE_VERSION_NAME` remplacent la version par défaut. Aucun journal de diagnostic en release.
- **Mesure** : même optimisation que la release, signée avec la clé de debug, identifiant `fr.pilmil.esquisse.mesure` et nom « Esquisse (mesure) » ; elle s'installe à côté de l'appli de debug sans toucher à ses dessins. Elle garde les journaux `EsqPerf` et `EsqStart` pour relever la latence.

### Tests du moteur (C++17, sur PC)

Le moteur n'a aucune dépendance Android ni GL ; les tests utilisent GoogleTest (téléchargé par CMake) et, pour le rendu GLES, EGL sans écran (Mesa). Commandes de `engine/CMakeLists.txt` :

```sh
CM=~/Android/Sdk/cmake/4.1.2/bin
$CM/cmake -S engine -B build-host -G Ninja -DCMAKE_MAKE_PROGRAM=$CM/ninja
$CM/cmake --build build-host && $CM/ctest --test-dir build-host --output-on-failure
```

Sans EGL/GLES sur la machine, ajouter `-DESQUISSE_BUILD_GLES=OFF` à la première commande.

---

## Architecture

- `app/` : application Kotlin / Compose (bibliothèque, onboarding, gestes, canevas `GLFrontBufferedRenderer`) et pont JNI (`app/src/main/cpp/jni/`), qui n'expose que l'API v1 du moteur.
- `engine/` : moteur C++17 sans dépendance Android (tuiles 256×256, historique, journal, rendu CPU de référence, formats), `engine/render_gles/` : rendu GLES 3.0 ; API C dans `engine/include/esquisse_engine.h`.
- `pilmil-core/` : design system et coffre `.pilmil` partagés avec les autres applis Pilmil Studio.
- Détail des choix, des contrats et du journal des décisions : [`docs/architecture.md`](docs/architecture.md) ; budget mémoire et conception : [`docs/conception.md`](docs/conception.md).

## Licence

MPL-2.0 (voir [`LICENSE`](LICENSE)). Composants tiers : [`licences/`](licences/README.md).

