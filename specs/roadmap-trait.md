# Qualité du trait et adaptation aux appareils

Plan du 13 décembre 2026 établi sur `ca24824` pour le [lot 1 du plan technique](plan-technique-roadmap.md). Les cases indiquent le travail restant. Les seuils proposés devront être confrontés aux premières mesures physiques.

**Premier livrable** — Produire un rapport comparable à 60 et 120 Hz sur la version actuelle avant de modifier le filtre. Un écran à 120 Hz alimenté à 60 images/s doit faire apparaître les échéances manquées.

## Contrat commun

- Acheminer immédiatement les points réels et leur historique vers le moteur. Garder `USE_DISPLAY_RESAMPLING` désactivé par défaut pour éviter de bloquer les points derrière le fil UI.
- Réserver la prédiction à l’aperçu. À entrée, brosse et réglages identiques, changer de budget matériel ou couper la prédiction doit préserver les points enregistrés, la pression, le rejeu et l’export.
- Réduire en premier le travail différable. Préserver la résolution du document, les détails du geste, les sauvegardes et la possibilité d’annuler.
- Conserver les mesures et la calibration hors ligne. Utiliser uniquement des dessins de test fabriqués.

## P0 · 1 — Mesurer la pointe et la cadence

- [ ] Dans `CanvasSurface.kt` et `PerfProbe.kt`, tracer séparément la fréquence active de l’écran, les horodatages des entrées, la soumission au rendu et les présentations observables. Distinguer doigt, stylet et souris. Compter aussi les appuis terminés avant la première image et les passages au rendu multi-tampon.
- [ ] Dans `scripts/analyse-trait.py`, découper la trace à chaque changement de mode. Calculer la période T = 1 000 / Hz en ms. Pour chaque intervalle de présentation en mouvement continu, estimer les échéances perdues par max(0, arrondi(intervalle / T) − 1). Diviser leur somme par le nombre d’intervalles augmenté des pertes. Signaler toute cadence inconnue ou mesurée uniquement à la soumission.
- [ ] Ajouter à `scripts/test_analyse_trait.py` des traces synthétiques à 60, 90, 120 et 144 Hz, une transition 120 → 60 Hz, une image doublée et un arrêt volontaire. Vérifier que 60 images/s sur 120 Hz donne environ 50 % de pertes et que le changement de mode seul ne crée aucune perte.
- [ ] Publier par scénario les p50, p95 et p99 des intervalles, le délai de première pointe, les reculs, le dépassement aux angles et le déplacement au lever. Conserver le rapport p90/p10 des avancées à vitesse constante. Filmer au ralenti le contact et la pointe pour mesurer le délai réellement visible.

| Mode actif | Période T | Cible initiale de temps moteur p95 par image |
| --- | ---: | ---: |
| 60 Hz | 16,67 ms | 8 ms |
| 90 Hz | 11,11 ms | 5,5 ms |
| 120 Hz | 8,33 ms | 4 ms |
| 144 Hz | 6,94 ms | 3,5 ms |

**Sortie** — Archiver la référence avec les versions et les limites de mesure. Viser moins de 1 % d’échéances perdues et un rapport p90/p10 ≤ 1,4. Une trace insuffisante reste sans verdict.

## P0 · 2 — Stabiliser le trait enregistré

- [ ] Ajouter dans `engine/tests` un rejeu déterministe de `InputStage` à 1, 1,5 et 3 px/dp, avec des entrées à 60, 120 et 240 Hz indépendantes du rafraîchissement. Inclure diagonales lentes, tremblements connus, petits cercles, angles, accélérations, arrêts et pression variable.
- [ ] Reproduire le cas observé à 120 échantillons/s, vue identité, doigt à 200 dp/s pendant 1 s et stabilisation à 50 %. Avant le lever, le dernier point émis accuse 9,40 dp de retard à 1 px/dp et 5,74 dp à 3 px/dp. Ces distances isolent le filtre et excluent la prédiction et l’écran.
- [ ] Comparer dans `InputStage.cpp` et `OneEuroFilter.hpp` la vitesse actuelle en px/s à une vitesse en dp/s avec référence à 1,5 px/dp. Mesurer séparément le lissage spatial et la pression simulée. Conserver la pression matérielle du stylet et vérifier le comportement de la souris sans capteur.

