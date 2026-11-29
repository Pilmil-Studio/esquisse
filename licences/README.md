# Licences des composants tiers

Esquisse est publiée sous licence **MPL-2.0** (fichier `LICENSE` à la racine). Cette liste recense ce qui est
embarqué dans l'application ou utilisé pour la construire.

## Dans l'application

| Composant | Licence | Où |
| :--- | :--- | :--- |
| LZ4 1.11.1 (Yann Collet) | BSD-2-Clause | Code source embarqué dans `engine/third_party/lz4/`, compilé dans la bibliothèque native. Texte : [`LZ4-BSD-2.txt`](LZ4-BSD-2.txt). |
| zlib | licence zlib | Fournie par le système (NDK sur Android, paquet du système sur PC) et liée dynamiquement ; aucun code zlib n'est copié dans ce dépôt. Utilisée pour PNG et ZIP/OpenRaster. |
| `pilmil-core` (Pilmil Studio) | MPL-2.0 | Sous-module `pilmil-core/` : système de design, coffre `.pilmil`. |
| AndroidX (Compose, Activity, Core, DataStore, Graphics, Input) | Apache-2.0 | Dépendances Gradle de `app/`. |
| Bibliothèque standard Kotlin et kotlinx | Apache-2.0 | Dépendances Gradle. |

Aucune police n'est embarquée : l'application utilise les polices du système.

## Pour les tests seulement (non distribué)

| Composant | Licence | Où |
| :--- | :--- | :--- |
| GoogleTest 1.15.2 | BSD-3-Clause | Téléchargé par CMake (`FetchContent`) au moment de construire les tests du moteur ; absent de l'APK. Texte : [`GoogleTest-BSD-3.txt`](GoogleTest-BSD-3.txt). |
| JUnit 4.13.2, AndroidX Test | EPL-1.0 ; Apache-2.0 | Tests Kotlin (`app/src/test`, `app/src/androidTest`) ; absents de l'APK. |
