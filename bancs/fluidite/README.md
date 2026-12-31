# Fluidité du trait (SM-T510)

Mesure du trait sur tablette : cadence des images, régularité de la pointe, coût du thread UI. Aucune compilation locale.

1. Récupérer l'artefact `esquisse-mesure-apk` du dernier run vert de la CI : `gh run download -R Pilmil-Studio/esquisse -n esquisse-mesure-apk`.
2. Une fois : `pip install perfetto` (Python 3.10 ou plus).
3. Brancher la tablette (une seule en adb), puis : `scripts/mesure-trait.sh app-mesure.apk`.
4. Le script n'installe que par `adb install -r` (appli à part, `fr.esquisse.app.mesure`, vos données ne sont pas touchées) : jamais de désinstallation ni de geste simulé.
5. Ouvrir « Esquisse mesure » sur une feuille, appuyer sur Entrée, puis dessiner 40 s : traits lents réguliers, traits rapides, un long trait d'une seconde ou plus, un geste à deux doigts.
6. La trace arrive dans `bancs/fluidite/<date>-<heure>-<modele>.pftrace` et l'analyse s'affiche (relançable : `python3 -I scripts/analyse-trait.py <trace> --paquet fr.esquisse.app.mesure`).
7. Chaque métrique porte son seuil visé et OK / À REVOIR ; objectif principal : avancée de la pointe p90/p10 <= 1,4.
8. Comparer d'un relevé à l'autre et committer la trace avec la version testée.

## Comparer deux versions

Construire les deux APK depuis des branches qui intègrent cette instrumentation. Utiliser une version de référence et la même version avec le lissage à évaluer. Sur la SM-T510, garder le même niveau de zoom, la même brosse et le même réglage de stabilisation pour chaque APK. Tracer au doigt sur un feuillet vide, puis sur un feuillet chargé. Faire des diagonales lentes, de petits cercles, des angles, des arrêts nets et plusieurs traits courts à la suite. Sur le feuillet chargé, reprendre aussi après une pause d'environ 2,5 s avec un trait continu pour exercer le transfert vers le rendu multi-tampon.

Les compteurs `esq.tipX` et `esq.tipY` suivent le centre du dernier tampon soumis au rendu front pendant un trait libre, prédiction comprise. `esq.firstTipDelayUs` mesure le délai entre le toucher et la première pointe soumise au rendu front pendant que le trait est encore actif. Ce relevé exclut les appuis terminés avant le premier rendu front et les pointes émises par le rendu multi-tampon. Dans Perfetto, rapprocher les reprises lentes des sections `esq.commit`, `esq.drawMulti` et `esq.idle`. Filmer l'écran au ralenti pour vérifier l'affichage effectif, les reculs de la pointe et la traîne aux arrêts.

Vérifier aussi QuickShape, l'annulation et le refus sur calque verrouillé avec le réglage de vibration au toucher actif puis désactivé.

## Comparer le rejet de paume

Dans la variante `mesure`, mettre `paume_contact=0` puis `paume_contact=1` dans `Android/data/fr.esquisse.app.mesure/files/diag.txt` et rouvrir le feuillet à chaque changement. Garder la même sensibilité de paume et les mêmes réglages pour chaque passage. Compter séparément les marques involontaires et les points ou traits courts perdus. Répéter avec le bord de la main posé, des points au doigt, un appui long pour la pipette et un geste à deux doigts. Sur un appareil compatible avec un stylet actif, répéter les points au stylet, paume posée puis levée. L’option expérimentale complète le seuil de taille par l’étalement du contact dans la fenêtre provisoire.

## Plafond physique de 50 ms

Filmer à cadence constante le doigt ou le stylet et l’écran dans le même plan. Garder les fonctions sollicitées actives. À l’attaque, relever la première image du geste puis celle où la pointe apparaît. En mouvement continu, relever le passage du doigt ou du stylet puis celui de la pointe au même repère. Répéter sur toile simple et chargée.

Noter les images en CSV avec l’en-tête `outil,toile,phase,geste,pointe`. Utiliser `doigt` ou `stylet`, `simple` ou `chargee`, `attaque` ou `continu`. Les deux derniers champs sont les numéros d’images de la même vidéo. Pour un relevé à 240 images/s, lancer `python3 scripts/verifier-retard-trait.py releve.csv --images-par-seconde 240`. Le contrôle compare le maximum de chaque scénario, majoré d’une image, au plafond strict de 50 ms. Un scénario manquant empêche la validation. Le contrôle porte sur les événements relevés.
