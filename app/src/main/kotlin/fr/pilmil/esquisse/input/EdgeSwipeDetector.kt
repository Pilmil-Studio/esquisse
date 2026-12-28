package fr.pilmil.esquisse.input

import fr.pilmil.esquisse.prefs.QuickGesture
import kotlin.math.abs

/** Réserve la pose d'un doigt près d'un bord actif avant qu'un trait puisse commencer. */
internal class EdgeSwipeDetector(
    dpToPx: Float,
    private val isEnabled: (QuickGesture) -> Boolean,
    private val onGesture: (QuickGesture) -> Unit,
) {
    private enum class Edge { LEFT, RIGHT, BOTTOM }

    private val band = BAND_DP * dpToPx
    private val threshold = 56f * dpToPx
    private var edge: Edge? = null
    private var gesture: QuickGesture? = null
    private var startX = 0f
    private var startY = 0f

    fun begin(x: Float, y: Float, width: Float, height: Float, leftHanded: Boolean): Boolean {
        cancel()
        val candidate = when {
            y >= height - band -> Edge.BOTTOM
            x <= band -> Edge.LEFT
            x >= width - band -> Edge.RIGHT
            else -> return false
        }
        val action = when {
            candidate == Edge.BOTTOM -> QuickGesture.SWIPE_FROM_BOTTOM
            (candidate == Edge.LEFT) == leftHanded -> QuickGesture.SWIPE_FROM_LAYERS_EDGE
            else -> QuickGesture.SWIPE_FROM_TOOLS_EDGE
        }
        if (!isEnabled(action)) return false
        edge = candidate
        gesture = action
        startX = x
        startY = y
        return true
    }

    fun move(x: Float, y: Float) {
        val from = edge ?: return
        val action = gesture ?: return
        val dx = x - startX
        val dy = y - startY
        val distance = when (from) {
            Edge.LEFT -> dx
            Edge.RIGHT -> -dx
            Edge.BOTTOM -> -dy
        }
        val perpendicular = if (from == Edge.BOTTOM) abs(dx) else abs(dy)
        if (distance < -band || perpendicular > threshold) {
            cancel()
        } else if (distance >= threshold && perpendicular < distance * 0.6f) {
            cancel()
            if (isEnabled(action)) onGesture(action)
        }
    }

    fun cancel() {
        edge = null
        gesture = null
    }

    companion object {
        const val BAND_DP = 24f
    }
}
