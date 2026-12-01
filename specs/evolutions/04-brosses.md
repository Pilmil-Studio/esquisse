# 4. Nouvelles brosses, éditeur et brosses personnelles

> Besoin : « Il me manque le fusain, l'encre au pinceau, la gouache, l'aérographe… et j'aimerais régler un peu ma brosse sans devenir ingénieur. »

Lire d'abord les [règles communes](README.md).

## Partie A : quatre nouvelles brosses

Elles s'ajoutent aux presets existants (`engine/src/brush/BrushParams.{hpp,cpp}`, constantes `ES_BRUSH_*`, `ui/BrushPopover.kt`). Chacune a :
- sa plage de taille, comme les brosses actuelles ;
- son style de début et de fin de trait (`EdgeStyle`) ;
- sa réponse à l'inclinaison (`tiltResponse`) ;
- un aperçu de trait réel dans le popover.

| Brosse | Rendu visé | Mécanismes |
|---|---|---|
| **Fusain** | trait large, granuleux, poudreux, qui s'accroche au grain du papier | grain fort lié à la toile (pas au trait), opacité qui monte avec l'insistance (`dwellBoost` élevé), `tiltResponse` 0,9, débuts et fins doux |
| **Encre au pinceau** | plein et délié très marqués, bord net | rayon très sensible à la vitesse et à la pression (plage 0,15–1,0), dureté 0,95, fins effilées, pas de grain |
| **Gouache** | couvrante et mate, légèrement mélangée à ce qui est dessous | dépôt opaque avec une petite part de mélange de la couleur sous-jacente (réutiliser l'estompe / `stampDirect` avec un taux faible), grain léger, bords un peu irréguliers |
| **Aérographe** | nuage très doux qui se construit en repassant | dureté 0, flux faible (0,05–0,15) avec accumulation, grand rayon par défaut, pas d'effilement |

**Moteur**
- Le grain lié à la toile se calcule à partir des coordonnées de toile, pas de la position dans le trait, pour qu'un fusain repassé « accroche » aux mêmes creux. S'il n'existe pas déjà, l'ajouter comme option de brosse (`grainAnchor: Stroke | Canvas`) dans le CPU et le shader.
- Pour la gouache, préciser quel mécanisme est réutilisé et son coût par tampon sur GLES.
- Les nouvelles constantes ne changent pas les valeurs existantes. Les anciens journaux se rejouent à l'identique.

**Performances.** Chaque nouvelle brosse est ajoutée au banc de perf existant (`EnginePerfTest`, `GlesStrokePerfTest`), avec le même budget par image que le pinceau, et l'aquarelle comme borne haute.

## Partie B : éditeur de brosse simple

**Où.** Un appui long sur une brosse du popover Brosses ouvre « Régler la brosse », une feuille compacte.

**Quatre curseurs seulement**, en mots simples :
- **Grain** (0–100 %) ;
- **Dureté du bord** (0–100 %) ;
- **Réaction à la vitesse** (0 = trait constant, 100 = très expressif) ;
- **Effilement** des extrémités (aucun, doux, effilé : les trois `EdgeStyle` hors `Legacy`).

Pendant le réglage, un aperçu de trait réel se met à jour dans la feuille. Un bouton **Valeurs d'origine** remet le preset.

**Mémorisation.** Les réglages sont gardés par brosse dans `UserPreferences`, comme la taille par brosse. Ils sont transmis au moteur au début de chaque trait.

**Journal.** STROKE_BEGIN doit contenir les paramètres **effectifs** quand ils diffèrent du preset : nouvelle version d'enregistrement avec les champs modifiés, ou les paramètres complets. Choisir le plus simple qui garantit le rejeu exact, et documenter.

**Pas d'import de brosses externes** (ABR, Procreate) dans cette version ; seul le format `.esqbrush` de la partie C.

## Partie C : ajouter une brosse simplement

> Besoin : « Je veux ma propre brosse en deux gestes, la garder, et la passer à quelqu'un. »

**Créer**
- Dans le popover Brosses, une tuile **« + Nouvelle brosse »**. Elle duplique la brosse active et ouvre la feuille de réglage (partie B) avec l'aperçu de trait.
- On donne un **nom** (prérempli « Ma brosse 1, 2… ») et on valide. La brosse apparaît dans une section **Mes brosses**, avec son aperçu de trait réel, sa taille et son opacité mémorisées.
- Une brosse personnelle = un **preset de base** (une des brosses fournies) + les 4 réglages de la partie B + la plage de taille du preset. Rien d'autre.
- Appui long sur une brosse personnelle : **Modifier, Renommer, Dupliquer, Supprimer** (avec message annulable). Au plus 24 brosses personnelles.

**Partager**
- **Exporter** une brosse en fichier `.esqbrush` (JSON versionné : `{"version":1,"nom":…,"base":…,"grain":…,"durete":…,"vitesse":…,"effilement":…}`) par le sélecteur du système, et **Importer** un tel fichier. Un fichier abîmé, d'une version inconnue ou aux valeurs hors bornes est refusé avec un message simple, sans plantage. Aucun format externe (ABR, Procreate).

**Stockage**
- `brushes.json` dans le stockage de l'appli, écriture atomique, inclus dans la sauvegarde du coffre `.pilmil`.

**Moteur et journal**
- Pas de nouvelle brosse côté moteur : le trait enregistre les **paramètres effectifs** (partie B), donc supprimer ou modifier une brosse personnelle ne change jamais un dessin déjà fait.

**Côté développeur**
- Ajouter une brosse fournie doit tenir en **une seule entrée** dans une table : côté moteur (`BrushParams.cpp`, identifiant + paramètres) et côté appli (`BrushPopover.kt`, identifiant + nom + plage de taille + aperçu). Factorise pour qu'il n'y ait pas de `when` à compléter ailleurs, et documente la marche à suivre en 5 lignes dans `docs/`.

**Tests** : JUnit pour la sérialisation, les bornes, le fichier abîmé, la limite de 24 et l'import/export ; gtest vérifiant qu'un trait rejoué après suppression de la brosse est identique au pixel près.

## Tests
- Chaque nouvelle brosse : trait de référence rendu sur le CPU, avec des propriétés mesurées :
  - fusain : variance de couverture élevée, et corrélation entre deux traits superposés (grain lié à la toile) ;
  - encre : rapport largeur max / min > 4 sur un trait à vitesse variable ;
  - aérographe : accumulation monotone en repassant ;
  - gouache : couvrance > 0,9 sur un fond contrasté.
- GLES ≈ CPU.
- Rejeu au pixel près avec des réglages modifiés.
- Décodage des anciens STROKE_BEGIN inchangé.
- JUnit : sérialisation des réglages par brosse, et retour aux valeurs d'origine.

## Critère de fin
CI verte et bancs de perf dans le budget. À essayer sur tablette : ressenti de chaque brosse au doigt, avec le mode ombrage pour le fusain, et fluidité de l'aérographe en grand rayon.
