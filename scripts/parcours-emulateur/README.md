# Parcours de tests d'interface sur émulateur

Suite de tests d'interface scriptée en Python (bibliothèque standard uniquement) pilotant Esquisse via `adb` et une sonde `UiAutomation` persistante (`Sonde.java`). La sonde évite le coût de `uiautomator dump` (quelques dizaines de millisecondes par lecture au lieu de 2 s) et permet les gestes multi-doigts (annuler à 2 doigts, rétablir à 3 doigts, pincement).

## Prérequis

Un émulateur ou un appareil Android connecté (`adb devices`), avec l'APK débogable installé (`fr.esquisse.app`), ainsi que `ANDROID_HOME` (ou `ANDROID_SDK_ROOT`) et `javac` pour compiler `Sonde.java` une seule fois dans `/data/local/tmp/`.

## Utilisation

```sh
python3 scripts/parcours-emulateur/parcours.py
python3 scripts/parcours-emulateur/parcours.py --liste
python3 scripts/parcours-emulateur/parcours.py --filtre 02_dessin,04_calques
python3 scripts/parcours-emulateur/parcours.py --installer app/build/outputs/apk/debug/app-debug.apk
```

En cas d'échec, une capture d'écran PNG et un résumé de l'arbre d'interface sont enregistrés dans `/tmp/esquisse-parcours/` (modifiable avec `--sortie`). L'option `--arret-echec` interrompt la suite dès le premier échec.

## Scénarios couverts

- `01_onboarding` : réinitialisation, écran d'accueil, arrivée sur la toile.
- `02_dessin_gestes_annuler` : tracé (vérifié par diff pixels), annuler/rétablir par boutons et gestes 2/3 doigts, bascule rapide gomme/brosse, pincement.
- `03_brosses_et_couleurs` : changement de brosse, création d'une brosse personnalisée, panneau couleur (harmonie, palette) et tracé.
- `04_calques_studio` : ajout de calque, tracé, visibilité (vérifiée par diff pixels), duplication et suppression.
- `05_toile_guides_et_recreation` : grille isométrique, symétrie radiale (vérifiée par diff pixels côté opposé), recréation d'activité par changement de police (`font_scale`).
- `06_remplissage_et_degrade` : remplissage et dégradé (vérifiés par diff pixels).
- `07_selection_et_transformation` : sélection au lasso, transformation, miroir horizontal, application et désélection.
- `08_texte_et_fluidite` : pose d'un calque texte (saisie + police) et outil Fluidité.
- `09_historique_et_variantes` : frise d'historique, navigation d'étapes, création d'une variante et contrôle de sa toile.
- `10_animation` : ajout d'image, tracé, pelure d'oignon, suppression d'image et fermeture.
- `11_parametres_et_guide` : onglets des paramètres Studio et guide utilisateur depuis la galerie.
- `12_galerie_carnets_persistance` : dé d'inspiration, recherche, nouveau carnet, nouvelle feuille et persistance après relance à froid.
- `13_brosses_exhaustif_et_editeur` : brosses variées (marqueur, aquarelle, aérographe, fusain, estompe) et éditeur de brosse personnalisée.
- `14_couleurs_palettes_et_pipette` : création de palette personnelle, extraction depuis le dessin et pipette par appui long.
- `15_calques_avances_groupes_masques` : verrouillage alpha (bloque le tracé sur calque vide), verrouillage calque, masque de calque, mode de fusion et groupe.
- `16_selection_modes_et_masque` : cas limite sans sélection, sélection rectangle/contour, inversion, agrandir/rétrécir, transformation 4 coins/maillage/miroir V et copie.
- `17_reglages_image_motifs_clonage` : motifs (points), réglages d'image (onglets de base, courbes, flous, détails) et tampon de clonage.
- `18_guides_perspective_miroir_et_toile` : règle, perspective, aperçu motif raccordable et miroir horizontal de la toile.
- `19_variantes_cycle_complet` : panneau Variantes, comparaison en transparence et bascule entre versions.
- `20_historique_vide_et_gomme_trait` : historique sur feuille vierge (0 étape) et gomme de trait sur la toile.
- `21_croquis_libre_quickmenu_langue_apropos` : QuickMenu, croquis libre minuté, boîte À propos et mode Stylet uniquement (vérifie le blocage au doigt).
- `22_exports_et_coffre_pilmil` : exports PNG et JPG dans `Pictures/Esquisse` et validation des phrases secrètes du coffre `.pilmil`.
- `23_galerie_edge_cases_et_formats` : format personnalisé carré, recherche sans résultat et lancement d'un croquis depuis le dé d'inspiration.
- `24_edge_cases_robustesse_et_permissions` : contrôle zéro permission `INTERNET`, traits près des bords, rafale annuler/rétablir et rotation paysage/portrait.
