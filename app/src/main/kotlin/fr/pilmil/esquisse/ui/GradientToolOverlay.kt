package fr.pilmil.esquisse.ui

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.border
import androidx.compose.foundation.gestures.detectDragGestures
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.navigationBarsPadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.layout.onSizeChanged
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.input.ViewTransform

/**
 * Outil dégradé : le doigt pose le départ et l'arrivée, l'aperçu suit, puis « Appliquer » rend les deux points en
 * pixels de toile. [type] : 0 = linéaire, sinon radial ; [endColor] transparente = fondu vers rien.
 */
@Composable
fun GradientToolOverlay(
    type: Int,
    startColor: Int,
    endColor: Int,
    transform: ViewTransform,
    mirror: Boolean,
    bottomInset: Dp,
    onCancel: () -> Unit,
    onApply: (x0: Float, y0: Float, x1: Float, y1: Float, endColor: Int) -> Unit,
) {
    var dragStart by remember(type) { mutableStateOf<Offset?>(null) }
    var dragEnd by remember(type) { mutableStateOf<Offset?>(null) }
    var activeHandle by remember { mutableIntStateOf(-1) }
    var boxWidth by remember { mutableIntStateOf(0) }
    Box(
        modifier = Modifier
            .fillMaxSize()
            .onSizeChanged { boxWidth = it.width }
            .pointerInput(type, startColor, endColor, mirror) {
                detectDragGestures(
                    onDragStart = { pos ->
                        val s = dragStart
                        val e = dragEnd
                        if (s != null && e != null) {
                            val hitR = 40.dp.toPx()
                            activeHandle = when {
                                (pos - s).getDistance() <= hitR -> 0
                                (pos - e).getDistance() <= hitR -> 1
                                else -> 2
                            }
                        } else {
                            activeHandle = 2
                        }
                        if (activeHandle == 2) {
                            dragStart = pos
                            dragEnd = pos
                        }
                    },
                    onDrag = { change, _ ->
                        change.consume()
                        when (activeHandle) {
                            0 -> dragStart = change.position
                            else -> dragEnd = change.position
                        }
                    },
                    onDragEnd = { activeHandle = -1 },
                    onDragCancel = { activeHandle = -1 },
                )
            },
    ) {
        val s = dragStart
        val e = dragEnd
        if (s != null && e != null) {
            Canvas(Modifier.fillMaxSize()) {
                val previewColors = listOf(
                    Color(startColor).copy(alpha = 0.45f),
                    Color(endColor).copy(alpha = if (endColor ushr 24 != 0) 0.45f else 0f),
                )
                val dist = (e - s).getDistance().coerceAtLeast(1f)
                val brush = if (type == 0) {
                    Brush.linearGradient(previewColors, start = s, end = e)
                } else {
                    Brush.radialGradient(previewColors, center = s, radius = dist)
                }
                drawRect(brush = brush)
                drawLine(Color(0xCCFFD580), s, e, strokeWidth = 2.dp.toPx())
                drawCircle(Color(startColor), radius = 10.dp.toPx(), center = s)
                drawCircle(Color.White, radius = 10.dp.toPx(), center = s, style = Stroke(2.dp.toPx()))
                drawCircle(Color(endColor), radius = 10.dp.toPx(), center = e)
                drawCircle(Color(0xCCFFD580), radius = 10.dp.toPx(), center = e, style = Stroke(2.dp.toPx()))
            }
        }
        Surface(
            color = EsquisseColors.StudioFloatingBg,
            shape = RoundedCornerShape(16.dp),
            modifier = Modifier
                .align(Alignment.BottomCenter)
                .navigationBarsPadding()
                .padding(start = 12.dp, end = 12.dp, bottom = 16.dp + bottomInset)
                .border(1.dp, EsquisseColors.StudioBorder, RoundedCornerShape(16.dp)),
        ) {
            Row(
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.spacedBy(8.dp),
                modifier = Modifier.padding(horizontal = 12.dp, vertical = 6.dp),
            ) {
                Text(
                    stringResource(R.string.gradient_hint),
                    color = EsquisseColors.StudioMutedLight,
                    fontSize = 12.sp,
                )
                TextButton(onClick = onCancel) {
                    Text(stringResource(R.string.action_cancel), color = EsquisseColors.StudioMutedLight)
                }
                TextButton(
                    enabled = s != null && e != null && (e - s).getDistance() > 2f,
                    onClick = {
                        if (s != null && e != null) {
                            val sx0 = if (mirror) boxWidth - s.x else s.x
                            val sx1 = if (mirror) boxWidth - e.x else e.x
                            val c0 = transform.screenToCanvas(sx0, s.y)
                            val c1 = transform.screenToCanvas(sx1, e.y)
                            onApply(c0.x, c0.y, c1.x, c1.y, endColor)
                        }
                    },
                ) {
                    Text(stringResource(R.string.xf_apply), color = EsquisseColors.StudioAccent)
                }
            }
        }
    }
}
