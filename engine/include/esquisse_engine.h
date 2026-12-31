/* API C publique du moteur Esquisse. Référence : docs/architecture.md §3 et §9.
 * Révision du 29 nov. 2026 : suite à la décision D5, le trait reçoit des échantillons BRUTS (écran),
 * le moteur fait lui-même le filtrage et la pression (engine/src/input).
 *
 * Thread : toutes les fonctions se font sur un seul thread (le thread GL sur Android),
 * sauf es_mem_stats_get, lisible depuis n'importe quel thread.
 * Codes de retour : 0 = succès, négatif = erreur. Aucune exception C++ ne traverse cette API. */
#ifndef ESQUISSE_ENGINE_H
#define ESQUISSE_ENGINE_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    ES_OK = 0,
    ES_ERR_MEMORY = -1,
    ES_ERR_IO = -2,
    ES_ERR_CORRUPTED = -3,
    ES_ERR_ARGUMENT = -4,
    ES_ERR_UNSUPPORTED = -5,   /* configuration pas encore gérée (voir es_layer_set_props) */
    ES_ERR_STATE = -6,         /* appel dans le mauvais état (pas de document, pas de rendu prêt...) */
    ES_ERR_LIMIT = -7          /* v7 : profondeur de groupes ou nombre de calques au-delà des limites de l'appareil ;
                                  le document n'est pas modifié */
};

enum { ES_BRUSH_PENCIL = 0, ES_BRUSH_PEN = 1, ES_BRUSH_BRUSH = 2, ES_BRUSH_ERASER = 3 };
/* v2 : Produit, Superposition (Screen), Incrustation (Overlay), Assombrir, Éclaircir. */
enum { ES_BLEND_NORMAL = 0, ES_BLEND_MULTIPLY = 1, ES_BLEND_SCREEN = 2, ES_BLEND_OVERLAY = 3,
       ES_BLEND_DARKEN = 4, ES_BLEND_LIGHTEN = 5,
       ES_BLEND_COLOR_DODGE = 6, ES_BLEND_ADD = 7, ES_BLEND_SOFT_LIGHT = 8,
       ES_BLEND_HUE = 9, ES_BLEND_COLOR = 10 };
/* v2 : brosses du mode Carnet. ES_BRUSH_PENCIL..ERASER gardent leurs valeurs. */
enum { ES_BRUSH_MARKER = 4,      /* feutre fin */
       ES_BRUSH_SOFT = 5,        /* pinceau doux */
       ES_BRUSH_WATERCOLOR = 6,  /* aquarelle / lavis : mélange pigmentaire à la fusion */
       ES_BRUSH_SMUDGE = 7 };    /* estompe : brosse à mélange (RenderBackend::stampDirect) */
/* v4 : brosses étendues (fusain, encre, gouache, aérographe, G-Pen, porte-mine, calligraphie, mie de pain, éclaboussures). */
enum { ES_BRUSH_CHARCOAL = 8,
       ES_BRUSH_BRUSH_PEN = 9,
       ES_BRUSH_GOUACHE = 10,
       ES_BRUSH_AIRBRUSH = 11,
       ES_BRUSH_G_PEN = 12,
       ES_BRUSH_MECHANICAL_PENCIL = 13,
       ES_BRUSH_CALLIGRAPHY = 14,
       ES_BRUSH_KNEADED_ERASER = 15,
       ES_BRUSH_SPLATTER = 16,
       ES_BRUSH_CLONE = 17 };
enum { ES_BRUSH_COUNT = 18 };
enum { ES_SYM_NONE = 0, ES_SYM_VERTICAL = 1, ES_SYM_HORIZONTAL = 2, ES_SYM_BOTH = 3, ES_SYM_RADIAL = 4 };
enum { ES_GRID_NONE = 0, ES_GRID_DOTS = 1, ES_GRID_SQUARES = 2, ES_GRID_ISO = 3, ES_GRID_THIRDS = 4 };
enum { ES_IMPORT_NORMAL = 0, ES_IMPORT_EXTRACT_LINE = 1 };

typedef struct es_engine es_engine;

typedef struct {
    uint32_t budget_bytes;      /* budget mémoire total du moteur (§4.3) */
    uint32_t canvas_w, canvas_h;
    float dp_per_px;            /* densité d'écran : 1 dp = dp_per_px pixels */
} es_config;

/* Échantillon brut, un par point de MotionEvent (historiques compris). */
typedef struct {
    float sx, sy;               /* pixels d'écran */
    double t_ms;                /* horodatage de l'événement */
    float pressure;             /* 0..1 normalisée, ou < 0 sans stylet à pression */
    float touch_major;          /* pixels d'écran, ou < 0 si inconnu */
    float tilt, orientation;    /* radians, 0 si inconnus */
} es_raw_sample;

typedef struct {
    uint32_t pool_used, pool_total;
    uint32_t arena_bytes, undo_ram_bytes;
    uint32_t tiles_hot, tiles_warm, tiles_cold;
    uint32_t readback_pending;
    /* v7 (évolution 19), en fin de structure. */
    uint32_t group_buffer_bytes;   /* tampons de composition des groupes actuellement alloués */
    uint32_t mask_tiles;           /* tuiles de masque 8 bits du document */
} es_mem_stats;

/* --- Cycle de vie ---------------------------------------------------------------------------- */
/* Le rendu est fourni par l'appelant (C++ : esquisse::RenderBackend*), non possédé par le moteur. */
es_engine* es_engine_create(const es_config* cfg, void* render_backend);
void es_engine_destroy(es_engine* e);
int  es_doc_open(es_engine* e, const char* dir);    /* crée le document s'il n'existe pas ; inclut la récupération */
int  es_doc_checkpoint(es_engine* e);
int  es_doc_close(es_engine* e);                    /* checkpoint, compactage éventuel, libération */

/* --- Calques ----------------------------------------------------------------------------------- */
int  es_layer_add(es_engine* e, int index);         /* renvoie l'id (>= 1) ou une erreur */
int  es_layer_remove(es_engine* e, int id);
int  es_layer_set_active(es_engine* e, int id);
/* ES_ERR_UNSUPPORTED si un calque non Normal se retrouverait AU-DESSUS du calque actif (§6.1, repli à venir). */
/* Matrice affine [a, b, c, d, tx, ty] du calque raster. */
int es_layer_add_linked_raster(es_engine* e, int source_id, int index);
int es_layer_get_linked_raster_source(es_engine* e, int id);
int es_layer_detach_linked_raster(es_engine* e, int id);
/* Lien vers un calque de pixels d'un autre feuillet du carnet (dossier frère) ; renvoie l'id du calque lié.
   Détachement : es_layer_detach_linked_raster. */
int es_layer_add_sheet_link(es_engine* e, const char* sheet_dir_name, int source_layer_id, int index);
/* Renvoie l'id du calque source (0 : pas de lien entre feuillets) ; sheet reçoit le dossier du feuillet source. */
int es_layer_get_sheet_link(es_engine* e, int id, char* sheet, int capacity, int* readable);

/* Lecture du dernier point de reprise d'un feuillet, sans moteur ni chargement des tuiles. */
typedef struct {
    int id;
    int rank;                   /* 1 = calque du bas, groupes exclus */
    char name[64];              /* UTF-8, terminé par 0 */
} es_linkable_layer;
/* Renvoie le nombre de calques liables écrits dans out, du bas vers le haut. */
int es_sheet_linkable_layers(const char* dir, es_linkable_layer* out, int capacity);
/* Dossiers des feuillets dont dépend un lien actif, séparés par '\n' ; renvoie leur nombre. */
int es_sheet_dependencies(const char* dir, char* out, int capacity);
int es_layer_set_raster_affine(es_engine* e, int id, const float matrix[6]);
int es_layer_get_raster_affine(es_engine* e, int id, float matrix[6]);
int es_layer_set_visibility(es_engine* e, const uint32_t* ids, const uint8_t* visible, int count);
int  es_layer_set_props(es_engine* e, int id, float opacity, int blend_mode, int visible, int alpha_lock, int clip);
/* Affecte le rendu des dossiers du document ouvert sans modifier la visibilité individuelle des calques. */
int  es_layer_set_group_hidden(es_engine* e, const int32_t* layer_ids, int count);

/* Surcharges optionnelles de brosse pour es_stroke_begin_custom (< 0 = valeur du preset). */
typedef struct {
    float grain_strength;     /* 0..1 */
    float hardness;           /* 0..1 */
    float speed_sensitivity;  /* > 0 (px/ms) */
    int   start_style;        /* 1=Round, 2=Soft, 3=Tapered */
    int   end_style;          /* 1=Round, 2=Soft, 3=Tapered */
    float scatter;            /* >= 0 */
    float tilt_response;      /* 0..1 */
    float fixed_aspect;       /* (0..1] */
    int   tip_shape;          /* 0=Cercle, 1=Poils plats, 2=Pastel carré, 3=Brosse sèche (<0 = preset) */
    float wetness;            /* 0..1 mélange peinture humide (<0 = preset) */
} es_brush_overrides;

