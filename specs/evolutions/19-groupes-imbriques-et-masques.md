# 19. Groupes de calques imbriqués et masques de fusion

> Besoin : « Je range mes calques en dossiers dans des dossiers, je masque une partie d'un calque ou d'un dossier sans rien effacer, et je retrouve tout cela dans Photoshop ou Krita. »

Lire d'abord les [règles communes](README.md) et [09-calques-complets.md](09-calques-complets.md), dont cette évolution **remplace la partie C** (« un seul niveau de groupe ») et **reprend la partie B** (modes de fusion). Elle clôt aussi la cible `#29` (masques 8 bits).
Elle est écrite pour être confiée telle quelle à un développeur ou à un agent, par étapes (section 8).

## 1. Décisions

Décisions validées :
- **Groupes imbriqués d'emblée.** Pas d'étape intermédiaire « un seul niveau » : le modèle de données est un arbre, la composition est récursive.
- **Profondeur bornée par l'appareil** : 4 niveaux de groupes sur 2 Go de RAM, 8 niveaux à partir de 6 Go (palier `RamTier`, section 2).
- **Tampons de composition temporaires de 256×256**, alloués paresseusement et réutilisés tuile par tuile. Jamais de tampon de la taille de la toile.
- **Masques de fusion 8 bits** : une tuile de masque vaut 256×256×1 octet, soit 64 Ko ; absence de tuile = valeur par défaut du masque (255 par défaut = tout révélé).

Décisions prises ici (à contester avant de coder, pas pendant) :
- Le **mode « Transmettre »** (`PassThrough`) est le mode par défaut d'un groupe, comme dans Photoshop. Il n'utilise aucun tampon quand l'opacité vaut 1 et qu'il n'a pas de masque.
- Les ids de groupes viennent de la **même séquence d'ids de calques** (`u16`, 65 534 au plus). Un groupe n'a **aucune tuile de pixels**.
- Les **masques existants** (plan hérité, voir 2.2) sont migrés vers le nouveau format à l'ouverture ; le plan hérité n'est plus jamais écrit.
- La transformation d'un calque **transforme aussi son masque** (masque lié). Le délier est hors périmètre.
- Un groupe **peut servir de base d'écrêtage**, mais **ne peut pas être lui-même écrêté** (v1).
- Un document de version 4 n'est **pas lisible par une version antérieure** de l'appli : refus propre (`UnsupportedVersion`), document intact. Un document sans groupe ni masque reste écrit en version 2, octet pour octet comme aujourd'hui.

## 2. État actuel (constaté dans le code, à ne pas réinventer)

### 2.1 Calques et modes
- `LayerState` (`engine/src/doc/doc_state.hpp`) : `id`, `order`, `opacity`, `blend_mode`, `visible`, `alpha_lock`, `clip`, `name`. Pas de parent, pas de type.
- Modes présents (`BlendMode`, `esquisse_engine.h`, valeurs 0 à 10) : Normal, Produit (Multiply), Superposition (Screen), Incrustation (Overlay), Assombrir, Éclaircir, Densité couleur − (`ColorDodge`), Addition, Lumière douce, Teinte, Couleur.
- Modes **manquants** : Densité couleur + (`ColorBurn`), Lumière crue (`HardLight`), Différence, Exclusion, Saturation, Luminosité.
- `es_layer_copy_group` / `es_layer_copy_group_with_props` fabriquent une **copie** de plusieurs calques, créée masquée ; `es_layer_set_group_hidden` masque des calques à l'affichage pour la durée de la session (timelapse). Aucune des deux n'est un groupe de document. Elles restent telles quelles.
- Composition : `below`, `active`, `above` sur le GPU ; **mode final** (`needsFinalMode`, `finalTileBegin/Apply/End`) quand un calque non Normal est au-dessus du calque actif ou que le calque actif est écrêté (`docs/architecture.md` §6.1, §6.5).

### 2.2 Masques : il en existe déjà un, au mauvais format pour cette évolution
- Le masque actuel est un **plan de tuiles RGBA** (`kLayerMaskPlane = 1 << 48` dans la `TileKey`, `ColdStorage.hpp`), 256 Ko par tuile, dont seul le canal alpha compte : **alpha = quantité masquée** (0 = visible, 255 = caché).
- Il ne se crée que depuis une sélection (`es_layer_set_mask(e, id, 1)`) et se retire par `es_layer_set_mask(e, id, 0)`. Aucune édition au pinceau. `es_layer_has_mask` balaie toutes les tuiles.
- Il s'applique à la lecture de la tuile (`Engine::applyLayerMask`) : `pixel × (255 − alpha_masque)` avec `pixel_math::mul255`.
- `state.bin` passe en **version 3** dès qu'une tuile de masque existe (`kDocStateVersionWithMasks`) ; sinon version 2. La version 1 reste lisible.
- Journal : `LayerOpKind::SetMask = 7` (charge utile : `SelectionDesc`).
- Les exports ignorent les masques : ORA ne les connaît pas, l'import PSD les écarte avec un avertissement et aplatit les groupes (`PsdReader.hpp`), l'import ORA aplatit les piles imbriquées (`OraCodec.hpp`).

### 2.3 Palier matériel (côté Kotlin, déjà livré avec cette spec)
- `RamTier` (`app/.../engine/DeviceProfile.kt`) donne par palier de RAM : `maxGroupDepth` (4 / 6 / 8 / 8), `maxLayers` (24 / 48 / 100 / 200), `groupBufferBytes` (profondeur × 256 Ko : 1 Mio à la profondeur 4, 2 Mio à 8).
- `CapacityProfile.resolve(...)` et `DeviceProfile.sessionCapacity(context)` fournissent ces valeurs ; `MemoryBudget.calculate(..., tier)` en tire le plafond de budget (200 Mio inchangés sur 2 Go).
- L'appli les transmet au moteur par `es_set_limits` (section 5.5). **Sans cet appel, le moteur applique les limites du palier 2 Go** (profondeur 4, 24 calques).

## 3. Partie A : groupes de calques imbriqués

### 3.1 Modèle de données

`LayerState` gagne (version 4 de `state.bin`) :

| Champ | Type | Sens |
| :--- | :--- | :--- |
| `kind` | `u8` | 0 = calque, 1 = groupe |
| `parent_id` | `u32` | id du groupe parent, 0 = racine |
| `group_flags` | `u8` | bit 0 : replié dans l'interface ; bit 1 : masque présent ; bit 2 : masque actif ; autres : 0 |
| `mask_default` | `u8` | valeur d'une tuile de masque absente (255 = révélé, 0 = caché) ; sans effet sans masque |

Les champs de masque valent pour les calques **et** les groupes ; `group_flags` sert donc à tous les nœuds (bit 0 sans effet sur un calque).

