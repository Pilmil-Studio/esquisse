package fr.pilmil.esquisse.engine

import fr.pilmil.esquisse.BuildConfig

/**
 * Codes et constantes publics du moteur C (`esquisse_engine.h`).
 */
object EsquisseConstants {
    const val ES_OK = 0
    const val ES_ERR_MEMORY = -1
    const val ES_ERR_IO = -2
    const val ES_ERR_CORRUPTED = -3
    const val ES_ERR_ARGUMENT = -4
    const val ES_ERR_UNSUPPORTED = -5
    const val ES_ERR_STATE = -6

    const val BRUSH_PENCIL = 0
    const val BRUSH_PEN = 1
    const val BRUSH_BRUSH = 2
    const val BRUSH_ERASER = 3

    // Constantes v2 (préparation de l'interface, sans appel JNI v2)
    const val BRUSH_MARKER = 4
    const val BRUSH_SOFT = 5
    const val BRUSH_WATERCOLOR = 6
    const val BRUSH_SMUDGE = 7

    const val BLEND_NORMAL = 0
    const val BLEND_MULTIPLY = 1
    const val BLEND_SCREEN = 2
    const val BLEND_OVERLAY = 3
    const val BLEND_DARKEN = 4
    const val BLEND_LIGHTEN = 5

    const val SYM_NONE = 0
    const val SYM_VERTICAL = 1
    const val SYM_HORIZONTAL = 2
    const val SYM_BOTH = 3
    const val SYM_RADIAL = 4

    const val GRID_NONE = 0
    const val GRID_DOTS = 1
    const val GRID_SQUARES = 2
    const val GRID_ISO = 3
    const val GRID_THIRDS = 4

    const val TRIM_RUNNING_LOW = 1
    const val TRIM_RUNNING_CRITICAL = 2

    const val SAMPLE_FLOAT_STRIDE = 6
    const val MEM_STATS_COUNT = 8

    /** Repli vers les identifiants v1 supportés par `es_stroke_begin` tant que l'API v2 n'est pas branchée. */
    fun toV1EngineBrush(brush: Int): Int = when (brush) {
        BRUSH_PENCIL, BRUSH_PEN, BRUSH_BRUSH, BRUSH_ERASER -> brush
        BRUSH_MARKER -> BRUSH_PEN
        BRUSH_SOFT, BRUSH_WATERCOLOR, BRUSH_SMUDGE -> BRUSH_BRUSH
        else -> BRUSH_PENCIL
    }
}

/**
 * Tampon réutilisable d'échantillons bruts sans allocation par événement.
 * Disposition de [floats] par échantillon : `[sx, sy, pressure, touchMajor, tilt, orientation]`.
 */
class RawSampleBuffer(initialCapacity: Int = 64) {
    var floats: FloatArray = FloatArray(initialCapacity * EsquisseConstants.SAMPLE_FLOAT_STRIDE)
        private set
    var timestamps: DoubleArray = DoubleArray(initialCapacity)
        private set
    var count: Int = 0
        private set

    fun clear() {
        count = 0
    }

    fun add(
        sx: Float,
        sy: Float,
        tMs: Double,
        pressure: Float,
        touchMajor: Float,
        tilt: Float,
        orientation: Float,
    ) {
        ensureCapacity(count + 1)
        val base = count * EsquisseConstants.SAMPLE_FLOAT_STRIDE
        floats[base + 0] = sx
        floats[base + 1] = sy
        floats[base + 2] = pressure
        floats[base + 3] = touchMajor
        floats[base + 4] = tilt
        floats[base + 5] = orientation
        timestamps[count] = tMs
        count += 1
    }

    fun copyFrom(other: RawSampleBuffer) {
        clear()
        if (other.count == 0) return
        ensureCapacity(other.count)
        System.arraycopy(
            other.floats,
            0,
            floats,
            0,
            other.count * EsquisseConstants.SAMPLE_FLOAT_STRIDE,
        )
        System.arraycopy(other.timestamps, 0, timestamps, 0, other.count)
        count = other.count
    }

    private fun ensureCapacity(required: Int) {
        if (required <= timestamps.size) return
        var newCap = timestamps.size.coerceAtLeast(16)
        while (newCap < required) {
            newCap *= 2
        }
        floats = floats.copyOf(newCap * EsquisseConstants.SAMPLE_FLOAT_STRIDE)
        timestamps = timestamps.copyOf(newCap)
    }
}

