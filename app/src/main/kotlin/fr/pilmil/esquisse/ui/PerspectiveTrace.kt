package fr.pilmil.esquisse.ui

import androidx.activity.compose.BackHandler
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.gestures.awaitEachGesture
import androidx.compose.foundation.gestures.awaitFirstDown
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.MutableState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.hapticfeedback.HapticFeedbackType
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.layout.onSizeChanged
import androidx.compose.ui.platform.LocalHapticFeedback
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.LiveRegionMode
import androidx.compose.ui.semantics.liveRegion
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.IntSize
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.atelier.PerspectiveGuideState
import fr.pilmil.esquisse.innovations.GestureGuideInference
import fr.pilmil.esquisse.innovations.Point2D
import fr.pilmil.esquisse.input.ViewTransform

/** Point réglé par défaut : le premier encore libre, puis de nouveau le premier. */
internal fun defaultTraceSlot(vpCount: Int): Int = if (vpCount >= 3) 0 else vpCount.coerceAtLeast(0)

/**
 * Pose le point de fuite déduit des deux fuyantes (coordonnées de toile) ; null si elles sont presque parallèles.
 * L'intersection se calcule à l'écran : les longueurs sont alors celles du geste, quel que soit le zoom.
 */
internal fun withTracedPoint(
    state: PerspectiveGuideState,
    slot: Int,
    first: Pair<Offset, Offset>,
    second: Pair<Offset, Offset>,
    transform: ViewTransform,
): PerspectiveGuideState? {
    fun onScreen(line: Pair<Offset, Offset>): List<Point2D> = listOf(line.first, line.second).map {
        val p = transform.canvasToScreen(it.x, it.y)
        Point2D(p.x, p.y)
    }
    val point = GestureGuideInference.inferVanishingPoint(onScreen(first), onScreen(second))?.point ?: return null
    val canvas = transform.screenToCanvas(point.x, point.y)
    return state.withPoint(slot, canvas.x, canvas.y).copy(vpCount = maxOf(state.vpCount, slot + 1), snap = true)
}

/**
 * Mode « deux fuyantes » : surimpression hors document qui retient les glissers (rien n'est dessiné sur le calque)
 * et règle un point de fuite à leur intersection.
 */
@Composable
internal fun PerspectiveTraceOverlay(
    state: PerspectiveGuideState,
    onChange: (PerspectiveGuideState) -> Unit,
    popover: MutableState<ActivePopover>,
    transform: ViewTransform,
    mirror: Boolean,
) {
    var slot by remember { mutableIntStateOf(defaultTraceSlot(state.vpCount)) }
    var first by remember { mutableStateOf<Pair<Offset, Offset>?>(null) }
    var live by remember { mutableStateOf<Pair<Offset, Offset>?>(null) }
    var parallel by remember { mutableStateOf(false) }
    var boxSize by remember { mutableStateOf(IntSize.Zero) }
    val haptic = LocalHapticFeedback.current
    LaunchedEffect(Unit) { popover.value = ActivePopover.NONE }
    BackHandler { onChange(state.copy(tracing = false)) }

    fun toScreen(p: Offset): Offset {
        val s = transform.canvasToScreen(p.x, p.y)
        return Offset(if (mirror) boxSize.width - s.x else s.x, s.y)
    }
    fun toCanvas(p: Offset): Offset {
        val c = transform.screenToCanvas(if (mirror) boxSize.width - p.x else p.x, p.y)
        return Offset(c.x, c.y)
    }
    val finish = rememberUpdatedState { from: Offset, to: Offset ->
        val line = toCanvas(from) to toCanvas(to)
        val kept = first
        if (kept == null) {
            first = line
            parallel = false
            haptic.performHapticFeedback(HapticFeedbackType.TextHandleMove)
        } else {
            val next = withTracedPoint(state, slot, kept, line, transform)
            if (next == null) {
                parallel = true
            } else {
                haptic.performHapticFeedback(HapticFeedbackType.LongPress)
                onChange(next.copy(tracing = false))
            }
        }
    }

    Box(
        modifier = Modifier
            .fillMaxSize()
            .onSizeChanged { boxSize = it }
            .pointerInput(Unit) {
                val minLength = 48.dp.toPx()
                awaitEachGesture {
                    val down = awaitFirstDown()
                    down.consume()
                    var end = down.position
                    while (true) {
                        val change = awaitPointerEvent().changes.firstOrNull { it.id == down.id } ?: break
                        end = change.position
                        change.consume()
                        if (!change.pressed) break
                        live = down.position to end
                    }
                    live = null
                    if ((end - down.position).getDistance() >= minLength) finish.value(down.position, end)
                }
            },
    ) {
        Canvas(modifier = Modifier.fillMaxSize()) {
            val lines = listOfNotNull(first?.let { toScreen(it.first) to toScreen(it.second) }, live)
            lines.forEach { (a, b) ->
                drawLine(androidx.compose.ui.graphics.Color(0xAA000000), a, b, strokeWidth = 3.5.dp.toPx())
                drawLine(EsquisseColors.StudioAccent, a, b, strokeWidth = 2.dp.toPx())
            }
        }
        Surface(
            color = EsquisseColors.StudioFloatingBg,
            shape = RoundedCornerShape(4.dp),
            border = BorderStroke(1.dp, EsquisseColors.StudioBorder),
            tonalElevation = 0.dp,
            shadowElevation = 0.dp,
            modifier = Modifier.align(Alignment.TopCenter).padding(top = 80.dp, start = 16.dp, end = 16.dp),
        ) {
            Column(modifier = Modifier.widthIn(max = 360.dp).padding(12.dp)) {
                Text(
                    if (parallel) {
                        stringResource(R.string.persp_trace_parallel)
                    } else {
                        stringResource(R.string.persp_trace_hint, slot + 1, if (first == null) 1 else 2)
                    },
                    color = EsquisseColors.StudioPaperDefault,
                    fontSize = 13.sp,
                    modifier = Modifier.semantics { liveRegion = LiveRegionMode.Polite },
                )
                Row(horizontalArrangement = Arrangement.spacedBy(6.dp), verticalAlignment = Alignment.CenterVertically) {
                    for (i in 0..2) {
                        AtelierChoiceChip("${i + 1}", slot == i, corner = 4.dp) { slot = i }
                    }
                    TextButton(onClick = { onChange(state.copy(tracing = false)) }, shape = RoundedCornerShape(4.dp)) {
                        Text(stringResource(R.string.action_cancel), color = EsquisseColors.StudioPaperDefault)
                    }
                }
            }
        }
    }
}
