# Évolutions après la v0.1 : spécifications d'implémentation

Les fonctionnalités qui comptent le plus face aux autres applis de dessin, classées par utilité pour le public d'Esquisse (dessin au quotidien sur une tablette modeste). Chaque fichier est autonome : il peut être confié tel quel à un développeur ou à un agent.

| # | Fichier | Besoin de l'utilisateur | Taille |
|---|---|---|---|
| 1 | [01-selection-lasso.md](01-selection-lasso.md) | « Je veux déplacer, agrandir ou tourner une partie de mon dessin, et colorier sans déborder. » | L |
| 2 | [02-reglages-couleur.md](02-reglages-couleur.md) | « Ma couleur est trop terne : je veux la corriger sans tout repeindre. » | M |
| 3 | [03-image-reference.md](03-image-reference.md) | « Je dessine d'après une photo et je ne veux pas changer d'appli sans arrêt. » | M |
| 4 | [04-brosses.md](04-brosses.md) | « Il me manque le fusain, l'encre, la gouache… et je voudrais régler un peu ma brosse. » | L |
| 5 | [05-palettes.md](05-palettes.md) | « Je veux retrouver mes couleurs d'un dessin à l'autre. » | S |
| 6 | [06-export-psd.md](06-export-psd.md) | « Je veux finir mon dessin dans un autre logiciel sans perdre les calques. » | M |
| 7 | [07-degrade-motif.md](07-degrade-motif.md) | « Je veux un fond en dégradé ou une trame sans y passer une heure. » | M |
| 8 | [08-perspective-texte-animation.md](08-perspective-texte-animation.md) | Publics plus spécialisés : décors, BD, petites animations. | L (3 parties) |
| 9 | [09-calques-complets.md](09-calques-complets.md) | « Dupliquer, fusionner, grouper mes calques, et plus de modes de fusion. » (comble un écart avec la spec) | L |
| 10 | [10-format-toile.md](10-format-toile.md) | « Choisir le format, recadrer, pivoter. » | M |
| 11 | [11-depot-couleur.md](11-depot-couleur.md) | « Glisser la couleur sur une zone. » | S |
| 12 | [12-menu-rapide.md](12-menu-rapide.md) | « Mes actions sous le doigt. » | M |
| 13 | [13-selections-avancees.md](13-selections-avancees.md) | « Rectangle, ellipse, couleur, bord adouci. » | L |
| 14 | [14-deformation.md](14-deformation.md) | « Perspective, maillage, fluidité. » | L |
| 15 | [15-effets.md](15-effets.md) | « Courbes, balance, flous, grain. » | M |
| 16 | [16-aide-au-dessin.md](16-aide-au-dessin.md) | « Traits assistés, grille isométrique. » | S |
| 18 | [18-separation-carnet-atelier.md](18-separation-carnet-atelier.md) | « Carnet simple, Atelier complet, et ma toile intacte entre les deux. » | M |
| 19 | [19-groupes-imbriques-et-masques.md](19-groupes-imbriques-et-masques.md) | « Ranger mes calques en groupes imbriqués, masquer au pinceau sans effacer, retrouver tout en ORA/PSD. » | XL |
| 22 | [22-melange-humide-evolutif.md](22-melange-humide-evolutif.md) | « Mon pinceau se charge en traversant la peinture fraîche, puis se vide. » | M |
| 25 | [25-empatement.md](25-empatement.md) | « Ma peinture a de l’épaisseur sous la lumière. » | M |

Ordre conseillé : 9-A → 1 → 2 → 3 → 5 → 4 → 6 → 11 → 10 → 7 → 9-B/C → 12 → 13 → 15 → 16 → 8 → 14. Les fonctionnalités 2, 3, 5 et 6 touchent des fichiers largement disjoints et peuvent avancer en parallèle de 1 ; 4 et 7 touchent le moteur de brosses et le rendu, à faire l'une après l'autre.

## Règles communes à toutes les specs

**Référence.** Lire d'abord `docs/architecture.md`, `specs/fonctionnalites.md` et `specs/design-system.md`. L'interface suit le design system : pilule supérieure en mode Carnet (5 actions visibles au plus), popover « Atelier » pour les outils avancés, cibles tactiles d'au moins 48 dp, libellés en français simple, sans jargon. Chaque texte de l'interface existe aussi en anglais (`values-en/strings.xml`).

**Moteur.**
- Toute opération qui modifie des pixels passe par le moteur C++ (`engine/`), via l'API C `engine/include/esquisse_engine.h` (nouvelle section datée), puis `esquisse_engine_c.cpp`, le JNI (`app/src/main/cpp/jni/esquisse_jni.cpp`) et `EsquisseEngine.kt`.
- Elle crée **une entrée d'historique** (annuler, rétablir) par deltas de tuiles, sur le modèle de `es_fill`.
- Elle écrit **un enregistrement au journal**, décrit dans l'en-tête de `engine/src/core/RecordCodec.hpp` avec sa version. Le rejeu (reprise après arrêt brutal, frise d'historique, timelapse) doit redonner **exactement** les mêmes pixels que le direct. Les anciens journaux restent lisibles.

**Mémoire.**
- L'appareil de référence a 2 Go de mémoire (Samsung SM-T510) et la toile peut atteindre 4096².
- Jamais de tampon RGBA de la taille de la toile : travailler par tuiles 256×256, ou par bandes comme les exports existants.
- Aucune allocation pendant un tracé.
- Le pic mémoire de chaque opération lourde est estimé dans le compte rendu.

**Hors ligne.** Aucune permission réseau. Les fichiers passent par les sélecteurs du système (SAF), comme l'import photo et les exports actuels.

**Tests.**
- gtest dans `engine/tests/` pour le moteur (rendu CPU, plus GLES sur Mesa quand le rendu GPU change).
- JUnit dans `app/src/test/` pour la logique Kotlin.
- Les tests de rejeu au pixel près sont obligatoires pour toute opération journalisée.

**Vérification.** La CI GitHub (`.github/workflows/ci.yml`) compile et teste le moteur (ctest + GLES Mesa) et l'appli (assembleDebug + tests unitaires). Une fonctionnalité est finie quand la CI est verte sur sa branche et que le compte rendu liste ce qui reste à essayer sur tablette.

**Compte rendu attendu.** Fichiers touchés, API ajoutée, format de journal, choix faits là où la spec laisse la main, pic mémoire, run CI, points ouverts.
