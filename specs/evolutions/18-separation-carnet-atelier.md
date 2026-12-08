# 18. Séparation plus nette des modes Carnet et Atelier

> Besoin : « Je dessine dans le Carnet sans jamais voir de réglages d'illustrateur. Quand je passe à l'Atelier, je retrouve ma toile exactement là où je l'avais laissée. »

Lire d'abord les [règles communes](README.md). Ce document est une **spécification de conception : aucun code n'est écrit à ce stade**. Il compare des options, fixe des objectifs vérifiables et pose les questions à trancher avant toute réalisation.
Il s'appuie sur [`specs/fonctionnalites.md`](../fonctionnalites.md), [`specs/ux-onboarding.md`](../ux-onboarding.md), [`docs/architecture.md`](../../docs/architecture.md) et les priorités P1 à P4 de [`ROADMAP.md`](../../ROADMAP.md).

## État actuel

### Comment on passe de l'un à l'autre
- Il n'y a **qu'un seul écran de dessin** (`ui/SketchScreen.kt`). Le mode Atelier n'est pas un écran : c'est une valeur `ActivePopover.ATELIER` parmi les popovers de la pilule supérieure (`BRUSHES`, `ERASER`, `COLOR`, `ATELIER`, `SETTINGS`, `TOOLS`).
- Un tap sur le bouton Atelier ouvre ou ferme ce popover (`AtelierPopover`). Un appui long ouvre le menu rapide (`QuickMenu`).
- Tant que le popover Atelier est ouvert, l'écran affiche en plus les poignées de sélection, l'édition des guides de perspective, et rafraîchit la liste des calques avec leurs vignettes (`controller.refreshLayers`).
- Fermer le popover (tap sur la toile, geste, retour) ramène à l'aspect Carnet. Aucun état de « mode » n'est enregistré dans le feuillet : le choix est purement transitoire.

### Ce qui est partagé
- **La toile et le moteur** : une seule instance `CanvasSurface` / moteur C++ pour les deux aspects. Le dessin, le zoom, le cadrage, la rotation de vue, l'outil actif, la brosse, la taille, l'opacité et la couleur ne sont pas copiés : ils ne changent donc pas au passage.
- **Le contrôleur** : `atelier/AtelierController` porte la pile de calques, le calque actif (`activeLayerId`), le calque de référence, l'historique, les options d'affichage et les réglages de papier. Il existe dès l'ouverture du feuillet, même si l'utilisateur ne va jamais à l'Atelier.
- **Les préférences** : gestes, réglages de saisie et préférences d'affichage sont communs.
- **Le profil d'appareil** : `engine/DeviceProfile.kt` classe l'appareil en `MODEST`, `STANDARD` ou `POWERFUL` (évolution 17). Cette classe règle les budgets de travail de fond, pas encore le contenu de l'interface.

### Ce qui diffère
- Le Carnet suit la spécification : toile dominante, curseurs de bord, cinq actions visibles au plus.
- L'Atelier ajoute calques, sélections, transformations, guides, effets, exports avancés, format de toile, variantes.
- Le contenu de l'Atelier est identique sur toutes les classes d'appareil, et la création d'un feuillet ne demande pas si l'on veut un travail « par calques ».

## Problèmes observés
Ces constats viennent de la lecture du code et de la feuille de route. Aucun n'est encore mesuré en essai utilisateur : la validation de P1 reste à faire.
1. **Frontière floue.** Les fonctions avancées arrivent en nombre dans l'Atelier (brosses étendues, lasso remplir/effacer, contrôles de calque). Sans règle écrite, rien n'empêche leur fuite dans le Carnet, ni l'inverse.
2. **Entrée implicite.** Un débutant ne choisit jamais « Carnet » ou « Atelier » : il tombe sur un bouton. Rien ne dit qu'un feuillet destiné à devenir une illustration par calques n'est pas le même objet qu'un croquis.
3. **Pas de mémoire du mode.** Rouvrir un feuillet repart toujours de l'aspect Carnet, même si l'on y travaillait en Atelier.
4. **Même contenu pour tous les appareils.** Sur la tablette témoin à 2 Go, offrir sans distinction toutes les fonctions lourdes (nombreux calques, toiles HD, brosses à dynamique riche) expose à des échecs de mémoire. Sur un appareil puissant, on bride inutilement l'Atelier.
5. **Rafraîchissement lié à l'ouverture du popover.** Le calcul des vignettes de calques n'a lieu que popover ouvert ; la conservation du « calque ciblé » dépend de l'état du contrôleur et n'est pas vérifiée par un test.
6. **Rappel de P1.** La feuille de route demande déjà de vérifier que le passage Croquis ↔ Atelier conserve dessin, zoom, cadrage, outil et couleur, et que l'Atelier retrouve son calque ciblé. Cette vérification n'est pas faite.

