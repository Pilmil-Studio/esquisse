# UX & Onboarding de première ouverture — Esquisse

L'objectif de l'expérience utilisateur dès les 60 premières secondes est double :
1. **Éliminer l'angoisse de la page blanche** (ne pas accueillir l'utilisateur par un écran blanc clinique et 40 boutons).
2. **Faire ressentir la fluidité et les gestes** en moins de 30 secondes, sans tunnel de texte ni tutoriel forcé.

---

## 1. Parcours de première ouverture (3 étapes légères, < 20 secondes)

### Étape 1 — Accueil calme & choix minimal (1 seul écran)
Un écran sobre, sans création de compte ni écran bloquant. Il confirme l’enregistrement sur l’appareil et propose le choix de l’outil de dessin.
- **« Je dessine plutôt avec… »** : *Doigt ou stylet simple* (active la stabilisation douce + effilement + loupe pipette) / *Stylet à pression* (utilise la courbe de pression matérielle).
- **« Essayer les gestes »** ouvre le guide facultatif. **« Dessiner sans le guide »** ouvre directement le feuillet avec l’outil choisi. Sur téléphone, les choix d’outil sont empilés.

### Étape 2 — Le « Bac à sable » des 3 gestes (interactif, sur la vraie toile)
Plutôt que des diapositives explicatives qu'on ferme sans lire, l'utilisateur arrive directement sur **son premier feuillet déjà ouvert**, avec une texture papier chaude (blanc cassé `#F7F4EE`) et 3 micro-pastilles non bloquantes en haut :
1. *« Tracez un trait »* → se coche automatiquement dès le premier contact.
2. *« Tapez à 2 doigts pour annuler »* → se coche dès le premier *Undo*.
3. *« Pincez à 2 doigts pour zoomer / pivoter »* → se coche dès le premier zoom/rotation.

Sur petit écran, seul le prochain geste est affiché. L’aide détaillée s’ouvre sur demande. Une fois les trois gestes testés ou après avoir touché « Continuer », les indications disparaissent et restent disponibles dans *Aide → Gestes*.

### Étape 3 — L'amorce anti-page blanche (optionnelle)
Le premier feuillet n'est pas forcément vide :
- Choix possible sur la page de garde du premier carnet entre :
  - **Feuille vierge teintée** (papier grain doux)
  - **« Briser la glace »** : une forme abstraite très légère ou un petit cadre d'échauffement (3 cercles / une silhouette libre) à compléter ou effacer.

---

## 2. Règles d'ergonomie au quotidien

- **Zéro dialogue technique au lancement** : créer un nouveau dessin ouvre immédiatement un feuillet au format adapté à l'écran de la tablette. Les formats personnalisés (pixels, A4) restent disponibles via un appui long ou un bouton `+ Format personnalisé`.
- **Feedback rassurant** :
  - Discret indicateur visuel (toast minimaliste) lors des gestes invisibles (*« Annulé »*, *« Rétabli »*, *« Couleur capturée »*).
  - Sauvegarde automatique silencieuse à la fermeture ou au changement de feuillet : jamais de « Voulez-vous enregistrer ? » anxiogène.
- **Ouverture perçue instantanée** : au lancement, afficher tout de suite la miniature plein écran du dernier feuillet, puis charger les tuiles visibles en premier et le reste en tâche de fond. Objectif : pouvoir tracer en moins d'une seconde sur l'appareil témoin.
- **Jamais d'interface bloquée** : sauvegarde, export et compression tournent hors du fil principal, avec un indicateur discret plutôt qu'une fenêtre modale.
- **Raccourci « Nouveau croquis »** sur l'icône de l'appli (raccourci de lanceur Android) pour ouvrir directement un feuillet vierge.
- **Limites expliquées, jamais subies** : pas de message « historique plein » ; si la mémoire manque, une phrase calme et une solution (fusionner des calques, réduire la toile), jamais un crash.
- **Mode *Échauffement* (hors-ligne)** :
  - Un petit dé / icône discrète dans la galerie propose sur demande un thème simple ou une contrainte ludique locale (ex. *« Dessiner un objet sur la table en 1 seule ligne continue »*), sans réseau ni score.

---

## 3. Ergonomie physique sur tablette 10" sans stylet actif

- **Zone de confort du pouce** : taille et opacité placées à portée du pouce de la main non dominante, avec une zone tactile généreuse (minimum `48dp`).
- **Protection contre les traits accidentels** :
  - Délai de désambiguïsation très court (~30–40 ms) ou annulation automatique du micro-point initial si un second doigt se pose immédiatement pour zoomer/annuler.
- **Contraste doux** :
  - Interface en gris neutre moyen/sombre (`#1E1E1E` ou `#2A2A2A` en thème sombre, `#ECEAE4` en thème clair) pour ne pas fausser la perception des couleurs peintes sur la toile.
