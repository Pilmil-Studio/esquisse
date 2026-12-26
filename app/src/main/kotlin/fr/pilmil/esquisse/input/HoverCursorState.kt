package fr.pilmil.esquisse.input

import android.view.MotionEvent
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.setValue

/**
 * État léger du curseur de survol stylet (`ACTION_HOVER_*`), sans allocation par événement.
 * Seul [tick] est observé par la phase Draw de `HoverCursorOverlay` pour éviter toute recomposition.
 */
class HoverCursorState {
    var visible: Boolean = false
        private set
    var screenX: Float = 0f
        private set
    var screenY: Float = 0f
        private set
    var tiltRad: Float = 0f
        private set
    var orientationRad: Float = 0f
        private set
    var isEraser: Boolean = false
        private set

    var tick by mutableIntStateOf(0)
        private set

    fun update(
        x: Float,
        y: Float,
        toolType: Int,
        tilt: Float = 0f,
        orientation: Float = 0f,
    ) {
        if (!isHoverToolType(toolType) || !x.isFinite() || !y.isFinite()) {
            hide()
            return
        }
        visible = true
        screenX = x
        screenY = y
        tiltRad = if (tilt.isFinite()) tilt else 0f
        orientationRad = if (orientation.isFinite()) orientation else 0f
        isEraser = toolType == MotionEvent.TOOL_TYPE_ERASER
        tick++
    }

    fun hide() {
        if (!visible) return
        visible = false
        tick++
    }

    companion object {
        fun isHoverToolType(toolType: Int): Boolean =
            toolType == MotionEvent.TOOL_TYPE_STYLUS ||
                toolType == MotionEvent.TOOL_TYPE_ERASER ||
                toolType == MotionEvent.TOOL_TYPE_MOUSE

        fun computeHoverCursorRadiusPx(
            brushRadiusPx: Float,
            zoom: Float,
            minPx: Float = 4f,
            maxPx: Float = 260f,
        ): Float {
            if (!brushRadiusPx.isFinite() || !zoom.isFinite() || brushRadiusPx <= 0f || zoom <= 0f) {
                return minPx
            }
            return (brushRadiusPx * zoom).coerceIn(minPx, maxPx)
        }
    }
}
