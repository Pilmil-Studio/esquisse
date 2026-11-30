# Scénario mémoire (SM-T510)

Avant chaque version : rejouer le scénario scripté (feuille 2048², 6 calques, 400 traits déterministes, import de photo, annuler/rétablir ×50, exports PNG et ORA) et vérifier le PSS maximal contre le budget de 200 Mo (`docs/conception.md` §8).

1. Télécharger depuis le dernier run vert de la CI les artefacts `esquisse-debug-apk` et `esquisse-test-apk` (`gh run download`).
2. Brancher la tablette (une seule en adb), puis : `scripts/scenario-memoire.sh app-debug.apk app-debug-androidTest.apk`.
3. Le script n'installe que par `adb install -r` (données conservées) et lance `am instrument` : jamais de désinstallation ni d'effacement.
4. Le relevé arrive dans `bancs/memoire/<date>-<modele>.csv` (+ `.txt` : `dumpsys meminfo`), à valider et à committer avec la version. Colonnes : `etape,pss_ko,natif_ko,graphique_ko,code_ko,duree_ms` ; logcat : tag `EsqMem`.
5. Attention : l'APK de debug n'est pas optimisé, son PSS dépasse celui de la version publiable (114 Mo relevés) ; comparer d'un relevé à l'autre.
