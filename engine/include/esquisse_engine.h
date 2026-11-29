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
enum { ES_BLEND_NORMAL = 0, ES_BLEND_MULTIPLY = 1 };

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

/* --- Rendu (contexte GL courant sur Android) ------------------------------------------------ */
int  es_gl_init(es_engine* e);                      /* (re)crée les ressources du rendu et y recharge le document */
void es_gl_release(es_engine* e);                   /* vide les relectures puis libère le rendu */
/* view_canvas_to_screen : matrice 3×3 ligne par ligne. predicted : échantillons prédits, écran seulement. */
void es_render_front(es_engine* e, const float view_canvas_to_screen[9], const es_raw_sample* predicted, int n);
void es_render_full(es_engine* e, const float view_canvas_to_screen[9]);

/* --- Mémoire ----------------------------------------------------------------------------------- */
void es_trim(es_engine* e, int level);              /* 1 = RUNNING_LOW, 2 = RUNNING_CRITICAL (§4.4) */
void es_mem_stats_get(const es_engine* e, es_mem_stats* out);

#ifdef __cplusplus
}
#endif

#endif /* ESQUISSE_ENGINE_H */
