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
