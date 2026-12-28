# 20. Authenticité et preuve cryptographique hors ligne

> Besoin : « Je veux pouvoir prouver à un client, un jury ou une plateforme que mon dessin a bien été tracé dans Esquisse et n'a pas été modifié après coup, sans jamais créer de compte ni connecter l'application à Internet. »

Lire d'abord les [règles communes](README.md). Ce document est une **spécification de conception : aucun code n'est écrit à ce stade**. Il définit le modèle de menace, l'architecture cryptographique hors ligne, le format des preuves, le protocole de vérification et le découpage en lots d'implémentation.

Il s'appuie sur [`docs/architecture.md`](../../docs/architecture.md), [`engine/src/doc/journal.hpp`](../../engine/src/doc/journal.hpp), [`engine/src/core/RecordCodec.hpp`](../../engine/src/core/RecordCodec.hpp), [`engine/src/doc/doc_state.hpp`](../../engine/src/doc/doc_state.hpp), [`engine/src/formats/PngCodec.hpp`](../../engine/src/formats/PngCodec.hpp) et la section « Pistes produit et communauté » de [`ROADMAP.md`](../../ROADMAP.md).

---

## 1. État actuel et contraintes du dépôt

Esquisse dispose déjà d'un socle technique favorable à la preuve de provenance, mais non encore doté d'intégrité cryptographique :

- **Zéro réseau garanti** : `app/src/main/AndroidManifest.xml` ne déclare aucune permission `INTERNET`, et la CI vérifie automatiquement cette absence. Aucun compte, aucun traceur, aucun serveur Pilmil n'existe ni ne doit être introduit.
- **Journal en ajout seul conservé intégralement** : `JournalWriter` (`engine/src/doc/journal.cpp`) enregistre chaque commande (`STROKE_BEGIN` à `ADJUST_LAYER`, 26 types) dans `journal.bin` sous forme de trames `[length:u32 LE][type:u8][seq:u64 LE][payload][crc32:u32 LE]`. `Checkpointer::run` ne tronque pas `journal.bin` ; le journal reste disponible pour la frise (`HistoryPreviewCache`) et le timelapse (`es_timelapse_open`). Le CRC32 actuel détecte une corruption accidentelle (arrêt brutal, coupure de courant), pas une falsification intentionnelle.
- **Rejeu déterministe CPU** : le moteur rejoue le journal via `CpuRenderBackend` en produisant les mêmes pixels que le direct (vérifié en CI par la suite gtest et le test de stress avec arrêts brutaux).
- **Exports en flux borné en mémoire** : `PngStreamWriter` écrit par bandes de 32 lignes (pic inférieur à 4 Mo en 4096×4096), `OraCodec` écrit en flux ZIP et `PdfNotebookExporter` compose par bandes (`HeadlessSheetBands`).
- **Cibles matérielles** : tablette Android 11 modeste de référence (Samsung SM-T510, 2 Go de RAM, `armeabi-v7a`, `minSdk = 29`, plafond strict de 200 Mio PSS et zéro allocation pendant un tracé) ainsi que le portage iPadOS avec backend Metal (phase 7).

### Cas particuliers existants à prendre en compte dès la conception

Certaines opérations déjà présentes dans Esquisse empêchent de réduire la preuve au seul slogan « rejouer le journal = preuve de création humaine » :

