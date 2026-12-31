#include "esquisse_engine.h"
#include "GlesRenderBackend.hpp"
#include "core/RenderBackend.hpp"
#include "doc/doc_state.hpp"
#include "render_cpu/CpuRenderBackend.hpp"

#include <jni.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace {

constexpr int kSampleFloatStride = 6;
constexpr std::size_t kInitialScratchCapacity = 256u;

struct NativeHandle {
    es_engine* engine = nullptr;
    std::unique_ptr<esquisse::RenderBackend> backend;
    std::vector<float> floatScratch;
    std::vector<double> doubleScratch;
    std::vector<es_raw_sample> sampleScratch;
    // Tampon d'octets réutilisé pour les sorties (pipette, miniatures, bandes) : pas d'allocation par appel.
    std::vector<std::uint8_t> byteScratch;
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

es_engine* engineOf(jlong handle) noexcept {
    auto* h = fromJlong(handle);
    return h != nullptr ? h->engine : nullptr;
}

// Prépare le tampon d'octets réutilisable (agrandi seulement si besoin).
std::uint8_t* scratchBytes(NativeHandle* h, std::size_t size) {
    if (h->byteScratch.size() < size) {
        h->byteScratch.resize(size);
    }
    return h->byteScratch.data();
}

// Recopie [size] octets du tampon vers le tableau Java, si l'appel natif a réussi.
bool copyOut(JNIEnv* env, jbyteArray out, const std::uint8_t* src, std::size_t size) {
    if (out == nullptr || static_cast<std::size_t>(env->GetArrayLength(out)) < size) {
        return false;
    }
    env->SetByteArrayRegion(out, 0, static_cast<jsize>(size), reinterpret_cast<const jbyte*>(src));
    return !env->ExceptionCheck();
}

void writeDims(JNIEnv* env, jintArray dims, int w, int hh) {
    if (dims != nullptr && env->GetArrayLength(dims) >= 2) {
        const jint v[2] = {w, hh};
        env->SetIntArrayRegion(dims, 0, 2, v);
    }
}

// Chaîne Java -> std::string UTF-8 ; false si null ou échec.
bool readString(JNIEnv* env, jstring js, std::string& out) {
    if (js == nullptr) {
        return false;
    }
    const char* c = env->GetStringUTFChars(js, nullptr);
    if (c == nullptr) {
        return false;
    }
    out.assign(c);
    env->ReleaseStringUTFChars(js, c);
    return true;
}

bool readFloats(JNIEnv* env, jfloatArray arr, float* out, jint n) {
    if (arr == nullptr || env->GetArrayLength(arr) < n) {
        return false;
    }
    env->GetFloatArrayRegion(arr, 0, n, out);
    return !env->ExceptionCheck();
}

bool readInts(JNIEnv* env, jintArray arr, jint* out, jint n) {
    if (arr == nullptr || env->GetArrayLength(arr) < n) {
        return false;
    }
    env->GetIntArrayRegion(arr, 0, n, out);
    return !env->ExceptionCheck();
}

// Réglages v2 : floats [teinte, saturation, luminosité, contraste, flou, balance ombres RVB, moyens RVB, hautes RVB,
// flou de mouvement, angle, flou radial, cx, cy, netteté, grain, trame], luts = 4 x 256 octets (luma, R, V, B),
// ints = [dégradé actif, couleur 0, couleur 1]. Même disposition que PackedAdjust.kt.
constexpr jint kAdjustFloats = 22;
constexpr jint kAdjustInts = 3;
constexpr jint kLutSize = 256;

bool fillAdjust(JNIEnv* env, jfloatArray floats, jbyteArray luts, jintArray ints, es_adjust_v2& a) {
    float f[kAdjustFloats];
    jint n[kAdjustInts];
    if (!readFloats(env, floats, f, kAdjustFloats) || !readInts(env, ints, n, kAdjustInts) || luts == nullptr ||
        env->GetArrayLength(luts) < 4 * kLutSize) {
        return false;
    }
    a = es_adjust_v2{};
    a.struct_size = sizeof(es_adjust_v2);
    a.hue_deg = f[0];
    a.saturation = f[1];
    a.lightness = f[2];
    a.contrast = f[3];
    a.blur_px = f[4];
    for (int i = 0; i < 3; ++i) {
        a.bal_shadows[i] = f[5 + i];
        a.bal_midtones[i] = f[8 + i];
        a.bal_highlights[i] = f[11 + i];
    }
    a.motion_blur_px = f[14];
    a.motion_angle_deg = f[15];
    a.radial_blur_px = f[16];
    a.radial_cx = f[17];
    a.radial_cy = f[18];
    a.sharpen_amount = f[19];
    a.grain_amount = f[20];
    a.halftone_px = f[21];
    a.gradient_map_enabled = n[0];
    a.grad_color0 = static_cast<std::uint32_t>(n[1]);
    a.grad_color1 = static_cast<std::uint32_t>(n[2]);
    env->GetByteArrayRegion(luts, 0 * kLutSize, kLutSize, reinterpret_cast<jbyte*>(a.curves_luma));
    env->GetByteArrayRegion(luts, 1 * kLutSize, kLutSize, reinterpret_cast<jbyte*>(a.curves_r));
    env->GetByteArrayRegion(luts, 2 * kLutSize, kLutSize, reinterpret_cast<jbyte*>(a.curves_g));
    env->GetByteArrayRegion(luts, 3 * kLutSize, kLutSize, reinterpret_cast<jbyte*>(a.curves_b));
    return !env->ExceptionCheck();
}

bool writeAdjust(JNIEnv* env, const es_adjust_v2& a, jfloatArray floats, jbyteArray luts, jintArray ints) {
    float f[kAdjustFloats] = {a.hue_deg, a.saturation, a.lightness, a.contrast, a.blur_px};
    for (int i = 0; i < 3; ++i) {
        f[5 + i] = a.bal_shadows[i];
        f[8 + i] = a.bal_midtones[i];
        f[11 + i] = a.bal_highlights[i];
    }
    f[14] = a.motion_blur_px;
    f[15] = a.motion_angle_deg;
    f[16] = a.radial_blur_px;
    f[17] = a.radial_cx;
    f[18] = a.radial_cy;
    f[19] = a.sharpen_amount;
    f[20] = a.grain_amount;
    f[21] = a.halftone_px;
    const jint n[kAdjustInts] = {a.gradient_map_enabled, static_cast<jint>(a.grad_color0), static_cast<jint>(a.grad_color1)};
    if (floats == nullptr || ints == nullptr || luts == nullptr || env->GetArrayLength(floats) < kAdjustFloats ||
        env->GetArrayLength(ints) < kAdjustInts || env->GetArrayLength(luts) < 4 * kLutSize) {
        return false;
    }
    env->SetFloatArrayRegion(floats, 0, kAdjustFloats, f);
    env->SetIntArrayRegion(ints, 0, kAdjustInts, n);
    env->SetByteArrayRegion(luts, 0 * kLutSize, kLutSize, reinterpret_cast<const jbyte*>(a.curves_luma));
    env->SetByteArrayRegion(luts, 1 * kLutSize, kLutSize, reinterpret_cast<const jbyte*>(a.curves_r));
    env->SetByteArrayRegion(luts, 2 * kLutSize, kLutSize, reinterpret_cast<const jbyte*>(a.curves_g));
    env->SetByteArrayRegion(luts, 3 * kLutSize, kLutSize, reinterpret_cast<const jbyte*>(a.curves_b));
    return !env->ExceptionCheck();
}

// Octets UTF-8 d'un tableau Java -> tampon C terminé par 0 ; false si trop long ou nul.
template <std::size_t N>
bool readUtf8(JNIEnv* env, jbyteArray arr, char (&dst)[N]) {
    if (arr == nullptr) {
        return false;
    }
    const jsize len = env->GetArrayLength(arr);
    if (len < 0 || static_cast<std::size_t>(len) >= N) {
        return false;
    }
    env->GetByteArrayRegion(arr, 0, len, reinterpret_cast<jbyte*>(dst));
    dst[len] = '\0';
    return !env->ExceptionCheck();
}

// Texte : floats = [x, y, taille, angle, espacement], ints = [argb, alignement], octets UTF-8 de la police et du texte.
bool fillText(
    JNIEnv* env, jfloatArray floats, jintArray ints, jbyteArray fontId, jbyteArray text, es_text_layer_info& t
) {
    float f[5];
    jint n[2];
    if (!readFloats(env, floats, f, 5) || !readInts(env, ints, n, 2)) {
        return false;
    }
    t = es_text_layer_info{};
    t.struct_size = sizeof(es_text_layer_info);
    t.x = f[0];
    t.y = f[1];
    t.font_px = f[2];
    t.angle_deg = f[3];
    t.letter_spacing = f[4];
    t.argb = static_cast<std::uint32_t>(n[0]);
    t.align = n[1];
    return readUtf8(env, fontId, t.font_id) && readUtf8(env, text, t.utf8_text);
}

} // namespace

