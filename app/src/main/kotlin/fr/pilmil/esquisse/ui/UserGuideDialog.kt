package fr.pilmil.esquisse.ui

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.gestures.awaitEachGesture
import androidx.compose.foundation.gestures.awaitFirstDown
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.Close
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.Slider
import androidx.compose.material3.SliderDefaults
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateListOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Rect
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.StrokeJoin
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.compose.ui.window.Dialog
import androidx.compose.ui.window.DialogProperties
import fr.pilmil.esquisse.R
import kotlinx.coroutines.delay
import kotlin.math.abs
import kotlin.math.hypot
import kotlin.math.max
import kotlin.math.min

private enum class GuideTab(val titleRes: Int) {
    GESTURES(R.string.guide_tab_gestures),
    TRACING(R.string.guide_tab_tracing),
    BRUSHES(R.string.guide_tab_brushes),
    STUDIO(R.string.guide_tab_studio),
}

/**
 * Guide d'utilisation hors-ligne intégrant des mini-canvas interactifs pour tester
 * QuickShape, le décalquage par calque et le tracé sensible à la vitesse.
 */
@Composable
fun UserGuideDialog(
    onDismiss: () -> Unit,
) {
    var activeTab by remember { mutableStateOf(GuideTab.GESTURES) }

    Dialog(
        onDismissRequest = onDismiss,
        properties = DialogProperties(usePlatformDefaultWidth = false),
    ) {
        Surface(
            color = EsquisseColors.StudioFloatingBg,
            shape = RoundedCornerShape(20.dp),
            modifier = Modifier
                .fillMaxWidth(0.92f)
                .widthIn(max = 760.dp)
                .padding(vertical = 20.dp)
                .border(1.dp, EsquisseColors.StudioBorder, RoundedCornerShape(20.dp)),
        ) {
            Column(
                verticalArrangement = Arrangement.spacedBy(12.dp),
                modifier = Modifier.padding(18.dp),
            ) {
                Row(
                    verticalAlignment = Alignment.CenterVertically,
                    horizontalArrangement = Arrangement.SpaceBetween,
                    modifier = Modifier.fillMaxWidth(),
                ) {
                    Text(
                        text = stringResource(R.string.guide_title),
                        color = EsquisseColors.StudioPaperDefault,
                        fontSize = 18.sp,
                        fontWeight = FontWeight.SemiBold,
                    )
                    IconButton(onClick = onDismiss) {
                        Icon(
                            imageVector = Icons.Default.Close,
                            contentDescription = stringResource(R.string.guide_close),
                            tint = EsquisseColors.StudioMutedLight,
                        )
                    }
                }

                Row(
                    horizontalArrangement = Arrangement.spacedBy(6.dp),
                    modifier = Modifier.fillMaxWidth(),
                ) {
                    GuideTab.entries.forEach { tab ->
                        val selected = activeTab == tab
                        Box(
                            contentAlignment = Alignment.Center,
                            modifier = Modifier
                                .weight(1f)
                                .clip(RoundedCornerShape(12.dp))
                                .background(
                                    if (selected) EsquisseColors.StudioAccent else EsquisseColors.StudioFloatingElevated,
                                )
                                .border(
                                    1.dp,
                                    if (selected) EsquisseColors.StudioAccent else EsquisseColors.StudioBorder,
                                    RoundedCornerShape(12.dp),
                                )
                                .clickable { activeTab = tab }
                                .padding(horizontal = 8.dp, vertical = 10.dp),
                        ) {
                            Text(
                                text = stringResource(tab.titleRes),
                                color = if (selected) EsquisseColors.StationeryInk else EsquisseColors.StudioPaperDefault,
                                fontSize = 12.sp,
                                fontWeight = if (selected) FontWeight.SemiBold else FontWeight.Normal,
                                maxLines = 1,
                            )
                        }
                    }
                }

                HorizontalDivider(color = EsquisseColors.StudioBorder)

                Column(
                    verticalArrangement = Arrangement.spacedBy(12.dp),
                    modifier = Modifier
                        .weight(1f, fill = false)
                        .verticalScroll(rememberScrollState()),
                ) {
                    when (activeTab) {
                        GuideTab.GESTURES -> GesturesAndQuickShapeTab()
                        GuideTab.TRACING -> TracingAndLayersTab()
                        GuideTab.BRUSHES -> BrushesAndColorsTab()
                        GuideTab.STUDIO -> StudioAndExportsTab()
                    }
                }
            }
        }
    }
}

