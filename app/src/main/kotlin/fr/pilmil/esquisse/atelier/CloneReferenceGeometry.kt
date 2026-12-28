package fr.pilmil.esquisse.atelier

import kotlin.math.min
import kotlin.math.roundToInt

/** Place de l'image de référence dans le calque qui sert de source au clonage, en pixels de toile. */
data class CloneReferenceRect(val left: Int, val top: Int, val width: Int, val height: Int) {
    /** Point de la toile sous la fraction ([fx], [fy]) de l'image. */
    fun toCanvas(fx: Float, fy: Float): Pair<Float, Float> =
        (left + fx.coerceIn(0f, 1f) * width) to (top + fy.coerceIn(0f, 1f) * height)

    /** Fraction de l'image sous le point de toile ([x], [y]), bornée à l'image. */
    fun toFraction(x: Float, y: Float): Pair<Float, Float> =
        ((x - left) / width).coerceIn(0f, 1f) to ((y - top) / height).coerceIn(0f, 1f)

    companion object {
        /** Image entière, proportions gardées, centrée sur la toile. */
        fun fit(imageW: Int, imageH: Int, canvasW: Int, canvasH: Int): CloneReferenceRect {
            val scale = min(canvasW.toFloat() / imageW.coerceAtLeast(1), canvasH.toFloat() / imageH.coerceAtLeast(1))
            val w = (imageW * scale).roundToInt().coerceIn(1, canvasW)
            val h = (imageH * scale).roundToInt().coerceIn(1, canvasH)
            return CloneReferenceRect((canvasW - w) / 2, (canvasH - h) / 2, w, h)
        }
    }
}
