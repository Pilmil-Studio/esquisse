# Dossier de conception & recherche — Esquisse

Document de référence regroupant le cadrage produit, les personas, les méthodes d'idéation/innovation, le benchmark concurrentiel et la synthèse de la recherche IHM/technique.

---

## 1. Matériel cible de référence (constat réel)

Le projet part d'un cas concret représentatif des tablettes familiales / de lecture encore très répandues :
- **Appareil témoin** : Samsung Galaxy Tab A 10.1 2019 (`SM-T510`), Android 11 (SDK 30), écran `1200×1920`, **2 Go de RAM**, architecture **32 bits (`armeabi-v7a`)**, **aucun stylet actif** (capacitif uniquement).
- **Conséquence** : toute architecture qui ne tient pas dans 2 Go de RAM ou qui suppose un stylet Wacom/S-Pen rate une grande partie des utilisateurs occasionnels qui souhaitent dessiner sans racheter un iPad.

---

## 2. Personas

1. **Claire — « La reprise sans pression » *(principal)*** :
   - Utilise sa tablette pour lire le soir, veut se remettre au dessin sans acheter d'iPad ni d'Apple Pencil.
   - Bloquée par les pubs d'ibisPaint/HiPaint, la complexité de Krita, le tremblement du trait au doigt et l'angoisse de la page blanche.
2. **Sam — « Le carnet de terrain sobre »** :
   - Cherche un outil libre (F-Droid), 100 % hors-ligne, sans compte, capable d'exporter en `.ora` pour reprendre sur PC (Krita/GIMP).
3. **Léa — « La dessinatrice sur matériel modeste »** :
   - Veut des calques, des masques d'écrêtage, de la symétrie et un encrage propre sans crash OOM dès 6–8 calques.
4. **Léo & ses parents — « L'espace calme et sûr »** :
   - Dessin sans aucune publicité, sans réseau social intégré et avec un historique d'annulation tolérant.

---

## 3. Analyse par les 6 Chapeaux de Bono

- **Blanc (Faits)** : Android 11+, 2 Go RAM, souvent 32 bits et sans stylet actif. Marché Android dominé par le freemium à pubs ou des portages desktop lourds. Standard ouvert existant : OpenRaster (`.ora`).
- **Rouge (Émotions)** : Peur de la page blanche et du « trait raté » ; plaisir lié à l'immédiateté, à la faible latence et à la sensation papier.
- **Noir (Risques)** : Crash mémoire (OOM) sans tuiles ; latence perçue trop élevée sans rendu *front-buffer* ; dérive fonctionnelle vers une usine à gaz impossible à maintenir.
- **Jaune (Bénéfices)** : Créneau libre quasiment vide sur Android ; synergie avec `pilmil-core` ; interopérabilité `.ora` avec Krita/GIMP.
- **Vert (Créativité)** : Fonds papier teintés par défaut, mode *Carnet* → *Atelier* (divulgation progressive), pression simulée cinématique, amorces d'échauffement hors-ligne.
- **Bleu (Pilotage)** : Valider un *Vertical Slice* « trait pur » sur matériel réel à 2 Go de RAM avant d'ajouter les calques et outils avancés.

---

## 4. Techniques d'innovation appliquées au prototypage

- **Jobs-to-be-Done (JTBD)** : Filtrer chaque fonctionnalité par l'usage réel (*dessiner 20 minutes le soir sans friction*).
- **Value Proposition Canvas (VPC)** : Aligner chaque *pain* (pubs, lourdeur, tremblement, page blanche) sur une réponse technique précise.
- **Design Thinking** : Observation du geste réel au doigt / stylet passif (angle, occlusion, rejet de paume).
- **Crazy 8s & Wireframing rapide** : Explorer plusieurs placements de curseurs/palettes sur 10 pouces avant de figer l'UI.
- **TRIZ (résolution de contradictions)** :
  - Richesse de toile vs 2 Go RAM → **tuiles `256×256` + deltas LZ4**.
  - Simplicité vs puissance → **divulgation progressive (*Carnet* / *Atelier*)**.
  - Lissage vs latence → **rendu *front-buffer* + corde tirée courte**.
- **SCAMPER** : Substituer le cloud par `.ora`, combiner la sobriété de Sketchbook avec la stabilisation d'ibisPaint, éliminer pubs/réseaux sociaux/filtres gadgets.
- **MoSCoW & Kano** : Séparer strictement le noyau MVP (*Must-have*) des bonus (*Delighters* comme le timelapse local ou les amorces).
- **Les 5 Pourquoi** : Remonter aux causes racines de l'abandon (tremblement, friction de démarrage).
- **Vertical Slice sur cible réelle** : Tester le ressenti du trait très tôt sur la tablette `SM-T510`.

