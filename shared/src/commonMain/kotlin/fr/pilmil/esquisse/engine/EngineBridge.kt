package fr.pilmil.esquisse.engine

/**
 * Contrat commun du moteur C++17 Esquisse, implémenté par JNI sur Android
 * ([fr.pilmil.esquisse.engine.EsquisseEngine]) et par `cinterop` sur iOS
 * ([fr.pilmil.esquisse.engine.IosEngineBridge]).
 */
interface EngineBridge {
    val canvasWidth: Int
    val canvasHeight: Int

    fun docOpen(dir: String): Int
    fun docCheckpoint(): Int
    fun docClose(): Int

    fun layerAdd(index: Int): Int
    fun layerRemove(id: Int): Int
    fun layerSetActive(id: Int): Int
    fun layerSetProps(
        id: Int,
        opacity: Float,
        blendMode: Int,
        visible: Boolean,
        alphaLock: Boolean,
        clip: Boolean,
    ): Int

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
    ): Int

    fun strokeBeginCustom(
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
        overrides: BrushOverrides,
    ): Int

    fun strokeAdd(buffer: RawSampleBuffer): Int
    fun strokeCancel(): Int
    fun strokeEnd(): Int

    fun undo(): Int
    fun redo(): Int
    fun historyState(): Int

    fun renderFront(
        viewCanvasToScreen: FloatArray,
        predicted: RawSampleBuffer?,
        tipOut: FloatArray? = null,
    ): Boolean

    fun renderFull(viewCanvasToScreen: FloatArray)

    fun trim(level: Int)

    fun layerCount(): Int
    fun layerGet(index: Int): EngineLayer?
    fun layers(): List<EngineLayer>

    fun nodeCount(): Int
    fun nodeGet(index: Int): EngineNode?
    fun nodes(): List<EngineNode>

    fun setSymmetry(mode: Int, cx: Float, cy: Float, radialCount: Int): Int
    fun setInputOptions(stringPullDp: Float, quickShape: Boolean): Int
    fun setShading(on: Boolean, tiltRad: Float): Int
    fun setPresentOptions(
        paperArgb: Int,
        paperGrain: Float,
        grayscale: Boolean,
        grid: Int,
        gridSpacing: Float,
        gridColorArgb: Int,
        negative: Boolean = false,
    ): Int

    fun pickColor(cx: Float, cy: Float): Long
    fun fill(
        cx: Float,
        cy: Float,
        argb: Int,
        tolerance: Float,
        gapPx: Int,
        referenceAll: Boolean,
    ): Int

    fun destroy()
}
