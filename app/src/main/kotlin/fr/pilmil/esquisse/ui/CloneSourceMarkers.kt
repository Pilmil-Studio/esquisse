package fr.pilmil.esquisse.ui

import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.hapticfeedback.HapticFeedbackType
import androidx.compose.ui.layout.onSizeChanged
import androidx.compose.ui.platform.LocalHapticFeedback
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.unit.IntSize
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.atelier.AtelierController
import fr.pilmil.esquisse.engine.CloneSourceMode
import fr.pilmil.esquisse.input.ViewTransform
import fr.pilmil.esquisse.reference.ReferenceGeometry
import fr.pilmil.esquisse.reference.ReferenceState

/** Repère déplaçable du point source du clonage, sur la toile. La source prise dans l'image a le sien dans sa fenêtre. */
@Composable
internal fun CloneSourceMarker(controller: AtelierController, transform: ViewTransform, mirror: Boolean) {
    val studio = controller.studio
    val referenceId = studio.cloneReference.layerId
    // La copie de la référence a disparu (annulation, suppression) : on ne clone pas un autre calque à sa place.
    var seen by remember(referenceId) { mutableStateOf(false) }
    val present = controller.nodes.any { it.id == referenceId }
    LaunchedEffect(referenceId, present) {
        if (present) {
            seen = true
        } else if (seen && studio.cloneLayerId == referenceId) {
            studio.clearCloneSource()
            studio.selectCloneLayer(CloneSourceMode.ACTIVE_LAYER)
        }
    }

    val view = controller.cloneView
    val mode = view.cloneSource ?: return
    val (x, y) = view.cloneSourcePoint ?: return
    if (mode.fromReference) return
    var box by remember { mutableStateOf(IntSize.Zero) }
    // Position pendant le geste, avant que le moteur ait accepté le nouveau point.
    var dragged by remember(x, y) { mutableStateOf<Offset?>(null) }
    val projected = transform.canvasToScreen(x, y)
    val at = dragged ?: Offset(if (mirror) box.width - projected.x else projected.x, projected.y)
    val haptic = LocalHapticFeedback.current
    Box(modifier = Modifier.fillMaxSize().onSizeChanged { box = it }) {
        if (box == IntSize.Zero) return@Box
        CanvasHandle(
            at = at,
            color = EsquisseColors.StudioAccent,
            description = stringResource(R.string.clone_source_marker),
            onDrag = { dragged = (dragged ?: at) + it },
            onDragEnd = {
                val end = dragged ?: return@CanvasHandle
                val c = transform.screenToCanvas(if (mirror) box.width - end.x else end.x, end.y)
                studio.moveCloneSource(c.x, c.y)
                haptic.performHapticFeedback(HapticFeedbackType.TextHandleMove)
            },
        )
    }
}

/** Repère du point source dans l'image de référence affichée ([width] × [height] px de fenêtre). */
@Composable
internal fun CloneReferenceMarker(
    fraction: Offset?,
    width: Float,
    height: Float,
    imageW: Int,
    imageH: Int,
    state: ReferenceState,
    onMove: (Float, Float) -> Unit,
) {
    if (fraction == null) return
    val dst = ReferenceGeometry.imageDestRect(width, height, imageW, imageH, state.zoom, state.panX, state.panY)
    var dragged by remember(fraction) { mutableStateOf<Offset?>(null) }
    val at = dragged ?: Offset(dst.left + fraction.x * dst.width, dst.top + fraction.y * dst.height)
    val haptic = LocalHapticFeedback.current
    CanvasHandle(
        at = at,
        color = EsquisseColors.StudioAccent,
        description = stringResource(R.string.clone_source_marker),
        onDrag = { dragged = (dragged ?: at) + it },
        onDragEnd = {
            val end = dragged ?: return@CanvasHandle
            onMove(((end.x - dst.left) / dst.width).coerceIn(0f, 1f), ((end.y - dst.top) / dst.height).coerceIn(0f, 1f))
            haptic.performHapticFeedback(HapticFeedbackType.TextHandleMove)
        },
    )
}