## Objectifs mesurables
Chaque objectif doit pouvoir être vérifié par un test ou un essai décrit plus bas.
- **O1 — Continuité de la toile.** Au passage Carnet → Atelier → Carnet, les pixels du feuillet, l'historique, le zoom, le cadrage, la rotation de vue, l'outil, la brosse, la taille, l'opacité et la couleur sont strictement identiques avant et après. Écart toléré : zéro.
- **O2 — Calque ciblé.** L'Atelier rouvre sur le calque actif de la dernière fois, y compris après rotation d'écran et reprise du processus.
- **O3 — Carnet inchangé sur 2 Go.** Sur l'appareil témoin (SM-T510, 2 Go) : la latence du trait, la mémoire de pointe à l'ouverture d'un feuillet et le temps avant le premier trait du Carnet ne se dégradent pas par rapport à la version précédant le chantier. Mesure par `scripts/mesure-trait.sh` et les bancs de `bancs/`, avant et après ; le seuil est « pas de régression mesurable », sans valeur chiffrée inventée.
- **O4 — Aucun chargement caché.** Le Carnet ne charge pas de code, de brosses ni de vignettes réservés à l'Atelier tant que celui-ci n'est pas ouvert.
- **O5 — Frontière écrite.** Un tableau fonction par fonction (Carnet, Atelier, les deux) existe dans ce document puis dans `specs/fonctionnalites.md`, et chaque nouvelle fonction doit s'y inscrire.
- **O6 — Parcours découvrable.** Reprend le critère de P1 : 4 personnes sur 5 sur un test de 5 retrouvent seules le retour au Carnet. Cet objectif vient de la feuille de route, il n'est pas nouveau.
- **O7 — Hors ligne inchangé.** Aucune permission, aucun traceur, aucun compte ajoutés.

## Options de conception

### Option A — Écrans distincts
Deux écrans (deux destinations de navigation) : `CarnetScreen` et `AtelierScreen`, qui se partagent une même instance de moteur et de toile.
- **Avantages.**
  - Séparation nette du code : le Carnet ne compose rien de l'Atelier.
  - Le coût mémoire et de recomposition de l'Atelier n'existe que là où on l'utilise.
  - Frontière facile à tester : chaque écran a sa liste de commandes.
- **Inconvénients.**
  - Le moteur et la surface GL ne doivent pas être recréés au changement d'écran. Or la surface GL est liée à la vue : la recréer risquerait de perdre le contexte (voir évolution 17, phase 4) et de provoquer un clignotement. Difficile à garantir sans essai sur tablette.
  - Duplication probable des gestes, de la pilule et des réglages ; risque de divergences.
  - Gros chantier : `SketchScreen.kt` est volumineux et son état est fortement couplé.
  - Menace directe sur O1 : le zoom et le cadrage sont des états de l'écran.

### Option B — Un seul écran, interface adaptée (recommandée pour le premier lot)
La toile et son état restent à un endroit ; un état explicite `WorkspaceMode { CARNET, ATELIER }` pilote ce qui est composé autour.
- **Avantages.**
  - O1 presque acquis par construction : la toile n'est ni recréée ni déplacée.
  - Évolution progressive à partir du code existant, sans réécriture.
  - Permet de mémoriser le mode par feuillet et de le restaurer.
- **Inconvénients.**
  - La séparation reste une discipline de code : il faut empêcher les fuites par des tests et un découpage en fichiers.
  - `SketchScreen.kt` grossit encore s'il n'est pas d'abord allégé ; le piège connu (« ne pas lire d'état animé dans le corps d'un composable ») s'applique.
  - Le Carnet doit réellement ne rien composer de l'Atelier : à vérifier, pas à supposer.

### Variante C — Entrée Atelier explicite à la création d'un feuillet
Orthogonale à A et B. À la création d'un feuillet, un choix léger (« Croquis rapide » ou « Illustration par calques ») fixe le mode d'ouverture et, selon la décision, le format de toile conseillé et le nombre de calques proposé.
- **Avantages.** Rend l'intention visible ; règle le problème 2 ; permet de réserver une toile plus grande à l'Atelier.
- **Inconvénients.**
  - Contredit la règle « zéro dialogue technique au lancement » de `specs/ux-onboarding.md` si le choix est bloquant. Il doit rester facultatif, sans dialogue, par exemple une seconde action dans la galerie.
  - Il faut permettre de changer d'avis : un croquis doit pouvoir devenir une illustration sans perte, sinon le choix devient anxiogène.
  - Modifie le contrat d'un feuillet (métadonnées) : voir les risques.