/* Dynamique étendue de brosse (Jalon 4/5) : < 0 = valeur du preset pour spacing_ratio..grain_anchor, dual_tip_shape, bitmap_tip_id. */
typedef struct {
    uint32_t struct_size;       /* sizeof(es_brush_dynamics), à remplir avant l'appel */
    float spacing_ratio;        /* < 0 = preset */
    float angle_jitter;         /* radians, < 0 = preset */
    float dwell_boost;          /* < 0 = preset */
    int   grain_anchor;         /* 0 = trait, 1 = toile, < 0 = preset */
    float hue_jitter;           /* 0..1 */
    float sat_jitter;           /* 0..1 */
    float light_jitter;         /* 0..1 */
    float opacity_jitter;       /* 0..1 */
    float contour_noise;        /* 0..1 */
    int   dual_tip_shape;       /* < 0 = aucun, sinon 0..3 */
    float dual_tip_scale;       /* > 0 */
    float dual_tip_strength;    /* 0..1 */
    float pressure_gamma;       /* > 0 (défaut 1.0) */
    int   bitmap_tip_id;        /* < 0 = aucun */
    /* Champs ajoutés ensuite : lus seulement si struct_size les couvre tous. {teinte, saturation, luminosité}. */
    float stroke_color[3];      /* 0..1, tirage commun à tout le trait */
    float pressure_color[3];    /* -1..1, à pleine pression */
    float tilt_color[3];        /* -1..1, stylet couché */
    float speed_color[3];       /* -1..1, geste rapide */
    float dual_grain;           /* 0..1, grain dans la seconde pointe */
    float dual_grain_scale;     /* > 0, taille de ce grain */
    /* Réglages suivants : lus seulement si struct_size les couvre tous. Zéro = inactif. */
    float lift_taper;           /* 0..1, finition de pointe à la levée */
    int   spectral_mix;         /* 1 = mélange pigmentaire spectral à la fusion */
    int   dry_accumulation;     /* 1 = brosse sèche : les passages s'accumulent sur le grain */
    int   wet_evolve;           /* 1 = le mélange humide se charge et se vide le long du geste (avec wet_pickup) */
} es_brush_dynamics;

/* --- Trait -------------------------------------------------------------------------------------- */
/* view_screen_to_canvas : matrice 3×3 ligne par ligne. color : 0xAARRGGBB, A ignoré. */
int  es_stroke_begin(es_engine* e, int brush, float base_radius, uint32_t color, float opacity,
                     uint64_t seed, const float view_screen_to_canvas[9], const es_raw_sample* first);
int  es_stroke_begin_custom(es_engine* e, int brush, float base_radius, uint32_t color, float opacity,
                            uint64_t seed, const float view_screen_to_canvas[9], const es_raw_sample* first,
                            const es_brush_overrides* overrides);
int  es_stroke_begin_wet(es_engine* e, int brush, float base_radius, uint32_t color, float opacity,
                         uint64_t seed, const float view_screen_to_canvas[9], const es_raw_sample* first,
                         const es_brush_overrides* overrides, float wet_pickup);
int  es_stroke_begin_dynamics(es_engine* e, int brush, float base_radius, uint32_t color, float opacity,
                              uint64_t seed, const float view_screen_to_canvas[9], const es_raw_sample* first,
                              const es_brush_overrides* overrides, float wet_pickup,
                              const es_brush_dynamics* dynamics);
int  es_brush_tip_register(es_engine* e, int tip_id, const uint8_t* alpha, int w, int h);
/* Rendu hors-écran suréchantillonné (2×) d'un aperçu de trait de brosse avec le vrai moteur CPU.
   `e` peut être NULL (sans pointe bitmap enregistrée). `out_rgba` reçoit out_w * out_h * 4 octets en RGBA
   prémultiplié (ordre mémoire R, G, B, A). Retourne ES_OK ou un code d'erreur. */
int  es_brush_render_preview(es_engine* e, int brush, float base_radius, uint32_t color_argb, float opacity,
                             const es_brush_overrides* overrides, const es_brush_dynamics* dynamics,
                             int out_w, int out_h, uint8_t* out_rgba);
int  es_stroke_add(es_engine* e, const es_raw_sample* samples, int n);
int  es_stroke_cancel(es_engine* e);                /* annulation provisoire : aucune entrée d'historique */
int  es_stroke_end(es_engine* e);

/* --- Historique ------------------------------------------------------------------------------- */
int  es_undo(es_engine* e);                         /* 1 si une étape a été annulée, 0 s'il n'y en avait pas */
int  es_redo(es_engine* e);
#define ES_HISTORY_CAN_UNDO 1
#define ES_HISTORY_CAN_REDO 2
/* Masque ES_HISTORY_* des actions disponibles (>= 0), ou une erreur. Ne modifie rien. */
int  es_history_state(es_engine* e);
/* Identifiant de l'étape au sommet de l'historique (> 0, propre à chaque étape), 0 si rien à annuler. Sert à savoir
   si une opération a ajouté une étape, et si elle est toujours la prochaine qu'es_undo retirerait. Ne relit rien. */
int64_t es_history_top_id(es_engine* e);

/* --- Rendu (contexte GL courant sur Android) ------------------------------------------------ */
int  es_gl_init(es_engine* e);                      /* (re)crée les ressources du rendu et y recharge le document */
void es_gl_release(es_engine* e);                   /* vide les relectures puis libère le rendu */
/* view_canvas_to_screen : matrice 3×3 ligne par ligne. predicted : échantillons prédits, écran seulement. */
void es_render_front(es_engine* e, const float view_canvas_to_screen[9], const es_raw_sample* predicted, int n);
/* Même rendu. Renvoie 1 si la pointe du trait présenté est disponible dans out_tip_xy (pixels écran), sinon 0. */
int es_render_front_with_tip(es_engine* e, const float view_canvas_to_screen[9],
                             const es_raw_sample* predicted, int n, float out_tip_xy[2]);
void es_render_full(es_engine* e, const float view_canvas_to_screen[9]);

/* --- Mémoire ----------------------------------------------------------------------------------- */
void es_trim(es_engine* e, int level);              /* 1 = RUNNING_LOW, 2 = RUNNING_CRITICAL (§4.4) */
void es_mem_stats_get(const es_engine* e, es_mem_stats* out);

/* ===================================== v2 (29 nov. 2026) ===================================== */

/* --- Calques ------------------------------------------------------------------------------------ */
typedef struct {
    int id;
    float opacity;
    int blend_mode, visible, alpha_lock, clip;
    char name[64];              /* UTF-8, terminé par 0 */
} es_layer_info;
int  es_layer_count(es_engine* e);                                /* calques seulement, groupes exclus */
int  es_layer_get(es_engine* e, int index, es_layer_info* out);   /* index 0 = calque du bas */
int  es_layer_set_mask(es_engine* e, int id, int from_selection); /* 0 retire le masque, 1 conserve la sélection */
int  es_layer_has_mask(es_engine* e, int id);
int  es_layer_move(es_engine* e, int id, int new_index);
int  es_layer_set_name(es_engine* e, int id, const char* utf8);
/* Miniature du calque (RGBA8 non prémultiplié, côté max max_side) ; out >= max_side² × 4 octets. */
int  es_layer_thumbnail(es_engine* e, int id, int max_side, uint8_t* out, int* out_w, int* out_h);
/* v2 : tous les modes ES_BLEND_* sont acceptés, au-dessus comme au-dessous du calque actif (mode final, §6.1).
   alpha_lock et clip sont effectifs. */

/* --- Options de trait --------------------------------------------------------------------------- */
int  es_set_symmetry(es_engine* e, int mode, float cx, float cy, int radial_count);  /* centre en px de toile */
/* Symétrie organique : les branches reflétées varient un peu en largeur et en dépôt, selon la graine du trait.
 * amount : 0 (copies exactes) .. 1. Sans effet sans symétrie ni sur un calque vectoriel. */
int  es_set_symmetry_organic(es_engine* e, float amount);
/* string_pull_dp : corde tirée (0 = désactivée) ; quickshape : redresser ligne/arc/ellipse après 450 ms d'appui */
int  es_set_input_options(es_engine* e, float string_pull_dp, int quickshape);
/* Mode ombrage : au doigt (sans inclinaison réelle), les échantillons reçoivent l'inclinaison virtuelle tilt_rad
   (0 < tilt_rad <= pi/2, défaut conseillé 1,05 ≈ 60°) et un azimut simulé le long du trait ; les brosses à réponse
   à l'inclinaison (crayon, pinceau doux, estompe) couchent alors la mine. Un stylet incliné n'est pas modifié. */
int  es_set_shading(es_engine* e, int on, float tilt_rad);

/* --- Affichage ---------------------------------------------------------------------------------- */
/* display_flags : ES_PRESENT_* combinés (0 = couleurs normales). Affichage seulement : document et exports inchangés. */
#define ES_PRESENT_GRAYSCALE 1
#define ES_PRESENT_NEGATIVE  2   /* la feuille seule, pas l'espace de travail */
int  es_set_present_options(es_engine* e, uint32_t paper_color, float paper_grain, int display_flags,
                            int grid, float grid_spacing, uint32_t grid_color);

/* --- Pipette et loupe --------------------------------------------------------------------------- */
/* Couleur affichée (calques visibles + papier) au point de toile ; 0xAARRGGBB. */
int  es_pick_color(es_engine* e, float cx, float cy, uint32_t* out_argb);
int  es_pick_color_layer(es_engine* e, float cx, float cy, int layer_id, uint32_t* out_argb);
/* Pavé RGBA8 non prémultiplié de l'image affichée (w × h × 4 octets), hors toile = couleur d'espace de travail. */
int  es_read_composite_patch(es_engine* e, int x, int y, int w, int h, uint8_t* out);

