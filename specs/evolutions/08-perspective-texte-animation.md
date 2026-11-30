# 8. Guides de perspective, texte, animation image par image

> Publics plus spécialisés : décors et architecture, BD et affiches, petites animations. Trois parties indépendantes, à livrer séparément.

Lire d'abord les [règles communes](README.md).

## A. Guides de perspective

> « Je dessine une rue, une pièce : je veux que mes lignes filent vers le bon point. »

**Interface**
- Popover Atelier, Guides : **Perspective** à **1, 2 ou 3 points de fuite**.
- Les points de fuite et la ligne d'horizon s'affichent en surimpression légère : rayons fins, discrets, comme les grilles. Ils sont déplaçables par leurs poignées quand le panneau Guides est ouvert, et peuvent se trouver hors de la toile.
- **Aimantation** (interrupteur, activé par défaut quand la perspective est affichée) :
  - au début d'un trait, l'appli observe les 12 premiers px de tracé et choisit la direction la plus proche parmi les rayons des points de fuite, l'horizontale et la verticale ;
  - le trait est ensuite contraint à cette droite tant que le doigt reste appuyé ;
  - un trait dont la direction ne correspond à rien (écart > 20°) reste libre.

**Moteur**
- La contrainte s'applique dans le pipeline d'entrée (`InputStage`), comme la corde tirée : projection des échantillons sur la droite choisie.
- Les échantillons projetés sont ceux qui sont journalisés : le rejeu est exact sans connaître les guides.
- Les guides eux-mêmes sont des options d'affichage (comme `es_set_present_options`), gardées dans `meta.json`.

**Tests**
- Choix de direction : un trait à 3° d'un rayon est aimanté ; un trait à 30° de tous les rayons reste libre.
- Projection exacte sur la droite.
- Rejeu au pixel près.
- JUnit : sérialisation des guides.

## B. Texte

> « Je veux ajouter une bulle de BD, un titre, une légende. »

**Interface**
- Outil **Texte** dans Atelier, Actions. Un tap sur la toile place une zone de texte, et le clavier du système s'ouvre.
- Une feuille compacte propose :
  - la **police** : 4 polices libres embarquées (OFL), dont une manuscrite et une de BD. Pas de police système, pour que le rendu soit identique partout et au rejeu ;
  - la **taille** ;
  - l'**alignement** ;
  - la couleur active.
- La zone se déplace, se redimensionne et se tourne avec les mêmes poignées que la transformation (spec 1).
- **Valider** pixelise le texte sur un **nouveau calque** nommé d'après le début du texte. Le texte ne reste pas modifiable après validation dans cette version : c'est un choix assumé, qui évite un type de calque vectoriel.

**Moteur**
- Rastérisation du texte dans le moteur (bibliothèque C embarquée, par exemple `stb_truetype` : en-tête unique, domaine public ou MIT). Le rendu est identique sur le CPU au rejeu, sans dépendre de la police du système.
- **Journal** : enregistrement TEXT (texte UTF-8, identifiant de police, taille, alignement, matrice, couleur, id du nouveau calque).
- Les polices sont embarquées dans l'APK. La licence est vérifiée et citée dans `docs/` ou dans une page de licences.

**Tests**
- Rendu d'un texte connu : boîte englobante attendue (±1 px), et rejeu au pixel près.
- Texte vide refusé.
- Caractères accentués et emoji (les emoji absents de la police donnent un glyphe de remplacement, sans plantage).

## C. Animation image par image

> « Je veux faire une petite animation de quelques images, avec la pelure d'oignon. »

**Portée volontairement limitée**
- Un feuillet peut être passé en **mode animation** : chaque **image** est un groupe de calques. Dans cette version, une image égale **un calque** de dessin, plus un calque de fond partagé.
- **Pelure d'oignon** : l'image précédente s'affiche teintée en rouge à 30 % et la suivante en vert à 15 %, chacune désactivable.
- **Bandeau des images** en bas : vignettes, ajouter, dupliquer, supprimer, réordonner par menu.
- **Lecture** en boucle à **4 à 24 images par seconde**.
- **Export** MP4 (en réutilisant `TimelapseEncoder`) et GIF animé (encodeur GIF simple, palette par image).

**Moteur**
- Visibilité exclusive de l'image courante, plus les pelures, gérée à la composition. Des options d'affichage suffisent : les calques existent déjà.
- La lecture compose image par image. Une mise en cache des images composées en taille d'écran est bornée par le budget mémoire.
- **Journal** : les changements de structure (ajouter ou supprimer une image) sont des opérations de calque existantes ; le mode animation et la cadence sont gardés dans `meta.json`.

**Tests**
- Composition avec pelures : couleurs et opacités attendues.
- Lecture : ordre des images.
- Export : nombre d'images et durée.
- JUnit : modèle du bandeau.

## Critère de fin (par partie)
CI verte. À essayer sur tablette :
- **A** : aimantation au doigt sans gêner les traits libres ;
- **B** : saisie au clavier et placement ;
- **C** : fluidité de la lecture à 12 images par seconde sur une toile de 2048².
