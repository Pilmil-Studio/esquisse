package fr.pilmil.esquisse.engine

/** Partie du moteur utile à la sélection : [EsquisseEngine] l'implémente, les tests la simulent sans JNI. */
interface SelectionEngine {
    val canvasWidth: Int
    val canvasHeight: Int

    fun selectionLasso(xy: FloatArray, nPoints: Int, mode: Int): Int

    fun selectionMagicWand(
        cx: Float,
        cy: Float,
        tolerance: Float,
        gapPx: Int,
        referenceAll: Boolean,
        mode: Int,
    ): Int

    fun selectionFromLayerAlpha(layerId: Int, mode: Int): Int

    fun selectionFeather(radiusPx: Float): Int
    fun selectionExpand(deltaPx: Float): Int
    fun selectionAll(): Int
    fun selectionInvert(): Int
    fun selectionClear(): Int
    fun selectionBounds(out: FloatArray): Boolean
    fun selectionErase(): Int

    fun fillGradient(
        x0: Float,
        y0: Float,
        x1: Float,
        y1: Float,
        color0: Int,
        color1: Int,
        type: Int,
    ): Int
}