/* --- Remplissage --------------------------------------------------------------------------------- */
/* tolerance 0..1 ; gap_px : fermeture des petits interstices ; reference_all : référence = image composée
   (sinon calque actif). Écrit dans le calque actif, entrée d'historique et FILL au journal. */
/* Marques successives : x, y, ARGB. Renvoie l'identifiant du calque généré. */
int es_generate_guided_flats(es_engine* e, int reference_id, const int32_t* marks, int count, int gap_px);
int es_recolor_flat(es_engine* e, int id, int label, uint32_t from_argb, uint32_t to_argb);
/* Relief d'empâtement d'un calque de pixels (specs/evolutions/25-empatement.md). Désactivé par défaut. Activé,
   chaque trait de brosse dépose de l'épaisseur (la gomme en retire), éclairée à l'écran et cuite dans les exports.
   Désactiver garde les hauteurs. ES_ERR_MEMORY au-delà de 32 Mio de hauteurs en pire cas, ES_ERR_ARGUMENT si le
   nœud n'est pas un calque de pixels. es_layer_get_relief : 1, 0 ou ES_ERR_*. */
int  es_layer_set_relief(es_engine* e, int id, int enabled);
int  es_layer_get_relief(es_engine* e, int id);
/* « Sous le trait » : les prochains es_fill débordent de px (0..8, 0 = non) sous le bord du trait, sans le repeindre. */
int  es_set_fill_under(es_engine* e, int px);
int  es_fill(es_engine* e, float cx, float cy, uint32_t argb, float tolerance, int gap_px, int reference_all);

/* --- Import d'image ------------------------------------------------------------------------------ */
/* Nouveau calque au-dessus de l'actif ; image RGBA8 non prémultipliée ajustée à la toile ;
   ES_IMPORT_EXTRACT_LINE : alpha = encre (1 − luminance, avec seuil) pour coloriser dessous. Fichier gardé dans
   assets/ pour le rejeu. Renvoie l'id du calque. */
int  es_import_image(es_engine* e, const uint8_t* rgba, int w, int h, int mode);

/* --- Fichiers ------------------------------------------------------------------------------------ */
int  es_export_ora(es_engine* e, const char* path);
int  es_export_psd(es_engine* e, const char* path);
int es_export_png_region_scaled(es_engine* e, const char* path, int left, int top, int right, int bottom,
                                int output_width, int output_height);
int  es_export_png_region(es_engine* e, const char* path, int left, int top, int right, int bottom);
int  es_export_png(es_engine* e, const char* path, int with_paper);   /* image aplatie, en flux */
int  es_export_jpg(es_engine* e, const char* path, int quality);      /* aplatie sur le papier */
/* Crée un nouveau document dans dest_dir à partir d'un fichier ; avertissements séparés par '\n'. */
int  es_import_document(const char* src_path, const char* dest_dir, int canvas_max_side,
                        char* warnings, int warnings_size);           /* .ora ou .psd, selon l'extension */

/* --- Rendu hors écran (miniatures, PDF) ---------------------------------------------------------- */
/* Bande de l'image aplatie sur le papier, à l'échelle scale, lignes [y0, y0 + h) de l'image mise à l'échelle. */
int  es_export_band(es_engine* e, float scale, int y0, int h, uint8_t* out_rgba);
int  es_render_thumbnail(es_engine* e, int max_side, uint8_t* out, int* out_w, int* out_h);
/* Même image, calculée par tranches d'environ budget_us (au moins une tuile) pour rendre la main au trait. N'attend
   jamais le GPU : ES_ERR_STATE tant que des relectures sont en attente (es_idle les range). restart != 0 à la première
   tranche et après tout changement du document ; poursuivre avec un autre max_side rend ES_ERR_STATE sans rien écrire.
   1 = à poursuivre, ES_OK = image écrite dans out (max_side² × 4 au plus), dimensions dans out_w et out_h. */
int  es_thumbnail_step(es_engine* e, int max_side, int restart, int budget_us, uint8_t* out, int* out_w, int* out_h);

/* --- Historique non linéaire et timelapse -------------------------------------------------------- */
int  es_history_count(es_engine* e);                       /* nombre d'étapes rejouables du journal */
/* Nouveau document dans dest_dir dans l'état de l'étape step (rejeu dans un moteur temporaire). */
int  es_history_fork(es_engine* e, int step, const char* dest_dir);
int  es_history_preview(es_engine* e, int step, int max_side, uint8_t* out, int* out_w, int* out_h);
/* Timelapse : rejoue le journal ; une image toutes les strokes_per_frame étapes. */
int  es_timelapse_open(es_engine* e, int max_side, int strokes_per_frame);
int  es_timelapse_next(es_engine* e, uint8_t* out, int* out_w, int* out_h);   /* 1 = image, 0 = fin */
void es_timelapse_close(es_engine* e);
/* v2.3 : libère le moteur d'aperçu persistant de la frise (appeler à la fermeture de la frise). */
void es_history_preview_end(es_engine* e);

/* --- Frise enrichie & annulation sélective (v2.6, 2 déc. 2026) ---------------------------------- */
typedef enum {
    ES_HISTORY_MARKER_LAYER_ADD = 1,
    ES_HISTORY_MARKER_LAYER_REMOVE = 2,
    ES_HISTORY_MARKER_FILL = 3,
    ES_HISTORY_MARKER_TRANSFORM = 4,
    ES_HISTORY_MARKER_IMPORT = 5,
    ES_HISTORY_MARKER_SELECTIVE_UNDO = 6,
} es_history_marker_kind;

typedef struct {
    int32_t step;
    uint8_t kind;
    int32_t layer_id;
} es_history_marker;

/* Si out == NULL ou max_count == 0, retourne le nombre total de marqueurs sans écrire.
   Sinon écrit au plus max_count marqueurs et retourne le nombre écrit. */
int  es_history_markers(es_engine* e, es_history_marker* out, int max_count);
/* Copie les tuiles du calque layer_id telles qu'elles étaient à l'étape step dans un nouveau calque
   du document actif (entrée Undo + enregistrement journal). Retourne l'id du nouveau calque (>0) ou <0. */
int  es_history_fork_layer(es_engine* e, int step, int layer_id);
/* Retourne 1 si l'étape step peut être retirée sélectivement sans casser les dépendances de calques, 0 sinon. */
/* Étape du trait récent du calque actif sous (x, y), 0 s'il n'y en a pas, ES_ERR_UNSUPPORTED si une opération plus
   récente (remplissage, retrait, masque, trait humide...) empêche de remonter jusqu'aux traits plus anciens. */
int  es_history_stroke_at(es_engine* e, float x, float y, float tolerance);
int  es_history_can_selective_undo(es_engine* e, int step);
/* Retire sélectivement l'étape step en rejouant depuis l'instantané le plus proche puis en appliquant
   le différentiel de tuiles comme une entrée Undo normale. Retourne ES_OK ou <0. */
int  es_history_selective_undo(es_engine* e, int step);
/* Atténue le trait de l'étape step : rejoué avec keep fois son opacité (0 = retrait ; 0 <= keep < 1). Même entrée
   Undo que le retrait. ES_ERR_UNSUPPORTED si l'étape n'est pas un trait, ou si le calque a l'alpha verrouillé et que
   sa transparence changerait (retrait compris). */
int  es_history_selective_fade(es_engine* e, int step, float keep);
/* Calque que le retrait de l'étape modifierait (pour vérifier son verrou), 0 si elle ne peut pas être retirée. */
int  es_history_step_layer(es_engine* e, int step);
/* Vignette du document tel qu'il serait après es_history_selective_fade, sans rien écrire. */
int  es_history_selective_preview(es_engine* e, int step, float keep, int max_side, uint8_t* out, int* out_w,
                                  int* out_h);
/* Variante bornée de es_timelapse_open sur [start_step, end_step] (end_step < 0 = jusqu'à la fin). */
int  es_timelapse_open_range(es_engine* e, int max_side, int strokes_per_frame, int start_step, int end_step);
/* v2.7 : calques masqués dans les timelapse ouverts ensuite (identifiants de calque, count = 0 : aucun). */
int  es_timelapse_set_hidden_layers(es_engine* e, const int32_t* layer_ids, int count);

/* --- Animation image par image (v2.6, 2 déc. 2026) ----------------------------------------------- */
typedef struct {
    int32_t animation_mode;      /* 0 = normal, 1 = mode animation */
    int32_t active_frame_layer;  /* id du calque-image courant */
    int32_t prev_frame_layer;    /* -1 si aucun */
    int32_t next_frame_layer;    /* -1 si aucun */
    float   onion_prev_alpha;    /* 0..1 (défaut 0.30f, teinte rouge) */
    float   onion_next_alpha;    /* 0..1 (défaut 0.15f, teinte verte) */
    int32_t bg_layer_id;         /* id du calque fond partagé (-1 si aucun) */
} es_animation_options;

int  es_set_animation_options(es_engine* e, const es_animation_options* opt);
/* Rend une image avec son fond partagé, sans changer l'affichage ni la pelure d'oignon. */
int  es_render_animation_frame(es_engine* e, int frame_id, int bg_layer_id, int max_side,
                               uint8_t* out, int* out_w, int* out_h);
