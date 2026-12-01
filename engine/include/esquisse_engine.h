/* API C publique du moteur Esquisse. Référence : docs/architecture.md §3 et §9.
 * Révision du 29 nov. 2026 : suite à la décision D5, le trait reçoit des échantillons BRUTS (écran),
 * le moteur fait lui-même le filtrage et la pression (engine/src/input).
 *
 * Thread : toutes les fonctions se font sur un seul thread (le thread GL sur Android),
 * sauf es_mem_stats_get, lisible depuis n'importe quel thread.
 * Codes de retour : 0 = succès, négatif = erreur. Aucune exception C++ ne traverse cette API. */
#ifndef ESQUISSE_ENGINE_H
#define ESQUISSE_ENGINE_H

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
    ES_ERR_STATE = -6          /* appel dans le mauvais état (pas de document, pas de rendu prêt...) */
};

enum { ES_BRUSH_PENCIL = 0, ES_BRUSH_PEN = 1, ES_BRUSH_BRUSH = 2, ES_BRUSH_ERASER = 3 };
/* v2 : Produit, Superposition (Screen), Incrustation (Overlay), Assombrir, Éclaircir. */
enum { ES_BLEND_NORMAL = 0, ES_BLEND_MULTIPLY = 1, ES_BLEND_SCREEN = 2, ES_BLEND_OVERLAY = 3,
       ES_BLEND_DARKEN = 4, ES_BLEND_LIGHTEN = 5 };
/* v2 : brosses du mode Carnet. ES_BRUSH_PENCIL..ERASER gardent leurs valeurs. */
enum { ES_BRUSH_MARKER = 4,      /* feutre fin */
       ES_BRUSH_SOFT = 5,        /* pinceau doux */
       ES_BRUSH_WATERCOLOR = 6,  /* aquarelle / lavis : mélange pigmentaire à la fusion */
       ES_BRUSH_SMUDGE = 7 };    /* estompe : brosse à mélange (RenderBackend::stampDirect) */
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
int  es_layer_set_props(es_engine* e, int id, float opacity, int blend_mode, int visible, int alpha_lock, int clip);

/* --- Trait -------------------------------------------------------------------------------------- */
/* view_screen_to_canvas : matrice 3×3 ligne par ligne. color : 0xAARRGGBB, A ignoré. */
int  es_stroke_begin(es_engine* e, int brush, float base_radius, uint32_t color, float opacity,
                     uint64_t seed, const float view_screen_to_canvas[9], const es_raw_sample* first);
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

/* --- Rendu (contexte GL courant sur Android) ------------------------------------------------ */
int  es_gl_init(es_engine* e);                      /* (re)crée les ressources du rendu et y recharge le document */
void es_gl_release(es_engine* e);                   /* vide les relectures puis libère le rendu */
/* view_canvas_to_screen : matrice 3×3 ligne par ligne. predicted : échantillons prédits, écran seulement. */
void es_render_front(es_engine* e, const float view_canvas_to_screen[9], const es_raw_sample* predicted, int n);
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
int  es_layer_count(es_engine* e);
int  es_layer_get(es_engine* e, int index, es_layer_info* out);   /* index 0 = calque du bas */
int  es_layer_move(es_engine* e, int id, int new_index);
int  es_layer_set_name(es_engine* e, int id, const char* utf8);
/* Miniature du calque (RGBA8 non prémultiplié, côté max max_side) ; out >= max_side² × 4 octets. */
int  es_layer_thumbnail(es_engine* e, int id, int max_side, uint8_t* out, int* out_w, int* out_h);
/* v2 : tous les modes ES_BLEND_* sont acceptés, au-dessus comme au-dessous du calque actif (mode final, §6.1).
   alpha_lock et clip sont effectifs. */

