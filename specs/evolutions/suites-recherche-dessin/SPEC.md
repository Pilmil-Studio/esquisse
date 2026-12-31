# Suites de la revue scientifique du dessin

Périmètre des aplats et de la copie vectorielle validé le 30 décembre 2026.

## Aplats guidés

Dans le mode Aplats, afficher un aperçu limité à la sélection existante. Une marque dont l’aplat atteint le bord de la sélection signale une fuite possible, y compris si ce contact est voulu. Le mode « Fermer » permet de poser les deux extrémités d’une barrière temporaire, de la retirer et de recalculer la sélection. L’encrage reste intact. Le bouton de génération conserve le parcours existant et crée un seul calque annulable. L’aperçu et le résultat utilisent les mêmes marques, la même référence et les mêmes barrières.

Réutiliser le calcul borné de `EngineGuidedFlats.cpp`, y compris ses limites mémoire et les trous de sélection. Une barrière peut changer le résultat loin de ses extrémités, dans la zone reliée à la fuite. Le recalcul initial porte sur la sélection. Invalider les résultats obsolètes si la sélection, la référence ou les marques changent. Vérifier sur des contours fabriqués ouverts, hachurés et fermés, avec zoom, rotation et miroir. Comparer aperçu et calque à la validation, puis vérifier annulation, réouverture et mémoire sur la tablette témoin. [LazyBrush](https://dcgi.fel.cvut.cz/home/sykorad/Sykora09-EG.pdf).

## Rejet de paume

Sur le premier contact tactile, compléter la mesure de taille avec son évolution et le déplacement pendant la fenêtre provisoire existante. Tester séparément l’empreinte qui s’étale sans mouvement volontaire, le doigt qui trace et le point posé brièvement. Préserver la priorité du stylet matériel, le rejet transmis par le système, la pipette et les gestes à deux doigts. Pour un appareil qui ne rapporte pas la taille, conserver le comportement courant. Le premier essai est facultatif dans la variante `mesure`. Prouver la régression par rejeu de gestes fabriqués et compter séparément les marques parasites et les traits volontaires perdus sur des appareils réels avant toute activation générale. [Schwarz et al.](https://juliaschwarz.net/assets/palm-rejection/schwarz-chi14-palmrejection.pdf).

## Mélange pigmentaire

La brosse spectrale et le mélange humide évolutif sont couverts par la [PR 127](https://github.com/Pilmil-Studio/esquisse/pull/127). Le mélangeur de palette est réservé par `feat/etat-art-outils`. Le port palette examiné transforme le gris `#808080` mélangé à lui-même en un gris verdâtre, alors que la brosse spectrale conserve la couleur. Vérifier l’identité pour deux couleurs égales, y compris via les godets, puis comparer les mélanges à poids identique et leurs résultats à l’export et au rejeu. Mesurer la brosse à option équivalente, le coût p95 du rendu et le pic PSS sur SM-T510. Le scénario de référence garde la cible de 200 Mio PSS.

## Trait éditable

Les traits natifs sur calque vectoriel sont déjà éditables par nœuds et poignées. La [PR 120](https://github.com/Pilmil-Studio/esquisse/pull/120) ajoute d’autres retouches. L’extension proposée est une copie vectorielle locale d’un calque pixel éligible, depuis les trajectoires disponibles dans le journal. Préserver le calque d’origine. Réutiliser la représentation vectorielle existante et borner la lecture du journal et la taille de la copie. Si l’historique est incomplet ou la peinture impossible à représenter avec les opérations prises en charge, refuser la conversion sans changement du document. Vérifier l’édition par nœuds, annuler/rétablir, réouverture et refus des cas non représentables.

## Ordre d’intégration

Le rejet de paume se vérifie indépendamment dans `shared`. Les noyaux des aplats et de la copie vectorielle peuvent avancer séparément des raccords moteur, JNI et Atelier réservés au chantier `feat/etat-art-outils`. Ordonner les changements avec ce chantier avant d’éditer les fichiers communs.