extern "C" {

static jlong createHandle(bool headless, jlong budgetBytes, jint canvasW, jint canvasH, jfloat dpPerPx) {
    if (budgetBytes <= 0 || canvasW <= 0 || canvasH <= 0) {
        return 0;
    }
    auto handle = std::make_unique<NativeHandle>();
    if (headless) {
        // Rendu CPU jamais initialisé (pas d'es_gl_init) : aucun tampon pleine toile, lecture des tuiles seule.
        handle->backend = std::make_unique<esquisse::CpuRenderBackend>();
    } else {
        handle->backend = esquisse::createGlesRenderBackend();
    }
    if (!handle->backend) {
        return 0;
    }

    es_config cfg{};
    cfg.budget_bytes = static_cast<uint32_t>(std::min<jlong>(budgetBytes, 0xFFFFFFFFLL));
    cfg.canvas_w = static_cast<uint32_t>(canvasW);
    cfg.canvas_h = static_cast<uint32_t>(canvasH);
    cfg.dp_per_px = dpPerPx;

    handle->engine = es_engine_create(&cfg, static_cast<esquisse::RenderBackend*>(handle->backend.get()));
    if (handle->engine == nullptr) {
        return 0;
    }

    handle->floatScratch.resize(kInitialScratchCapacity * kSampleFloatStride);
    handle->doubleScratch.resize(kInitialScratchCapacity);
    handle->sampleScratch.resize(kInitialScratchCapacity);
    return reinterpret_cast<jlong>(handle.release());
}

JNIEXPORT jlong JNICALL
Java_fr_pilmil_esquisse_engine_EsquisseEngine_nativeCreate(
    JNIEnv*, jobject,
    jlong budgetBytes, jint canvasW, jint canvasH, jfloat dpPerPx
) {
    return createHandle(false, budgetBytes, canvasW, canvasH, dpPerPx);
}

JNIEXPORT jlong JNICALL
Java_fr_pilmil_esquisse_engine_EsquisseEngine_nativeCreateHeadless(
    JNIEnv*, jobject,
    jlong budgetBytes, jint canvasW, jint canvasH, jfloat dpPerPx
) {
    return createHandle(true, budgetBytes, canvasW, canvasH, dpPerPx);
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
Java_fr_pilmil_esquisse_engine_EsquisseEngine_nativeStrokeBeginCustom(
    JNIEnv* env, jobject, jlong handle,
    jint brush, jfloat baseRadius, jint color, jfloat opacity, jlong seed,
    jfloatArray viewScreenToCanvas,
    jfloat sx, jfloat sy, jdouble tMs, jfloat pressure, jfloat touchMajor, jfloat tilt, jfloat orientation,
    jfloat grainStrength, jfloat hardness, jfloat speedSensitivity,
    jint startStyle, jint endStyle, jfloat scatter, jfloat tiltResponse, jfloat fixedAspect, jint tipShape, jfloat wetPickup
) {
    auto* h = fromJlong(handle);
    if (h == nullptr || h->engine == nullptr) {
        return ES_ERR_STATE;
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

    es_brush_overrides overrides{};
    overrides.grain_strength = grainStrength;
    overrides.hardness = hardness;
    overrides.speed_sensitivity = speedSensitivity;
    overrides.start_style = startStyle;
    overrides.end_style = endStyle;
    overrides.scatter = scatter;
    overrides.tilt_response = tiltResponse;
    overrides.fixed_aspect = fixedAspect;
    overrides.tip_shape = tipShape;
    overrides.wetness = -1.0f;   // réglage de la brosse : wetPickup n'agit que sur une zone encore humide

    return es_stroke_begin_wet(
        h->engine, brush, baseRadius, static_cast<uint32_t>(color), opacity,
        static_cast<uint64_t>(seed), view, &first, &overrides, wetPickup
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
Java_fr_pilmil_esquisse_engine_EsquisseEngine_nativeHistoryState(JNIEnv*, jobject, jlong handle) {
    auto* h = fromJlong(handle);
    return (h != nullptr && h->engine != nullptr) ? es_history_state(h->engine) : ES_ERR_ARGUMENT;
}

JNIEXPORT jlong JNICALL
Java_fr_pilmil_esquisse_engine_EsquisseEngine_nativeHistoryTopId(JNIEnv*, jobject, jlong handle) {
    auto* h = fromJlong(handle);
    return (h != nullptr && h->engine != nullptr) ? static_cast<jlong>(es_history_top_id(h->engine)) : 0;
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

JNIEXPORT jboolean JNICALL
Java_fr_pilmil_esquisse_engine_EsquisseEngine_nativeRenderFront(
    JNIEnv* env, jobject, jlong handle,
    jfloatArray viewCanvasToScreen,
    jfloatArray predFloats, jdoubleArray predTimestamps, jint predCount, jfloatArray tipOut
) {
    auto* h = fromJlong(handle);
    if (h == nullptr || h->engine == nullptr) {
        return JNI_FALSE;
    }
    float view[9];
    if (!readMatrix9(env, viewCanvasToScreen, view)) {
        return JNI_FALSE;
    }
    const es_raw_sample* predicted = nullptr;
    jint n = 0;
    if (predCount > 0 && predFloats != nullptr && predTimestamps != nullptr) {
        predicted = unpackSamples(env, h, predFloats, predTimestamps, predCount);
        if (predicted != nullptr) {
            n = predCount;
        }
    }
    float tip[2];
    const bool capture = tipOut != nullptr && env->GetArrayLength(tipOut) >= 2;
    if (es_render_front_with_tip(h->engine, view, predicted, n, capture ? tip : nullptr) == 0) {
        return JNI_FALSE;
    }
    env->SetFloatArrayRegion(tipOut, 0, 2, tip);
    return JNI_TRUE;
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
    if (h == nullptr || h->engine == nullptr || outStats == nullptr || env->GetArrayLength(outStats) < 10) {
        return;
    }
    es_mem_stats st{};
    es_mem_stats_get(h->engine, &st);
    const jlong values[10] = {
        static_cast<jlong>(st.pool_used),
        static_cast<jlong>(st.pool_total),
        static_cast<jlong>(st.arena_bytes),
        static_cast<jlong>(st.undo_ram_bytes),
        static_cast<jlong>(st.tiles_hot),
        static_cast<jlong>(st.tiles_warm),
        static_cast<jlong>(st.tiles_cold),
        static_cast<jlong>(st.readback_pending),
        static_cast<jlong>(st.group_buffer_bytes),
        static_cast<jlong>(st.mask_tiles),
    };
    env->SetLongArrayRegion(outStats, 0, 10, values);
}

// ===================================== API v2 =====================================

#define ES_JNI(ret, name) JNIEXPORT ret JNICALL Java_fr_pilmil_esquisse_engine_EsquisseEngine_##name

ES_JNI(jint, nativeLayerCount)(JNIEnv*, jobject, jlong handle) {
    es_engine* e = engineOf(handle);
    return e != nullptr ? es_layer_count(e) : ES_ERR_ARGUMENT;
}

// ints = [id, blend, visible, alphaLock, clip, mask], floats = [opacité]. Renvoie le nom, ou null si erreur.
ES_JNI(jstring, nativeLayerGet)(JNIEnv* env, jobject, jlong handle, jint index, jintArray ints, jfloatArray floats) {
    es_engine* e = engineOf(handle);
    if (e == nullptr || ints == nullptr || floats == nullptr || env->GetArrayLength(ints) < 6 ||
        env->GetArrayLength(floats) < 1) {
        return nullptr;
    }
    es_layer_info info{};
    if (es_layer_get(e, index, &info) != ES_OK) {
        return nullptr;
    }
    const jint iv[6] = {info.id, info.blend_mode, info.visible, info.alpha_lock, info.clip, es_layer_has_mask(e, info.id)};
    env->SetIntArrayRegion(ints, 0, 6, iv);
    env->SetFloatArrayRegion(floats, 0, 1, &info.opacity);
    info.name[sizeof(info.name) - 1] = '\0';
    return env->NewStringUTF(info.name);
}

ES_JNI(jint, nativeLayerSetMask)(JNIEnv*, jobject, jlong handle, jint id, jint fromSelection) {
    es_engine* e = engineOf(handle);
    return e != nullptr ? es_layer_set_mask(e, id, fromSelection) : ES_ERR_ARGUMENT;
}

// ---- v7 : limites de l'appareil et groupes (évolution 19) ----

ES_JNI(jint, nativeSetLimits)(JNIEnv*, jobject, jlong handle, jint maxGroupDepth, jint maxLayers) {
    es_engine* e = engineOf(handle);
    if (e == nullptr) {
        return ES_ERR_ARGUMENT;
    }
    es_limits limits{};
    limits.max_group_depth = static_cast<uint32_t>(std::max<jint>(maxGroupDepth, 0));
    limits.max_layers = static_cast<uint32_t>(std::max<jint>(maxLayers, 0));
    return es_set_limits(e, &limits);
}

ES_JNI(jint, nativeNodeCount)(JNIEnv*, jobject, jlong handle) {
    es_engine* e = engineOf(handle);
    return e != nullptr ? es_node_count(e) : ES_ERR_ARGUMENT;
}

// ints = [id, kind, parent, depth, expanded, blend, visible, alphaLock, clip, mask, maskEnabled, maskDefault],
// floats = [opacité]. Renvoie le nom, ou null si erreur.
ES_JNI(jstring, nativeNodeGet)(JNIEnv* env, jobject, jlong handle, jint index, jintArray ints, jfloatArray floats) {
    es_engine* e = engineOf(handle);
    if (e == nullptr || ints == nullptr || floats == nullptr || env->GetArrayLength(ints) < 12 ||
        env->GetArrayLength(floats) < 1) {
        return nullptr;
    }
    es_node_info info{};
    info.struct_size = sizeof(es_node_info);
    if (es_node_get(e, index, &info) != ES_OK) {
        return nullptr;
    }
    const jint iv[12] = {info.id,      info.kind,    info.parent_id,  info.depth,
                         info.expanded, info.blend_mode, info.visible, info.alpha_lock,
                         info.clip,     info.has_mask,   info.mask_enabled, info.mask_default};
    env->SetIntArrayRegion(ints, 0, 12, iv);
    env->SetFloatArrayRegion(floats, 0, 1, &info.opacity);
    info.name[sizeof(info.name) - 1] = '\0';
    return env->NewStringUTF(info.name);
}

ES_JNI(jint, nativeGroupAdd)(JNIEnv*, jobject, jlong handle, jint parentId, jint indexInParent) {
    es_engine* e = engineOf(handle);
    return e != nullptr ? es_group_add(e, parentId, indexInParent) : ES_ERR_ARGUMENT;
}

ES_JNI(jint, nativeGroupWrap)(JNIEnv* env, jobject, jlong handle, jintArray ids) {
    es_engine* e = engineOf(handle);
    if (e == nullptr || ids == nullptr) return ES_ERR_ARGUMENT;
    const jsize count = env->GetArrayLength(ids);
    if (count < 1 || count > 0xFFFF) return ES_ERR_ARGUMENT;
    std::vector<jint> members(static_cast<std::size_t>(count));
    env->GetIntArrayRegion(ids, 0, count, members.data());
    if (env->ExceptionCheck()) return ES_ERR_ARGUMENT;
    return es_group_wrap(e, members.data(), count);
}

ES_JNI(jint, nativeLayerReparent)(
    JNIEnv*, jobject, jlong handle, jint id, jint newParentId, jint indexInParent
) {
    es_engine* e = engineOf(handle);
    return e != nullptr ? es_layer_reparent(e, id, newParentId, indexInParent) : ES_ERR_ARGUMENT;
}

ES_JNI(jint, nativeGroupUngroup)(JNIEnv*, jobject, jlong handle, jint id) {
    es_engine* e = engineOf(handle);
    return e != nullptr ? es_group_ungroup(e, id) : ES_ERR_ARGUMENT;
}

ES_JNI(jint, nativeGroupRemove)(JNIEnv*, jobject, jlong handle, jint id) {
    es_engine* e = engineOf(handle);
    return e != nullptr ? es_group_remove(e, id) : ES_ERR_ARGUMENT;
}

ES_JNI(jint, nativeGroupFlatten)(JNIEnv*, jobject, jlong handle, jint id) {
    es_engine* e = engineOf(handle);
    return e != nullptr ? es_group_flatten(e, id) : ES_ERR_ARGUMENT;
}

ES_JNI(jint, nativeGroupSetExpanded)(JNIEnv*, jobject, jlong handle, jint id, jint expanded) {
    es_engine* e = engineOf(handle);
    return e != nullptr ? es_group_set_expanded(e, id, expanded) : ES_ERR_ARGUMENT;
}

// ---- v7 : masques de fusion 8 bits et cible d'édition (évolution 19, §4) ----

ES_JNI(jint, nativeMaskAdd)(JNIEnv*, jobject, jlong handle, jint nodeId, jint mode) {
    es_engine* e = engineOf(handle);
    return e != nullptr ? es_layer_mask_add(e, nodeId, mode) : ES_ERR_ARGUMENT;
}

ES_JNI(jint, nativeMaskRemove)(JNIEnv*, jobject, jlong handle, jint nodeId, jint apply) {
    es_engine* e = engineOf(handle);
    return e != nullptr ? es_layer_mask_remove(e, nodeId, apply) : ES_ERR_ARGUMENT;
}

ES_JNI(jint, nativeMaskInvert)(JNIEnv*, jobject, jlong handle, jint nodeId) {
    es_engine* e = engineOf(handle);
    return e != nullptr ? es_layer_mask_invert(e, nodeId) : ES_ERR_ARGUMENT;
}

ES_JNI(jint, nativeMaskSetEnabled)(JNIEnv*, jobject, jlong handle, jint nodeId, jint enabled) {
    es_engine* e = engineOf(handle);
    return e != nullptr ? es_layer_mask_set_enabled(e, nodeId, enabled) : ES_ERR_ARGUMENT;
}

// Niveaux de gris, 1 octet par pixel ; `out` doit contenir au moins w*h octets.
ES_JNI(jint, nativeMaskThumbnail)(
    JNIEnv* env, jobject, jlong handle, jint nodeId, jint maxSide, jbyteArray out, jintArray dims
) {
    auto* h = fromJlong(handle);
    if (h == nullptr || h->engine == nullptr || maxSide <= 0 || maxSide > 1024) {
        return ES_ERR_ARGUMENT;
    }
    // Le contrat C n'a pas de paramètre de taille : le tampon fait max_side² octets, comme l'exige l'en-tête.
    const std::size_t size = static_cast<std::size_t>(maxSide) * static_cast<std::size_t>(maxSide);
    std::uint8_t* buf = scratchBytes(h, size);
    int w = 0, hh = 0;
    const int rc = es_layer_mask_thumbnail(h->engine, nodeId, maxSide, buf, &w, &hh);
    if (rc != ES_OK) {
        return rc;
    }
    if (w <= 0 || hh <= 0 || static_cast<std::size_t>(w) * static_cast<std::size_t>(hh) > size ||
        !copyOut(env, out, buf, static_cast<std::size_t>(w) * static_cast<std::size_t>(hh))) {
        return ES_ERR_ARGUMENT;
    }
    writeDims(env, dims, w, hh);
    return ES_OK;
}

ES_JNI(jint, nativeEditTargetSet)(JNIEnv*, jobject, jlong handle, jint target) {
    es_engine* e = engineOf(handle);
    return e != nullptr ? es_edit_target_set(e, target) : ES_ERR_ARGUMENT;
}

ES_JNI(jint, nativeEditTargetGet)(JNIEnv*, jobject, jlong handle) {
    es_engine* e = engineOf(handle);
    return e != nullptr ? es_edit_target_get(e) : ES_ERR_ARGUMENT;
}

ES_JNI(jint, nativeEditTargetSetNode)(JNIEnv*, jobject, jlong handle, jint nodeId) {
    es_engine* e = engineOf(handle);
    return e != nullptr ? es_edit_target_set_node(e, nodeId) : ES_ERR_ARGUMENT;
}

ES_JNI(jint, nativeLayerMove)(JNIEnv*, jobject, jlong handle, jint id, jint newIndex) {
    es_engine* e = engineOf(handle);
    return e != nullptr ? es_layer_move(e, id, newIndex) : ES_ERR_ARGUMENT;
}

ES_JNI(jint, nativeLayerSetName)(JNIEnv* env, jobject, jlong handle, jint id, jstring name) {
    es_engine* e = engineOf(handle);
    std::string utf8;
    if (e == nullptr || !readString(env, name, utf8)) {
        return ES_ERR_ARGUMENT;
    }
    return es_layer_set_name(e, id, utf8.c_str());
}

ES_JNI(jint, nativeLayerThumbnail)(
    JNIEnv* env, jobject, jlong handle, jint id, jint maxSide, jbyteArray out, jintArray dims
) {
    auto* h = fromJlong(handle);
    if (h == nullptr || h->engine == nullptr || maxSide <= 0 || maxSide > 1024) {
        return ES_ERR_ARGUMENT;
    }
    const std::size_t size = static_cast<std::size_t>(maxSide) * maxSide * 4u;
    std::uint8_t* buf = scratchBytes(h, size);
    int w = 0, hh = 0;
    const int rc = es_layer_thumbnail(h->engine, id, maxSide, buf, &w, &hh);
    if (rc != ES_OK) {
        return rc;
    }
    if (!copyOut(env, out, buf, static_cast<std::size_t>(w) * hh * 4u)) {
        return ES_ERR_ARGUMENT;
    }
    writeDims(env, dims, w, hh);
    return ES_OK;
}

ES_JNI(jint, nativeSetSymmetryOrganic)(JNIEnv*, jobject, jlong handle, jfloat amount) {
    es_engine* e = engineOf(handle);
    return e != nullptr ? es_set_symmetry_organic(e, amount) : ES_ERR_ARGUMENT;
}

ES_JNI(jint, nativeSetSymmetry)(JNIEnv*, jobject, jlong handle, jint mode, jfloat cx, jfloat cy, jint count) {
    es_engine* e = engineOf(handle);
    return e != nullptr ? es_set_symmetry(e, mode, cx, cy, count) : ES_ERR_ARGUMENT;
}

ES_JNI(jint, nativeSetStabilization)(JNIEnv*, jobject, jlong handle, jfloat amount) {
    es_engine* e = engineOf(handle);
    return e != nullptr ? es_set_stabilization(e, amount) : ES_ERR_ARGUMENT;
}

ES_JNI(jint, nativeSetSimSpeed)(JNIEnv*, jobject, jlong handle, jfloat minSpeed, jfloat range) {
    es_engine* e = engineOf(handle);
    return e != nullptr ? es_set_sim_speed(e, minSpeed, range) : ES_ERR_ARGUMENT;
}

// Sans moteur : appelée depuis l'interface. out : 10 flottants dans l'ordre de es_calibration.
ES_JNI(jint, nativeCalibrate)(
    JNIEnv* env, jobject, jfloatArray steadyFloats, jdoubleArray steadyTimes, jint steadyCount,
    jfloatArray variedFloats, jdoubleArray variedTimes, jint variedCount, jfloat dpPerPx, jfloatArray out
) {
    if (out == nullptr || env->GetArrayLength(out) < 10) {
        return ES_ERR_ARGUMENT;
    }
    NativeHandle steady;
    NativeHandle varied;
    const es_raw_sample* a = unpackSamples(env, &steady, steadyFloats, steadyTimes, steadyCount);
    const es_raw_sample* b = unpackSamples(env, &varied, variedFloats, variedTimes, variedCount);
    es_calibration c{};
    const int rc = es_calibrate_input(a, a != nullptr ? steadyCount : 0, b, b != nullptr ? variedCount : 0,
                                      dpPerPx, &c);
    if (rc == ES_OK) {
        const jfloat values[10] = {
            static_cast<jfloat>(c.has_stabilization), static_cast<jfloat>(c.stabilization_pct),
            c.residual_raw_dp, c.residual_chosen_dp, static_cast<jfloat>(c.has_pressure), c.pressure_min,
            c.pressure_max, static_cast<jfloat>(c.has_speed), c.speed_min_dp_per_ms, c.speed_range_dp_per_ms};
        env->SetFloatArrayRegion(out, 0, 10, values);
    }
    return rc;
}

ES_JNI(jint, nativeStrokeConstrain)(JNIEnv*, jobject, jlong handle, jint constrained) {
    es_engine* e = engineOf(handle);
    return e != nullptr ? es_stroke_constrain(e, constrained) : ES_ERR_ARGUMENT;
}

static_assert(ES_QUICKSHAPE_HOLD_MS == 350, "EsquisseConstants.QUICKSHAPE_HOLD_MS doit rester égal à ES_QUICKSHAPE_HOLD_MS");

ES_JNI(jint, nativeStrokeShapeState)(JNIEnv*, jobject, jlong handle) {
    es_engine* e = engineOf(handle);
    return e != nullptr ? es_stroke_shape_state(e) : 0;
}

ES_JNI(jint, nativeSetInputOptions)(JNIEnv*, jobject, jlong handle, jfloat pullDp, jint quickShape) {
    es_engine* e = engineOf(handle);
    return e != nullptr ? es_set_input_options(e, pullDp, quickShape) : ES_ERR_ARGUMENT;
}

ES_JNI(jint, nativeSetShading)(JNIEnv*, jobject, jlong handle, jint on, jfloat tiltRad) {
    es_engine* e = engineOf(handle);
    return e != nullptr ? es_set_shading(e, on, tiltRad) : ES_ERR_ARGUMENT;
}

ES_JNI(jint, nativeSetPresentOptions)(
    JNIEnv*, jobject, jlong handle, jint paper, jfloat grain, jint grayscale, jint grid, jfloat spacing, jint gridColor
) {
    es_engine* e = engineOf(handle);
    return e != nullptr
        ? es_set_present_options(e, static_cast<uint32_t>(paper), grain, grayscale, grid, spacing,
                                 static_cast<uint32_t>(gridColor))
        : ES_ERR_ARGUMENT;
}

// Couleur 0xAARRGGBB (0..2^32-1) ou code d'erreur négatif.
ES_JNI(jlong, nativePickColor)(JNIEnv*, jobject, jlong handle, jfloat cx, jfloat cy) {
    es_engine* e = engineOf(handle);
    if (e == nullptr) {
        return ES_ERR_ARGUMENT;
    }
    uint32_t argb = 0;
    const int rc = es_pick_color(e, cx, cy, &argb);
    return rc == ES_OK ? static_cast<jlong>(argb) : static_cast<jlong>(rc);
}

ES_JNI(jlong, nativePickColorLayer)(
    JNIEnv*, jobject, jlong handle, jfloat cx, jfloat cy, jint layerId
) {
    es_engine* e = engineOf(handle);
    if (e == nullptr) {
        return ES_ERR_ARGUMENT;
    }
    uint32_t argb = 0;
    const int rc = es_pick_color_layer(e, cx, cy, layerId, &argb);
    return rc == ES_OK ? static_cast<jlong>(argb) : static_cast<jlong>(rc);
}

ES_JNI(jint, nativeReadCompositePatch)(
    JNIEnv* env, jobject, jlong handle, jint x, jint y, jint w, jint hh, jbyteArray out
) {
    auto* h = fromJlong(handle);
    if (h == nullptr || h->engine == nullptr || w <= 0 || hh <= 0 || w > 256 || hh > 256) {
        return ES_ERR_ARGUMENT;
    }
    const std::size_t size = static_cast<std::size_t>(w) * hh * 4u;
    std::uint8_t* buf = scratchBytes(h, size);
    const int rc = es_read_composite_patch(h->engine, x, y, w, hh, buf);
    if (rc != ES_OK) {
        return rc;
    }
    return copyOut(env, out, buf, size) ? ES_OK : ES_ERR_ARGUMENT;
}

ES_JNI(jint, nativeSetFillUnder)(JNIEnv*, jobject, jlong handle, jint px) {
    es_engine* e = engineOf(handle);
    return e != nullptr ? es_set_fill_under(e, px) : ES_ERR_ARGUMENT;
}

ES_JNI(jint, nativeLayerSetRelief)(JNIEnv*, jobject, jlong handle, jint id, jboolean enabled) {
    es_engine* e = engineOf(handle);
    return e != nullptr ? es_layer_set_relief(e, id, enabled == JNI_TRUE ? 1 : 0) : ES_ERR_ARGUMENT;
}

ES_JNI(jint, nativeLayerGetRelief)(JNIEnv*, jobject, jlong handle, jint id) {
    es_engine* e = engineOf(handle);
    return e != nullptr ? es_layer_get_relief(e, id) : ES_ERR_ARGUMENT;
}

ES_JNI(jint, nativeFill)(
    JNIEnv*, jobject, jlong handle, jfloat cx, jfloat cy, jint argb, jfloat tol, jint gapPx, jint refAll
) {
    es_engine* e = engineOf(handle);
    return e != nullptr ? es_fill(e, cx, cy, static_cast<uint32_t>(argb), tol, gapPx, refAll) : ES_ERR_ARGUMENT;
}

// rgba : ByteBuffer direct (RGBA8 non prémultiplié, w * h * 4 octets).
ES_JNI(jint, nativeImportImage)(JNIEnv* env, jobject, jlong handle, jobject rgba, jint w, jint hh, jint mode) {
    es_engine* e = engineOf(handle);
    if (e == nullptr || rgba == nullptr || w <= 0 || hh <= 0) {
        return ES_ERR_ARGUMENT;
    }
    const auto* data = static_cast<const uint8_t*>(env->GetDirectBufferAddress(rgba));
    if (data == nullptr || static_cast<std::int64_t>(env->GetDirectBufferCapacity(rgba)) <
                               static_cast<std::int64_t>(w) * hh * 4) {
        return ES_ERR_ARGUMENT;
    }
    return es_import_image(e, data, w, hh, mode);
}

ES_JNI(jint, nativeExportOra)(JNIEnv* env, jobject, jlong handle, jstring path) {
    es_engine* e = engineOf(handle);
    std::string p;
    return (e != nullptr && readString(env, path, p)) ? es_export_ora(e, p.c_str()) : ES_ERR_ARGUMENT;
}

ES_JNI(jint, nativeExportPsd)(JNIEnv* env, jobject, jlong handle, jstring path) {
    es_engine* e = engineOf(handle);
    std::string p;
    return (e != nullptr && readString(env, path, p)) ? es_export_psd(e, p.c_str()) : ES_ERR_ARGUMENT;
}

ES_JNI(jint, nativeExportPng)(JNIEnv* env, jobject, jlong handle, jstring path, jint withPaper) {
    es_engine* e = engineOf(handle);
    std::string p;
    return (e != nullptr && readString(env, path, p)) ? es_export_png(e, p.c_str(), withPaper) : ES_ERR_ARGUMENT;
}

ES_JNI(jint, nativeGenerateGuidedFlats)(JNIEnv* env, jobject, jlong handle,
                                       jint referenceId, jintArray marks, jint gapPx) {
    if (marks == nullptr) return ES_ERR_ARGUMENT;
    const auto size = env->GetArrayLength(marks);
    if (size <= 0 || size > 255 * 3 || size % 3 != 0) return ES_ERR_ARGUMENT;
    std::vector<jint> values(size);
    env->GetIntArrayRegion(marks, 0, size, values.data());
    if (env->ExceptionCheck()) return ES_ERR_ARGUMENT;
    return es_generate_guided_flats(engineOf(handle), referenceId, values.data(), size / 3, gapPx);
}

ES_JNI(jint, nativeRecolorFlat)(JNIEnv*, jobject, jlong handle, jint id, jint label, jint from, jint to) {
    return es_recolor_flat(engineOf(handle), id, label, static_cast<std::uint32_t>(from),
                           static_cast<std::uint32_t>(to));
}

ES_JNI(jint, nativeAddLinkedRaster)(JNIEnv*, jobject, jlong handle, jint source, jint index) {
    return es_layer_add_linked_raster(engineOf(handle), source, index);
}

ES_JNI(jint, nativeLinkedRasterSource)(JNIEnv*, jobject, jlong handle, jint id) {
    return es_layer_get_linked_raster_source(engineOf(handle), id);
}

ES_JNI(jint, nativeDetachLinkedRaster)(JNIEnv*, jobject, jlong handle, jint id) {
    return es_layer_detach_linked_raster(engineOf(handle), id);
}

ES_JNI(jint, nativeAddSheetLink)(JNIEnv* env, jobject, jlong handle, jstring sheet, jint source, jint index) {
    std::string name;
    if (!readString(env, sheet, name)) return ES_ERR_ARGUMENT;
    return es_layer_add_sheet_link(engineOf(handle), name.c_str(), source, index);
}

// out = [calque source, lisible]. Renvoie le dossier du feuillet source, ou null sans lien.
ES_JNI(jstring, nativeSheetLink)(JNIEnv* env, jobject, jlong handle, jint id, jintArray out) {
    if (out == nullptr || env->GetArrayLength(out) != 2) return nullptr;
    char sheet[129]{};
    int readable = 0;
    const int source = es_layer_get_sheet_link(engineOf(handle), id, sheet, sizeof(sheet), &readable);
    if (source <= 0) return nullptr;
    const jint values[2] = {source, readable};
    env->SetIntArrayRegion(out, 0, 2, values);
    return env->NewStringUTF(sheet);
}

ES_JNI(jint, nativeLayerGetRasterAffine)(JNIEnv* env, jobject, jlong handle, jint id, jfloatArray matrix) {
    if (matrix == nullptr || env->GetArrayLength(matrix) != 6) return ES_ERR_ARGUMENT;
    float values[6]{};
    const int result = es_layer_get_raster_affine(engineOf(handle), id, values);
    if (result == ES_OK) env->SetFloatArrayRegion(matrix, 0, 6, values);
    return result;
}

ES_JNI(jint, nativeLayerSetRasterAffine)(JNIEnv* env, jobject, jlong handle, jint id, jfloatArray matrix) {
    if (matrix == nullptr || env->GetArrayLength(matrix) != 6) return ES_ERR_ARGUMENT;
    float values[6]{};
    env->GetFloatArrayRegion(matrix, 0, 6, values);
    if (env->ExceptionCheck()) return ES_ERR_ARGUMENT;
    return es_layer_set_raster_affine(engineOf(handle), id, values);
}

ES_JNI(jint, nativeLayerSetVisibility)(JNIEnv* env, jobject, jlong handle,
                                      jintArray ids, jbyteArray flags) {
    auto* e = engineOf(handle);
    if (e == nullptr || ids == nullptr || flags == nullptr) return ES_ERR_ARGUMENT;
    const auto count = env->GetArrayLength(ids);
    if (count != env->GetArrayLength(flags) || count > 65535) return ES_ERR_ARGUMENT;
    std::vector<jint> javaIds(count);
    std::vector<jbyte> javaFlags(count);
    env->GetIntArrayRegion(ids, 0, count, javaIds.data());
    env->GetByteArrayRegion(flags, 0, count, javaFlags.data());
    if (env->ExceptionCheck()) return ES_ERR_ARGUMENT;
    const std::vector<std::uint32_t> nativeIds(javaIds.begin(), javaIds.end());
    const std::vector<std::uint8_t> nativeFlags(javaFlags.begin(), javaFlags.end());
    return es_layer_set_visibility(e, nativeIds.data(), nativeFlags.data(), count);
}

ES_JNI(jint, nativeExportPngRegionScaled)(JNIEnv* env, jobject, jlong handle, jstring path,
                                             jint left, jint top, jint right, jint bottom,
                                             jint width, jint height) {
    auto* e = engineOf(handle);
    std::string file;
    if (e == nullptr || !readString(env, path, file)) return ES_ERR_ARGUMENT;
    return es_export_png_region_scaled(e, file.c_str(), left, top, right, bottom, width, height);
}

ES_JNI(jint, nativeExportPngRegion)(JNIEnv* env, jobject, jlong handle, jstring path,
                                       jint left, jint top, jint right, jint bottom) {
    es_engine* e = engineOf(handle);
    std::string p;
    return (e != nullptr && readString(env, path, p))
        ? es_export_png_region(e, p.c_str(), left, top, right, bottom) : ES_ERR_ARGUMENT;
}

ES_JNI(jint, nativeExportJpg)(JNIEnv* env, jobject, jlong handle, jstring path, jint quality) {
    es_engine* e = engineOf(handle);
    std::string p;
    return (e != nullptr && readString(env, path, p)) ? es_export_jpg(e, p.c_str(), quality) : ES_ERR_ARGUMENT;
}

ES_JNI(jint, nativeVectorLayerAdd)(JNIEnv*, jobject, jlong handle, jint parentId, jint indexInParent) {
    es_engine* e = engineOf(handle);
    return e != nullptr ? es_vector_layer_add(e, parentId, indexInParent) : ES_ERR_ARGUMENT;
}

ES_JNI(jint, nativeVectorPathCount)(JNIEnv*, jobject, jlong handle, jint layerId) {
    es_engine* e = engineOf(handle);
    return e != nullptr ? es_vector_path_count(e, layerId) : ES_ERR_ARGUMENT;
}

// outHeaderInts = [id, strokeArgb, fillArgb, cap, join, closed, variableWidth] (7),
// outHeaderFloats = [strokeWidth, opacity] (2),
// outNodes = [x, y, inX, inY, outX, outY, width] * maxNodes (ou null). Retourne node_count ou erreur négative.
ES_JNI(jint, nativeVectorPathGet)(
    JNIEnv* env, jobject, jlong handle, jint layerId, jint pathIndex,
    jintArray outHeaderInts, jfloatArray outHeaderFloats, jfloatArray outNodes
) {
    es_engine* e = engineOf(handle);
    if (e == nullptr || outHeaderInts == nullptr || outHeaderFloats == nullptr ||
        env->GetArrayLength(outHeaderInts) < 7 || env->GetArrayLength(outHeaderFloats) < 2) {
        return ES_ERR_ARGUMENT;
    }
    const int maxNodes = (outNodes != nullptr) ? (env->GetArrayLength(outNodes) / 7) : 0;
    std::vector<es_vector_node> nodes(static_cast<std::size_t>(std::max(0, maxNodes)));
    es_vector_path_header hdr{};
    hdr.struct_size = sizeof(es_vector_path_header);
    const int rc = es_vector_path_get(
        e, layerId, pathIndex, &hdr, maxNodes > 0 ? nodes.data() : nullptr, maxNodes);
    if (rc != ES_OK) {
        return rc;
    }
    const jint hi[7] = {
        static_cast<jint>(hdr.id),
        static_cast<jint>(hdr.stroke_argb),
        static_cast<jint>(hdr.fill_argb),
        hdr.cap,
        hdr.join,
        hdr.closed,
        hdr.variable_width,
    };
    const jfloat hf[2] = {hdr.stroke_width, hdr.opacity};
    env->SetIntArrayRegion(outHeaderInts, 0, 7, hi);
    env->SetFloatArrayRegion(outHeaderFloats, 0, 2, hf);
    const int copyN = std::min(maxNodes, hdr.node_count);
    if (outNodes != nullptr && copyN > 0) {
        std::vector<jfloat> packed(static_cast<std::size_t>(copyN) * 7u);
        for (int i = 0; i < copyN; ++i) {
            const es_vector_node& n = nodes[static_cast<std::size_t>(i)];
            const std::size_t base = static_cast<std::size_t>(i) * 7u;
            packed[base] = n.x;
            packed[base + 1] = n.y;
            packed[base + 2] = n.in_x;
            packed[base + 3] = n.in_y;
            packed[base + 4] = n.out_x;
            packed[base + 5] = n.out_y;
            packed[base + 6] = n.width;
        }
        env->SetFloatArrayRegion(outNodes, 0, copyN * 7, packed.data());
    }
    return hdr.node_count;
}

ES_JNI(jint, nativeVectorPathHit)(
    JNIEnv*, jobject, jlong handle, jint layerId, jfloat cx, jfloat cy, jfloat tolerancePx
) {
    es_engine* e = engineOf(handle);
    return e != nullptr ? es_vector_path_hit(e, layerId, cx, cy, tolerancePx) : ES_ERR_ARGUMENT;
}

ES_JNI(jint, nativeVectorPathAdd)(
    JNIEnv* env, jobject, jlong handle, jint layerId,
    jintArray headerInts, jfloatArray headerFloats, jfloatArray nodesArr, jint nodeCount
) {
    es_engine* e = engineOf(handle);
    if (e == nullptr || headerInts == nullptr || headerFloats == nullptr ||
        env->GetArrayLength(headerInts) < 7 || env->GetArrayLength(headerFloats) < 2 ||
        nodeCount < 0 || (nodeCount > 0 && (nodesArr == nullptr || env->GetArrayLength(nodesArr) < nodeCount * 7))) {
        return ES_ERR_ARGUMENT;
    }
    jint hi[7]{};
    jfloat hf[2]{};
    env->GetIntArrayRegion(headerInts, 0, 7, hi);
    env->GetFloatArrayRegion(headerFloats, 0, 2, hf);
    std::vector<es_vector_node> nodes(static_cast<std::size_t>(nodeCount));
    if (nodeCount > 0) {
        std::vector<jfloat> packed(static_cast<std::size_t>(nodeCount) * 7u);
        env->GetFloatArrayRegion(nodesArr, 0, nodeCount * 7, packed.data());
        for (int i = 0; i < nodeCount; ++i) {
            const std::size_t base = static_cast<std::size_t>(i) * 7u;
            nodes[static_cast<std::size_t>(i)] = es_vector_node{
                packed[base], packed[base + 1], packed[base + 2], packed[base + 3],
                packed[base + 4], packed[base + 5], packed[base + 6],
            };
        }
    }
    es_vector_path_header hdr{};
    hdr.struct_size = sizeof(es_vector_path_header);
    hdr.id = static_cast<uint32_t>(hi[0]);
    hdr.stroke_argb = static_cast<uint32_t>(hi[1]);
    hdr.fill_argb = static_cast<uint32_t>(hi[2]);
    hdr.stroke_width = hf[0];
    hdr.opacity = hf[1];
    hdr.cap = hi[3];
    hdr.join = hi[4];
    hdr.closed = hi[5];
    hdr.variable_width = hi[6];
    hdr.node_count = nodeCount;
    return es_vector_path_add(e, layerId, &hdr, nodeCount > 0 ? nodes.data() : nullptr, nodeCount);
}

ES_JNI(jint, nativeVectorPathUpdate)(
    JNIEnv* env, jobject, jlong handle, jint layerId, jint pathIndex,
    jintArray headerInts, jfloatArray headerFloats, jfloatArray nodesArr, jint nodeCount
) {
    es_engine* e = engineOf(handle);
    if (e == nullptr || headerInts == nullptr || headerFloats == nullptr ||
        env->GetArrayLength(headerInts) < 7 || env->GetArrayLength(headerFloats) < 2 ||
        nodeCount < 0 || (nodeCount > 0 && (nodesArr == nullptr || env->GetArrayLength(nodesArr) < nodeCount * 7))) {
        return ES_ERR_ARGUMENT;
    }
    jint hi[7]{};
    jfloat hf[2]{};
    env->GetIntArrayRegion(headerInts, 0, 7, hi);
    env->GetFloatArrayRegion(headerFloats, 0, 2, hf);
    std::vector<es_vector_node> nodes(static_cast<std::size_t>(nodeCount));
    if (nodeCount > 0) {
        std::vector<jfloat> packed(static_cast<std::size_t>(nodeCount) * 7u);
        env->GetFloatArrayRegion(nodesArr, 0, nodeCount * 7, packed.data());
        for (int i = 0; i < nodeCount; ++i) {
            const std::size_t base = static_cast<std::size_t>(i) * 7u;
            nodes[static_cast<std::size_t>(i)] = es_vector_node{
                packed[base], packed[base + 1], packed[base + 2], packed[base + 3],
                packed[base + 4], packed[base + 5], packed[base + 6],
            };
        }
    }
    es_vector_path_header hdr{};
    hdr.struct_size = sizeof(es_vector_path_header);
    hdr.id = static_cast<uint32_t>(hi[0]);
    hdr.stroke_argb = static_cast<uint32_t>(hi[1]);
    hdr.fill_argb = static_cast<uint32_t>(hi[2]);
    hdr.stroke_width = hf[0];
    hdr.opacity = hf[1];
    hdr.cap = hi[3];
    hdr.join = hi[4];
    hdr.closed = hi[5];
    hdr.variable_width = hi[6];
    hdr.node_count = nodeCount;
    return es_vector_path_update(e, layerId, pathIndex, &hdr, nodeCount > 0 ? nodes.data() : nullptr, nodeCount);
}

ES_JNI(jint, nativeVectorPathRemove)(JNIEnv*, jobject, jlong handle, jint layerId, jint pathIndex) {
    es_engine* e = engineOf(handle);
    return e != nullptr ? es_vector_path_remove(e, layerId, pathIndex) : ES_ERR_ARGUMENT;
}

ES_JNI(jint, nativeVectorPathTranslate)(
    JNIEnv*, jobject, jlong handle, jint layerId, jint pathIndex, jfloat dx, jfloat dy
) {
    es_engine* e = engineOf(handle);
    return e != nullptr ? es_vector_path_translate(e, layerId, pathIndex, dx, dy) : ES_ERR_ARGUMENT;
}

ES_JNI(jint, nativeVectorLayerRasterize)(JNIEnv*, jobject, jlong handle, jint layerId) {
    es_engine* e = engineOf(handle);
    return e != nullptr ? es_vector_layer_rasterize(e, layerId) : ES_ERR_ARGUMENT;
}

ES_JNI(jint, nativeVectorEraserSkipped)(JNIEnv*, jobject, jlong handle) {
    es_engine* e = engineOf(handle);
    return e != nullptr ? es_vector_eraser_skipped(e) : 0;
}

ES_JNI(jint, nativeVectorEraseIntersection)(JNIEnv*, jobject, jlong handle, jint layerId, jfloat cx, jfloat cy,
                                            jfloat tolerance) {
    es_engine* e = engineOf(handle);
    return e != nullptr ? es_vector_erase_intersection(e, layerId, cx, cy, tolerance) : ES_ERR_ARGUMENT;
}

ES_JNI(jint, nativeShadingPass)(JNIEnv*, jobject, jlong handle, jint sourceId, jfloat lightX, jfloat lightY,
                                jint distancePx, jint argb) {
    es_engine* e = engineOf(handle);
    return e != nullptr
               ? es_shading_pass(e, sourceId, lightX, lightY, distancePx, static_cast<uint32_t>(argb))
               : ES_ERR_ARGUMENT;
}

ES_JNI(jint, nativeExportSvg)(JNIEnv* env, jobject, jlong handle, jstring path, jint flags) {
    es_engine* e = engineOf(handle);
    std::string p;
    return (e != nullptr && readString(env, path, p)) ? es_export_svg(e, p.c_str(), flags) : ES_ERR_ARGUMENT;
}

ES_JNI(jint, nativeMergePeer)(JNIEnv* env, jobject, jlong handle, jstring dir, jstring label, jintArray out) {
    es_engine* e = engineOf(handle);
    std::string d, l;
    if (e == nullptr || !readString(env, dir, d) || !readString(env, label, l) || env->GetArrayLength(out) < 5) {
        return ES_ERR_ARGUMENT;
    }
    es_peer_merge_report r{};
    const int rc = es_doc_merge_peer(e, d.c_str(), l.c_str(), &r);
    const jint counts[5] = {r.added, r.versions, r.conflicts, r.removed_by_peer, r.skipped};
    env->SetIntArrayRegion(out, 0, 5, counts);
    return rc;
}

ES_JNI(jint, nativeImportSvgLayer)(JNIEnv* env, jobject, jlong handle, jstring path) {
    es_engine* e = engineOf(handle);
    std::string p;
    return (e != nullptr && readString(env, path, p)) ? es_import_svg_layer(e, p.c_str()) : ES_ERR_ARGUMENT;
}

ES_JNI(jint, nativeExportBand)(
    JNIEnv* env, jobject, jlong handle, jfloat scale, jint y0, jint rows, jbyteArray out, jint outSize
) {
    auto* h = fromJlong(handle);
    if (h == nullptr || h->engine == nullptr || rows <= 0 || outSize <= 0) {
        return ES_ERR_ARGUMENT;
    }
    std::uint8_t* buf = scratchBytes(h, static_cast<std::size_t>(outSize));
    const int rc = es_export_band(h->engine, scale, y0, rows, buf);
    if (rc != ES_OK) {
        return rc;
    }
    return copyOut(env, out, buf, static_cast<std::size_t>(outSize)) ? ES_OK : ES_ERR_ARGUMENT;
}

ES_JNI(jint, nativeRenderThumbnail)(JNIEnv* env, jobject, jlong handle, jint maxSide, jbyteArray out, jintArray dims,
                                  jint frameId, jint bgLayerId) {
    auto* h = fromJlong(handle);
    if (h == nullptr || h->engine == nullptr || maxSide <= 0 || maxSide > 2048) {
        return ES_ERR_ARGUMENT;
    }
    std::uint8_t* buf = scratchBytes(h, static_cast<std::size_t>(maxSide) * maxSide * 4u);
    int w = 0, hh = 0;
    const int rc = frameId > 0
        ? es_render_animation_frame(h->engine, frameId, bgLayerId, maxSide, buf, &w, &hh)
        : es_render_thumbnail(h->engine, maxSide, buf, &w, &hh);
    if (rc != ES_OK) {
        return rc;
    }
    if (!copyOut(env, out, buf, static_cast<std::size_t>(w) * hh * 4u)) {
        return ES_ERR_ARGUMENT;
    }
    writeDims(env, dims, w, hh);
    return ES_OK;
}

ES_JNI(jint, nativeThumbnailStep)(JNIEnv* env, jobject, jlong handle, jint maxSide, jboolean restart, jint budgetUs,
                                  jbyteArray out, jintArray dims) {
    auto* h = fromJlong(handle);
    if (h == nullptr || h->engine == nullptr || maxSide <= 0 || maxSide > 512) {
        return ES_ERR_ARGUMENT;
    }
    std::uint8_t* buf = scratchBytes(h, static_cast<std::size_t>(maxSide) * maxSide * 4u);
    int w = 0, hh = 0;
    const int rc = es_thumbnail_step(h->engine, maxSide, restart == JNI_TRUE ? 1 : 0, budgetUs, buf, &w, &hh);
    if (rc != ES_OK) {
        return rc;
    }
    if (!copyOut(env, out, buf, static_cast<std::size_t>(w) * hh * 4u)) {
        return ES_ERR_ARGUMENT;
    }
    writeDims(env, dims, w, hh);
    return ES_OK;
}

ES_JNI(jint, nativeHistoryCount)(JNIEnv*, jobject, jlong handle) {
    es_engine* e = engineOf(handle);
    return e != nullptr ? es_history_count(e) : ES_ERR_ARGUMENT;
}

ES_JNI(jint, nativeHistoryFork)(JNIEnv* env, jobject, jlong handle, jint step, jstring destDir) {
    es_engine* e = engineOf(handle);
    std::string d;
    return (e != nullptr && readString(env, destDir, d)) ? es_history_fork(e, step, d.c_str()) : ES_ERR_ARGUMENT;
}

ES_JNI(jint, nativeHistoryRestyleFork)(
    JNIEnv* env, jobject, jlong handle, jint step, jint argb, jfloat baseRadius, jfloat opacity, jstring destDir
) {
    es_engine* e = engineOf(handle);
    std::string d;
    return (e != nullptr && readString(env, destDir, d))
        ? es_history_restyle_fork(e, step, static_cast<uint32_t>(argb), baseRadius, opacity, d.c_str())
        : ES_ERR_ARGUMENT;
}

ES_JNI(jint, nativeHistoryPreview)(
    JNIEnv* env, jobject, jlong handle, jint step, jint maxSide, jbyteArray out, jintArray dims
) {
    auto* h = fromJlong(handle);
    if (h == nullptr || h->engine == nullptr || maxSide <= 0 || maxSide > 1024) {
        return ES_ERR_ARGUMENT;
    }
    std::uint8_t* buf = scratchBytes(h, static_cast<std::size_t>(maxSide) * maxSide * 4u);
    int w = 0, hh = 0;
    const int rc = es_history_preview(h->engine, step, maxSide, buf, &w, &hh);
    if (rc != ES_OK) {
        return rc;
    }
    if (!copyOut(env, out, buf, static_cast<std::size_t>(w) * hh * 4u)) {
        return ES_ERR_ARGUMENT;
    }
    writeDims(env, dims, w, hh);
    return ES_OK;
}

ES_JNI(jintArray, nativeHistoryMarkers)(JNIEnv* env, jobject, jlong handle) {
    es_engine* e = engineOf(handle);
    if (e == nullptr) {
        return env->NewIntArray(0);
    }
    const int count = es_history_markers(e, nullptr, 0);
    if (count <= 0) {
        return env->NewIntArray(0);
    }
    std::vector<es_history_marker> markers(static_cast<std::size_t>(count));
    const int written = es_history_markers(e, markers.data(), count);
    if (written <= 0) {
        return env->NewIntArray(0);
    }
    std::vector<jint> flat(static_cast<std::size_t>(written) * 3u);
    for (int i = 0; i < written; ++i) {
        flat[static_cast<std::size_t>(i) * 3u + 0u] = markers[static_cast<std::size_t>(i)].step;
        flat[static_cast<std::size_t>(i) * 3u + 1u] = static_cast<jint>(markers[static_cast<std::size_t>(i)].kind);
        flat[static_cast<std::size_t>(i) * 3u + 2u] = markers[static_cast<std::size_t>(i)].layer_id;
    }
    jintArray arr = env->NewIntArray(written * 3);
    if (arr != nullptr) {
        env->SetIntArrayRegion(arr, 0, written * 3, flat.data());
    }
    return arr;
}

ES_JNI(jint, nativeHistoryForkLayer)(JNIEnv*, jobject, jlong handle, jint step, jint layerId) {
    es_engine* e = engineOf(handle);
    return e != nullptr ? es_history_fork_layer(e, step, layerId) : ES_ERR_ARGUMENT;
}

ES_JNI(jint, nativeHistoryStrokeAt)(JNIEnv*, jobject, jlong handle, jfloat x, jfloat y, jfloat tolerance) {
    es_engine* e = engineOf(handle);
    return e != nullptr ? es_history_stroke_at(e, x, y, tolerance) : 0;
}

ES_JNI(jint, nativeHistoryCanSelectiveUndo)(JNIEnv*, jobject, jlong handle, jint step) {
    es_engine* e = engineOf(handle);
    return e != nullptr ? es_history_can_selective_undo(e, step) : 0;
}

ES_JNI(jint, nativeHistorySelectiveUndo)(JNIEnv*, jobject, jlong handle, jint step) {
    es_engine* e = engineOf(handle);
    return e != nullptr ? es_history_selective_undo(e, step) : ES_ERR_ARGUMENT;
}

ES_JNI(jint, nativeHistoryStepLayer)(JNIEnv*, jobject, jlong handle, jint step) {
    es_engine* e = engineOf(handle);
    return e != nullptr ? es_history_step_layer(e, step) : 0;
}

ES_JNI(jint, nativeHistorySelectiveFade)(JNIEnv*, jobject, jlong handle, jint step, jfloat keep) {
    es_engine* e = engineOf(handle);
    return e != nullptr ? es_history_selective_fade(e, step, keep) : ES_ERR_ARGUMENT;
}

ES_JNI(jint, nativeHistorySelectivePreview)(
    JNIEnv* env, jobject, jlong handle, jint step, jfloat keep, jint maxSide, jbyteArray out, jintArray dims
) {
    auto* h = fromJlong(handle);
    if (h == nullptr || h->engine == nullptr || maxSide <= 0 || maxSide > 1024) {
        return ES_ERR_ARGUMENT;
    }
    std::uint8_t* buf = scratchBytes(h, static_cast<std::size_t>(maxSide) * maxSide * 4u);
    int w = 0, hh = 0;
    const int rc = es_history_selective_preview(h->engine, step, keep, maxSide, buf, &w, &hh);
    if (rc != ES_OK) {
        return rc;
    }
    if (!copyOut(env, out, buf, static_cast<std::size_t>(w) * hh * 4u)) {
        return ES_ERR_ARGUMENT;
    }
    writeDims(env, dims, w, hh);
    return ES_OK;
}

ES_JNI(jint, nativeTimelapseSetHiddenLayers)(JNIEnv* env, jobject, jlong handle, jintArray ids) {
    es_engine* e = engineOf(handle);
    if (e == nullptr) {
        return ES_ERR_ARGUMENT;
    }
    const jsize n = ids != nullptr ? env->GetArrayLength(ids) : 0;
    if (n <= 0) {
        return es_timelapse_set_hidden_layers(e, nullptr, 0);
    }
    std::vector<int32_t> buf(static_cast<std::size_t>(n));
    env->GetIntArrayRegion(ids, 0, n, reinterpret_cast<jint*>(buf.data()));
    return es_timelapse_set_hidden_layers(e, buf.data(), static_cast<int>(n));
}

ES_JNI(jint, nativeTimelapseOpenRange)(
    JNIEnv*, jobject, jlong handle, jint maxSide, jint strokesPerFrame, jint startStep, jint endStep
) {
    es_engine* e = engineOf(handle);
    return e != nullptr ? es_timelapse_open_range(e, maxSide, strokesPerFrame, startStep, endStep) : ES_ERR_ARGUMENT;
}

ES_JNI(jint, nativeSetAnimationOptions)(
    JNIEnv*, jobject, jlong handle, jint mode, jint activeLayer, jint prevLayer, jint nextLayer,
    jfloat prevAlpha, jfloat nextAlpha, jint bgLayer
) {
    es_engine* e = engineOf(handle);
    if (e == nullptr) {
        return ES_ERR_ARGUMENT;
    }
    es_animation_options opt{};
    opt.animation_mode = mode;
    opt.active_frame_layer = activeLayer;
    opt.prev_frame_layer = prevLayer;
    opt.next_frame_layer = nextLayer;
    opt.onion_prev_alpha = prevAlpha;
    opt.onion_next_alpha = nextAlpha;
    opt.bg_layer_id = bgLayer;
    return es_set_animation_options(e, &opt);
}

ES_JNI(jint, nativeExportAnimationGif)(
    JNIEnv* env, jobject, jlong handle, jstring path, jint maxSide, jintArray frameLayerIds,
    jintArray frameHolds, jint bgLayerId, jint fps
) {
    es_engine* e = engineOf(handle);
    std::string p;
    if (e == nullptr || !readString(env, path, p) || frameLayerIds == nullptr || frameHolds == nullptr) {
        return ES_ERR_ARGUMENT;
    }
    const jsize n = env->GetArrayLength(frameLayerIds);
    if (n <= 0 || env->GetArrayLength(frameHolds) != n) {
        return ES_ERR_ARGUMENT;
    }
    std::vector<jint> ids(static_cast<std::size_t>(n));
    std::vector<jint> holds(static_cast<std::size_t>(n));
    env->GetIntArrayRegion(frameLayerIds, 0, n, ids.data());
    env->GetIntArrayRegion(frameHolds, 0, n, holds.data());
    static_assert(sizeof(jint) == sizeof(int32_t), "jint must match int32_t");
    return es_export_animation_gif_timed(e, p.c_str(), maxSide,
                                         reinterpret_cast<const int32_t*>(ids.data()),
                                         reinterpret_cast<const int32_t*>(holds.data()),
                                         static_cast<int>(n), bgLayerId, fps);
}

ES_JNI(jint, nativeLayerSetGroupHidden)(JNIEnv* env, jobject, jlong handle, jintArray ids) {
    es_engine* e = engineOf(handle);
    if (e == nullptr || ids == nullptr) return ES_ERR_ARGUMENT;
    const jsize count = env->GetArrayLength(ids);
    if (count > 0xFFFF) return ES_ERR_ARGUMENT;
    std::vector<jint> members(static_cast<std::size_t>(count));
    if (count > 0) {
        env->GetIntArrayRegion(ids, 0, count, members.data());
        if (env->ExceptionCheck()) return ES_ERR_ARGUMENT;
    }
    return es_layer_set_group_hidden(e, members.data(), count);
}

ES_JNI(jint, nativeLayerCopyGroup)(
    JNIEnv* env, jobject, jlong handle, jintArray ids, jstring name, jfloat opacity, jint blendMode
) {
    es_engine* e = engineOf(handle);
    std::string utf8;
    if (e == nullptr || ids == nullptr || !readString(env, name, utf8)) return ES_ERR_ARGUMENT;
    const jsize count = env->GetArrayLength(ids);
    if (count < 2 || count > es_layer_count(e)) return ES_ERR_ARGUMENT;
    std::vector<jint> members(static_cast<std::size_t>(count));
    env->GetIntArrayRegion(ids, 0, count, members.data());
    if (env->ExceptionCheck()) return ES_ERR_ARGUMENT;
    return es_layer_copy_group_with_props(e, members.data(), count, utf8.c_str(), opacity, blendMode);
}

ES_JNI(jint, nativeSetCopySuffix)(JNIEnv* env, jobject, jlong handle, jstring suffix) {
    es_engine* e = engineOf(handle);
    std::string utf8;
    if (e == nullptr || !readString(env, suffix, utf8)) {
        return ES_ERR_ARGUMENT;
    }
    return es_set_copy_suffix(e, utf8.c_str());
}

ES_JNI(jint, nativeLayerDuplicate)(JNIEnv*, jobject, jlong handle, jint id) {
    es_engine* e = engineOf(handle);
    return e != nullptr ? es_layer_duplicate(e, id) : ES_ERR_ARGUMENT;
}

ES_JNI(jint, nativeLayerMergeDown)(JNIEnv*, jobject, jlong handle, jint id) {
    es_engine* e = engineOf(handle);
    return e != nullptr ? es_layer_merge_down(e, id) : ES_ERR_ARGUMENT;
}

ES_JNI(jint, nativeLayerClear)(JNIEnv*, jobject, jlong handle, jint id) {
    es_engine* e = engineOf(handle);
    return e != nullptr ? es_layer_clear(e, id) : ES_ERR_ARGUMENT;
}

ES_JNI(jint, nativeLayerFlip)(JNIEnv*, jobject, jlong handle, jint id, jint horizontal) {
    es_engine* e = engineOf(handle);
    return e != nullptr ? es_layer_flip(e, id, horizontal) : ES_ERR_ARGUMENT;
}

ES_JNI(jint, nativeAdjustPreview)(
    JNIEnv* env, jobject, jlong handle, jfloatArray floats, jbyteArray luts, jintArray ints
) {
    es_engine* e = engineOf(handle);
    if (e == nullptr) {
        return ES_ERR_ARGUMENT;
    }
    // Tableaux nuls : fin de l'aperçu, le calque retrouve ses pixels.
    if (floats == nullptr) {
        return es_adjust_preview(e, nullptr);
    }
    es_adjust_v2 a;
    return fillAdjust(env, floats, luts, ints, a) ? es_adjust_preview(e, &a) : ES_ERR_ARGUMENT;
}

ES_JNI(jint, nativeAdjustV2Commit)(
    JNIEnv* env, jobject, jlong handle, jfloatArray floats, jbyteArray luts, jintArray ints
) {
    es_engine* e = engineOf(handle);
    es_adjust_v2 a;
    if (e == nullptr || !fillAdjust(env, floats, luts, ints, a)) {
        return ES_ERR_ARGUMENT;
    }
    return es_adjust_v2_commit(e, &a);
}

ES_JNI(jint, nativeAdjustLayerAdd)(
    JNIEnv* env, jobject, jlong handle, jint parentId, jint indexInParent,
    jfloatArray floats, jbyteArray luts, jintArray ints
) {
    es_engine* e = engineOf(handle);
    es_adjust_v2 a;
    if (e == nullptr || !fillAdjust(env, floats, luts, ints, a)) {
        return ES_ERR_ARGUMENT;
    }
    return es_adjust_layer_add(e, parentId, indexInParent, &a);
}

ES_JNI(jint, nativeAdjustLayerSet)(
    JNIEnv* env, jobject, jlong handle, jint id, jfloatArray floats, jbyteArray luts, jintArray ints
) {
    es_engine* e = engineOf(handle);
    es_adjust_v2 a;
    if (e == nullptr || !fillAdjust(env, floats, luts, ints, a)) {
        return ES_ERR_ARGUMENT;
    }
    return es_adjust_layer_set(e, id, &a);
}

ES_JNI(jint, nativeAdjustLayerGet)(
    JNIEnv* env, jobject, jlong handle, jint id, jfloatArray floats, jbyteArray luts, jintArray ints
) {
    es_engine* e = engineOf(handle);
    if (e == nullptr) {
        return ES_ERR_ARGUMENT;
    }
    es_adjust_v2 a{};
    a.struct_size = sizeof(es_adjust_v2);
    const int rc = es_adjust_layer_get(e, id, &a);
    if (rc != ES_OK) {
        return rc;
    }
    return writeAdjust(env, a, floats, luts, ints) ? ES_OK : ES_ERR_ARGUMENT;
}

ES_JNI(jint, nativeCloneSetSource)(
    JNIEnv*, jobject, jlong handle, jfloat srcX, jfloat srcY, jint layerId, jint aligned
) {
    es_engine* e = engineOf(handle);
    return e != nullptr ? es_clone_set_source(e, srcX, srcY, layerId, aligned) : ES_ERR_ARGUMENT;
}

ES_JNI(jint, nativeCloneClearSource)(JNIEnv*, jobject, jlong handle) {
    es_engine* e = engineOf(handle);
    return e != nullptr ? es_clone_clear_source(e) : ES_ERR_ARGUMENT;
}

ES_JNI(jint, nativeSetTileablePreview)(JNIEnv*, jobject, jlong handle, jint enabled) {
    es_engine* e = engineOf(handle);
    return e != nullptr ? es_set_tileable_preview(e, enabled) : ES_ERR_ARGUMENT;
}

ES_JNI(jint, nativeLayerSetOpacityPreview)(JNIEnv*, jobject, jlong handle, jint id, jfloat opacity) {
    es_engine* e = engineOf(handle);
    return e != nullptr ? es_layer_set_opacity_preview(e, static_cast<std::uint32_t>(id), opacity) : ES_ERR_ARGUMENT;
}

ES_JNI(jint, nativeSetGridSnap)(JNIEnv*, jobject, jlong handle, jint enabled, jint gridType, jfloat spacingPx) {
    es_engine* e = engineOf(handle);
    return e != nullptr ? es_set_grid_snap(e, enabled, gridType, spacingPx) : ES_ERR_ARGUMENT;
}

ES_JNI(jint, nativeDocImportedPaper)(
    JNIEnv* env, jobject, jlong handle, jintArray outInts, jfloatArray outFloats, jbyteArray grainIdOut
) {
    es_engine* e = engineOf(handle);
    if (e == nullptr) {
        return ES_ERR_ARGUMENT;
    }
    std::uint32_t argb = 0u;
    float strength = 0.0f;
    int hasPaper = 0;
    char grainId[64]{};
    const int rc = es_doc_imported_paper(e, &argb, &strength, grainId, sizeof(grainId), &hasPaper);
    if (rc != ES_OK) {
        return rc;
    }
    if (outInts != nullptr && env->GetArrayLength(outInts) >= 2) {
        const jint ints[2] = {hasPaper, static_cast<jint>(argb)};
        env->SetIntArrayRegion(outInts, 0, 2, ints);
    }
    if (outFloats != nullptr && env->GetArrayLength(outFloats) >= 1) {
        const jfloat floats[1] = {strength};
        env->SetFloatArrayRegion(outFloats, 0, 1, floats);
    }
    if (grainIdOut != nullptr && env->GetArrayLength(grainIdOut) > 0) {
        const jsize cap = env->GetArrayLength(grainIdOut);
        std::vector<jbyte> buf(static_cast<std::size_t>(cap), 0);
        const std::size_t n = std::min(std::strlen(grainId), static_cast<std::size_t>(cap - 1));
        if (n > 0u) {
            std::memcpy(buf.data(), grainId, n);
        }
        env->SetByteArrayRegion(grainIdOut, 0, cap, buf.data());
    }
    return ES_OK;
}

ES_JNI(jint, nativeCanvasCrop)(JNIEnv*, jobject, jlong handle, jint x, jint y, jint width, jint height) {
    es_engine* e = engineOf(handle);
    return e != nullptr ? es_canvas_crop(e, x, y, width, height) : ES_ERR_ARGUMENT;
}

ES_JNI(jint, nativeCanvasResize)(
    JNIEnv*, jobject, jlong handle, jint newWidth, jint newHeight, jint anchor, jint resample
) {
    es_engine* e = engineOf(handle);
    return e != nullptr ? es_canvas_resize(e, newWidth, newHeight, anchor, resample) : ES_ERR_ARGUMENT;
}

ES_JNI(jint, nativeCanvasTransform)(JNIEnv*, jobject, jlong handle, jint op) {
    es_engine* e = engineOf(handle);
    return e != nullptr ? es_canvas_transform(e, op) : ES_ERR_ARGUMENT;
}

ES_JNI(jint, nativeSelectionExpand)(JNIEnv*, jobject, jlong handle, jfloat deltaPx) {
    es_engine* e = engineOf(handle);
    return e != nullptr ? es_selection_expand(e, deltaPx) : ES_ERR_ARGUMENT;
}

ES_JNI(jint, nativeTextLayerAdd)(
    JNIEnv* env, jobject, jlong handle, jint parentId, jint indexInParent,
    jfloatArray floats, jintArray ints, jbyteArray fontId, jbyteArray text
) {
    es_engine* e = engineOf(handle);
    es_text_layer_info t;
    if (e == nullptr || !fillText(env, floats, ints, fontId, text, t)) {
        return ES_ERR_ARGUMENT;
    }
    return es_text_layer_add(e, parentId, indexInParent, &t);
}

ES_JNI(jint, nativeTextLayerUpdate)(
    JNIEnv* env, jobject, jlong handle, jint id,
    jfloatArray floats, jintArray ints, jbyteArray fontId, jbyteArray text
) {
    es_engine* e = engineOf(handle);
    es_text_layer_info t;
    if (e == nullptr || !fillText(env, floats, ints, fontId, text, t)) {
        return ES_ERR_ARGUMENT;
    }
    return es_text_layer_update(e, id, &t);
}

// fontOut (64 octets) et textOut (1024 octets) reçoivent les chaînes UTF-8 terminées par 0.
ES_JNI(jint, nativeTextLayerGet)(
    JNIEnv* env, jobject, jlong handle, jint id,
    jfloatArray floats, jintArray ints, jbyteArray fontOut, jbyteArray textOut
) {
    es_engine* e = engineOf(handle);
    if (e == nullptr || floats == nullptr || ints == nullptr || fontOut == nullptr || textOut == nullptr ||
        env->GetArrayLength(floats) < 5 || env->GetArrayLength(ints) < 2 ||
        env->GetArrayLength(fontOut) < static_cast<jsize>(sizeof(es_text_layer_info::font_id)) ||
        env->GetArrayLength(textOut) < static_cast<jsize>(sizeof(es_text_layer_info::utf8_text))) {
        return ES_ERR_ARGUMENT;
    }
    es_text_layer_info t{};
    t.struct_size = sizeof(es_text_layer_info);
    const int rc = es_text_layer_get(e, id, &t);
    if (rc != ES_OK) {
        return rc;
    }
    const float f[5] = {t.x, t.y, t.font_px, t.angle_deg, t.letter_spacing};
    const jint n[2] = {static_cast<jint>(t.argb), t.align};
    env->SetFloatArrayRegion(floats, 0, 5, f);
    env->SetIntArrayRegion(ints, 0, 2, n);
    env->SetByteArrayRegion(fontOut, 0, sizeof(t.font_id), reinterpret_cast<const jbyte*>(t.font_id));
    env->SetByteArrayRegion(textOut, 0, sizeof(t.utf8_text), reinterpret_cast<const jbyte*>(t.utf8_text));
    return env->ExceptionCheck() ? ES_ERR_ARGUMENT : ES_OK;
}

// overrides : floats [grain, dureté, vitesse, dispersion, inclinaison, aplatissement], ints [début, fin, pointe] ;
// dynamique : floats [pas, jitter d'angle, maintien, teinte, saturation, clarté, opacité, contour, échelle double,
// force double, gamma, puis couleur {teinte, saturation, clarté} par trait, pression, inclinaison, vitesse, grain de la
// seconde pointe et sa taille], ints [ancrage du grain, forme double, pointe bitmap]. Même ordre que BrushDynamics.kt.
ES_JNI(jint, nativeStrokeBeginDynamics)(
    JNIEnv* env, jobject, jlong handle,
    jint brush, jfloat baseRadius, jint color, jfloat opacity, jlong seed,
    jfloatArray viewScreenToCanvas,
    jfloat sx, jfloat sy, jdouble tMs, jfloat pressure, jfloat touchMajor, jfloat tilt, jfloat orientation,
    jfloatArray overrideFloats, jintArray overrideInts, jfloat wetPickup,
    jfloatArray dynamicsFloats, jintArray dynamicsInts
) {
    auto* h = fromJlong(handle);
    if (h == nullptr || h->engine == nullptr) {
        return ES_ERR_STATE;
    }
    float view[9];
    float of[6];
    float df[26];
    jint oi[3];
    jint di[6];
    if (!readMatrix9(env, viewScreenToCanvas, view) || !readFloats(env, overrideFloats, of, 6) ||
        !readInts(env, overrideInts, oi, 3) || !readFloats(env, dynamicsFloats, df, 26) ||
        !readInts(env, dynamicsInts, di, 6)) {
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

    es_brush_overrides overrides{};
    overrides.grain_strength = of[0];
    overrides.hardness = of[1];
    overrides.speed_sensitivity = of[2];
    overrides.scatter = of[3];
    overrides.tilt_response = of[4];
    overrides.fixed_aspect = of[5];
    overrides.start_style = oi[0];
    overrides.end_style = oi[1];
    overrides.tip_shape = oi[2];
    overrides.wetness = -1.0f;   // réglage de la brosse : wetPickup n'agit que sur une zone encore humide

    es_brush_dynamics dyn{};
    dyn.struct_size = sizeof(es_brush_dynamics);
    dyn.spacing_ratio = df[0];
    dyn.angle_jitter = df[1];
    dyn.dwell_boost = df[2];
    dyn.hue_jitter = df[3];
    dyn.sat_jitter = df[4];
    dyn.light_jitter = df[5];
    dyn.opacity_jitter = df[6];
    dyn.contour_noise = df[7];
    dyn.dual_tip_scale = df[8];
    dyn.dual_tip_strength = df[9];
    dyn.pressure_gamma = df[10];
    for (int c = 0; c < 3; ++c) {
        dyn.stroke_color[c] = df[11 + c];
        dyn.pressure_color[c] = df[14 + c];
        dyn.tilt_color[c] = df[17 + c];
        dyn.speed_color[c] = df[20 + c];
    }
    dyn.dual_grain = df[23];
    dyn.dual_grain_scale = df[24];
    dyn.lift_taper = df[25];
    dyn.grain_anchor = di[0];
    dyn.dual_tip_shape = di[1];
    dyn.bitmap_tip_id = di[2];
    dyn.spectral_mix = di[3];
    dyn.dry_accumulation = di[4];
    dyn.wet_evolve = di[5];

    return es_stroke_begin_dynamics(
        h->engine, brush, baseRadius, static_cast<uint32_t>(color), opacity,
        static_cast<uint64_t>(seed), view, &first, &overrides, wetPickup, &dyn
    );
}

// Pointe bitmap : alpha = w x h octets (0..255), enregistrée sous tipId pour la session.
ES_JNI(jint, nativeBrushTipRegister)(
    JNIEnv* env, jobject, jlong handle, jint tipId, jbyteArray alpha, jint w, jint hh
) {
    auto* h = fromJlong(handle);
    if (h == nullptr || h->engine == nullptr || alpha == nullptr || w <= 0 || hh <= 0 || w > 2048 || hh > 2048) {
        return ES_ERR_ARGUMENT;
    }
    const std::size_t size = static_cast<std::size_t>(w) * static_cast<std::size_t>(hh);
    if (static_cast<std::size_t>(env->GetArrayLength(alpha)) < size) {
        return ES_ERR_ARGUMENT;
    }
    std::uint8_t* buf = scratchBytes(h, size);
    env->GetByteArrayRegion(alpha, 0, static_cast<jsize>(size), reinterpret_cast<jbyte*>(buf));
    if (env->ExceptionCheck()) {
        return ES_ERR_ARGUMENT;
    }
    if (w > 256 || hh > 256) {
        const float scale = 256.0f / static_cast<float>(std::max(w, hh));
        const int dw = std::clamp(static_cast<int>(std::lround(static_cast<float>(w) * scale)), 1, 256);
        const int dh = std::clamp(static_cast<int>(std::lround(static_cast<float>(hh) * scale)), 1, 256);
        std::vector<std::uint8_t> resized(static_cast<std::size_t>(dw) * static_cast<std::size_t>(dh));
        for (int dy = 0; dy < dh; ++dy) {
            const float sy = ((static_cast<float>(dy) + 0.5f) * static_cast<float>(hh) / static_cast<float>(dh)) - 0.5f;
            const int y0 = std::clamp(static_cast<int>(std::floor(sy)), 0, hh - 1);
            const int y1 = std::min(y0 + 1, hh - 1);
            const float fy = std::clamp(sy - static_cast<float>(y0), 0.0f, 1.0f);
            for (int dx = 0; dx < dw; ++dx) {
                const float sx = ((static_cast<float>(dx) + 0.5f) * static_cast<float>(w) / static_cast<float>(dw)) - 0.5f;
                const int x0 = std::clamp(static_cast<int>(std::floor(sx)), 0, w - 1);
                const int x1 = std::min(x0 + 1, w - 1);
                const float fx = std::clamp(sx - static_cast<float>(x0), 0.0f, 1.0f);
                const float a00 = buf[static_cast<std::size_t>(y0) * w + x0];
                const float a10 = buf[static_cast<std::size_t>(y0) * w + x1];
                const float a01 = buf[static_cast<std::size_t>(y1) * w + x0];
                const float a11 = buf[static_cast<std::size_t>(y1) * w + x1];
                const float v0 = a00 + (a10 - a00) * fx;
                const float v1 = a01 + (a11 - a01) * fx;
                const float v = v0 + (v1 - v0) * fy;
                resized[static_cast<std::size_t>(dy) * dw + dx] =
                    static_cast<std::uint8_t>(std::clamp(static_cast<int>(std::lround(v)), 0, 255));
            }
        }
        return es_brush_tip_register(h->engine, tipId, resized.data(), dw, dh);
    }
    return es_brush_tip_register(h->engine, tipId, buf, w, hh);
}

// Rendu hors-écran suréchantillonné (2×) d'un aperçu de trait en RGBA prémultiplié.
// `handle` peut être 0 (sans pointe bitmap enregistrée). `outRgba` doit contenir outW * outH * 4 octets.
ES_JNI(jint, nativeRenderBrushPreview)(
    JNIEnv* env, jobject, jlong handle, jint brush, jfloat baseRadius, jint colorArgb, jfloat opacity,
    jfloatArray overrideFloats, jintArray overrideInts,
    jfloatArray dynFloats, jintArray dynInts,
    jint outW, jint outH, jbyteArray outRgba
) {
    if (outRgba == nullptr || outW < 16 || outW > 1024 || outH < 8 || outH > 512) {
        return ES_ERR_ARGUMENT;
    }
    const std::size_t expectedBytes =
        static_cast<std::size_t>(outW) * static_cast<std::size_t>(outH) * 4u;
    if (static_cast<std::size_t>(env->GetArrayLength(outRgba)) < expectedBytes) {
        return ES_ERR_ARGUMENT;
    }

    es_brush_overrides overrides{};
    const es_brush_overrides* overridesPtr = nullptr;
    if (overrideFloats != nullptr && overrideInts != nullptr &&
        env->GetArrayLength(overrideFloats) >= 6 && env->GetArrayLength(overrideInts) >= 3) {
        float of[6]{};
        jint oi[3]{};
        env->GetFloatArrayRegion(overrideFloats, 0, 6, of);
        env->GetIntArrayRegion(overrideInts, 0, 3, oi);
        if (env->ExceptionCheck()) {
            return ES_ERR_ARGUMENT;
        }
        overrides.grain_strength = of[0];
        overrides.hardness = of[1];
        overrides.speed_sensitivity = of[2];
        overrides.scatter = of[3];
        overrides.tilt_response = of[4];
        overrides.fixed_aspect = of[5];
        overrides.start_style = oi[0];
        overrides.end_style = oi[1];
        overrides.tip_shape = oi[2];
        overrides.wetness = -1.0f;
        overridesPtr = &overrides;
    }

    es_brush_dynamics dyn{};
    const es_brush_dynamics* dynPtr = nullptr;
    if (dynFloats != nullptr && dynInts != nullptr &&
        env->GetArrayLength(dynFloats) >= 11 && env->GetArrayLength(dynInts) >= 3) {
        float df[11]{};
        jint di[3]{};
        env->GetFloatArrayRegion(dynFloats, 0, 11, df);
        env->GetIntArrayRegion(dynInts, 0, 3, di);
        if (env->ExceptionCheck()) {
            return ES_ERR_ARGUMENT;
        }
        dyn.struct_size = sizeof(es_brush_dynamics);
        dyn.spacing_ratio = df[0];
        dyn.angle_jitter = df[1];
        dyn.dwell_boost = df[2];
        dyn.hue_jitter = df[3];
        dyn.sat_jitter = df[4];
        dyn.light_jitter = df[5];
        dyn.opacity_jitter = df[6];
        dyn.contour_noise = df[7];
        dyn.dual_tip_scale = df[8];
        dyn.dual_tip_strength = df[9];
        dyn.pressure_gamma = df[10];
        dyn.grain_anchor = di[0];
        dyn.dual_tip_shape = di[1];
        dyn.bitmap_tip_id = di[2];
        dynPtr = &dyn;
    }

    es_engine* e = (handle != 0) ? engineOf(handle) : nullptr;
    std::vector<std::uint8_t> rgba(expectedBytes);
    const int rc = es_brush_render_preview(
        e, brush, baseRadius, static_cast<uint32_t>(colorArgb), opacity,
        overridesPtr, dynPtr, outW, outH, rgba.data()
    );
    if (rc != ES_OK) {
        return rc;
    }
    env->SetByteArrayRegion(
        outRgba, 0, static_cast<jsize>(expectedBytes), reinterpret_cast<const jbyte*>(rgba.data()));
    return env->ExceptionCheck() ? ES_ERR_STATE : ES_OK;
}

ES_JNI(jint, nativeSetPerspectiveGuides)(
    JNIEnv* env, jobject, jlong handle, jint vpCount, jfloatArray vpXy, jint snap
) {
    es_engine* e = engineOf(handle);
    if (e == nullptr || vpCount < 0 || vpCount > 3) {
        return ES_ERR_ARGUMENT;
    }
    float xy[6]{};
    if (vpCount > 0) {
        if (vpXy == nullptr || env->GetArrayLength(vpXy) < vpCount * 2) {
            return ES_ERR_ARGUMENT;
        }
        env->GetFloatArrayRegion(vpXy, 0, vpCount * 2, xy);
    }
    return es_set_perspective_guides(e, vpCount, xy, snap);
}

ES_JNI(jint, nativeSetShapeGuide)(
    JNIEnv*, jobject, jlong handle, jint type, jfloat cx, jfloat cy,
    jfloat rx, jfloat ry, jfloat angleDeg, jint snap
) {
    es_engine* e = engineOf(handle);
    return e != nullptr ? es_set_shape_guide(e, type, cx, cy, rx, ry, angleDeg, snap) : ES_ERR_ARGUMENT;
}

ES_JNI(jint, nativeSetReferenceLayer)(
    JNIEnv*, jobject, jlong handle, jint id
) {
    es_engine* e = engineOf(handle);
    return e != nullptr ? es_set_reference_layer(e, id) : ES_ERR_ARGUMENT;
}

ES_JNI(jint, nativeFillGradient)(
    JNIEnv*, jobject, jlong handle, jfloat x0, jfloat y0, jfloat x1, jfloat y1,
    jint color0, jint color1, jint type
) {
    es_engine* e = engineOf(handle);
    return e != nullptr ? es_fill_gradient(e, x0, y0, x1, y1,
                                           static_cast<uint32_t>(color0),
                                           static_cast<uint32_t>(color1), type)
                        : ES_ERR_ARGUMENT;
}

ES_JNI(jint, nativeFillPattern)(
    JNIEnv*, jobject, jlong handle, jint patternId, jfloat scale, jfloat angleDeg, jint argb
) {
    es_engine* e = engineOf(handle);
    return e != nullptr ? es_fill_pattern(e, patternId, scale, angleDeg, static_cast<uint32_t>(argb))
                        : ES_ERR_ARGUMENT;
}

ES_JNI(jint, nativeTimelapseOpen)(JNIEnv*, jobject, jlong handle, jint maxSide, jint strokesPerFrame) {
    es_engine* e = engineOf(handle);
    return e != nullptr ? es_timelapse_open(e, maxSide, strokesPerFrame) : ES_ERR_ARGUMENT;
}

// Renvoie 1 (image copiée dans out), 0 (fin) ou une erreur négative.
ES_JNI(jint, nativeTimelapseNext)(JNIEnv* env, jobject, jlong handle, jbyteArray out, jintArray dims) {
    auto* h = fromJlong(handle);
    if (h == nullptr || h->engine == nullptr || out == nullptr) {
        return ES_ERR_ARGUMENT;
    }
    const std::size_t size = static_cast<std::size_t>(env->GetArrayLength(out));
    std::uint8_t* buf = scratchBytes(h, size);
    int w = 0, hh = 0;
    const int rc = es_timelapse_next(h->engine, buf, &w, &hh);
    if (rc != 1) {
        return rc;
    }
    if (!copyOut(env, out, buf, static_cast<std::size_t>(w) * hh * 4u)) {
        return ES_ERR_ARGUMENT;
    }
    writeDims(env, dims, w, hh);
    return 1;
}

ES_JNI(void, nativeTimelapseClose)(JNIEnv*, jobject, jlong handle) {
    es_engine* e = engineOf(handle);
    if (e != nullptr) {
        es_timelapse_close(e);
    }
}

ES_JNI(void, nativeHistoryPreviewEnd)(JNIEnv*, jobject, jlong handle) {
    es_engine* e = engineOf(handle);
    if (e != nullptr) {
        es_history_preview_end(e);
    }
}

ES_JNI(jint, nativeIdle)(JNIEnv*, jobject, jlong handle, jint budgetUs) {
    es_engine* e = engineOf(handle);
    return e != nullptr ? es_idle(e, budgetUs) : 0;
}

ES_JNI(jint, nativeSetExperiments)(JNIEnv*, jobject, jlong handle, jint flags) {
    es_engine* e = engineOf(handle);
    return e != nullptr ? es_set_experiments(e, static_cast<uint32_t>(flags)) : ES_ERR_STATE;
}

// p : pbo_ring, readback_per_frame, readback_high_water, undo_ram_bytes, worker_buffers, gpu_undo_tiles.
ES_JNI(jint, nativeSetPerfProfile)(JNIEnv*, jobject, jlong handle, jint pboRing, jint readbackPerFrame,
                                   jint readbackHighWater, jint undoRamBytes, jint workerBuffers,
                                   jint gpuUndoTiles) {
    es_engine* e = engineOf(handle);
    if (e == nullptr) {
        return ES_ERR_ARGUMENT;
    }
    es_perf_profile p{};
    p.pbo_ring = static_cast<uint32_t>(pboRing);
    p.readback_per_frame = static_cast<uint32_t>(readbackPerFrame);
    p.readback_high_water = static_cast<uint32_t>(readbackHighWater);
    p.undo_ram_bytes = static_cast<uint32_t>(undoRamBytes);
    p.worker_buffers = static_cast<uint32_t>(workerBuffers);
    p.gpu_undo_tiles = static_cast<uint32_t>(gpuUndoTiles);
    return es_set_perf_profile(e, &p);
}

// Micro-banc LZ4 : ne dépend d'aucun moteur (classe DeviceProfileBench, objet Kotlin sans handle).
extern "C" JNIEXPORT jint JNICALL Java_fr_pilmil_esquisse_engine_DeviceProfileBench_nativeBenchLz4(
    JNIEnv*, jobject, jint tiles) {
    return es_bench_lz4(tiles);
}

// --- v3 : sélection et transformation ---

// xy : x0,y0,x1,y1... (n points) ; copié dans le tampon réutilisé du handle.
ES_JNI(jint, nativeSelectionLasso)(JNIEnv* env, jobject, jlong handle, jfloatArray xy, jint n, jint mode) {
    auto* h = fromJlong(handle);
    if (h == nullptr || h->engine == nullptr || xy == nullptr || n < 3 ||
        env->GetArrayLength(xy) < n * 2) {
        return ES_ERR_ARGUMENT;
    }
    const std::size_t need = static_cast<std::size_t>(n) * 2u;
    if (h->floatScratch.size() < need) {
        h->floatScratch.resize(need);
    }
    env->GetFloatArrayRegion(xy, 0, n * 2, h->floatScratch.data());
    if (env->ExceptionCheck()) {
        return ES_ERR_ARGUMENT;
    }
    return es_selection_lasso(h->engine, h->floatScratch.data(), n, mode);
}

ES_JNI(jint, nativeSelectionMagicWand)(
    JNIEnv*, jobject, jlong handle, jfloat cx, jfloat cy,
    jfloat tolerance, jint gapPx, jint referenceAll, jint mode
) {
    es_engine* e = engineOf(handle);
    return e != nullptr ? es_selection_magic_wand(e, cx, cy, tolerance, gapPx, referenceAll, mode) : ES_ERR_ARGUMENT;
}

ES_JNI(jint, nativeSelectionFromLayerAlpha)(
    JNIEnv*, jobject, jlong handle, jint layerId, jint mode
) {
    es_engine* e = engineOf(handle);
    return e != nullptr ? es_selection_from_layer_alpha(e, layerId, mode) : ES_ERR_ARGUMENT;
}

ES_JNI(jint, nativeSelectionFeather)(JNIEnv*, jobject, jlong handle, jfloat radiusPx) {
    es_engine* e = engineOf(handle);
    return e != nullptr ? es_selection_feather(e, radiusPx) : ES_ERR_ARGUMENT;
}

ES_JNI(jint, nativeSelectionAll)(JNIEnv*, jobject, jlong handle) {
    es_engine* e = engineOf(handle);
    return e != nullptr ? es_selection_all(e) : ES_ERR_ARGUMENT;
}

ES_JNI(jint, nativeSelectionInvert)(JNIEnv*, jobject, jlong handle) {
    es_engine* e = engineOf(handle);
    return e != nullptr ? es_selection_invert(e) : ES_ERR_ARGUMENT;
}

ES_JNI(jbyteArray, nativeSaveNamedSelection)(JNIEnv* env, jobject, jlong handle) {
    auto* e = engineOf(handle);
    const int size = es_selection_save_named(e, nullptr, 0);
    if (size <= 0) return nullptr;
    std::vector<std::uint8_t> bytes(size);
    if (es_selection_save_named(e, bytes.data(), size) != size) return nullptr;
    auto result = env->NewByteArray(size);
    if (result != nullptr) {
        env->SetByteArrayRegion(result, 0, size, reinterpret_cast<const jbyte*>(bytes.data()));
    }
    return result;
}

ES_JNI(jint, nativeRestoreNamedSelection)(JNIEnv* env, jobject, jlong handle, jbyteArray contents) {
    if (contents == nullptr) return ES_ERR_ARGUMENT;
    const auto size = env->GetArrayLength(contents);
    if (size <= 0 || size > 2 * 1024 * 1024) return ES_ERR_ARGUMENT;
    std::vector<std::uint8_t> bytes(size);
    env->GetByteArrayRegion(contents, 0, size, reinterpret_cast<jbyte*>(bytes.data()));
    if (env->ExceptionCheck()) return ES_ERR_ARGUMENT;
    return es_selection_restore_named(engineOf(handle), bytes.data(), size);
}

ES_JNI(jint, nativeSelectionSetVeil)(JNIEnv*, jobject, jlong handle, jfloat alpha) {
    es_engine* e = engineOf(handle);
    return e != nullptr ? es_selection_set_veil(e, alpha) : ES_ERR_ARGUMENT;
}

ES_JNI(jint, nativeSelectionClear)(JNIEnv*, jobject, jlong handle) {
    es_engine* e = engineOf(handle);
    return e != nullptr ? es_selection_clear(e) : ES_ERR_ARGUMENT;
}

// out : [x, y, largeur, hauteur] ; renvoie 1 si la sélection est non vide.
ES_JNI(jint, nativeSelectionBounds)(JNIEnv* env, jobject, jlong handle, jfloatArray out) {
    es_engine* e = engineOf(handle);
    if (e == nullptr || out == nullptr || env->GetArrayLength(out) < 4) {
        return 0;
    }
    float b[4] = {0.f, 0.f, 0.f, 0.f};
    const int rc = es_selection_bounds(e, b);
    if (rc == 1) {
        env->SetFloatArrayRegion(out, 0, 4, b);
    }
    return rc;
}

ES_JNI(jint, nativeSelectionErase)(JNIEnv*, jobject, jlong handle) {
    es_engine* e = engineOf(handle);
    return e != nullptr ? es_selection_erase(e) : ES_ERR_ARGUMENT;
}

ES_JNI(jint, nativeSelectionToNewLayer)(JNIEnv*, jobject, jlong handle, jint cut) {
    es_engine* e = engineOf(handle);
    return e != nullptr ? es_selection_to_new_layer(e, cut) : ES_ERR_ARGUMENT;
}

ES_JNI(jint, nativeTransformBegin)(JNIEnv*, jobject, jlong handle) {
    es_engine* e = engineOf(handle);
    return e != nullptr ? es_transform_begin(e) : ES_ERR_ARGUMENT;
}

ES_JNI(jint, nativeTransformUpdate)(JNIEnv* env, jobject, jlong handle, jfloatArray m) {
    es_engine* e = engineOf(handle);
    if (e == nullptr || m == nullptr || env->GetArrayLength(m) < 6) {
        return ES_ERR_ARGUMENT;
    }
    float mm[6];
    env->GetFloatArrayRegion(m, 0, 6, mm);
    return env->ExceptionCheck() ? ES_ERR_ARGUMENT : es_transform_update(e, mm);
}

ES_JNI(jint, nativeTransformUpdateMesh)(JNIEnv* env, jobject, jlong handle, jfloatArray xy18) {
    es_engine* e = engineOf(handle);
    if (e == nullptr || xy18 == nullptr || env->GetArrayLength(xy18) < 18) {
        return ES_ERR_ARGUMENT;
    }
    float pts[18]{};
    env->GetFloatArrayRegion(xy18, 0, 18, pts);
    return env->ExceptionCheck() ? ES_ERR_ARGUMENT : es_transform_update_mesh(e, pts);
}

// Points d'un geste de fluidité dans le tampon du pont : xy puis, s'il y en a une, la pression.
static bool readLiquifyPoints(JNIEnv* env, decltype(fromJlong(0)) h, jfloatArray xy, jfloatArray pressure,
                              jint nPoints, const float*& pts, const float*& press) {
    if (h == nullptr || h->engine == nullptr || xy == nullptr || nPoints <= 0 || nPoints > 20000 ||
        env->GetArrayLength(xy) < nPoints * 2 || (pressure != nullptr && env->GetArrayLength(pressure) < nPoints)) {
        return false;
    }
    h->floatScratch.resize(static_cast<std::size_t>(nPoints) * 3u);
    env->GetFloatArrayRegion(xy, 0, nPoints * 2, h->floatScratch.data());
    pts = h->floatScratch.data();
    press = nullptr;
    if (pressure != nullptr) {
        float* out = h->floatScratch.data() + static_cast<std::size_t>(nPoints) * 2u;
        env->GetFloatArrayRegion(pressure, 0, nPoints, out);
        press = out;
    }
    return !env->ExceptionCheck();
}

ES_JNI(jint, nativeLiquifyStroke)(
    JNIEnv* env, jobject, jlong handle, jint mode, jfloat radiusPx, jfloat strength,
    jfloatArray xy, jfloatArray pressure, jint nPoints
) {
    auto* h = fromJlong(handle);
    const float* pts = nullptr;
    const float* press = nullptr;
    if (!readLiquifyPoints(env, h, xy, pressure, nPoints, pts, press)) return ES_ERR_ARGUMENT;
    return es_liquify_stroke_pressure(h->engine, mode, radiusPx, strength, pts, press, nPoints);
}

ES_JNI(jint, nativeLiquifyPreview)(
    JNIEnv* env, jobject, jlong handle, jint mode, jfloat radiusPx, jfloat strength,
    jfloatArray xy, jfloatArray pressure, jint nPoints
) {
    auto* h = fromJlong(handle);
    const float* pts = nullptr;
    const float* press = nullptr;
    if (!readLiquifyPoints(env, h, xy, pressure, nPoints, pts, press)) return ES_ERR_ARGUMENT;
    return es_liquify_preview(h->engine, mode, radiusPx, strength, pts, press, nPoints);
}

ES_JNI(jint, nativeLiquifyPreviewCancel)(JNIEnv*, jobject, jlong handle) {
    es_engine* e = engineOf(handle);
    return e != nullptr ? es_liquify_preview_cancel(e) : ES_ERR_ARGUMENT;
}

ES_JNI(jint, nativeLiquifyBeginSession)(JNIEnv*, jobject, jlong handle) {
    es_engine* e = engineOf(handle);
    return e != nullptr ? es_liquify_begin_session(e) : ES_ERR_ARGUMENT;
}

ES_JNI(jint, nativeLiquifyEndSession)(JNIEnv*, jobject, jlong handle) {
    es_engine* e = engineOf(handle);
    return e != nullptr ? es_liquify_end_session(e) : ES_ERR_ARGUMENT;
}

ES_JNI(jint, nativeTransformCommit)(JNIEnv*, jobject, jlong handle) {
    es_engine* e = engineOf(handle);
    return e != nullptr ? es_transform_commit(e) : ES_ERR_ARGUMENT;
}

ES_JNI(jint, nativeTransformCancel)(JNIEnv*, jobject, jlong handle) {
    es_engine* e = engineOf(handle);
    return e != nullptr ? es_transform_cancel(e) : ES_ERR_ARGUMENT;
}

ES_JNI(jint, nativeTransformActive)(JNIEnv*, jobject, jlong handle) {
    es_engine* e = engineOf(handle);
    return e != nullptr ? es_transform_active(e) : 0;
}

// --- Fonctions sans moteur (classe EsquisseFiles) ---

// warnings : tableau d'octets UTF-8 rempli par le moteur (avertissements séparés par '\n').
JNIEXPORT jint JNICALL
Java_fr_pilmil_esquisse_engine_EsquisseFiles_nativeImportDocument(
    JNIEnv* env, jclass, jstring src, jstring dest, jint maxSide, jbyteArray warnings
) {
    std::string s, d;
    if (!readString(env, src, s) || !readString(env, dest, d) || warnings == nullptr) {
        return ES_ERR_ARGUMENT;
    }
    const jsize cap = env->GetArrayLength(warnings);
    std::vector<char> buf(static_cast<std::size_t>(cap > 0 ? cap : 1), '\0');
    const int rc = es_import_document(s.c_str(), d.c_str(), maxSide, buf.data(), static_cast<int>(buf.size()));
    if (cap > 0) {
        env->SetByteArrayRegion(warnings, 0, cap, reinterpret_cast<const jbyte*>(buf.data()));
    }
    return rc;
}

// Dimensions de la toile d'un document existant : dims = [largeur, hauteur].
JNIEXPORT jint JNICALL
Java_fr_pilmil_esquisse_engine_EsquisseFiles_nativeReadDocSize(JNIEnv* env, jclass, jstring dir, jintArray dims) {
    std::string d;
    if (!readString(env, dir, d)) {
        return ES_ERR_ARGUMENT;
    }
    esquisse::DocState st;
    if (esquisse::loadDocState(d, st) != esquisse::DocStatus::Ok) {
        return ES_ERR_CORRUPTED;
    }
    writeDims(env, dims, static_cast<int>(st.canvas_width), static_cast<int>(st.canvas_height));
    return ES_OK;
}

// Une entrée « id\trang\tnom » par calque liable, ou null si le feuillet est illisible.
JNIEXPORT jobject JNICALL
Java_fr_pilmil_esquisse_engine_EsquisseFiles_nativeLinkableLayers(JNIEnv* env, jclass, jstring dir) {
    std::string d;
    if (!readString(env, dir, d)) {
        return nullptr;
    }
    std::vector<es_linkable_layer> layers(512);
    const int count = es_sheet_linkable_layers(d.c_str(), layers.data(), static_cast<int>(layers.size()));
    if (count < 0) {
        return nullptr;
    }
    jobjectArray result = env->NewObjectArray(count, env->FindClass("java/lang/String"), nullptr);
    for (int i = 0; result != nullptr && i < count; ++i) {
        const auto entry = std::to_string(layers[i].id) + '\t' + std::to_string(layers[i].rank) + '\t' + layers[i].name;
        jstring text = env->NewStringUTF(entry.c_str());
        env->SetObjectArrayElement(result, i, text);
        env->DeleteLocalRef(text);
    }
    return result;
}

// Dossiers séparés par des sauts de ligne, ou null si le feuillet est illisible.
JNIEXPORT jstring JNICALL
Java_fr_pilmil_esquisse_engine_EsquisseFiles_nativeSheetDependencies(JNIEnv* env, jclass, jstring dir) {
    std::string d;
    if (!readString(env, dir, d)) {
        return nullptr;
    }
    std::vector<char> out(65536, '\0');
    if (es_sheet_dependencies(d.c_str(), out.data(), static_cast<int>(out.size())) < 0) {
        return nullptr;
    }
    return env->NewStringUTF(out.data());
}

// Conversion RGBA8 -> YUV 4:2:0 (BT.601, plage limitée), mêmes formules entières que
// RgbaToYuvConverter.kt. Écrit directement dans les plans (tampons directs), sans allocation.
// Renvoie 0 si les tampons ne sont pas utilisables : l'appelant retombe alors sur Kotlin.
namespace {

inline std::uint8_t clampLimited(int v, int lo, int hi) {
    return static_cast<std::uint8_t>(v < lo ? lo : (v > hi ? hi : v));
}

inline std::uint8_t yOf(int r, int g, int b) {
    return clampLimited(((66 * r + 129 * g + 25 * b + 128) >> 8) + 16, 16, 235);
}

inline std::uint8_t uOf(int r, int g, int b) {
    return clampLimited(((-38 * r - 74 * g + 112 * b + 128) >> 8) + 128, 16, 240);
}

inline std::uint8_t vOf(int r, int g, int b) {
    return clampLimited(((112 * r - 94 * g - 18 * b + 128) >> 8) + 128, 16, 240);
}

struct PlaneView {
    std::uint8_t* base = nullptr;
    int rowStride = 0;
    int pixelStride = 0;
};

bool planeView(JNIEnv* env, jobject buf, jint offset, jint rowStride, jint pixelStride,
               int rows, int cols, PlaneView& out) {
    if (buf == nullptr || offset < 0 || rowStride <= 0 || pixelStride <= 0 || rows <= 0 || cols <= 0) {
        return false;
    }
    auto* addr = static_cast<std::uint8_t*>(env->GetDirectBufferAddress(buf));
    const jlong cap = env->GetDirectBufferCapacity(buf);
    if (addr == nullptr || cap < 0) {
        return false;
    }
    const jlong last = static_cast<jlong>(offset) + static_cast<jlong>(rows - 1) * rowStride +
                       static_cast<jlong>(cols - 1) * pixelStride;
    if (last >= cap) {
        return false;
    }
    out.base = addr + offset;
    out.rowStride = rowStride;
    out.pixelStride = pixelStride;
    return true;
}

} // namespace

JNIEXPORT jint JNICALL
Java_fr_pilmil_esquisse_engine_EsquisseFiles_nativeRgbaToYuv420(
    JNIEnv* env, jclass, jbyteArray rgba, jint srcW, jint srcH, jint dstW, jint dstH,
    jobject yBuf, jint yOff, jint yRow, jint yPix,
    jobject uBuf, jint uOff, jint uRow, jint uPix,
    jobject vBuf, jint vOff, jint vRow, jint vPix
) {
    if (rgba == nullptr || srcW <= 0 || srcH <= 0 || dstW <= 0 || dstH <= 0 || (dstW & 1) != 0 ||
        (dstH & 1) != 0 || env->GetArrayLength(rgba) < static_cast<jsize>(srcW) * srcH * 4) {
        return 0;
    }
    PlaneView yp, up, vp;
    if (!planeView(env, yBuf, yOff, yRow, yPix, dstH, dstW, yp) ||
        !planeView(env, uBuf, uOff, uRow, uPix, dstH / 2, dstW / 2, up) ||
        !planeView(env, vBuf, vOff, vRow, vPix, dstH / 2, dstW / 2, vp)) {
        return 0;
    }
    void* raw = env->GetPrimitiveArrayCritical(rgba, nullptr);
    if (raw == nullptr) {
        return 0;
    }
    const auto* src = static_cast<const std::uint8_t*>(raw);
    const int activeW = std::min(srcW, dstW);
    const int activeH = std::min(srcH, dstH);

    for (int y = 0; y < dstH; ++y) {
        std::uint8_t* row = yp.base + static_cast<std::size_t>(y) * yp.rowStride;
        if (y < activeH) {
            const std::uint8_t* s = src + static_cast<std::size_t>(y) * srcW * 4u;
            if (yp.pixelStride == 1) {
                for (int x = 0; x < activeW; ++x) {
                    row[x] = yOf(s[4 * x], s[4 * x + 1], s[4 * x + 2]);
                }
                for (int x = activeW; x < dstW; ++x) {
                    row[x] = 16;
                }
            } else {
                for (int x = 0; x < activeW; ++x) {
                    row[static_cast<std::size_t>(x) * yp.pixelStride] = yOf(s[4 * x], s[4 * x + 1], s[4 * x + 2]);
                }
                for (int x = activeW; x < dstW; ++x) {
                    row[static_cast<std::size_t>(x) * yp.pixelStride] = 16;
                }
            }
        } else {
            for (int x = 0; x < dstW; ++x) {
                row[static_cast<std::size_t>(x) * yp.pixelStride] = 16;
            }
        }
    }

    for (int by = 0; by < dstH / 2; ++by) {
        std::uint8_t* uRowPtr = up.base + static_cast<std::size_t>(by) * up.rowStride;
        std::uint8_t* vRowPtr = vp.base + static_cast<std::size_t>(by) * vp.rowStride;
        for (int bx = 0; bx < dstW / 2; ++bx) {
            int rs = 0, gs = 0, bs = 0, count = 0;
            for (int dy = 0; dy < 2; ++dy) {
                const int sy = by * 2 + dy;
                if (sy >= srcH) continue;
                for (int dx = 0; dx < 2; ++dx) {
                    const int sx = bx * 2 + dx;
                    if (sx >= srcW) continue;
                    const std::uint8_t* p = src + (static_cast<std::size_t>(sy) * srcW + sx) * 4u;
                    rs += p[0];
                    gs += p[1];
                    bs += p[2];
                    ++count;
                }
            }
            std::uint8_t uVal = 128, vVal = 128;
            if (count > 0) {
                const int half = count / 2;
                const int r = (rs + half) / count;
                const int g = (gs + half) / count;
                const int b = (bs + half) / count;
                uVal = uOf(r, g, b);
                vVal = vOf(r, g, b);
            }
            uRowPtr[static_cast<std::size_t>(bx) * up.pixelStride] = uVal;
            vRowPtr[static_cast<std::size_t>(bx) * vp.pixelStride] = vVal;
        }
    }
    env->ReleasePrimitiveArrayCritical(rgba, raw, JNI_ABORT);
    return 1;
}

JNIEXPORT jint JNICALL
Java_fr_pilmil_esquisse_engine_EsquisseEngine_nativeRenderText(
    JNIEnv* env, jclass, jlong handle, jbyteArray fontTtf, jstring text,
    jfloat x, jfloat y, jfloat fontPx, jint argb, jint align, jfloat angleDeg) {
    es_engine* e = engineOf(handle);
    if (e == nullptr || !fontTtf || !text) return ES_ERR_ARGUMENT;
    const jsize fontLen = env->GetArrayLength(fontTtf);
    if (fontLen <= 0) return ES_ERR_ARGUMENT;
    jbyte* fontPtr = env->GetByteArrayElements(fontTtf, nullptr);
    const char* utf8 = env->GetStringUTFChars(text, nullptr);
    jint rc = ES_ERR_MEMORY;
    if (fontPtr != nullptr && utf8 != nullptr) {
        rc = es_render_text(
            e,
            reinterpret_cast<const std::uint8_t*>(fontPtr),
            static_cast<std::uint32_t>(fontLen),
            utf8, x, y, fontPx,
            static_cast<std::uint32_t>(argb), align, angleDeg);
    }
    if (utf8 != nullptr) env->ReleaseStringUTFChars(text, utf8);
    if (fontPtr != nullptr) env->ReleaseByteArrayElements(fontTtf, fontPtr, JNI_ABORT);
    return rc;
}

// ===================================== Authenticité hors ligne (Lot P2A) =====================================

namespace {

bool readOptionalString(JNIEnv* env, jstring js, std::string& out, bool& hasValue) {
    if (js == nullptr) {
        out.clear();
        hasValue = false;
        return true;
    }
    const char* c = env->GetStringUTFChars(js, nullptr);
    if (c == nullptr) {
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }
        return false;
    }
    out.assign(c);
    env->ReleaseStringUTFChars(js, c);
    hasValue = true;
    return true;
}

bool readFixedBytes(JNIEnv* env, jbyteArray arr, std::uint8_t* dst, std::size_t expectedLen) {
    if (arr == nullptr || env->GetArrayLength(arr) != static_cast<jsize>(expectedLen)) {
        return false;
    }
    env->GetByteArrayRegion(arr, 0, static_cast<jsize>(expectedLen), reinterpret_cast<jbyte*>(dst));
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        return false;
    }
    return true;
}

void writeStatusCode(JNIEnv* env, jintArray outStatus, int rc) {
    if (outStatus != nullptr && env->GetArrayLength(outStatus) >= 1) {
        const jint v = rc;
        env->SetIntArrayRegion(outStatus, 0, 1, &v);
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }
    }
}

jbyteArray toJavaByteArray(JNIEnv* env, const std::uint8_t* data, std::size_t len) {
    if (len > static_cast<std::size_t>(INT32_MAX)) {
        return nullptr;
    }
    jbyteArray arr = env->NewByteArray(static_cast<jsize>(len));
    if (arr == nullptr) {
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }
        return nullptr;
    }
    if (len > 0 && data != nullptr) {
        env->SetByteArrayRegion(arr, 0, static_cast<jsize>(len), reinterpret_cast<const jbyte*>(data));
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            env->DeleteLocalRef(arr);
            return nullptr;
        }
    }
    return arr;
}

struct JniSignContext {
    JavaVM* vm = nullptr;
    jobject callbackGlobal = nullptr;
    jmethodID signMethod = nullptr;
    bool hasCached = false;
    std::vector<std::uint8_t> cachedEnvelope;
};

struct JniEnvAttachment {
    JavaVM* vm = nullptr;
    JNIEnv* env = nullptr;
    bool attached = false;

    explicit JniEnvAttachment(JavaVM* javaVm) noexcept : vm(javaVm) {
        if (vm == nullptr) {
            return;
        }
        const jint res = vm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6);
        if (res == JNI_EDETACHED) {
            if (vm->AttachCurrentThread(&env, nullptr) == JNI_OK) {
                attached = true;
            } else {
                env = nullptr;
            }
        } else if (res != JNI_OK) {
            env = nullptr;
        }
    }

    ~JniEnvAttachment() {
        if (attached && vm != nullptr) {
            vm->DetachCurrentThread();
        }
    }
};

struct GlobalRefGuard {
    JNIEnv* env = nullptr;
    jobject ref = nullptr;

    ~GlobalRefGuard() {
        if (env != nullptr && ref != nullptr) {
            env->DeleteGlobalRef(ref);
        }
    }
};

int jniProvenanceSignCallback(
    const uint8_t* manifestUtf8,
    size_t manifestLen,
    uint8_t* outEnvelopeUtf8,
    size_t outCapacity,
    size_t* outLen,
    void* userData
) {
    if (outLen == nullptr || userData == nullptr) {
        return ES_ERR_ARGUMENT;
    }
    *outLen = 0;
    if (manifestLen > 0 && manifestUtf8 == nullptr) {
        return ES_ERR_ARGUMENT;
    }
    auto* ctx = static_cast<JniSignContext*>(userData);
    if (!ctx->hasCached) {
        JniEnvAttachment attach(ctx->vm);
        JNIEnv* env = attach.env;
        if (env == nullptr || ctx->callbackGlobal == nullptr || ctx->signMethod == nullptr) {
            return ES_ERR_STATE;
        }
        if (manifestLen > static_cast<std::size_t>(INT32_MAX)) {
            return ES_ERR_ARGUMENT;
        }
        jbyteArray jManifest = env->NewByteArray(static_cast<jsize>(manifestLen));
        if (jManifest == nullptr || env->ExceptionCheck()) {
            if (env->ExceptionCheck()) {
                env->ExceptionClear();
            }
            if (jManifest != nullptr) {
                env->DeleteLocalRef(jManifest);
            }
            return ES_ERR_STATE;
        }
        if (manifestLen > 0) {
            env->SetByteArrayRegion(
                jManifest, 0, static_cast<jsize>(manifestLen), reinterpret_cast<const jbyte*>(manifestUtf8)
            );
            if (env->ExceptionCheck()) {
                env->ExceptionClear();
                env->DeleteLocalRef(jManifest);
                return ES_ERR_STATE;
            }
        }
        jbyteArray jResult = static_cast<jbyteArray>(
            env->CallObjectMethod(ctx->callbackGlobal, ctx->signMethod, jManifest)
        );
        env->DeleteLocalRef(jManifest);
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            if (jResult != nullptr) {
                env->DeleteLocalRef(jResult);
            }
            return ES_ERR_STATE;
        }
        if (jResult == nullptr) {
            return ES_ERR_STATE;
        }
        const jsize resLen = env->GetArrayLength(jResult);
        if (resLen <= 0) {
            env->DeleteLocalRef(jResult);
            return ES_ERR_STATE;
        }
        ctx->cachedEnvelope.resize(static_cast<std::size_t>(resLen));
        env->GetByteArrayRegion(jResult, 0, resLen, reinterpret_cast<jbyte*>(ctx->cachedEnvelope.data()));
        env->DeleteLocalRef(jResult);
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            ctx->cachedEnvelope.clear();
            return ES_ERR_STATE;
        }
        ctx->hasCached = true;
    }

    const std::size_t need = ctx->cachedEnvelope.size();
    *outLen = need;
    if (outEnvelopeUtf8 == nullptr || outCapacity < need) {
        return ES_ERR_ARGUMENT;
    }
    if (need > 0) {
        std::memcpy(outEnvelopeUtf8, ctx->cachedEnvelope.data(), need);
    }
    return ES_OK;
}