### Variante D — Profil d'Atelier selon la classe d'appareil
Orthogonale aussi. La classe `DeviceClass` règle ce que l'Atelier propose : calques conseillés, taille maximale de toile, brosses les plus lourdes, effets non temps réel.
- **Avantages.** Protège l'appareil de 2 Go sans priver les autres ; règle le problème 4 ; s'appuie sur l'existant.
- **Inconvénients.**
  - Deux utilisateurs voient des Ateliers différents : l'aide, les captures et les retours doivent en tenir compte.
  - Un feuillet créé sur un appareil puissant doit s'ouvrir sur un appareil modeste (sauvegarde `.pilmil`, export `.ora`) : il faut un comportement dégradé clair, jamais un refus muet ni une perte.
  - Les limites sont des choix de produit : les seuils ne sont pas fixés ici (voir questions).

### Comparaison
| Critère | A. Écrans distincts | B. Écran unique adapté | C. Entrée explicite | D. Profil d'appareil |
|---|---|---|---|---|
| Continuité de la toile (O1) | à risque | acquise | neutre | neutre |
| Carnet léger sur 2 Go (O3, O4) | favorable | à discipliner | neutre | favorable |
| Effort de réalisation | élevé | modéré | faible à modéré | modéré |
| Risque de régression du trait | plus élevé | plus faible | faible | faible |

**Orientation proposée.** B comme socle, D ensuite (via les travaux du profil matériel), C en facultatif. A n'est pas retenue pour le premier lot : à reconsidérer seulement si les mesures O3 et O4 montrent que B ne suffit pas. Cette orientation est une proposition, pas une décision.

## Frontière Carnet / Atelier
Tableau initial, à confirmer par Quentin.

| Fonction | Carnet | Atelier |
|---|---|---|
| Crayon, feutre, pinceau, estompe, gomme | oui (brosses de base) | oui |
| Brosses étendues, studio de dynamique | non | oui |
| Couleur active, historique récent | oui | oui |
| Annuler, rétablir, gestes | oui | oui |
| Calques (ajout, ordre, fusion, masque) | non | oui |
| Sélection, lasso, remplir/effacer | non | oui |
| Guides, symétrie, perspective | non | oui |
| Format de toile, import/export avancés | non | oui |
| Export image, PDF, partage | oui | oui |

## Interactions avec les tâches parallèles
Ces tâches sont en cours sur d'autres branches ; cette spécification ne les modifie pas.
- **Contrôles directs de ligne de calque (L1).** Concerne l'Atelier seul. Il ne doit pas déplacer de contrôle vers le Carnet. Dépendance : un calque sans contrôle visible dans le Carnet doit rester utilisable à travers l'outil et le calque actif.
- **Profil matériel (L3).** Fournit les valeurs de la variante D : calques conseillés, toiles HD selon la classe. Cette spécification définit où elles apparaissent (entrée Atelier, galerie) et L3 doit exposer un accès lisible à la classe et aux limites. Point de coordination : le même fichier `ui/GalleryScreen.kt` est touché par L3 et par la variante C.
- **Brosses étendues (L4).** Les familles et le studio de dynamique sont réservés à l'Atelier. Condition de cohérence : une brosse choisie dans l'Atelier doit rester l'outil actif au retour dans le Carnet, même si elle n'y figure pas dans la liste. Cas à décider : afficher son nom, ou la remplacer par une brosse de base ?
- **Lasso remplir/effacer (L2).** Réservé à l'Atelier. Une sélection active au retour dans le Carnet doit être soit conservée, soit terminée explicitement, jamais laissée invisible et active : à trancher (questions).
- **Évolution 17 (historique fluide).** Le passage de mode ne doit pas toucher l'historique ni provoquer de relecture des tuiles.

## Critères de validation
- **Tests JVM** (logique pure, sans Android) :
  - la machine à états du mode : transitions, mode initial, restauration depuis la valeur enregistrée, valeur inconnue ramenée à Carnet ;
  - le tableau de frontière exprimé en données, avec un test qui échoue si une fonction n'a pas de mode déclaré ;
  - la règle de l'outil actif au retour (selon la décision sur L4) ;
  - la restauration du calque ciblé.
