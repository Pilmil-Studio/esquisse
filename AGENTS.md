# AGENTS.md — Esquisse

Appli de dessin hors ligne pour tablettes modestes (appareil témoin : 2 Go de RAM, armeabi-v7a, Android 11). La latence du trait est la priorité : toute modification du tracé se mesure avant et après.

## Structure

```
app/            appli Android (Kotlin, Compose) ; src/mesure = variante instrumentée ; src/test, src/androidTest
engine/         moteur C++17 (CMake, NDK) : include/ (contrat public esquisse_engine.h), src/, render_gles/, tests gtest
bancs/          bancs de fluidité et de mémoire
specs/          v1, design system, fonctionnalités, evolutions/NN-*.md (une spec par évolution)
docs/           site GitHub Pages + architecture.md, conception.md
scripts/        mesure-trait.sh, analyse-trait.py, scénarios tablette
ROADMAP.md      phases, cases à cocher datées
```

`build-host*/`, `build-release/` : sorties de compilation locales, ne pas les lire ni les committer.

## Vérification

```sh
./gradlew --no-daemon detekt :app:testDebugUnitTest          # ciblé (Kotlin)
cmake -S engine -B build -G Ninja -DCMAKE_BUILD_TYPE=Release && cmake --build build && ctest --test-dir build -E Stress100k   # moteur
```

CI complète (`.github/workflows/ci.yml`) : moteur + `detekt :app:assembleDebug :app:assembleMesure :app:assembleDebugAndroidTest :app:testDebugUnitTest` + contrôle « aucune permission réseau ». Publication : étiquette `vX.Y.Z` (`release.yml`), uniquement sur demande.

## Pièges

- Ne jamais lancer de test moteur lourd sur la tablette (un test de 1,2 Go a fait redémarrer le système).
- Écran de dessin : ne pas lire d'état animé dans le corps d'un composable (recomposition de tout l'écran à chaque trait).
- Les gestes `adb input swipe` et les captures ne reproduisent pas le ressenti au doigt : ne pas déclarer un défaut de tracé corrigé sans essai réel.

## Règles du dépôt

- Hors ligne par principe : aucune permission réseau, aucun traceur, aucun compte, aucune bibliothèque qui en ajoute.
- Données de test fabriquées uniquement, jamais de données réelles d'utilisateur, ni dans les tests ni dans les captures.
- `pilmil-core/` est un sous-module (`git submodule update --init --recursive` avant tout Gradle). Ne pas le modifier depuis ce dépôt : changer `Pilmil-Studio/pilmil-core`, puis faire avancer le sous-module dans un commit dédié (`Sous-module pilmil-core : …`).
- Pas de build complet en local (la machine de dev chauffe) : lancer la tâche de test ciblée ci-dessus, sinon s'en remettre à la CI.
- Ce dépôt est développé avec l'aide d'agents, et c'est assumé ; l'auteur des commits reste le mainteneur : pas de ligne `Co-Authored-By` ni de signature d'outil dans les commits, le code ou les PR.
- Messages de commit en français : `Domaine : ce qui change`.
- Markdown : un paragraphe par ligne.

## Travail à plusieurs agents

- Une tâche = une branche = un worktree frère (`git worktree add ../<dépôt>-<tâche> -b <type>/<tâche>`). Jamais deux agents dans le même dossier ; personne n'écrit directement sur `main`.
- Si `../.orchestration/<dépôt>/TODO.md` existe (fichier hors git, partagé entre worktrees ; `<dépôt>` = nom du checkout principal), le lire avant de commencer, y réserver sa tâche et son périmètre de fichiers, et ne toucher qu'à ce périmètre.
- Une tâche se termine par la commande de vérification (résultat noté dans `TODO.md`) et un commit sur sa branche ; la fusion dans `main` se fait après relecture.
