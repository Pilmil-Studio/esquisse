# 22 — Mélange humide qui évolue pendant le geste

## Comportement

Réglage de brosse « Mélange évolutif », sans effet sans humidité (reprise à 0). Le trait se charge en passant sur une zone encore humide du calque actif et se vide ensuite : la charge est divisée par deux tous les six rayons parcourus. La part de mélange d'un tampon vaut `max(mélange de la brosse, reprise × charge)`. Sans ce réglage, rien ne change : la prise se fait une fois, au départ du trait.

Le mélange est appliqué au lever, comme le mélange actuel (passe d'estompe après la fusion) : la charge évolue le long du geste, l'écran ne la montre pas avant la levée.

## État et concordance

L'humidité reste bornée par tuiles de 256 px (état du moteur, déjà persisté dans `state.bin`). Au départ d'un trait, les tuiles humides du calque (humidité effective à cet instant, 256 au plus) sont écrites dans `STROKE_BEGIN` v11, bit 5 : `n:u16`, puis `n × (tx:u16, ty:u16, humidité:u8)`. Rien n'est écrit si aucune tuile n'est humide. Direct, annulation et rétablissement, rejeu et timelapse calculent donc la même charge sans dépendre de l'état ni de l'horloge.

La charge n'agit que sur le `flow` des tampons passés à l'estompe : les trois rendus n'ont rien de nouveau à faire. En symétrie, chaque branche a sa propre charge.

## Limites

- Granularité d'une tuile : un trait ne se charge pas de la forme exacte de la peinture humide, et pas de sa propre peinture fraîche.
- La traînée de couleur est celle de l'estompe (déplacement du dessous), sans réservoir de pigment.
- À vérifier sur la tablette témoin : deux pigments, plusieurs délais entre traits, coût à la levée.
