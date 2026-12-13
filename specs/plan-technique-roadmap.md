# Plan technique des chantiers restants

Base relue le 4 décembre 2026 sur `main` (`36b53be`). Ce document propose les choix d’implémentation et les critères de livraison de la [feuille de route](../ROADMAP.md). Les prototypes conditionnels sont signalés dans leurs lots.

Le [plan détaillé du trait](roadmap-trait.md) précise les mesures du lot 1 et les conditions de déploiement des optimisations de rendu.

## Ordre de réalisation

| Lot | Première livraison | Dépendances |
| --- | --- | --- |
| 1. Stabilisation et validation | Mesures de référence sur la SM-T510, puis PR de sélection et corrections issues des essais | Peut démarrer immédiatement |
| 2. Parcours, sélection et variantes | Découverte de l’Atelier, voile hors sélection, remise à plat du parcours Variantes | Le voile suit les corrections géométriques. La découverte et les variantes peuvent avancer en parallèle |
| 3. Papier et brosses | Aperçu et exports du papier, évaluation de la gomme douce, pointes plate et carrée | Mesures de référence pour les changements de rendu ou de tracé |
| 4. Groupes et masques | Visibilité, ordre et opacité des groupes, puis masques de fusion créés depuis une sélection et peinture du masque | Contrat de composition commun. Livrer séparément du format d’échange |
| 5. Gomme de traits sur la toile | Prototype de sélection du trait après validation du retrait dans la frise | Rejeu borné, sémantique de verrouillage et tests de l’historique |

Dans chaque PR touchant le format natif, vérifier l’ouverture des anciens feuillets, la réouverture après checkpoint, la reprise après interruption, l’annulation et le rejeu complet. Comparer les sorties CPU et GLES et les exports concernés sur des dessins synthétiques. Pour tout changement sur le chemin du trait, mesurer avant/après et suivre le [banc mémoire](../bancs/memoire/README.md) sur la SM-T510 (budget de 200 Mio PSS dans son scénario). Utiliser la CI Android et moteur du dépôt.

## 1. Stabilisation du trait et de la sélection

