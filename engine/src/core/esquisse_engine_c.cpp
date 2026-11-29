#include "esquisse_engine.h"

#include <cmath>
#include <cstring>
#include <memory>
#include <new>

#include "core/Engine.hpp"
#include "core/RenderBackend.hpp"
#include "tiles/TileConstants.hpp"

struct es_engine {
    std::unique_ptr<esquisse::Engine> impl;
};

namespace {

bool isValidConfig(const es_config* cfg) noexcept {
    if (cfg == nullptr) {
        return false;
    }
    if (cfg->budget_bytes == 0 || cfg->canvas_w == 0 || cfg->canvas_h == 0) {
        return false;
    }
    const std::uint64_t tilesX = (static_cast<std::uint64_t>(cfg->canvas_w) + esquisse::kTileWidth - 1u) /
                                 esquisse::kTileWidth;
    const std::uint64_t tilesY = (static_cast<std::uint64_t>(cfg->canvas_h) + esquisse::kTileHeight - 1u) /
                                 esquisse::kTileHeight;
    if (tilesX > 0xFFFFu || tilesY > 0xFFFFu) {
        return false;
    }
    if (!std::isfinite(cfg->dp_per_px) || cfg->dp_per_px <= 0.0f) {
        return false;
    }
    return true;
}

template <typename Fn>
int guardCall(es_engine* e, Fn&& fn) noexcept {
    if (e == nullptr || !e->impl) {
        return ES_ERR_ARGUMENT;
    }
    try {
        return fn(*e->impl);
    } catch (const std::bad_alloc&) {
        return ES_ERR_MEMORY;
    } catch (...) {
        return ES_ERR_STATE;
    }
}

} // namespace

extern "C" {

es_engine* es_engine_create(const es_config* cfg, void* render_backend) {
    if (!isValidConfig(cfg) || render_backend == nullptr) {
        return nullptr;
    }
    try {
        auto* backend = static_cast<esquisse::RenderBackend*>(render_backend);
        auto wrapper = std::make_unique<es_engine>();
        wrapper->impl = std::make_unique<esquisse::Engine>(*cfg, backend);
        return wrapper.release();
    } catch (...) {
        return nullptr;
    }
}

void es_engine_destroy(es_engine* e) {
    delete e;
}

int es_doc_open(es_engine* e, const char* dir) {
    return guardCall(e, [dir](esquisse::Engine& eng) { return eng.openDocument(dir); });
}

int es_doc_checkpoint(es_engine* e) {
    return guardCall(e, [](esquisse::Engine& eng) { return eng.checkpoint(); });
}

int es_doc_close(es_engine* e) {
    return guardCall(e, [](esquisse::Engine& eng) { return eng.closeDocument(); });
}

int es_layer_add(es_engine* e, int index) {
    return guardCall(e, [index](esquisse::Engine& eng) { return eng.addLayer(index); });
}

int es_layer_remove(es_engine* e, int id) {
    return guardCall(e, [id](esquisse::Engine& eng) { return eng.removeLayer(id); });
}

int es_layer_set_active(es_engine* e, int id) {
    return guardCall(e, [id](esquisse::Engine& eng) { return eng.setActiveLayer(id); });
}

int es_layer_set_props(es_engine* e, int id, float opacity, int blend_mode,
                       int visible, int alpha_lock, int clip) {
    return guardCall(e, [=](esquisse::Engine& eng) {
        return eng.setLayerProps(id, opacity, blend_mode, visible != 0, alpha_lock != 0, clip != 0);
    });
}

int es_stroke_begin(es_engine* e, int brush, float base_radius, uint32_t color, float opacity,
                    uint64_t seed, const float view_screen_to_canvas[9], const es_raw_sample* first) {
    return guardCall(e, [=](esquisse::Engine& eng) {
        return eng.beginStroke(brush, base_radius, color, opacity, seed, view_screen_to_canvas, first);
    });
}

int es_stroke_add(es_engine* e, const es_raw_sample* samples, int n) {
    return guardCall(e, [=](esquisse::Engine& eng) { return eng.addStrokeSamples(samples, n); });
}

int es_stroke_cancel(es_engine* e) {
    return guardCall(e, [](esquisse::Engine& eng) { return eng.cancelStroke(); });
}

int es_stroke_end(es_engine* e) {
    return guardCall(e, [](esquisse::Engine& eng) { return eng.endStroke(); });
}

int es_undo(es_engine* e) {
    return guardCall(e, [](esquisse::Engine& eng) { return eng.undo(); });
}

int es_redo(es_engine* e) {
    return guardCall(e, [](esquisse::Engine& eng) { return eng.redo(); });
}

int es_gl_init(es_engine* e) {
    return guardCall(e, [](esquisse::Engine& eng) { return eng.glInit(); });
}

void es_gl_release(es_engine* e) {
    if (e == nullptr || !e->impl) {
        return;
    }
    try {
        e->impl->glRelease();
    } catch (...) {
    }
}

void es_render_front(es_engine* e, const float view_canvas_to_screen[9],
                     const es_raw_sample* predicted, int n) {
    if (e == nullptr || !e->impl) {
        return;
    }
    try {
        e->impl->renderFront(view_canvas_to_screen, predicted, n);
    } catch (...) {
    }
}

void es_render_full(es_engine* e, const float view_canvas_to_screen[9]) {
    if (e == nullptr || !e->impl) {
        return;
    }
    try {
        e->impl->renderFull(view_canvas_to_screen);
    } catch (...) {
    }
}

void es_trim(es_engine* e, int level) {
    if (e == nullptr || !e->impl) {
        return;
    }
    try {
        e->impl->trim(level);
    } catch (...) {
    }
}

void es_mem_stats_get(const es_engine* e, es_mem_stats* out) {
    if (out == nullptr) {
        return;
    }
    if (e == nullptr || !e->impl) {
        std::memset(out, 0, sizeof(*out));
        return;
    }
    e->impl->memStats(out);
}

} // extern "C"
