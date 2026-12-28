# 3. Image de référence flottante

> Besoin : « Je dessine d'après une photo, et je ne veux pas passer d'une appli à l'autre sans arrêt. »

Lire d'abord les [règles communes](README.md). Cette fonctionnalité est **entièrement côté appli** : la référence n'est jamais un calque, elle n'entre pas dans l'export, le journal ou le timelapse. Seule exception, demandée par l'utilisateur : choisie comme source du tampon de clonage (issue #46), elle est copiée dans un calque masqué en haut de la pile, journalisé comme un import. Ce calque reste dans le document et dans les exports ORA et PSD (masqué) tant qu'il n'est pas supprimé.

## Comportement

**Ouvrir**
- Popover Atelier, section Actions : **Image de référence**, qui ouvre le sélecteur d'images du système (SAF, `ACTION_OPEN_DOCUMENT`, types `image/*`).
- L'image est copiée dans le dossier du feuillet (`reference.jpg`, recompressée si elle dépasse 2048 px de côté) pour ne pas dépendre d'une permission persistante.

**Fenêtre**
- Une fenêtre flottante aux coins arrondis apparaît dans le coin opposé à la main dominante (réglage droitier ou gaucher existant).
- Sa taille par défaut est 30 % de la largeur de l'écran.
- Elle reste au-dessus de la toile, **indépendante du zoom de la toile**.

**Gestes dans la fenêtre**
- Glisser la barre de titre (fine, 32 dp, avec poignée) : déplace la fenêtre, qui s'aimante aux bords.
- Poignée d'angle : redimensionne, de 20 à 70 % de la largeur de l'écran.
- Deux doigts dans l'image : zoom et déplacement **dans** l'image (jusqu'à ×8), sans toucher à la toile.
- Appui long dans l'image : **pipette** sur la référence. Même loupe décalée que la pipette de la toile (`LoupeGeometry`), et la couleur devient la couleur active, ajoutée aux couleurs récentes.
- Bouton **réduire** : la fenêtre devient une pastille de 48 dp, qu'un tap rouvre.
- Bouton **fermer**, qui retire la référence du feuillet après confirmation, avec un message annulable plutôt qu'une boîte de dialogue.
- Curseur d'**opacité** de la fenêtre, de 30 à 100 %, dans un petit menu de la barre de titre.

**Mémorisation**
- La position, la taille, l'état réduit, le zoom et le déplacement dans l'image sont gardés dans `meta.json` du feuillet, comme la vue (`SavedView`).
- La fenêtre réapparaît à la réouverture.

**Pendant le dessin**
- Les gestes commencés sur la fenêtre ne tracent jamais. Les traits commencés sur la toile passent **sous** la fenêtre sans être interrompus.
- La fenêtre s'estompe à 40 % pendant un trait qui passe dessous, comme les barres.

## Mémoire
- Décoder l'image avec `inSampleSize`, pour ne jamais garder plus de 2048 px de côté en mémoire (environ 16 Mo au pire).
- Libérer l'image en arrière-plan et à `onTrimMemory`, puis la recharger au retour.

## Tests (JUnit)
- Calcul de la position aimantée et des bornes de taille.
- Conversion entre un point de la fenêtre et un pixel de l'image, avec zoom et déplacement, pour la pipette.
- Sérialisation et lecture de l'état dans `meta.json`, compatible avec les anciens fichiers sans référence.
- Arbitre des gestes : un toucher dans la fenêtre ne démarre jamais de trait.

## Hors périmètre
Plusieurs références à la fois, référence vidéo, référence prise directement par l'appareil photo (possible plus tard par le même sélecteur).

## Critère de fin
CI verte. À essayer sur tablette : pipette sur la référence, fluidité du zoom dans l'image, et trait qui passe sous la fenêtre.