bool prepareJniSignContext(JNIEnv* env, jobject signer, JniSignContext& ctx, GlobalRefGuard& guard) {
    if (env == nullptr || signer == nullptr) {
        return false;
    }
    if (env->GetJavaVM(&ctx.vm) != JNI_OK || ctx.vm == nullptr) {
        return false;
    }
    jclass cls = env->GetObjectClass(signer);
    if (cls == nullptr || env->ExceptionCheck()) {
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }
        if (cls != nullptr) {
            env->DeleteLocalRef(cls);
        }
        return false;
    }
    ctx.signMethod = env->GetMethodID(cls, "signManifest", "([B)[B");
    env->DeleteLocalRef(cls);
    if (ctx.signMethod == nullptr || env->ExceptionCheck()) {
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }
        return false;
    }
    ctx.callbackGlobal = env->NewGlobalRef(signer);
    if (ctx.callbackGlobal == nullptr) {
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }
        return false;
    }
    guard.env = env;
    guard.ref = ctx.callbackGlobal;
    return true;
}

} // namespace

ES_JNI(jint, nativeProvenanceSetStrokeInputMeta)(
    JNIEnv*, jobject, jlong handle, jint inputSourceFlags, jlong monoDurationMs, jlong interStrokePauseMs
) {
    es_engine* e = engineOf(handle);
    if (e == nullptr || inputSourceFlags < 0 || inputSourceFlags > 0xFF ||
        monoDurationMs < 0 || interStrokePauseMs < 0) {
        return ES_ERR_ARGUMENT;
    }
    const std::uint32_t dur = static_cast<std::uint32_t>(std::min<jlong>(monoDurationMs, 0xFFFFFFFFLL));
    const std::uint32_t pause = static_cast<std::uint32_t>(std::min<jlong>(interStrokePauseMs, 0xFFFFFFFFLL));
    return es_provenance_set_stroke_input_meta(e, static_cast<std::uint8_t>(inputSourceFlags), dur, pause);
}

