# Direction Artistique & Design System — Esquisse

Document de référence pour l'identité visuelle et l'organisation des menus, bâti sur le socle `pilmil-core/core-designsystem`.

---

## 1. Parti pris visuel : hybride *Tayasui Sketches* + *Procreate*

L'application distingue deux ambiances complémentaires selon le moment d'utilisation :

### A. Galerie & Onboarding — « Papeterie calme » *(esprit Tayasui)*
- **Objectif** : accueillir sans intimidation et casser l'angoisse de la page blanche.
- **Palette** :
  - Fond papier chaud (`#F7F4EE`) et lin/carton doux (`#ECEAE4`)
  - Encre typographique sombre (`#1E1E20`) et secondaire (`#5C5A55`)
  - Accent ambre discret (`#C78A28` sur clair / `#FFD580` sur sombre)
- **Présentation** : carnets regroupés sous forme de grandes vignettes visuelles avec couverture et titre discret, sans explorateur de fichiers technique.

### B. Toile & Atelier — « Studio neutre » *(esprit Procreate)*
- **Objectif** : ne pas fausser la perception des couleurs peintes et maximiser la surface utile (90–95 % de l'écran).
- **Palette par défaut (thème sombre neutre, basculable en clair)** :
  - Espace de travail autour de la feuille : `#262628`
  - Surfaces flottantes (pilule, curseurs, popovers) : `#1E1E20` à ~80–90 % d'opacité, coins arrondis (`18–24 dp`)
  - Feuille par défaut : papier chaud texturé `#F7F4EE` (jamais `#FFFFFF` pur au démarrage)
  - Accent actif : `#FFD580`

---

## 2. Architecture des menus : pilule + popovers ancrés

Aucune barre latérale fixe ni tiroir plein écran pendant le dessin :

1. **Pilule supérieure flottante** *(Mode Carnet)* :
   - Bouton **Galerie / Retour** (sauvegarde silencieuse)
   - **Brosses** (Crayon, Plume, Pinceau + aperçu de traits réels dans un popover)
   - **Gomme**
   - **Couleur active** (ouvre le popover roue/carré TSL + palettes + masques de gamme)
   - **Annuler / Rétablir** (en secours des gestes 2/3 doigts)
   - **Atelier** (bouton libellé, mis en évidence quand le panneau est ouvert). Les commandes se répartissent sur plusieurs lignes dans une fenêtre étroite.
2. **Popover « Atelier / Outils »** *(Mode Atelier)* :
   - **Calques** (liste compacte, opacité, visibilité, Alpha Lock, Clipping Mask, modes de fusion)
   - **Guides & Vérification** (Symétrie, Grilles, *Flip Canvas*, Aperçu niveaux de gris)
   - **Actions** (*Flood Fill*, Import photo « Extraire le trait », Fenêtre de référence flottante, Export `.ora` / PNG)
3. **Croquis libre** : lancé depuis Outils. La toile occupe l’écran et un bandeau aux couleurs du papier indique le mode, le temps restant et la commande pour revenir au dessin habituel.
4. **Curseurs bord d'écran** *(gauche pour droitier, droite pour gaucher)* :
   - Taille en haut, Opacité en bas, avec crans micro-haptiques.

---

## 3. Iconographie & micro-détails

- **Icônes géométriques fines** : trait net et homogène cohérent avec `pilmil-core/core-designsystem`, sans skeuomorphisme lourd.
- **Aperçus de traits réels** : chaque brosse dans le popover affiche un vrai échantillon de son tracé (grain, opacité, effilement) plutôt qu'une photo de stylo.
- **Contrôles tactiles généreux** : cibles d'appui `>= 48 dp` pour rester confortables au doigt sur écran 10".