@Composable
private fun GesturesAndQuickShapeTab() {
    Text(
        text = stringResource(R.string.guide_gestures_intro),
        color = EsquisseColors.StudioAccent,
        fontSize = 13.sp,
        fontWeight = FontWeight.SemiBold,
    )
    Text(
        text = stringResource(R.string.guide_gestures_list),
        color = EsquisseColors.StudioPaperDefault,
        fontSize = 13.sp,
        lineHeight = 20.sp,
    )
    QuickShapeSandboxCanvas()
}

private sealed class GuideShape {
    data class Free(val pts: List<Offset>) : GuideShape()
    data class Line(val a: Offset, val b: Offset) : GuideShape()
    data class Oval(val rect: Rect) : GuideShape()
    data class BoxRect(val rect: Rect) : GuideShape()
}

@Composable
private fun QuickShapeSandboxCanvas() {
    val committed = remember { mutableStateListOf<GuideShape>() }
    var currentPts by remember { mutableStateOf<List<Offset>>(emptyList()) }
    var snappedShape by remember { mutableStateOf<GuideShape?>(null) }
    var statusRes by remember { mutableIntStateOf(R.string.guide_qs_none) }
    var isDrawing by remember { mutableStateOf(false) }
    var lastMoveSeq by remember { mutableIntStateOf(0) }

    // Détection QuickShape simplifiée sur le mini-canvas après 480 ms d'arrêt.
    LaunchedEffect(isDrawing, lastMoveSeq) {
        if (!isDrawing || snappedShape != null || currentPts.size < 4) return@LaunchedEffect
        delay(480L)
        if (!isDrawing || snappedShape != null) return@LaunchedEffect
        val recognized = recognizeMiniQuickShape(currentPts)
        if (recognized != null) {
            snappedShape = recognized
            statusRes = when (recognized) {
                is GuideShape.Line -> R.string.guide_qs_line
                is GuideShape.Oval -> R.string.guide_qs_circle
                is GuideShape.BoxRect -> R.string.guide_qs_rect
                is GuideShape.Free -> R.string.guide_qs_raw
            }
        } else {
            statusRes = R.string.guide_qs_raw
        }
    }

    Column(verticalArrangement = Arrangement.spacedBy(6.dp)) {
        Row(
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.SpaceBetween,
            modifier = Modifier.fillMaxWidth(),
        ) {
            Column(modifier = Modifier.weight(1f)) {
                Text(
                    text = stringResource(R.string.guide_qs_canvas_title),
                    color = EsquisseColors.StudioAccent,
                    fontSize = 13.sp,
                    fontWeight = FontWeight.SemiBold,
                )
                Text(
                    text = stringResource(R.string.guide_qs_canvas_hint),
                    color = EsquisseColors.StudioMutedLight,
                    fontSize = 11.sp,
                )
            }
            TextButton(onClick = {
                committed.clear()
                currentPts = emptyList()
                snappedShape = null
                statusRes = R.string.guide_qs_none
            }) {
                Text(stringResource(R.string.guide_clear_canvas), color = EsquisseColors.StudioAccent, fontSize = 12.sp)
            }
        }

        Box(
            modifier = Modifier
                .fillMaxWidth()
                .height(210.dp)
                .clip(RoundedCornerShape(14.dp))
                .background(Color(0xFFFAF7F2))
                .border(1.dp, EsquisseColors.StudioBorder, RoundedCornerShape(14.dp)),
        ) {
            Canvas(
                modifier = Modifier
                    .fillMaxSize()
                    .pointerInput(Unit) {
                        awaitEachGesture {
                            val down = awaitFirstDown(requireUnconsumed = false)
                            down.consume()
                            isDrawing = true
                            snappedShape = null
                            statusRes = R.string.guide_qs_none
                            val pts = mutableListOf(down.position)
                            currentPts = pts.toList()
                            var anchor = down.position
                            lastMoveSeq++

                            while (true) {
                                val event = awaitPointerEvent()
                                val change = event.changes.firstOrNull { it.id == down.id } ?: break
                                change.consume()
                                if (!change.pressed) break
                                val pos = change.position
                                if (snappedShape == null) {
                                    pts.add(pos)
                                    currentPts = pts.toList()
                                    if (hypot(pos.x - anchor.x, pos.y - anchor.y) > 8f) {
                                        anchor = pos
                                        lastMoveSeq++
                                    }
                                } else if (snappedShape is GuideShape.Line) {
                                    val line = snappedShape as GuideShape.Line
                                    snappedShape = line.copy(b = pos)
                                }
                            }
                            isDrawing = false
                            val finalShape = snappedShape ?: GuideShape.Free(currentPts)
                            if (currentPts.size >= 2) committed.add(finalShape)
                            currentPts = emptyList()
                            snappedShape = null
                        }
                    },
            ) {
                committed.forEach { drawGuideShape(it) }
                val active = snappedShape
                if (active != null) {
                    drawGuideShape(active, color = Color(0xFFB85D38))
                } else if (currentPts.size >= 2) {
                    drawGuideShape(GuideShape.Free(currentPts))
                }
            }

            Surface(
                color = EsquisseColors.StudioFloatingBg.copy(alpha = 0.88f),
                shape = RoundedCornerShape(10.dp),
                modifier = Modifier
                    .align(Alignment.BottomStart)
                    .padding(8.dp),
            ) {
                Text(
                    text = stringResource(statusRes),
                    color = EsquisseColors.StudioPaperDefault,
                    fontSize = 11.sp,
                    modifier = Modifier.padding(horizontal = 8.dp, vertical = 4.dp),
                )
            }
        }
    }
}