**Sortie** — Réduire la dispersion de traîne entre densités sans dégrader la pire traîne, le bruit résiduel, les angles ou les variations d’épaisseur. Documenter les résultats par appareil. La simple correction de beta a augmenté la traîne à forte densité lors du premier essai, elle reste expérimentale.

## P0 · 3 — Adapter la prédiction à l’affichage

- [ ] Après le lot 2, remplacer dans `TipPredictor.kt` la remontée de gain de 0,25 par image par une progression en temps écoulé. Comparer à durée égale les mêmes mouvements à 60 et 120 Hz.
- [ ] Estimer l’horizon à partir de l’âge du dernier échantillon et du prochain affichage attendu. Borner la distance en dp, diminuer la confiance aux virages, aux inversions et lorsque les données vieillissent. Effacer l’aperçu au lever et à l’annulation.
- [ ] Comparer prédiction coupée, actuelle et candidate dans la variante mesure. Tester les points livrés en rafale, les pauses UI, QuickShape et le passage à deux doigts.

**Sortie** — Réduire la traîne visible sans augmenter les reculs ni les dépassements. Vérifier automatiquement l’identité du journal avec et sans prédiction, puis confirmer le ressenti sur matériel réel.

## P1 · 4 — Tenir la charge sur 2 Go et exploiter les écrans rapides

Prolonger [l’évolution 17](evolutions/17-historique-fluide.md) dès que le lot 1 fournit les mesures. Isoler ces essais des changements de filtre.

- [ ] Utiliser `DeviceProfile.kt` pour le budget initial et `IdleGovernor.kt` pour l’ajuster selon les échéances perdues, les temps de rendu, la pression mémoire et la chauffe quand elle est disponible. Prévoir un repli modeste si les signaux manquent.
- [ ] Sur SM-T510, limiter les tuiles retravaillées aux zones touchées, réutiliser les tampons et fractionner compression, miniatures et sauvegardes. Vérifier que les files se résorbent après le trait et qu’une interruption permet la reprise.
- [ ] Sur matériel rapide, tester les modes 90 à 144 Hz disponibles, puis augmenter séparément le cache de tuiles et le détail des aperçus de brosses. Garder l’historique GPU conditionnel aux essais d’annulation, de perte de contexte et de mémoire.
- [ ] Réduire les budgets de fond dès surcharge durable et les restaurer par paliers après retour au calme. Tester une alternance charge/repos pour détecter les oscillations.

**Sortie** — Respecter les 200 Mio PSS dans le [scénario mémoire de référence](../bancs/memoire/README.md). Comparer à froid et après 30 minutes sur feuille chargée. Valider chaque mode rapide seulement si la cadence mesurée progresse sans régression de précision, de reprise ou d’export.

## P2 · 5 — Personnaliser et porter le moteur

- [ ] Après validation des lots 2 et 3, proposer Naturel, Encrage, Croquis et Précision avec aperçu et retour aux réglages antérieurs. Tester une calibration locale facultative par outil sur ligne, spirale et variation de pression. Vérifier que l’ignorer préserve les réglages existants.
- [ ] Pour la [phase iOS](../ROADMAP.md), réutiliser les trajectoires de référence avec Metal et Apple Pencil. Séparer points coalescés et prédits, puis comparer pression, géométrie et rejeu à Android avant de valider ProMotion.

## Validation de chaque changement du tracé

Suivre le [banc de fluidité](../bancs/fluidite/README.md) sur SM-T510, un appareil intermédiaire et une tablette à stylet haute fréquence. Refaire trois passages avant et après à brosse, zoom, densité, mode et document constants, sur feuille vide puis chargée. Inclure une reprise après 2,5 s de pause. Réserver les tests lourds à la machine de développement.

Joindre à chaque PR les commits comparés, l’appareil, la version du système, les fréquences d’entrée et d’écran, les traces, les écarts et les cas non testés. Garder le réglage précédent accessible dans la variante mesure. En cas de régression reproductible, conserver le comportement livré par défaut et isoler la cause avant activation.