/* Exporte une animation GIF89a (boucle infinie) à partir d'une suite ordonnée de calques-images. */
int  es_export_animation_gif(es_engine* e, const char* path, int max_side,
                             const int32_t* frame_layer_ids, int frame_count,
                             int bg_layer_id, int fps);
/* frame_holds : durée en pulsations (1–120) pour chaque image, à une cadence de 4–24 ips. */
int  es_export_animation_gif_timed(es_engine* e, const char* path, int max_side,
                                   const int32_t* frame_layer_ids, const int32_t* frame_holds,
                                   int frame_count, int bg_layer_id, int fps);

/* --- Actions complémentaires sur les calques (v2.6, 2 déc. 2026) ------------------------------- */
int  es_layer_copy_group(es_engine* e, const int32_t* ids, int count, const char* name);
/* Règle l’opacité et la fusion de la copie, créée masquée. Les calques sources gardent leurs propriétés. */
int  es_layer_copy_group_with_props(es_engine* e, const int32_t* ids, int count, const char* name,
                                    float opacity, int blend_mode);
int  es_layer_duplicate(es_engine* e, int id);
int  es_set_copy_suffix(es_engine* e, const char* utf8);   /* suffixe des copies de calques, ex. « copy » ; à appeler avant es_doc_open (la relecture du journal s'en sert) */
int  es_layer_merge_down(es_engine* e, int id);
int  es_set_reference_layer(es_engine* e, int id);
int  es_layer_clear(es_engine* e, int id);
int  es_layer_flip(es_engine* e, int id, int horizontal);

/* --- Réglages de couleur et flou sur le calque actif (v2.6, spec 02) ----------------------------- */
typedef struct {
    float hue_deg;     /* -180..+180 */
    float saturation;  /* -100..+100 */
    float lightness;   /* -100..+100 */
    float contrast;    /* -100..+100 */
    float blur_px;     /* 0..50 */
} es_adjust;

int  es_adjust_commit(es_engine* e, const es_adjust* a);

/* --- Guides de perspective (v2.6, spec 08-A) ---------------------------------------------------- */
/* vp_count = 0..3 points de fuite ; vp_xy = [x0, y0, ...] en px de toile ; snap = 1 pour aimanter. */
int  es_set_perspective_guides(es_engine* e, int vp_count, const float* vp_xy, int snap);

/* --- Dégradés et trames/motifs (v2.6, spec 07) ------------------------------------------------- */
/* type : 0 = linéaire, 1 = radial */
int  es_fill_gradient(es_engine* e, float x0, float y0, float x1, float y1,
                      uint32_t color0, uint32_t color1, int type);
/* pattern_id : 0 = trame points, 1 = hachures 45°, 2 = grille, 3 = lignes horizontales */
int  es_fill_pattern(es_engine* e, int pattern_id, float scale, float angle_deg, uint32_t argb);

/* --- Stabilisation (v2.2, 29 nov. 2026) ------------------------------------------------------------ */
/* amount 0..1 : 0 = trait brut (seul le filtrage minimal anti-tremblement), 1 = encrage très lissé. Règle d'un seul
   curseur l'ensemble lissage / corde tirée / suppression des tremblements (specs/fonctionnalites.md §1 « Réglage de
   stabilisation »). Enregistré dans STROKE_BEGIN pour un rejeu exact. */
int  es_set_stabilization(es_engine* e, float amount);

/* --- Calibration (au doigt) ------------------------------------------------------------------------ */
/* Plage de vitesse (dp d'écran par ms) qui module la pression simulée sans stylet. (0, 0) = valeurs par défaut.
   Prend effet au trait suivant ; le journal enregistre les pressions obtenues, le rejeu n'en dépend pas. */
int  es_set_sim_speed(es_engine* e, float min_dp_per_ms, float range_dp_per_ms);

typedef struct {
    int   has_stabilization;        /* 0 : pas de mesure, ou aucun niveau ne suffit (voir residual_raw_dp) */
    int   stabilization_pct;        /* 0..60 */
    float residual_raw_dp;          /* tremblement sans lissage (95e centile) ; < 0 : non mesuré */
    float residual_chosen_dp;       /* au lissage retenu */
    int   has_pressure;             /* stylet : bornes de pression normalisée */
    float pressure_min, pressure_max;
    int   has_speed;                /* doigt : voir es_set_sim_speed */
    float speed_min_dp_per_ms, speed_range_dp_per_ms;
} es_calibration;

/* Sans moteur ni document. steady : un trait lent ; varied : un gribouillis qui varie appui et vitesse (un contact
   chacun, coordonnées d'écran, pression < 0 au doigt). Voir engine/src/input/Calibration.hpp. */
int  es_calibrate_input(const es_raw_sample* steady, int n_steady, const es_raw_sample* varied, int n_varied,
                        float dp_per_px, es_calibration* out);

/* QuickShape (v2.2) : pendant l'appui maintenu qui a redressé la forme, les échantillons suivants l'éditent
   (déplacer l'extrémité d'une ligne, rayon/orientation d'une ellipse) au lieu de tracer ; un second doigt posé
   pendant ce maintien contraint la forme (ligne à 15°, cercle parfait, carré). Le second doigt est signalé par : */
int  es_stroke_constrain(es_engine* e, int constrained);

/* --- Travail de fond (v2.1, 29 nov. 2026) ------------------------------------------------------- */
/* À appeler sur le thread de rendu quand rien ne se dessine (après un trait, au calme) : relève les relectures
   prêtes, range les tuiles dans l'historique, compresse et écrit ce qui doit l'être, par petites tranches, sans
   dépasser budget_us microsecondes. Renvoie 1 s'il reste du travail, 0 sinon. */
int  es_idle(es_engine* e, int budget_us);

/* Expérimentations A/B (variante « mesure » de l'appli). Aucune n'est active par défaut. */
#define ES_EXPERIMENT_LZ4_INACTIVE 1u /* es_idle compresse en LZ4 les tuiles des calques inactifs (sans perte) */
#define ES_EXPERIMENT_TIP_MIPMAPS  2u /* mipmaps des pointes bitmap (GLES) ; change les pixels déposés */
#define ES_EXPERIMENT_LOD_GESTURE  4u /* grain du papier omis à l'affichage pendant le trait, rétabli au lever */
int  es_set_experiments(es_engine* e, uint32_t flags);

/* --- QuickShape en direct (v2.4) ------------------------------------------------------------------ */
/* Immobilité (ms) après avoir tracé pour que la forme soit reconnue : une seule valeur pour le moteur et l'appli. */
enum { ES_QUICKSHAPE_HOLD_MS = 350 };
/* 0 = aucune forme active, 1 = forme QuickShape reconnue (le retour haptique ne part que dans ce cas). */
int  es_stroke_shape_state(es_engine* e);

/* --- v3 : sélection et transformation -------------------------------------------------------------- */
/* Coordonnées en pixels de toile. Aucune de ces fonctions ne se combine avec un trait en cours.
   Tant qu'une transformation est active (es_transform_begin ... commit / cancel), tout trait, remplissage, import,
   annuler / rétablir, changement de structure ou de calque actif et toute modification de la sélection renvoient
   ES_ERR_STATE : l'appli valide ou annule d'abord.

   Modèle : la sélection est une description (liste de polygones ajoutés / retirés, drapeau d'inversion), non
   persistée et sans étape d'historique ; la couverture 8 bits anticrénelée en est calculée à la demande, par tuile
   de 256×256 (règle de remplissage « non-nul », 8 sous-échantillons verticaux par pixel, couverture horizontale
   exacte). Ajouter = somme saturée des couvertures, retirer = différence saturée. « Pas de sélection » (état initial,
   après es_selection_clear) = tout le calque pour es_selection_erase, es_selection_to_new_layer et es_transform_begin.
   Chaque opération qui l'utilise écrit au journal la description complète de la sélection (rejeu à l'identique). */
/* mode 0 remplacer, 1 ajouter, 2 retirer ; n_points >= 3 (polygone fermé implicitement), xy = x0,y0,x1,y1... */
int  es_selection_lasso(es_engine* e, const float* xy, int n_points, int mode);
int  es_selection_magic_wand(es_engine* e, float cx, float cy, float tolerance,
                             int gap_px, int reference_all, int mode);
/* Sélectionne les pixels opaques (alpha >= 128) du calque (layer_id <= 0 : calque actif), masque et projection
   raster inclus. mode : 0 remplacer, 1 ajouter, 2 retirer. Calque vide : ES_ERR_STATE. */
int  es_selection_from_layer_alpha(es_engine* e, int layer_id, int mode);
int  es_selection_feather(es_engine* e, float radius_px);
int  es_selection_all(es_engine* e);
int  es_selection_invert(es_engine* e);                      /* sans sélection : sélection vide */
/* Sérialisation d'une sélection active. Sans tampon, renvoie la taille nécessaire. */
int es_selection_save_named(es_engine* e, uint8_t* out, int capacity);
int es_selection_restore_named(es_engine* e, const uint8_t* data, int size);
int  es_selection_clear(es_engine* e);                       /* désélectionner */
/* 1 et out_xywh = boîte englobante (x, y, largeur, hauteur) si la sélection est non vide, 0 sinon (pas de sélection
   ou sélection vide). Boîte conservatrice : toute la toile pour une sélection inversée. */