/* --- Options de trait --------------------------------------------------------------------------- */
int  es_set_symmetry(es_engine* e, int mode, float cx, float cy, int radial_count);  /* centre en px de toile */
/* string_pull_dp : corde tirée (0 = désactivée) ; quickshape : redresser ligne/arc/ellipse après 450 ms d'appui */
int  es_set_input_options(es_engine* e, float string_pull_dp, int quickshape);
/* Mode ombrage : au doigt (sans inclinaison réelle), les échantillons reçoivent l'inclinaison virtuelle tilt_rad
   (0 < tilt_rad <= pi/2, défaut conseillé 1,05 ≈ 60°) et un azimut simulé le long du trait ; les brosses à réponse
   à l'inclinaison (crayon, pinceau doux, estompe) couchent alors la mine. Un stylet incliné n'est pas modifié. */
int  es_set_shading(es_engine* e, int on, float tilt_rad);

/* --- Affichage ---------------------------------------------------------------------------------- */
int  es_set_present_options(es_engine* e, uint32_t paper_color, float paper_grain, int grayscale,
                            int grid, float grid_spacing, uint32_t grid_color);

/* --- Pipette et loupe --------------------------------------------------------------------------- */
/* Couleur affichée (calques visibles + papier) au point de toile ; 0xAARRGGBB. */
int  es_pick_color(es_engine* e, float cx, float cy, uint32_t* out_argb);
/* Pavé RGBA8 non prémultiplié de l'image affichée (w × h × 4 octets), hors toile = couleur d'espace de travail. */
int  es_read_composite_patch(es_engine* e, int x, int y, int w, int h, uint8_t* out);

/* --- Remplissage --------------------------------------------------------------------------------- */
/* tolerance 0..1 ; gap_px : fermeture des petits interstices ; reference_all : référence = image composée
   (sinon calque actif). Écrit dans le calque actif, entrée d'historique et FILL au journal. */
int  es_fill(es_engine* e, float cx, float cy, uint32_t argb, float tolerance, int gap_px, int reference_all);

/* --- Import d'image ------------------------------------------------------------------------------ */
/* Nouveau calque au-dessus de l'actif ; image RGBA8 non prémultipliée ajustée à la toile ;
   ES_IMPORT_EXTRACT_LINE : alpha = encre (1 − luminance, avec seuil) pour coloriser dessous. Fichier gardé dans
   assets/ pour le rejeu. Renvoie l'id du calque. */
int  es_import_image(es_engine* e, const uint8_t* rgba, int w, int h, int mode);

/* --- Fichiers ------------------------------------------------------------------------------------ */
int  es_export_ora(es_engine* e, const char* path);
int  es_export_png(es_engine* e, const char* path, int with_paper);   /* image aplatie, en flux */
int  es_export_jpg(es_engine* e, const char* path, int quality);      /* aplatie sur le papier */
/* Crée un nouveau document dans dest_dir à partir d'un fichier ; avertissements séparés par '\n'. */
int  es_import_document(const char* src_path, const char* dest_dir, int canvas_max_side,
                        char* warnings, int warnings_size);           /* .ora ou .psd, selon l'extension */

/* --- Rendu hors écran (miniatures, PDF) ---------------------------------------------------------- */
/* Bande de l'image aplatie sur le papier, à l'échelle scale, lignes [y0, y0 + h) de l'image mise à l'échelle. */
int  es_export_band(es_engine* e, float scale, int y0, int h, uint8_t* out_rgba);
int  es_render_thumbnail(es_engine* e, int max_side, uint8_t* out, int* out_w, int* out_h);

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

/* --- Stabilisation (v2.2, 29 nov. 2026) ------------------------------------------------------------ */
/* amount 0..1 : 0 = trait brut (seul le filtrage minimal anti-tremblement), 1 = encrage très lissé. Règle d'un seul
   curseur l'ensemble lissage / corde tirée / suppression des tremblements (specs/fonctionnalites.md §1 « Réglage de
   stabilisation »). Enregistré dans STROKE_BEGIN pour un rejeu exact. */
int  es_set_stabilization(es_engine* e, float amount);

