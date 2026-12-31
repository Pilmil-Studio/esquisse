# 25 — Relief d'empâtement 2,5D

## Comportement

Bascule « Relief » dans les détails d'un calque de pixels, désactivée par défaut. Calque activé, chaque trait de brosse dépose de l'épaisseur selon sa couverture (pression, débit, opacité, sélection) : 96 niveaux sur 255 par passage plein, cumulés d'un trait à l'autre. La gomme en retire dans la même proportion. L'estompe et le clonage ne la changent pas ; le verrou alpha non plus (on recolore la matière). Peindre sur des pixels entièrement effacés repart d'une épaisseur nulle. Les traits faits avant l'activation restent plats. Désactiver masque le relief et garde les hauteurs.

La lumière est fixe, en haut à gauche, à 45°. La pente est bornée à 45° et l'éclairage d'une surface plane est nul : un aplat garde exactement ses couleurs. L'alpha ne change jamais.

## Modèle

La hauteur est un plan de tuiles 8 bits (`kLayerHeightPlane`) dans le magasin : historique, compression et `state.bin` sont ceux des masques. Elle est calculée par le moteur au lever, à partir des tampons : le résultat ne dépend pas du rendu (CPU, GLES, Metal), et annulation, rétablissement, rejeu du journal et timelapse le reproduisent. L'éclairage n'est jamais écrit dans les pixels : il est appliqué à la composition.

L'ancien `ImpastoLighting::shadeBuffer` ajoutait la lumière à des couleurs prémultipliées sans tenir compte de l'alpha (pixels invalides sur les bords) et appliquait deux fois la force. Il est remplacé, ainsi que `ImpastoTile`.

## Affichage

Les calques qui ne sont pas actifs sont éclairés dans les composites. Le calque actif reste brut dans la texture du rendu : le moteur passe en mode final et lui superpose un voile d'ombre et de lumière, en mode Normal. Pour un calque Normal opaque le résultat est celui de l'export, à un niveau près. Pour un calque actif en autre mode de fusion, ou sur les bords semi-transparents, l'écran approche l'export.

Pendant le trait, l'éclairage est celui d'avant le trait ; il est mis à jour au lever. Sur une toile avec relief actif, l'historique GPU est coupé (chemin par relecture).

## Exports

L'éclairage est cuit dans les pixels : PNG, JPEG, ORA, PSD, SVG, timelapse, miniatures. La hauteur n'est pas exportée : un ORA ou un PSD réimporté est plat à l'œil identique. La fusion vers le bas cuit aussi l'éclairage et efface les hauteurs.

## Format

`LAYER_OP` 27 `SetRelief` (`u8` activé). Aucun changement de `STROKE_BEGIN`. `state.bin` version 16, écrite seulement si un calque est en relief ou porte des hauteurs : bit 3 des drapeaux du calque, tuiles de hauteur dans l'index ordinaire (clés portant les bits 49 et 51). Cette version inclut l’espacement du texte (v13) et le bloc d’historique des réglages (v14). Les dessins sans relief gardent leurs octets et leurs pixels.

## Mémoire et coût

Une tuile de hauteur fait 64 Kio (16 Mio pour un calque 4096² entièrement couvert). Elles partagent le budget du magasin, donc évinçables et compressées. L'activation est refusée (`ES_ERR_MEMORY`) au-delà de 32 Mio en pire cas : deux calques en 4096², huit en 2048². Une copie de calque au-delà du budget est créée relief désactivé. Agrandir la toile est refusé (`ES_ERR_MEMORY`) si les reliefs actifs n’y tiennent plus. Après annuler ou rétablir (toile ou calque revenu), les reliefs du haut de pile en trop sont désactivés, hauteurs gardées. Les hauteurs masquées (relief désactivé, copies) ne comptent pas dans ce plafond.

Sans relief, rien n'est alloué ni calculé. Avec relief : rien pendant le tracé hors le mode final (un voile par tuile touchée, gardé le temps du trait) ; au lever, une relecture bloquante, le dépôt et la recomposition des tuiles touchées. Mesuré sur PC (rendu CPU, toile 2048², trait de 1 700 px, moyenne de 5) : levée de 5 à 14 ms au rayon 12, de 13 à 27 ms au rayon 48, de 36 à 66 ms au rayon 150. À mesurer sur la SM-T510, avec le pic mémoire.

## Limites

- Transformations, déplacement de sélection et liquéfaction déplacent les pixels sans la hauteur. Les opérations de toile (recadrage, rotation, miroir, taille) la suivent.
- La frise d'historique montre les calques plats. L'annulation sélective d'un trait est refusée sur un calque qui porte des hauteurs, affichées ou non.
- Le remplissage « toutes les couches » lit les couleurs éclairées.
- Calques vectoriels, texte, liés ou déformés par transformation affine : pas de relief. Un calque lié à un calque en relief le montre plat.
- Bascule absente de l'interface iPad (l'API C est là).
