package fr.pilmil.esquisse.ui

import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.runtime.Composable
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
import fr.pilmil.esquisse.input.ViewTransform

/** Repère déplaçable du point source du clonage, sur la toile. */
@Composable
internal fun CloneSourceMarker(controller: AtelierController, transform: ViewTransform, mirror: Boolean) {
    val studio = controller.studio
    val view = controller.cloneView
    if (view.cloneSource == null) return
    val (x, y) = view.cloneSourcePoint ?: return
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
