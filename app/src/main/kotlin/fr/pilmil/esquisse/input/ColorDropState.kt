package fr.pilmil.esquisse.input

import kotlin.math.hypot

/** Étapes d'un geste de dépôt de couleur depuis la pastille (voir specs/evolutions/11-depot-couleur.md). */
enum class ColorDropPhase {
    IDLE,
    DRAGGING,
    LIVE_THRESHOLD,
    POST_DROP_ADJUST,
}

data class ColorDropUiState(
    val phase: ColorDropPhase = ColorDropPhase.IDLE,
    val colorArgb: Int = 0xFF000000.toInt(),
    val fingerX: Float = 0f,
    val fingerY: Float = 0f,
    val canvasX: Float = 0f,
    val canvasY: Float = 0f,
    val insideCanvas: Boolean = false,
    val tolerance: Float = DEFAULT_TOLERANCE,
) {
    val active: Boolean get() = phase != ColorDropPhase.IDLE

    companion object {
        const val MIN_TOLERANCE = 0.02f
        const val MAX_TOLERANCE = 0.95f
        const val DEFAULT_TOLERANCE = 0.15f
        const val HOLD_THRESHOLD_MS = 700L
        const val HOLD_STILL_RADIUS_DP = 12f
        const val RETICLE_OFFSET_DP = 56f
        const val THRESHOLD_DRAG_SPAN_DP = 240f
        const val LIVE_PREVIEW_THROTTLE_MS = 70L
        const val POST_DROP_AUTO_HIDE_MS = 4500L
    }
}

/** Calculs purs du dépôt de couleur (testables sur JVM). */
object ColorDropMath {
    fun isDragExceededSlop(dxPx: Float, dyPx: Float, slopPx: Float): Boolean =
        hypot(dxPx.toDouble(), dyPx.toDouble()) > slopPx.toDouble()

    /** Vrai si le doigt s'est écarté de l'ancre d'immobilité au-delà du rayon toléré. */
    fun shouldResetHoldAnchor(
        x: Float,
        y: Float,
        anchorX: Float,
        anchorY: Float,
        stillRadiusPx: Float,
    ): Boolean = isDragExceededSlop(x - anchorX, y - anchorY, stillRadiusPx)

    /**
     * Place le réticule au-dessus du doigt ([offsetPx]) pour éviter le masquage tactile, et bascule
     * en dessous près du bord supérieur. Borne les coordonnées dans la vue.
     */
    fun reticleOffset(
        fingerX: Float,
        fingerY: Float,
        offsetPx: Float,
        rootW: Float,
        rootH: Float,
    ): Pair<Float, Float> {
        val margin = (offsetPx * 0.4f).coerceAtLeast(16f)
        val rawY = if (fingerY - offsetPx < margin) fingerY + offsetPx else fingerY - offsetPx
        val maxX = if (rootW > 0f) (rootW - margin).coerceAtLeast(margin) else fingerX
        val maxY = if (rootH > 0f) (rootH - margin).coerceAtLeast(margin) else rawY
        val rx = fingerX.coerceIn(margin, maxX)
        val ry = rawY.coerceIn(margin, maxY)
        return rx to ry
    }

    fun toleranceFromHorizontalDrag(
        startTolerance: Float,
        dxPx: Float,
        dragSpanPx: Float,
    ): Float {
        if (!dragSpanPx.isFinite() || dragSpanPx <= 0f) {
            return startTolerance.coerceIn(ColorDropUiState.MIN_TOLERANCE, ColorDropUiState.MAX_TOLERANCE)
        }
        val delta = dxPx / dragSpanPx
        return (startTolerance + delta).coerceIn(ColorDropUiState.MIN_TOLERANCE, ColorDropUiState.MAX_TOLERANCE)
    }

    fun screenToCanvasMirrored(
        sx: Float,
        sy: Float,
        viewW: Float,
        mirror: Boolean,
        transform: ViewTransform,
    ): Pair<Float, Float> {
        val adjustedX = if (mirror && viewW > 0f) viewW - sx else sx
        val pt = transform.screenToCanvas(adjustedX, sy)
        return pt.x to pt.y
    }

    fun isInsideCanvas(cx: Float, cy: Float, canvasW: Int, canvasH: Int): Boolean =
        canvasW > 0 && canvasH > 0 && cx >= 0f && cy >= 0f && cx < canvasW && cy < canvasH
}
