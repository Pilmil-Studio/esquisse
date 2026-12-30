package fr.pilmil.esquisse.ui

import androidx.compose.ui.geometry.Offset
import kotlin.math.PI
import kotlin.math.atan2
import kotlin.math.cos
import kotlin.math.hypot
import kotlin.math.max
import kotlin.math.sin

private const val PARALLEL_HALF_COUNT = 8
private const val SPEED_RAYS = 24
private const val PERSPECTIVE_RAYS = 16

/** Segments (coordonnées de toile) qui figurent les règles parallèles (type 3) ou les lignes de vitesse (type 4). */
internal fun ruledGuideLines(state: ShapeGuideState, canvasW: Int, canvasH: Int): List<Pair<Offset, Offset>> {
    val diag = hypot(canvasW.toFloat(), canvasH.toFloat())
    val center = Offset(state.cx, state.cy)
    return when (state.type) {
        3 -> {
            val rad = state.angleDeg * PI.toFloat() / 180f
            val along = Offset(cos(rad), sin(rad)) * diag
            val normal = Offset(-sin(rad), cos(rad)) * (diag / (PARALLEL_HALF_COUNT * 2))
            (-PARALLEL_HALF_COUNT..PARALLEL_HALF_COUNT).map { k ->
                val on = center + normal * k.toFloat()
                (on - along) to (on + along)
            }
        }
        4 -> {
            val len = perspectiveRayLength(state.cx, state.cy, canvasW, canvasH)
            List(SPEED_RAYS) { i ->
                val rad = 2f * PI.toFloat() * i / SPEED_RAYS
                center to center + Offset(cos(rad), sin(rad)) * len
            }
        }
        else -> emptyList()
    }
}

/** Assez long pour traverser la toile, même depuis un foyer lointain. */
internal fun perspectiveRayLength(vx: Float, vy: Float, canvasW: Int, canvasH: Int): Float {
    val diag = hypot(canvasW.toFloat(), canvasH.toFloat())
    return max(diag * 2f, hypot(vx - canvasW / 2f, vy - canvasH / 2f) + diag)
}

/**
 * Directions (radians) des rayons d'un point de fuite. Loin de la toile, seize rayons répartis sur le tour la
 * manqueraient : ils se resserrent alors sur l'angle sous lequel le point la voit.
 */
internal fun perspectiveRayAngles(vx: Float, vy: Float, canvasW: Int, canvasH: Int): List<Float> {
    val w = canvasW.toFloat()
    val h = canvasH.toFloat()
    if (vx in -w / 2f..w * 1.5f && vy in -h / 2f..h * 1.5f) {
        return List(PERSPECTIVE_RAYS) { 2f * PI.toFloat() * it / PERSPECTIVE_RAYS }
    }
    val toCenter = atan2(h / 2f - vy, w / 2f - vx)
    // Écart de chaque coin à la direction du centre, ramené dans ]-π, π].
    val spread = listOf(0f to 0f, w to 0f, 0f to h, w to h).map { (x, y) ->
        val d = atan2(y - vy, x - vx) - toCenter
        atan2(sin(d), cos(d))
    }
    val from = toCenter + spread.min()
    val step = (spread.max() - spread.min()) / (PERSPECTIVE_RAYS - 1)
    return List(PERSPECTIVE_RAYS) { from + step * it }
}
