#include "render/GlCanvasEngine.hpp"

#include <jni.h>

using esquisse::GlCanvasEngine;

extern "C" {

JNIEXPORT jlong JNICALL
Java_fr_esquisse_app_canvas_NativeCanvasBridge_nativeCreate(
    JNIEnv*, jobject, jint canvasWidth, jint canvasHeight
) {
    return reinterpret_cast<jlong>(new GlCanvasEngine(canvasWidth, canvasHeight));
}

JNIEXPORT void JNICALL
Java_fr_esquisse_app_canvas_NativeCanvasBridge_nativeDestroy(JNIEnv*, jobject, jlong handle) {
    delete reinterpret_cast<GlCanvasEngine*>(handle);
}

JNIEXPORT void JNICALL
Java_fr_esquisse_app_canvas_NativeCanvasBridge_nativeOnSurfaceCreated(JNIEnv*, jobject, jlong handle) {
    if (auto* engine = reinterpret_cast<GlCanvasEngine*>(handle)) {
        engine->onSurfaceCreated();
    }
}

JNIEXPORT void JNICALL
Java_fr_esquisse_app_canvas_NativeCanvasBridge_nativeOnSurfaceChanged(
    JNIEnv*, jobject, jlong handle, jint width, jint height
) {
    if (auto* engine = reinterpret_cast<GlCanvasEngine*>(handle)) {
        engine->onSurfaceChanged(width, height);
    }
}

JNIEXPORT void JNICALL
Java_fr_esquisse_app_canvas_NativeCanvasBridge_nativeOnDrawFrame(JNIEnv*, jobject, jlong handle) {
    if (auto* engine = reinterpret_cast<GlCanvasEngine*>(handle)) {
        engine->onDrawFrame();
    }
}

JNIEXPORT void JNICALL
Java_fr_esquisse_app_canvas_NativeCanvasBridge_nativeSetCamera(
    JNIEnv*, jobject, jlong handle, jfloat panX, jfloat panY, jfloat zoom, jfloat rotationRad
) {
    if (auto* engine = reinterpret_cast<GlCanvasEngine*>(handle)) {
        engine->setCamera(panX, panY, zoom, rotationRad);
    }
}

JNIEXPORT void JNICALL
Java_fr_esquisse_app_canvas_NativeCanvasBridge_nativeBeginStroke(
    JNIEnv*, jobject, jlong handle,
    jfloat x, jfloat y, jdouble timestampMs, jfloat pressure,
    jint rgba, jfloat radius, jfloat opacity, jint brushType
) {
    if (auto* engine = reinterpret_cast<GlCanvasEngine*>(handle)) {
        engine->beginStroke(x, y, timestampMs, pressure,
                            static_cast<uint32_t>(rgba), radius, opacity, brushType);
    }
}

JNIEXPORT void JNICALL
Java_fr_esquisse_app_canvas_NativeCanvasBridge_nativeMoveStroke(
    JNIEnv*, jobject, jlong handle, jfloat x, jfloat y, jdouble timestampMs, jfloat pressure
) {
    if (auto* engine = reinterpret_cast<GlCanvasEngine*>(handle)) {
        engine->moveStroke(x, y, timestampMs, pressure);
    }
}

JNIEXPORT void JNICALL
Java_fr_esquisse_app_canvas_NativeCanvasBridge_nativeEndStroke(JNIEnv*, jobject, jlong handle) {
    if (auto* engine = reinterpret_cast<GlCanvasEngine*>(handle)) {
        engine->endStroke();
    }
}

JNIEXPORT void JNICALL
Java_fr_esquisse_app_canvas_NativeCanvasBridge_nativeCancelStroke(JNIEnv*, jobject, jlong handle) {
    if (auto* engine = reinterpret_cast<GlCanvasEngine*>(handle)) {
        engine->cancelStroke();
    }
}

JNIEXPORT jboolean JNICALL
Java_fr_esquisse_app_canvas_NativeCanvasBridge_nativeUndo(JNIEnv*, jobject, jlong handle) {
    auto* engine = reinterpret_cast<GlCanvasEngine*>(handle);
    return (engine && engine->undo()) ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jboolean JNICALL
Java_fr_esquisse_app_canvas_NativeCanvasBridge_nativeRedo(JNIEnv*, jobject, jlong handle) {
    auto* engine = reinterpret_cast<GlCanvasEngine*>(handle);
    return (engine && engine->redo()) ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jboolean JNICALL
Java_fr_esquisse_app_canvas_NativeCanvasBridge_nativeCanUndo(JNIEnv*, jobject, jlong handle) {
    auto* engine = reinterpret_cast<GlCanvasEngine*>(handle);
    return (engine && engine->canUndo()) ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jboolean JNICALL
Java_fr_esquisse_app_canvas_NativeCanvasBridge_nativeCanRedo(JNIEnv*, jobject, jlong handle) {
    auto* engine = reinterpret_cast<GlCanvasEngine*>(handle);
    return (engine && engine->canRedo()) ? JNI_TRUE : JNI_FALSE;
}

} // extern "C"