ES_JNI(jint, nativeProvenanceRecordSession)(
    JNIEnv* env, jobject, jlong handle, jint event, jlong activeSessionMs, jlong wallUtcEpochS,
    jstring engineVersion, jstring platform
) {
    es_engine* e = engineOf(handle);
    if (e == nullptr || activeSessionMs < 0) {
        return ES_ERR_ARGUMENT;
    }
    std::string engVer;
    std::string plat;
    bool hasEngVer = false;
    bool hasPlat = false;
    if (!readOptionalString(env, engineVersion, engVer, hasEngVer) ||
        !readOptionalString(env, platform, plat, hasPlat)) {
        return ES_ERR_ARGUMENT;
    }
    return es_provenance_record_session(
        e,
        event,
        static_cast<std::uint64_t>(activeSessionMs),
        static_cast<std::int64_t>(wallUtcEpochS),
        hasEngVer ? engVer.c_str() : nullptr,
        hasPlat ? plat.c_str() : nullptr
    );
}

// outLongs >= 36 éléments, outBytes >= 101 octets (document_id[37] + initial_state_sha256[32] + chain_head_sha256[32]).
ES_JNI(jint, nativeProvenanceGetSummary)(
    JNIEnv* env, jobject, jlong handle, jlongArray outLongs, jbyteArray outBytes
) {
    es_engine* e = engineOf(handle);
    if (e == nullptr || outLongs == nullptr || outBytes == nullptr ||
        env->GetArrayLength(outLongs) < 36 || env->GetArrayLength(outBytes) < 101) {
        return ES_ERR_ARGUMENT;
    }
    es_provenance_summary s{};
    s.struct_size = sizeof(es_provenance_summary);
    const int rc = es_provenance_get_summary(e, &s);
    if (rc != ES_OK) {
        return rc;
    }
    const jlong longs[36] = {
        static_cast<jlong>(s.state),
        static_cast<jlong>(s.genesis_mode),
        static_cast<jlong>(s.last_seq),
        static_cast<jlong>(s.record_count),
        static_cast<jlong>(s.created_utc_epoch_s),
        static_cast<jlong>(s.session_count),
        static_cast<jlong>(s.active_draw_duration_ms),
        static_cast<jlong>(s.stroke_count),
        static_cast<jlong>(s.cancelled_stroke_count),
        static_cast<jlong>(s.total_sample_count),
        static_cast<jlong>(s.undo_count),
        static_cast<jlong>(s.redo_count),
        static_cast<jlong>(s.fill_count),
        static_cast<jlong>(s.transform_count),
        static_cast<jlong>(s.adjust_count),
        static_cast<jlong>(s.strokes_by_input[0]),
        static_cast<jlong>(s.strokes_by_input[1]),
        static_cast<jlong>(s.strokes_by_input[2]),
        static_cast<jlong>(s.strokes_by_input[3]),
        static_cast<jlong>(s.strokes_by_input[4]),
        static_cast<jlong>(s.samples_with_hardware_pressure),
        static_cast<jlong>(s.samples_with_tilt),
        static_cast<jlong>(s.os_verified_event_count),
        static_cast<jlong>(s.accessibility_generated_count),
        static_cast<jlong>(s.obscured_window_count),
        static_cast<jlong>(s.pressure_mean_milli),
        static_cast<jlong>(s.pressure_stddev_milli),
        static_cast<jlong>(s.speed_mean_px_s),
        static_cast<jlong>(s.speed_stddev_px_s),
        static_cast<jlong>(s.pause_p50_ms),
        static_cast<jlong>(s.pause_p90_ms),
        static_cast<jlong>(s.cancelled_rate_bps),
        static_cast<jlong>(s.import_record_count),
        static_cast<jlong>(s.selective_undo_count),
        static_cast<jlong>(s.fork_layer_count),
        static_cast<jlong>(s.text_record_count),
    };
    std::uint8_t bytes[101]{};
    std::memcpy(bytes, s.document_id, 37u);
    std::memcpy(bytes + 37u, s.initial_state_sha256, 32u);
    std::memcpy(bytes + 69u, s.chain_head_sha256, 32u);
    env->SetLongArrayRegion(outLongs, 0, 36, longs);
    env->SetByteArrayRegion(outBytes, 0, 101, reinterpret_cast<const jbyte*>(bytes));
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        return ES_ERR_ARGUMENT;
    }
    return ES_OK;
}