Ordre et invariants. La liste plate `layers` reste ordonnée du bas vers le haut, comme aujourd'hui.
- Le **sous-arbre d'un groupe est contigu** et commence **au groupe lui-même** : `[G, enfant 1, …, enfant n]`, l'enfant 1 étant le plus bas. Un groupe est donc rangé juste **sous** ses enfants dans la liste.
- Un document sans groupe (`parent_id = 0` partout, `kind = 0`) a exactement la liste plate d'aujourd'hui : **le chemin de composition d'origine est conservé tel quel** (`hasGroups_ == false`), au bit près, sans surcoût.
- `parent_id` désigne un groupe existant, placé avant le nœud dans la liste ; pas de cycle ; profondeur de groupes ≤ `kGroupDepthHardMax = 16` (limite de format, indépendante du palier).
- Profondeur : un groupe à la racine a la profondeur 1 ; ses sous-groupes 2, etc. **La limite du palier porte sur la profondeur des groupes** (un calque dans un groupe de profondeur 4 est autorisé).
- Un groupe : nom, opacité, visibilité, mode (un mode de fusion **ou** `ES_BLEND_PASS_THROUGH`), masque éventuel. `alpha_lock` et `clip` y sont forcés à 0.
- Un groupe ne porte **aucune tuile de pixels**. Seul son plan de masque peut avoir des tuiles.

Validation à la lecture de `state.bin` : toute violation (parent inconnu, cycle, sous-arbre non contigu, profondeur > 16, groupe avec tuiles de pixels) est **réparée** (le nœud fautif et son sous-arbre remontent à la racine, un groupe vide est conservé) et signalée au journal de diagnostic ; jamais d'arrêt ni de perte de pixels. Le `crc32` reste le garde-fou de corruption.

Format `state.bin` :
- Version écrite : **2** si ni groupe ni masque ; **4** sinon. La version **3** n'est plus écrite, elle reste lue (migration, 3.5 et 4.2).
- Enregistrement de calque v4 = enregistrement v2 + `kind:u8, parent_id:u32, group_flags:u8, mask_default:u8` (7 octets). La constante de taille minimale (`kLayerSerializedMinBytesV2`) reçoit son pendant V4.
- Constantes : `kDocStateVersionWithGroups = 4`. Une version inconnue (> 4) renvoie `DocStatus::UnsupportedVersion`, comme aujourd'hui.

### 3.2 Composition d'une tuile

Pour la tuile `(tx, ty)`, le moteur compose les enfants de la racine du bas vers le haut dans un accumulateur `acc` (RGBA8 prémultiplié 256×256), avec `composeNode` :

```
composeNode(nœud, acc, profondeur):
  si nœud masqué, ou opacité == 0, ou sous-arbre vide sur cette tuile : retour    // aucun tampon alloué
  si calque :
      px = tuile du calque (lue dans le magasin) ; px ×= masque(px) si masque actif
      fusion de px dans acc : opacité, mode, écrêtage (inchangés)
  si groupe isolé (mode ≠ Transmettre) :
      B = tampon[profondeur]  (transparent)
      pour chaque enfant : composeNode(enfant, B, profondeur + 1)
      B ×= masque du groupe si actif
      fusion de B dans acc : opacité du groupe, mode du groupe, écrêtage éventuel de la base
  si groupe Transmettre :
      si opacité == 1 et pas de masque : pour chaque enfant : composeNode(enfant, acc, profondeur + 1)
      sinon : S = tampon[profondeur] = copie de acc ;                // tampon de reprise
              pour chaque enfant : composeNode(enfant, acc, profondeur + 1)
              k = opacité × masque(px) ;  acc = S + (acc − S) × k   // en prémultiplié, par canal, arrondi mul255
```

