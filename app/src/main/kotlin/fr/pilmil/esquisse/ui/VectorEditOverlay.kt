package fr.pilmil.esquisse.ui

import androidx.activity.compose.BackHandler
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.gestures.detectDragGestures
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.Add
import androidx.compose.material.icons.filled.Delete
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.StrokeJoin
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.selected
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.atelier.AtelierController
import fr.pilmil.esquisse.atelier.VectorEditState
import fr.pilmil.esquisse.engine.VectorPathData
import fr.pilmil.esquisse.input.ViewTransform
import kotlin.math.hypot
import kotlin.math.roundToInt

private sealed interface VectorDragTarget {
    data class Node(val index: Int) : VectorDragTarget
    data class InHandle(val index: Int) : VectorDragTarget
    data class OutHandle(val index: Int) : VectorDragTarget
    data object WholePath : VectorDragTarget
}

/**
 * Calque d'édition interactive des courbes Bézier d'un calque vectoriel (`ES_NODE_VECTOR`).
 * Composé uniquement pendant `controller.vectorEdit.active` ; aucune recomposition pendant un tracé normal.
 */
@Composable
fun VectorEditOverlay(
    controller: AtelierController,
    viewTransform: ViewTransform,
    mirror: Boolean,
    viewWidthPx: Float,
    activeColorArgb: Int,
    topPaddingDp: androidx.compose.ui.unit.Dp,
    onDone: () -> Unit,
    modifier: Modifier = Modifier,
) {
    val editState = controller.vectorEdit
    val path = editState.workingPath
    val density = LocalDensity.current
    val hitRadiusPx = with(density) { 26.dp.toPx() }
    val currentTransform by rememberUpdatedState(viewTransform)
    val currentMirror by rememberUpdatedState(mirror)
    val currentViewWidth by rememberUpdatedState(viewWidthPx)
    val currentPath by rememberUpdatedState(path)
    var localDraft by remember(editState.layerId, editState.pathIndex, editState.originalPath) {
        mutableStateOf<VectorPathData?>(null)
    }
    var dragTarget by remember { mutableStateOf<VectorDragTarget?>(null) }
    var lastCanvasPt by remember { mutableStateOf<Offset?>(null) }

    val displayed = localDraft ?: path

    fun toScreen(cx: Float, cy: Float): Offset {
        val s = currentTransform.canvasToScreen(cx, cy)
        val sx = if (currentMirror && currentViewWidth > 0f) currentViewWidth - s.x else s.x
        return Offset(sx, s.y)
    }

    fun toCanvas(sx: Float, sy: Float): Offset {
        val mx = if (currentMirror && currentViewWidth > 0f) currentViewWidth - sx else sx
        val c = currentTransform.screenToCanvas(mx, sy)
        return Offset(c.x, c.y)
    }

    BackHandler(enabled = true) { onDone() }

    Box(modifier = modifier.fillMaxSize()) {
        // Surface interactive : sélection par appui simple et glissement des nœuds/poignées/chemin.
        Canvas(
            modifier = Modifier
                .fillMaxSize()
                .pointerInput(editState.layerId) {
                    detectTapGestures { offset ->
                        val c = toCanvas(offset.x, offset.y)
                        val tolCanvas = (hitRadiusPx / currentTransform.zoom.coerceAtLeast(0.05f)).coerceAtLeast(8f)
                        localDraft = null
                        controller.selectVectorPathAt(c.x, c.y, tolCanvas)
                    }
                }
                .pointerInput(editState.layerId, editState.pathIndex, editState.originalPath) {
                    detectDragGestures(
                        onDragStart = { start ->
                            val p = localDraft ?: currentPath ?: return@detectDragGestures
                            var bestTarget: VectorDragTarget? = null
                            var bestDist = hitRadiusPx
                            p.nodes.forEachIndexed { idx, n ->
                                val inS = toScreen(n.inX, n.inY)
                                val outS = toScreen(n.outX, n.outY)
                                val anchorS = toScreen(n.x, n.y)
                                val dAnchor = hypot(start.x - anchorS.x, start.y - anchorS.y)
                                if (dAnchor < bestDist) {
                                    bestDist = dAnchor
                                    bestTarget = VectorDragTarget.Node(idx)
                                }
                                if (hypot(inS.x - anchorS.x, inS.y - anchorS.y) > 4f) {
                                    val dIn = hypot(start.x - inS.x, start.y - inS.y)
                                    if (dIn < bestDist) {
                                        bestDist = dIn
                                        bestTarget = VectorDragTarget.InHandle(idx)
                                    }
                                }
                                if (hypot(outS.x - anchorS.x, outS.y - anchorS.y) > 4f) {
                                    val dOut = hypot(start.x - outS.x, start.y - outS.y)
                                    if (dOut < bestDist) {
                                        bestDist = dOut
                                        bestTarget = VectorDragTarget.OutHandle(idx)
                                    }
                                }
                            }
                            dragTarget = bestTarget ?: VectorDragTarget.WholePath
                            lastCanvasPt = toCanvas(start.x, start.y)
                            localDraft = p
                        },
                        onDrag = { change, _ ->
                            val target = dragTarget ?: return@detectDragGestures
                            val base = localDraft ?: return@detectDragGestures
                            change.consume()
                            val c = toCanvas(change.position.x, change.position.y)
                            val prev = lastCanvasPt ?: c
                            localDraft = when (target) {
                                is VectorDragTarget.Node -> VectorEditState.moveNode(base, target.index, c.x, c.y)
                                is VectorDragTarget.InHandle -> VectorEditState.moveInHandle(base, target.index, c.x, c.y)
                                is VectorDragTarget.OutHandle -> VectorEditState.moveOutHandle(base, target.index, c.x, c.y)
                                VectorDragTarget.WholePath -> VectorEditState.translatePath(base, c.x - prev.x, c.y - prev.y)
                            }
                            lastCanvasPt = c
                        },
                        onDragEnd = {
                            val committed = localDraft
                            dragTarget = null
                            lastCanvasPt = null
                            if (committed != null && committed != editState.originalPath) {
                                controller.commitVectorPathUpdate(committed)
                            }
                            localDraft = null
                        },
                        onDragCancel = {
                            dragTarget = null
                            lastCanvasPt = null
                            localDraft = null
                        },
                    )
                },
        ) {
            val activePath = displayed ?: return@Canvas
            val nodes = activePath.nodes
            if (nodes.size >= 2) {
                val bezier = Path().apply {
                    val p0 = toScreen(nodes.first().x, nodes.first().y)
                    moveTo(p0.x, p0.y)
                    for (i in 0 until nodes.size - 1) {
                        val a = nodes[i]
                        val b = nodes[i + 1]
                        val c1 = toScreen(a.outX, a.outY)
                        val c2 = toScreen(b.inX, b.inY)
                        val end = toScreen(b.x, b.y)
                        cubicTo(c1.x, c1.y, c2.x, c2.y, end.x, end.y)
                    }
                    if (activePath.closed && nodes.size >= 3) {
                        val a = nodes.last()
                        val b = nodes.first()
                        val c1 = toScreen(a.outX, a.outY)
                        val c2 = toScreen(b.inX, b.inY)
                        val end = toScreen(b.x, b.y)
                        cubicTo(c1.x, c1.y, c2.x, c2.y, end.x, end.y)
                        close()
                    }
                }
                drawPath(
                    path = bezier,
                    color = Color(0xFF1E1E20),
                    style = Stroke(width = 4.dp.toPx(), cap = StrokeCap.Round, join = StrokeJoin.Round),
                )
                drawPath(
                    path = bezier,
                    color = EsquisseColors.StudioAccent,
                    style = Stroke(width = 2.dp.toPx(), cap = StrokeCap.Round, join = StrokeJoin.Round),
                )
            }
            nodes.forEach { n ->
                val anchor = toScreen(n.x, n.y)
                val hIn = toScreen(n.inX, n.inY)
                val hOut = toScreen(n.outX, n.outY)
                if (hypot(hIn.x - anchor.x, hIn.y - anchor.y) > 4f) {
                    drawLine(EsquisseColors.StudioAccent.copy(alpha = 0.7f), anchor, hIn, strokeWidth = 1.5.dp.toPx())
                    drawCircle(Color(0xFF1E1E20), radius = 6.dp.toPx(), center = hIn)
                    drawCircle(EsquisseColors.StudioPaperDefault, radius = 4.dp.toPx(), center = hIn)
                }
                if (hypot(hOut.x - anchor.x, hOut.y - anchor.y) > 4f) {
                    drawLine(EsquisseColors.StudioAccent.copy(alpha = 0.7f), anchor, hOut, strokeWidth = 1.5.dp.toPx())
                    drawCircle(Color(0xFF1E1E20), radius = 6.dp.toPx(), center = hOut)
                    drawCircle(EsquisseColors.StudioPaperDefault, radius = 4.dp.toPx(), center = hOut)
                }
                drawCircle(Color(0xFF1E1E20), radius = 8.dp.toPx(), center = anchor)
                drawCircle(EsquisseColors.StudioAccent, radius = 5.5.dp.toPx(), center = anchor)
            }
        }

        // Barre compacte d'actions vectorielles en haut de l'écran.
        val barShape = RoundedCornerShape(18.dp)
        Surface(
            color = EsquisseColors.StudioFloatingBg,
            shape = barShape,
            tonalElevation = 6.dp,
            modifier = Modifier
                .align(Alignment.TopCenter)
                .padding(top = topPaddingDp + 8.dp, start = 12.dp, end = 12.dp)
                .border(1.dp, EsquisseColors.StudioBorder, barShape),
        ) {
            Column(
                horizontalAlignment = Alignment.CenterHorizontally,
                modifier = Modifier.padding(horizontal = 10.dp, vertical = 6.dp),
            ) {
                if (displayed == null) {
                    Row(
                        verticalAlignment = Alignment.CenterVertically,
                        horizontalArrangement = Arrangement.spacedBy(8.dp),
                    ) {
                        Text(
                            stringResource(R.string.ux_vector_hint),
                            color = EsquisseColors.StudioPaperDefault,
                            fontSize = 12.sp,
                            modifier = Modifier.weight(1f, fill = false),
                        )
                        TextButton(onClick = onDone, modifier = Modifier.heightIn(min = 48.dp)) {
                            Text(
                                stringResource(R.string.ux_vector_done),
                                color = EsquisseColors.StudioAccent,
                                fontWeight = FontWeight.SemiBold,
                            )
                        }
                    }
                } else {
                    Row(
                        verticalAlignment = Alignment.CenterVertically,
                        horizontalArrangement = Arrangement.spacedBy(4.dp),
                        modifier = Modifier.horizontalScroll(rememberScrollState()),
                    ) {
                        val widthDownCd = stringResource(R.string.ux_vector_width_down)
                        val widthUpCd = stringResource(R.string.ux_vector_width_up)
                        val fillCd = stringResource(R.string.ux_vector_toggle_fill)
                        val deleteCd = stringResource(R.string.ux_vector_delete_path)
                        IconButton(
                            onClick = {
                                controller.commitVectorPathUpdate(
                                    VectorEditState.setStrokeWidth(displayed, (displayed.strokeWidth - 2f)),
                                )
                            },
                            modifier = Modifier.size(48.dp).semantics { contentDescription = widthDownCd },
                        ) {
                            Icon(Icons.Default.Remove, null, tint = EsquisseColors.StudioPaperDefault)
                        }
                        Text(
                            stringResource(R.string.ux_vector_width_fmt, displayed.strokeWidth.roundToInt()),
                            color = EsquisseColors.StudioPaperDefault,
                            fontSize = 12.sp,
                        )
                        IconButton(
                            onClick = {
                                controller.commitVectorPathUpdate(
                                    VectorEditState.setStrokeWidth(displayed, (displayed.strokeWidth + 2f)),
                                )
                            },
                            modifier = Modifier.size(48.dp).semantics { contentDescription = widthUpCd },
                        ) {
                            Icon(Icons.Default.Add, null, tint = EsquisseColors.StudioPaperDefault)
                        }
                        if (displayed.nodes.size >= VectorEditState.MIN_NODE_COUNT_CLOSED) {
                            AtelierChip(
                                stringResource(if (displayed.closed) R.string.ux_vector_open_path else R.string.ux_vector_close_path),
                                displayed.closed,
                            ) {
                                controller.commitVectorPathUpdate(VectorEditState.toggleClosed(displayed))
                            }
                            IconButton(
                                onClick = {
                                    controller.commitVectorPathUpdate(
                                        VectorEditState.toggleFill(displayed, activeColorArgb),
                                    )
                                },
                                modifier = Modifier.size(48.dp).semantics {
                                    contentDescription = fillCd
                                    selected = displayed.fillArgb != 0
                                },
                            ) {
                                Icon(
                                    Icons.Default.FormatColorFill,
                                    null,
                                    tint = if (displayed.fillArgb != 0) EsquisseColors.StudioAccent else EsquisseColors.StudioPaperDefault,
                                )
                            }
                        }
                        IconButton(
                            onClick = { controller.removeSelectedVectorPath() },
                            modifier = Modifier.size(48.dp).semantics { contentDescription = deleteCd },
                        ) {
                            Icon(Icons.Default.Delete, null, tint = EsquisseColors.StudioDanger)
                        }
                        TextButton(onClick = onDone, modifier = Modifier.heightIn(min = 48.dp)) {
                            Text(
                                stringResource(R.string.ux_vector_done),
                                color = EsquisseColors.StudioAccent,
                                fontWeight = FontWeight.SemiBold,
                            )
                        }
                    }
                }
            }
        }
    }
}
