# 12. Menu rapide et raccourcis

> Besoin : « Je veux mes actions courantes sous le doigt, sans aller les chercher. »

Lire d'abord les [règles communes](README.md). Entièrement côté appli.

## Comportement
- **Menu rapide** : appui long à **deux doigts** immobiles (à ne pas confondre avec le tap à 2 doigts = annuler ni l'appui long à 1 doigt = pipette) ouvre une roue de 6 actions autour du point.
- Actions disponibles : brosses précédente/suivante, gomme, pipette, miroir de la vue, niveaux de gris, sélection, annuler, rétablir, recadrer la vue, nouveau calque, dupliquer le calque (si la spec 9 est livrée).
- Les 6 emplacements se choisissent dans les Réglages.
- **Gestes réglables** dans les Réglages : tap à 4 doigts (plein écran sans interface), tap à 3 doigts (rétablir ou menu), double pincement (recadrage, déjà réglable).
- Tout reste optionnel et désactivable ; les défauts actuels ne changent pas.

## Technique
- `GestureArbiter` : nouveaux états testés en JUnit, sans casser les existants (rejet de paume compris).
- Choix enregistrés dans `UserPreferences`.
- La roue respecte le côté droitier/gaucher, les cibles font au moins 48 dp, elle se ferme en touchant ailleurs, et elle n'introduit aucune recomposition pendant un tracé.

## Tests
Transitions de l'arbitre, sérialisation des choix, valeurs par défaut.

## Critère de fin
CI verte. Sur tablette : déclenchement du geste sans faux positifs pendant le zoom.