ES_JNI(jbyteArray, nativeProvenancePrepareManifest)(
    JNIEnv* env, jobject, jlong handle,
    jstring engineVersion, jstring platform,
    jint withPaper, jint paperTextureCode,
    jbyteArray canonicalPixelsSha256, jlong phash64, jlong dhash64,
    jstring artifactFormat, jbyteArray artifactSha256,
    jint hasOraEntries, jbyteArray oraEntriesSha256,
    jlong sealedUtcEpochS, jintArray outStatus
) {
    es_engine* e = engineOf(handle);
    if (e == nullptr) {
        writeStatusCode(env, outStatus, ES_ERR_STATE);
        return nullptr;
    }
    std::string engVer;
    std::string plat;
    std::string fmt;
    bool hasEngVer = false;
    bool hasPlat = false;
    if (!readOptionalString(env, engineVersion, engVer, hasEngVer) ||
        !readOptionalString(env, platform, plat, hasPlat) ||
        !readString(env, artifactFormat, fmt)) {
        writeStatusCode(env, outStatus, ES_ERR_ARGUMENT);
        return nullptr;
    }
    es_provenance_manifest_params mp{};
    mp.struct_size = sizeof(es_provenance_manifest_params);
    mp.engine_version = hasEngVer ? engVer.c_str() : nullptr;
    mp.platform = hasPlat ? plat.c_str() : nullptr;
    mp.with_paper = withPaper;
    mp.paper_texture_code = paperTextureCode;
    if (!readFixedBytes(env, canonicalPixelsSha256, mp.canonical_pixels_sha256, 32u) ||
        !readFixedBytes(env, artifactSha256, mp.artifact_sha256, 32u)) {
        writeStatusCode(env, outStatus, ES_ERR_ARGUMENT);
        return nullptr;
    }
    mp.phash_64 = static_cast<std::uint64_t>(phash64);
    mp.dhash_64 = static_cast<std::uint64_t>(dhash64);
    mp.artifact_format = fmt.c_str();
    mp.has_ora_entries = hasOraEntries != 0 ? 1 : 0;
    if (mp.has_ora_entries != 0) {
        if (!readFixedBytes(env, oraEntriesSha256, mp.ora_entries_sha256, 32u)) {
            writeStatusCode(env, outStatus, ES_ERR_ARGUMENT);
            return nullptr;
        }
    }
    mp.sealed_utc_epoch_s = static_cast<std::int64_t>(sealedUtcEpochS);

    std::size_t outLen = 0;
    int rc = es_provenance_prepare_manifest(e, &mp, nullptr, 0u, &outLen);
    if (rc != ES_OK && rc != ES_ERR_ARGUMENT) {
        writeStatusCode(env, outStatus, rc);
        return nullptr;
    }
    if (outLen == 0u || outLen > 16u * 1024u * 1024u) {
        writeStatusCode(env, outStatus, rc != ES_OK ? rc : ES_ERR_MEMORY);
        return nullptr;
    }
    std::vector<std::uint8_t> buf(outLen);
    std::size_t actualLen = 0;
    rc = es_provenance_prepare_manifest(e, &mp, buf.data(), buf.size(), &actualLen);
    writeStatusCode(env, outStatus, rc);
    if (rc != ES_OK) {
        return nullptr;
    }
    return toJavaByteArray(env, buf.data(), actualLen);
}

