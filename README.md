# Esquisse

Application libre de dessin et de croquis sur tablette et mobile (Android), conçue pour être **hors-ligne, sans publicité, sans traceur et sans compte**.

Développée par **Pilmil Studio** (France) — [Site web et installation](https://pilmil-studio.github.io/esquisse/).

## Aperçu

<p>
  <img src="fastlane/metadata/android/fr-FR/images/tenInchScreenshots/1_galerie.png" alt="Galerie des carnets locaux" width="180">
  <img src="fastlane/metadata/android/fr-FR/images/tenInchScreenshots/2_dessin.png" alt="Toile de dessin et curseurs latéraux" width="180">
  <img src="fastlane/metadata/android/fr-FR/images/tenInchScreenshots/3_brosses.png" alt="Sélecteur de brosses" width="180">
  <img src="fastlane/metadata/android/fr-FR/images/tenInchScreenshots/4_couleurs.png" alt="Roue chromatique et palettes" width="180">
  <img src="fastlane/metadata/android/fr-FR/images/tenInchScreenshots/5_atelier.png" alt="Mode Atelier et calques" width="180">
</p>

---

## Pourquoi Esquisse ?

Sur Android, l'offre de dessin se résume souvent à trois impasses :
- Des applications freemium chargées de publicités, d'abonnements et de fonctions sociales intrusives (**ibisPaint X**, **HiPaint**).
- Des portages de logiciels de bureau très complets mais lourds et peu ergonomiques au doigt sur un écran 10" ou avec 2 Go de RAM (**Krita**).
- Des applications libres trop basiques pour l'illustration (**Fossify Paint**, **Pocket Paint**).

**Esquisse** vise le créneau manquant : un **carnet de dessin tactile, léger et souverain**, inspiré des meilleurs codes ergonomiques des tablettes (toile quasi plein écran, gestes directs, curseurs latéraux au pouce) et utilisable **même sur des tablettes modestes sans stylet actif**.

---

## État du projet (pré-1.0, déc. 2026)

Le mode **Carnet** et le mode **Atelier** sont complets et branchés dans l'application (moteur C++17 / OpenGL ES 3.0 et interface Compose), avec travail de fond (`es_idle`), journal continu et reprise après arrêt brutal.

### Fonctionne dans l'appli
- **Trait et brosses** : 7 brosses (crayon, plume, pinceau, marqueur, pinceau doux, aquarelle à mélange pigmentaire approché de Kubelka-Munk, estompe) + gomme, stabilisation 1€ avec préservation des sommets, corde tirée, formes redressées (QuickShape), pression simulée et mode ombrage au doigt.
- **Stylet** : pression et inclinaison avec courbe réglable, gomme arrière, bouton du stylet, mode « stylet uniquement », rejet de paume réglable.
- **Toile et Atelier** : calques (opacité, verrouillage alpha, masques d'écrêtage, 5 modes de fusion), sélection au lasso et transformation, symétrie axiale et radiale, miroir de vue, aperçu niveaux de gris, pipette avec loupe, remplissage intelligent, import photo avec extraction du trait, frise d'historique non linéaire.
- **Bibliothèque & papiers** : carnets et feuillets locaux (portrait, carré, A4, personnalisé), papiers teintés avec grain et grilles (points, carreaux, isométrique, tiers), amorces et « croquis libre » minuté.
- **Formats ouverts & sauvegardes** : import/export OpenRaster (`.ora`), import `.psd`, export PNG/JPEG, export de carnet en PDF multi-pages, timelapse MP4 et archive de journal (`.esqj`), coffre chiffré `.pilmil` (via `pilmil-core`).
- **Souveraineté & sobriété** : français et anglais, aucune permission sauf `VIBRATE`, zéro accès réseau.

### À éprouver plus largement sur matériel réel
- Essais élargis sur différents appareils à stylet actif (pression, inclinaison, gomme arrière) et tablettes modestes (scénario mémoire automatisé sur SM-T510).
- Validation manuelle sur appareil des imports/exports `.ora` et `.psd`.

---

## Principes directeurs

- **Hors-ligne** : aucune permission réseau dans le manifeste, aucune télémétrie, aucun compte tiers. La seule permission de l'APK est `VIBRATE`.
- **Frugalité universelle** : architecture par tuiles et budget mémoire adaptatif pour tourner proprement dès 2 Go de RAM (y compris `armeabi-v7a` / Android 10+), tout en profitant des écrans 120 Hz sur matériel récent.
- **Pensé pour le doigt et le stylet passif** : stabilisation du trait, effilement cinématique (*taper* selon la vitesse) et rejet de paume logiciel.
- **Divulgation progressive** :
  - **Mode *Carnet*** par défaut (épuré, anti-page blanche, 4–5 outils immédiats).
  - **Mode *Atelier*** dépliable en un geste (calques, écrêtage, sélection, symétrie, remplissage, frise, exports).
- **Formats ouverts** : **OpenRaster (`.ora`)** compatible Krita/GIMP, import `.psd`, export PNG/JPEG, PDF et coffre `.pilmil`.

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
- **Mesure** : même optimisation que la release, signée avec la clé de debug, identifiant `fr.esquisse.app.mesure` et nom « Esquisse (mesure) » ; elle s'installe à côté de l'appli de debug sans toucher à ses dessins. Elle garde les journaux `EsqPerf` et `EsqStart` pour relever la latence.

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

