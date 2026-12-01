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

    // es_history_state
    const val HISTORY_CAN_UNDO = 1
    const val HISTORY_CAN_REDO = 2

    /** Immobilité (ms) après avoir tracé pour que QuickShape reconnaisse la forme (miroir de ES_QUICKSHAPE_HOLD_MS). */
    const val QUICKSHAPE_HOLD_MS = 1000

    const val BRUSH_PENCIL = 0
    const val BRUSH_PEN = 1
    const val BRUSH_BRUSH = 2
    const val BRUSH_ERASER = 3

    // Constantes v2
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

    const val IMPORT_NORMAL = 0
    const val IMPORT_EXTRACT_LINE = 1

    const val TRIM_RUNNING_LOW = 1
    const val TRIM_RUNNING_CRITICAL = 2

    // Sélection (es_selection_lasso : mode)
    const val SELECTION_REPLACE = 0
    const val SELECTION_ADD = 1
    const val SELECTION_SUBTRACT = 2

    /** Échelles admises par es_transform_update : de 1/256 à 256. */
    const val TRANSFORM_MIN_SCALE = 1f / 256f
    const val TRANSFORM_MAX_SCALE = 256f

    const val SAMPLE_FLOAT_STRIDE = 6
    const val MEM_STATS_COUNT = 8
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

/** Calque tel que le moteur le décrit (index 0 = calque du bas). */
data class EngineLayer(
    val id: Int,
    val name: String,
    val opacity: Float,
    val blendMode: Int,
    val visible: Boolean,
    val alphaLock: Boolean,
    val clip: Boolean,
)

/**
 * Enveloppe JNI du moteur C++ Esquisse.
 * Toutes les méthodes (hors [memStatsGet]) doivent être appelées sur le thread GL, ou, pour un moteur
 * [headless] (rendu CPU jamais initialisé, lecture des tuiles seule), sur un unique thread de travail.
 */