---

## 5. Benchmark des solutions existantes

| Solution | Ce qu'on retient de positif | Ce qu'on évite |
| :--- | :--- | :--- |
| **Procreate** (iOS) | Toile quasi plein écran, gestes 2/3 doigts, curseurs latéraux, *QuickMenu* radial, galerie visuelle. | Exclusivité iOS, format fermé `.procreate`, copie servile des icônes. |
| **Sketchbook** | Légèreté sur 2 Go RAM, zéro pub, interface non intimidante, *Predictive Stroke*. | Absence de masques d'écrêtage et de format ouvert natif. |
| **ibisPaint X** | Stabilisation + effilement très efficaces sans stylet actif, masques d'écrêtage, timelapse. | Pubs, abonnements, interface surchargée, format propriétaire `.ipv`. |
| **Infinite Painter** | Ergonomie modulaire des curseurs et panneaux flottants. | Instabilité mémoire sur gros fichiers / petite RAM. |
| **Concepts** | Roue d'outils sous le pouce (*Tool Wheel*). | Complexité vectorielle éloignée du croquis raster simple. |
| **Tayasui Sketches** | Esthétique apaisante, sensation papier, sobriété. | Fonctionnalités restreintes sur Android. |
| **Adobe Fresco** | *Touch Shortcut* (modificateur tactile maintenu de l'autre main). | Lourdeur, écosystème cloud. |
| **Krita** (FOSS) | Référence libre complète, *Popup Palette* circulaire, format `.ora`. | Portage desktop trop lourd pour 2 Go RAM et peu adapté au doigt sur 10". |
| **Fossify / Pocket Paint** | Propreté, 100 % hors-ligne, F-Droid. | Moteur de pinceau et ergonomie trop rudimentaires. |

### Fonctionnalités et choix techniques retenus
1. **Rendu sur OpenGL ES 2.0/3.0**, le socle graphique le plus largement disponible sur les tablettes Android visées.
2. **Basse latence via `androidx.graphics:graphics-core`** (`GLFrontBufferedRenderer`) pour afficher le trait humide pendant le tracé.
3. **Brosses de mélange et d'estompe en une passe** grâce à l'extension `EXT/ARM_shader_framebuffer_fetch` quand le GPU la propose, avec repli FBO ping-pong standard ; **prédiction tactile courte** (`androidx.input.motionprediction`) combinée au *1€ Filter*.
4. **Compléments d'interface légers** : masques de gamme chromatique pour choisir des palettes harmonieuses, palettes prêtes à l'emploi, fenêtre de référence flottante et journal de commandes rejouable (timelapse sans encodage vidéo en direct).
5. **Brosses libres** : architecture combinatoire (Pointe × Grain × Dynamique), pointes procédurales en fragment shader et base **`mypaint-brushes` (CC0)** pour offrir 12–18 brosses par défaut (< 3 Mo d'assets).
6. **Fonctions volontairement écartées** : 3D, animation, filtres à base de modèles d'IA, fonctions sociales, appels réseau et publicité.
7. **Piste d'optimisation CPU (à garder en tête)** : si une partie du rendu ou de la fusion de pixels tourne sur le processeur (repli logiciel, export, compression des tuiles), la vectoriser avec les instructions **ARM NEON (SIMD)**, disponibles sur la quasi-totalité des processeurs `armeabi-v7a` et `arm64-v8a`.

### Positionnement spécifique face à Krita et ibisPaint X
- **Face à Krita** : Esquisse n'est pas un portage desktop, mais un carnet tactile natif, léger dès 2 Go de RAM, utilisable sans stylet actif, et **complémentaire** de Krita grâce à l'échange en `.ora`.
- **Face à ibisPaint X** : Esquisse ne cherche pas à égaler 10 ans de filtres/trames manga, mais gagne sur le **calme visuel, l'absence totale de pub/compte, l'ouverture rapide et les formats ouverts**.

---

## 6. Synthèse de la recherche publiée (IHM & technique)

1. **Filtrage adaptatif du trait — *1€ Filter* (Casiez, Roussel & Vogel, ACM CHI 2012)** :
   - *Article* : *« 1€ Filter: A Simple Speed-based Low-pass Filter for Noisy Input in Interactive Systems »*.
   - *Apport clé* : Résout le compromis classique **lissage vs latence** avec seulement 2 paramètres (`fcmin` pour la fréquence de coupure minimale et `beta` pour la sensibilité à la vitesse) et un coût CPU quasi nul (idéal sur ARM 32 bits / 2 Go RAM). À faible vitesse (détails), il supprime fortement le tremblement capacitif ; à haute vitesse (hachures, gestes vifs), il coupe le lissage pour supprimer le retard visuel.
   - *Application dans Esquisse* : À coupler avec l'interpolation Catmull-Rom sur `MotionEvent.getHistoricalX/Y` et un mode optionnel « corde tirée » (*string-pull*) pour l'encrage pur.

2. **Précision au doigt, occlusion et biomécanique (ACM CHI / UIST)** :
   - *Fat Finger Problem & Shift* (**Baudisch & Chu**, UIST) : Un doigt produit une zone de contact de ~7–10 mm qui masque le point exact. La technique *Shift* affiche une loupe décalée au-dessus du doigt. → **Application** : loupe décalée obligatoire sur la pipette couleur et la sélection fine.
   - *Occlusion de la main* (**Hinckley et al.**, CHI) : Même avec un stylet, la main et l'avant-bras masquent jusqu'à ~47 % d'une tablette. → **Application** : privilégier les contrôles sur le bord opposé à la main dominante (option droitier/gaucher) et les gestes bimanuels (main non dominante pour zoom/rotation/annuler).
   - *Anisotropie du mouvement au doigt* (**Prattichizzo et al.**) : Le contrôle moteur du doigt varie selon la direction du trait (contrairement au poignet/stylet). → **Application** : rendre la **rotation libre de la toile à 2 doigts** ultra-fluide pour permettre de toujours dessiner dans son angle le plus confortable.

3. **Historique non linéaire & Undo sélectif (ACM CHI / UIST / IJHCS)** :
   - *Aquamarine* (**Brad A. Myers et al.**, CMU, CHI) : Propose un *Selective Undo* pour annuler une action passée dans une appli de peinture sans détruire les traits ajoutés ensuite.
   - *Sketcholution* (**Zhao, Benjamin, Elmqvist & Ramani**, IJHCS) : Regroupe l'historique d'un croquis en étapes visuelles pour pouvoir revenir à un embranchement.
   - *Chronicle* (**Grossman, Matejka & Fitzmaurice**, Autodesk Research, UIST) : Capture et navigation temporelle/spatiale du processus de peinture.
   - *Application dans Esquisse* : Historique linéaire rapide en v1 (deltas de tuiles compressés LZ4), avec piste v2 pour dupliquer une étape de l'historique en nouveau calque/feuillet (*fork* non destructif).

4. **Rendu basse latence sur Android** :
   - `androidx.graphics.lowlatency` (`GLFrontBufferedRenderer` / `CanvasFrontBufferedRenderer`) pour afficher l'encre humide directement dans le *front buffer* matériel pendant le tracé, puis valider au `ACTION_UP`.
   - `androidx.ink` à évaluer pour un prototypage rapide, tout en gardant à l'esprit qu'un moteur OpenGL ES par tuiles offre plus de contrôle sur les brosses raster texturées et les modes de fusion.

5. **Architecture par tuiles (*Tiled Canvas*)** :
   - Un calque `4000×4000` RGBA8888 pèse ~64 Mo brut. Le découpage en tuiles `256×256` avec allocation paresseuse et pile d'annulation par deltas compressés (LZ4) rend l'application viable sur 2 Go de RAM.

6. **Lutte contre l'angoisse de la page blanche** :
   - Travaux IHM (*Sketching as Inquiry*, **Lewis & Sturdee**) et loi de Hick : cadrer l'outil comme un brouillon d'exploration (*scratchpad*) plutôt qu'un canevas solennel, réduire les choix initiaux, bannir le blanc pur `#FFFFFF` par défaut au profit d'un papier teinté doux, ouvrir directement un carnet prêt à l'emploi, et proposer des amorces d'échauffement optionnelles.

7. **Standard OpenRaster (`.ora`)** :
   - Archive ZIP (`mimetype` non compressé `image/openraster`, `stack.xml`, `Thumbnails/thumbnail.png`, `mergedimage.png`, `data/layer*.png`), assurant la souveraineté et la pérennité des œuvres.

---

## 7. Verrous techniques identifiés & adaptations d'ingénierie

| Verrou technique | Impact sur matériel modeste | Adaptation retenue pour **Esquisse** |
| :--- | :--- | :--- |
| **Saturation RAM / espace d'adressage 32 bits** | Crash OOM dès quelques calques `4096×4096` + historique sur 2 Go de RAM | **Cache LRU de tuiles `256×256` avec éviction sur disque** (tuiles hors-écran/calques inactifs compressés LZ4 sur stockage interne) + plafond toile adaptatif (`2048×2048` par défaut sur 2 Go). |
| **Disparités GPU & Android 11** | `GLFrontBufferedRenderer` optimal surtout sur Android 13+ ; `framebuffer_fetch` absent de certains GPU | **Architecture à 2 chemins** : chemin rapide (`GLFrontBufferedRenderer` + `EXT/ARM_shader_framebuffer_fetch`) et chemin universel (texture de trait humide composée sur cache aplati des calques figés + repli FBO ping-pong). |
| **Mélange de pigments réaliste** | Kubelka-Munk spectral complet trop coûteux pour du 60 FPS mobile | **LUT spectrale précalculée** (quelques Ko) : 2–3 lectures de texture en fragment shader pour un mélange pigmentaire naturel au coût du RVB. |
| **Rejeu rapide du journal de commandes** | Rejouer 10 000 traits depuis le début pour forker l'historique prendrait plusieurs secondes | **Checkpoints périodiques** (snapshot compressé des tuiles tous les ~50–100 traits) : rechargement du checkpoint le plus proche + rejeu des quelques traits restants. |
| **Points parasites aux gestes 2 doigts** | Le 1er doigt touche 15–30 ms avant le 2e et laisse un point sur la toile | **Validation différée (~35–40 ms)** sur le buffer humide : annulation silencieuse sans entrée *Undo* si un second doigt ou une paume (`getTouchMajor()`) apparaît dans cette fenêtre. |

---

## 8. Budget mémoire cible sur l'appareil témoin

> **Statut : estimations à valider** par le test de faisabilité de la Phase 1. Chaque ligne sera remplacée par la valeur mesurée (`dumpsys meminfo`) sur la `SM-T510`.
>
> **Révisé** dans `docs/architecture.md` §4.2 : l'architecture ajoute le masque de trait humide, l'anneau de relecture et les tuiles de travail (7 Mo), pris sur le pool. C'est ce tableau-là qui fait foi.

### Contraintes mesurées (`SM-T510`, novembre 2026)
- RAM totale : **1,94 Go** ; RAM libre une fois le système chargé : **~450 Mo**.
- Tas Java plafonné à **192 Mo** (`dalvik.vm.heapgrowthlimit`).
- Processus 32 bits (`armeabi-v7a`).

### Cible : 200 Mo de PSS au maximum au premier plan
Hypothèses : toile `2048×2048`, écran `1200×1920`, tuile `256×256` RGBA8 = 256 Ko.

| Poste | Budget (Mo) | Justification |
| :--- | ---: | :--- |
| Base de l'appli (runtime, interface, bibliothèques) | ~60 | Incompressible ; garder l'interface et les dépendances sobres |
| Tampons d'affichage (3 × `1200×1920`) | ~28 | Imposés par l'écran |
| Deux composites GPU : calques **sous** et **au-dessus** du calque actif | 32 | Le GPU n'affiche que 3 images, quel que soit le nombre de calques |
| Calque actif sur GPU | 16 | Seul calque « vivant » pendant le tracé |
| Pool de tuiles décompressées en RAM | 32 | 128 tuiles chaudes |
| Tuiles compressées LZ4 en RAM | 16 | Calques inactifs |
| Historique en RAM | 8 | Au-delà : sur disque |
| Brosses et textures | 5 | < 3 Mo d'assets prévus |
| **Total** | **~197** | |

### Principes qui rendent ce budget tenable
1. **Le GPU ne voit jamais tous les calques** : trois images seulement (composite du dessous, calque actif, composite du dessus). Changer de calque actif recompose les deux composites une fois.
2. **Rien de vide n'est stocké** : tuile jamais touchée = non allouée ; tuile uniforme = une seule couleur.
3. **Quatre étages de stockage** : GPU → RAM décompressée → RAM compressée (LZ4) → disque, avec montée et descente des tuiles selon l'usage. Avec un remplissage de ~30 % et une compression ×4 (à mesurer), un calque pèse ~1,2 Mo compressé : une douzaine de calques tiennent dans les 16 Mo, les suivants passent sur disque.
4. **Plafond de toile selon l'appareil** : `2048×2048` par défaut sur 2 Go (une toile `4096×4096` multiplie chaque poste par 4).

### Pièges à éviter
- Pas de double copie complète GPU/RAM : à la fin d'un trait, relire vers la RAM uniquement les tuiles modifiées (annulation, sauvegarde).
- Pas de textures en virgule flottante (RGBA16F double tout) : 8 bits par canal suffisent pour le croquis.
- Pas d'image intermédiaire pleine taille pour l'export, la galerie ou l'import (voir `specs/fonctionnalites.md`, section 5).
- Si la base mesurée dépasse 60 Mo, réduire le pool de tuiles, jamais la qualité du trait.