private fun androidx.compose.ui.graphics.drawscope.DrawScope.drawGuideShape(
    shape: GuideShape,
    color: Color = Color(0xFF1E6B7B),
) {
    val style = Stroke(width = 5f, cap = StrokeCap.Round, join = StrokeJoin.Round)
    when (shape) {
        is GuideShape.Free -> {
            if (shape.pts.size < 2) return
            val path = Path().apply {
                moveTo(shape.pts.first().x, shape.pts.first().y)
                for (i in 1 until shape.pts.size) {
                    lineTo(shape.pts[i].x, shape.pts[i].y)
                }
            }
            drawPath(path, color = color, style = style)
        }
        is GuideShape.Line -> drawLine(color, shape.a, shape.b, strokeWidth = 5f, cap = StrokeCap.Round)
        is GuideShape.Oval -> drawOval(color, topLeft = shape.rect.topLeft, size = shape.rect.size, style = style)
        is GuideShape.BoxRect -> drawRect(color, topLeft = shape.rect.topLeft, size = shape.rect.size, style = style)
    }
}

private fun recognizeMiniQuickShape(pts: List<Offset>): GuideShape? {
    if (pts.size < 4) return null
    var minX = Float.POSITIVE_INFINITY
    var maxX = Float.NEGATIVE_INFINITY
    var minY = Float.POSITIVE_INFINITY
    var maxY = Float.NEGATIVE_INFINITY
    var arcLen = 0f
    for (i in pts.indices) {
        val p = pts[i]
        minX = min(minX, p.x)
        maxX = max(maxX, p.x)
        minY = min(minY, p.y)
        maxY = max(maxY, p.y)
        if (i > 0) arcLen += hypot(p.x - pts[i - 1].x, p.y - pts[i - 1].y)
    }
    val w = maxX - minX
    val h = maxY - minY
    val diag = hypot(w, h)
    if (arcLen < 24f || diag < 16f) return null

    val a = pts.first()
    val b = pts.last()
    val startEnd = hypot(b.x - a.x, b.y - a.y)
    val closed = startEnd <= max(24f, 0.30f * diag) && arcLen >= 1.7f * diag

    if (!closed) {
        val len = hypot(b.x - a.x, b.y - a.y)
        if (len < 20f) return null
        val ux = (b.x - a.x) / len
        val uy = (b.y - a.y) / len
        var maxPerp = 0f
        for (p in pts) {
            val perp = abs((p.x - a.x) * (-uy) + (p.y - a.y) * ux)
            maxPerp = max(maxPerp, perp)
        }
        if (maxPerp <= max(9f, len * 0.08f)) {
            return GuideShape.Line(a, b)
        }
        return null
    }

    val rect = Rect(minX, minY, maxX, maxY)
    val cx = rect.center.x
    val cy = rect.center.y
    val rx = max(1f, w / 2f)
    val ry = max(1f, h / 2f)

    var ovalErr = 0f
    var boxErr = 0f
    for (p in pts) {
        val nx = (p.x - cx) / rx
        val ny = (p.y - cy) / ry
        ovalErr += abs(hypot(nx, ny) - 1f)
        val dxEdge = min(abs(p.x - minX), abs(p.x - maxX))
        val dyEdge = min(abs(p.y - minY), abs(p.y - maxY))
        boxErr += min(dxEdge, dyEdge) / max(1f, min(w, h))
    }
    ovalErr /= pts.size
    boxErr /= pts.size

    return when {
        boxErr < ovalErr && boxErr <= 0.14f -> GuideShape.BoxRect(rect)
        ovalErr <= 0.20f -> {
            val ratio = max(rx, ry) / min(rx, ry)
            if (ratio <= 1.15f) {
                val r = (rx + ry) * 0.5f
                GuideShape.Oval(Rect(cx - r, cy - r, cx + r, cy + r))
            } else {
                GuideShape.Oval(rect)
            }
        }
        else -> null
    }
}