- **Doigt.** Reprendre `CanvasSurface`, son rééchantillonnage et sa prédiction, puis `InputStage` et le lissage natif. Comparer deux APK instrumentés issus d’une même base en conservant zoom, brosse et stabilisation. Sur feuillet vide puis chargé, mesurer le ratio p90/p10 de l’avancée de la pointe (cible ≤ 1,4), le premier tampon et la cadence. Vérifier au ralenti les angles, arrêts, appuis très courts et reprises après pause, y compris les cas absents de la métrique front-buffer. Utiliser les interrupteurs de diagnostic pour isoler rééchantillonnage et prédiction. [Protocole](../bancs/fluidite/README.md)
- **Stylet.** Vérifier les échantillons courants et historiques dans `MotionEventConverter` et l’arbitrage dans `GestureArbiter`. Normaliser la pression avec la plage de l’outil et tester les plages manquantes ou dégénérées. Vérifier l’inclinaison, l’orientation, la courbe de pression, le bouton latéral, la gomme arrière et la reprise après rejet de paume sur les appareils S-Pen, USI et EMR disponibles. Ajouter des tests ciblés aux écarts constatés. Consigner les capacités vérifiées par appareil.
- **Transformations.** Relire ensemble la projection du cadre (#14), le maillage en direct (#15) et les poignées (#17). Réutiliser la transformation toile-écran et son inverse pour le cadre, le toucher et le rendu. Tester rotation, miroir, zoom, annulation et transition affine vers maillage, avec points synthétiques puis au doigt. Fusionner projection et aperçu avant les poignées. [PR en cours](https://github.com/Pilmil-Studio/esquisse/pulls)
- **Règle et guides.** Vérifier l’outil existant avant d’étendre l’aimantation de la grille. Exercer l’accroche en début de trait et la bascule vers le trait libre, puis vérifier que la projection précède la symétrie et que le journal rejoue les points projetés. [Spécification des aides](evolutions/16-aide-au-dessin.md)

## 2. Parcours, sélection et variantes

### Onboarding et accès aux outils

- Reprendre `OnboardingScreens`, `GalleryScreen`, `SketchScreen` et les panneaux existants. Écrire un scénario instrumenté qui crée un feuillet, trace, retrouve la galerie, tue le processus puis rouvre le dessin. Vérifier que le passage Croquis ↔ Atelier conserve zoom, position, outil et couleur, ainsi que le calque ciblé dans l’Atelier. Déclencher le retour « enregistré » après la confirmation d’écriture du moteur. Couvrir portrait et paysage sur téléphone et tablette, texte système agrandi, main gauche et main droite.
- Rejouer les PR #18 à #20 et #22 à #24 sur `main` actuel. Vérifier les interactions avec les dossiers de calques, la barre compacte et l’entrée Gomme de traits. Réutiliser les réglages existants pour le menu rapide, la persistance de l’astuce et les glissers. Vérifier que l’accès aux Aides au trait et au mode de fusion conduit au réglage existant. [Inventaire #19](https://github.com/Pilmil-Studio/esquisse/pull/19)
- Faire tester le parcours Carnet à cinq personnes sans aide orale et les actions courantes de l’Atelier à des personnes qui utilisent déjà les calques. Relever les erreurs et les allers-retours sur une grille manuelle. Viser quatre réussites sur cinq pour les tâches de la feuille de route et un premier trait en moins d’une minute pour quatre personnes sur cinq. Prioriser les raccourcis récurrents à partir de ces observations. [Critères P1 à P4](../ROADMAP.md#priorités-produit--ergonomie-découverte-et-mode-atelier)

### Voile hors sélection

- Utiliser la couverture calculée par `SelectionMask` dans une passe d’affichage de la toile. Appliquer le voile selon l’inverse de la couverture, y compris pour le contour progressif, et limiter la passe à la feuille. Réutiliser les tuiles tant que la sélection reste stable. Pendant une transformation, appliquer le même repère et le même échantillonnage de masque que l’aperçu du contenu. L’overlay Compose garde le contour et les poignées.
- Tester lasso, baguette, inversion, ajouts et retraits, petits contours, feather, rotation, miroir, zoom et désélection. Sur un dessin clair et un dessin sombre, comparer les pixels à l’intérieur et les exports avec et sans voile. Mesurer le coût sur la tablette témoin. [Spécification de la sélection](evolutions/01-selection-lasso.md)

### Variantes de feuillet

- Garder `VariantsPanel`, `SheetOrganizer.variantTree` et les identifiants de `FeuilletMeta`. Faire converger les entrées « Créer une variante ici » et « depuis cette étape » vers `SheetOps.createVariantSheet` et la création native au point de reprise choisi. Passer explicitement l’étape, afficher l’origine et le feuillet actif, et persister le dernier feuillet ouvert par carnet avec repli vers son original s’il est supprimé.
- Initialiser le nouveau feuillet à partir des métadonnées relues au moment de la création. Copier les réglages de papier en plus de la teinte et de la grille déjà transmises. Filtrer les propriétés liées aux calques sur les identifiants présents à l’étape choisie. Publier la variante après réussite du fork natif et nettoyer une création interrompue. Pour l’adoption, qui réécrit deux métadonnées aujourd’hui, ajouter une intention récupérable et sérialiser l’opération dans le carnet avant de mettre à jour l’arbre.
- Tester créer, renommer, comparer, adopter, supprimer et rouvrir dans un même carnet, y compris l’interruption entre les deux écritures d’adoption. Vérifier que les fichiers et l’annulation des variantes sont indépendants. Mesurer le coût disque à plusieurs points de reprise avant de proposer un partage de données. Réévaluer comparaison côte à côte et transfert de calque après les essais.

## 3. Papier, gomme douce et brosses

- **Papier.** Réutiliser `AtelierController`, `FeuilletMeta.paperTexture` et `paperGrain`. Mettre à jour les options d’affichage pendant le glissement, enregistrer le réglage final et proposer la remise aux valeurs par défaut. Partager les paramètres et le repère toile du motif entre l’affichage et la composition CPU par bandes de `EngineV2.cpp`. Proposition de contrat d’export à valider avec les fixtures des formats. PNG avec papier et PDF reprennent le grain du fond. PNG transparent conserve l’alpha de la composition. OpenRaster conserve les calques et reçoit le papier comme couche de fond dédiée si l’option papier est retenue pour ce format. Les tampons des brosses gardent leur grain propre.
- **Gomme douce.** Comparer la gomme standard à faible opacité et la gomme mie de pain sur un aplat et un dessin texturé. Mesurer l’alpha après une touche puis sur des passages répétés. Réutiliser les paramètres de bord, d’opacité et de grain existants et ajouter un réglage seulement si la comparaison montre un manque reproductible. Vérifier le verrou alpha et la lecture des brosses enregistrées.
- **Pointes plate et carrée.** Généraliser le choix de pointe de la #28 avec un identifiant stable dans l’éditeur, les fichiers `.esqbrush` et le journal. Reprendre `FlatBristles` et `SquarePastel` du moteur CPU, porter leurs formules dans les chemins GLES de dépôt, d’aperçu provisoire et de mélange direct. Partager les bornes conservatrices du tampon orienté entre invalidation, journal et clipping des tuiles pour couvrir les coins. Tester les diagonales aux frontières de tuiles, l’ancien préréglage rond et le rejeu des fichiers existants. [Spécification des brosses](evolutions/04-brosses.md)
- **Mélange humide persistant.** Prototyper un état d’humidité séparé du pigment, clairsemé par tuiles et limité par le budget mémoire. Simuler avec un pas déterministe et rattacher le séchage au temps journalisé pour que direct, rejeu et timelapse concordent. Tester deux pigments, deux traits espacés et l’annulation avant toute extension à l’éditeur. Décider du stockage et de l’exposition après comparaison sur la tablette.

## 4. Composition de groupes et masques raster

### Groupes

- Partir des dossiers existants de `FeuilletMeta`. Introduire dans `LayerState` / `DocState` et le journal des groupes à identifiants stables, à un niveau, avec membres contigus, ordre, visibilité et opacité. Proposer une conversion explicite du dossier en groupe avec aperçu s’il contient des calques non contigus. Garder la création, le déplacement et la dissolution annulables en une étape. Définir les règles à la frontière du groupe avant conversion d’un calque écrêté.
- Introduire d’abord un groupe isolé composé dans un tampon temporaire par tuile. Appliquer son opacité après fusion des enfants. Implémenter et tester séparément le mode Transmettre, dont les enfants interagissent avec le fond. Utiliser la même traversée de pile pour le rendu actif, les composites, les vignettes et les exports. Préserver ensuite les groupes dans `OraCodec` et `PsdReader` / `PsdWriter` au moyen de fichiers de référence aller-retour. [Spécification des calques](evolutions/09-calques-complets.md)

### Masques

- Définir une identité de tuile de masque distincte de celle des pixels du calque dans `TileStore`. Établir le format dans `DocState` et `RecordCodec` avec un alpha 8 bits, une couverture de 255 par défaut et des tuiles partielles allouées à la demande. Journaliser création, édition, activation et suppression, y compris les deltas d’annulation. Le premier parcours crée un masque à partir de `SelectionMask`.
- Multiplier les canaux prémultipliés et l’alpha par la couverture avant le mode de fusion. Lors de l’écrêtage, utiliser la couverture effective du calque de base. Couvrir dépôt humide et tampon provisoire, composition CPU et GLES, vignettes et exports. Dans le panneau Calques, distinguer la cible peinture du calque et la cible masque. Ajouter masquer/révéler, désactiver et supprimer avec annulation. Fixer la sémantique de duplication, de fusion et de transformation calque + masque avant l’édition au pinceau.
- Tester les bords de tuiles, le contour progressif, la combinaison opacité / écrêtage / groupe, la reprise sur document 4096 × 4096 et le budget mémoire. Valider séparément l’aller-retour des masques pris en charge en PSD et documenter le rendu appliqué aux calques exportés en OpenRaster. [Issue #29](https://github.com/Pilmil-Studio/esquisse/issues/29)

## 5. Gomme de traits directement sur la toile

- Utiliser `HistoryPreview` et le retrait sélectif de la #26 comme source de vérité. À partir des traits terminés dans le journal, construire à la demande un index de leurs emprises par calque et par tuile, avec une révision du journal pour invalider le cache. Écarter les gestes annulés, les calques masqués ou verrouillés et les imports raster. Reconstruire les tampons des candidats via `StrokeBuilder` en conservant symétrie, largeur et sélection historique.
- Prototyper sur les traits de peinture du calque actif. Convertir la tolérance en coordonnées de toile selon le zoom, départager les candidats superposés du plus récent au plus ancien et afficher le résultat avant confirmation. Détecter les opérations ultérieures qui invalident le repérage géométrique ou dépendent des pixels supprimés (transformation, fusion, remplissage, estompe). Garder la frise accessible pour ces cas jusqu’à validation de leur sémantique.
- Réutiliser le retrait sélectif pour écrire une seule opération annulable. Tester le rejeu et la restauration après réouverture avec traits superposés, gommages et calques verrouillés. Sur la SM-T510, comparer délai d’aperçu, durée du rejeu et mémoire avant d’ouvrir l’outil à des journaux plus longs. [Retrait dans la frise #26](https://github.com/Pilmil-Studio/esquisse/pull/26)

## Évolutions à arbitrer après les essais

Pour la balance des couleurs et les courbes, prévoir un prototype derrière les réglages de calque existants. Calculer une table de correspondance par canal, évaluer son rendu sur pixels partiellement transparents, puis appliquer le réglage par tuiles dans une opération annulable et déterministe. Choisir avec les retours TSL lequel des deux réglages mérite un jalon. Prioriser de la même façon les modes de fusion encore absents, avec référence CPU/GLES et correspondance ORA/PSD par mode. Le portage Desktop/iPad conserve le statut d’étude. [Réglages de couleur](evolutions/02-reglages-couleur.md) · [Étude de portage](../docs/evaluation-portage.md)
