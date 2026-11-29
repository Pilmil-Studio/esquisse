#include "esquisse_engine.h"
#include "GlesRenderBackend.hpp"

#include <jni.h>

#include <algorithm>
#include <cstdint>
#include <memory>
#include <vector>

namespace {

constexpr int kSampleFloatStride = 6;
constexpr std::size_t kInitialScratchCapacity = 256u;

struct NativeHandle {
    es_engine* engine = nullptr;
    std::unique_ptr<esquisse::GlesRenderBackend> backend;
    std::vector<float> floatScratch;
    std::vector<double> doubleScratch;
    std::vector<es_raw_sample> sampleScratch;
};

NativeHandle* fromJlong(jlong handle) noexcept {
    return reinterpret_cast<NativeHandle*>(handle);
}

bool readMatrix9(JNIEnv* env, jfloatArray arr, float out[9]) noexcept {
    if (arr == nullptr || env->GetArrayLength(arr) < 9) {
        return false;
    }
    env->GetFloatArrayRegion(arr, 0, 9, out);
    return !env->ExceptionCheck();
}

const es_raw_sample* unpackSamples(
    JNIEnv* env,
    NativeHandle* h,
    jfloatArray floats,
    jdoubleArray timestamps,
    jint count
) {
    if (count <= 0 || floats == nullptr || timestamps == nullptr) {
        return nullptr;
    }
    const jint floatNeed = count * kSampleFloatStride;
    if (env->GetArrayLength(floats) < floatNeed || env->GetArrayLength(timestamps) < count) {
        return nullptr;
    }

    const std::size_t uCount = static_cast<std::size_t>(count);
    const std::size_t uFloats = static_cast<std::size_t>(floatNeed);
    if (h->floatScratch.size() < uFloats) {
        h->floatScratch.resize(uFloats);
    }
    if (h->doubleScratch.size() < uCount) {
        h->doubleScratch.resize(uCount);
    }
    if (h->sampleScratch.size() < uCount) {
        h->sampleScratch.resize(uCount);
    }

    env->GetFloatArrayRegion(floats, 0, floatNeed, h->floatScratch.data());
    env->GetDoubleArrayRegion(timestamps, 0, count, h->doubleScratch.data());
    if (env->ExceptionCheck()) {
        return nullptr;
    }

    const float* f = h->floatScratch.data();
    const double* t = h->doubleScratch.data();
    es_raw_sample* dst = h->sampleScratch.data();
    for (jint i = 0; i < count; ++i) {
        const jint base = i * kSampleFloatStride;
        dst[i].sx = f[base + 0];
        dst[i].sy = f[base + 1];
        dst[i].t_ms = t[i];
        dst[i].pressure = f[base + 2];
        dst[i].touch_major = f[base + 3];
        dst[i].tilt = f[base + 4];
        dst[i].orientation = f[base + 5];
    }
    return dst;
}

} // namespace