@Composable
private fun TracingAndLayersTab() {
    var contoursOnly by remember { mutableStateOf(false) }
    var modelOpacity by remember { mutableFloatStateOf(0.45f) }
    val strokes = remember { mutableStateListOf<List<Offset>>() }
    var activePts by remember { mutableStateOf<List<Offset>>(emptyList()) }

    Text(
        text = stringResource(R.string.guide_tracing_title),
        color = EsquisseColors.StudioAccent,
        fontSize = 13.sp,
        fontWeight = FontWeight.SemiBold,
    )
    Text(
        text = stringResource(R.string.guide_tracing_steps),
        color = EsquisseColors.StudioPaperDefault,
        fontSize = 13.sp,
        lineHeight = 20.sp,
    )

    Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
        Row(
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.SpaceBetween,
            modifier = Modifier.fillMaxWidth(),
        ) {
            Text(
                text = stringResource(R.string.guide_tracing_canvas_title),
                color = EsquisseColors.StudioAccent,
                fontSize = 13.sp,
                fontWeight = FontWeight.SemiBold,
            )
            TextButton(onClick = {
                strokes.clear()
                activePts = emptyList()
            }) {
                Text(stringResource(R.string.guide_clear_canvas), color = EsquisseColors.StudioAccent, fontSize = 12.sp)
            }
        }

        Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            AtelierChip(stringResource(R.string.guide_tracing_mode_photo), !contoursOnly) { contoursOnly = false }
            AtelierChip(stringResource(R.string.guide_tracing_mode_contours), contoursOnly) { contoursOnly = true }
        }

        Row(
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(10.dp),
            modifier = Modifier.fillMaxWidth(),
        ) {
            Text(
                text = stringResource(R.string.guide_tracing_opacity, (modelOpacity * 100f).toInt()),
                color = EsquisseColors.StudioPaperDefault,
                fontSize = 12.sp,
            )
            Slider(
                value = modelOpacity,
                onValueChange = { modelOpacity = it },
                valueRange = 0.1f..1.0f,
                colors = SliderDefaults.colors(
                    thumbColor = EsquisseColors.StudioAccent,
                    activeTrackColor = EsquisseColors.StudioAccent,
                ),
                modifier = Modifier.weight(1f),
            )
        }

        Box(
            modifier = Modifier
                .fillMaxWidth()
                .height(200.dp)
                .clip(RoundedCornerShape(14.dp))
                .background(Color(0xFFFAF7F2))
                .border(1.dp, EsquisseColors.StudioBorder, RoundedCornerShape(14.dp)),
        ) {
            Canvas(
                modifier = Modifier
                    .fillMaxSize()
                    .pointerInput(Unit) {
                        awaitEachGesture {
                            val down = awaitFirstDown(requireUnconsumed = false)
                            down.consume()
                            val pts = mutableListOf(down.position)
                            activePts = pts.toList()
                            while (true) {
                                val event = awaitPointerEvent()
                                val change = event.changes.firstOrNull { it.id == down.id } ?: break
                                change.consume()
                                if (!change.pressed) break
                                pts.add(change.position)
                                activePts = pts.toList()
                            }
                            if (pts.size >= 2) strokes.add(pts.toList())
                            activePts = emptyList()
                        }
                    },
            ) {
                // Calque de fond : modèle géométrique (« Tel quel » rempli vs « Contours extraits »).
                val cx = size.width * 0.5f
                val cy = size.height * 0.55f
                val r = min(size.width, size.height) * 0.28f
                val alpha = modelOpacity

                if (!contoursOnly) {
                    drawCircle(Color(0xFF8FB8A8).copy(alpha = alpha), radius = r, center = Offset(cx - r * 0.4f, cy))
                    drawRect(
                        color = Color(0xFFD99B72).copy(alpha = alpha),
                        topLeft = Offset(cx + r * 0.1f, cy - r * 0.9f),
                        size = androidx.compose.ui.geometry.Size(r * 1.4f, r * 1.6f),
                    )
                }
                val contourStroke = Stroke(width = 3f)
                val contourColor = Color(0xFF2B2A28).copy(alpha = alpha)
                drawCircle(contourColor, radius = r, center = Offset(cx - r * 0.4f, cy), style = contourStroke)
                drawRect(
                    color = contourColor,
                    topLeft = Offset(cx + r * 0.1f, cy - r * 0.9f),
                    size = androidx.compose.ui.geometry.Size(r * 1.4f, r * 1.6f),
                    style = contourStroke,
                )

                // Calque supérieur : tracé de l'utilisateur par-dessus.
                strokes.forEach { drawGuideShape(GuideShape.Free(it), color = Color(0xFF1E6B7B)) }
                if (activePts.size >= 2) drawGuideShape(GuideShape.Free(activePts), color = Color(0xFF1E6B7B))
            }
        }
    }
}

