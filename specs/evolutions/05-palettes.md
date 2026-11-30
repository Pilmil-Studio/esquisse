# 5. Palettes personnelles

> Besoin : « Je veux retrouver mes couleurs d'un dessin à l'autre, et garder la palette d'un projet. »

Lire d'abord les [règles communes](README.md). Fonctionnalité **entièrement côté appli**, sans changement du moteur ni du journal.

## Existant
`ui/ColorPopover.kt` propose déjà des couleurs récentes, 4 palettes intégrées (`color/BuiltInPalettes`) et des harmonies. Il manque des palettes qu'on crée, nomme, remplit et garde.

## Comportement
- **Mes palettes**, sous les palettes intégrées dans le popover Couleur. On fait défiler les palettes à l'horizontale ; chacune est une grille de pastilles de 40 dp au moins, 30 couleurs au plus.
- **Créer** : bouton « + Nouvelle palette ». Elle prend le nom « Palette 1, 2… », modifiable par un appui long sur le nom.
- **Ajouter une couleur** : bouton « + » à la fin de la palette, qui ajoute la couleur active. Glisser une couleur récente sur une palette l'y ajoute aussi.
- **Retirer ou réordonner** : un appui long sur une pastille ouvre un petit menu (Retirer, Déplacer à gauche, Déplacer à droite). Pas de glisser-déposer complexe dans cette version.
- **Créer depuis le dessin** : bouton « Palette du dessin ». L'appli extrait jusqu'à 12 couleurs dominantes de l'image affichée (`es_read_composite_patch` sur une vignette d'environ 256 px de côté, puis quantification, par exemple k-moyennes dans l'espace OkLab avec une graine fixe) et crée une palette avec elles.
- **Supprimer une palette** : depuis le menu de son nom, avec un message annulable pendant quelques secondes.
- **Palette du carnet** (optionnel, à faire si c'est simple) : épingler une palette à un carnet pour qu'elle s'ouvre en premier dans ses feuillets.

## Stockage
- Un fichier `palettes.json` dans le stockage de l'appli, versionné (`"version": 1`), écrit de façon atomique (fichier temporaire puis renommage), comme les autres fichiers de la bibliothèque.
- Il est inclus dans la sauvegarde du coffre `.pilmil` (`backup/CarnetBackupVault.kt`) et restauré avec lui.
- **Échange (optionnel)** : export et import d'une palette au format GIMP `.gpl` par le sélecteur du système (SAF). Le format texte est simple ; il est lu par GIMP et Krita.

## Tests (JUnit)
- Ajout, retrait, déplacement et renommage ; limite de 30 couleurs.
- Sérialisation et lecture (y compris un fichier abîmé, ignoré sans planter, avec sauvegarde de l'ancien).
- Extraction des couleurs dominantes sur une image synthétique à 3 aplats : 3 couleurs retrouvées (±2), ordre stable avec la graine.
- Lecture et écriture `.gpl` (aller-retour), si cette partie est faite.

## Critère de fin
CI verte. À essayer sur tablette : création au doigt, lisibilité des pastilles, et palette du dessin sur un vrai dessin.
