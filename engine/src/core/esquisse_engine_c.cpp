#include "esquisse_engine.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>
#include <new>
#include <set>
#include <string>

#include <chrono>
#include <vector>

#include "brush/BrushPreview.hpp"
#include "core/Engine.hpp"
#include "input/Calibration.hpp"
#include "selection/GuidedFlats.hpp"
#include "core/RenderBackend.hpp"
#include "doc/SheetRasterSource.hpp"
#include "lz4/lz4.h"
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

template <typename Fn>
int guardFree(Fn&& fn) noexcept {
    try {
        return fn();
    } catch (const std::bad_alloc&) {
        return ES_ERR_MEMORY;
    } catch (...) {
        return ES_ERR_STATE;
    }
}

int copyBytes(const void* data, std::size_t size, std::uint8_t* out, std::size_t capacity,
              std::size_t* out_len) noexcept {
    *out_len = size;
    if (out == nullptr) {
        return ES_OK;
    }
    if (capacity < size) {
        return ES_ERR_ARGUMENT;
    }
    std::memcpy(out, data, size);
    return ES_OK;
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

int es_layer_set_mask(es_engine* e, int id, int from_selection) {
    return guardCall(e, [&](esquisse::Engine& eng) { return eng.setLayerMask(id, from_selection != 0); });
}

int es_layer_has_mask(es_engine* e, int id) {
    return guardCall(e, [&](esquisse::Engine& eng) { return eng.hasLayerMask(id); });
}

int es_layer_add_linked_raster(es_engine* e, int source_id, int index) {
    return guardCall(e, [&](esquisse::Engine& eng) { return eng.addLinkedRasterLayer(source_id, index); });
}

int es_layer_get_linked_raster_source(es_engine* e, int id) {
    return guardCall(e, [&](esquisse::Engine& eng) { return eng.linkedRasterSource(id); });
}

int es_layer_detach_linked_raster(es_engine* e, int id) {
    return guardCall(e, [&](esquisse::Engine& eng) { return eng.detachLinkedRasterLayer(id); });
}

int es_layer_add_sheet_link(es_engine* e, const char* sheet_dir_name, int source_layer_id, int index) {
    if (sheet_dir_name == nullptr) return ES_ERR_ARGUMENT;
    return guardCall(e, [&](esquisse::Engine& eng) {
        return eng.addSheetRasterLink(sheet_dir_name, source_layer_id, index);
    });
}

int es_layer_get_sheet_link(es_engine* e, int id, char* sheet, int capacity, int* readable) {
    if (sheet == nullptr || capacity <= 0 || readable == nullptr) return ES_ERR_ARGUMENT;
    return guardCall(e, [&](esquisse::Engine& eng) -> int {
        std::string name;
        bool ok = false;
        const int source = eng.sheetRasterLink(id, name, ok);
        if (source < 0) return source;
        if (name.size() >= static_cast<std::size_t>(capacity)) return ES_ERR_ARGUMENT;
        std::memcpy(sheet, name.c_str(), name.size() + 1);
        *readable = ok ? 1 : 0;
        return source;
    });
}

int es_sheet_linkable_layers(const char* dir, es_linkable_layer* out, int capacity) {
    if (dir == nullptr || out == nullptr || capacity < 0) return ES_ERR_ARGUMENT;
    try {
        esquisse::DocState state;
        if (esquisse::loadDocState(dir, state) != esquisse::DocStatus::Ok) return ES_ERR_IO;
        int count = 0;
        int rank = 0;
        for (const auto& layer : state.layers) {
            if (layer.isGroup()) continue;
            ++rank;
            if (!esquisse::SheetRasterSource::linkable(layer) || count >= capacity) continue;
            auto& entry = out[count++];
            entry.id = static_cast<int>(layer.id);
            entry.rank = rank;
            std::size_t length = std::min(layer.name.size(), sizeof(entry.name) - 1);
            // Pas de caractère UTF-8 coupé.
            while (length > 0 && length < layer.name.size() && (layer.name[length] & 0xC0) == 0x80) --length;
            std::memcpy(entry.name, layer.name.data(), length);
            entry.name[length] = '\0';
        }
        return count;
    } catch (const std::bad_alloc&) {
        return ES_ERR_MEMORY;
    } catch (...) {
        return ES_ERR_STATE;
    }
}

int es_sheet_dependencies(const char* dir, char* out, int capacity) {
    if (dir == nullptr || out == nullptr || capacity <= 0) return ES_ERR_ARGUMENT;
    try {
        esquisse::DocState state;
        if (esquisse::loadDocState(dir, state) != esquisse::DocStatus::Ok) return ES_ERR_IO;
        std::set<std::string> sheets;
        for (const auto& layer : state.layers) {
            if (layer.linked_sheet_layer != 0) sheets.insert(layer.linked_sheet_id);
        }
        std::string joined;
        for (const auto& sheet : sheets) {
            if (!joined.empty()) joined += '\n';
            joined += sheet;
        }
        if (joined.size() >= static_cast<std::size_t>(capacity)) return ES_ERR_LIMIT;
        std::memcpy(out, joined.c_str(), joined.size() + 1);
        return static_cast<int>(sheets.size());
    } catch (const std::bad_alloc&) {
        return ES_ERR_MEMORY;
    } catch (...) {
        return ES_ERR_STATE;
    }
}

int es_layer_set_raster_affine(es_engine* e, int id, const float matrix[6]) {
    return guardCall(e, [&](esquisse::Engine& eng) -> int {
        if (matrix == nullptr) return ES_ERR_ARGUMENT;
        std::array<float, 6> values{};
        std::copy_n(matrix, values.size(), values.begin());
        return eng.setLayerRasterAffine(id, values);
    });
}

int es_layer_get_raster_affine(es_engine* e, int id, float matrix[6]) {
    return guardCall(e, [&](esquisse::Engine& eng) -> int {
        if (matrix == nullptr) return ES_ERR_ARGUMENT;
        std::array<float, 6> values{};
        const int result = eng.layerRasterAffine(id, values);
        if (result == ES_OK) std::copy(values.begin(), values.end(), matrix);
        return result;
    });
}

int es_layer_set_visibility(es_engine* e, const uint32_t* ids, const uint8_t* visible, int count) {
    return guardCall(e, [=](esquisse::Engine& eng) -> int {
        if (count < 0 || count > 65535 || (count > 0 && (ids == nullptr || visible == nullptr))) {
            return ES_ERR_ARGUMENT;
        }
        std::map<std::uint32_t, bool> values;
        for (int i = 0; i < count; ++i) {
            if (ids[i] == 0 || visible[i] > 1 || !values.emplace(ids[i], visible[i] != 0).second) {
                return ES_ERR_ARGUMENT;
            }
        }
        return eng.setLayerVisibility(values);
    });
}

int es_layer_set_props(es_engine* e, int id, float opacity, int blend_mode,
                       int visible, int alpha_lock, int clip) {
    return guardCall(e, [=](esquisse::Engine& eng) {
        return eng.setLayerProps(id, opacity, blend_mode, visible != 0, alpha_lock != 0, clip != 0);
    });
}

int es_layer_set_group_hidden(es_engine* e, const int32_t* layer_ids, int count) {
    return guardCall(e, [=](esquisse::Engine& eng) { return eng.setGroupHiddenLayers(layer_ids, count); });
}

int es_stroke_begin(es_engine* e, int brush, float base_radius, uint32_t color, float opacity,
                    uint64_t seed, const float view_screen_to_canvas[9], const es_raw_sample* first) {
    return guardCall(e, [=](esquisse::Engine& eng) {
        return eng.beginStroke(brush, base_radius, color, opacity, seed, view_screen_to_canvas, first);
    });
}

int es_stroke_begin_custom(es_engine* e, int brush, float base_radius, uint32_t color, float opacity,
                           uint64_t seed, const float view_screen_to_canvas[9], const es_raw_sample* first,
                           const es_brush_overrides* overrides) {
    return guardCall(e, [=](esquisse::Engine& eng) {
        return eng.beginStroke(brush, base_radius, color, opacity, seed, view_screen_to_canvas, first, overrides);
    });
}

int es_stroke_begin_wet(es_engine* e, int brush, float base_radius, uint32_t color, float opacity,
                        uint64_t seed, const float view_screen_to_canvas[9], const es_raw_sample* first,
                        const es_brush_overrides* overrides, float wet_pickup) {
    return guardCall(e, [=](esquisse::Engine& eng) {
        return eng.beginStroke(brush, base_radius, color, opacity, seed, view_screen_to_canvas, first, overrides, wet_pickup);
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

int es_history_state(es_engine* e) {
    return guardCall(e, [](esquisse::Engine& eng) { return eng.historyState(); });
}

int64_t es_history_top_id(es_engine* e) {
    return (e != nullptr && e->impl) ? static_cast<int64_t>(e->impl->historyTopId()) : 0;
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
    es_render_front_with_tip(e, view_canvas_to_screen, predicted, n, nullptr);
}

int es_render_front_with_tip(es_engine* e, const float view_canvas_to_screen[9],
                             const es_raw_sample* predicted, int n, float out_tip_xy[2]) {
    if (e == nullptr || !e->impl) {
        return 0;
    }
    try {
        return e->impl->renderFront(view_canvas_to_screen, predicted, n, out_tip_xy) ? 1 : 0;
    } catch (...) {
        return 0;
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

int es_idle(es_engine* e, int budget_us) {
    return guardCall(e, [budget_us](esquisse::Engine& eng) { return eng.idle(budget_us); });
}

int es_set_experiments(es_engine* e, uint32_t flags) {
    return guardCall(e, [flags](esquisse::Engine& eng) { return eng.setExperiments(flags); });
}

int es_set_perf_profile(es_engine* e, const es_perf_profile* p) {
    if (p == nullptr) {
        return ES_ERR_ARGUMENT;
    }
    const es_perf_profile copy = *p;
    return guardCall(e, [copy](esquisse::Engine& eng) { return eng.setPerfProfile(copy); });
}

int es_bench_lz4(int tiles) {
    if (tiles <= 0) {
        return 0;
    }
    try {
        constexpr std::size_t kBytes = esquisse::kTileBytes;
        // Tuile synthétique : moitié haute en dégradés bruités (trait), moitié basse vide, comme une tuile de dessin.
        std::vector<std::uint8_t> src(kBytes, 0);
        std::uint32_t rng = 12345u;
        for (std::size_t i = 0; i < kBytes / 2; ++i) {
            rng = rng * 1664525u + 1013904223u;
            src[i] = static_cast<std::uint8_t>((rng >> 24) ^ (i >> 3));
        }
        std::vector<char> dst(static_cast<std::size_t>(LZ4_compressBound(static_cast<int>(kBytes))));
        long long sink = 0;
        const auto t0 = std::chrono::steady_clock::now();
        for (int t = 0; t < tiles; ++t) {
            src[0] = static_cast<std::uint8_t>(t);   // une tuile différente à chaque tour
            sink += LZ4_compress_default(reinterpret_cast<const char*>(src.data()), dst.data(),
                                         static_cast<int>(kBytes), static_cast<int>(dst.size()));
        }
        const auto t1 = std::chrono::steady_clock::now();
        if (sink < 0) {
            return 0;
        }
        const long long us = std::chrono::duration_cast<std::chrono::microseconds>(t1 - t0).count();
        return us > 2000000000ll ? 2000000000 : static_cast<int>(us);
    } catch (...) {
        return 0;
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

/* ===================================== v2 (29 nov. 2026) ===================================== */

int es_layer_count(es_engine* e) {
    return guardCall(e, [](esquisse::Engine& eng) { return eng.layerCount(); });
}

int es_layer_get(es_engine* e, int index, es_layer_info* out) {
    return guardCall(e, [=](esquisse::Engine& eng) { return eng.getLayerInfo(index, out); });
}

int es_layer_move(es_engine* e, int id, int new_index) {
    return guardCall(e, [=](esquisse::Engine& eng) { return eng.moveLayer(id, new_index); });
}

int es_layer_set_name(es_engine* e, int id, const char* utf8) {
    return guardCall(e, [=](esquisse::Engine& eng) { return eng.setLayerName(id, utf8); });
}

int es_layer_thumbnail(es_engine* e, int id, int max_side, uint8_t* out, int* out_w, int* out_h) {
    return guardCall(e, [=](esquisse::Engine& eng) {
        return eng.layerThumbnail(id, max_side, out, out_w, out_h);
    });
}

int es_set_symmetry(es_engine* e, int mode, float cx, float cy, int radial_count) {
    return guardCall(e, [=](esquisse::Engine& eng) {
        return eng.setSymmetry(mode, cx, cy, radial_count);
    });
}

int es_set_symmetry_organic(es_engine* e, float amount) {
    return guardCall(e, [=](esquisse::Engine& eng) {
        return eng.setSymmetryOrganic(amount);
    });
}

int es_layer_set_relief(es_engine* e, int id, int enabled) {
    return guardCall(e, [=](esquisse::Engine& eng) { return eng.setLayerRelief(id, enabled != 0); });
}

int es_layer_get_relief(es_engine* e, int id) {
    return guardCall(e, [=](esquisse::Engine& eng) { return eng.layerRelief(id); });
}

int es_set_fill_under(es_engine* e, int px) {
    return guardCall(e, [=](esquisse::Engine& eng) {
        return eng.setFillUnder(px);
    });
}

int es_set_input_options(es_engine* e, float string_pull_dp, int quickshape) {
    return guardCall(e, [=](esquisse::Engine& eng) {
        return eng.setInputOptions(string_pull_dp, quickshape != 0);
    });
}

int es_set_shading(es_engine* e, int on, float tilt_rad) {
    return guardCall(e, [=](esquisse::Engine& eng) {
        return eng.setShading(on != 0, tilt_rad);
    });
}

int es_set_stabilization(es_engine* e, float amount) {
    return guardCall(e, [=](esquisse::Engine& eng) {
        return eng.setStabilization(amount);
    });
}

int es_set_sim_speed(es_engine* e, float min_dp_per_ms, float range_dp_per_ms) {
    return guardCall(e, [=](esquisse::Engine& eng) {
        return eng.setSimSpeed(min_dp_per_ms, range_dp_per_ms);
    });
}

int es_calibrate_input(const es_raw_sample* steady, int n_steady, const es_raw_sample* varied, int n_varied,
                       float dp_per_px, es_calibration* out) {
    if (out == nullptr || n_steady < 0 || n_varied < 0 || (n_steady > 0 && steady == nullptr) ||
        (n_varied > 0 && varied == nullptr) || !(dp_per_px > 0.0f)) {
        return ES_ERR_ARGUMENT;
    }
    *out = es_calibration{};
    try {
        const auto convert = [](const es_raw_sample* s, int n) {
            std::vector<esquisse::RawSample> v;
            v.reserve(static_cast<std::size_t>(n));
            for (int i = 0; i < n; ++i) {
                v.push_back({s[i].sx, s[i].sy, s[i].t_ms, s[i].pressure, s[i].touch_major, s[i].tilt,
                             s[i].orientation});
            }
            return v;
        };
        const esquisse::CalibrationResult r =
            esquisse::calibrateInput(convert(steady, n_steady), convert(varied, n_varied), dp_per_px);
        out->has_stabilization = r.hasStabilization ? 1 : 0;
        out->stabilization_pct = r.stabilizationPct;
        out->residual_raw_dp = r.residualRawDp;
        out->residual_chosen_dp = r.residualChosenDp;
        out->has_pressure = r.hasPressure ? 1 : 0;
        out->pressure_min = r.pressureMin;
        out->pressure_max = r.pressureMax;
        out->has_speed = r.hasSpeed ? 1 : 0;
        out->speed_min_dp_per_ms = r.speedMinDpPerMs;
        out->speed_range_dp_per_ms = r.speedRangeDpPerMs;
    } catch (const std::bad_alloc&) {
        return ES_ERR_MEMORY;
    } catch (...) {
        return ES_ERR_ARGUMENT;
    }
    return ES_OK;
}

int es_stroke_constrain(es_engine* e, int constrained) {
    return guardCall(e, [=](esquisse::Engine& eng) {
        return eng.strokeConstrain(constrained != 0);
    });
}

int es_stroke_shape_state(es_engine* e) {
    return (e != nullptr && e->impl) ? e->impl->strokeShapeState() : 0;
}

int es_set_present_options(es_engine* e, uint32_t paper_color, float paper_grain, int display_flags,
                           int grid, float grid_spacing, uint32_t grid_color) {
    return guardCall(e, [=](esquisse::Engine& eng) {
        return eng.setPresentOptions(paper_color, paper_grain, (display_flags & ES_PRESENT_GRAYSCALE) != 0,
                                     grid, grid_spacing, grid_color,
                                     (display_flags & ES_PRESENT_NEGATIVE) != 0);
    });
}

int es_pick_color(es_engine* e, float cx, float cy, uint32_t* out_argb) {
    return guardCall(e, [=](esquisse::Engine& eng) { return eng.pickColor(cx, cy, out_argb); });
}

int es_pick_color_layer(es_engine* e, float cx, float cy, int layer_id, uint32_t* out_argb) {
    return guardCall(e, [=](esquisse::Engine& eng) { return eng.pickColorLayer(cx, cy, layer_id, out_argb); });
}

int es_read_composite_patch(es_engine* e, int x, int y, int w, int h, uint8_t* out) {
    return guardCall(e, [=](esquisse::Engine& eng) { return eng.readCompositePatch(x, y, w, h, out); });
}

int es_generate_guided_flats(es_engine* e, int reference_id, const int32_t* marks, int count, int gapPx) {
    return guardCall(e, [&](esquisse::Engine& eng) -> int {
        if (marks == nullptr || count <= 0 || count > 255) {
            return ES_ERR_ARGUMENT;
        }
        std::vector<esquisse::FlatSeed> seeds;
        seeds.reserve(static_cast<std::size_t>(count));
        std::array<std::uint32_t, 256> palette{};
        for (int i = 0; i < count; ++i) {
            if (marks[3 * i] < 0 || marks[3 * i + 1] < 0) {
                return ES_ERR_ARGUMENT;
            }
            const auto label = static_cast<std::uint8_t>(i + 1);
            seeds.push_back({static_cast<std::uint32_t>(marks[3 * i]),
                             static_cast<std::uint32_t>(marks[3 * i + 1]), label});
            palette[label] = static_cast<std::uint32_t>(marks[3 * i + 2]);
        }
        constexpr std::size_t workingBytes = 4u * 1024u * 1024u;
        return eng.generateGuidedFlats(reference_id, seeds, palette, workingBytes, gapPx);
    });
}

int es_recolor_flat(es_engine* e, int id, int label, uint32_t from_argb, uint32_t to_argb) {
    if (label < 1 || label > 255) return ES_ERR_ARGUMENT;
    return guardCall(e, [=](esquisse::Engine& eng) {
        return eng.recolorFlat(id, static_cast<std::uint8_t>(label), from_argb, to_argb);
    });
}

int es_fill(es_engine* e, float cx, float cy, uint32_t argb, float tolerance, int gap_px, int reference_all) {
    return guardCall(e, [=](esquisse::Engine& eng) {
        return eng.fill(cx, cy, argb, tolerance, gap_px, reference_all != 0);
    });
}

int es_import_image(es_engine* e, const uint8_t* rgba, int w, int h, int mode) {
    return guardCall(e, [=](esquisse::Engine& eng) { return eng.importImage(rgba, w, h, mode); });
}

int es_export_ora(es_engine* e, const char* path) {
    return guardCall(e, [=](esquisse::Engine& eng) { return eng.exportOra(path); });
}

int es_export_psd(es_engine* e, const char* path) {
    return guardCall(e, [=](esquisse::Engine& eng) { return eng.exportPsd(path); });
}

int es_export_png(es_engine* e, const char* path, int with_paper) {
    return guardCall(e, [=](esquisse::Engine& eng) { return eng.exportPng(path, with_paper != 0); });
}

int es_export_png_region_scaled(es_engine* e, const char* path, int left, int top, int right, int bottom,
                                int output_width, int output_height) {
    return guardCall(e, [&](esquisse::Engine& eng) -> int {
        if (output_width <= 0 || output_height <= 0) return ES_ERR_ARGUMENT;
        return eng.exportPngRegion(path, false, {left, top, right, bottom}, output_width, output_height);
    });
}

int es_export_png_region(es_engine* e, const char* path, int left, int top, int right, int bottom) {
    return guardCall(e, [=](esquisse::Engine& eng) {
        return eng.exportPngRegion(path, false, {left, top, right, bottom});
    });
}

int es_export_jpg(es_engine* e, const char* path, int quality) {
    return guardCall(e, [=](esquisse::Engine& eng) { return eng.exportJpg(path, quality); });
}

int es_import_document(const char* src_path, const char* dest_dir, int canvas_max_side,
                       char* warnings, int warnings_size) {
    try {
        return esquisse::Engine::importDocument(src_path, dest_dir, canvas_max_side, warnings, warnings_size);
    } catch (const std::bad_alloc&) {
        return ES_ERR_MEMORY;
    } catch (...) {
        return ES_ERR_STATE;
    }
}

int es_export_band(es_engine* e, float scale, int y0, int h, uint8_t* out_rgba) {
    return guardCall(e, [=](esquisse::Engine& eng) { return eng.exportBand(scale, y0, h, out_rgba); });
}

int es_render_thumbnail(es_engine* e, int max_side, uint8_t* out, int* out_w, int* out_h) {
    return guardCall(e, [=](esquisse::Engine& eng) {
        return eng.renderThumbnail(max_side, out, out_w, out_h);
    });
}

int es_thumbnail_step(es_engine* e, int max_side, int restart, int budget_us, uint8_t* out, int* out_w, int* out_h) {
    return guardCall(e, [=](esquisse::Engine& eng) {
        return eng.thumbnailStep(max_side, restart != 0, budget_us, out, out_w, out_h);
    });
}

int es_history_count(es_engine* e) {
    return guardCall(e, [](esquisse::Engine& eng) { return eng.historyCount(); });
}

int es_history_fork(es_engine* e, int step, const char* dest_dir) {
    return guardCall(e, [=](esquisse::Engine& eng) { return eng.historyFork(step, dest_dir); });
}

int es_history_preview(es_engine* e, int step, int max_side, uint8_t* out, int* out_w, int* out_h) {
    return guardCall(e, [=](esquisse::Engine& eng) {
        return eng.historyPreview(step, max_side, out, out_w, out_h);
    });
}

void es_history_preview_end(es_engine* e) {
    guardCall(e, [](esquisse::Engine& eng) { eng.historyPreviewEnd(); return 0; });
}

int es_history_markers(es_engine* e, es_history_marker* out, int max_count) {
    return guardCall(e, [=](esquisse::Engine& eng) {
        return eng.historyMarkers(out, max_count);
    });
}

int es_history_fork_layer(es_engine* e, int step, int layer_id) {
    return guardCall(e, [=](esquisse::Engine& eng) {
        return eng.historyForkLayer(step, layer_id);
    });
}

int es_doc_merge_peer(es_engine* e, const char* peer_dir, const char* label, es_peer_merge_report* out) {
    return guardCall(e, [&](esquisse::Engine& eng) { return eng.mergePeerDocument(peer_dir, label, out); });
}

int es_history_restyle_fork(es_engine* e, int step, uint32_t argb, float base_radius, float opacity,
                            const char* dest_dir) {
    return guardCall(e, [=](esquisse::Engine& eng) {
        return eng.historyRestyleFork(step, argb, base_radius, opacity, dest_dir);
    });
}

int es_history_stroke_at(es_engine* e, float x, float y, float tolerance) {
    return guardCall(e, [&](esquisse::Engine& eng) { return eng.historyStrokeAt(x, y, tolerance); });
}

int es_history_can_selective_undo(es_engine* e, int step) {
    return guardCall(e, [=](esquisse::Engine& eng) {
        return eng.historyCanSelectiveUndo(step);
    });
}

int es_history_selective_undo(es_engine* e, int step) {
    return guardCall(e, [=](esquisse::Engine& eng) {
        return eng.historySelectiveUndo(step);
    });
}

int es_history_step_layer(es_engine* e, int step) {
    return guardCall(e, [=](esquisse::Engine& eng) { return eng.historyStepLayer(step); });
}

int es_history_selective_fade(es_engine* e, int step, float keep) {
    return guardCall(e, [=](esquisse::Engine& eng) { return eng.historySelectiveUndo(step, keep); });
}

int es_history_selective_preview(es_engine* e, int step, float keep, int max_side, uint8_t* out, int* out_w,
                                 int* out_h) {
    return guardCall(e, [=](esquisse::Engine& eng) {
        return eng.historySelectivePreview(step, keep, max_side, out, out_w, out_h);
    });
}

int es_timelapse_set_hidden_layers(es_engine* e, const int32_t* layer_ids, int count) {
    return guardCall(e, [=](esquisse::Engine& eng) {
        return eng.setTimelapseHiddenLayers(layer_ids, count);
    });
}

int es_timelapse_open(es_engine* e, int max_side, int strokes_per_frame) {
    return guardCall(e, [=](esquisse::Engine& eng) {
        return eng.timelapseOpen(max_side, strokes_per_frame);
    });
}

int es_timelapse_open_range(es_engine* e, int max_side, int strokes_per_frame, int start_step, int end_step) {
    return guardCall(e, [=](esquisse::Engine& eng) {
        return eng.timelapseOpenRange(max_side, strokes_per_frame, start_step, end_step);
    });
}

int es_set_animation_options(es_engine* e, const es_animation_options* opt) {
    if (opt == nullptr) {
        return ES_ERR_ARGUMENT;
    }
    const es_animation_options copy = *opt;
    return guardCall(e, [copy](esquisse::Engine& eng) {
        return eng.setAnimationOptions(copy);
    });
}

int es_render_animation_frame(es_engine* e, int frame_id, int bg_layer_id, int max_side,
                               uint8_t* out, int* out_w, int* out_h) {
    return guardCall(e, [=](esquisse::Engine& eng) {
        return eng.renderAnimationFrame(frame_id, bg_layer_id, max_side, out, out_w, out_h);
    });
}

int es_export_animation_gif(es_engine* e, const char* path, int max_side,
                            const int32_t* frame_layer_ids, int frame_count,
                            int bg_layer_id, int fps) {
    return guardCall(e, [=](esquisse::Engine& eng) {
        return eng.exportAnimationGif(path, max_side, frame_layer_ids, frame_count, bg_layer_id, fps);
    });
}

int es_export_animation_gif_timed(es_engine* e, const char* path, int max_side,
                                  const int32_t* frame_layer_ids, const int32_t* frame_holds,
                                  int frame_count, int bg_layer_id, int fps) {
    if (frame_holds == nullptr) return ES_ERR_ARGUMENT;
    return guardCall(e, [=](esquisse::Engine& eng) {
        return eng.exportAnimationGif(path, max_side, frame_layer_ids, frame_count, bg_layer_id, fps, frame_holds);
    });
}

int es_layer_copy_group(es_engine* e, const int32_t* ids, int count, const char* name) {
    return es_layer_copy_group_with_props(e, ids, count, name, 1.0f, ES_BLEND_NORMAL);
}

int es_layer_copy_group_with_props(es_engine* e, const int32_t* ids, int count, const char* name,
                                   float opacity, int blend_mode) {
    return guardCall(e, [=](esquisse::Engine& eng) { return eng.copyLayerGroup(ids, count, name, opacity, blend_mode); });
}

int es_layer_duplicate(es_engine* e, int id) {
    return guardCall(e, [=](esquisse::Engine& eng) { return eng.duplicateLayer(id); });
}

int es_set_copy_suffix(es_engine* e, const char* utf8) {
    return guardCall(e, [=](esquisse::Engine& eng) { return eng.setCopySuffix(utf8); });
}

int es_layer_merge_down(es_engine* e, int id) {
    return guardCall(e, [=](esquisse::Engine& eng) { return eng.mergeLayerDown(id); });
}

int es_layer_clear(es_engine* e, int id) {
    return guardCall(e, [=](esquisse::Engine& eng) { return eng.clearLayer(id); });
}

int es_layer_flip(es_engine* e, int id, int horizontal) {
    return guardCall(e, [=](esquisse::Engine& eng) { return eng.flipLayer(id, horizontal != 0); });
}

int es_adjust_commit(es_engine* e, const es_adjust* a) {
    if (a == nullptr) {
        return ES_ERR_ARGUMENT;
    }
    const es_adjust copy = *a;
    return guardCall(e, [copy](esquisse::Engine& eng) { return eng.adjustCommit(copy); });
}

int es_stroke_begin_dynamics(es_engine* e, int brush, float base_radius, uint32_t color, float opacity,
                             uint64_t seed, const float view_screen_to_canvas[9], const es_raw_sample* first,
                             const es_brush_overrides* overrides, float wet_pickup,
                             const es_brush_dynamics* dynamics) {
    return guardCall(e, [=](esquisse::Engine& eng) {
        return eng.beginStroke(brush, base_radius, color, opacity, seed, view_screen_to_canvas, first, overrides,
                               wet_pickup, dynamics);
    });
}

int es_brush_tip_register(es_engine* e, int tip_id, const uint8_t* alpha, int w, int h) {
    return guardCall(e, [=](esquisse::Engine& eng) { return eng.registerBrushTip(tip_id, alpha, w, h); });
}

int es_brush_render_preview(es_engine* e, int brush, float base_radius, uint32_t color_argb, float opacity,
                            const es_brush_overrides* overrides, const es_brush_dynamics* dynamics,
                            int out_w, int out_h, uint8_t* out_rgba) {
    if (out_rgba == nullptr || out_w < 16 || out_w > 1024 || out_h < 8 || out_h > 512) {
        return ES_ERR_ARGUMENT;
    }
    if (brush < 0 || brush > static_cast<int>(esquisse::BrushPreset::Clone)) {
        return ES_ERR_ARGUMENT;
    }
    const auto preset = static_cast<esquisse::BrushPreset>(brush);
    const bool hasDyn = (dynamics != nullptr && dynamics->struct_size >= sizeof(es_brush_dynamics));
    const auto params = esquisse::effectivePreviewBrushParams(
        preset,
        base_radius,
        out_h,
        overrides ? &overrides->grain_strength : nullptr,
        overrides ? &overrides->hardness : nullptr,
        overrides ? &overrides->speed_sensitivity : nullptr,
        overrides ? &overrides->start_style : nullptr,
        overrides ? &overrides->end_style : nullptr,
        overrides ? &overrides->scatter : nullptr,
        overrides ? &overrides->tilt_response : nullptr,
        overrides ? &overrides->fixed_aspect : nullptr,
        overrides ? &overrides->tip_shape : nullptr,
        overrides ? &overrides->wetness : nullptr,
        hasDyn ? &dynamics->spacing_ratio : nullptr,
        hasDyn ? &dynamics->angle_jitter : nullptr,
        hasDyn ? &dynamics->dwell_boost : nullptr,
        hasDyn ? &dynamics->grain_anchor : nullptr,
        hasDyn ? &dynamics->hue_jitter : nullptr,
        hasDyn ? &dynamics->sat_jitter : nullptr,
        hasDyn ? &dynamics->light_jitter : nullptr,
        hasDyn ? &dynamics->opacity_jitter : nullptr,
        hasDyn ? &dynamics->contour_noise : nullptr,
        hasDyn ? &dynamics->dual_tip_shape : nullptr,
        hasDyn ? &dynamics->dual_tip_scale : nullptr,
        hasDyn ? &dynamics->dual_tip_strength : nullptr,
        hasDyn ? &dynamics->pressure_gamma : nullptr,
        hasDyn ? &dynamics->bitmap_tip_id : nullptr);

    esquisse::BrushPreviewRequest req;
    req.preset = preset;
    req.params = params;
    req.opacity = opacity;
    req.colorArgb = color_argb;
    req.outWidth = out_w;
    req.outHeight = out_h;
    req.baseRadiusPx = base_radius;

    if (e != nullptr && e->impl != nullptr && params.bitmapTipId >= 0) {
        const std::uint8_t* tipAlpha = nullptr;
        int tipW = 0;
        int tipH = 0;
        if (e->impl->findBrushTip(params.bitmapTipId, tipAlpha, tipW, tipH)) {
            req.bitmapTip = {tipAlpha, tipW, tipH};
        }
    }
    return esquisse::renderBrushPreview(req, out_rgba) ? ES_OK : ES_ERR_STATE;
}

int es_adjust_preview(es_engine* e, const es_adjust_v2* a) {
    return guardCall(e, [=](esquisse::Engine& eng) { return eng.adjustPreview(a); });
}

int es_adjust_v2_commit(es_engine* e, const es_adjust_v2* a) {
    return guardCall(e, [=](esquisse::Engine& eng) { return eng.adjustV2Commit(a); });
}

int es_adjust_layer_add(es_engine* e, int parent_id, int index_in_parent, const es_adjust_v2* a) {
    return guardCall(e, [=](esquisse::Engine& eng) { return eng.adjustLayerAdd(parent_id, index_in_parent, a); });
}

int es_adjust_layer_set(es_engine* e, int id, const es_adjust_v2* a) {
    return guardCall(e, [=](esquisse::Engine& eng) { return eng.adjustLayerSet(id, a); });
}

int es_adjust_layer_get(es_engine* e, int id, es_adjust_v2* out) {
    return guardCall(e, [=](esquisse::Engine& eng) { return eng.adjustLayerGet(id, out); });
}

int es_clone_set_source(es_engine* e, float src_x, float src_y, int layer_id, int aligned) {
    return guardCall(e, [=](esquisse::Engine& eng) { return eng.setCloneSource(src_x, src_y, layer_id, aligned != 0); });
}

int es_clone_clear_source(es_engine* e) {
    return guardCall(e, [](esquisse::Engine& eng) { return eng.clearCloneSource(); });
}

int es_set_tileable_preview(es_engine* e, int mode) {
    return guardCall(e, [=](esquisse::Engine& eng) { return eng.setTileablePreview(mode); });
}

int es_layer_set_opacity_preview(es_engine* e, uint32_t layer_id, float opacity) {
    return guardCall(e, [=](esquisse::Engine& eng) { return eng.setLayerOpacityPreview(layer_id, opacity); });
}

int es_set_grid_snap(es_engine* e, int enabled, int grid_type, float spacing_px) {
    return guardCall(e, [=](esquisse::Engine& eng) {
        return eng.setGridSnap(enabled != 0, grid_type, spacing_px);
    });
}

int es_doc_imported_paper(es_engine* e, uint32_t* out_argb, float* out_strength,
                          char* out_grain_id, size_t grain_cap, int* out_has_paper) {
    return guardCall(e, [=](esquisse::Engine& eng) {
        return eng.getImportedPaper(out_argb, out_strength, out_grain_id, grain_cap, out_has_paper);
    });
}

int es_canvas_size(es_engine* e, int* out_width, int* out_height) {
    return guardCall(e, [=](esquisse::Engine& eng) { return eng.canvasSize(out_width, out_height); });
}

int es_canvas_crop(es_engine* e, int x, int y, int width, int height) {
    return guardCall(e, [=](esquisse::Engine& eng) { return eng.canvasCrop(x, y, width, height); });
}

int es_canvas_resize(es_engine* e, int new_width, int new_height, int anchor, int resample) {
    return guardCall(e, [=](esquisse::Engine& eng) { return eng.canvasResize(new_width, new_height, anchor, resample); });
}

int es_canvas_transform(es_engine* e, int op) {
    return guardCall(e, [=](esquisse::Engine& eng) { return eng.canvasTransform(op); });
}

int es_selection_expand(es_engine* e, float delta_px) {
    return guardCall(e, [=](esquisse::Engine& eng) { return eng.selectionExpand(delta_px); });
}

int es_text_layer_add(es_engine* e, int parent_id, int index_in_parent, const es_text_layer_info* info) {
    return guardCall(e, [=](esquisse::Engine& eng) { return eng.textLayerAdd(parent_id, index_in_parent, info); });
}

int es_text_layer_update(es_engine* e, int id, const es_text_layer_info* info) {
    return guardCall(e, [=](esquisse::Engine& eng) { return eng.textLayerUpdate(id, info); });
}

int es_text_layer_get(es_engine* e, int id, es_text_layer_info* out) {
    return guardCall(e, [=](esquisse::Engine& eng) { return eng.textLayerGet(id, out); });
}

int es_set_perspective_guides(es_engine* e, int vp_count, const float* vp_xy, int snap) {
    return guardCall(e, [=](esquisse::Engine& eng) {
        return eng.setPerspectiveGuides(vp_count, vp_xy, snap != 0);
    });
}

int es_set_reference_layer(es_engine* e, int id) {
    return guardCall(e, [id](esquisse::Engine& eng) {
        return eng.setReferenceLayer(id);
    });
}

int es_set_shape_guide(es_engine* e, int type, float cx, float cy, float rx, float ry, float angle_deg, int snap) {
    return guardCall(e, [=](esquisse::Engine& eng) {
        return eng.setShapeGuide(type, cx, cy, rx, ry, angle_deg, snap != 0);
    });
}

int es_fill_gradient(es_engine* e, float x0, float y0, float x1, float y1,
                     uint32_t color0, uint32_t color1, int type) {
    return guardCall(e, [=](esquisse::Engine& eng) {
        return eng.fillGradient(x0, y0, x1, y1, color0, color1, type);
    });
}

int es_fill_pattern(es_engine* e, int pattern_id, float scale, float angle_deg, uint32_t argb) {
    return guardCall(e, [=](esquisse::Engine& eng) {
        return eng.fillPattern(pattern_id, scale, angle_deg, argb);
    });
}

int es_render_text(es_engine* e, const uint8_t* font_ttf, uint32_t font_size,
                   const char* utf8_text, float x, float y, float font_px,
                   uint32_t argb, int align, float angle_deg) {
    return guardCall(e, [=](esquisse::Engine& eng) {
        return eng.renderText(font_ttf, font_size, utf8_text, x, y, font_px, argb, align, angle_deg);
    });
}

int es_timelapse_next(es_engine* e, uint8_t* out, int* out_w, int* out_h) {
    return guardCall(e, [=](esquisse::Engine& eng) {
        return eng.timelapseNext(out, out_w, out_h);
    });
}

void es_timelapse_close(es_engine* e) {
    if (e == nullptr || !e->impl) {
        return;
    }
    try {
        e->impl->timelapseClose();
    } catch (...) {
    }
}

int es_selection_lasso(es_engine* e, const float* xy, int n_points, int mode) {
    return guardCall(e, [=](esquisse::Engine& eng) { return eng.selectionLasso(xy, n_points, mode); });
}

int es_selection_magic_wand(es_engine* e, float cx, float cy, float tolerance,
                            int gap_px, int reference_all, int mode) {
    return guardCall(e, [=](esquisse::Engine& eng) {
        return eng.selectionMagicWand(cx, cy, tolerance, gap_px, reference_all != 0, mode);
    });
}

int es_selection_from_layer_alpha(es_engine* e, int layer_id, int mode) {
    return guardCall(e, [=](esquisse::Engine& eng) {
        return eng.selectionFromLayerAlpha(layer_id, mode);
    });
}

int es_selection_feather(es_engine* e, float radius_px) {
    return guardCall(e, [=](esquisse::Engine& eng) { return eng.selectionFeather(radius_px); });
}

int es_selection_all(es_engine* e) {
    return guardCall(e, [](esquisse::Engine& eng) { return eng.selectionAll(); });
}

int es_selection_invert(es_engine* e) {
    return guardCall(e, [](esquisse::Engine& eng) { return eng.selectionInvert(); });
}

int es_selection_save_named(es_engine* e, uint8_t* out, int capacity) {
    return guardCall(e, [&](esquisse::Engine& eng) -> int {
        std::vector<std::uint8_t> bytes;
        const int result = eng.saveNamedSelection(bytes);
        if (result != ES_OK) {
            return result;
        }
        const int count = static_cast<int>(bytes.size());
        if (out != nullptr) {
            if (capacity < count) {
                return ES_ERR_ARGUMENT;
            }
            std::memcpy(out, bytes.data(), bytes.size());
        }
        return count;
    });
}

int es_selection_restore_named(es_engine* e, const uint8_t* data, int size) {
    return guardCall(e, [&](esquisse::Engine& eng) -> int {
        constexpr int maxSelectionBytes = 2 * 1024 * 1024;
        if (data == nullptr || size <= 0 || size > maxSelectionBytes) {
            return ES_ERR_ARGUMENT;
        }
        return eng.restoreNamedSelection(std::vector<std::uint8_t>(data, data + size));
    });
}

int es_selection_clear(es_engine* e) {
    return guardCall(e, [](esquisse::Engine& eng) { return eng.selectionClear(); });
}

int es_selection_bounds(es_engine* e, float out_xywh[4]) {
    return guardCall(e, [=](esquisse::Engine& eng) { return eng.selectionBounds(out_xywh); });
}

int es_selection_erase(es_engine* e) {
    return guardCall(e, [](esquisse::Engine& eng) { return eng.selectionErase(); });
}

int es_selection_to_new_layer(es_engine* e, int cut) {
    return guardCall(e, [=](esquisse::Engine& eng) { return eng.selectionToNewLayerInTree(cut != 0); });
}

int es_transform_begin(es_engine* e) {
    return guardCall(e, [](esquisse::Engine& eng) { return eng.transformBegin(); });
}

int es_transform_update(es_engine* e, const float m[6]) {
    return guardCall(e, [=](esquisse::Engine& eng) { return eng.transformUpdate(m); });
}

int es_transform_update_mesh(es_engine* e, const float xy18[18]) {
    return guardCall(e, [=](esquisse::Engine& eng) { return eng.transformUpdateMesh(xy18); });
}

int es_liquify_stroke(es_engine* e, int mode, float radius_px, float strength,
                      const float* xy, int n_points) {
    return guardCall(e, [=](esquisse::Engine& eng) {
        return eng.liquifyStroke(mode, radius_px, strength, xy, n_points);
    });
}

int es_liquify_stroke_pressure(es_engine* e, int mode, float radius_px, float strength,
                               const float* xy, const float* pressure, int n_points) {
    return guardCall(e, [=](esquisse::Engine& eng) {
        return eng.liquifyStroke(mode, radius_px, strength, xy, n_points, pressure);
    });
}

int es_liquify_preview(es_engine* e, int mode, float radius_px, float strength,
                       const float* xy, const float* pressure, int n_points) {
    return guardCall(e, [=](esquisse::Engine& eng) {
        return eng.liquifyPreview(mode, radius_px, strength, xy, pressure, n_points);
    });
}

int es_liquify_preview_cancel(es_engine* e) {
    return guardCall(e, [](esquisse::Engine& eng) { return eng.liquifyPreviewCancel(); });
}

int es_transform_commit(es_engine* e) {
    return guardCall(e, [](esquisse::Engine& eng) { return eng.transformCommit(); });
}

int es_transform_cancel(es_engine* e) {
    return guardCall(e, [](esquisse::Engine& eng) { return eng.transformCancel(); });
}

int es_transform_active(es_engine* e) {
    return guardCall(e, [](esquisse::Engine& eng) { return eng.transformActive(); });
}


/* ============================== v7 : groupes (évolution 19) ============================== */

int es_set_limits(es_engine* e, const es_limits* l) {
    if (l == nullptr) {
        return ES_ERR_ARGUMENT;
    }
    const es_limits copy = *l;
    return guardCall(e, [copy](esquisse::Engine& eng) { return eng.setLimits(copy); });
}

int es_node_count(es_engine* e) {
    return guardCall(e, [](esquisse::Engine& eng) { return eng.nodeCount(); });
}

int es_node_get(es_engine* e, int flat_index, es_node_info* out) {
    return guardCall(e, [=](esquisse::Engine& eng) { return eng.getNodeInfo(flat_index, out); });
}

int es_group_add(es_engine* e, int parent_id, int index_in_parent) {
    return guardCall(e, [=](esquisse::Engine& eng) { return eng.groupAdd(parent_id, index_in_parent); });
}

int es_group_wrap(es_engine* e, const int32_t* ids, int count) {
    return guardCall(e, [=](esquisse::Engine& eng) { return eng.groupWrap(ids, count); });
}

int es_layer_reparent(es_engine* e, int id, int new_parent_id, int index_in_parent) {
    return guardCall(e, [=](esquisse::Engine& eng) {
        return eng.reparentLayer(id, new_parent_id, index_in_parent);
    });
}

int es_group_ungroup(es_engine* e, int group_id) {
    return guardCall(e, [=](esquisse::Engine& eng) { return eng.ungroup(group_id); });
}

int es_group_remove(es_engine* e, int group_id) {
    return guardCall(e, [=](esquisse::Engine& eng) { return eng.removeGroup(group_id); });
}

int es_group_flatten(es_engine* e, int group_id) {
    return guardCall(e, [=](esquisse::Engine& eng) { return eng.flattenGroup(group_id); });
}

int es_group_set_expanded(es_engine* e, int id, int expanded) {
    return guardCall(e, [=](esquisse::Engine& eng) { return eng.setGroupExpanded(id, expanded != 0); });
}

int es_edit_target_set(es_engine* e, int target) {
    return guardCall(e, [=](esquisse::Engine& eng) { return eng.setEditTarget(target); });
}

int es_edit_target_get(es_engine* e) {
    return guardCall(e, [](esquisse::Engine& eng) { return eng.editTarget(); });
}

int es_edit_target_set_node(es_engine* e, int node_id) {
    return guardCall(e, [=](esquisse::Engine& eng) { return eng.setEditTargetNode(node_id); });
}

int es_layer_mask_add(es_engine* e, int node_id, int mode) {
    return guardCall(e, [=](esquisse::Engine& eng) { return eng.maskAdd(node_id, mode); });
}

int es_layer_mask_remove(es_engine* e, int node_id, int apply) {
    return guardCall(e, [=](esquisse::Engine& eng) { return eng.maskRemove(node_id, apply != 0); });
}

int es_layer_mask_invert(es_engine* e, int node_id) {
    return guardCall(e, [=](esquisse::Engine& eng) { return eng.maskInvert(node_id); });
}

int es_layer_mask_set_enabled(es_engine* e, int node_id, int enabled) {
    return guardCall(e, [=](esquisse::Engine& eng) { return eng.maskSetEnabled(node_id, enabled != 0); });
}

int es_layer_mask_info(es_engine* e, int node_id, es_mask_info* out) {
    return guardCall(e, [=](esquisse::Engine& eng) { return eng.maskInfo(node_id, out); });
}

int es_layer_mask_thumbnail(es_engine* e, int node_id, int max_side, uint8_t* out, int* out_w, int* out_h) {
    return guardCall(e, [=](esquisse::Engine& eng) { return eng.maskThumbnail(node_id, max_side, out, out_w, out_h); });
}

int es_selection_set_veil(es_engine* e, float alpha) {
    return guardCall(e, [=](esquisse::Engine& eng) { return eng.setSelectionVeil(alpha); });
}

int es_liquify_begin_session(es_engine* e) {
    return guardCall(e, [](esquisse::Engine& eng) { return eng.liquifyBeginSession(); });
}

int es_liquify_end_session(es_engine* e) {
    return guardCall(e, [](esquisse::Engine& eng) { return eng.liquifyEndSession(); });
}

int es_provenance_set_stroke_input_meta(es_engine* e, uint8_t input_source_flags, uint32_t mono_duration_ms,
                                        uint32_t inter_stroke_pause_ms) {
    return guardCall(e, [=](esquisse::Engine& eng) {
        return eng.setNextStrokeInputMeta(input_source_flags, mono_duration_ms, inter_stroke_pause_ms);
    });
}

int es_provenance_record_session(es_engine* e, int event, uint64_t active_session_ms, int64_t wall_utc_epoch_s,
                                 const char* engine_version, const char* platform) {
    return guardCall(e, [=](esquisse::Engine& eng) {
        return eng.recordProvenanceSession(event, active_session_ms, wall_utc_epoch_s, engine_version, platform);
    });
}

int es_provenance_get_summary(es_engine* e, es_provenance_summary* out) {
    return guardCall(e, [=](esquisse::Engine& eng) { return eng.getProvenanceSummary(out); });
}

int es_provenance_prepare_manifest(es_engine* e, const es_provenance_manifest_params* params,
                                   uint8_t* out, size_t capacity, size_t* out_len) {
    return guardCall(e, [=](esquisse::Engine& eng) {
        if (out_len == nullptr) {
            return static_cast<int>(ES_ERR_ARGUMENT);
        }
        *out_len = 0;
        std::string manifest;
        const int rc = eng.prepareProvenanceManifest(params, manifest);
        return rc != ES_OK ? rc : copyBytes(manifest.data(), manifest.size(), out, capacity, out_len);
    });
}

int es_provenance_build_tsq(const uint8_t digest[32], const uint8_t nonce[8],
                            uint8_t* out, size_t capacity, size_t* out_len) {
    if (digest == nullptr || nonce == nullptr || out_len == nullptr) {
        return ES_ERR_ARGUMENT;
    }
    return guardFree([=] {
        esquisse::Digest256 d;
        std::memcpy(d.data(), digest, d.size());
        const std::vector<std::uint8_t> tsq = esquisse::buildRfc3161Tsq(d, nonce);
        return copyBytes(tsq.data(), tsq.size(), out, capacity, out_len);
    });
}

int es_provenance_inspect_receipt(const uint8_t* bytes, size_t len, const uint8_t expected_digest[32],
                                  es_provenance_receipt_info* out) {
    if (bytes == nullptr || expected_digest == nullptr || out == nullptr || out->struct_size < sizeof(*out)) {
        return ES_ERR_ARGUMENT;
    }
    return guardFree([=] {
        esquisse::Digest256 d;
        std::memcpy(d.data(), expected_digest, d.size());
        const esquisse::TimestampReceipt r = esquisse::inspectTimestampReceipt(bytes, len, d);
        const std::uint32_t structSize = out->struct_size;
        *out = es_provenance_receipt_info{};
        out->struct_size = structSize;
        out->kind = static_cast<int32_t>(r.kind);
        out->status = static_cast<int32_t>(r.status);
        out->has_gen_time = r.hasGenTime ? 1 : 0;
        out->gen_time_epoch_s = r.genTimeEpochS;
        std::memcpy(out->gen_time_utc, r.genTimeUtc.c_str(),
                    std::min(r.genTimeUtc.size() + 1u, sizeof(out->gen_time_utc)));
        return static_cast<int>(r.status == esquisse::ReceiptStatus::Valid ? ES_OK : ES_ERR_CORRUPTED);
    });
}

int es_export_png_with_provenance(es_engine* e, const char* path, const es_provenance_export_params* params) {
    return guardCall(e, [=](esquisse::Engine& eng) { return eng.exportPngWithProvenance(path, params); });
}

int es_export_ora_with_provenance(es_engine* e, const char* path, const es_provenance_export_params* params) {
    return guardCall(e, [=](esquisse::Engine& eng) { return eng.exportOraWithProvenance(path, params); });
}

int es_provenance_inspect_png(const char* path, uint8_t* out_json, size_t capacity, size_t* out_len) {
    if (path == nullptr || path[0] == '\0' || out_len == nullptr) {
        return ES_ERR_ARGUMENT;
    }
    return guardFree([=] {
        *out_len = 0;
        std::string json;
        const int rc = esquisse::inspectPngProvenanceJson(path, json);
        return rc != ES_OK ? rc : copyBytes(json.data(), json.size(), out_json, capacity, out_len);
    });
}

int es_provenance_inspect_ora(const char* path, uint8_t* out_json, size_t capacity, size_t* out_len) {
    if (path == nullptr || path[0] == '\0' || out_len == nullptr) {
        return ES_ERR_ARGUMENT;
    }
    return guardFree([=] {
        *out_len = 0;
        std::string json;
        const int rc = esquisse::inspectOraProvenanceJson(path, json);
        return rc != ES_OK ? rc : copyBytes(json.data(), json.size(), out_json, capacity, out_len);
    });
}

int es_provenance_replay_verify(const es_provenance_replay_params* params, es_provenance_replay_result* out) {
    if (params == nullptr || out == nullptr) {
        return ES_ERR_ARGUMENT;
    }
    return guardFree([=] { return esquisse::replayVerifyProvenance(params, out); });
}

int es_vector_layer_add(es_engine* e, int parent_id, int index_in_parent) {
    return guardCall(e, [=](esquisse::Engine& eng) { return eng.vectorLayerAdd(parent_id, index_in_parent); });
}

int es_vector_path_count(es_engine* e, int layer_id) {
    return guardCall(e, [=](esquisse::Engine& eng) { return eng.vectorPathCount(layer_id); });
}

int es_vector_path_get(es_engine* e, int layer_id, int path_index,
                       es_vector_path_header* out_header, es_vector_node* out_nodes, int max_nodes) {
    return guardCall(e, [=](esquisse::Engine& eng) {
        return eng.vectorPathGet(layer_id, path_index, out_header, out_nodes, max_nodes);
    });
}

int es_vector_path_hit(es_engine* e, int layer_id, float cx, float cy, float tolerance_px) {
    return guardCall(e, [=](esquisse::Engine& eng) { return eng.vectorPathHit(layer_id, cx, cy, tolerance_px); });
}

int es_vector_path_add(es_engine* e, int layer_id,
                       const es_vector_path_header* header, const es_vector_node* nodes, int node_count) {
    return guardCall(e, [=](esquisse::Engine& eng) { return eng.vectorPathAdd(layer_id, header, nodes, node_count); });
}

int es_vector_path_update(es_engine* e, int layer_id, int path_index,
                          const es_vector_path_header* header, const es_vector_node* nodes, int node_count) {
    return guardCall(e, [=](esquisse::Engine& eng) {
        return eng.vectorPathUpdate(layer_id, path_index, header, nodes, node_count);
    });
}

int es_vector_path_remove(es_engine* e, int layer_id, int path_index) {
    return guardCall(e, [=](esquisse::Engine& eng) { return eng.vectorPathRemove(layer_id, path_index); });
}

int es_vector_path_translate(es_engine* e, int layer_id, int path_index, float dx, float dy) {
    return guardCall(e, [=](esquisse::Engine& eng) { return eng.vectorPathTranslate(layer_id, path_index, dx, dy); });
}

int es_vector_eraser_skipped(es_engine* e) {
    return guardCall(e, [](esquisse::Engine& eng) { return eng.vectorEraserSkipped(); });
}

int es_vector_erase_intersection(es_engine* e, int layer_id, float cx, float cy, float tolerance_px) {
    return guardCall(e, [=](esquisse::Engine& eng) {
        return eng.vectorEraseIntersection(layer_id, cx, cy, tolerance_px);
    });
}

int es_shading_pass(es_engine* e, int source_layer_id, float light_dir_x, float light_dir_y, int distance_px,
                    uint32_t argb) {
    return guardCall(e, [=](esquisse::Engine& eng) {
        return eng.shadingPass(source_layer_id, light_dir_x, light_dir_y, distance_px, argb);
    });
}

int es_vector_layer_rasterize(es_engine* e, int layer_id) {
    return guardCall(e, [=](esquisse::Engine& eng) { return eng.vectorLayerRasterize(layer_id); });
}

int es_export_svg(es_engine* e, const char* path, int flags) {
    return guardCall(e, [=](esquisse::Engine& eng) { return eng.exportSvg(path, flags); });
}

int es_import_svg_layer(es_engine* e, const char* path) {
    return guardCall(e, [=](esquisse::Engine& eng) { return eng.importSvgLayer(path); });
}
} // extern "C"