/**
 * Enveloppe JNI du moteur C++ Esquisse.
 * Toutes les méthodes (hors [memStatsGet]) doivent être appelées sur le thread GL.
 */
class EsquisseEngine(
    budgetBytes: Long,
    val canvasWidth: Int,
    val canvasHeight: Int,
    dpPerPx: Float,
) {
    @Volatile
    private var handle: Long = 0L

    @Volatile
    private var glThread: Thread? = null

    private val lifecycleLock = Any()

    init {
        handle = nativeCreate(budgetBytes, canvasWidth, canvasHeight, dpPerPx)
    }

    val isCreated: Boolean
        get() = handle != 0L

    fun bindGlThread() {
        glThread = Thread.currentThread()
    }

    private fun assertGlThread() {
        if (!BuildConfig.DEBUG) return
        val expected = glThread ?: return
        val current = Thread.currentThread()
        check(current === expected) {
            "Appel EsquisseEngine sur mauvais thread (${current.name}, attendu ${expected.name})"
        }
    }

    fun docOpen(dir: String): Int {
        assertGlThread()
        val h = handle
        return if (h != 0L) nativeDocOpen(h, dir) else EsquisseConstants.ES_ERR_STATE
    }

    fun docCheckpoint(): Int {
        assertGlThread()
        val h = handle
        return if (h != 0L) nativeDocCheckpoint(h) else EsquisseConstants.ES_ERR_STATE
    }

    fun docClose(): Int {
        assertGlThread()
        val h = handle
        return if (h != 0L) nativeDocClose(h) else EsquisseConstants.ES_ERR_STATE
    }

    fun layerAdd(index: Int): Int {
        assertGlThread()
        val h = handle
        return if (h != 0L) nativeLayerAdd(h, index) else EsquisseConstants.ES_ERR_STATE
    }

    fun layerRemove(id: Int): Int {
        assertGlThread()
        val h = handle
        return if (h != 0L) nativeLayerRemove(h, id) else EsquisseConstants.ES_ERR_STATE
    }

    fun layerSetActive(id: Int): Int {
        assertGlThread()
        val h = handle
        return if (h != 0L) nativeLayerSetActive(h, id) else EsquisseConstants.ES_ERR_STATE
    }

    fun layerSetProps(
        id: Int,
        opacity: Float,
        blendMode: Int,
        visible: Boolean,
        alphaLock: Boolean,
        clip: Boolean,
    ): Int {
        assertGlThread()
        val h = handle
        return if (h != 0L) {
            nativeLayerSetProps(h, id, opacity, blendMode, visible, alphaLock, clip)
        } else {
            EsquisseConstants.ES_ERR_STATE
        }
    }

    fun strokeBegin(
        brush: Int,
        baseRadius: Float,
        colorArgb: Int,
        opacity: Float,
        seed: Long,
        viewScreenToCanvas: FloatArray,
        sx: Float,
        sy: Float,
        tMs: Double,
        pressure: Float,
        touchMajor: Float,
        tilt: Float,
        orientation: Float,
    ): Int {
        assertGlThread()
        val h = handle
        return if (h != 0L) {
            nativeStrokeBegin(
                h,
                brush,
                baseRadius,
                colorArgb,
                opacity,
                seed,
                viewScreenToCanvas,
                sx,
                sy,
                tMs,
                pressure,
                touchMajor,
                tilt,
                orientation,
            )
        } else {
            EsquisseConstants.ES_ERR_STATE
        }
    }

    fun strokeAdd(buffer: RawSampleBuffer): Int {
        assertGlThread()
        val h = handle
        if (h == 0L) return EsquisseConstants.ES_ERR_STATE
        if (buffer.count <= 0) return EsquisseConstants.ES_OK
        return nativeStrokeAdd(h, buffer.floats, buffer.timestamps, buffer.count)
    }

    fun strokeCancel(): Int {
        assertGlThread()
        val h = handle
        return if (h != 0L) nativeStrokeCancel(h) else EsquisseConstants.ES_ERR_STATE
    }

    fun strokeEnd(): Int {
        assertGlThread()
        val h = handle
        return if (h != 0L) nativeStrokeEnd(h) else EsquisseConstants.ES_ERR_STATE
    }

    fun undo(): Int {
        assertGlThread()
        val h = handle
        return if (h != 0L) nativeUndo(h) else EsquisseConstants.ES_ERR_STATE
    }

    fun redo(): Int {
        assertGlThread()
        val h = handle
        return if (h != 0L) nativeRedo(h) else EsquisseConstants.ES_ERR_STATE
    }

    fun glInit(): Int {
        assertGlThread()
        val h = handle
        return if (h != 0L) nativeGlInit(h) else EsquisseConstants.ES_ERR_STATE
    }

    fun glRelease() {
        assertGlThread()
        val h = handle
        if (h != 0L) {
            nativeGlRelease(h)
        }
    }

    fun renderFront(viewCanvasToScreen: FloatArray, predicted: RawSampleBuffer?) {
        assertGlThread()
        val h = handle
        if (h == 0L) return
        if (predicted != null && predicted.count > 0) {
            nativeRenderFront(
                h,
                viewCanvasToScreen,
                predicted.floats,
                predicted.timestamps,
                predicted.count,
            )
        } else {
            nativeRenderFront(h, viewCanvasToScreen, null, null, 0)
        }
    }

    fun renderFull(viewCanvasToScreen: FloatArray) {
        assertGlThread()
        val h = handle
        if (h != 0L) {
            nativeRenderFull(h, viewCanvasToScreen)
        }
    }

    fun trim(level: Int) {
        assertGlThread()
        val h = handle
        if (h != 0L) {
            nativeTrim(h, level)
        }
    }

    /** Lecture thread-safe des compteurs atomiques de mémoire (§3). */
    fun memStatsGet(outStats: LongArray) {
        require(outStats.size >= EsquisseConstants.MEM_STATS_COUNT)
        synchronized(lifecycleLock) {
            val h = handle
            if (h != 0L) {
                nativeMemStatsGet(h, outStats)
            }
        }
    }

    fun destroy() {
        assertGlThread()
        synchronized(lifecycleLock) {
            val h = handle
            if (h != 0L) {
                handle = 0L
                nativeDestroy(h)
            }
        }
    }

    private external fun nativeCreate(
        budgetBytes: Long,
        canvasW: Int,
        canvasH: Int,
        dpPerPx: Float,
    ): Long

    private external fun nativeDestroy(handle: Long)
    private external fun nativeDocOpen(handle: Long, dir: String): Int
    private external fun nativeDocCheckpoint(handle: Long): Int
    private external fun nativeDocClose(handle: Long): Int
    private external fun nativeLayerAdd(handle: Long, index: Int): Int
    private external fun nativeLayerRemove(handle: Long, id: Int): Int
    private external fun nativeLayerSetActive(handle: Long, id: Int): Int
    private external fun nativeLayerSetProps(
        handle: Long,
        id: Int,
        opacity: Float,
        blendMode: Int,
        visible: Boolean,
        alphaLock: Boolean,
        clip: Boolean,
    ): Int

    private external fun nativeStrokeBegin(
        handle: Long,
        brush: Int,
        baseRadius: Float,
        color: Int,
        opacity: Float,
        seed: Long,
        viewScreenToCanvas: FloatArray,
        sx: Float,
        sy: Float,
        tMs: Double,
        pressure: Float,
        touchMajor: Float,
        tilt: Float,
        orientation: Float,
    ): Int

    private external fun nativeStrokeAdd(
        handle: Long,
        floats: FloatArray,
        timestamps: DoubleArray,
        count: Int,
    ): Int

    private external fun nativeStrokeCancel(handle: Long): Int
    private external fun nativeStrokeEnd(handle: Long): Int
    private external fun nativeUndo(handle: Long): Int
    private external fun nativeRedo(handle: Long): Int
    private external fun nativeGlInit(handle: Long): Int
    private external fun nativeGlRelease(handle: Long)
    private external fun nativeRenderFront(
        handle: Long,
        viewCanvasToScreen: FloatArray,
        predFloats: FloatArray?,
        predTimestamps: DoubleArray?,
        predCount: Int,
    )

    private external fun nativeRenderFull(handle: Long, viewCanvasToScreen: FloatArray)
    private external fun nativeTrim(handle: Long, level: Int)
    private external fun nativeMemStatsGet(handle: Long, outStats: LongArray)

    companion object {
        init {
            System.loadLibrary("esquisse")
        }
    }
}