- **Import d'image raster (`RecordType::IMPORT`)** : une photo importée (« Extraire le trait » ou calque image) référence un chemin `assetPath` local. Un tiers ne possède pas ce fichier, et un attaquant ne doit pas pouvoir dissimuler une image générée par IA dans un `IMPORT` sans que la preuve le signale clairement.
- **Import SVG (`RecordType::VECTOR_OP`, opération 7)** : compté comme un `IMPORT` dans les divulgations. Sa géométrie est entièrement dans le journal, donc sans ressource externe à citer.
- **Feuillet issu d'un import ORA ou PSD (`importedInitialState`)** : les pixels initiaux proviennent d'un fichier externe et ne figurent pas dans `journal.bin`.
- **Opérations par patchs de tuiles (`SELECTIVE_UNDO`, `FORK_LAYER`)** : ces enregistrements transportent des `TilePatchEntry` (tuiles compressées LZ4). Un vérificateur doit les comptabiliser et les distinguer des traits tracés pour empêcher l'injection déguisée d'une image arbitraire via un faux patch.
- **Ressources externes au rejeu** : les pointes bitmap personnalisées (`bitmapTipId` dans `StrokeBeginPayload`) et les polices système (`TEXT_LAYER.font_id`) doivent être identifiées par empreinte (et embarquables si l'artiste exporte un paquet rejouable autonome) afin que le rejeu chez un tiers reste exact.

---

## 2. Modèle de menace honnête

Une preuve cryptographique n'a de valeur que si ses garanties et ses limites sont énoncées sans exagération. Esquisse ne prétend pas offrir un « tampon anti-IA infaillible » : il fournit des faits cryptographiquement vérifiables sur la genèse technique du fichier.

### 2.1 Ce qui est prouvé cryptographiquement hors ligne

| Propriété | Mécanisme cryptographique | Ce qu'un tiers peut conclure |
| --- | --- | --- |
| **Intégrité chaînée du journal** | Chaîne SHA-256 séquentielle sur chaque trame `(type, seq, payload)` depuis la genèse `H_0` | Aucun enregistrement n'a été ajouté, supprimé, altéré ou réordonné après coup sans casser `journal_chain_head`. |
| **Lien déterministe journal → rendu final** | Engagement signé sur `journal_chain_head`, paramètres papier/toile, `canonical_pixels_sha256` et `artifact_sha256` + rejeu CPU du journal | Le fichier exporté (PNG, ORA, PDF) correspond exactement aux pixels produits par le rejeu déterministe de ce journal, et n'a pas été retouché après export. |
| **Origine matérielle locale** | Signature ECDSA P-256 effectuée par une clé privée non extractible (Android Keystore TEE/StrongBox ou Apple Secure Enclave) | Le manifeste a bien été scellé par la clé résidant sur l'appareil associé à l'empreinte publique `key_fingerprint` (et, sur opt-in Android, par une puce matérielle attestée). |
| **Liaison clé publique ↔ artiste (sans CA)** | Fiche de clé publique exportable (`.esqkey.json`, empreinte lisible, QR code, `/.well-known/esquisse-keys.json`) et rotation signée | Un tiers qui récupère l'empreinte de l'artiste sur son site ou ses réseaux officiels confirme que la clé signataire appartient bien à cette personne, sans serveur Pilmil. |
| **Transparence de composition** | Compteurs signés et vérifiables au rejeu : traits, échantillons, durée active monotone, profil d'entrée (doigt/stylet), nombre d'`IMPORT`, `FORK_LAYER`, `SELECTIVE_UNDO`, `importedInitialState` | Le vérificateur distingue immédiatement un dessin 100 % tracé sur toile vierge d'une œuvre contenant un import raster ou un fond ORA/PSD. |
| **Antériorité (si ancrage externe volontaire)** | Reçu RFC 3161 (`.tsr`) ou OpenTimestamps (`.ots`) portant sur `proof_digest`, importé hors ligne | L'empreinte signée de l'œuvre existait au plus tard à la date certifiée par l'autorité d'horodatage ou le bloc ancré. |
| **Correspondance visuelle sur copie recompressée (indicative)** | Empreintes perceptuelles (`pHash` + `dHash` 64 bits) signées dans le manifeste `.esqproof` | Permet de relier une copie JPEG/WebP recompressée par un réseau social à la preuve signée de l'original, **sans valoir preuve d'intégrité pixel exacte** (statut distinct `MATCHED_PERCEPTUAL_COPY`). |

### 2.2 Limites inhérentes au hors-ligne (énoncées explicitement)

1. **Horloge système manipulable sans tiers.** Sans reçu d'horodatage externe (RFC 3161 ou OpenTimestamps), toute date calendaire UTC inscrite dans le manifeste provient de l'horloge de l'appareil. L'utilisateur peut reculer ou avancer cette horloge ; elle reste donc **purement déclarative** et ne prouve jamais une antériorité juridique.
2. **Recopie visuelle et décalquage.** Aucun mécanisme cryptographique ne détecte qu'un dessinateur recopie à la main une image affichée sur un second écran ou dans un calque de référence. La preuve atteste d'un geste effectivement exécuté et journalisé dans Esquisse, non de l'originalité artistique du sujet.
3. **Appareil compromis, rooté ou émulateur.** Sur un appareil rooté, muni d'un débogueur ou d'un outil d'injection d'événements (`uinput`, `adb`, hooks mémoire), ou via une version recompilée d'Esquisse, un adversaire qui contrôle physiquement la machine peut injecter des traits synthétiques calculés à partir d'une image existante avant l'entrée du moteur. La clé matérielle TEE/StrongBox/Secure Enclave, l'attestation matérielle Android (optionnelle), les statistiques d'entrée et le rejeu visuel en timelapse augmentent fortement le coût et la détectabilité de la fraude, mais n'apportent pas de certitude mathématique contre un attaquant maîtrisant l'OS.
4. **Absence d'identité civile intégrée.** Sans compte ni autorité de certification centrale, la signature matérielle prouve l'origine d'une clé publique, jamais l'identité civile de la personne qui la détient. La confiance dans l'attribution repose sur la publication préalable de la fiche ou de l'empreinte de clé publique par l'artiste (site personnel `/.well-known/esquisse-keys.json`, bio officielle, QR code) ou son enregistrement dans le carnet d'empreintes local du vérificateur.
5. **Non-exportabilité de la clé matérielle.** Par conception, une clé stockée dans TEE/StrongBox ou Secure Enclave ne peut pas être sauvegardée ni transférée sur un nouvel appareil. Un changement de tablette génère une nouvelle clé ; la continuité d'identité est gérée par un mécanisme explicite de rotation signée ou de révocation (section 4.5), et les preuves antérieures restent vérifiables à vie grâce à la clé publique embarquée dans chaque manifeste.
6. **Déterminisme flottant inter-architectures.** Certaines fonctions mathématiques de la bibliothèque C (`sinf`, `cosf`, contraction FMA) ou le rendu de polices système externes peuvent produire un écart marginal (±1 niveau sur de rares pixels de bord) entre deux architectures CPU différentes (`armeabi-v7a` vs `x86_64`). Ce risque est encadré par des règles de compilation strictes et par la politique de vérification détaillée en section 5.
7. **Limites des empreintes perceptuelles face aux réseaux sociaux.** Les hash perceptuels (`pHash`/`dHash`) ne sont pas cryptographiquement résistants aux collisions : ils tolèrent la recompression JPEG/WebP et le redimensionnement homothétique, mais ne détectent pas des retouches locales très fines et échouent en cas de recadrage sévère ou de retournement. Pour une contestation formelle, le couple image originale + `.esqproof` demeure requis.

---

## 3. Invariants temporels : fuseaux horaires, heure d'été et NTP

Un dessin peut être commencé en avion, poursuivi après un changement de fuseau horaire ou un passage à l'heure d'été, ou après une resynchronisation NTP brutale de l'horloge système. **L'intégrité et l'ordonnancement de la chaîne ne doivent jamais dépendre de l'heure locale ni d'une horloge murale supposée monotone.**

### Règles normatives

1. **Ordonnancement exclusivement logique.** L'ordre total des commandes dans le journal et dans la chaîne SHA-256 repose uniquement sur le compteur entier strictement croissant `seq:u64` (1, 2, 3, …), déjà imposé par `JournalWriter::append`. Aucun horodatage calendaire n'intervient pour ordonner deux enregistrements ou rejeter une séquence.
2. **Durées mesurées par horloge monotone.** Toutes les durées actives (durée d'un trait, durée active cumulée d'une session) sont mesurées par une horloge monotone insensible au fuseau horaire, à l'heure d'été et aux ajustements NTP :
   - Moteur C++17 / POSIX (Android, Linux) : `clock_gettime(CLOCK_MONOTONIC, ...)` pour les durées intra-trait actives (et `CLOCK_BOOTTIME` côté plateforme si l'on inclut la veille).
   - Android Kotlin : `SystemClock.elapsedRealtimeNanos()`.
   - iOS / iPadOS : `mach_continuous_time()` converti en nanosecondes via `mach_timebase_info`.
   - Chaque session d'édition incrémente un `session_index:u32` monotone. À la réouverture du document (y compris après redémarrage de la tablette où l'horloge monotone repart à zéro), la nouvelle session réinitialise sa base monotone locale et n'ajoute au cumul `active_draw_duration_ms` que des deltas positifs (`delta_ms >= 0`) mesurés dans la session courante. Un seuil d'inactivité (ex. 60 s sans interaction) borne la durée active de session pour ne pas comptabiliser une tablette oubliée écran allumé.
3. **Repères calendaires exclusivement en UTC ISO-8601 (`Z`).** Tout horodatage calendaire stocké dans `PROVENANCE_SESSION` ou dans `manifest.json` (`created_utc`, `sealed_utc`, bornes indicatives de session) est formaté strictement en UTC selon ISO-8601 avec suffixe `Z` (exemple : `2026-12-25T04:32:03Z`), sans décalage local (`+02:00`, `-05:00`).
4. **Fuseau horaire hors invariant de validité.** Le fuseau horaire n'est jamais inclus dans un calcul d'intégrité ni vérifié ; l'interface convertit les dates UTC pour l'affichage local uniquement. Si un saut NTP ou un réglage manuel produit `sealed_utc < created_utc` ou des dates de session non croissantes, **la preuve demeure cryptographiquement valide** ; le vérificateur se contente d'émettre une mention informative `clock_skew_notice` sans invalider ni la chaîne ni la signature.

---

## 4. Architecture cryptographique

### 4.1 Chaînage SHA-256 incrémental du journal (moteur C++17)

#### Primitive de hachage
Le moteur `engine/` reste sans dépendance cryptographique lourde (pas d'OpenSSL ni de BoringSSL dans le cœur C++17). Une implémentation autonome et auditée de **SHA-256 (FIPS 180-4)** d'environ 200 lignes est ajoutée dans `engine/src/doc/sha256.{hpp,cpp}`, sans allocation dynamique, validée contre les vecteurs de test NIST CAVP.

#### Séparation de domaine
Chaque entrée hachée est préfixée par un séparateur de domaine terminé par un octet nul afin d'éviter toute collision structurelle entre contextes :

- `kDomainGenesis = "ESQUISSE-CHAIN-V1-GENESIS\0"` (26 octets)
- `kDomainRecord  = "ESQUISSE-CHAIN-V1-RECORD\0"` (25 octets)
- `kDomainPixels  = "ESQUISSE-PIXELS-V1\0"` (19 octets)
- `kDomainSig     = "ESQUISSE-PROOF-SIG-V1\0"` (22 octets)

#### Genèse de la chaîne (`H_0`) et nouveaux enregistrements de journal
Deux nouveaux types d'enregistrements sont ajoutés à `RecordType` (`engine/src/doc/journal.hpp`) :

- `RecordType::PROVENANCE_GENESIS = 28` : écrit une unique fois en `seq = 1` à la création d'un nouveau feuillet. Charge utile petit-boutiste : `version:u8 (= 1)`, `document_id:u8[16]` (aléa CSPRNG formaté ensuite en UUID v4), `canvas_w:u32`, `canvas_h:u32`, `genesis_mode:u8` (`0 = blank`, `1 = imported_ora`, `2 = imported_psd`, `3 = forked_variant`), `initial_state_hash:u8[32]` (tous zéros si `blank`, SHA-256 des pixels initiaux si import ORA/PSD, ou `parent_chain_head` au point de bifurcation si variante), `created_utc_epoch_s:i64` (indicatif UTC).
- `RecordType::PROVENANCE_SESSION = 29` : écrit à l'ouverture et à la fermeture propre d'une session (hors tracé). Charge utile : `version:u8 (= 1)`, `session_index:u32`, `event:u8` (`1 = open`, `2 = close`), `active_session_ms:u64` (mesuré par horloge monotone), `wall_utc_epoch_s:i64` (indicatif UTC), `engine_version_len:u16`, `engine_version_utf8`, `platform_len:u16`, `platform_utf8` (ex. `android-armv7`, `android-arm64`, `ipados-arm64`).

Ces deux enregistrements sont des **no-op graphiques** : le rejeu pixel (`Engine::replayRecord`, `HistoryPreviewCache`, `es_timelapse_open`) les ignore pour le rendu et ne les compte pas dans `es_history_count`. Les anciens journaux dépourvus de `PROVENANCE_GENESIS` restent 100 % lisibles et éditables ; ils exposent un état `PROVENANCE_LEGACY_UNCHAINED` (l'application ne prétend pas créer rétroactivement une chaîne de création pour un ancien dessin).

Pour le profil d'entrée et la durée active par trait, deux extensions mineures et rétrocompatibles du `RecordCodec` sont introduites :

- `STROKE_BEGIN` v9 : ajoute `input_source_flags:u8` (bits 0–2 : `0=unknown`, `1=finger`, `2=stylus`, `3=stylus_eraser`, `4=mouse` ; bit 3 : pression matérielle réelle ; bit 4 : inclinaison matérielle réelle ; bit 5 : `VerifiedInputEvent` OS validé via `InputManager.verifyInputEvent` sous Android API 30+ ; bit 6 : entrée virtuelle/synthétique/accessibilité détectée via API publiques `InputDevice.isVirtual()` ou `deviceId <= 0` — le drapeau interne `@hide` `FLAG_IS_GENERATED_BY_ACCESSIBILITY` n'étant pas exposé par le SDK public Android 35 ; bit 7 : fenêtre obscurcie `FLAG_WINDOW_IS_OBSCURED` ou `FLAG_WINDOW_IS_PARTIALLY_OBSCURED`). Les bits 5–7 sont calculés une seule fois au `ACTION_DOWN` (coût nul sur `ACTION_MOVE`) et **comptabilisés à titre informatif sans jamais bloquer un utilisateur d'accessibilité**. Les versions v1–v8 existantes restent décodées à l'identique (`unknown`, bits 5–7 à 0).
- `STROKE_END` v3 : ajoute `stroke_mono_duration_ms:u32` (durée monotone du trait, calculée entre `STROKE_BEGIN` et `STROKE_END`, 0 pour v1–v2) et des agrégats cinématiques compacts sur entiers (`pressure_mean_milli:u16`, `pressure_m2_scaled:u32`, `speed_mean_px_s:u32`, `inter_stroke_pause_ms:u32`), afin d'alimenter les statistiques cinématiques agrégées hors chemin critique.

#### Relation de récurrence de la chaîne

À l'initialisation depuis `PROVENANCE_GENESIS` (`seq = 1`) :

```text
H_1 = SHA256(kDomainGenesis || document_id[16] || canvas_w_le32 || canvas_h_le32 || genesis_mode_u8 || initial_state_hash[32] || record_1_canonical)
```

Pour chaque enregistrement suivant `i >= 2` validé dans `journal.bin` (`type`, `seq`, `payload`) :

```text
H_i = SHA256(kDomainRecord || H_{i-1}[32] || type_u8 || seq_le64 || payload_len_le32 || payload_bytes)
```

L'en-tête `length` et le `crc32` de transport de `journal.bin` ne sont pas redondants avec le hachage, mais `type`, `seq`, `payload_len` et `payload` sont inclus intégralement : modifier un bit d'un échantillon, changer `seq` ou supprimer un enregistrement produit une chaîne différente dès l'étape altérée.

#### Zéro impact sur la latence du trait

L'objectif critique sur SM-T510 est **zéro microseconde ajoutée sur le chemin critique du tracé (`ACTION_MOVE` → front-buffer)** et **zéro allocation mémoire pendant un trait**.

`JournalWriter` possède déjà un thread de fond (`syncWorkerLoop()`) chargé du `fdatasync` après `STROKE_END`. Le chaînage SHA-256 s'exécute dans ce même thread de fond :

1. Lors de `JournalWriter::append`, la trame déjà construite pour `writeAll(fd_)` est recopiée dans un tampon circulaire pré-alloué (capacité fixe de 64 Ko, aucun `malloc` pendant le trait ; si un enregistrement exceptionnel dépasse 64 Ko, ex. `TEXT` ou `FORK_LAYER`, il est haché de manière synchrone hors trait).
2. Le thread `syncWorkerLoop()` consomme les entrées en file et met à jour `ProvenanceChain` (`H_i` + compteurs `ProvenanceStats`) **avant** de signaler `sync_done_seq_`.
3. `JournalWriter::sync()` (appelé au checkpoint, à la fermeture et avant tout export de preuve) garantit que la chaîne est à jour jusqu'au dernier `seq` écrit sur disque.
4. Sur Cortex-A53 (`armeabi-v7a`), SHA-256 en C++17 pur traite de l'ordre de 40 à 60 Mo/s ; un trait complet (~2,5 Ko de journal) représente de l'ordre de 50 µs en tâche de fond, soit un impact nul sur la cadence d'affichage. Ce point sera mesuré sur SM-T510 avant et après via `bancs/fluidite`.

#### Persistance au checkpoint et reprise après arrêt brutal

- `state.bin` passe en **version 8** (`kDocStateVersionWithProvenance = 8`, écrite uniquement si le document possède une chaîne active ; les versions 1 à 7 restent lues sans migration forcée, la v7 étant réservée aux calques vectoriels).
- Le bloc persisté (128 octets environ) contient : `document_id[16]`, `genesis_mode:u8`, `initial_state_hash[32]`, `chain_head[32]`, `chain_seq:u64`, `chain_record_count:u64`, et les compteurs cumulés `ProvenanceStats`.
- À la réouverture (`openDocument`), si un arrêt brutal a laissé des enregistrements `seq > state.seq` dans `journal.bin`, `Engine` tronque l'éventuel enregistrement final corrompu (`JournalWriter::openAt(path, valid_end_offset)`), rejoue les enregistrements valides et avance `ProvenanceChain` exactement sur ces enregistrements. Ainsi, `chain_head` après reprise est **strictement identique** au résultat d'un hachage complet de `journal.bin` depuis `seq = 1`.

### 4.2 Liaison cryptographique journal ↔ métadonnées ↔ rendu final

#### Empreinte canonique des pixels (`canonical_pixels_sha256`)

Pendant l'export en flux par bandes (32 lignes dans `Engine::exportPng`, image fusionnée `mergedimage.png` dans `OraCodec`, bandes de `HeadlessSheetBands` pour PDF), le moteur alimente un contexte `Sha256` local sur la pile (108 octets de RAM, zéro tampon supplémentaire) :

```text
canonical_pixels_sha256 = SHA256(kDomainPixels || width_le32 || height_le32 || channels_u8 || pixel_rows_unpremul)
```

Où `channels_u8 = 3` (RGB8 si `with_paper = true`) ou `4` (RGBA8 non prémultiplié si `with_paper = false`), ligne par ligne de `y = 0` à `height - 1`. Cette empreinte dépend uniquement des pixels finaux, indépendamment de la compression zlib, des filtres PNG ou des métadonnées conteneur.

#### Empreinte du fichier exporté (`artifact_sha256`) sans circularité

Pour lier le fichier livré à la preuve même lorsque la preuve est embarquée dans ce fichier :

- **PNG (chunk privé dédié `esQp`, écriture en une seule passe)** :
  - Conformément à ISO/IEC 15948, le type **`esQp`** a les propriétés `e` (ancillaire : ignoré par les lecteurs standards), `s` (privé), `Q` (réservé majuscule), `p` (**unsafe-to-copy** : un éditeur d'image qui modifie les pixels retire le chunk au lieu de recopier une preuve devenue fausse).
  - `PngStreamWriter` maintient un second contexte `Sha256` (108 octets) sur tous les octets PNG écrits (signature 8 octets, `IHDR`, tous les `IDAT`), puis y ajoute les 12 octets constants du bloc `IEND` (`00 00 00 00 49 45 4E 44 AE 42 60 82`) juste avant de finaliser le fichier. On obtient ainsi **`artifact_sha256` du PNG nu (sans `esQp`) en une seule passe**, sans relire le fichier ni allouer l'image entière.
  - Le callback de signature produit alors l'enveloppe de preuve (~2 à 4 Ko), `PngStreamWriter` écrit le chunk `esQp` (et un éventuel chunk XMP `iTXt` léger, lui aussi exclu de `artifact_sha256`), puis écrit `IEND`.
- **OpenRaster (`.ora`)** :
  - L'archive ZIP embarque l'enveloppe de preuve dans une entrée dédiée `META-INF/esquisse-proof.json` (ignorée proprement par les autres logiciels ORA).
  - Le manifeste scelle `canonical_pixels_sha256` (de `mergedimage.png`) ainsi que `ora_entries_sha256` : empreinte SHA-256 de la liste triée par chemin UTF-8 de toutes les autres entrées ZIP (`"<chemin>\0<sha256_contenu>\n"`). Modifier un calque individuel ou `stack.xml` invalide la preuve.
- **PDF (feuillet ou carnet multipage)** :
  - Pour un export PDF, chaque page feuillet dispose de son propre `canonical_pixels_sha256`. Le mode principal est un fichier compagnon `.esqproof` (ou `.esqproof.json`) dont `artifact_sha256` couvre le fichier PDF complet octet pour octet (zéro circularité, compatible avec tout lecteur PDF). L'intégration en pièce jointe PDF `/EmbeddedFiles` (exclue du hachage via liste de pages/flux) est réservée en option ultérieure si un besoin terrain apparaît.

#### Structure du manifeste signé (`manifest.json`)

Pour éliminer toute fragilité de canonicalisation flottante (RFC 8785) entre plateformes, le manifeste n'utilise **aucun nombre à virgule flottante** (uniquement entiers, chaînes, booléens et empreintes hexadécimales minuscules), et la signature porte directement sur les **octets UTF-8 exacts** de `manifest.json` (`manifest_bytes`) :

```json
{
  "schema": "fr.pilmil.esquisse.proof.v1",
  "document_id": "550e8400-e29b-41d4-a716-446655440000",
  "genesis_mode": "blank",
  "initial_state_sha256": "0000000000000000000000000000000000000000000000000000000000000000",
  "journal": {
    "chain_version": 1,
    "chain_head_sha256": "<64 hex>",
    "last_seq": 4812,
    "record_count": 4812,
    "journal_file_sha256": "<64 hex>"
  },
  "render": {
    "determinism_profile": "cpu-rgba8-v1",
    "engine_version": "1.4.0",
    "platform": "android-armv7",
    "canvas_width": 2048,
    "canvas_height": 1536,
    "with_paper": true,
    "paper_tint_argb": "fff7f4ee",
    "paper_texture_code": 0,
    "paper_grain_milli": 30,
    "canonical_pixels_sha256": "<64 hex>",
    "perceptual_hashes": {
      "phash_64": "<16 hex>",
      "dhash_64": "<16 hex>",
      "iscc_style_visual_id": "ESQ-SB1:<16 hex phash>:<16 hex dhash>"
    }
  },
  "c2pa_aligned": {
    "spec_reference": "C2PA-v2.2-semantic",
    "digital_source_type": "http://cv.iptc.org/newscodes/digitalsourcetype/digitalArt",
    "actions": [
      {
        "action": "c2pa.created",
        "software_agent": "Esquisse 1.4.0"
      }
    ],
    "ingredients": [],
    "soft_binding": {
      "alg": "esquisse-phash-dhash-v1",
      "iso_ref": "ISO-24138-inspired-no-server",
      "value": "ESQ-SB1:<16 hex phash>:<16 hex dhash>"
    }
  },
  "artifact": {
    "format": "png",
    "artifact_sha256": "<64 hex>",
    "excluded_chunks": ["esQp", "iTXt:XML:com.adobe.xmp"]
  },
  "session_stats": {
    "session_count": 3,
    "active_draw_duration_ms": 2845120,
    "stroke_count": 642,
    "cancelled_stroke_count": 11,
    "total_sample_count": 89410,
    "undo_count": 47,
    "redo_count": 4,
    "fill_count": 6,
    "transform_count": 2,
    "adjust_count": 1,
    "strokes_by_input": {
      "finger": 12,
      "stylus": 618,
      "stylus_eraser": 12,
      "mouse": 0,
      "unknown": 0
    },
    "samples_with_hardware_pressure": 87920,
    "samples_with_tilt": 64100,
    "input_integrity": {
      "os_verified_event_count": 642,
      "accessibility_generated_count": 0,
      "obscured_window_count": 0,
      "api_level_note": "VerifiedMotionEvent Android API 30+ informatif ; ne bloque jamais l'accessibilité."
    },
    "kinematics": {
      "pressure_mean_milli": 512,
      "pressure_stddev_milli": 184,
      "speed_mean_px_s": 420,
      "speed_stddev_px_s": 215,
      "pause_p50_ms": 620,
      "pause_p90_ms": 2450,
      "cancelled_rate_bps": 168
    }
  },
  "provenance_disclosures": {
    "import_record_seqs": [],
    "selective_undo_count": 0,
    "fork_layer_count": 0,
    "text_record_count": 0,
    "custom_bitmap_tips_sha256": [],
    "external_assets": []
  },
  "declarative_utc": {
    "created_utc": "2026-12-20T14:10:02Z",
    "sealed_utc": "2026-12-25T04:32:03Z",
    "note": "Horloge appareil déclarative (UTC), non opposable sans reçu d'horodatage externe."
  }
}
```

### 4.3 Signature locale matérielle et formats d'export

#### Choix de l'algorithme : ECDSA P-256 (`ES256`) par défaut, extensible Ed25519

- **Algorithme par défaut obligatoire : ECDSA sur courbe P-256 (`secp256r1`, SHA-256, encodage canonique IEEE P1363 `R || S` de 64 octets en base64url, désigné `"ES256"`)**.
- **Justification matérielle** : sur Android API 29–32 (dont le SM-T510 sous Android 11), `AndroidKeyStore` matériel ne prend pas en charge Ed25519 (introduit seulement à l'API 33) ; sur iOS/iPadOS, l'Apple Secure Enclave ne prend en charge matériellement que P-256 (`kSecAttrKeyTypeECSECPrimeRandom`, 256 bits). `ES256` est donc l'unique algorithme à la fois matériel sur nos deux plateformes, compact, rapide et nativement aligné sur C2PA/JWS/COSE.
- **Extensibilité Ed25519 (`"EdDSA"`)** : le champ `alg` de l'enveloppe de signature accepte `"ES256"` et réserve `"EdDSA"` (Ed25519) pour un futur support de clés externes (carte à puce / clé matérielle) ou d'appareils Android 13+ si nécessaire, sans casser le format.

#### Stockage de la clé par plateforme

- **Android (`AndroidKeyStore`, `minSdk = 29`)** :
  - Alias applicatif unique : `esquisse_provenance_p256_v1`, usages `PURPOSE_SIGN`, digest `DIGEST_SHA256`, courbe `secp256r1`.
  - Création avec `setIsStrongBoxBacked(true)` en priorité, puis repli sur TEE standard en cas de `StrongBoxUnavailableException`, puis repli logiciel documenté si l'appareil n'a pas de matériel sécurisé.
  - Le niveau réel obtenu (`KeyInfo.isInsideSecureHardware()` en API 29–30 ; `KeyInfo.getSecurityLevel()` en API 31+) est inscrit honnêtement dans `key_backing` (`"strongbox"`, `"tee"` ou `"software"`).
  - **Attestation matérielle Android (opt-in)** : `setAttestationChallenge` permet d'extraire hors ligne la chaîne de certificats X.509 d'attestation du Keystore. Comme cette chaîne expose des métadonnées appareil (niveau de correctif, état du chargeur de démarrage), elle est **désactivée par défaut** pour protéger la vie privée et activable ponctuellement (« Preuve renforcée pour concours / commande »).
- **iOS / iPadOS (Phase 7, Secure Enclave)** :
  - `SecKeyCreateRandomKey` avec `kSecAttrTokenIDSecureEnclave`, `kSecAttrKeyTypeECSECPrimeRandom`, `kSecAttrKeySizeInBits: 256`, `kSecAttrAccessibleAfterFirstUnlockThisDeviceOnly`, `key_backing = "secure_enclave"`.
  - Apple App Attest n'est **pas** utilisé car il exige une connexion aux serveurs Apple, incompatible avec l'architecture 100 % hors ligne.
  - Sur simulateur uniquement, repli Keychain logiciel marqué `key_backing = "software"`.

#### Enveloppe de preuve et formats d'export

L'enveloppe (`proof_envelope.json`, également contenue dans le chunk PNG `esQp` compressé zlib ou brut UTF-8) sépare strictement les octets signés des métadonnées ajoutées après coup (notamment les reçus d'horodatage externes) :

```json
{
  "envelope_version": 1,
  "manifest_utf8_b64": "<base64url des octets exacts de manifest.json>",
  "manifest_sha256": "<64 hex>",
  "signature": {
    "alg": "ES256",
    "sig_b64": "<base64url des 64 octets R||S>",
    "public_key_spki_b64": "<base64url SubjectPublicKeyInfo DER>",
    "key_fingerprint_sha256": "<64 hex de SHA-256(SPKI)>",
    "key_backing": "tee",
    "attestation_chain_pem": []
  },
  "proof_digest_sha256": "<SHA-256(manifest_bytes || sig_raw_64)>",
  "external_timestamps": [
    {
      "kind": "rfc3161",
      "receipt_b64": "<base64url du fichier .tsr>",
      "declared_gen_time_utc": "2026-12-25T05:00:12Z"
    }
  ]
}
```

L'artiste dispose de trois modes d'export, tous déclenchés volontairement via les sélecteurs système (SAF / `UIDocumentPicker`) :

1. **Image signée (PNG avec chunk `esQp`, ou ORA avec `META-INF/esquisse-proof.json`)** : format léger (+2 à 4 Ko), partageable directement. Prouve l'intégrité des pixels, les statistiques de session et la signature matérielle (vérification Niveau 1).
2. **Preuve légère autonome (`.esqproof.json`)** : fichier compagnon de quelques kilo-octets contenant l'enveloppe seule, utile pour PDF, JPEG ou plateformes qui retirent les chunks PNG ancillaires.
3. **Paquet de preuve complet rejouable (`.esqproof`)** : archive ZIP contenant `proof_envelope.json`, `manifest.json` (copie lisible identique à `manifest_utf8_b64`), le journal `journal.bin` (également exportable seul sous l'extension `.esqlog`), les éventuels `assets/<sha256>.bin` (pointes bitmap ou images d'`IMPORT` si présents) et `timestamps/*.tsr|*.ots`. Permet à un tiers une vérification complète par rejeu déterministe (Niveau 2) sans dupliquer nécessairement l'image PNG finale.

#### Survie à la recompression des réseaux sociaux

Les plateformes sociales (Instagram, Bluesky, Mastodon, X, Discord, messageries) suppriment systématiquement les chunks PNG ancillaires (`esQp`, `iTXt` XMP) et recompressent les images en JPEG ou WebP, voire les redimensionnent. Deux mécanismes complémentaires répondent à ce scénario sans sacrifier la rigueur cryptographique :

1. **Vérification exacte sur l'original via `.esqproof` séparé** : l'artiste conserve (ou transmet au client/jury) le fichier image original accompagné de son fichier compagnon `.esqproof` (ou `.esqproof.json`). La vérification bit-à-bit (`artifact_sha256` et `canonical_pixels_sha256`) reste intacte quel que soit le canal de diffusion de la copie publique.
2. **Empreinte perceptuelle signée dans le manifeste (`perceptual_hashes`)** : pendant l'export en flux par bandes de 32 lignes, le moteur accumule à la volée une miniature de luminance 32×32 (filtre boîte sur 1 024 octets de RAM, zéro tampon image complet) et calcule deux empreintes complémentaires signées dans `manifest.json` :
   - **`phash_64`** : DCT-II 2D sur la grille 32×32, seuil médian sur le bloc basse fréquence 8×8 (hors composante continue DC), encodé en 64 bits (16 caractères hexadécimaux). Robuste à la recompression JPEG/WebP, au redimensionnement et aux légers décalages gamma.
   - **`dhash_64`** : gradient horizontal sur une grille 9×8 réduite, encodé en 64 bits. Très rapide et complémentaire sur les contrastes de contours.
   - Lorsqu'un tiers soumet une image téléchargée depuis un réseau social avec le `.esqproof` de l'artiste, si `artifact_sha256` et `canonical_pixels_sha256` échouent mais que la signature du `.esqproof` est valide et que la distance de Hamming reste sous les seuils évalués (à calibrer en Lot 2 sur un corpus de recompressions JPEG q=60–95, WebP et redimensionnements, typiquement `phash_dist <= 8` et `dhash_dist <= 10` sur 64 bits), le vérificateur affiche le statut explicite **`MATCHED_PERCEPTUAL_COPY`** avec les distances exactes, en rappelant que cette correspondance visuelle ne remplace pas la vérification exacte sur l'original.

#### Alignement C2PA v2.2, IPTC, Soft-Binding et XMP sans alourdir l'APK

Embarquer un SDK C2PA complet (JUMBF/COSE/X.509 complet) alourdirait l'APK et complexifierait la maintenance sur `armeabi-v7a`. On adopte une approche frugale et interopérable, inspirée de l'état de l'art 2025–2026 :

- **XMP minimal optionnel** : lors de l'export PNG avec preuve, un chunk `iTXt` (`XML:com.adobe.xmp`, ~750 octets) déclare `iptcExt:DigitalSourceType` = `http://cv.iptc.org/newscodes/digitalsourcetype/digitalArt` (création numérique non générée par IA), l'identifiant Soft-Binding `iscc_style_visual_id` et le `proof_digest_sha256` Esquisse.
- **Compatibilité sémantique C2PA v2.2** : le bloc `c2pa_aligned` du manifeste expose explicitement `digital_source_type`, `actions` (`c2pa.created`), `ingredients` (liste vide ou imports déclarés) et `soft_binding` (`ESQ-SB1:<phash>:<dhash>`, inspiré ISO 24138 / Soft-Binding sans aucun serveur de résolution). Le couple `(ES256, SHA-256, hard-binding pixels/fichier, assertions de création, reçus RFC 3161)` permet à un outil externe sur ordinateur d'encapsuler un `.esqproof` dans un manifeste C2PA JUMBF (`caBX`) sans toucher au moteur mobile.
- **Intégrité d'entrée OS et cinématique agrégée (hors chemin critique)** : `input_integrity` consigne les compteurs issus de `InputManager.verifyInputEvent` (Android API 30+), des entrées virtuelles/synthétiques (`InputDevice.isVirtual()` / `deviceId <= 0`, sans recourir à un drapeau `@hide`) et des drapeaux publics `FLAG_WINDOW_IS_OBSCURED` / `FLAG_WINDOW_IS_PARTIALLY_OBSCURED` pour aider un relecteur humain à repérer un agent logiciel d'automatisation sans bloquer l'accessibilité ; `kinematics` résume en entiers non identifiants la distribution de pression, vitesse, pauses inter-traits et taux d'annulation (aucun profil biométrique nominatif).
- **Vérificateurs web statiques zéro stockage** : la vérification client-side 100 % locale (WebCrypto P-256, parseur PNG/ZIP pur JS, `pHash`/`dHash` alignés octet pour octet sur le C++, CSP `connect-src 'none'`, zéro cookie, zéro `localStorage`/`sessionStorage`/`IndexedDB`, zéro ressource tierce) est publiée à la fois sur `esquisse.pilmil.org/verifier.html` et sur `pilmil.org/verifier/` (`en/verifier/`).

### 4.4 Ancrage externe volontaire sans permission réseau

L'horodatage par un tiers indépendant est rendu possible en **zéro réseau** grâce à un flux air-gapped en trois étapes :

```mermaid
flowchart LR
    A["Esquisse (100 % hors ligne)\nCalcul de proof_digest_sha256\nExport .tsq (RFC 3161) ou empreinte hex"] -->|"Fichier .tsq ou hash 32 o\n(aucune image ni journal ne sort)"| B["Outil externe choisi par l'artiste\nNavigateur / PC / FreeTSA / DigiCert / OpenTimestamps"]
    B -->|"Reçu .tsr ou .ots"| C["Réimport SAF dans Esquisse\nContrôle local du messageImprint\nAjout dans external_timestamps[]"]
```

1. **Préparation hors ligne dans Esquisse** :
   - Sur un feuillet scellé, Esquisse affiche `proof_digest_sha256` (64 caractères hexadécimaux, copiable en un geste) et propose d'exporter une requête RFC 3161 binaire `.tsq` (`TimeStampReq` ASN.1 DER pour SHA-256 avec `certReq = true` et nonce aléatoire de 8 octets). Pour un digest SHA-256 fixe, la trame DER est de taille constante (~68 octets) et générée sans bibliothèque ASN.1 externe par `es_provenance_build_tsq`.
   - Confidentialité totale : **seule l'empreinte de 32 octets** sort vers le service d'horodatage choisi par l'artiste ; l'œuvre inédite et son journal ne sont jamais transmis.
2. **Horodatage externe par l'artiste** :
   - Hors de l'application (navigateur mobile, PC, ligne de commande `curl` vers une TSA RFC 3161 ou `ots stamp` pour OpenTimestamps), l'artiste obtient un reçu `.tsr` ou `.ots`.
3. **Réimport et attachement sans re-signature** :
   - L'artiste importe le reçu `.tsr` ou `.ots` dans Esquisse via le sélecteur système (SAF / `UIDocumentPicker`).
   - `es_provenance_verify_receipt` contrôle localement hors ligne que :
     - Pour un `.tsr` : l'enveloppe ASN.1 RFC 3161 contient un `TSTInfo` bien formé dont le `messageImprint` (algorithme SHA-256) égale exactement `proof_digest_sha256`, et en extrait `genTime` en UTC (`Z`).
     - Pour un `.ots` : l'en-tête magique OpenTimestamps (`\x00OpenTimestamps\x00\x00Proof\x00\xbf\x89\xe2\xe8\x84\xe8\x92\x94`) est valide, l'algorithme initial est SHA-256 et le digest de départ égale exactement `proof_digest_sha256`.
   - Comme le reçu porte sur `proof_digest_sha256 = SHA256(manifest_bytes || sig_raw_64)`, il est ajouté au tableau `external_timestamps` de `proof_envelope.json` **sans modifier `manifest.json` ni invalider la signature matérielle existante**.

### 4.5 Liaison clé publique ↔ identité de l'artiste, rotation et révocation

Puisqu'Esquisse fonctionne sans serveur ni autorité de certification centrale, la signature prouve qu'une œuvre émane d'une clé `K_pub`, pas de l'état civil d'une personne. L'artiste relie lui-même sa clé publique à son identité publique par des supports qu'il contrôle déjà :

#### Fiche de clé publique exportable (`.esqkey.json`, empreinte lisible, QR, `.well-known`)

Depuis l'écran « Ma clé d'authenticité » (dans l'Atelier / Réglages), Esquisse génère et exporte hors ligne :

- **Empreinte courte lisible** : dérivée des 64 premiers bits de `SHA-256(SPKI)` en base32/hex groupé (ex. `ESQ-4F8A-19C2-7B0E-D315`), assez courte pour tenir dans une bio de réseau social, une signature d'e-mail ou un cartel d'exposition, complétée par l'empreinte SHA-256 complète de 64 caractères hexadécimaux pour toute vérification automatisée.
- **QR code hors ligne** : généré localement (encode la fiche compacte ou l'empreinte + clé publique P-256 compressée de 33 octets, ~180 octets au total), affichable à l'écran pour un scan direct dans un autre Esquisse ou exportable en PNG/SVG.
- **Fiche portable `.esqkey.json` et fichier `/.well-known/esquisse-keys.json`** : document JSON auto-signé par la clé (`schema: "fr.pilmil.esquisse.keycard.v1"`), contenant `display_label` (nom ou pseudonyme déclaratif), `public_key_spki_b64`, `key_fingerprint_sha256`, `short_id`, `key_backing`, `created_utc` (indicatif UTC `Z`) et l'historique éventuel des rotations/révocations. Un artiste possédant un site web peut déposer ce fichier à l'adresse `https://exemple.org/.well-known/esquisse-keys.json` afin que tout vérificateur puisse recouper la clé signataire avec le domaine officiel de l'artiste.

#### Rotation et révocation lors d'un changement ou d'une perte d'appareil

- **Rotation chaînée (ancien appareil disponible)** : lorsque l'artiste change de tablette tout en ayant encore accès à l'ancienne, il génère `K_new` sur le nouvel appareil, importe la fiche publique de `K_new` (via QR code ou fichier `.esqkey.json`) sur l'ancien appareil, et signe avec `K_old` un objet `key_rotation` (`old_fingerprint`, `new_fingerprint`, `new_public_key_spki_b64`, `effective_utc`, signé par `K_old` et contre-signé par `K_new`). En publiant cette déclaration dans `.esqkey.json` / `/.well-known/esquisse-keys.json`, tout vérificateur valide cryptographiquement la filiation `K_old → K_new`.
- **Révocation d'urgence pré-signée (perte, vol ou panne définitive)** : une clé TEE/StrongBox ou Secure Enclave étant non extractible, l'ancien appareil détruit ou volé ne peut plus signer. À la création de la clé, Esquisse propose (option recommandée) de générer un **certificat de révocation d'urgence pré-signé** (`key_revocation`, ~300 octets, exportable en fichier ou QR imprimable à conserver hors ligne dans un coffre personnel). En cas de perte ou compromission de la tablette, l'artiste publie ce certificat dans son `/.well-known/esquisse-keys.json` ou auprès de ses destinataires.
- **Révocation déclarative par publication** : à défaut de certificat pré-signé, l'artiste marque l'ancienne clé `status: "revoked"` (avec `revoked_utc`) dans son `/.well-known/esquisse-keys.json` et retire son empreinte de ses profils officiels. Les œuvres antérieures déjà horodatées (RFC 3161 / OpenTimestamps) avant la date de révocation restent valides ; toute œuvre signée par `K_old` après révocation (ou sans ancrage antérieur à la révocation) est signalée `KEY_REVOKED`.

---

## 5. Protocole et expérience de vérification hors ligne par un tiers

La vérification ne dépend d'aucun serveur Pilmil et couvre trois contextes concrets : **dans Esquisse** (sur tablette/téléphone), **en ligne de commande** (`esquisse-verify`), et **dans un navigateur local sans aucun envoi réseau**.

### 5.1 Niveaux de vérification cryptographique

#### Niveau 1 — Vérification rapide (signature + liaison fichier/pixels ou copie perceptuelle, sans rejeu)

Entrées : image exportée (PNG/ORA/PDF ou copie JPEG/WebP recompressée) et preuve embarquée (`esQp` / `META-INF/esquisse-proof.json`) ou fichier `.esqproof.json` / `.esqproof`.

1. Extraire `proof_envelope.json` et décoder `manifest_bytes` depuis `manifest_utf8_b64`. Vérifier `SHA256(manifest_bytes) == manifest_sha256`.
2. Vérifier la signature `ES256` (`R || S`) avec `public_key_spki_b64` sur `kDomainSig || manifest_bytes`. Vérifier `SHA256(SPKI) == key_fingerprint_sha256`.
3. Recouper `key_fingerprint_sha256` avec le carnet d'empreintes local ou la fiche `.esqkey.json` / `esquisse-keys.json` fournie (vérification éventuelle d'une chaîne de rotation `K_old → K_new` et d'absence de révocation).
4. Recalculer `artifact_sha256` sur le fichier image (en ignorant uniquement les chunks/entrées déclarés dans `excluded_chunks`, ex. `esQp` et `iTXt` XMP pour PNG, ou `META-INF/esquisse-proof.json` pour ORA) et décoder les pixels pour vérifier `canonical_pixels_sha256` :
   - Si les deux (ou `canonical_pixels_sha256` seul en cas de re-compression PNG sans perte) concordent : intégrité pixel exacte confirmée.
   - Si `canonical_pixels_sha256` diffère mais que `perceptual_hashes` est présent dans le manifeste : calculer `pHash` et `dHash` sur l'image soumise ; si les distances de Hamming sont inférieures aux seuils de tolérance, basculer sur le statut explicite **`MATCHED_PERCEPTUAL_COPY`** (sinon **`INVALID_TAMPERED`**).
5. Vérifier `proof_digest_sha256 == SHA256(manifest_bytes || sig_raw_64)`. Pour chaque reçu dans `external_timestamps` :
   - `.tsr` (RFC 3161) : contrôler `messageImprint == proof_digest_sha256` et vérifier la chaîne de signature cryptographique du certificat TSA contre le magasin de racines choisi par le vérificateur.
   - `.ots` (OpenTimestamps) : contrôler le digest initial et indiquer la commande/vérification Bitcoin hors ligne ou via client OTS du vérificateur.
6. Si `attestation_chain_pem` est présent : vérifier la chaîne X.509 Android Key Attestation contre la racine Google Hardware Attestation côté vérificateur.

#### Niveau 2 — Vérification complète par rejeu déterministe (paquet `.esqproof` ou journal `.esqlog`)

Entrées : archive `.esqproof` complète (ou `.esqproof.json` + journal `.esqlog` joint) et optionnellement l'image exportée finale.

1. Exécuter l'intégralité du Niveau 1.
2. Vérifier `SHA256(journal.bin / .esqlog) == manifest.journal.journal_file_sha256`.
3. Parcourir le journal de l'octet 0 à la fin : vérifier la structure de chaque trame, le CRC32, la croissance stricte de `seq`, la présence de `PROVENANCE_GENESIS` en `seq = 1`, et recalculer la chaîne `H_1 → H_n`. Vérifier `H_n == manifest.journal.chain_head_sha256`, `last_seq` et `record_count`.
4. Recalculer tous les compteurs déterministes (`stroke_count`, `total_sample_count`, `import_record_seqs`, `selective_undo_count`, `fork_layer_count`, `text_record_count`) directement depuis le journal et vérifier qu'ils correspondent exactement au manifeste signé.
5. Vérifier les empreintes SHA-256 de chaque fichier de `assets/` contre `manifest.provenance_disclosures`.
6. Instancier un `Engine` isolé avec `CpuRenderBackend` (compilé avec `-ffp-contract=off`, sans accès réseau, répertoire temporaire isolé), charger uniquement les `assets/` validés, rejouer le journal du début à la fin, composer le rendu avec les paramètres `render` du manifeste (`paper_tint_argb`, `paper_texture_code`, `paper_grain_milli`, `with_paper`) et calculer `replayed_pixels_sha256`.
7. Comparer `replayed_pixels_sha256` à `manifest.render.canonical_pixels_sha256` :
   - Égalité exacte : statut **`VERIFIED_FULL`**.
   - Si l'architecture CPU du vérificateur diffère de `manifest.render.platform` et que le comparateur pixel relève `max_channel_diff <= 1` sur un pourcentage infime de pixels de bord (sans différence structurelle), le rapport ne marque pas `VERIFIED_FULL` silencieusement : il retourne **`VERIFIED_REPLAY_ROUNDING_TOLERANCE`** avec le nombre exact de pixels à écart 1 et la carte de différence.
   - Tout autre écart retourne **`INVALID_REPLAY_MISMATCH`**.
8. Sur option `--export-timelapse <sortie.mp4|dossier>`, le vérificateur rejoue le même journal vérifié pour produire une vidéo de contrôle visuel destinée à un jury humain.

### 5.2 Expérience de vérification concrète

#### A. Dans Esquisse (100 % hors ligne)

Un écran dédié **« Vérifier une œuvre »** (accessible depuis la Galerie ou l'Atelier, jamais dans la pilule du Carnet) permet à un destinataire disposant d'Esquisse de contrôler un fichier sans aucun accès Internet :

- **Carnet local d'empreintes de confiance** : l'utilisateur enregistre localement les fiches `.esqkey.json`, QR codes ou empreintes courtes (`ESQ-…`) des artistes qu'il connaît (modèle *Trust On First Use*, stocké uniquement dans les données locales de l'appareil). Chaque entrée porte un libellé choisi par l'utilisateur et l'historique éventuel de rotation.
- **Parcours de vérification** : sélection de l'image via SAF / `UIDocumentPicker` (plus, si séparés, `.esqproof` / `.esqproof.json` et journal `.esqlog`). Esquisse affiche immédiatement :
  - le statut lisible en français simple (intègre exacte, copie recompressée concordante, altérée ou non signée) ;
  - l'identité locale de la clé (« Clé reconnue dans votre carnet : … » ou « Clé non enregistrée : `ESQ-…` », avec action « Enregistrer dans mon carnet ») ;
  - le résumé de session (nombre de traits, durée active, stylet/doigt, éventuels imports raster) et l'horodatage externe éventuel (`.tsr` / `.ots`) ;
  - si le `.esqlog` ou le paquet `.esqproof` complet est présent, un bouton **« Rejouer le dessin pour vérifier »** lançant le rejeu déterministe CPU local avec barre de progression et aperçu étape par étape.

#### B. Hors Esquisse : vérificateur CLI et page web statique 100 % locale

Pour tout tiers (client, jury, plateforme, journaliste) qui n'utilise pas Esquisse :

1. **Outil CLI libre `esquisse-verify`** (Linux, macOS, Windows) : compilé depuis le même moteur C++17 `esquisse_engine` + `CpuRenderBackend`. Prend en entrée une image, un `.esqproof` / `.esqlog` et optionnellement une fiche `.esqkey.json` ou un fichier `esquisse-keys.json` local, exécute les Niveaux 1 et 2, renvoie un code de sortie exploitable en script et un rapport JSON/texte, et sait exporter un timelapse de contrôle (`--export-timelapse`).
2. **Page web statique 100 % locale (`docs/verifier.html`)** : page HTML/JavaScript autonome (zéro dépendance externe, CSP stricte `default-src 'self'; connect-src 'none'`, ouvrable aussi bien sur GitHub Pages qu'en fichier local `file://` téléchargé hors ligne). **Aucun fichier n'est jamais envoyé à un serveur** :
   - Glisser-déposer de l'image (PNG, ORA, ou copie JPEG/WebP recompressée) + fichier `.esqproof` / `.esqproof.json` (et optionnellement la fiche `.esqkey.json` ou l'empreinte copiée depuis le site de l'artiste).
   - Vérification locale dans le navigateur via l'API standard `WebCrypto` (`SubtleCrypto` `ECDSA` P-256 + `SHA-256`), décodeur PNG/ZIP en JS et calcul `pHash`/`dHash` via Canvas 2D pour détecter les copies recompressées.
   - Affichage immédiat : validité de la signature, empreinte courte et complète de l'auteur (comparée à l'empreinte collée si fournie), intégrité exacte ou distance perceptuelle, statistiques de session, divulgations (`IMPORT`, `SELECTIVE_UNDO`, `genesis_mode`), contrôle structurel des reçus RFC 3161 (`.tsr`) et mention d'horloge murale non bloquante.
   - Pour le rejeu déterministe (Niveau 2 sur `.esqlog` / `.esqproof`), la page indique la commande `esquisse-verify` exacte à lancer localement et prévoit en lot ultérieur optionnel un module **WebAssembly (`esquisse-engine.wasm`)** compilé depuis `engine/` permettant d'exécuter le rejeu CPU directement dans le navigateur sans upload.

### 5.3 Statuts de sortie et transparence

| Statut | Signification |
| --- | --- |
| `VERIFIED_FULL` | Signature valide, fichier intact, chaîne de journal valide, rejeu déterministe identique au pixel près, aucune alerte bloquante. |
| `VERIFIED_SIGNATURE_ONLY` | Niveau 1 réussi (fichier et signature intacts), mais journal (`.esqlog` / `journal.bin`) non fourni pour le rejeu. |
| `VERIFIED_WITH_DISCLOSURES` | Vérification cryptographique et rejeu réussis, mais le dessin contient un état initial importé (`ORA`/`PSD`), un `IMPORT` raster ou un `SELECTIVE_UNDO`/`FORK_LAYER` (listés explicitement dans le rapport). |
| `MATCHED_PERCEPTUAL_COPY` | La signature du `.esqproof` est valide et l'image soumise (ex. copie recompressée par un réseau social) correspond visuellement à l'original selon `pHash`/`dHash`, mais les octets et pixels ne sont plus identiques : ne vaut pas preuve d'intégrité exacte sans l'original. |
| `KEY_REVOKED` | La signature est mathématiquement valide mais la clé est révoquée dans la fiche ou le fichier de clés de l'artiste sans horodatage externe antérieur à la révocation. |
| `INVALID_TAMPERED` | Rupture cryptographique : signature fausse, image modifiée après export sans correspondance perceptuelle, chaîne de journal brisée à `seq = X`, ou divergence du rejeu. |

Un décalage ou une inversion de `declarative_utc` (saut NTP, changement de fuseau) ajoute uniquement un drapeau informatif `clock_skew_notice: true` et **ne dégrade jamais** un statut `VERIFIED_*`.

---

## 6. Impacts techniques (moteur C++17, Kotlin Android, KMP / iOS)

### 6.1 Moteur C++17 (`engine/`)

- **Nouveaux fichiers** :
  - `engine/src/doc/sha256.hpp` / `sha256.cpp` : SHA-256 FIPS 180-4 autonome, zéro allocation.
  - `engine/src/doc/provenance_chain.hpp` / `provenance_chain.cpp` : machine à états `ProvenanceChain`, agrégation `ProvenanceStats`, calcul en flux des empreintes perceptuelles `pHash`/`dHash` (sur grille 32×32 de 1 024 octets), sérialisation JSON déterministe sans flottants du manifeste, construction `.tsq` RFC 3161 et validation structurelle `.tsr` / `.ots`.
  - `engine/tools/esquisse_verify.cpp` : exécutable CLI hôte (cible CMake optionnelle `ESQUISSE_BUILD_VERIFY_CLI`, désactivée en cross-compilation Android/iOS).
  - `docs/verifier.html` : vérificateur web statique 100 % local (WebCrypto `ECDSA` P-256 + `SHA-256`, CSP `connect-src 'none'`, zéro serveur).
- **Fichiers existants modifiés** :
  - `engine/src/doc/journal.hpp` / `journal.cpp` : `RecordType::PROVENANCE_GENESIS = 28`, `PROVENANCE_SESSION = 29` (`VECTOR_OP = 27`) ; tampon circulaire pré-alloué (64 Ko) et mise à jour de `ProvenanceChain` dans `syncWorkerLoop()`.
  - `engine/src/core/RecordCodec.hpp` / `RecordCodec.cpp` : encodage/décodage des types 28–29, `STROKE_BEGIN` v9 (`input_source_flags`) et `STROKE_END` v3 (`stroke_mono_duration_ms`), avec lecture intacte des versions v1–v8.
  - `engine/src/doc/doc_state.hpp` / `doc_state.cpp` : `state.bin` version 8 (bloc provenance optionnel après v7 vectorielle).
  - `engine/src/formats/PngCodec.hpp` / `PngCodec.cpp` : double hachage en flux (`canonical_pixels_sha256` et `artifact_sha256`) + écriture d'un chunk ancillaire `esQp` (et `iTXt` XMP optionnel) juste avant `IEND`.
  - `engine/src/formats/OraCodec.hpp` / `OraCodec.cpp` : hachage par entrée ZIP et écriture optionnelle de `META-INF/esquisse-proof.json`.
  - `engine/include/esquisse_engine.h` et `engine/src/core/esquisse_engine_c.cpp` : nouvelle section datée exposant `es_provenance_get_summary`, `es_provenance_record_session`, `es_provenance_export_png`, `es_provenance_export_ora`, `es_provenance_prepare_manifest`, `es_provenance_build_tsq` et `es_provenance_inspect_receipt`.

### 6.2 Application Android (`app/`)

- **Pont JNI et moteur** : `app/src/main/cpp/jni/esquisse_jni.cpp` et `EsquisseEngine.kt` relaient les fonctions `es_provenance_*` et un callback de signature synchrone appelé une seule fois à la fin de l'export PNG/ORA.
- **Capture d'entrée et durée monotone** : `MotionEventConverter.kt` et `CanvasSurface.kt` transmettent `input_source_flags` (distinction `TOOL_TYPE_FINGER`, `TOOL_TYPE_STYLUS`, `TOOL_TYPE_ERASER`, `TOOL_TYPE_MOUSE` + détection pression/inclinaison réelle) et la durée monotone par `SystemClock.elapsedRealtimeNanos()`.
- **Nouveau package `app/src/main/kotlin/fr/pilmil/esquisse/provenance/`** :
  - `AndroidKeystoreSigner.kt` : gestion de `esquisse_provenance_p256_v1` (`StrongBox` → `TEE` → repli logiciel), conversion ASN.1 DER ↔ IEEE P1363 64 octets, extraction SPKI, génération de fiche `.esqkey.json` / QR code / certificat de révocation pré-signé / rotation signée, et attestation matérielle opt-in.
  - `TrustedKeysStore.kt` : carnet local d'empreintes de clés publiques de confiance (import `.esqkey.json`, saisie d'empreinte courte `ESQ-…`, gestion de rotation/révocation, stockage local uniquement).
  - `ProofExporter.kt` : orchestration des exports (PNG/ORA signé, `.esqproof.json`, archive `.esqproof` rejouable en flux ZIP, journal `.esqlog`), export `.tsq` / copie empreinte, réimport SAF de `.tsr` / `.ots` et stockage local dans le dossier du feuillet (`proof_receipts/`).
  - `ProofVerifier.kt` : vérification hors ligne dans Esquisse (Niveau 1 signature/pixels/perceptuel + Niveau 2 rejeu CPU si `.esqlog` ou `.esqproof` complet).
  - `ProofSheetUi.kt` : écrans sobres dans l'Atelier / Galerie (« Exporter avec preuve », « Ma clé d'authenticité », « Vérifier une œuvre » ; zéro commande ajoutée au mode Carnet), libellés en français simple sans jargon + traduction anglaise (`values-en/strings.xml`), cibles tactiles ≥ 48 dp, respect TalkBack et grandes polices.

### 6.3 Portage KMP et iOS/iPadOS (`shared/`, `iosApp/`)

- Interface commune `ProvenanceSigner` et modèles `ProofSummary`, `KeyBacking`, `TimestampReceipt` dans `shared/src/commonMain/kotlin/fr/pilmil/esquisse/provenance/`.
- Implémentation `SecureEnclaveSigner` dans `shared/src/iosMain/` / `iosApp/` utilisant `SecKeyCreateRandomKey` (`kSecAttrTokenIDSecureEnclave`, P-256), `SecKeyCreateSignature` (`ecdsaSignatureMessageX962SHA256`) et `mach_continuous_time()` pour les durées monotones.
- Le XCFramework embarque exactement le même code C++17 `ProvenanceChain` et `PngStreamWriter`, garantissant une interopérabilité totale des preuves Android ↔ iPadOS ↔ CLI `esquisse-verify`.

### 6.4 Estimation CPU, RAM et disque sur SM-T510 (2 Go RAM, `armeabi-v7a`)

Les valeurs ci-dessous sont des ordres de grandeur d'architecture à confirmer par mesure réelle sur la SM-T510 (`bancs/fluidite` et `bancs/memoire`) :

- **Latence du trait** : 0 µs sur le thread de rendu/UI pendant `ACTION_MOVE` (hachage déporté dans `syncWorkerLoop()`).
- **CPU en fond** : ~50 µs par trait (~2,5 Ko de journal) ; ~10–20 ms pour hacher les flux pixels + fichier d'un PNG 4096×4096 pendant l'export ; ~2–10 ms pour la signature ECDSA P-256 dans le TEE Android Keystore.
- **RAM permanente** : ~400 octets pour `ProvenanceChain` + tampon circulaire pré-alloué de 64 Ko dans `JournalWriter` (négligeable face au plafond de 200 Mio PSS).
- **RAM d'export** : +216 octets (deux contextes `Sha256` sur la pile) + ~4 Ko pour la grille d'accumulation `pHash`/`dHash` 32×32 + ~4 Ko pour le manifeste sérialisé. Le pic d'export 4096×4096 reste sous 4 Mo.
- **Stockage disque** : ~60 octets pour `PROVENANCE_GENESIS`, ~80 octets par session, +5 octets par trait (+5 Ko pour 1 000 traits), +2 à 4 Ko pour un chunk `esQp` dans un PNG exporté.

---

## 7. Plan de lots et stratégie de tests

Chaque lot est livrable, testable et vérifiable indépendamment sur une branche dédiée, sans casser les anciens feuillets ni la CI existante.

### Lot 1 — Socle SHA-256, chaînage incrémental et `state.bin` v8 (C++17)
- **Périmètre** : `sha256.{hpp,cpp}`, `provenance_chain.{hpp,cpp}`, `RecordType` 28–29, `RecordCodec` (`STROKE_BEGIN` v9, `STROKE_END` v3), intégration `JournalWriter` worker, `state.bin` v8, reprise après crash.
- **Vérification** :
  - Tests unitaires gtest SHA-256 contre vecteurs officiels NIST CAVP (messages vides, courts, multi-blocs, alignements).
  - Test de cohérence chaîne incrémentale vs re-hachage complet de `journal.bin` sur 500 opérations variées (traits, gomme, remplissage, calques, annuler/rétablir, transformations).
  - Test de panne simulée : écriture interrompue au milieu d'un enregistrement, réouverture via `openDocument`, vérification que `chain_head` après reprise égale exactement le hachage du préfixe sain.
  - Test de rétrocompatibilité : ouverture et édition d'anciens feuillets `state.bin` v1–v7 sans `PROVENANCE_GENESIS`.
  - Test d'invariance temporelle : injection de sauts d'horloge murale (recul de 10 ans, changement de fuseau, passage heure d'été) vérifiant que la chaîne et les durées monotones restent intègres.

### Lot 2 — Empreinte en flux (PNG `esQp`, ORA, `pHash`/`dHash`), API C et vérificateur CLI `esquisse-verify`
- **Périmètre** : `PngCodec` (double SHA-256 + `pHash`/`dHash` en flux + chunk `esQp` en une passe), `OraCodec` (`META-INF/esquisse-proof.json`), API C `es_provenance_*`, binaire hôte `esquisse-verify` (Niveaux 1 et 2, support `.esqlog`, fiches `.esqkey.json` / `esquisse-keys.json`, compilation `-ffp-contract=off`).
- **Vérification** :
  - Tests gtest d'export PNG/ORA + lecture par un décodeur externe (Pillow) confirmant que le chunk `esQp` est ignoré proprement par les lecteurs standards.
  - Évaluation reproductible de `pHash`/`dHash` sur un corpus fabriqué d'images passées en JPEG q=60..95, WebP et redimensionnement 50 % (vérification de `MATCHED_PERCEPTUAL_COPY` vs faux positifs sur deux dessins différents).
  - **Batterie de tests d'altération et de falsification** (tous doivent échouer avec le code d'erreur précis attendu) :
    1. Modification d'un seul pixel dans le PNG exporté (`INVALID_TAMPERED` sur contrôle exact `artifact_sha256` / `canonical_pixels_sha256`).
    2. Re-compression JPEG avec perte d'un PNG exporté (perte du chunk `esQp`) soumis avec `.esqproof` : rejet du contrôle exact, détection explicite `MATCHED_PERCEPTUAL_COPY` avec distance Hamming affichée.
    3. Altération d'un seul octet d'un `StrokeSample` dans `journal.bin` / `.esqlog` (`INVALID_TAMPERED` : rupture de chaîne au `seq` exact).
    4. Suppression ou permutation de deux traits dans `journal.bin` (`INVALID_TAMPERED` : rupture `seq` / chaîne).
    5. Forgerie d'un `journal.bin` valide mais ne produisant pas l'image exportée (`INVALID_REPLAY_MISMATCH`).
    6. Ajout d'un enregistrement `IMPORT` ou `SELECTIVE_UNDO` non déclaré dans `manifest.json` (`INVALID_TAMPERED` : divergence compteurs/chaîne), et présence honnête dans `VERIFIED_WITH_DISCLOSURES` lorsqu'il est légitime.
    7. Falsification de la signature, substitution de clé publique ou clé révoquée (`INVALID_TAMPERED` / `KEY_REVOKED`).
    8. Copie du chunk `esQp` d'une œuvre A dans une œuvre B (`INVALID_TAMPERED`).
    9. Horloge murale incohérente (`sealed_utc < created_utc`) sur une preuve par ailleurs intacte : doit rester **`VERIFIED_FULL`** avec `clock_skew_notice = true`.

### Lot 3 — Signature matérielle Android, fiches de clé, carnet d'empreintes et écran « Vérifier une œuvre »
- **Périmètre** : `esquisse_jni.cpp`, `EsquisseEngine.kt`, `MotionEventConverter.kt`, package `provenance/` (`AndroidKeystoreSigner`, `TrustedKeysStore`, `ProofExporter`, `ProofVerifier`, `ProofSheetUi`), gestion `.esqkey.json` / QR / rotation / révocation pré-signée, UI d'export et de vérification hors ligne (FR + EN).
- **Vérification** :
  - Tests JUnit : encodage/décodage enveloppe et fiche `.esqkey.json`, rotation `K_old → K_new`, révocation, conversion DER ↔ IEEE P1363, gestion UTC ISO-8601 (`Z`), carnet d'empreintes local, repli `key_backing`.
  - Test instrumenté Android (`androidTest`) : génération de clé ECDSA P-256 dans `AndroidKeyStore`, signature et vérification d'un PNG exporté + paquet `.esqproof` + `.esqlog`, vérification dans l'écran « Vérifier une œuvre » et par `esquisse-verify`.
  - Contrôle CI « zéro permission `INTERNET` » toujours vert.
  - Mesures sur SM-T510 (`bancs/fluidite` et `bancs/memoire`) : zéro régression mesurable de la latence du trait et maintien du PSS ≤ 200 Mio.

### Lot 4 — Ancrage externe volontaire (`.tsq` RFC 3161, `.tsr` / `.ots`) et page web statique locale (`docs/verifier.html`)
- **Périmètre** : `es_provenance_build_tsq`, `es_provenance_inspect_receipt`, parcours SAF d'export d'empreinte / `.tsq` et réimport `.tsr` / `.ots`, vérification des reçus dans `esquisse-verify` et création de la page web statique autonome `docs/verifier.html` (glisser-déposer local WebCrypto, CSP `connect-src 'none'`, zéro upload).
- **Vérification** :
  - Tests gtest avec fixtures binaires locales `.tsr` (RFC 3161) et `.ots` (OpenTimestamps) pré-enregistrées (zéro réseau en test) : acceptation d'un reçu valide, extraction `genTime` UTC `Z`, conservation intacte de la signature matérielle après attachement.
  - Tests de rejet : reçu `.tsr` ou `.ots` portant sur un autre digest, fichier tronqué, algorithme non SHA-256, ASN.1 malformé.
  - Tests automatisés Playwright hors ligne (réseau bloqué) sur `docs/verifier.html` : glisser-déposer PNG signé, PNG altéré, copie JPEG + `.esqproof` (`MATCHED_PERCEPTUAL_COPY`), `.esqproof` + `.esqkey.json` (clé reconnue / révoquée), contrôle zéro requête réseau sortante.

### Lot 5 — Portage iOS/iPadOS (`SecureEnclaveSigner`), XMP optionnel et interopérabilité croisée
- **Périmètre** : interface `ProvenanceSigner` dans `:shared`, `SecureEnclaveSigner` et `mach_continuous_time()` sur iPadOS, chunk PNG `iTXt` XMP minimal (`digitalArt`), tests croisés Android ↔ iPadOS ↔ CLI ↔ `docs/verifier.html` (et étude optionnelle d'un rejeu WebAssembly `esquisse-engine.wasm` dans `docs/verifier.html`).
- **Vérification** :
  - XCTest sur CI `macos-15` (signature, vérification, export PNG `esQp` + `.esqproof`).
  - Test d'interopérabilité : une preuve produite sur Android est validée sur macOS/iPadOS, et réciproquement.

---

## 8. Questions ouvertes arbitrées pour la réalisation

1. **Chaînage actif par défaut sur les nouveaux feuillets ?** **Retenu : oui.** `PROVENANCE_GENESIS` et le chaînage de fond sont actifs sur tous les nouveaux feuillets (coût nul en latence, hachage dans `syncWorkerLoop()`), tandis que la *signature* et l'*inclusion dans un export* restent strictement volontaires.
2. **Inclusion de la preuve par défaut à l'export PNG ?** **Retenu : non (opt-in)** via la case « Joindre la preuve d'authenticité » dans la feuille d'export, afin qu'un partage anodin ne révèle jamais l'empreinte de clé publique de l'appareil sans choix explicite de l'artiste.
3. **Attestation matérielle Android Keystore (`attestation_chain_pem`) ?** **Retenu : opt-in séparé** (« Preuve renforcée avec attestation de l'appareil »), désactivé par défaut pour préserver la vie privée matérielle.
4. **Tolérance inter-architectures dans `esquisse-verify` ?** **Retenu : égalité stricte pour `VERIFIED_FULL`**, avec diagnostic explicite `VERIFIED_REPLAY_ROUNDING_TOLERANCE` si l'ISA diffère et que l'écart maximal par canal reste ≤ 1.
5. **Sauvegarde des reçus `.tsr` / `.ots` et du carnet d'empreintes dans le coffre `.pilmil` ?** **Retenu : oui** pour `proof_receipts/` (jamais la clé privée matérielle).
6. **Seuils et portée du hash perceptuel (`pHash`/`dHash`) ?** **Retenu :** calibrés par tests synthétiques (`phash_dist <= 8`, `dhash_dist <= 10` sur 64 bits), avec affichage explicite que `MATCHED_PERCEPTUAL_COPY` ne remplace pas la vérification bit-à-bit de l'original.
7. **Rejeu WebAssembly dans les vérificateurs web ?** **Retenu : pur JS/WebCrypto en V1** (Niveau 1 + `pHash`/`dHash` + contrôle `.tsr`/`.ots`, zéro stockage, CSP `connect-src 'none'`), le rejeu Niveau 2 étant couvert par l'application Esquisse et le CLI `esquisse-verify`.
8. **Clé d'artiste récupérable sans connexion internet (perte, casse, changement d'appareil) ?** **Retenu : identité à deux niveaux.** Une **Clé d'atelier** P-256 maître dérivée de façon déterministe depuis 12 mots BIP-39 (128 bits d'entropie brute, `PRK = HMAC-SHA256("ESQUISSE-ATELIER-KEY-V1\0", entropy16)`, scalaire par échantillonnage par rejet `HMAC-SHA256(PRK, "P256-PRIV-V1\0" || counter)` mod `n`, identique Android ↔ iOS) reste froide et n'est jamais stockée en clair sur disque. Elle certifie le **Sceau d'appareil** matériel non exportable (`AndroidKeyStore` / `Secure Enclave`) via `ESQUISSE-DEVICE-CERT-V1\0` et permet de signer la révocation post-perte d'un ancien appareil (`revoked_devices`, `ESQUISSE-KEY-REVOKE-V1\0`). Une sauvegarde locale chiffrée `.esqkey-backup` réutilise `BackupVault` de `pilmil-core` (`AndroidBackupVault` / `IosBackupVault`, PBKDF2-HMAC-SHA256 + AES-256-GCM, phrase secrète ≥ 8 caractères).
9. **Langues des 12 mots BIP-39 et fiche imprimable ?** **Retenu : 9 listes officielles BIP-39 (MIT) embarquées** (`en`, `fr`, `es`, `it`, `pt`, `ja`, `ko`, `zh_hans`, `zh_hant`, avec repli sur `en` pour `de`, `in`, `nl`, `pl`, `uk` et sélecteur manuel). La dérivation P-256 part uniquement de l'entropie brute de 16 octets (indépendante de la langue). Export d'une fiche A4 imprimable PDF (palette Stationery, monogramme, nom d'application, badge langue, `ESQ-…`, empreinte complète, QR public uniquement sans jamais inclure les 12 mots secrets, grille 2×6 cartes `01..12`, avertissement hors ligne et zone de notes).
10. **Nom d'artiste sur le QR code public et à la restauration ?** **Retenu :** format compact public `ESQKEY1|id=ESQ-XXXX-XXXX-XXXX|fp=<64hex>|name=<UTF-8 percent-encoded>` (omission de `|name=` si vide, troncature propre sur frontière de point de code Unicode pour tenir dans les 213 octets d'un QR Code version 10 niveau M). Le champ éditable **Nom d'artiste** est reflété en direct dans le QR affiché, dans la fiche PDF A4 et dans `.esqkey.json` ; il est pré-rempli depuis `.esqkey-backup` et éditable lors d'une restauration depuis les 12 mots ou depuis `.esqkey-backup`. Les vérificateurs (application, CLI `esquisse-verify`, `docs/verifier.js` et `pilmil.org/verifier/`) extraient `name=` quand un QR `ESQKEY1|…` est collé.