ES_JNI(jint, nativeExportPngWithProvenance)(
    JNIEnv* env, jobject, jlong handle, jstring path,
    jstring engineVersion, jstring platform,
    jint withPaper, jint paperTextureCode, jint embedXmp,
    jlong sealedUtcEpochS, jobject signer
) {
    es_engine* e = engineOf(handle);
    std::string p;
    std::string engVer;
    std::string plat;
    bool hasEngVer = false;
    bool hasPlat = false;
    if (e == nullptr || !readString(env, path, p) ||
        !readOptionalString(env, engineVersion, engVer, hasEngVer) ||
        !readOptionalString(env, platform, plat, hasPlat)) {
        return ES_ERR_ARGUMENT;
    }
    JniSignContext ctx{};
    GlobalRefGuard guard{};
    if (!prepareJniSignContext(env, signer, ctx, guard)) {
        return ES_ERR_ARGUMENT;
    }
    es_provenance_export_params ep{};
    ep.struct_size = sizeof(es_provenance_export_params);
    ep.engine_version = hasEngVer ? engVer.c_str() : nullptr;
    ep.platform = hasPlat ? plat.c_str() : nullptr;
    ep.with_paper = withPaper;
    ep.paper_texture_code = paperTextureCode;
    ep.embed_xmp = embedXmp;
    ep.sealed_utc_epoch_s = static_cast<std::int64_t>(sealedUtcEpochS);
    ep.sign_fn = jniProvenanceSignCallback;
    ep.sign_user_data = &ctx;
    return es_export_png_with_provenance(e, p.c_str(), &ep);
}