/* QuickShape (v2.2) : pendant l'appui maintenu qui a redressé la forme, les échantillons suivants l'éditent
   (déplacer l'extrémité d'une ligne, rayon/orientation d'une ellipse) au lieu de tracer ; un second doigt posé
   pendant ce maintien contraint la forme (ligne à 15°, cercle parfait, carré). Le second doigt est signalé par : */
int  es_stroke_constrain(es_engine* e, int constrained);

/* --- Travail de fond (v2.1, 29 nov. 2026) ------------------------------------------------------- */
/* À appeler sur le thread de rendu quand rien ne se dessine (après un trait, au calme) : relève les relectures
   prêtes, range les tuiles dans l'historique, compresse et écrit ce qui doit l'être, par petites tranches, sans
   dépasser budget_us microsecondes. Renvoie 1 s'il reste du travail, 0 sinon. */
int  es_idle(es_engine* e, int budget_us);

/* --- QuickShape en direct (v2.4) ------------------------------------------------------------------ */
/* Immobilité (ms) après avoir tracé pour que la forme soit reconnue : une seule valeur pour le moteur et l'appli. */
enum { ES_QUICKSHAPE_HOLD_MS = 1000 };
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
int  es_selection_all(es_engine* e);
int  es_selection_invert(es_engine* e);                      /* sans sélection : sélection vide */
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
   contenu soulevé dessiné par-dessus, en mode Normal et pleine opacité (comme le calque actif dans l'affichage du
   moteur), au-dessus du dessous et du calque actif, sous les calques supérieurs (au-dessus de tout en mode final).
   commit calcule le résultat sur le CPU, par tuile (bilinéaire prémultiplié, pré-filtre en boîte sous l'échelle 0,5,
   translation entière = copie exacte), puis une étape d'historique ; une matrice identité équivaut à cancel. */
int  es_transform_begin(es_engine* e);
int  es_transform_update(es_engine* e, const float m[6]);
int  es_transform_commit(es_engine* e);
int  es_transform_cancel(es_engine* e);
int  es_transform_active(es_engine* e);                      /* 1 si une transformation est en cours, sinon 0 */

/* --- Profil d'appareil (évolution 17, phase 1, 1er déc. 2026) ------------------------------------- */
/* Budgets du travail de fond (relectures, historique), réglés une fois par appareil. Sans appel, le moteur garde
   ses valeurs d'origine : pbo_ring 8, readback_per_frame 2, readback_high_water 96, undo_ram_bytes 8 Mo.
   worker_buffers (phase 3) et gpu_undo_tiles (phase 4) sont mémorisés mais SANS EFFET pour l'instant. */
typedef struct {
    uint32_t pbo_ring;            /* 4..32 : emplacements de relecture du rendu */
    uint32_t readback_per_frame;  /* 1..8 : tuiles rangées par image hors trait */
    uint32_t readback_high_water; /* 16..512 : file de relectures au-delà de laquelle on range plus vite */
    uint32_t undo_ram_bytes;      /* 4 Mo..128 Mo : historique en RAM avant passage au disque */
    uint32_t worker_buffers;      /* 0 = pas de thread (phase 3, sans effet) */
    uint32_t gpu_undo_tiles;      /* 0 = désactivé (phase 4, sans effet) */
} es_perf_profile;
/* À appeler avant es_gl_init (l'anneau de relecture est alloué à l'init) : ES_ERR_STATE sinon. Les valeurs hors
   bornes sont ramenées dans l'intervalle, sans erreur. */
int  es_set_perf_profile(es_engine* e, const es_perf_profile* p);
/* Micro-banc : compresse `tiles` tuiles synthétiques 256×256×4 (mi-trait, mi-vide) en LZ4 et renvoie la durée en
   microsecondes (0 si tiles <= 0). Ne dépend d'aucun moteur ; appelable depuis n'importe quel thread. */
int  es_bench_lz4(int tiles);

#ifdef __cplusplus
}
#endif

#endif /* ESQUISSE_ENGINE_H */
