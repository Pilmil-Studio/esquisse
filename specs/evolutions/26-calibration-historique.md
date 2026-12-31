# Calibration guidée et historique hybride

## Calibration (10 secondes)

Réglages → Dessin → « Calibrer ». Deux gestes de 5 secondes, chacun d'un seul contact : un trait lent, puis un gribouillis qui varie appui et vitesse. Sous 2 secondes, le geste est à refaire. La mesure est une fonction pure du moteur (`es_calibrate_input`, `engine/src/input/Calibration.hpp`), qui fait tourner le vrai étage d'entrée sur les échantillons ; rien ne s'exécute sur le chemin du trait.

| Mesure | Réglage | Règle |
| :--- | :--- | :--- |
| Écart du trait lent à la droite locale (95e centile, fenêtre de 250 ms) | Lissage du profil | Plus faible niveau, par pas de 5 jusqu'à 60 %, sous la zone morte du moteur (`stillRadiusDp`, 1 dp). Si aucun ne l'atteint, le lissage reste inchangé. |
| Pression du gribouillis (stylet), 5e et 95e centiles | Bornes de la courbe de pression | Ignorée si les deux centiles sont à moins de 0,1 l'un de l'autre. |
| Vitesse du gribouillis (doigt), 5e et 95e centiles | Plage de vitesse de la pression simulée (`es_set_sim_speed`) | Ignorée si la plage mesurée est sous le quart de la plage par défaut. |

La fenêtre, les centiles, le plafond de 60 % (au-delà, la corde tirée s'ajoute) et les deux garde-fous sont des choix de conception, pas des mesures. Le type d'outil du premier geste (doigt ou stylet) désigne le profil, et le second doit employer le même ; la présence d'une pression choisit seulement la mesure. La plage de vitesse part avec le lot de début de chaque trait, pour valoir dès le premier. Les bornes affichées sont celles qui seront enregistrées. Le résultat est affiché avant « Appliquer » ; « Rétablir » rend les réglages d'avant la première calibration. Le profil modifié est celui de l'outil employé : s'il sert aux deux outils, le lissage vaut pour les deux.

Sur des traits synthétiques, le lissage ne réduit presque pas les zigzags marqués : l'étage d'entrée les prend pour des sommets et les préserve. Sur un tel geste, la calibration ne propose donc pas de lissage.

## Historique hybride

Ce qui existe déjà : le journal (historique léger, rejouable) ; un point de reprise incrémental tous les 50 traits (`Engine::kCheckpointStrokeInterval`), qui borne le rejeu après un arrêt brutal ; l'annulation par deltas de tuiles versés dans `undo.pack` ; pour la frise, des instantanés compressés en mémoire, à pas adaptatif (`HistoryPreviewCache`).

Ce qui manque : les instantanés de la frise disparaissent à sa fermeture et ne sont pas écrits sur le disque. La première ouverture rejoue donc tout le journal. Mesuré sur l'hôte x86 (rendu CPU, toile 1200×1920, traits courts) : 87 ms à 100 traits, 635 ms à 500, 1 289 ms à 2 000 ; une seconde série donne environ 320 ms à 500 et 1 140 à 1 330 ms à 2 000. Ces durées ne valent pas pour la tablette. La prise d'instantanés pendant ce premier rejeu ne coûte rien de net à 2 000 traits et environ 20 % à 500 (323 ms contre 259), et c'est elle qui rend les retours en arrière rapides.

Non implémenté. Persister les instantanés raccourcirait la seule première ouverture de la frise, au prix d'un format de plus (tuiles, calques, piles d'annulation), de son invalidation quand le journal est réécrit, et d'écritures sur le disque. Le trait, l'annulation et la reprise n'y gagnent rien. À reprendre si l'attente à l'ouverture de la frise est constatée sur la tablette.