int  es_selection_bounds(es_engine* e, float out_xywh[4]);
/* Efface la sélection dans le calque actif (pixel × (1 − couverture)) ; 1 étape d'historique.
   Calque verrouillé en alpha : ES_ERR_STATE (comme la gomme, qui ne touche pas à l'alpha d'un tel calque).
   Sélection vide : ES_OK sans étape. */
int  es_selection_erase(es_engine* e);
/* Copie (cut = 0) ou coupe (cut = 1) la sélection du calque actif vers un nouveau calque Normal, opacité 1, nommé
   « Sélection », inséré au-dessus du calque actif (et des calques écrêtés qui lui sont rattachés), qui reste actif.
   Renvoie l'id du nouveau calque ; 1 étape d'historique pour l'ensemble (annuler retire le calque et restaure la
   source). Couper sur un calque verrouillé en alpha : ES_ERR_STATE (copier reste permis). Sélection vide :
   ES_ERR_STATE. */
int  es_selection_to_new_layer(es_engine* e, int cut);
/* Transformation du contenu sélectionné du calque actif (tout le calque sans sélection). Calque verrouillé en
   alpha ou sélection vide : ES_ERR_STATE.
   m = {a, b, c, d, tx, ty} : transformation affine toile → toile appliquée au contenu soulevé, colonne par colonne :
       x' = a·x + c·y + tx
       y' = b·x + d·y + ty
   (x, y) = pixel d'origine, (x', y') = pixel d'arrivée ; m est toujours relative à l'état d'origine (begin), pas
   cumulative. Identité = {1, 0, 0, 1, 0, 0}. Rotation d'un angle t autour de (cx, cy) :
   {cos t, sin t, -sin t, cos t, cx − cx·cos t + cy·sin t, cy − cx·sin t − cy·cos t}. Échelles admises : de 1/256 à 256
   (sinon ES_ERR_ARGUMENT).
   begin n'écrit rien : l'aperçu (renderFull / renderFront) montre le calque avec la zone sélectionnée vidée et le
   contenu soulevé dessiné par-dessus, en mode Normal avec l'opacité du calque actif (activeOpacity), au-dessus du
   dessous et du calque actif, sous les calques supérieurs (au-dessus de tout en mode final).
   commit calcule le résultat sur le CPU, par tuile (bilinéaire prémultiplié, pré-filtre en boîte sous l'échelle 0,5,
   translation entière = copie exacte), puis une étape d'historique ; une matrice identité équivaut à cancel. */
int  es_transform_begin(es_engine* e);
int  es_transform_update(es_engine* e, const float m[6]);
int  es_transform_update_mesh(es_engine* e, const float xy18[18]);
int  es_liquify_begin_session(es_engine* e);
int  es_liquify_end_session(es_engine* e);
int  es_liquify_stroke(es_engine* e, int mode, float radius_px, float strength,
                       const float* xy, int n_points);
/* Comme es_liquify_stroke, avec la pression 0..1 de chaque point (NULL = 1 partout). */
int  es_liquify_stroke_pressure(es_engine* e, int mode, float radius_px, float strength,
                                const float* xy, const float* pressure, int n_points);
/* Aperçu du geste en cours, sans écriture ni historique : xy tient tout le geste depuis son début, seuls les points
   ajoutés depuis l'appel précédent sont calculés. Le trait validé avec les mêmes points donne la même image. */
int  es_liquify_preview(es_engine* e, int mode, float radius_px, float strength,
                        const float* xy, const float* pressure, int n_points);
int  es_liquify_preview_cancel(es_engine* e);
int  es_transform_commit(es_engine* e);
int  es_transform_cancel(es_engine* e);
int  es_transform_active(es_engine* e);                      /* 1 si une transformation est en cours, sinon 0 */

/* --- Outil Texte (v2.6, spec 08-B) ---------------------------------------------------------------- */
/* Rastérise du texte UTF-8 avec stb_truetype sur le calque actif (1 étape d'historique + journal).
   align : 0 = gauche, 1 = centre, 2 = droite. */
int  es_render_text(es_engine* e, const uint8_t* font_ttf, uint32_t font_size,
                    const char* utf8_text, float x, float y, float font_px,
                    uint32_t argb, int align, float angle_deg);

/* --- Guide Règle / Ellipse (v2.6, spec 07) ------------------------------------------------------- */
/* type : 0 = off, 1 = règle (angle_deg autour de (cx, cy)), 2 = ellipse (demi-axes rx, ry, angle_deg),
   3 = règles parallèles (chaque trait suit la parallèle à angle_deg passant par son début),
   4 = lignes de vitesse (chaque trait suit la droite qui relie le foyer (cx, cy) à son début). */
int  es_set_shape_guide(es_engine* e, int type, float cx, float cy, float rx, float ry, float angle_deg, int snap);

/* --- Profil d'appareil (évolution 17) ---------------------------------------------------------------- */
/* Budgets du travail de fond (relectures, compression, historique), réglés une fois par appareil. Sans appel, le
   moteur garde ses valeurs d'origine : pbo_ring 8, readback_per_frame 2, readback_high_water 96,
   undo_ram_bytes 8 Mo, worker_buffers 0, gpu_undo_tiles 0. */
typedef struct {
    uint32_t pbo_ring;            /* 4..32 : emplacements de relecture du rendu */
    uint32_t readback_per_frame;  /* 1..8 : tuiles rangées par image hors trait */
    uint32_t readback_high_water; /* 16..512 : file de relectures au-delà de laquelle on range plus vite */
    uint32_t undo_ram_bytes;      /* 4 Mo..128 Mo : historique en RAM avant passage au disque */
    uint32_t worker_buffers;      /* 0 = compression sur place ; > 0 = tampons du travailleur asynchrone (max 32) */
    uint32_t gpu_undo_tiles;      /* 0 = historique CPU ; > 0 = emplacements d'instantanés GPU (max 1024) */
} es_perf_profile;
/* À appeler avant es_gl_init (l'anneau de relecture est alloué à l'init) : ES_ERR_STATE sinon. Les valeurs hors
   bornes sont ramenées dans l'intervalle, sans erreur. */
int  es_set_perf_profile(es_engine* e, const es_perf_profile* p);
/* Micro-banc : compresse `tiles` tuiles synthétiques 256×256×4 (mi-trait, mi-vide) en LZ4 et renvoie la durée en
   microsecondes (0 si tiles <= 0). Ne dépend d'aucun moteur ; appelable depuis n'importe quel thread. */
int  es_bench_lz4(int tiles);

/* --- v7, groupes et masques (évolution 19) ------------------------------------------------------- */
/* Modes de fusion W3C Compositing Level 1 ajoutés (§3.4) : les valeurs 0 à 10 ci-dessus restent inchangées.
   ES_BLEND_PASS_THROUGH (Transmettre) ne vaut que pour un groupe : sur un calque, es_layer_set_props renvoie
   ES_ERR_ARGUMENT. Codes d'erreur : ES_ERR_LIMIT (-7), en tête de fichier. */
enum { ES_BLEND_COLOR_BURN = 11, ES_BLEND_HARD_LIGHT = 12, ES_BLEND_DIFFERENCE = 13, ES_BLEND_EXCLUSION = 14,
       ES_BLEND_SATURATION = 15, ES_BLEND_LUMINOSITY = 16, ES_BLEND_PASS_THROUGH = 32 };

/* --- Limites de l'appareil ----------------------------------------------------------------------- */
typedef struct {
    uint32_t max_group_depth;   /* 1..16, défaut 4 */
    uint32_t max_layers;        /* 1..65534, défaut 24 */
} es_limits;
/* ES_OK ; les valeurs hors bornes sont ramenées dans l'intervalle ; appelable à tout moment, document ouvert ou non.
   Seules les créations sont refusées (ES_ERR_LIMIT) : un document qui dépasse déjà les limites reste lisible,
   dessinable et composable. La part du budget réservée aux tampons de groupes est prise à l'ouverture suivante. */
int  es_set_limits(es_engine* e, const es_limits* l);

/* --- Groupes -------------------------------------------------------------------------------------- */
/* L'arbre est une liste plate du bas vers le haut ; un groupe précède ses enfants. Avec des groupes, es_layer_add
   ajoute à la racine (index = rang parmi les nœuds racine), es_layer_move déplace parmi les frères (rang), et
   es_layer_count / es_layer_get ne listent que les calques. Un groupe n'est jamais calque actif. */
enum { ES_NODE_LAYER = 0, ES_NODE_GROUP = 1, ES_NODE_ADJUSTMENT = 2, ES_NODE_VECTOR = 3 };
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
int  es_node_get(es_engine* e, int flat_index, es_node_info* out);  /* 0 = nœud le plus bas */
/* Groupe vide en mode Transmettre ; renvoie son id. index_in_parent : rang parmi les enfants, -1 = au-dessus. */
int  es_group_add(es_engine* e, int parent_id, int index_in_parent);
/* Range des frères (même parent) dans un groupe créé à la place du plus haut ; renvoie l'id du groupe. */
int  es_group_wrap(es_engine* e, const int32_t* ids, int count);
/* Calque ou groupe (avec son sous-arbre) ; index_in_parent compté sans le nœud déplacé, -1 = au-dessus. */
int  es_layer_reparent(es_engine* e, int id, int new_parent_id, int index_in_parent);
int  es_group_ungroup(es_engine* e, int group_id);   /* les enfants remontent au parent ; réglages du groupe perdus */
int  es_group_remove(es_engine* e, int group_id);    /* supprime le groupe et tout son contenu */
/* Un calque à la place du groupe (composition isolée des enfants) ; renvoie son id. ES_ERR_STATE si le groupe est
   vide. Un groupe Transmettre est traité comme Normal : l'apparence peut changer. */
