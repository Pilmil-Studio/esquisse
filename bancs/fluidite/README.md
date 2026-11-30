# Fluidité du trait (SM-T510)

Mesure du trait sur tablette : cadence des images, régularité de la pointe, coût du thread UI. Aucune compilation locale.

1. Récupérer l'artefact `esquisse-mesure-apk` du dernier run vert de la CI : `gh run download -R Pilmil-Studio/esquisse -n esquisse-mesure-apk`.
2. Une fois : `pip install perfetto` (Python 3.10 ou plus).
3. Brancher la tablette (une seule en adb), puis : `scripts/mesure-trait.sh app-mesure.apk`.
4. Le script n'installe que par `adb install -r` (appli à part, `fr.esquisse.app.mesure`, vos données ne sont pas touchées) : jamais de désinstallation ni de geste simulé.
5. Ouvrir « Esquisse mesure » sur une feuille, appuyer sur Entrée, puis dessiner 40 s : traits lents réguliers, traits rapides, un long trait d'une seconde ou plus, un geste à deux doigts.
6. La trace arrive dans `bancs/fluidite/<date>-<modele>.pftrace` et l'analyse s'affiche (relançable : `python3 -I scripts/analyse-trait.py <trace> --paquet fr.esquisse.app.mesure`).
7. Chaque métrique porte son seuil visé et OK / À REVOIR ; objectif principal : avancée de la pointe p90/p10 <= 1,4.
8. Comparer d'un relevé à l'autre et committer la trace avec la version testée.
