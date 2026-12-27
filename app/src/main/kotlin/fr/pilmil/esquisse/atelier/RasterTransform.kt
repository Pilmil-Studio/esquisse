package fr.pilmil.esquisse.atelier

import kotlin.math.PI
import kotlin.math.atan2
import kotlin.math.cos
import kotlin.math.hypot
import kotlin.math.sin

/**
 * Paramètres saisis d'une transformation de calque : rotation et échelle autour du centre de la toile, puis
 * déplacement. Matrice moteur [a, b, c, d, tx, ty].
 */
internal data class RasterTransform(val x: Float, val y: Float, val degrees: Float, val percent: Float) {
    fun toMatrix(width: Int, height: Int): FloatArray {
        val radians = degrees * PI / 180.0
        val a = (cos(radians) * percent / 100.0).toFloat()
        val b = (sin(radians) * percent / 100.0).toFloat()
        val cx = width / 2f
        val cy = height / 2f
        return floatArrayOf(a, b, 0f - b, a, x + cx - (a * cx - b * cy), y + cy - (b * cx + a * cy))
    }

    companion object {
        fun fromMatrix(m: FloatArray, width: Int, height: Int): RasterTransform {
            val cx = width / 2f
            val cy = height / 2f
            return RasterTransform(
                x = m[4] - cx + (m[0] * cx + m[2] * cy),
                y = m[5] - cy + (m[1] * cx + m[3] * cy),
                degrees = (atan2(m[1], m[0]) * 180.0 / PI).toFloat(),
                percent = hypot(m[0], m[1]) * 100f,
            )
        }
    }
}
