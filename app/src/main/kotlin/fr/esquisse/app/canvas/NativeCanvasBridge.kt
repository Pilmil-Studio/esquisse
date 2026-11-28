package fr.esquisse.app.canvas

/**
 * Pont JNI vers le moteur C++20 OpenGL ES (libesquisse.so).
 */
internal class NativeCanvasBridge(
    canvasWidth: Int = 1920,
    canvasHeight: Int = 1200,
) {
    private var handle: Long = nativeCreate(canvasWidth, canvasHeight)

    fun onSurfaceCreated() {
        if (handle != 0L) nativeOnSurfaceCreated(handle)
    }

    fun onSurfaceChanged(width: Int, height: Int) {
        if (handle != 0L) nativeOnSurfaceChanged(handle, width, height)
    }

    fun onDrawFrame() {
        if (handle != 0L) nativeOnDrawFrame(handle)
    }

    fun setCamera(panX: Float, panY: Float, zoom: Float, rotationRad: Float) {
        if (handle != 0L) nativeSetCamera(handle, panX, panY, zoom, rotationRad)
    }

    fun beginStroke(
        x: Float,
        y: Float,
        timestampMs: Double,
        pressure: Float,
        rgba: Int,
        radius: Float,
        opacity: Float,
        brushType: Int,
    ) {
        if (handle != 0L) {
            nativeBeginStroke(handle, x, y, timestampMs, pressure, rgba, radius, opacity, brushType)
        }
    }

    fun moveStroke(x: Float, y: Float, timestampMs: Double, pressure: Float) {
        if (handle != 0L) nativeMoveStroke(handle, x, y, timestampMs, pressure)
    }

    fun endStroke() {
        if (handle != 0L) nativeEndStroke(handle)
    }

    fun cancelStroke() {
        if (handle != 0L) nativeCancelStroke(handle)
    }

    fun undo(): Boolean = handle != 0L && nativeUndo(handle)
    fun redo(): Boolean = handle != 0L && nativeRedo(handle)
    fun canUndo(): Boolean = handle != 0L && nativeCanUndo(handle)
    fun canRedo(): Boolean = handle != 0L && nativeCanRedo(handle)

    fun destroy() {
        if (handle != 0L) {
            nativeDestroy(handle)
            handle = 0L
        }
    }

    private external fun nativeCreate(canvasWidth: Int, canvasHeight: Int): Long
    private external fun nativeDestroy(handle: Long)
    private external fun nativeOnSurfaceCreated(handle: Long)
    private external fun nativeOnSurfaceChanged(handle: Long, width: Int, height: Int)
    private external fun nativeOnDrawFrame(handle: Long)
    private external fun nativeSetCamera(handle: Long, panX: Float, panY: Float, zoom: Float, rotationRad: Float)
    private external fun nativeBeginStroke(
        handle: Long,
        x: Float,
        y: Float,
        timestampMs: Double,
        pressure: Float,
        rgba: Int,
        radius: Float,
        opacity: Float,
        brushType: Int,
    )
    private external fun nativeMoveStroke(handle: Long, x: Float, y: Float, timestampMs: Double, pressure: Float)
    private external fun nativeEndStroke(handle: Long)
    private external fun nativeCancelStroke(handle: Long)
    private external fun nativeUndo(handle: Long): Boolean
    private external fun nativeRedo(handle: Long): Boolean
    private external fun nativeCanUndo(handle: Long): Boolean
    private external fun nativeCanRedo(handle: Long): Boolean

    companion object {
        init {
            System.loadLibrary("esquisse")
        }
    }
}
