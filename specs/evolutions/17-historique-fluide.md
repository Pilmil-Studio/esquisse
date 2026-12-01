# 17. Historique fluide sur toutes les tablettes

> Besoin : « Le trait doit suivre le doigt sur une petite tablette, sans qu'on retire quoi que ce soit aux tablettes plus puissantes. »

Lire d'abord les [règles communes](README.md). C'est une évolution d'infrastructure : **aucune fonctionnalité ne change**. Mêmes 200 étapes d'annulation, mêmes calques, même taille de toile partout. Seuls changent le moment et la vitesse du travail invisible (relecture des tuiles, compression, rangement de l'historique), réglés selon l'appareil.

## Point de départ (branche `perf/relectures-fix`)

Après chaque trait, `Engine::endStroke` demande la relecture GPU → CPU de chaque tuile 256×256 touchée. Au ramassage, chaque tuile coûte :
- une lecture de l'ancienne version dans le magasin ;
- une compression LZ4 pour l'historique ;
- une écriture de la nouvelle version.

Tout cela se passe sur le thread GL, le même que celui du trait. Déjà fait :
- relectures jamais bloquantes à la demande (file des différées, ordre FIFO conservé) ;
- aucun ramassage pendant un trait ;
- une seule attente dans le travail de fond ;
- instantané d'historique sans recompression pour les tuiles WARM et COLD.

Reste un coût proportionnel à la taille du trait, sur le thread GL, juste après le lever.

## Ordre conseillé

| Phase | Objet | Taille | Dépend de |
|---|---|---|---|
| 0 | Mesure de référence sur SM-T510 | S | — |
| 1 | Profil d'appareil et budgets réglables | M | 0 |
| 3 | Compression de l'historique sur un thread à part | M | 1 (taille de la réserve) |
| 2 | Régulateur du travail de fond | S | 1, 3 |
| 4 | Historique récent sur le GPU | L | 0 à 3, **et seulement si la mesure le justifie** |

La numérotation reprend celle de la discussion : la phase 3 passe avant la 2, car le régulateur a besoin d'un travail qu'il peut doser.

---

## Phase 0 : mesure de référence

Sans chiffres, pas de décision sur la phase 4.

- **Journal « fin de trait ».** Dans la variante « mesure » seulement (`BuildConfig.DIAGNOSTIC_LOGS`), quand `drainCommandsOnGlThread()` termine un trait, écrire `EsqBlock` avec la durée du drain qui contient la fin, le nombre de tuiles touchées et `readback_pending`.
- **Scénario fixe sur SM-T510.**
  - Pinceau doux, taille 24, vue zoomée ×3.
  - 10 traits longs (2 à 4 s) qui couvrent chacun 20 à 40 tuiles, enchaînés à moins de 300 ms d'intervalle.
  - Puis 10 annulations et 10 rétablissements.
- **Mesures, sur trois versions : v0.3.1, `perf/relectures-fix`, puis chaque phase.**
  - durée du drain de fin de trait (p50, p95, max) ;
  - délai de la première image du trait suivant (`EsqStart`, image 1) ;
  - p99 de `render_front` pendant le trait ;
  - temps d'une annulation, du toucher à l'image ;
  - images manquées par seconde de trait, d'après une trace Perfetto (`scripts/mesure-trait.sh`).
- **Livrable.** Un tableau dans `bancs/historique/<date>-SM-T510.md`, et la trace commitée avec la version testée.

**Cibles pour la fin des phases 1 à 3, sur SM-T510 :**
- drain de fin de trait p95 ≤ 4 ms ;
- première image du trait suivant ≤ 20 ms, même enchaîné à 150 ms du lever précédent ;
- aucune image manquée attribuable au travail de fond ;
- annulation ≤ 50 ms.

---

## Phase 1 : profil d'appareil et budgets réglables

**Idée.** Les constantes qui règlent le travail de fond deviennent des réglages, choisis une fois par appareil. Une tablette modeste range plus tôt et par petites tranches. Une tablette puissante garde plus en mémoire et range plus vite.

### Réglages du moteur (constantes actuelles → champs d'un profil)

| Réglage | Aujourd'hui | Modeste | Standard | Puissant |
|---|---|---|---|---|
| Emplacements PBO (`kPboRingSize`) | 8 | 8 | 16 | 32 |
| Tuiles ramassées par image hors trait (`kMaxReadbackTilesPerFrame`) | 2 | 1 | 2 | 4 |
| Seuil haut de la file (`kReadbackHighWater`) | 96 | 64 | 128 | 256 |
| Historique en RAM avant passage au disque (`kMaxUndoRamBytes`) | 8 Mo | 8 Mo | 24 Mo | 64 Mo |
| Tranche de travail de fond (`engine.idle(4000)`) | 4 ms | 3 ms | 4 ms | 6 ms |
| Tampons du thread de compression (phase 3) | — | 4 | 8 | 16 |
| Tuiles d'historique sur GPU (phase 4) | — | 32 | 128 | 512 |

Les valeurs « Modeste » sont un point de départ, à ajuster avec la phase 0.

### API
Ajouter une section datée dans `engine/include/esquisse_engine.h` :

```c
typedef struct {
    uint32_t pbo_ring;            /* 4..32 */
    uint32_t readback_per_frame;  /* 1..8 */
    uint32_t readback_high_water; /* 16..512 */
    uint32_t undo_ram_bytes;      /* 4 Mo..128 Mo */
    uint32_t worker_buffers;      /* 0 = pas de thread (phase 3) */
    uint32_t gpu_undo_tiles;      /* 0 = désactivé (phase 4) */
} es_perf_profile;
int es_set_perf_profile(es_engine* e, const es_perf_profile* p); /* avant es_gl_init ; bornes appliquées */
```

- **Branchement.** Passer par `esquisse_engine_c.cpp`, le JNI et `EsquisseEngine.kt`.
- **Valeurs par défaut.** Sans appel, le profil reprend les valeurs actuelles.
- **Réglages lus à l'exécution.** Les constantes de `Engine.hpp` et `GlesRenderBackend.cpp` deviennent des membres lus dans le profil. L'anneau PBO est alloué à `init()` avec la taille du profil.

### Classement de l'appareil (Kotlin, `engine/DeviceProfile.kt`)
- **Entrées :**
  - mémoire, via `MemoryBudget` existant et `ActivityManager.MemoryInfo` ;
  - nombre de cœurs et fréquence maximale (`/sys/devices/system/cpu/cpu*/cpufreq/cpuinfo_max_freq`, lecture tolérante aux erreurs) ;
  - un micro-banc au premier lancement, sur un thread de fond : compression LZ4 de 4 tuiles synthétiques, en moins de 50 ms au total. Il passe par une fonction de test exposée par le moteur, par exemple `es_bench_lz4`.
- **Sortie :** l'une des trois classes, gardée dans les préférences avec un numéro de version, et recalculée si l'appli ou le système change de version.
- **Repli :** en cas de doute, choisir la classe la plus modeste.
- **Forçage (variante « mesure ») :** une ligne `profil=modeste|standard|puissant` dans `diag.txt` (fichier externe déjà lu par `readDiagSwitches`).

### Tests
- **JUnit :** classement à partir d'entrées synthétiques (2 Go et 8 cœurs lents → modeste ; 6 Go et cœurs rapides → puissant ; lecture `/sys` impossible → modeste).
- **gtest :** la même suite de traits, d'annulations et de rétablissements, avec les trois profils et une latence de relecture, donne des pixels et un historique identiques. Seul le minutage change.
- **GLES (Mesa) :** l'anneau de 4 et l'anneau de 32 relisent correctement 100 tuiles.

### Critère de fin
CI verte. Sur SM-T510, le profil « modeste » est détecté, et la phase 0 refaite ne régresse sur aucune mesure.

---

## Phase 3 : compression de l'historique sur un thread à part

**Idée.** Au ramassage d'une tuile HOT, le thread GL ne fait plus qu'une copie de 256 Ko, de l'ancienne version vers un tampon de réserve. Un thread travailleur classe la tuile (vide ou uniforme), la compresse en LZ4 et rend un `UndoTileSnapshot`. La tablette a 8 cœurs, dont 6 presque inactifs pendant le dessin.

- **Le thread.** Un seul travailleur, propre au moteur, sur le modèle du fil de `JournalWriter` (`engine/src/doc/journal.cpp` : mutex, condition_variable, arrêt propre). Il a une priorité basse (`setpriority`, l'équivalent de `THREAD_PRIORITY_BACKGROUND`).
- **La réserve.** `worker_buffers` tampons de 256 Ko, alloués à l'ouverture du document. Si la réserve est vide, on compresse sur place, comme aujourd'hui : la mémoire reste bornée et rien ne bloque.
- **Le retour.** Les résultats reviennent au thread GL et sont insérés à leur place dans l'entrée en attente (`pendingUndoEntries_`, même ordre de tuiles). Ils sont récupérés au début de `collectReadyReadbacks` et dans `pumpReadbacks`.
- **L'historique complet.** Une entrée ne passe dans `undoStack_` que quand toutes ses tuiles sont relues et compressées.
- **Les points de synchronisation.** Ils attendent le travailleur : `flushAndCollectReadbacks` et tous ses appelants (undo, redo, checkpoint, fermeture, sélection, calques), `trim(2)`, et `es_engine_destroy`.
- **Le magasin de tuiles reste mono-thread.** Le travailleur ne touche qu'à ses tampons et à son contexte LZ4.
- **Plus tard.** Le passage d'entrées d'historique sur le disque (`spillUndoEntry`) pourra suivre le même chemin. L'écriture disque est déjà confiée à un écrivain asynchrone ; seule la préparation reste sur le thread GL.

### Tests
- Tous les tests d'historique existants passent à l'identique, avec `worker_buffers` = 0 et = 8.
- Une suite aléatoire à graine fixe : 50 traits, annulations, rétablissements et changements de calque, avec latence de relecture. Les pixels sont identiques avec et sans travailleur.
- Fermeture du moteur pendant que le travailleur a du travail : ni plantage ni fuite. Ajouter un job CI hôte avec `-fsanitize=thread` sur ces tests, s'il reste sous 5 minutes.

### Critère de fin
CI verte. Phase 0 refaite : drain de fin de trait p95 ≤ 4 ms sur SM-T510.

---

## Phase 2 : régulateur du travail de fond

**Idée.** Le travail de fond ne prend que le temps libre réellement mesuré. Il recule dès qu'une image coûte cher et avance quand tout est calme. Une tablette puissante range presque tout de suite ; une modeste étale le travail sans à-coups.

- **Mesure.** Le thread GL connaît déjà le coût de chaque image front (`PerfProbe` : `stroke_add` et `render_front`). Le thread UI connaît l'intervalle entre images (`Choreographer`).
- **Règle, dans une classe Kotlin pure `IdleGovernor`, testable en JUnit :**
  - pendant un trait : aucun travail de fond, comme aujourd'hui ;
  - après le lever, à chaque tranche : `budget = clamp(0,5 × intervalle d'image − coût moyen de la dernière image, 1 ms, tranche max du profil)` ;
  - si une image manquée est détectée (intervalle supérieur à 1,5 fois l'intervalle nominal) dans les 500 ms : budget divisé par 2 pendant 1 s ;
  - après 500 ms sans image manquée : budget multiplié par 1,5, jusqu'à la tranche max du profil.
- **Branchement.** `CanvasSurface.scheduleEngineIdle()` passe le budget du régulateur à `engine.idle(budgetUs)`, au lieu de 4 ms fixes. Les tranches s'enchaînent au rythme des images (`postFrameCallback`), et non en boucle sur le thread UI.
- **Diagnostic.** Le journal `EsqDiag` donne le budget courant et les images manquées.

### Tests
- **JUnit :**
  - stabilité, sans oscillation sur une suite de coûts constants ;
  - recul après une image manquée ;
  - remontée après le calme ;
  - bornes du profil respectées.
- **Sur tablette :** le scénario de la phase 0 ne compte aucune image manquée dans les 2 s qui suivent un lever.

### Critère de fin
CI verte, mesure tablette conforme.

---

## Phase 4 : historique récent sur le GPU (conditionnelle)

**À lancer seulement si**, après les phases 1 à 3, la phase 0 montre encore l'un de ces écarts sur SM-T510 :
- un drain de fin de trait p95 au-delà de 8 ms ;
- une annulation au-delà de 50 ms ;
- des images manquées liées aux relectures.

**Idée.** Ne plus relire les tuiles vers le CPU après chaque trait.
- **Copie-sur-écriture.** Avant d'écrire dans le calque actif (`commitWet`, `stampDirect`, `uploadActiveTile`), le backend copie l'ancien contenu des tuiles touchées dans un **atlas d'historique sur le GPU**. C'est une copie GPU → GPU (`glBlitFramebuffer`), quasi gratuite et sans synchronisation CPU.
- **Annulation et rétablissement.** Ils deviennent des copies GPU, donc instantanées pour les étapes récentes.
- **Le magasin CPU.** Il est mis à jour par lots, au calme : checkpoint, changement de calque, export, `trim`, ou atlas plein.

### Conception
- **L'atlas.** Une texture RGBA8 de `gpu_undo_tiles` emplacements de 256×256 : 32 sur SM-T510 (8 Mo), jusqu'à 512 sur une tablette puissante (128 Mo, si `MemoryBudget` le permet). Les emplacements sont alloués en anneau.
- **L'historique.** `UndoTileSnapshot` reçoit une forme `Gpu` (emplacement de l'atlas).
- **Atlas plein.** Les plus anciennes formes `Gpu` sont relues vers le CPU, de façon non bloquante et par la file actuelle. Elles sont compressées par le travailleur de la phase 3, puis l'emplacement est libéré. L'historique garde ses 200 étapes : seules les plus récentes sont instantanées.
- **Tuiles « sales sur GPU ».** Le magasin CPU marque les tuiles dont la vérité est sur le GPU. Avant toute lecture du magasin qui en a besoin, la tuile est relue : `es_read_composite_patch`, exports, miniatures, checkpoint, changement de calque actif.
- **Perte du contexte GL.** `es_gl_release` vient de la mise en veille ou de la destruction de la surface. Avant elle, relire en bloquant les tuiles sales et les emplacements de l'atlas, puis les ranger : c'est acceptable, car l'appli passe en arrière-plan. À mesurer et à documenter. À la reprise, l'historique est sur le CPU.
- **Journal et reprise après arrêt brutal.** Inchangés : les traits sont toujours journalisés, et la reprise rejoue depuis le dernier checkpoint.
- **Mémoire.** Sur `onTrimMemory`, l'atlas se vide vers le CPU et rétrécit (niveau 1 : moitié ; niveau 2 : zéro).

### Tests
- **Implémentation de référence.** Le chemin actuel (relecture à chaque trait) reste disponible avec `gpu_undo_tiles = 0`. Il sert de référence et de repli.
- **Équivalence exhaustive.** Suites aléatoires à graine fixe : traits, annulations, rétablissements, calques, sélection, remplissage, import, checkpoint, `gl_release` et `gl_init`, fermeture et réouverture. On vérifie les pixels affichés et le fichier enregistré, identiques au chemin de référence. Le backend CPU et GLES sous Mesa sont tous deux couverts.
- **Atlas plein en plein trait :** pas de blocage, ordre de l'historique conservé.
- **Perte de contexte** entre deux traits, puis annulation de 10 étapes : pixels exacts.

### Risques
- Le contexte GL recréé par `GLFrontBufferedRenderer` : à vérifier sur Android 11.
- La mémoire graphique partagée sur les appareils 2 Go.
- La complexité de l'historique. Garder le chemin de référence tant que la tablette n'a pas validé.

### Critère de fin
CI verte, équivalence prouvée. Phase 0 refaite : annulation ≤ 16 ms pour les étapes dans l'atlas, et aucune relecture pendant ou juste après un trait.

---

## Écarté
**Recalculer les tuiles sur le CPU à partir du journal** au lieu de les relire depuis le GPU : le rendu CPU et le rendu GPU ne sont pas identiques au pixel près (flottants, masque humide 16 bits), et l'image pourrait changer légèrement à la réouverture.

## Compte rendu attendu, à chaque phase
- les fichiers touchés et l'API ajoutée ;
- les valeurs de profil retenues ;
- le pic mémoire ;
- le run CI ;
- le tableau de mesures SM-T510 avant / après ;
- les points ouverts.