int  es_group_flatten(es_engine* e, int group_id);
int  es_group_set_expanded(es_engine* e, int id, int expanded);   /* état d'interface : ni historique, ni journal */

/* --- Masques de fusion 8 bits (évolution 19, §4) ------------------------------------------------- */
/* Convention : 255 = révélé, 0 = caché. Une tuile absente vaut default_value : « ajouter un masque » n'alloue rien.
   node_id désigne un calque ou un groupe. Chaque opération qui modifie un masque est une étape d'historique.
   es_layer_set_mask(id, 1) = es_layer_mask_add(id, ES_MASK_FROM_SELECTION), en remplaçant un masque existant ;
   es_layer_set_mask(id, 0) = es_layer_mask_remove(id, 0). */

/* Cible d'édition : état de session, non journalisé. Elle revient à ES_TARGET_PIXELS quand le calque actif change, à
   l'ouverture et quand le masque est retiré. En cible Masque, le pinceau (luminance Rec. 709 de la couleur : noir cache,
   blanc révèle ; la gomme révèle), es_fill et es_selection_erase (niveau 0) modifient le masque ; l'estompe est refusée
   (ES_ERR_UNSUPPORTED). Les autres outils agissent toujours sur les pixels. */
enum { ES_TARGET_PIXELS = 0, ES_TARGET_MASK = 1 };
int  es_edit_target_set(es_engine* e, int target);   /* ES_ERR_STATE sans masque sur le porteur, ou pendant un trait */
int  es_edit_target_get(es_engine* e);
/* Nœud (calque ou groupe) dont le masque reçoit les traits en cible Masque ; sans appel : le calque actif. */
int  es_edit_target_set_node(es_engine* e, int node_id);

enum { ES_MASK_REVEAL_ALL = 0, ES_MASK_HIDE_ALL = 1, ES_MASK_FROM_SELECTION = 2 };
typedef struct {
    uint32_t struct_size;                  /* sizeof(es_mask_info), à remplir avant l'appel */
    int present, enabled, default_value;   /* default_value 0..255 */
    uint32_t tiles;                        /* tuiles de masque allouées */
} es_mask_info;
/* ES_ERR_STATE si le masque existe déjà, ou FROM_SELECTION sans sélection. */
int  es_layer_mask_add(es_engine* e, int node_id, int mode);
/* apply = 1 : cuit dans les pixels (calque seulement, ES_ERR_UNSUPPORTED sur un groupe) ; 0 : jeté. */
int  es_layer_mask_remove(es_engine* e, int node_id, int apply);
int  es_layer_mask_invert(es_engine* e, int node_id);
int  es_layer_mask_set_enabled(es_engine* e, int node_id, int enabled);
int  es_layer_mask_info(es_engine* e, int node_id, es_mask_info* out);
/* Miniature en niveaux de gris, 1 octet par pixel, côté max max_side ; out >= max_side² octets. */
int  es_layer_mask_thumbnail(es_engine* e, int node_id, int max_side, uint8_t* out, int* out_w, int* out_h);

/* --- Voile hors sélection (affichage seul) ------------------------------------------------------- */
/* alpha 0..1, 0 = sans voile ; jamais écrit dans les calques ni dans les exports. */
int  es_selection_set_veil(es_engine* e, float alpha);

/* --- Réglages v2 et calques de réglage (Jalon 4/5) ------------------------------------------------ */
typedef struct {
    uint32_t struct_size;           /* sizeof(es_adjust_v2), à remplir avant l'appel */
    float hue_deg;                  /* -180..+180 */
    float saturation;               /* -100..+100 */
    float lightness;                /* -100..+100 */
    float contrast;                 /* -100..+100 */
    float blur_px;                  /* 0..50 */
    uint8_t curves_luma[256];       /* LUT 8 bits : identité curves_luma[i] = i */
    uint8_t curves_r[256];
    uint8_t curves_g[256];
    uint8_t curves_b[256];
    float bal_shadows[3];           /* R, G, B : -1..+1 */
    float bal_midtones[3];          /* R, G, B : -1..+1 */
    float bal_highlights[3];        /* R, G, B : -1..+1 */
    int   gradient_map_enabled;     /* 0 = non, 1 = oui */
    uint32_t grad_color0;           /* 0xAARRGGBB */
    uint32_t grad_color1;           /* 0xAARRGGBB */
    float motion_blur_px;           /* >= 0 */
    float motion_angle_deg;         /* degrés */
    float radial_blur_px;           /* >= 0 */
    float radial_cx;                /* px de toile */
    float radial_cy;                /* px de toile */
    float sharpen_amount;           /* >= 0 */
    float grain_amount;             /* 0..1 */
    float halftone_px;              /* 0 = désactivé, > 0 = taille de cellule */
} es_adjust_v2;

int  es_adjust_preview(es_engine* e, const es_adjust_v2* a);
int  es_adjust_v2_commit(es_engine* e, const es_adjust_v2* a);

int  es_adjust_layer_add(es_engine* e, int parent_id, int index_in_parent, const es_adjust_v2* a);
int  es_adjust_layer_set(es_engine* e, int id, const es_adjust_v2* a);
int  es_adjust_layer_get(es_engine* e, int id, es_adjust_v2* out);

/* --- Tampon de clonage (Jalon 4/5) --------------------------------------------------------------- */
/* layer_id : -1 = calque actif, 0 = image composée (sans papier), > 0 = ce calque ou ce groupe. */
int  es_clone_set_source(es_engine* e, float src_x, float src_y, int layer_id, int aligned);
int  es_clone_clear_source(es_engine* e);

/* --- Aperçu motif sans couture (Jalon 4/5) ------------------------------------------------------- */
/* mode : 0 = désactivé, 1 = X+Y, 2 = X seul, 3 = Y seul. */
int  es_set_tileable_preview(es_engine* e, int mode);

/* --- Aperçu d'opacité de calque, aimantation grille, papier importé ------------------------------- */
int  es_layer_set_opacity_preview(es_engine* e, uint32_t layer_id, float opacity);
int  es_set_grid_snap(es_engine* e, int enabled, int grid_type, float spacing_px);
int  es_doc_imported_paper(es_engine* e, uint32_t* out_argb, float* out_strength,
                           char* out_grain_id, size_t grain_cap, int* out_has_paper);

/* --- Opérations sur la toile (Jalon 4/5) --------------------------------------------------------- */
/* Taille réelle de la toile du document ouvert, après es_gl_init : elle prime sur celle demandée dans es_config. */
int  es_canvas_size(es_engine* e, int* out_width, int* out_height);
int  es_canvas_crop(es_engine* e, int x, int y, int width, int height);
int  es_canvas_resize(es_engine* e, int new_width, int new_height, int anchor, int resample);
int  es_canvas_transform(es_engine* e, int op);

/* --- Sélection : dilater / contracter (Jalon 4/5) ------------------------------------------------ */
int  es_selection_expand(es_engine* e, float delta_px);

/* --- Calques texte rééditables (Jalon 4/5) ------------------------------------------------------- */
typedef struct {
    uint32_t struct_size;           /* sizeof(es_text_layer_info), à remplir avant l'appel */
    float x;
    float y;
    float font_px;
    float angle_deg;
    uint32_t argb;
    int align;                      /* 0 = gauche, 1 = centre, 2 = droite */
    char font_id[64];               /* UTF-8, terminé par 0 */
    char utf8_text[1024];           /* UTF-8, terminé par 0 */
    float letter_spacing;           /* espacement ajouté entre les lettres, en fraction de font_px : -0,25 à 2 ; 0 = police */
} es_text_layer_info;

int  es_text_layer_add(es_engine* e, int parent_id, int index_in_parent, const es_text_layer_info* info);
int  es_text_layer_update(es_engine* e, int id, const es_text_layer_info* info);
int  es_text_layer_get(es_engine* e, int id, es_text_layer_info* out);

/* --- Authenticité hors ligne (évolution 20, 25 déc. 2026) ------------------------------------------ */
/* Tout nouveau document (feuillet vierge, import ORA/PSD, variante) porte une chaîne SHA-256 sur son journal, tenue
 * par le thread de fond du journal. Un document antérieur reste utilisable sans chaîne
 * (ES_PROVENANCE_LEGACY_UNCHAINED) : aucune chaîne n'est créée après coup. */
enum { ES_PROVENANCE_LEGACY_UNCHAINED = 0, ES_PROVENANCE_CHAINED = 1 };
enum { ES_GENESIS_BLANK = 0, ES_GENESIS_IMPORTED_ORA = 1, ES_GENESIS_IMPORTED_PSD = 2, ES_GENESIS_FORKED_VARIANT = 3 };
enum { ES_PROVENANCE_SESSION_OPEN = 1, ES_PROVENANCE_SESSION_CLOSE = 2 };