class EsquisseEngine(
    budgetBytes: Long,
    val canvasWidth: Int,
    val canvasHeight: Int,
    dpPerPx: Float,
    headless: Boolean = false,
) {
    @Volatile
    private var handle: Long = 0L

    @Volatile
    private var glThread: Thread? = null

    private val lifecycleLock = Any()

    init {
        handle = if (headless) {
            nativeCreateHeadless(budgetBytes, canvasWidth, canvasHeight, dpPerPx)
        } else {
            nativeCreate(budgetBytes, canvasWidth, canvasHeight, dpPerPx)
        }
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

    /** Masque [EsquisseConstants.HISTORY_CAN_UNDO] / [EsquisseConstants.HISTORY_CAN_REDO], négatif si erreur. */
    fun historyState(): Int {
        assertGlThread()
        val h = handle
        return if (h != 0L) nativeHistoryState(h) else EsquisseConstants.ES_ERR_STATE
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

    // ---- API v2 ----

    private inline fun callInt(block: (Long) -> Int): Int {
        assertGlThread()
        val h = handle
        return if (h != 0L) block(h) else EsquisseConstants.ES_ERR_STATE
    }

    // Tampons réutilisés (thread du moteur uniquement) : aucune allocation par appel de la pipette ou des miniatures.
    private val layerInts = IntArray(5)
    private val layerFloat = FloatArray(1)
    private val dims = IntArray(2)

    fun layerCount(): Int = callInt { nativeLayerCount(it) }

    fun layerGet(index: Int): EngineLayer? {
        assertGlThread()
        val h = handle
        if (h == 0L) return null
        val name = nativeLayerGet(h, index, layerInts, layerFloat) ?: return null
        return EngineLayer(
            id = layerInts[0],
            name = name,
            opacity = layerFloat[0],
            blendMode = layerInts[1],
            visible = layerInts[2] != 0,
            alphaLock = layerInts[3] != 0,
            clip = layerInts[4] != 0,
        )
    }

    /** Liste complète, du calque du bas au calque du haut. */
    fun layers(): List<EngineLayer> {
        val n = layerCount()
        if (n <= 0) return emptyList()
        return (0 until n).mapNotNull { layerGet(it) }
    }

    fun layerMove(id: Int, newIndex: Int): Int = callInt { nativeLayerMove(it, id, newIndex) }

    fun layerSetName(id: Int, name: String): Int = callInt { nativeLayerSetName(it, id, name) }

    /** Miniature RGBA8 du calque dans [out] ; renvoie (largeur, hauteur) ou null en cas d'erreur. */
    fun layerThumbnail(id: Int, maxSide: Int, out: ByteArray): Pair<Int, Int>? {
        val rc = callInt { nativeLayerThumbnail(it, id, maxSide, out, dims) }
        return if (rc == EsquisseConstants.ES_OK) dims[0] to dims[1] else null
    }

    fun setSymmetry(mode: Int, cx: Float, cy: Float, radialCount: Int): Int =
        callInt { nativeSetSymmetry(it, mode, cx, cy, radialCount) }

    fun setInputOptions(stringPullDp: Float, quickShape: Boolean): Int =
        callInt { nativeSetInputOptions(it, stringPullDp, if (quickShape) 1 else 0) }

    /**
     * Mode ombrage : au doigt, inclinaison virtuelle [tiltRad] (radians, 0 < tiltRad <= pi/2) et azimut simulé le long du
     * trait ; les brosses sensibles à l'inclinaison couchent alors la mine.
     */
    fun setShading(on: Boolean, tiltRad: Float): Int =
        callInt { nativeSetShading(it, if (on) 1 else 0, tiltRad) }

    /** Lissage des tremblements : un seul curseur [0, 1] (filtre, suppression des tremblements, corde tirée). */
    fun setStabilization(amount: Float): Int = callInt { nativeSetStabilization(it, amount) }

    /**
     * Budgets du travail de fond (évolution 17, phase 1). À appeler avant [glInit] : ES_ERR_STATE sinon.
     * Les bornes sont ramenées dans l'intervalle par le moteur.
     */
    fun setPerfProfile(p: PerfProfile): Int = callInt {
        nativeSetPerfProfile(
            it, p.pboRing, p.readbackPerFrame, p.readbackHighWater, p.undoRamBytes, p.workerBuffers, p.gpuUndoTiles,
        )
    }

    /** Second doigt posé pendant le maintien d'une forme QuickShape : contraint la forme (15°, cercle, carré, équilatéral). */
    fun strokeConstrain(constrained: Boolean): Int = callInt { nativeStrokeConstrain(it, if (constrained) 1 else 0) }

    /** 0 = aucune forme QuickShape active, 1 = forme reconnue (le retour haptique ne part que dans ce cas). */
    fun strokeShapeState(): Int = callInt { nativeStrokeShapeState(it) }

    fun setPresentOptions(
        paperArgb: Int,
        paperGrain: Float,
        grayscale: Boolean,
        grid: Int,
        gridSpacing: Float,
        gridColorArgb: Int,
    ): Int = callInt {
        nativeSetPresentOptions(it, paperArgb, paperGrain, if (grayscale) 1 else 0, grid, gridSpacing, gridColorArgb)
    }

    /** Couleur affichée en un point de toile (0xAARRGGBB, entre 0 et 2^32-1), ou un code d'erreur négatif. */
    fun pickColor(cx: Float, cy: Float): Long {
        assertGlThread()
        val h = handle
        return if (h != 0L) nativePickColor(h, cx, cy) else EsquisseConstants.ES_ERR_STATE.toLong()
    }

    fun readCompositePatch(x: Int, y: Int, w: Int, h: Int, out: ByteArray): Int =
        callInt { nativeReadCompositePatch(it, x, y, w, h, out) }

    fun fill(cx: Float, cy: Float, argb: Int, tolerance: Float, gapPx: Int, referenceAll: Boolean): Int =
        callInt { nativeFill(it, cx, cy, argb, tolerance, gapPx, if (referenceAll) 1 else 0) }

    /** [rgba] : tampon direct RGBA8 non prémultiplié (w × h × 4 octets). Renvoie l'id du calque ou une erreur. */
    fun importImage(rgba: java.nio.ByteBuffer, w: Int, h: Int, mode: Int): Int =
        callInt { nativeImportImage(it, rgba, w, h, mode) }

    // ---- API v3 : sélection et transformation (coordonnées en pixels de toile) ----

    /** [xy] : x0, y0, x1, y1... ; [mode] : [EsquisseConstants.SELECTION_REPLACE], `_ADD` ou `_SUBTRACT`. */
    fun selectionLasso(xy: FloatArray, nPoints: Int, mode: Int): Int =
        callInt { nativeSelectionLasso(it, xy, nPoints, mode) }

    fun selectionAll(): Int = callInt { nativeSelectionAll(it) }
    fun selectionInvert(): Int = callInt { nativeSelectionInvert(it) }
    fun selectionClear(): Int = callInt { nativeSelectionClear(it) }

    /** Remplit [out] (x, y, largeur, hauteur) et renvoie true si la sélection est non vide. */
    fun selectionBounds(out: FloatArray): Boolean {
        require(out.size >= 4)
        return callInt { nativeSelectionBounds(it, out) } == 1
    }

    fun selectionErase(): Int = callInt { nativeSelectionErase(it) }

    /** Renvoie l'id du nouveau calque (non activé) ou un code d'erreur négatif. */
    fun selectionToNewLayer(cut: Boolean): Int = callInt { nativeSelectionToNewLayer(it, if (cut) 1 else 0) }

    fun transformBegin(): Int = callInt { nativeTransformBegin(it) }

    /** [m] = {a, b, c, d, tx, ty}, relative à l'état de [transformBegin]. */
    fun transformUpdate(m: FloatArray): Int {
        require(m.size >= 6)
        return callInt { nativeTransformUpdate(it, m) }
    }

    fun transformCommit(): Int = callInt { nativeTransformCommit(it) }
    fun transformCancel(): Int = callInt { nativeTransformCancel(it) }
    fun transformActive(): Boolean = callInt { nativeTransformActive(it) } == 1

    fun exportOra(path: String): Int = callInt { nativeExportOra(it, path) }
    fun exportPng(path: String, withPaper: Boolean): Int =
        callInt { nativeExportPng(it, path, if (withPaper) 1 else 0) }
    fun exportJpg(path: String, quality: Int): Int = callInt { nativeExportJpg(it, path, quality) }

    fun exportBand(scale: Float, y0: Int, rows: Int, out: ByteArray): Int =
        callInt { nativeExportBand(it, scale, y0, rows, out, out.size) }

    fun renderThumbnail(maxSide: Int, out: ByteArray): Pair<Int, Int>? {
        val rc = callInt { nativeRenderThumbnail(it, maxSide, out, dims) }
        return if (rc == EsquisseConstants.ES_OK) dims[0] to dims[1] else null
    }

    fun historyCount(): Int = callInt { nativeHistoryCount(it) }
    fun historyFork(step: Int, destDir: String): Int = callInt { nativeHistoryFork(it, step, destDir) }

    fun historyPreview(step: Int, maxSide: Int, out: ByteArray): Pair<Int, Int>? {
        val rc = callInt { nativeHistoryPreview(it, step, maxSide, out, dims) }
        return if (rc == EsquisseConstants.ES_OK) dims[0] to dims[1] else null
    }

    /** Libère le moteur d'aperçu persistant de la frise (à appeler quand elle se ferme). */
    fun historyPreviewEnd() {
        assertGlThread()
        val h = handle
        if (h != 0L) nativeHistoryPreviewEnd(h)
    }

    fun timelapseOpen(maxSide: Int, strokesPerFrame: Int): Int =
        callInt { nativeTimelapseOpen(it, maxSide, strokesPerFrame) }

    /** 1 = image copiée dans [out], 0 = fin, négatif = erreur. */
    fun timelapseNext(out: ByteArray): Int = callInt { nativeTimelapseNext(it, out, dims) }

    fun timelapseClose() {
        assertGlThread()
        val h = handle
        if (h != 0L) nativeTimelapseClose(h)
    }

    /** Travail de fond par tranches : 1 s'il en reste, 0 sinon. */
    fun idle(budgetUs: Int): Int {
        assertGlThread()
        val h = handle
        return if (h != 0L) nativeIdle(h, budgetUs) else 0
    }

    /** Dimensions de la dernière image renvoyée par [layerThumbnail], [renderThumbnail], [historyPreview] ou [timelapseNext]. */
    val lastWidth: Int get() = dims[0]
    val lastHeight: Int get() = dims[1]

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
    private external fun nativeHistoryState(handle: Long): Int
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

    private external fun nativeCreateHeadless(
        budgetBytes: Long,
        canvasW: Int,
        canvasH: Int,
        dpPerPx: Float,
    ): Long

    private external fun nativeLayerCount(handle: Long): Int
    private external fun nativeLayerGet(handle: Long, index: Int, ints: IntArray, floats: FloatArray): String?
    private external fun nativeLayerMove(handle: Long, id: Int, newIndex: Int): Int
    private external fun nativeLayerSetName(handle: Long, id: Int, name: String): Int
    private external fun nativeLayerThumbnail(
        handle: Long,
        id: Int,
        maxSide: Int,
        out: ByteArray,
        dims: IntArray,
    ): Int

    private external fun nativeSetSymmetry(handle: Long, mode: Int, cx: Float, cy: Float, count: Int): Int
    private external fun nativeSetInputOptions(handle: Long, pullDp: Float, quickShape: Int): Int
    private external fun nativeSetShading(handle: Long, on: Int, tiltRad: Float): Int
    private external fun nativeSetStabilization(handle: Long, amount: Float): Int
    private external fun nativeSetPerfProfile(
        handle: Long, pboRing: Int, readbackPerFrame: Int, readbackHighWater: Int, undoRamBytes: Int,
        workerBuffers: Int, gpuUndoTiles: Int,
    ): Int
    private external fun nativeStrokeConstrain(handle: Long, constrained: Int): Int
    private external fun nativeStrokeShapeState(handle: Long): Int
    private external fun nativeSetPresentOptions(
        handle: Long,
        paper: Int,
        grain: Float,
        grayscale: Int,
        grid: Int,
        spacing: Float,
        gridColor: Int,
    ): Int

    private external fun nativePickColor(handle: Long, cx: Float, cy: Float): Long
    private external fun nativeReadCompositePatch(handle: Long, x: Int, y: Int, w: Int, h: Int, out: ByteArray): Int
    private external fun nativeFill(
        handle: Long,
        cx: Float,
        cy: Float,
        argb: Int,
        tolerance: Float,
        gapPx: Int,
        referenceAll: Int,
    ): Int

    private external fun nativeImportImage(
        handle: Long,
        rgba: java.nio.ByteBuffer,
        w: Int,
        h: Int,
        mode: Int,
    ): Int

    private external fun nativeExportOra(handle: Long, path: String): Int
    private external fun nativeExportPng(handle: Long, path: String, withPaper: Int): Int
    private external fun nativeExportJpg(handle: Long, path: String, quality: Int): Int
    private external fun nativeExportBand(
        handle: Long,
        scale: Float,
        y0: Int,
        rows: Int,
        out: ByteArray,
        outSize: Int,
    ): Int

    private external fun nativeRenderThumbnail(handle: Long, maxSide: Int, out: ByteArray, dims: IntArray): Int
    private external fun nativeHistoryCount(handle: Long): Int
    private external fun nativeHistoryFork(handle: Long, step: Int, destDir: String): Int
    private external fun nativeHistoryPreview(
        handle: Long,
        step: Int,
        maxSide: Int,
        out: ByteArray,
        dims: IntArray,
    ): Int

    private external fun nativeSelectionLasso(handle: Long, xy: FloatArray, n: Int, mode: Int): Int
    private external fun nativeSelectionAll(handle: Long): Int
    private external fun nativeSelectionInvert(handle: Long): Int
    private external fun nativeSelectionClear(handle: Long): Int
    private external fun nativeSelectionBounds(handle: Long, out: FloatArray): Int
    private external fun nativeSelectionErase(handle: Long): Int
    private external fun nativeSelectionToNewLayer(handle: Long, cut: Int): Int
    private external fun nativeTransformBegin(handle: Long): Int
    private external fun nativeTransformUpdate(handle: Long, m: FloatArray): Int
    private external fun nativeTransformCommit(handle: Long): Int
    private external fun nativeTransformCancel(handle: Long): Int
    private external fun nativeTransformActive(handle: Long): Int
    private external fun nativeTimelapseOpen(handle: Long, maxSide: Int, strokesPerFrame: Int): Int
    private external fun nativeTimelapseNext(handle: Long, out: ByteArray, dims: IntArray): Int
    private external fun nativeTimelapseClose(handle: Long)
    private external fun nativeHistoryPreviewEnd(handle: Long)
    private external fun nativeIdle(handle: Long, budgetUs: Int): Int

    companion object {
        init {
            System.loadLibrary("esquisse")
        }
    }
}

/** Fonctions du moteur qui n'ont pas besoin d'un document ouvert. */
object EsquisseFiles {
    init {
        System.loadLibrary("esquisse")
    }

    /**
     * Crée un nouveau document dans [destDir] à partir d'un `.ora` ou d'un `.psd`.
     * Renvoie le code du moteur ; [warnings] reçoit les avertissements (séparés par des sauts de ligne).
     */
    fun importDocument(srcPath: String, destDir: String, canvasMaxSide: Int, warnings: StringBuilder): Int {
        val buf = ByteArray(2048)
        val rc = nativeImportDocument(srcPath, destDir, canvasMaxSide, buf)
        val end = buf.indexOf(0).let { if (it < 0) buf.size else it }
        warnings.append(String(buf, 0, end, Charsets.UTF_8))
        return rc
    }

    /** Dimensions (largeur, hauteur) de la toile d'un document existant, ou null. */
    fun readDocSize(docDir: String): Pair<Int, Int>? {
        val dims = IntArray(2)
        return if (nativeReadDocSize(docDir, dims) == EsquisseConstants.ES_OK) dims[0] to dims[1] else null
    }

    /**
     * Conversion RGBA8 -> YUV 4:2:0 en C++ dans des plans à tampons directs (mêmes formules que
     * `RgbaToYuvConverter`). Renvoie `false` si les plans ne conviennent pas : l'appelant utilise Kotlin.
     */
    fun rgbaToYuv420(
        rgba: ByteArray, srcW: Int, srcH: Int, dstW: Int, dstH: Int,
        yBuf: java.nio.ByteBuffer, yOff: Int, yRow: Int, yPix: Int,
        uBuf: java.nio.ByteBuffer, uOff: Int, uRow: Int, uPix: Int,
        vBuf: java.nio.ByteBuffer, vOff: Int, vRow: Int, vPix: Int,
    ): Boolean {
        if (!yBuf.isDirect || !uBuf.isDirect || !vBuf.isDirect) return false
        return nativeRgbaToYuv420(
            rgba, srcW, srcH, dstW, dstH,
            yBuf, yOff, yRow, yPix, uBuf, uOff, uRow, uPix, vBuf, vOff, vRow, vPix,
        ) == 1
    }

    @JvmStatic
    private external fun nativeRgbaToYuv420(
        rgba: ByteArray, srcW: Int, srcH: Int, dstW: Int, dstH: Int,
        yBuf: java.nio.ByteBuffer, yOff: Int, yRow: Int, yPix: Int,
        uBuf: java.nio.ByteBuffer, uOff: Int, uRow: Int, uPix: Int,
        vBuf: java.nio.ByteBuffer, vOff: Int, vRow: Int, vPix: Int,
    ): Int

    @JvmStatic
    private external fun nativeImportDocument(src: String, dest: String, maxSide: Int, warnings: ByteArray): Int

    @JvmStatic
    private external fun nativeReadDocSize(dir: String, dims: IntArray): Int
}
