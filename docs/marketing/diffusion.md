# Diffusion d’Esquisse 1.4.1

[Scripts à tourner pour TikTok, Instagram Reels et YouTube Shorts](scripts-videos-social.md)

[Films verticaux, légendes et descriptions accessibles](videos/README.md)

Brouillons à soumettre séparément après vérification des doublons et des règles de chaque communauté. Les liens vers les guides supposent leur mise en ligne préalable.

## Annuaires

### [AlternativeTo](https://alternativeto.net/)

**Esquisse** · Android · Drawing / Digital Painting · Free · Open source (MPL-2.0)

Sketch offline on an Android phone or tablet using your finger or a stylus. Organize pages in notebooks, work with layers and masks, and export a notebook as a PDF. Move a drawing to a desktop editor with OpenRaster or PSD. No ads, accounts or Internet permission.

[Website](https://esquisse.pilmil.org/en/) · [Google Play](https://play.google.com/store/apps/details?id=fr.esquisse.app) · [Source](https://github.com/Pilmil-Studio/esquisse)

Illustrations à joindre dans l’ordre du geste, depuis le dossier [tablette anglais](captures/tablette/en/) du dépôt. Choisir le dessin, les brosses puis les calques. Proposer Sketchbook et Infinite Painter comme applications comparables.

### [IzzyOnDroid](https://apt.izzysoft.de/fdroid/)

I maintain Esquisse, an offline drawing app for Android 10 and later. Would you consider it for inclusion? The signed APK and its checksum are published with the source release. The application ID is fr.esquisse.app. The repository includes localized Fastlane descriptions and screenshots.

[Signed APK](https://github.com/Pilmil-Studio/esquisse/releases/download/v1.4.1/Esquisse-1.4.1.apk) · [SHA-256](https://github.com/Pilmil-Studio/esquisse/releases/download/v1.4.1/Esquisse-1.4.1.apk.sha256) · [Source at v1.4.1](https://github.com/Pilmil-Studio/esquisse/tree/v1.4.1) · [Metadata](https://github.com/Pilmil-Studio/esquisse/tree/main/fastlane/metadata/android)

### [F-Droid](https://gitlab.com/fdroid/fdroiddata)

Vérifier la présence de fr.esquisse.app dans les demandes existantes. Tester [la recette 1.4.1](fdroid/fr.esquisse.app.yml) avec fdroid lint et fdroid build dans un environnement F-Droid avant toute proposition. Le dépôt utilise le sous-module pilmil-core et un moteur natif. La compilation Android ordinaire ne valide pas cette recette.

## Publications communautaires

### r/androidapps — retour sur le dessin au doigt

**How does drawing with a finger feel on your older Android tablet?**

I develop Esquisse, a free offline sketchbook. I’d like to hear from people who draw without a pressure-sensitive pen. Try drawing three waves with the pencil, one slowly, one at your usual speed and one quickly. Do the curves keep their shape? Does the line lag behind your finger?

If you try it, the tablet model, Android version and the gesture that felt awkward would help. No need to share your drawing.

[Google Play](https://play.google.com/store/apps/details?id=fr.esquisse.app) · [Source and APK](https://github.com/Pilmil-Studio/esquisse/releases/tag/v1.4.1)

### r/fossdroid — échanges entre logiciels

**Moving layered sketches between Android and a desktop with OpenRaster**

I maintain [Esquisse](https://github.com/Pilmil-Studio/esquisse), an MPL-2.0 sketchbook that works offline. I’m interested in how people move drawings between Android and Krita or GIMP. A small test is to draw an outline on one layer, paint on a second layer and export as .ora. Open it on desktop and toggle each layer separately.

Which part of your workflow tends to break first, layer order, masks or blending? A description using a made-up example is enough. [APK and checksums](https://github.com/Pilmil-Studio/esquisse/releases/tag/v1.4.1)

### LinuxFr — journal

**Une seconde vie pour une tablette Android avec un carnet de croquis libre**

Je développe Esquisse en prenant comme appareil de référence une tablette de 2 Go de mémoire. Sur ce type de matériel, un trait en retard se remarque dès qu’on dessine une courbe. Mon exercice de départ tient en trois vagues dessinées à des vitesses différentes.

Le moteur C++ travaille par tuiles. L’application fonctionne sans permission Internet. Pour reprendre le dessin sur ordinateur, j’utilise OpenRaster. On peut [faire l’essai sur une ancienne tablette](https://esquisse.pilmil.org/guides/ancienne-tablette.html), puis masquer et réafficher un calque dans Krita pour contrôler le transfert.

Je cherche des retours sur le geste qui pose problème, par exemple un angle arrondi malgré soi ou une première pointe décalée. Le modèle de tablette et le type de stylet m’aideront à reproduire le cas.

[Code sous MPL-2.0](https://github.com/Pilmil-Studio/esquisse) · [APK signé](https://github.com/Pilmil-Studio/esquisse/releases/tag/v1.4.1)

### Mastodon — exercice illustré

Une île, deux sommets, trois vagues. Je développe Esquisse, un carnet de dessin libre pour Android. Voici un exercice au doigt pour essayer les calques sans stylet et sans compte. Quel geste vous paraît le moins naturel sur écran tactile ?

https://esquisse.pilmil.org/premier-dessin.html

#Dessin #Android #LogicielLibre

Image à joindre séparément [L’île](../img/tuto-couleurs.webp). Texte alternatif proposé « Deux collines tracées à l’encre sombre, entourées de vagues bleues sur le papier clair. »

## Réseaux vidéo courts

- Films verticaux prêts à diffuser avec leurs [légendes et descriptions accessibles](videos/README.md) — [Olivier.mp4](videos/Olivier.mp4), [Relief.mp4](videos/Relief.mp4) et [Atelier.mp4](videos/Atelier.mp4).
- [Vidéo de présentation d’Esquisse](../video/esquisse-presentation.mp4).
- À tourner sur appareil réel — [Dessiner au doigt dans le train](scripts-videos-social.md#dessiner-au-doigt-dans-le-train), [Du mode avion aux calques dans Krita](scripts-videos-social.md#du-mode-avion-aux-calques-dans-krita) et [Ce qu’on a choisi de laisser de côté](scripts-videos-social.md#ce-quon-a-choisi-de-laisser-de-côté).

## Mesurer les retombées

Noter la date, la langue et le lien de chaque publication. Espacer les envois pour pouvoir répondre aux commentaires. Comparer les visites de fiche et les installations par pays aux sept jours précédents dans Play Console. Conserver les effectifs avec les taux et noter les autres changements de la semaine. Une hausse simultanée ne permet pas à elle seule d’attribuer les installations à une publication.