ES_JNI(jint, nativeExportOraWithProvenance)(
    JNIEnv* env, jobject, jlong handle, jstring path,
    jstring engineVersion, jstring platform,
    jint withPaper, jint paperTextureCode,
    jlong sealedUtcEpochS, jobject signer
) {
    es_engine* e = engineOf(handle);
    std::string p;
    std::string engVer;
    std::string plat;
    bool hasEngVer = false;
    bool hasPlat = false;
    if (e == nullptr || !readString(env, path, p) ||
        !readOptionalString(env, engineVersion, engVer, hasEngVer) ||
        !readOptionalString(env, platform, plat, hasPlat)) {
        return ES_ERR_ARGUMENT;
    }
    JniSignContext ctx{};
    GlobalRefGuard guard{};
    if (!prepareJniSignContext(env, signer, ctx, guard)) {
        return ES_ERR_ARGUMENT;
    }
    es_provenance_export_params ep{};
    ep.struct_size = sizeof(es_provenance_export_params);
    ep.engine_version = hasEngVer ? engVer.c_str() : nullptr;
    ep.platform = hasPlat ? plat.c_str() : nullptr;
    ep.with_paper = withPaper;
    ep.paper_texture_code = paperTextureCode;
    ep.embed_xmp = 0;
    ep.sealed_utc_epoch_s = static_cast<std::int64_t>(sealedUtcEpochS);
    ep.sign_fn = jniProvenanceSignCallback;
    ep.sign_user_data = &ctx;
    return es_export_ora_with_provenance(e, p.c_str(), &ep);
}