extern "C" {

JNIEXPORT jlong JNICALL
Java_fr_pilmil_esquisse_engine_EsquisseEngine_nativeCreate(
    JNIEnv*, jobject,
    jlong budgetBytes, jint canvasW, jint canvasH, jfloat dpPerPx
) {
    if (budgetBytes <= 0 || canvasW <= 0 || canvasH <= 0) {
        return 0;
    }
    auto handle = std::make_unique<NativeHandle>();
    handle->backend = esquisse::createGlesRenderBackend();
    if (!handle->backend) {
        return 0;
    }

    es_config cfg{};
    cfg.budget_bytes = static_cast<uint32_t>(std::min<jlong>(budgetBytes, 0xFFFFFFFFLL));
    cfg.canvas_w = static_cast<uint32_t>(canvasW);
    cfg.canvas_h = static_cast<uint32_t>(canvasH);
    cfg.dp_per_px = dpPerPx;

    handle->engine = es_engine_create(&cfg, handle->backend.get());
    if (handle->engine == nullptr) {
        return 0;
    }

    handle->floatScratch.resize(kInitialScratchCapacity * kSampleFloatStride);
    handle->doubleScratch.resize(kInitialScratchCapacity);
    handle->sampleScratch.resize(kInitialScratchCapacity);
    return reinterpret_cast<jlong>(handle.release());
}

JNIEXPORT void JNICALL
Java_fr_pilmil_esquisse_engine_EsquisseEngine_nativeDestroy(JNIEnv*, jobject, jlong handle) {
    auto* h = fromJlong(handle);
    if (h == nullptr) {
        return;
    }
    if (h->engine != nullptr) {
        es_engine_destroy(h->engine);
        h->engine = nullptr;
    }
    // Détruit le rendu après le moteur conformément au contrat.
    h->backend.reset();
    delete h;
}

JNIEXPORT jint JNICALL
Java_fr_pilmil_esquisse_engine_EsquisseEngine_nativeDocOpen(
    JNIEnv* env, jobject, jlong handle, jstring dir
) {
    auto* h = fromJlong(handle);
    if (h == nullptr || h->engine == nullptr || dir == nullptr) {
        return ES_ERR_ARGUMENT;
    }
    const char* cDir = env->GetStringUTFChars(dir, nullptr);
    if (cDir == nullptr) {
        return ES_ERR_MEMORY;
    }
    const int rc = es_doc_open(h->engine, cDir);
    env->ReleaseStringUTFChars(dir, cDir);
    return rc;
}

JNIEXPORT jint JNICALL
Java_fr_pilmil_esquisse_engine_EsquisseEngine_nativeDocCheckpoint(JNIEnv*, jobject, jlong handle) {
    auto* h = fromJlong(handle);
    return (h != nullptr && h->engine != nullptr) ? es_doc_checkpoint(h->engine) : ES_ERR_ARGUMENT;
}

JNIEXPORT jint JNICALL
Java_fr_pilmil_esquisse_engine_EsquisseEngine_nativeDocClose(JNIEnv*, jobject, jlong handle) {
    auto* h = fromJlong(handle);
    return (h != nullptr && h->engine != nullptr) ? es_doc_close(h->engine) : ES_ERR_ARGUMENT;
}

JNIEXPORT jint JNICALL
Java_fr_pilmil_esquisse_engine_EsquisseEngine_nativeLayerAdd(
    JNIEnv*, jobject, jlong handle, jint index
) {
    auto* h = fromJlong(handle);
    return (h != nullptr && h->engine != nullptr) ? es_layer_add(h->engine, index) : ES_ERR_ARGUMENT;
}

JNIEXPORT jint JNICALL
Java_fr_pilmil_esquisse_engine_EsquisseEngine_nativeLayerRemove(
    JNIEnv*, jobject, jlong handle, jint id
) {
    auto* h = fromJlong(handle);
    return (h != nullptr && h->engine != nullptr) ? es_layer_remove(h->engine, id) : ES_ERR_ARGUMENT;
}

JNIEXPORT jint JNICALL
Java_fr_pilmil_esquisse_engine_EsquisseEngine_nativeLayerSetActive(
    JNIEnv*, jobject, jlong handle, jint id
) {
    auto* h = fromJlong(handle);
    return (h != nullptr && h->engine != nullptr) ? es_layer_set_active(h->engine, id) : ES_ERR_ARGUMENT;
}

JNIEXPORT jint JNICALL
Java_fr_pilmil_esquisse_engine_EsquisseEngine_nativeLayerSetProps(
    JNIEnv*, jobject, jlong handle, jint id, jfloat opacity, jint blendMode,
    jboolean visible, jboolean alphaLock, jboolean clip
) {
    auto* h = fromJlong(handle);
    if (h == nullptr || h->engine == nullptr) {
        return ES_ERR_ARGUMENT;
    }
    return es_layer_set_props(
        h->engine, id, opacity, blendMode,
        visible == JNI_TRUE ? 1 : 0,
        alphaLock == JNI_TRUE ? 1 : 0,
        clip == JNI_TRUE ? 1 : 0
    );
}

JNIEXPORT jint JNICALL
Java_fr_pilmil_esquisse_engine_EsquisseEngine_nativeStrokeBegin(
    JNIEnv* env, jobject, jlong handle,
    jint brush, jfloat baseRadius, jint color, jfloat opacity, jlong seed,
    jfloatArray viewScreenToCanvas,
    jfloat sx, jfloat sy, jdouble tMs, jfloat pressure,
    jfloat touchMajor, jfloat tilt, jfloat orientation
) {
    auto* h = fromJlong(handle);
    if (h == nullptr || h->engine == nullptr) {
        return ES_ERR_ARGUMENT;
    }
    float view[9];
    if (!readMatrix9(env, viewScreenToCanvas, view)) {
        return ES_ERR_ARGUMENT;
    }
    es_raw_sample first{};
    first.sx = sx;
    first.sy = sy;
    first.t_ms = tMs;
    first.pressure = pressure;
    first.touch_major = touchMajor;
    first.tilt = tilt;
    first.orientation = orientation;

    return es_stroke_begin(
        h->engine, brush, baseRadius, static_cast<uint32_t>(color), opacity,
        static_cast<uint64_t>(seed), view, &first
    );
}

JNIEXPORT jint JNICALL
Java_fr_pilmil_esquisse_engine_EsquisseEngine_nativeStrokeAdd(
    JNIEnv* env, jobject, jlong handle,
    jfloatArray floats, jdoubleArray timestamps, jint count
) {
    auto* h = fromJlong(handle);
    if (h == nullptr || h->engine == nullptr) {
        return ES_ERR_ARGUMENT;
    }
    const es_raw_sample* samples = unpackSamples(env, h, floats, timestamps, count);
    if (samples == nullptr) {
        return ES_ERR_ARGUMENT;
    }
    return es_stroke_add(h->engine, samples, count);
}

JNIEXPORT jint JNICALL
Java_fr_pilmil_esquisse_engine_EsquisseEngine_nativeStrokeCancel(JNIEnv*, jobject, jlong handle) {
    auto* h = fromJlong(handle);
    return (h != nullptr && h->engine != nullptr) ? es_stroke_cancel(h->engine) : ES_ERR_ARGUMENT;
}

JNIEXPORT jint JNICALL
Java_fr_pilmil_esquisse_engine_EsquisseEngine_nativeStrokeEnd(JNIEnv*, jobject, jlong handle) {
    auto* h = fromJlong(handle);
    return (h != nullptr && h->engine != nullptr) ? es_stroke_end(h->engine) : ES_ERR_ARGUMENT;
}

JNIEXPORT jint JNICALL
Java_fr_pilmil_esquisse_engine_EsquisseEngine_nativeUndo(JNIEnv*, jobject, jlong handle) {
    auto* h = fromJlong(handle);
    return (h != nullptr && h->engine != nullptr) ? es_undo(h->engine) : ES_ERR_ARGUMENT;
}

JNIEXPORT jint JNICALL
Java_fr_pilmil_esquisse_engine_EsquisseEngine_nativeRedo(JNIEnv*, jobject, jlong handle) {
    auto* h = fromJlong(handle);
    return (h != nullptr && h->engine != nullptr) ? es_redo(h->engine) : ES_ERR_ARGUMENT;
}

JNIEXPORT jint JNICALL
Java_fr_pilmil_esquisse_engine_EsquisseEngine_nativeGlInit(JNIEnv*, jobject, jlong handle) {
    auto* h = fromJlong(handle);
    return (h != nullptr && h->engine != nullptr) ? es_gl_init(h->engine) : ES_ERR_ARGUMENT;
}

JNIEXPORT void JNICALL
Java_fr_pilmil_esquisse_engine_EsquisseEngine_nativeGlRelease(JNIEnv*, jobject, jlong handle) {
    auto* h = fromJlong(handle);
    if (h != nullptr && h->engine != nullptr) {
        es_gl_release(h->engine);
    }
}

JNIEXPORT void JNICALL
Java_fr_pilmil_esquisse_engine_EsquisseEngine_nativeRenderFront(
    JNIEnv* env, jobject, jlong handle,
    jfloatArray viewCanvasToScreen,
    jfloatArray predFloats, jdoubleArray predTimestamps, jint predCount
) {
    auto* h = fromJlong(handle);
    if (h == nullptr || h->engine == nullptr) {
        return;
    }
    float view[9];
    if (!readMatrix9(env, viewCanvasToScreen, view)) {
        return;
    }
    const es_raw_sample* predicted = nullptr;
    jint n = 0;
    if (predCount > 0 && predFloats != nullptr && predTimestamps != nullptr) {
        predicted = unpackSamples(env, h, predFloats, predTimestamps, predCount);
        if (predicted != nullptr) {
            n = predCount;
        }
    }
    es_render_front(h->engine, view, predicted, n);
}

JNIEXPORT void JNICALL
Java_fr_pilmil_esquisse_engine_EsquisseEngine_nativeRenderFull(
    JNIEnv* env, jobject, jlong handle, jfloatArray viewCanvasToScreen
) {
    auto* h = fromJlong(handle);
    if (h == nullptr || h->engine == nullptr) {
        return;
    }
    float view[9];
    if (!readMatrix9(env, viewCanvasToScreen, view)) {
        return;
    }
    es_render_full(h->engine, view);
}

JNIEXPORT void JNICALL
Java_fr_pilmil_esquisse_engine_EsquisseEngine_nativeTrim(
    JNIEnv*, jobject, jlong handle, jint level
) {
    auto* h = fromJlong(handle);
    if (h != nullptr && h->engine != nullptr) {
        es_trim(h->engine, level);
    }
}

JNIEXPORT void JNICALL
Java_fr_pilmil_esquisse_engine_EsquisseEngine_nativeMemStatsGet(
    JNIEnv* env, jobject, jlong handle, jlongArray outStats
) {
    auto* h = fromJlong(handle);
    if (h == nullptr || h->engine == nullptr || outStats == nullptr || env->GetArrayLength(outStats) < 8) {
        return;
    }
    es_mem_stats st{};
    es_mem_stats_get(h->engine, &st);
    const jlong values[8] = {
        static_cast<jlong>(st.pool_used),
        static_cast<jlong>(st.pool_total),
        static_cast<jlong>(st.arena_bytes),
        static_cast<jlong>(st.undo_ram_bytes),
        static_cast<jlong>(st.tiles_hot),
        static_cast<jlong>(st.tiles_warm),
        static_cast<jlong>(st.tiles_cold),
        static_cast<jlong>(st.readback_pending),
    };
    env->SetLongArrayRegion(outStats, 0, 8, values);
}

} // extern "C"