private data class SpeedSegment(val a: Offset, val b: Offset, val width: Float)

@Composable
private fun BrushesAndColorsTab() {
    val segments = remember { mutableStateListOf<SpeedSegment>() }
    var baseSize by remember { mutableFloatStateOf(12f) }

    Text(
        text = stringResource(R.string.guide_brushes_title),
        color = EsquisseColors.StudioAccent,
        fontSize = 13.sp,
        fontWeight = FontWeight.SemiBold,
    )
    Text(
        text = stringResource(R.string.guide_brushes_body),
        color = EsquisseColors.StudioPaperDefault,
        fontSize = 13.sp,
        lineHeight = 20.sp,
    )

    Column(verticalArrangement = Arrangement.spacedBy(6.dp)) {
        Row(
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.SpaceBetween,
            modifier = Modifier.fillMaxWidth(),
        ) {
            Column(modifier = Modifier.weight(1f)) {
                Text(
                    text = stringResource(R.string.guide_brushes_canvas_title),
                    color = EsquisseColors.StudioAccent,
                    fontSize = 13.sp,
                    fontWeight = FontWeight.SemiBold,
                )
                Text(
                    text = stringResource(R.string.guide_brushes_canvas_hint),
                    color = EsquisseColors.StudioMutedLight,
                    fontSize = 11.sp,
                )
            }
            TextButton(onClick = { segments.clear() }) {
                Text(stringResource(R.string.guide_clear_canvas), color = EsquisseColors.StudioAccent, fontSize = 12.sp)
            }
        }

        Row(
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(10.dp),
            modifier = Modifier.fillMaxWidth(),
        ) {
            Text(
                text = stringResource(R.string.guide_brushes_size) + " (${baseSize.toInt()} px)",
                color = EsquisseColors.StudioPaperDefault,
                fontSize = 12.sp,
            )
            Slider(
                value = baseSize,
                onValueChange = { baseSize = it },
                valueRange = 4f..26f,
                colors = SliderDefaults.colors(
                    thumbColor = EsquisseColors.StudioAccent,
                    activeTrackColor = EsquisseColors.StudioAccent,
                ),
                modifier = Modifier.weight(1f),
            )
        }

        Box(
            modifier = Modifier
                .fillMaxWidth()
                .height(190.dp)
                .clip(RoundedCornerShape(14.dp))
                .background(Color(0xFFFAF7F2))
                .border(1.dp, EsquisseColors.StudioBorder, RoundedCornerShape(14.dp)),
        ) {
            Canvas(
                modifier = Modifier
                    .fillMaxSize()
                    .pointerInput(baseSize) {
                        awaitEachGesture {
                            val down = awaitFirstDown(requireUnconsumed = false)
                            down.consume()
                            var prevPos = down.position
                            var prevTime = down.uptimeMillis
                            while (true) {
                                val event = awaitPointerEvent()
                                val change = event.changes.firstOrNull { it.id == down.id } ?: break
                                change.consume()
                                if (!change.pressed) break
                                val pos = change.position
                                val dt = max(1L, change.uptimeMillis - prevTime).toFloat()
                                val dist = hypot(pos.x - prevPos.x, pos.y - prevPos.y)
                                val speed = dist / dt // px/ms
                                val pressureFactor = (1.15f - speed * 0.38f).coerceIn(0.28f, 1.15f)
                                segments.add(SpeedSegment(prevPos, pos, baseSize * pressureFactor))
                                prevPos = pos
                                prevTime = change.uptimeMillis
                            }
                        }
                    },
            ) {
                segments.forEach { seg ->
                    drawLine(
                        color = Color(0xFF2B2A28),
                        start = seg.a,
                        end = seg.b,
                        strokeWidth = seg.width,
                        cap = StrokeCap.Round,
                    )
                }
            }
        }
    }
}

@Composable
private fun StudioAndExportsTab() {
    Text(
        text = stringResource(R.string.guide_studio_title),
        color = EsquisseColors.StudioAccent,
        fontSize = 13.sp,
        fontWeight = FontWeight.SemiBold,
    )
    Text(
        text = stringResource(R.string.guide_studio_body),
        color = EsquisseColors.StudioPaperDefault,
        fontSize = 13.sp,
        lineHeight = 20.sp,
    )
    Spacer(modifier = Modifier.height(4.dp))
}