/* input_source_flags : bits 0 à 2 = source, puis un bit par propriété, relevés une fois à l'appui (ACTION_DOWN). */
enum { ES_INPUT_SOURCE_UNKNOWN = 0, ES_INPUT_SOURCE_FINGER = 1, ES_INPUT_SOURCE_STYLUS = 2,
       ES_INPUT_SOURCE_STYLUS_ERASER = 3, ES_INPUT_SOURCE_MOUSE = 4,
       ES_INPUT_HARDWARE_PRESSURE = 1 << 3,
       ES_INPUT_HARDWARE_TILT = 1 << 4,
       ES_INPUT_OS_VERIFIED = 1 << 5,      /* InputManager.verifyInputEvent (API 30+) */
       ES_INPUT_ACCESSIBILITY = 1 << 6,    /* FLAG_IS_GENERATED_BY_ACCESSIBILITY ou événement injecté */
       ES_INPUT_OBSCURED = 1 << 7 };       /* FLAG_WINDOW_IS_OBSCURED ou _PARTIALLY_OBSCURED */

/* Avant es_stroke_begin : décrit le prochain trait (consommé par lui). Pendant un trait : complète sa durée et la pause
 * qui le précède (valeurs non nulles seulement ; les drapeaux, déjà journalisés, sont ignorés). Une durée ou une pause
 * laissée à 0 est mesurée par le moteur avec son horloge monotone. Sans effet sur un document sans chaîne. */
int  es_provenance_set_stroke_input_meta(es_engine* e, uint8_t input_source_flags, uint32_t mono_duration_ms,
                                         uint32_t inter_stroke_pause_ms);

/* Ouverture ou fermeture de session, hors tracé (ES_ERR_STATE pendant un trait, ou fermeture sans ouverture).
 * active_session_ms : durée active depuis l'ouverture, horloge monotone. wall_utc_epoch_s : indicatif.
 * engine_version et platform : UTF-8, 255 octets au plus, NULL = vide.
 * Document sans chaîne : ES_OK, rien n'est écrit. N'ajoute aucune étape à l'historique. */
int  es_provenance_record_session(es_engine* e, int event, uint64_t active_session_ms, int64_t wall_utc_epoch_s,
                                  const char* engine_version, const char* platform);

typedef struct {
    uint32_t struct_size;               /* sizeof(es_provenance_summary), à remplir avant l'appel */
    int32_t  state;                     /* ES_PROVENANCE_* ; sans chaîne, tout le reste vaut 0 */
    int32_t  genesis_mode;              /* ES_GENESIS_* */
    char     document_id[37];           /* UUID v4, terminé par 0 */
    uint8_t  initial_state_sha256[32];
    uint8_t  chain_head_sha256[32];
    uint64_t last_seq, record_count;
    int64_t  created_utc_epoch_s;       /* indicatif */
    uint64_t session_count, active_draw_duration_ms;
    uint64_t stroke_count, cancelled_stroke_count, total_sample_count;
    uint64_t undo_count, redo_count, fill_count, transform_count, adjust_count;
    uint64_t strokes_by_input[5];       /* indexé par ES_INPUT_SOURCE_* */
    uint64_t samples_with_hardware_pressure, samples_with_tilt;
    uint64_t os_verified_event_count, accessibility_generated_count, obscured_window_count;
    uint64_t pressure_mean_milli, pressure_stddev_milli;
    uint64_t speed_mean_px_s, speed_stddev_px_s;
    uint64_t pause_p50_ms, pause_p90_ms;
    uint64_t cancelled_rate_bps;
    uint64_t import_record_count, selective_undo_count, fork_layer_count, text_record_count;
} es_provenance_summary;

/* Possible pendant un trait. */
int  es_provenance_get_summary(es_engine* e, es_provenance_summary* out);

typedef struct {
    uint32_t struct_size;               /* sizeof(es_provenance_manifest_params), à remplir avant l'appel */
    const char* engine_version;         /* UTF-8 ; NULL : celle de la dernière session de cette ouverture */
    const char* platform;               /* idem */
    int32_t  with_paper;                /* teinte et grain : ceux de es_set_present_options */
    int32_t  paper_texture_code;
    uint8_t  canonical_pixels_sha256[32];
    uint64_t phash_64, dhash_64;
    const char* artifact_format;        /* "png", "ora" ou "pdf" */
    uint8_t  artifact_sha256[32];
    int32_t  has_ora_entries;           /* 1 : ora_entries_sha256 est renseigné */
    uint8_t  ora_entries_sha256[32];
    int64_t  sealed_utc_epoch_s;        /* indicatif */
} es_provenance_manifest_params;

/* Octets UTF-8 exacts de manifest.json (sans 0 final), à signer précédés du séparateur "ESQUISSE-PROOF-SIG-V1\0".
 * Synchronise le journal, calcule son empreinte et vérifie que la chaîne la recouvre (ES_ERR_CORRUPTED sinon).
 * *out_len reçoit la taille nécessaire. out = NULL : taille seule. Tampon trop petit : ES_ERR_ARGUMENT, rien n'est écrit.
 * ES_ERR_UNSUPPORTED : document sans chaîne. */
int  es_provenance_prepare_manifest(es_engine* e, const es_provenance_manifest_params* params,
                                    uint8_t* out, size_t capacity, size_t* out_len);

/* Requête RFC 3161 (.tsq) DER pour une empreinte SHA-256, certReq = TRUE. 69 octets au plus ; mêmes règles que
 * ci-dessus pour out, capacity et out_len. nonce : 8 octets aléatoires. Aucun document requis. */
int  es_provenance_build_tsq(const uint8_t digest[32], const uint8_t nonce[8],
                             uint8_t* out, size_t capacity, size_t* out_len);

enum { ES_RECEIPT_UNKNOWN = 0, ES_RECEIPT_RFC3161 = 1, ES_RECEIPT_OPENTIMESTAMPS = 2 };
enum { ES_RECEIPT_STATUS_VALID = 0, ES_RECEIPT_STATUS_UNKNOWN_FORMAT = 1, ES_RECEIPT_STATUS_MALFORMED = 2,
       ES_RECEIPT_STATUS_UNSUPPORTED_VERSION = 3, ES_RECEIPT_STATUS_UNSUPPORTED_ALGORITHM = 4,
       ES_RECEIPT_STATUS_DIGEST_MISMATCH = 5, ES_RECEIPT_STATUS_REFUSED = 6 };

typedef struct {
    uint32_t struct_size;               /* sizeof(es_provenance_receipt_info), à remplir avant l'appel */
    int32_t  kind;                      /* ES_RECEIPT_* */
    int32_t  status;                    /* ES_RECEIPT_STATUS_* */
    int32_t  has_gen_time;              /* .tsr valide seulement */
    int64_t  gen_time_epoch_s;
    char     gen_time_utc[21];          /* AAAA-MM-JJTHH:MM:SSZ, vide sans date */
} es_provenance_receipt_info;

/* Inspection structurelle locale d'un reçu .tsr ou .ots : forme et empreinte. La signature de l'autorité et l'ancrage
 * dans un bloc ne sont PAS vérifiés. ES_OK seulement si le reçu est conforme et porte sur expected_digest ;
 * ES_ERR_CORRUPTED sinon, avec la raison dans out->status. Aucun document requis. */
int  es_provenance_inspect_receipt(const uint8_t* bytes, size_t len, const uint8_t expected_digest[32],
                                   es_provenance_receipt_info* out);

/* Callback fourni par la plateforme (Android Keystore, Secure Enclave, bancs) pour signer les octets UTF-8 exacts
 * du manifeste et retourner l'enveloppe JSON UTF-8 (`proof_envelope.json`). Retourne ES_OK si réussi ;
 * si le tampon est trop petit, écrit la taille requise dans *out_len et retourne ES_ERR_ARGUMENT (l'appelant réessaie). */
typedef int (*es_provenance_sign_fn)(const uint8_t* manifest_utf8, size_t manifest_len,
                                     uint8_t* out_envelope_utf8, size_t out_capacity,
                                     size_t* out_len, void* user_data);

typedef struct {
    uint32_t struct_size;               /* sizeof(es_provenance_export_params), à remplir avant l'appel */
    const char* engine_version;         /* UTF-8 ; NULL : celle de la dernière session */
    const char* platform;               /* idem */
    int32_t  with_paper;                /* 1 : fond papier opaque (RGB), 0 : transparent (RGBA) */
    int32_t  paper_texture_code;
    int32_t  embed_xmp;                 /* 1 : ajoute le chunk iTXt XMP minimal (PNG uniquement) */
    int64_t  sealed_utc_epoch_s;        /* indicatif */
    es_provenance_sign_fn sign_fn;
    void*    sign_user_data;
} es_provenance_export_params;

/* Exports en une passe avec preuve intégrée (chunk PNG `esQp` + XMP optionnel, ou `META-INF/esquisse-proof.json`
 * dans l'archive ORA). En cas d'échec du callback de signature, le fichier partiel est supprimé. */
int  es_export_png_with_provenance(es_engine* e, const char* path, const es_provenance_export_params* params);
int  es_export_ora_with_provenance(es_engine* e, const char* path, const es_provenance_export_params* params);

