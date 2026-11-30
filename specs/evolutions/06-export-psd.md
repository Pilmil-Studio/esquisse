# 6. Export PSD avec calques

> Besoin : « Je veux finir mon dessin dans un autre logiciel (Photoshop, Krita, Photopea, ibisPaint…) sans perdre mes calques. »

Lire d'abord les [règles communes](README.md).

## Existant
- `engine/src/formats/PsdReader.{hpp,cpp}` lit les PSD : calques, opacité, modes de fusion. Il sert de référence pour la table des modes de fusion.
- `OraCodec` exporte en OpenRaster par calques ; `es_export_band` et l'export PNG travaillent par bandes.

## Comportement
- Popover Atelier, Actions : à côté de « Exporter ORA », ajouter **« Exporter PSD »**. Le fichier passe par le sélecteur du système (`ACTION_CREATE_DOCUMENT`, `image/vnd.adobe.photoshop`) et prend le nom du feuillet.
- Une barre de progression s'affiche au-delà de 500 ms, et l'export peut être annulé.

## Moteur
API :
```c
int es_export_psd(es_engine* e, const char* path);   /* ou fd, selon ce qu'utilisent les exports existants */
```

**Contenu du fichier**
- PSD version 1, 8 bits par canal, RGB.
- Une **section Calques et masques** : un enregistrement par calque, avec nom (Pascal + `luni` Unicode), opacité, visibilité, mode de fusion, masque d'écrêtage (`clipping`) et verrou alpha (`transparency protected`, si le champ standard existe).
- L'image composée finale (section Image Data) avec le papier, pour les lecteurs qui ne lisent pas les calques.
- Modes de fusion : Normal `norm`, Produit `mul `, Superposition `over`, Éclaircir `lite`, Assombrir `dark`, Écran `scrn`, en suivant la table du lecteur.

**Compression**
- RLE PackBits par ligne et par canal, plus compact que le brut et lu partout.
- Chaque calque est recadré à sa boîte englobante non vide.

**Mémoire et flux**
- Écriture en flux : les tailles de sections sont inconnues à l'avance, donc on écrit des tailles provisoires et on revient les corriger (`pwrite`/`lseek`). On peut aussi calculer les tailles RLE d'abord, dans une première passe par bandes.
- Pas de tampon RGBA pleine toile : un calque est lu par bandes de tuiles, et l'image composée vient de `es_export_band`.
- Pic visé : moins de 8 Mo, quelle que soit la taille de la toile.

**Fichiers lourds.** Le PSD est limité à 30 000 px de côté (largement au-dessus de nos toiles). Ne pas tenter le PSB.

## Tests
- **Aller-retour** : export PSD puis lecture par notre `PsdReader`, pour un document à 4 calques avec opacités, modes, écrêtage et calque masqué. On retrouve les mêmes calques au pixel près, avec les mêmes propriétés.
- **Vérification externe** : comme les tests ORA existants avec Pillow, ajouter un test Python en CI. Utiliser `psd-tools`, à installer dans l'étape CI, pour ouvrir le fichier et vérifier le nombre de calques, les noms, l'opacité, la visibilité et la composition (écart moyen faible).
- Toile 4096² avec un seul petit calque : fichier petit (recadrage), pic mémoire mesuré dans le test si l'outil de mesure existe.
- Annulation en cours d'export : aucun fichier partiel laissé à la destination finale.

## Critère de fin
CI verte, y compris la vérification `psd-tools`. À essayer : ouvrir l'export dans Krita, GIMP ou Photopea, et le réimporter dans Esquisse sur tablette.