- **Tests instrumentés** (CI, sans tablette) : aller-retour Carnet → Atelier → Carnet sur un feuillet de test fabriqué ; comparaison des pixels, du zoom, du cadrage, de l'outil et de la couleur avant et après (O1, O2).
- **Mesures sur SM-T510** : latence du trait, mémoire de pointe et temps avant le premier trait, avant et après, par les scripts existants (O3, O4). Un essai au doigt reste à Quentin : les gestes injectés ne reproduisent pas le ressenti.
- **Essai utilisateur** : le test de P1 (5 personnes, sans aide), avec les critères existants.
- **Revue** : `detekt`, aucun nouveau texte sans version FR et EN, aucune permission réseau (contrôle de la CI).

## Risques
- **Régression de latence du Carnet.** Tout lien de la toile à un état de mode peut provoquer des recompositions pendant le trait. Garde-fou : ne lire le mode que hors du corps des composables animés, mesurer avant et après.
- **Recréation de la surface.** L'option A la rend probable. Voir évolution 17, phase 4, pour le risque de perte du contexte GL.
- **Contrat de fichier.** Mémoriser un mode ou une intention par feuillet ajoute une métadonnée. Les anciens feuillets doivent s'ouvrir tels quels, avec Carnet par défaut, et les nouveaux rester lisibles par une version précédente (champ ignoré). À vérifier avec les tests de compatibilité existants.
- **Perception d'un appauvrissement.** Retirer du Carnet une fonction jusque-là accessible peut être mal vécu. Ne rien retirer sans décision de Quentin.
- **Profil d'appareil inégal.** Aide et retours doivent mentionner la classe.
- **Conflits entre branches.** `SketchScreen.kt` et `strings.xml` sont touchés par plusieurs tâches : réaliser par petits lots, après fusion des tâches parallèles.

## Lots de réalisation
Ordre proposé, chaque lot pouvant être validé seul. Aucun n'est lancé par cette spécification.
1. **Lot 0 — Vérification de l'existant.** Écrire les tests de continuité (O1, O2) sur le comportement actuel, et relever les mesures O3 de référence sur SM-T510. Aucun changement fonctionnel.
2. **Lot 1 — État de mode explicite.** Modèle pur `WorkspaceMode` avec ses tests JVM ; aucune modification visible. Fournit la base de la frontière O5.
3. **Lot 2 — Découpage de `SketchScreen.kt`.** Isoler ce que compose l'Atelier, puis vérifier (O4) que le Carnet n'en compose rien. Mesure avant et après.
4. **Lot 3 — Mémoire du mode par feuillet.** Enregistrement et restauration, compatibilité des anciens feuillets.
5. **Lot 4 — Entrée Atelier à la création** (variante C), si Quentin la retient.
6. **Lot 5 — Profil d'Atelier selon la classe** (variante D), une fois L3 fusionnée.
7. **Lot 6 — Frontière et documentation.** Reporter le tableau dans `specs/fonctionnalites.md` et l'aide, mettre à jour `ROADMAP.md`.

## Questions ouvertes pour Quentin
1. L'option B comme socle te convient-elle, ou veux-tu étudier l'option A malgré le risque sur la surface de dessin ?
2. Faut-il mémoriser le mode par feuillet (rouvrir en Atelier ce qui y a été travaillé), ou repartir toujours du Carnet ?
3. Le choix « croquis » / « illustration » à la création (variante C) doit-il exister ? Si oui, facultatif dans la galerie, ou proposé à chaque création ?
4. Un croquis doit-il pouvoir devenir une illustration, et l'inverse, sans perte ? Quelle limite en cas de calques multiples au retour au Carnet ?
5. Au retour dans le Carnet, que devient une brosse étendue choisie dans l'Atelier : conservée avec son nom, ou remplacée par une brosse de base ?
6. Au retour dans le Carnet, que devient une sélection ou un lasso actif : conservé, terminé, ou validé automatiquement ?
7. Faut-il retirer du Carnet quelque chose qui y est aujourd'hui accessible ? Le tableau de frontière est-il le bon ?
8. Le profil d'Atelier selon la classe (variante D) bride-t-il ou déconseille-t-il ? Où se place la limite, et qui fixe les seuils (à mesurer sur SM-T510 avant de les écrire) ?
9. Le Carnet doit-il garder les calques cachés (au moins un calque de fond et un calque de dessin) ou rester à un seul calque visible ?

## Hors périmètre et suite à donner
- **`ROADMAP.md` non modifié ici** : le paragraphe de la Phase 6 consacré à la séparation Carnet/Atelier n'existe que dans la branche `docs/roadmap-atelier-brosses` (non fusionnée). Après sa fusion, y ajouter un lien vers `specs/evolutions/18-separation-carnet-atelier.md`.
- `specs/fonctionnalites.md` : mise à jour prévue au lot 6, pas avant la décision.
- Aucun code, aucune chaîne d'interface, aucune métadonnée n'est ajouté par ce document.