/* Inspection structurelle d'un PNG ou d'une archive ORA (empreintes exactes, perceptuelles, preuve et XMP).
 * Retourne un objet JSON UTF-8 sans 0 final. Mêmes règles de tampon que es_provenance_prepare_manifest. */
int  es_provenance_inspect_png(const char* path, uint8_t* out_json, size_t capacity, size_t* out_len);
int  es_provenance_inspect_ora(const char* path, uint8_t* out_json, size_t capacity, size_t* out_len);

enum {
    ES_REPLAY_VERIFIED_FULL = 0,
    ES_REPLAY_VERIFIED_TOLERANCE = 1,
    ES_REPLAY_ERR_INVALID_JOURNAL = 2,
    ES_REPLAY_ERR_CHAIN_MISMATCH = 3,
    ES_REPLAY_ERR_STATS_MISMATCH = 4,
    ES_REPLAY_ERR_PIXELS_MISMATCH = 5,
    ES_REPLAY_ERR_IO = 6,
    ES_REPLAY_ERR_UNSUPPORTED = 7
};

typedef struct {
    uint32_t struct_size;               /* sizeof(es_provenance_replay_params), à remplir avant l'appel */
    const char* journal_path;
    const char* assets_dir;             /* NULL ou dossier contenant imports/, fonts/, tips/ */
    const char* temp_work_dir;          /* NULL : dossier temporaire système */
    uint32_t canvas_w;                  /* 0 : lu depuis PROVENANCE_GENESIS */
    uint32_t canvas_h;                  /* 0 : lu depuis PROVENANCE_GENESIS */
    int32_t  with_paper;
    uint32_t paper_tint_argb;
    float    paper_grain;
    int32_t  has_expected_chain_head;
    uint8_t  expected_chain_head_sha256[32];
    int32_t  has_expected_pixels_sha256;
    uint8_t  expected_pixels_sha256[32];
    int32_t  has_expected_phash;
    uint64_t expected_phash_64;
    uint64_t expected_dhash_64;
    int32_t  max_phash_dist;            /* 0 : défaut (2 en rejeu sans image de référence) */
    int32_t  max_dhash_dist;            /* 0 : défaut (2) */
    int32_t  has_expected_counts;
    uint64_t expected_stroke_count;
    uint64_t expected_total_sample_count;
    uint64_t expected_last_seq;
    const char* reference_png_path;     /* NULL ou PNG de référence pour calcul de max_channel_diff */
} es_provenance_replay_params;

typedef struct {
    uint32_t struct_size;               /* sizeof(es_provenance_replay_result), à remplir avant l'appel */
    int32_t  verdict;                   /* ES_REPLAY_* */
    uint32_t canvas_w;
    uint32_t canvas_h;
    uint64_t replayed_last_seq;
    uint64_t replayed_record_count;
    uint64_t replayed_stroke_count;
    uint64_t replayed_total_sample_count;
    uint8_t  replayed_chain_head_sha256[32];
    uint8_t  replayed_pixels_sha256[32];
    uint64_t replayed_phash_64;
    uint64_t replayed_dhash_64;
    int32_t  phash_distance;
    int32_t  dhash_distance;
    int32_t  max_channel_diff;          /* -1 si non calculé */
} es_provenance_replay_result;

/* Rejeu déterministe isolé (CPU) d'un journal.bin : contrôle strict de seq=1..N, genèse, tête de chaîne,
 * compteurs et pixels canoniques rejoués. Retourne ES_OK quand out->verdict est renseigné. */
int  es_provenance_replay_verify(const es_provenance_replay_params* params, es_provenance_replay_result* out);

/* --- Calques vectoriels et SVG hybride (évolution 21) --------------------------------------------- */
/* Sur un calque vectoriel, les opérations qui écrivent des pixels (remplissage, dégradé, motif, réglages, texte
   rastérisé, transformation, fluidité, effacement ou coupe de sélection, estompe, tampon, application du masque)
   renvoient ES_ERR_UNSUPPORTED sans rien journaliser. Son masque reste modifiable ; es_vector_layer_rasterize lève le
   refus. */
enum {
    ES_SVG_EXPORT_WITH_PAPER = 1,
    ES_SVG_EXPORT_VECTORIZE_JOURNAL = 2,
    ES_SVG_EXPORT_EMBED_RASTER = 4
};

typedef struct {
    float x, y;
    float in_x, in_y;
    float out_x, out_y;
    float width;
} es_vector_node;

typedef struct {
    uint32_t struct_size;           /* sizeof(es_vector_path_header), à remplir avant l'appel */
    uint32_t id;
    uint32_t stroke_argb;           /* 0 = sans contour */
    uint32_t fill_argb;             /* 0 = sans remplissage */
    float stroke_width;
    float opacity;
    int cap;                        /* 0 = round, 1 = butt, 2 = square */
    int join;                       /* 0 = round, 1 = miter, 2 = bevel */
    int closed;                     /* 0 / 1 */
    int variable_width;             /* 0 / 1 */
    int node_count;
} es_vector_path_header;

int  es_vector_layer_add(es_engine* e, int parent_id, int index_in_parent);
int  es_vector_path_count(es_engine* e, int layer_id);
int  es_vector_path_get(es_engine* e, int layer_id, int path_index,
                        es_vector_path_header* out_header, es_vector_node* out_nodes, int max_nodes);
int  es_vector_path_hit(es_engine* e, int layer_id, float cx, float cy, float tolerance_px);
int  es_vector_path_add(es_engine* e, int layer_id,
                        const es_vector_path_header* header, const es_vector_node* nodes, int node_count);
int  es_vector_path_update(es_engine* e, int layer_id, int path_index,
                           const es_vector_path_header* header, const es_vector_node* nodes, int node_count);
int  es_vector_path_remove(es_engine* e, int layer_id, int path_index);
int  es_vector_path_translate(es_engine* e, int layer_id, int path_index, float dx, float dy);
int  es_vector_layer_rasterize(es_engine* e, int layer_id);
/* Nombre de chemins que la dernière gomme sur calque vectoriel a laissés entiers parce que leur coupe dépassait le
 * budget de calcul ou le nombre de chemins. À lire après es_stroke_end pour prévenir. */
int  es_vector_eraser_skipped(es_engine* e);
/* Gomme d'intersection : efface la portion du chemin touché comprise entre les deux intersections voisines (le
 * chemin entier sans intersection). 1 : effacé, 0 : rien à cet endroit, < 0 : erreur (ES_ERR_LIMIT : dessin trop dense
 * pour le calcul). Une étape d'historique. */
int  es_vector_erase_intersection(es_engine* e, int layer_id, float cx, float cy, float tolerance_px);
/* Aide à l'ombrage : nouveau calque en mode produit, au-dessus de source_layer_id, portant l'ombre de son encrage
 * pour une lumière venant de (light_dir_x, light_dir_y) en pixels de toile. distance_px : 1 à 96. argb : couleur
 * droite, alpha = force. Renvoie l'identifiant du calque créé ou une erreur négative. */
int  es_shading_pass(es_engine* e, int source_layer_id, float light_dir_x, float light_dir_y, int distance_px,
                     uint32_t argb);
int  es_export_svg(es_engine* e, const char* path, int flags);
int  es_import_svg_layer(es_engine* e, const char* path);

/* 2026-12-28, atelier à deux hors ligne (specs/evolutions/23). `peer_dir` : dossier de document d'une copie du dessin
   ouvert (archive extraite). Ce que le pair a changé depuis la séparation arrive en calques ajoutés ; aucun calque
   local n'est modifié. ES_ERR_ARGUMENT : dessins non apparentés ; ES_ERR_UNSUPPORTED : tailles de toile différentes ;
   ES_ERR_LIMIT : trop de calques (rien n'est écrit). `label` distingue les calques reçus (UTF-8, facultatif). */
typedef struct es_peer_merge_report {
    int32_t added;             /* nouveaux calques du pair */
    int32_t versions;          /* calques qu'il a modifiés, intacts en local : sa version, masquée */
    int32_t conflicts;         /* calques modifiés des deux côtés : sa version, masquée */
    int32_t removed_by_peer;   /* retraits non appliqués */
    int32_t skipped;           /* non repris (réglage, lien, masque, dossier, calque trop lourd) */
} es_peer_merge_report;
int es_doc_merge_peer(es_engine* e, const char* peer_dir, const char* label, es_peer_merge_report* out);

/* 2026-12-28, retoucher un trait passé (specs/evolutions/24). Écrit dans `dest_dir` une variante rejouée où le trait
   de l'étape `step` a sa couleur (`argb`, 0 = inchangée), son rayon (`base_radius` <= 0 = inchangé) ou son opacité
   (`opacity` < 0 = inchangée) modifiés ; le document ouvert ne change pas. Renvoie le nombre d'opérations suivantes
   qui dépendent des pixels et ont été recalculées (>= 0). ES_ERR_ARGUMENT : l'étape n'est pas un trait ;
   ES_ERR_UNSUPPORTED : un retrait après coup ou une reprise de ce calque fige l'ancien trait. */
int es_history_restyle_fork(es_engine* e, int step, uint32_t argb, float base_radius, float opacity,
                            const char* dest_dir);

#ifdef __cplusplus
}
#endif

#endif /* ESQUISSE_ENGINE_H */