extern "C" JNIEXPORT jbyteArray JNICALL
Java_fr_pilmil_esquisse_engine_EsquisseFiles_nativeProvenanceBuildTsq(
    JNIEnv* env, jclass, jbyteArray digest, jbyteArray nonce, jintArray outStatus
) {
    std::uint8_t digestBytes[32]{};
    std::uint8_t nonceBytes[8]{};
    if (!readFixedBytes(env, digest, digestBytes, 32u) ||
        !readFixedBytes(env, nonce, nonceBytes, 8u)) {
        writeStatusCode(env, outStatus, ES_ERR_ARGUMENT);
        return nullptr;
    }
    std::uint8_t stackBuf[128]{};
    std::size_t outLen = 0;
    int rc = es_provenance_build_tsq(digestBytes, nonceBytes, stackBuf, sizeof(stackBuf), &outLen);
    if (rc == ES_OK) {
        writeStatusCode(env, outStatus, ES_OK);
        return toJavaByteArray(env, stackBuf, outLen);
    }
    if (rc == ES_ERR_ARGUMENT && outLen > sizeof(stackBuf) && outLen <= 4096u) {
        std::vector<std::uint8_t> heapBuf(outLen);
        std::size_t actualLen = 0;
        rc = es_provenance_build_tsq(digestBytes, nonceBytes, heapBuf.data(), heapBuf.size(), &actualLen);
        writeStatusCode(env, outStatus, rc);
        return rc == ES_OK ? toJavaByteArray(env, heapBuf.data(), actualLen) : nullptr;
    }
    writeStatusCode(env, outStatus, rc);
    return nullptr;
}

extern "C" JNIEXPORT jint JNICALL
Java_fr_pilmil_esquisse_engine_EsquisseFiles_nativeProvenanceInspectReceipt(
    JNIEnv* env, jclass, jbyteArray bytes, jbyteArray expectedDigest, jlongArray outLongs, jbyteArray outGenTimeUtc
) {
    if (bytes == nullptr || outLongs == nullptr || outGenTimeUtc == nullptr ||
        env->GetArrayLength(outLongs) < 4 || env->GetArrayLength(outGenTimeUtc) < 21) {
        return ES_ERR_ARGUMENT;
    }
    std::uint8_t digestBytes[32]{};
    if (!readFixedBytes(env, expectedDigest, digestBytes, 32u)) {
        return ES_ERR_ARGUMENT;
    }
    const jsize len = env->GetArrayLength(bytes);
    if (len <= 0 || len > 16 * 1024 * 1024) {
        return ES_ERR_ARGUMENT;
    }
    std::vector<std::uint8_t> buf(static_cast<std::size_t>(len));
    env->GetByteArrayRegion(bytes, 0, len, reinterpret_cast<jbyte*>(buf.data()));
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        return ES_ERR_ARGUMENT;
    }
    es_provenance_receipt_info info{};
    info.struct_size = sizeof(es_provenance_receipt_info);
    const int rc = es_provenance_inspect_receipt(buf.data(), buf.size(), digestBytes, &info);
    const jlong longs[4] = {
        static_cast<jlong>(info.kind),
        static_cast<jlong>(info.status),
        static_cast<jlong>(info.has_gen_time),
        static_cast<jlong>(info.gen_time_epoch_s),
    };
    env->SetLongArrayRegion(outLongs, 0, 4, longs);
    env->SetByteArrayRegion(outGenTimeUtc, 0, 21, reinterpret_cast<const jbyte*>(info.gen_time_utc));
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        return ES_ERR_ARGUMENT;
    }
    return rc;
}

namespace {

jbyteArray inspectProvenancePath(
    JNIEnv* env,
    jstring path,
    jintArray outStatus,
    int (*inspectFn)(const char*, uint8_t*, size_t, size_t*)
) {
    std::string p;
    if (!readString(env, path, p) || p.empty()) {
        writeStatusCode(env, outStatus, ES_ERR_ARGUMENT);
        return nullptr;
    }
    std::size_t outLen = 0;
    int rc = inspectFn(p.c_str(), nullptr, 0u, &outLen);
    if (rc != ES_OK && rc != ES_ERR_ARGUMENT) {
        writeStatusCode(env, outStatus, rc);
        return nullptr;
    }
    if (outLen == 0u || outLen > 16u * 1024u * 1024u) {
        writeStatusCode(env, outStatus, rc != ES_OK ? rc : ES_ERR_MEMORY);
        return nullptr;
    }
    std::vector<std::uint8_t> buf(outLen);
    std::size_t actualLen = 0;
    rc = inspectFn(p.c_str(), buf.data(), buf.size(), &actualLen);
    writeStatusCode(env, outStatus, rc);
    if (rc != ES_OK) {
        return nullptr;
    }
    return toJavaByteArray(env, buf.data(), actualLen);
}

} // namespace

extern "C" JNIEXPORT jbyteArray JNICALL
Java_fr_pilmil_esquisse_engine_EsquisseFiles_nativeProvenanceInspectPng(
    JNIEnv* env, jclass, jstring path, jintArray outStatus
) {
    return inspectProvenancePath(env, path, outStatus, es_provenance_inspect_png);
}

extern "C" JNIEXPORT jbyteArray JNICALL
Java_fr_pilmil_esquisse_engine_EsquisseFiles_nativeProvenanceInspectOra(
    JNIEnv* env, jclass, jstring path, jintArray outStatus
) {
    return inspectProvenancePath(env, path, outStatus, es_provenance_inspect_ora);
}

extern "C" JNIEXPORT jint JNICALL
Java_fr_pilmil_esquisse_engine_EsquisseFiles_nativeProvenanceReplayVerify(
    JNIEnv* env, jclass,
    jstring journalPath, jstring assetsDir, jstring tempWorkDir,
    jint canvasW, jint canvasH, jint withPaper, jint paperTintArgb, jfloat paperGrain,
    jbyteArray expectedChainHead, jbyteArray expectedPixelsSha256,
    jint hasExpectedPhash, jlong expectedPhash64, jlong expectedDhash64,
    jint maxPhashDist, jint maxDhashDist,
    jint hasExpectedCounts, jlong expectedStrokeCount, jlong expectedTotalSampleCount, jlong expectedLastSeq,
    jstring referencePngPath, jlongArray outLongs, jbyteArray outBytes
) {
    if (outLongs == nullptr || outBytes == nullptr ||
        env->GetArrayLength(outLongs) < 12 || env->GetArrayLength(outBytes) < 64) {
        return ES_ERR_ARGUMENT;
    }
    std::string jPath;
    std::string aDir;
    std::string tmpDir;
    std::string refPng;
    bool hasAssets = false;
    bool hasTemp = false;
    bool hasRefPng = false;
    if (!readString(env, journalPath, jPath) || jPath.empty() ||
        !readOptionalString(env, assetsDir, aDir, hasAssets) ||
        !readOptionalString(env, tempWorkDir, tmpDir, hasTemp) ||
        !readOptionalString(env, referencePngPath, refPng, hasRefPng)) {
        return ES_ERR_ARGUMENT;
    }

    es_provenance_replay_params rp{};
    rp.struct_size = sizeof(es_provenance_replay_params);
    rp.journal_path = jPath.c_str();
    rp.assets_dir = hasAssets && !aDir.empty() ? aDir.c_str() : nullptr;
    rp.temp_work_dir = hasTemp && !tmpDir.empty() ? tmpDir.c_str() : nullptr;
    rp.canvas_w = canvasW > 0 ? static_cast<std::uint32_t>(canvasW) : 0u;
    rp.canvas_h = canvasH > 0 ? static_cast<std::uint32_t>(canvasH) : 0u;
    rp.with_paper = withPaper;
    rp.paper_tint_argb = static_cast<std::uint32_t>(paperTintArgb);
    rp.paper_grain = paperGrain;
    if (expectedChainHead != nullptr) {
        if (!readFixedBytes(env, expectedChainHead, rp.expected_chain_head_sha256, 32u)) {
            return ES_ERR_ARGUMENT;
        }
        rp.has_expected_chain_head = 1;
    }
    if (expectedPixelsSha256 != nullptr) {
        if (!readFixedBytes(env, expectedPixelsSha256, rp.expected_pixels_sha256, 32u)) {
            return ES_ERR_ARGUMENT;
        }
        rp.has_expected_pixels_sha256 = 1;
    }
    rp.has_expected_phash = hasExpectedPhash != 0 ? 1 : 0;
    rp.expected_phash_64 = static_cast<std::uint64_t>(expectedPhash64);
    rp.expected_dhash_64 = static_cast<std::uint64_t>(expectedDhash64);
    rp.max_phash_dist = maxPhashDist;
    rp.max_dhash_dist = maxDhashDist;
    rp.has_expected_counts = hasExpectedCounts != 0 ? 1 : 0;
    rp.expected_stroke_count = expectedStrokeCount >= 0 ? static_cast<std::uint64_t>(expectedStrokeCount) : 0u;
    rp.expected_total_sample_count =
        expectedTotalSampleCount >= 0 ? static_cast<std::uint64_t>(expectedTotalSampleCount) : 0u;
    rp.expected_last_seq = expectedLastSeq >= 0 ? static_cast<std::uint64_t>(expectedLastSeq) : 0u;
    rp.reference_png_path = hasRefPng && !refPng.empty() ? refPng.c_str() : nullptr;

    es_provenance_replay_result rr{};
    rr.struct_size = sizeof(es_provenance_replay_result);
    const int rc = es_provenance_replay_verify(&rp, &rr);
    if (rc != ES_OK) {
        return rc;
    }
    const jlong longs[12] = {
        static_cast<jlong>(rr.verdict),
        static_cast<jlong>(rr.canvas_w),
        static_cast<jlong>(rr.canvas_h),
        static_cast<jlong>(rr.replayed_last_seq),
        static_cast<jlong>(rr.replayed_record_count),
        static_cast<jlong>(rr.replayed_stroke_count),
        static_cast<jlong>(rr.replayed_total_sample_count),
        static_cast<jlong>(rr.replayed_phash_64),
        static_cast<jlong>(rr.replayed_dhash_64),
        static_cast<jlong>(rr.phash_distance),
        static_cast<jlong>(rr.dhash_distance),
        static_cast<jlong>(rr.max_channel_diff),
    };
    std::uint8_t bytes[64]{};
    std::memcpy(bytes, rr.replayed_chain_head_sha256, 32u);
    std::memcpy(bytes + 32u, rr.replayed_pixels_sha256, 32u);
    env->SetLongArrayRegion(outLongs, 0, 12, longs);
    env->SetByteArrayRegion(outBytes, 0, 64, reinterpret_cast<const jbyte*>(bytes));
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        return ES_ERR_ARGUMENT;
    }
    return ES_OK;
}

} // extern "C"
