package fr.pilmil.esquisse.ui

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.unit.dp
import fr.pilmil.esquisse.input.HoverCursorState

/**
 * Anneau de survol stylet isolé : [HoverCursorState.tick] n'est lu que dans la phase Draw afin
 * de ne jamais recomposer `SketchScreen` à chaque `ACTION_HOVER_MOVE`.
 */
@Composable
fun HoverCursorOverlay(
    state: HoverCursorState,
    brushRadiusPxProvider: () -> Float,
    zoomProvider: () -> Float,
    enabled: Boolean,
    modifier: Modifier = Modifier,
) {
    if (!enabled) return
    Canvas(modifier = modifier.fillMaxSize()) {
        // Lecture volontaire de l'état animé en phase Draw uniquement.
        if (state.tick < 0 || !state.visible) return@Canvas
        val center = Offset(state.screenX, state.screenY)
        val radius = HoverCursorState.computeHoverCursorRadiusPx(
            brushRadiusPx = brushRadiusPxProvider(),
            zoom = zoomProvider(),
            minPx = 4.dp.toPx(),
            maxPx = size.minDimension * 0.45f,
        )
        drawCircle(
            color = Color(0xB3000000),
            radius = radius,
            center = center,
            style = Stroke(width = 1.5.dp.toPx()),
        )
        val innerColor = if (state.isEraser) EsquisseColors.StudioAccent else Color(0xE6FFFFFF)
        drawCircle(
            color = innerColor,
            radius = (radius - 1.dp.toPx()).coerceAtLeast(1f),
            center = center,
            style = Stroke(width = 1.dp.toPx()),
        )
        if (radius < 8.dp.toPx()) {
            val cross = 5.dp.toPx()
            drawLine(Color(0xB3000000), Offset(center.x - cross, center.y), Offset(center.x + cross, center.y), 1.5.dp.toPx())
            drawLine(Color(0xB3000000), Offset(center.x, center.y - cross), Offset(center.x, center.y + cross), 1.5.dp.toPx())
            drawLine(innerColor, Offset(center.x - cross, center.y), Offset(center.x + cross, center.y), 0.8.dp.toPx())
            drawLine(innerColor, Offset(center.x, center.y - cross), Offset(center.x, center.y + cross), 0.8.dp.toPx())
        }
    }
}