Règles de précision :
- **Une seule fonction de fusion** pour calques et groupes (`pixel_math::blendMode`, `PixelMath.hpp`) : un groupe Normal d'opacité 1 contenant un calque Normal donne le même pixel que ce calque seul. Le test de la section 7 le vérifie.
- **Isolation** : à l'intérieur d'un groupe isolé, les modes des enfants se fondent contre `B`, jamais contre ce qui est sous le groupe. Un premier enfant sur `B` transparent donne sa propre couleur (formule W3C avec `αb = 0`).
- Le masque d'un nœud s'applique à son `px` ou à `B` **avant** l'opacité, le mode et l'écrêtage. Ordre fixe : masque, puis opacité, puis écrêtage, puis mode. Les trois premiers sont des produits : l'arrondi se fait à chaque `mul255`, dans cet ordre, et le test de référence reprend cet ordre.
- **Écrêtage aux frontières** (`clip`) :
  - la base d'un calque écrêté est le **calque non écrêté le plus proche en dessous, parmi ses frères** (même `parent_id`) ;
  - l'écrêtage **ne traverse jamais** une frontière de groupe : un calque écrêté qui est le premier de son groupe n'a pas de base et se comporte comme un calque normal ;
  - si la base est un groupe isolé, son alpha de base est celui de `B` **après masque, avant opacité** (même convention que la base-calque actuelle : alpha de la tuile après masque, sans l'opacité de la base) ;
  - **un groupe Transmettre ne peut pas servir de base** (il n'a pas de forme propre) : un calque écrêté situé juste au-dessus d'un groupe Transmettre se comporte comme un calque normal, et le menu « Écrêter » est grisé avec une explication ; les enfants écrêtés du groupe trouvent leur base parmi leurs propres frères.
  - plusieurs calques écrêtés consécutifs partagent la même base, comme aujourd'hui.
- **Visibilité** : un groupe masqué masque tout son sous-arbre. `es_layer_set_group_hidden` accepte des ids de groupes et masque le sous-arbre.
- **Tampons** : au plus un tampon par niveau de groupe (`B` d'un groupe isolé **ou** `S` d'un groupe Transmettre partiel, jamais les deux au même niveau). Le tampon du niveau `k` est alloué à la première tuile qui en a besoin, **réutilisé pour toutes les tuiles suivantes**, libéré par `es_trim(2)`, par `es_doc_close` et par le passage en arrière-plan (`releaseMemory`). Taille : 256×256×4 = 256 Ko par niveau, soit **1 Mio à la profondeur 4** et 2 Mio à la profondeur 8. Aucune allocation pendant un trait : les tampons de la profondeur courante du document sont préalloués à l'entrée en mode final de groupe (3.3).
- **Sous-arbre vide** : un groupe dont aucun descendant visible n'a de tuile non vide à `(tx, ty)` est sauté sans tampon. Le test se fait par `tileStore_->state(key)` récursivement, avec court-circuit au premier descendant non vide.

### 3.3 Calque actif dans un groupe, mode final

Le calque actif vit sur le GPU (texture `active`, masque humide) ; sa tuile n'est pas dans le magasin pendant un trait. Trois cas :

1. **Tous les ancêtres du calque actif sont Transmettre, visibles, d'opacité 1, sans masque** : équivalent à la liste plate. Le moteur garde `below / active / above` ; `below` et `above` sont calculés par `composeNode` sur les nœuds avant et après le calque actif dans l'ordre d'empilement aplati. Aucun nouveau contrat de rendu.
2. **Au moins un ancêtre isolé (ou Transmettre partiel)** : le moteur passe en **mode final de groupe** pour les tuiles touchées. `below` = ce qui est sous le groupe isolé **le plus extérieur** qui contient le calque actif. Le reste de la composition se fait avec les opérations ci-dessous.
3. **Des nœuds au-dessus du calque actif ne sont pas de simples Normal** : règle existante de `needsFinalMode`, étendue : un groupe au-dessus du calque actif est « Normal simple » seulement s'il est isolé, de mode Normal, et si tout son sous-arbre est Normal (associativité de la source-over). Un groupe Transmettre au-dessus du calque actif n'est jamais « Normal simple » dès qu'un descendant n'est pas Normal ; sinon il est traité comme ses enfants à plat.

Contrat de rendu v4 (`RenderBackend.hpp`, nouvelle section « Groupes isolés »). Séquence pour une tuile touchée :

```
finalTileBeginGrouped(tx, ty)           // tuile de travail niveau 0 = `below` seul (sans active)
  pour chaque nœud, du bas vers le haut, à partir de ce qui est sous le groupe isolé le plus extérieur :
    finalGroupPush()                    // empile un tampon 256×256 transparent (niveau + 1)
    finalTileApply(px, opacité, mode, clipBase)   // frères sous le calque actif, dans le groupe courant
    finalApplyActive()                  // applique active + wet (opacité, mode, écrêtage, masque du calque actif)
    finalTileApply(...)                 // frères au-dessus, dans le groupe courant
    finalGroupPop(opacité, mode, clipBase, masqueTuile)   // fusionne le tampon du sommet dans le niveau du dessous
  finalTileEnd()                        // écrit le résultat dans `above` à (tx, ty)
```

- `finalGroupPush` renvoie `false` au-delà de `maxGroupDepth` ; le moteur ne l'appelle jamais au-delà.
- `masqueTuile` : tuile de masque 8 bits (64 Ko) du groupe, ou `nullptr` ; `finalGroupPop` multiplie le tampon avant de fusionner.
- Implémentation CPU de référence : `CpuRenderBackend` (pile de tampons). Implémentation GLES : pile de textures 256×256 (ping-pong), même formule que `compositeTile`. Les méthodes ont une implémentation par défaut qui renvoie `false` (rendu sans groupes) ; le moteur retombe alors sur un affichage **sans** isolation (jamais un plantage) et le journal de diagnostic le note.
- Les tuiles non touchées sont déjà valides dans `above` (recomposition complète à l'entrée en mode final, par tranches, comme aujourd'hui).
- Un trait **dans un document sans groupe** n'emprunte jamais ce chemin.

### 3.4 Modes de fusion manquants (W3C Compositing Level 1)

`BlendMode` et `ES_BLEND_*` reçoivent, **sans toucher aux valeurs existantes** :

| Mode (interface) | Constante C | Valeur | Clé PSD | `composite-op` ORA |
| :--- | :--- | ---: | :--- | :--- |
| Densité couleur + | `ES_BLEND_COLOR_BURN` | 11 | `idiv` | `svg:color-burn` |
| Lumière crue | `ES_BLEND_HARD_LIGHT` | 12 | `hLit` | `svg:hard-light` |
| Différence | `ES_BLEND_DIFFERENCE` | 13 | `diff` | `svg:difference` |
| Exclusion | `ES_BLEND_EXCLUSION` | 14 | `smud` | `svg:exclusion` |
| Saturation | `ES_BLEND_SATURATION` | 15 | `sat ` | `svg:saturation` |
| Luminosité | `ES_BLEND_LUMINOSITY` | 16 | `lum ` | `svg:luminosity` |
| Transmettre (groupes seulement) | `ES_BLEND_PASS_THROUGH` | 32 | `pass` | `isolation="auto"` (voir 6.2) |

Formules : couleurs **non prémultipliées** `Cb` (dessous), `Cs` (dessus), alphas `αb`, `αs`. Résultat prémultiplié :
`co = αs·(1 − αb)·Cs + αb·(1 − αs)·Cb + αs·αb·B(Cb, Cs)` et `αo = αs + αb − αs·αb` (W3C Compositing and Blending Level 1, §5 et §10). Fonctions `B` :
- Densité couleur + : `1` si `Cb = 1`, sinon `0` si `Cs = 0`, sinon `1 − min(1, (1 − Cb) / Cs)`.
- Lumière crue : `Cs ≤ 0,5` → `Produit(Cb, 2·Cs)` ; sinon `Superposition(Cb, 2·Cs − 1)`.
- Différence : `|Cb − Cs|`. Exclusion : `Cb + Cs − 2·Cb·Cs`.
- Saturation : `SetLum(SetSat(Cb, Sat(Cs)), Lum(Cb))`. Luminosité : `SetLum(Cb, Lum(Cs))`. Mêmes fonctions auxiliaires (`Lum`, `SetLum`, `ClipColor`, `Sat`, `SetSat`) que Teinte et Couleur, déjà dans `PixelMath.hpp` (`blendLum`, `blendSetLum`) : **ne pas les dupliquer**, ajouter `SetSat`.
- Ajouter ces six cas dans `pixel_math::blendMode` **et** les shaders de `GlesShaders.hpp` (`compositeTile`, `finalTileApply`, `finalGroupPop`). La fonction `isValidBlendMode` du moteur accepte les valeurs 0 à 16, et 32 seulement pour un groupe.
- `ES_BLEND_PASS_THROUGH` sur un calque : `ES_ERR_ARGUMENT`.
- Interface : la liste des modes se présente par familles (Assombrir, Éclaircir, Contraste, Comparaison, Couleur), avec aperçu en direct, comme prévu en 09-B.

### 3.5 Contrat C (`esquisse_engine.h`, nouvelle section « v7, groupes et masques (évolution 19) »)

Codes d'erreur : ajouter `ES_ERR_LIMIT = -7` (profondeur de groupes ou nombre de calques au-delà des limites de l'appareil ; le document n'est pas modifié).

```c
/* --- Limites de l'appareil ----------------------------------------------------------------------- */
typedef struct {
    uint32_t max_group_depth;   /* 1..16, défaut 4 */
    uint32_t max_layers;        /* 1..65534, défaut 24 */
} es_limits;
int  es_set_limits(es_engine* e, const es_limits* l);   /* ES_OK ; valeurs hors bornes ramenées dans l'intervalle ; peut être appelé à tout moment */

/* --- Groupes -------------------------------------------------------------------------------------- */
enum { ES_BLEND_COLOR_BURN = 11, ES_BLEND_HARD_LIGHT = 12, ES_BLEND_DIFFERENCE = 13, ES_BLEND_EXCLUSION = 14,
       ES_BLEND_SATURATION = 15, ES_BLEND_LUMINOSITY = 16, ES_BLEND_PASS_THROUGH = 32 };
enum { ES_NODE_LAYER = 0, ES_NODE_GROUP = 1 };
typedef struct {
    uint32_t struct_size;       /* sizeof(es_node_info), à remplir avant l'appel */
    int id;
    int kind;                   /* ES_NODE_* */
    int parent_id;              /* 0 = racine */
    int depth;                  /* groupes : 1 à la racine ; calques : profondeur du groupe parent (0 à la racine) */
    int expanded;               /* groupes : 1 = déplié */
    float opacity;
    int blend_mode, visible, alpha_lock, clip;
    int has_mask, mask_enabled, mask_default;   /* mask_default : 0..255 */
    char name[64];
} es_node_info;
int  es_node_count(es_engine* e);                                   /* calques + groupes */
int  es_node_get(es_engine* e, int flat_index, es_node_info* out);  /* 0 = nœud le plus bas ; ordre plat de 3.1 */
int  es_group_add(es_engine* e, int parent_id, int index_in_parent);   /* groupe vide, Transmettre, renvoie l'id ; index -1 = au-dessus */
int  es_group_wrap(es_engine* e, const int32_t* ids, int count);       /* frères de même parent ; groupe créé à la place du plus haut */
int  es_layer_reparent(es_engine* e, int id, int new_parent_id, int index_in_parent);  /* calque ou groupe (avec son sous-arbre) */
int  es_group_ungroup(es_engine* e, int group_id);                     /* les enfants remontent au parent, à la place du groupe */
int  es_group_remove(es_engine* e, int group_id);                      /* supprime le groupe et tout son contenu */
int  es_group_flatten(es_engine* e, int group_id);                     /* un calque normal à la place, apparence conservée (voir plus bas) */
int  es_group_set_expanded(es_engine* e, int id, int expanded);        /* état d'interface : ni historique, ni journal */
```

Règles :
- **Compatibilité** : `es_layer_count`, `es_layer_get`, `es_layer_add`, `es_layer_move`, `es_layer_remove`, `es_layer_set_props`, `es_layer_duplicate`, `es_layer_merge_down` gardent leur signature et, **dans un document sans groupe, leur comportement exact**. `es_layer_count` / `es_layer_get` ne listent que les **calques** (pas les groupes), dans l'ordre plat : ils servent aux anciens appelants, le panneau des calques passe à `es_node_*`.
- Avec des groupes : `es_layer_add(index)` ajoute à la **racine** au rang `index` parmi les frères de la racine ; `es_layer_move(id, new_index)` déplace parmi les **frères** (rang parmi eux) ; changer de parent passe par `es_layer_reparent`. `es_layer_remove` sur un groupe : `ES_ERR_ARGUMENT` (utiliser `es_group_remove`). Un groupe ne peut pas être calque actif : `es_layer_set_active` renvoie `ES_ERR_ARGUMENT` (la sélection d'un groupe dans le panneau est un état d'interface).
- `es_layer_set_props` accepte `ES_BLEND_PASS_THROUGH` pour un groupe seulement ; `alpha_lock` et `clip` sur un groupe : ignorés (forcés à 0).
- `es_layer_reparent` refuse : cycle, profondeur finale d'un groupe > `max_group_depth` (`ES_ERR_LIMIT`), parent qui n'est pas un groupe (`ES_ERR_ARGUMENT`). Le calque **actif** peut être déplacé ; il reste actif.
- `es_group_wrap` : tous les ids doivent avoir le même parent (`ES_ERR_ARGUMENT` sinon) ; ils n'ont pas à être contigus : ils sont rangés dans le groupe dans leur ordre relatif.
- `es_group_ungroup` : l'opacité, le mode et le masque du groupe sont **perdus** ; si le groupe a un masque ou une opacité < 1 ou un mode isolé non Normal, l'interface le dit avant (confirmation). Alternative sans perte : `es_group_flatten`.
- `es_group_flatten` : produit **un calque** à la place du groupe, avec le nom, l'opacité, la visibilité et le masque du groupe ; ses pixels sont la composition isolée des enfants (calculée par tuiles). Un groupe Transmettre est d'abord traité comme isolé de mode Normal : **l'apparence peut changer** si des enfants ont un mode ≠ Normal ; l'interface avertit. Un groupe vide : `ES_ERR_STATE`.
- Verrou de groupe (côté appli, comme le verrou de calque) : l'identifiant du groupe entre dans `lockedLayers` et vaut pour tout son contenu (`atelier/GroupLocks.kt`). Il refuse le dessin et les autres écritures de pixels ou de masque, les réglages de composition, et tout déplacement, suppression, dissolution ou aplatissement qui toucherait le groupe. Visibilité, nom et duplication du groupe restent libres ; annuler et refaire ne sont pas bloqués.
- Opérations existantes sur un groupe : `es_layer_duplicate(group_id)` duplique **tout le sous-arbre** (nouveaux ids, noms suffixés, tuiles et masques copiés), au-dessus du groupe ; `es_layer_merge_down(group_id)` fusionne le groupe (apparence exacte) avec le calque du dessous, qui doit être un calque non verrouillé en alpha ; `es_layer_clear(group_id)` : `ES_ERR_ARGUMENT`.
- Limites : `es_layer_add`, `es_group_add`, `es_layer_duplicate`, `es_group_wrap` refusent avec `ES_ERR_LIMIT` si le nombre de **calques** dépasserait `max_layers` ou la profondeur `max_group_depth`. L'ouverture d'un document qui dépasse déjà les limites reste **permise** (lecture, dessin, composition) ; seules les créations sont refusées. La profondeur réelle du document dimensionne les tampons.
- Mémoire : `es_mem_stats` reçoit **en fin de structure** `uint32_t group_buffer_bytes;` et `uint32_t mask_tiles;`.

Journal et historique :
- Chaque opération structurelle = **une étape d'historique** et **un enregistrement `LAYER_OP`** dans une nouvelle version de sa charge utile (octet de version incrémenté, anciennes versions toujours lues). Nouvelles valeurs de `LayerOpKind` : `GroupAdd = 8`, `Reparent = 9`, `Ungroup = 10`, `GroupRemove = 11`, `GroupFlatten = 12`, `GroupWrap = 13`. `SetExpanded` n'est pas journalisée.
- Charges utiles : `GroupAdd` : `group_id:u32, parent_id:u32, index:i32` ; `Reparent` : `layer_id:u32, new_parent:u32, index:i32` ; `Ungroup` et `GroupRemove` : `group_id:u32` ; `GroupFlatten` : `group_id:u32, new_layer_id:u32` ; `GroupWrap` : `group_id:u32, parent_id:u32, count:u32, ids:u32[count]`. Les ids créés sont écrits dans l'enregistrement (rejeu déterministe, comme `SELECTION_TO_LAYER`).
- `UndoEntry` (`Engine.hpp`) : `LayerChange` reçoit `Structure`. L'entrée garde **la plage plate de `LayerState` modifiée avant l'opération** (au plus quelques centaines d'octets par calque, sans pixels) plus, pour `GroupRemove` et `GroupFlatten`, les instantanés de tuiles déjà utilisés par la suppression d'un calque. Annuler restaure la plage et les tuiles ; rétablir rejoue l'opération.
- `state.bin` et l'historique persisté (`UndoEntryIndex`) restent des listes de couples `(TileKey, ColdHandle)` ; la structure d'arbre d'une étape annulable est reconstruite à partir du journal, jamais d'un nouveau fichier.

## 4. Partie B : masques de fusion 8 bits (`#29`)

### 4.1 Stockage et sémantique
- Convention : **255 = révélé, 0 = caché** (l'inverse du plan hérité, aligné sur PSD, Krita, Procreate). Valeur **absente = `mask_default`**.
- Nouveau plan de tuiles : `kLayerMask8Plane = TileKey{1} << 49`. Une tuile = 256×256×1 octet = **65 536 octets (64 Ko)**, `kMaskTileBytes`.
- **Allocation paresseuse** : « ajouter un masque » n'alloue **aucune tuile**. Le masque existe par le drapeau `group_flags` bit 1 ; « tout révéler » = `mask_default 255`, « tout cacher » = `mask_default 0`. Une tuile n'est écrite que lorsqu'un trait, un remplissage ou une inversion y produit une valeur différente de `mask_default`. Une tuile qui redevient uniformément égale à `mask_default` est libérée.
- Le **magasin de tuiles** doit gérer deux tailles. Étape 0 de la section 8, **sans changement de comportement** : `TileStore` (`tiles/TileStore.hpp`) connaît la taille d'une tuile par clé (`tileBytes(key)`), le pool (`TilePool`) a une seconde classe d'emplacements de 64 Ko, l'état `Uniform` d'une tuile de masque stocke l'octet répété, `snapshotSource` / `Payload` (historique) utilise `tileBytes(key)`, et le budget HOT se compte **en octets** et non en emplacements. L'arène compressée et le stockage froid manipulent déjà des blocs opaques.
- Coût mémoire : une tuile de masque touchée = 64 Ko en HOT, bien moins une fois compressée (LZ4, les masques sont lisses) ; un masque entièrement peint sur 2048² = 64 tuiles = 4 Mio en HOT au pire. Le LRU existant (`trim`) s'applique sans règle spéciale.
- Un masque désactivé (`group_flags` bit 2 à 0) reste stocké mais est ignoré à la composition.

### 4.2 Migration depuis le plan hérité
- À l'ouverture d'un document en version 3, chaque calque dont le plan hérité (`kLayerMaskPlane`) a des tuiles reçoit `masque présent = 1`, `mask_default = 255`, et ses tuiles sont converties : `valeur = 255 − alpha`, écrites dans `kLayerMask8Plane` ; les tuiles héritées sont retirées de `tile_index`. Le résultat est écrit en version 4 au prochain checkpoint.
- **Historique** : les `UndoTileRef` qui désignent encore le plan hérité restent lisibles ; à la **restauration** d'un tel instantané, la tuile est convertie à la volée. Le plan hérité n'est **jamais écrit** (les nouveaux instantanés sont en 8 bits).
- **Journal** : l'ancien `LayerOpKind::SetMask = 7` rejoue en produisant le masque 8 bits : `valeur = couverture de la sélection`. Rendu identique à l'ancien code : `pixel × (255 − (255 − couverture)) = pixel × couverture` avec le même `mul255`.
- `es_layer_has_mask` lit le drapeau (O(1)), plus un balayage.

### 4.3 Cible d'édition Masque
Un calque (ou un groupe) avec masque peut recevoir les traits dans son masque :

```c
enum { ES_TARGET_PIXELS = 0, ES_TARGET_MASK = 1 };
int  es_edit_target_set(es_engine* e, int target);    /* ES_ERR_STATE si le calque actif n'a pas de masque, ou pendant un trait */
int  es_edit_target_get(es_engine* e);
```
- La cible est un état de **session** (revient à `ES_TARGET_PIXELS` quand le calque actif change, à l'ouverture, ou quand le masque est retiré). Elle est **écrite dans chaque enregistrement qui modifie des pixels** (voir journal ci-dessous), pour un rejeu exact.
- Un groupe n'étant jamais calque actif, **l'édition du masque d'un groupe** passe par `es_edit_target_set_node(e, node_id)` (4.4) : le nœud choisi (calque ou groupe) devient le porteur du masque édité, et `es_edit_target_set(ES_TARGET_MASK)` bascule les traits vers ce masque. Pour un calque, `es_edit_target_set` seul suffit (le porteur est le calque actif). Le calque actif pour les pixels reste `es_layer_set_active`.
- En cible Masque, la **couleur du trait** est convertie en niveau (luminance Rec. 709 sur les valeurs sRGB, `0,2126 R + 0,7152 G + 0,0722 B`). Le trait fusionne **vers ce niveau** : `m' = m + (niveau − m) × couverture × opacité`. La gomme revient vers 255 (révèle). Noir cache, blanc révèle, gris cache à moitié.
- Remplissage (`es_fill`), « Effacer la sélection » (`es_selection_erase`) : même règle (la dernière efface = niveau 0). La sélection active limite l'édition du masque comme celle des pixels ; le verrou alpha **ne s'applique pas** au masque ; aucune brosse à mélange (estompe) : refusée en cible Masque avec `ES_ERR_UNSUPPORTED`.
- Rendu pendant l'édition : le rendu reçoit `setActiveTarget(ActiveTarget::Mask)` et `uploadMaskedLayerTile(tx, ty, pixels)` (pixels du calque, RGBA8 prémultiplié, `nullptr` = transparent) ; la texture `active` contient alors le masque, **canal R seul** (niveau, avec alpha 255). `present` et `finalApplyActive` multiplient les pixels du calque par ce canal. L'écran montre donc le résultat du masque au fil du trait. Implémentation par défaut : `false` → le moteur compose le calque avec son masque d'avant le trait et ne met à jour qu'au lever.
- `commitWet` / `requestReadback` : la tuile relue est la texture `active` (RGBA8) ; le moteur en extrait le canal R et l'écrit en 8 bits. Aucune allocation nouvelle pendant le trait.
- **Latence** : toute modification du tracé se mesure avant et après (`AGENTS.md`). La cible Masque est mesurée avec `scripts/mesure-trait.sh` (variante « trait dans un masque »), le tracé en cible Pixels ne doit pas régresser.

### 4.4 Contrat C des masques

```c
enum { ES_MASK_REVEAL_ALL = 0, ES_MASK_HIDE_ALL = 1, ES_MASK_FROM_SELECTION = 2 };
typedef struct {
    uint32_t struct_size;
    int present, enabled, default_value;   /* default_value 0..255 */
    uint32_t tiles;                        /* tuiles de masque allouées */
} es_mask_info;
int  es_layer_mask_add(es_engine* e, int node_id, int mode);      /* ES_ERR_STATE s'il existe déjà ; FROM_SELECTION sans sélection : ES_ERR_STATE */
int  es_layer_mask_remove(es_engine* e, int node_id, int apply);  /* apply = 1 : appliqué aux pixels (calque seulement), 0 : jeté */
int  es_layer_mask_invert(es_engine* e, int node_id);
int  es_layer_mask_set_enabled(es_engine* e, int node_id, int enabled);
int  es_layer_mask_info(es_engine* e, int node_id, es_mask_info* out);
int  es_layer_mask_thumbnail(es_engine* e, int node_id, int max_side, uint8_t* out, int* out_w, int* out_h);  /* niveaux de gris, 1 octet par pixel */
int  es_edit_target_set_node(es_engine* e, int node_id);          /* nœud dont le masque reçoit les traits (voir 4.3) */
```
- `es_layer_set_mask(id, 1)` = `es_layer_mask_add(id, ES_MASK_FROM_SELECTION)` (si un masque existe déjà : il est **remplacé**, comme aujourd'hui) ; `es_layer_set_mask(id, 0)` = `es_layer_mask_remove(id, 0)`. Les deux gardent leur signature.
- `es_layer_mask_remove(..., apply = 1)` sur un **groupe** : `ES_ERR_UNSUPPORTED` en v1 (appliquer un masque de groupe = aplatir d'abord).
- `FROM_SELECTION` : `valeur = couverture` (comme l'ancien : conserver la sélection). Une sélection inversée par l'utilisateur donne le masque inverse.
- `invert` : `valeur → 255 − valeur`, `mask_default → 255 − mask_default`. Une tuile absente reste absente, seul `mask_default` change.
- Chaque opération = une étape d'historique (tuiles de masque avant/après dans `undo.pack`, plus la plage de `LayerState` pour `mask_default`/drapeaux) et un enregistrement `LAYER_OP` : `MaskAdd = 14` (`node_id, mode, SelectionDesc`), `MaskRemove = 15` (`node_id, apply`), `MaskInvert = 16`, `MaskEnable = 17` (`node_id, enabled`).
- Enregistrements existants : `STROKE_BEGIN`, `FILL`, `SELECTION_ERASE` reçoivent un octet **`target`** dans leur version suivante (absent = pixels dans les anciennes versions) ; `TRANSFORM` reçoit un drapeau **`with_mask`** (absent = 0 : un ancien rejeu **ne transforme pas** le masque, comme à l'époque).

### 4.5 Duplication, fusion, transformation, écrêtage
- **Duplication** (`es_layer_duplicate`) : le masque est copié avec le calque (tuiles de masque copiées octet pour octet, `mask_default`, drapeaux). Pour un groupe, tout le sous-arbre.
- **Fusion vers le bas** (`es_layer_merge_down`) : le résultat a **l'apparence exacte de l'affichage** : les masques des deux calques sont **appliqués** (cuits) dans les pixels, le calque résultant **n'a pas de masque**. L'interface le dit (« Fusionner applique les masques »). Annuler restitue calques et masques.
- **Aplatir toute la toile** (09-A ; `es_layer_flatten` est prévu mais absent de l'en-tête à ce jour) : même règle, un seul calque sans masque ni groupe.
- **Transformation** (`es_transform_*`, `es_layer_flip`, recadrage de la toile de l'évolution 10) : le masque suit le calque avec **la même matrice**, rééchantillonné en bilinéaire 8 bits ; les zones hors de l'ancien masque prennent `mask_default`. Une seule étape d'historique pour le calque et son masque. Transformation limitée à une sélection : appliquée au masque dans la même sélection.
- **Masque d'un calque écrêté** : le masque s'applique au calque **avant** l'écrêtage (3.2). L'alpha d'une base masquée est celui de la base après son masque : un masque sur la base masque donc aussi ses calques écrêtés.
- **Masque d'un groupe** : multiplie `B` (groupe isolé) ou module `acc − S` (groupe Transmettre partiel, 3.2) ; il ne multiplie pas les pixels des enfants un par un.
- **Verrou alpha, sélection, réglages de couleur, flou** (évolutions 2, 13, 15) : agissent sur les **pixels**, jamais sur le masque, sauf en cible Masque (4.3).

## 5. Intégration

### 5.1 Fichiers à toucher (moteur)
`engine/src/doc/doc_state.{hpp,cpp}` (modèle, version 4, migration), `engine/src/tiles/TileStore.{hpp,cpp}`, `TilePool.{hpp,cpp}`, `ColdStorage.hpp` (plan 8 bits, tailles par clé), `engine/src/core/Engine.{hpp,cpp}`, `EngineV2.cpp`, `EngineSelection.cpp` (composition, groupes, masques, historique), `RecordCodec.{hpp,cpp}` (nouvelles charges utiles), `engine/src/core/RenderBackend.hpp`, `engine/src/render_cpu/PixelMath.hpp`, `CpuRenderBackend`, `engine/render_gles/src/*` (shaders, pile de textures de groupes), `engine/include/esquisse_engine.h`, `esquisse_engine_c.cpp`, `engine/src/formats/{OraCodec,OraWriter,PsdReader,PsdWriter}.*`.

### 5.2 Fichiers à toucher (appli)
`app/src/main/cpp/jni/esquisse_jni.cpp`, `EsquisseEngine.kt` (enveloppes `nativeGroup*`, `nativeMask*`, `nativeSetLimits`, `nativeNodeGet`), panneau des calques (arbre indenté, chevrons de repli, glisser-déposer pour ranger, bouton « Grouper », bascule « Pixels / Masque » et vignette de masque), `values/strings.xml` et `values-en/strings.xml`.

### 5.3 Interface
- Cibles tactiles d'au moins 48 dp ; indentation de 16 dp par niveau, **limitée visuellement à 4 niveaux** (au-delà, on garde l'indentation et on fait défiler horizontalement la ligne, sans réduire les cibles) ; chaque ligne décrit pour TalkBack son niveau (« Calque Ombres, dans le groupe Personnage, niveau 2 »).
- Refus de profondeur : message clair (« Votre tablette accepte 4 niveaux de groupes ») ; jamais de plantage ni de silence.
- Glisser un calque sur un groupe l'y range ; sur le bord d'une ligne, l'insère avant/après. Un calque ne se glisse pas dans un groupe qui dépasserait la profondeur autorisée (cible grisée).
- Menu d'appui long : Dupliquer, Fusionner avec le dessous, Grouper, Dissocier, Aplatir le groupe, Ajouter un masque, Appliquer le masque, Supprimer le masque, Inverser le masque.
- Édition du masque : un contour marque la vignette active (pixels ou masque) ; ne pas lire d'état animé dans le corps d'un composable (piège de `AGENTS.md`).

### 5.4 Palier matériel
- Au démarrage, `DeviceProfile.sessionCapacity(context)` → `es_set_limits({ maxGroupDepth, maxLayers })`. Si le classement de l'appareil n'est pas encore connu, c'est le palier modeste (profondeur 4, 24 calques) ; l'appli rappelle `es_set_limits` quand la classe est connue.
- Les drapeaux `extendedColor16Bit` et `displayP3` de `CapacityProfile` ne sont **pas consommés** par cette évolution (couleur étendue : évolution ultérieure) ; ne rien en tirer ici.
- Les limites **ne coupent jamais** l'ouverture d'un document créé sur un appareil plus capable (4.1 : lecture permise, création refusée).

### 5.5 Budget mémoire (SM-T510, `docs/architecture.md` §4.2)
- Les tampons de groupes (1 Mio à la profondeur 4) sont **pris sur le pool décompressé** (22 → 21 Mo), jamais ajoutés au total de ~198 Mo. Le moteur les retranche de son budget à `es_set_limits`.
- Les tuiles de masque (64 Ko) sont comptées dans le pool comme les autres tuiles, en octets.
- Mettre à jour le tableau du §4.2 et le §6.1 de `docs/architecture.md` (groupes isolés, `finalGroup*`, masque 8 bits) dans le même changement que le code.

## 6. Partie C : allers-retours ORA et PSD (Jalon 3)

### 6.1 Principes
- Export : l'arbre complet (groupes, imbrication, nom, opacité, visibilité, mode, masques) ; `mergedimage.png` / composite PSD calculés par le **même composeur** que l'affichage, par rangées de tuiles, sans tampon pleine toile.
- Import : l'arbre est reconstruit. Tout ce qui dépasse `max_group_depth` de l'appareil est **aplati au niveau autorisé** avec un avertissement (« Groupes aplatis au-delà de 4 niveaux ») ; un mode inconnu devient Normal avec avertissement (règle de 09-B).
- Aller-retour au sein d'Esquisse : mêmes pixels de composition, même arbre, mêmes masques (test de la section 7), à l'arrondi près de l'opacité en PSD (8 bits : `round(opacité × 255) / 255`, écart ≤ 1/255).

### 6.2 OpenRaster (`<stack>`)
- `stack.xml` : un `<stack>` par groupe, imbriqués, **du haut vers le bas** dans le XML (ordre de la spécification) ; attributs `name`, `opacity`, `visibility` (`visible`/`hidden`), `composite-op` (table 3.4), `x`, `y` = 0. Le mode d'un groupe Transmettre s'écrit `isolation="auto"` ; un groupe isolé `isolation="isolate"` (**vérifier le nom et les valeurs de l'attribut contre la version de la spécification OpenRaster citée dans `OraCodec.hpp` avant de coder**).
- Remplace l'aplatissement actuel de l'import : `importOra` transmet au récepteur `beginGroup(meta)` / `endGroup()` (nouvelles méthodes **par défaut vides** de `OraLayerReceiver`, pour ne casser aucun récepteur existant ; un récepteur qui ne les surcharge pas obtient l'aplatissement d'aujourd'hui). `exportOra` reçoit les nœuds avec `kind` et `parent_index` en plus de `layersBottomToTop`.
- **Masques** : ORA n'en définit pas. Export : le masque est **cuit** dans le PNG du calque (alpha × masque) et un avertissement l'indique dans le compte rendu ; **aucun** attribut propriétaire n'est ajouté. L'aller-retour sans perte des masques passe par le PSD.

### 6.3 PSD
- **Groupes** : bloc `lsct` (« section divider », `PsdReader.cpp` le lit déjà) ; type 1 (dossier ouvert) ou 2 (dossier fermé, correspond à `replié`) sur l'enregistrement d'en-tête du groupe, type 3 (« bounding section divider ») sur l'enregistrement de fin. Les enregistrements sont stockés **du bas vers le haut** : divider (3), enfants, en-tête (1 ou 2) avec nom, opacité, visibilité, mode. Les enregistrements de groupe ont une zone de pixels vide (rectangle nul, canaux de longueur nulle).
- **Mode du groupe** : clé de mode de l'enregistrement ; `pass` = Transmettre, toute autre clé de la table 3.4 = groupe isolé avec ce mode. Si le bloc `lsct` porte la signature `8BIM` et une clé de mode, elle prime. Les modes PSD non pris en charge deviennent Normal (avertissement).
- **Masque de calque** : canal d'identifiant **`-2`** (masque utilisateur) dans la liste des canaux de l'enregistrement, **plus** la section « layer mask data » : rectangle (haut, gauche, bas, droite), **couleur par défaut** (`mask_default`, 0 ou 255), drapeaux (bit 0 : position relative au calque, bit 1 : masque désactivé = `enabled = 0`, bit 3 : masque issu d'un rendu), et valeurs 8 bits avec la même convention (255 = révélé). Le rectangle d'export est l'**union alignée sur les tuiles** des tuiles de masque allouées ; hors rectangle, `mask_default`. Un masque sans tuile : rectangle nul et couleur par défaut seule.
- **Masque de groupe** : même structure sur l'enregistrement d'en-tête du groupe.
- Import : remplace « masques ignorés, groupes aplatis » de `PsdReader.hpp` ; le masque lu devient un masque 8 bits du calque (ou du groupe). Un masque dont le drapeau d'**inversion** (obsolète) est posé est inversé à l'import. Masque vectoriel (canal `-3`) : ignoré avec avertissement.
- Les fixtures PSD sont produites par `engine/tests/formats/make_psd_fixture.py` et vérifiées par `verify_with_pillow.py` ; y ajouter un cas « groupes imbriqués 3 niveaux avec masque ».
- `docs` : mettre à jour la phrase d'état de `PsdReader.hpp` et `OraCodec.hpp` en même temps que le code.

## 7. Critères de preuve

Tous les tests utilisent des **données fabriquées** (jamais de données d'utilisateur).

### 7.1 Tests moteur (gtest, CI `engine`)
- **Modes de fusion** (`engine/tests/render_cpu/`) : pour chacun des six modes, la sortie de `pixel_math::blendMode` est comparée à une valeur de référence **calculée dans le test en flottants** avec les formules de 3.4, sur une grille de `(Cb, Cs, αb, αs)` (cas limites : `Cs = 0`, `Cb = 1`, alpha 0, alpha 255) ; tolérance de 1 niveau par canal.
- **CPU ≈ GLES** (`engine/render_gles/tests/GlesRenderBackendTest.cpp`) : mêmes tables pour `compositeTile`, `finalTileApply`, `finalGroupPop` ; tolérance **identique à celle des tests de modes déjà présents** dans ce fichier. Un document de test à 3 niveaux de groupes (Transmettre, Produit, Normal à 50 %) et un masque sur un groupe, composé par le moteur CPU et par le moteur GLES, doit s'accorder tuile par tuile.
- **Composition** (`engine/tests/core/EngineV2Test.cpp`, nouveau `GroupTest.cpp`) :
  - un groupe Normal d'opacité 1 avec un calque = le calque seul, au bit près ;
  - un groupe Transmettre sans opacité ni masque = liste plate équivalente, au bit près ;
  - isolation : un enfant en Produit dans un groupe isolé ne voit pas le dessous du groupe ;
  - Transmettre à 50 % : formule du tampon de reprise ;
  - écrêtage : premier enfant écrêté sans base, base dans le même groupe, base-groupe isolé, groupe Transmettre refusé comme base ;
  - profondeur : 4 niveaux acceptés, le 5e refusé `ES_ERR_LIMIT` à `max_group_depth = 4` ; ouverture d'un document de profondeur 6 sur limite 4 : permise, composition correcte ;
  - sous-arbre vide : aucun tampon alloué (`es_mem_stats.group_buffer_bytes == 0`).
- **Masques** (`engine/tests/core/`) : trait en cible Masque (noir, blanc, gris, gomme), remplissage, inversion, `ES_MASK_HIDE_ALL`, sélection, duplication, fusion vers le bas (masques cuits), transformation liée, écrêtage d'un calque masqué, tuile qui redevient `mask_default` libérée, allocation paresseuse (`tiles == 0` après `es_layer_mask_add(REVEAL_ALL)`).
- **Annuler / rétablir** pour chaque opération (`GroupAdd`, `GroupWrap`, `Reparent`, `Ungroup`, `GroupRemove`, `GroupFlatten`, `MaskAdd/Remove/Invert/Enable`, trait en cible Masque) : l'état après annuler = l'état avant, **y compris les pixels composés**.
- **Journal** : rejeu après arrêt brutal simulé (`checkpoint_recovery_test.cpp`, `journal_test.cpp`) de chaque nouvelle opération : mêmes pixels que le direct ; un journal de l'ancienne version (fixture) rejoue sans erreur.
- **Magasin de tuiles** (`engine/tests/tiles/`) : tuiles de 64 Ko et de 256 Ko mélangées, compte en octets, HOT → WARM → COLD → relecture, tuile uniforme de masque, instantané d'historique d'une tuile de masque.

### 7.2 Compatibilité des anciens `state.bin` (`engine/tests/doc/`)
- Fixtures **générées avec le moteur actuel, avant tout changement** (étape 0, à committer) : `state_v1.bin`, `state_v2.bin`, `state_v3_masque.bin` (un calque masqué, plus une entrée d'historique touchant une tuile de masque héritée).
- Chaque fixture s'ouvre ; la composition est **identique au bit près** à celle de l'ancien code (valeurs de référence calculées avant la modification et inscrites dans le test) ; `state_v3_masque.bin` : annuler l'entrée héritée restitue le bon masque converti.
- Un document sans groupe ni masque est réécrit en **version 2, octet pour octet** identique à la sortie de l'ancien `serializeDocState` (comparaison de tampons).
- Un `state.bin` de version 4 est refusé par un lecteur plafonné à la version 3 (`UnsupportedVersion`), sans lecture partielle.
- Fuzz : `state.bin` v4 tronqué ou altéré (crc ou contenu réparé) ne plante pas ; les violations d'arbre (3.1) sont réparées.

### 7.3 Formats
- ORA : export puis import d'un document à 3 niveaux de groupes : arbre, noms, opacités, visibilités, modes identiques ; composition `mergedimage.png` identique à l'affichage (tolérance 1) ; masque cuit avec avertissement ; import d'un fichier à 6 niveaux sur limite 4 : aplati avec avertissement.
- PSD : export puis import avec masques de calque et de groupe, `lsct` 1/2/3, mode `pass` ; aller-retour sans perte de l'arbre et des masques ; écart d'opacité ≤ 1/255 ; ouverture de l'export avec `verify_with_pillow.py` (structure valide) ; import d'un PSD externe fabriqué par `make_psd_fixture.py` avec groupes et masques.
- `formats_fuzz_test.cpp` : blocs `lsct` et sections de masque tronqués ou incohérents : erreur propre, jamais de plantage.

### 7.4 Mémoire et latence (tablette SM-T510)
- Banc `bancs/memoire` : scénario « 24 calques, 4 niveaux de groupes isolés, masques sur 8 calques, toile 2048² remplie » : **PSS ≤ 200 Mio** (`scripts/scenario-memoire.sh`), et `group_buffer_bytes ≤ 1 Mio` à la profondeur 4. La trace du pic est conservée dans le compte rendu.
- Banc `bancs/fluidite` : variantes « trait dans un calque d'un groupe isolé de profondeur 2 » et « trait dans un masque » ; **document sans groupe : latence inchangée** (comparaison avant/après avec `scripts/mesure-trait.sh` et `scripts/analyse-trait.py`).
- Rappel de `AGENTS.md` : les gestes `adb input swipe` ne reproduisent pas le ressenti au doigt ; ne pas déclarer la latence « corrigée » ou « tenue » sans essai réel.

### 7.5 Appli (Kotlin, JVM)
- Les tests de `RamTier`, `CapacityProfile` et `MemoryBudget` par palier sont dans `app/src/test/kotlin/fr/pilmil/esquisse/engine/` (`CapacityProfileTest`, `MemoryBudgetTierTest`) : profondeur 4 sur 2 Go, 8 à partir de 6 Go, plafond de 200 Mio inchangé sur 2 Go.
- Tests de l'interface des calques (état d'arbre, indentation, refus de profondeur) à écrire avec le panneau.

## 8. Ordre d'implémentation conseillé

| Étape | Objet | Taille | Dépend de |
|---|---|---|---|
| 0 | Fixtures `state.bin` v1/v2/v3 et valeurs de référence de composition ; `TileStore` à deux tailles de tuile, sans changement de comportement | M | — |
| 1 | Six modes de fusion manquants, CPU puis GLES, tests de table (3.4) | M | — |
| 2 | Modèle d'arbre, `state.bin` v4, validation, `es_set_limits`, `es_node_*`, `es_group_*` sans composition (liste plate d'abord) + journal + historique | L | 0 |
| 3 | Composition récursive : tampons par niveau, Transmettre, isolation, écrêtage ; cas 1 de 3.3 | L | 2, 1 |
| 4 | Mode final de groupe : contrat `finalGroup*`, CPU de référence, GLES | L | 3 |
| 5 | Masques 8 bits : plan, migration du plan hérité, `es_layer_mask_*`, cible Masque, rendu `ActiveTarget::Mask` | L | 0 |
| 6 | Duplication, fusion, aplatissement, transformation liée avec masques et groupes | M | 3, 5 |
| 7 | ORA : `<stack>` ; PSD : `lsct` et `-2` | L | 3, 5 |
| 8 | JNI, `EsquisseEngine.kt`, panneau des calques, chaînes FR/EN | L | 2 à 6 |
| 9 | Bancs mémoire et fluidité sur la tablette | S | 4, 5, 8 |

Les étapes 1 et 0 n'ont aucun fichier en commun et peuvent avancer en parallèle ; 3 et 5 touchent toutes deux `Engine.cpp` : les faire l'une après l'autre.
Chaque étape finit par sa commande de vérification (`cmake … && ctest --test-dir build -E Stress100k` pour le moteur, `./gradlew --no-daemon detekt :app:testDebugUnitTest` pour l'appli) et la CI complète avant fusion.

## Critère de fin

CI verte (moteur, `detekt`, `assembleDebug`, `assembleMesure`, `assembleDebugAndroidTest`, tests unitaires, contrôle « aucune permission réseau »).
Sur la SM-T510 : un groupe imbriqué sur 4 niveaux et un masque peint au doigt, PSS ≤ 200 Mio sur le banc mémoire, latence du trait inchangée sur un document sans groupe, aller-retour PSD d'un document groupé et masqué sans perte.
Un ancien document (`state.bin` version 1, 2 ou 3) s'ouvre et se compose à l'identique.
