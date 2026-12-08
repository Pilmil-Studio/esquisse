# Croquis de démonstration

Dessins des visuels de la fiche Play, tracés par le vrai moteur (vraies brosses, vrai papier) à partir de traits générés par programme : rien n'est peint à la main ni importé.

`olivier.py` et `paysage.py` écrivent un fichier de traits (format décrit en tête de `croquis.cpp`). `croquis` le rejoue dans le moteur, avec le rendu GLES de l'appli sur Mesa sans écran, puis exporte le feuillet en PNG et en OpenRaster.

```sh
cmake -S scripts/croquis -B build-croquis -G Ninja -DCMAKE_BUILD_TYPE=Release && cmake --build build-croquis
python3 scripts/croquis/olivier.py > /tmp/olivier.txt
build-croquis/croquis /tmp/olivier.txt /tmp/doc-olivier docs/marketing/croquis/olivier.png docs/marketing/croquis/olivier.ora
```

Pour les captures tablette : importer les `.ora` de `docs/marketing/croquis/` dans l'appli (Importer), puis capturer les écrans dessin, brosses, couleurs et calques sur ces feuillets.
