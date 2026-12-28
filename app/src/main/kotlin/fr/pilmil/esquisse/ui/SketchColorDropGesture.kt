package fr.pilmil.esquisse.ui

import androidx.compose.foundation.LocalIndication
import androidx.compose.foundation.focusable
import androidx.compose.foundation.gestures.awaitEachGesture
import androidx.compose.foundation.gestures.awaitFirstDown
import androidx.compose.foundation.indication
import androidx.compose.foundation.interaction.MutableInteractionSource
import androidx.compose.runtime.Composable
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.input.key.Key
import androidx.compose.ui.input.key.KeyEventType
import androidx.compose.ui.input.key.key
import androidx.compose.ui.input.key.onKeyEvent
import androidx.compose.ui.input.key.type
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.semantics.onClick
import androidx.compose.ui.semantics.semantics
import fr.pilmil.esquisse.input.ColorDropMath

/**
 * Geste unifié sur la pastille couleur : tap court ouvre le panneau Couleur, glissement au-delà du
 * seuil lance ColorDrop sans conflit avec le tap.
 */
@Composable
internal fun Modifier.colorDropSwatchGesture(
    originProvider: () -> Offset,
    enabledProvider: () -> Boolean,
    onTap: () -> Unit,
    onDragStart: (rootX: Float, rootY: Float) -> Unit,
    onDragMove: (rootX: Float, rootY: Float, densityPx: Float) -> Unit,
    onDragEnd: () -> Unit,
    onDragCancel: () -> Unit,
): Modifier {
    val curOrigin = rememberUpdatedState(originProvider)
    val curEnabled = rememberUpdatedState(enabledProvider)
    val curOnTap = rememberUpdatedState(onTap)
    val curOnStart = rememberUpdatedState(onDragStart)
    val curOnMove = rememberUpdatedState(onDragMove)
    val curOnEnd = rememberUpdatedState(onDragEnd)
    val curOnCancel = rememberUpdatedState(onDragCancel)
    val interaction = remember { MutableInteractionSource() }
    return this
        .indication(interaction, LocalIndication.current)
        .onKeyEvent { event ->
            val activates = event.key == Key.Enter || event.key == Key.NumPadEnter ||
                event.key == Key.DirectionCenter || event.key == Key.Spacebar
            if (activates && event.type == KeyEventType.KeyUp) curOnTap.value()
            activates
        }
        .focusable(interactionSource = interaction)
        .semantics {
            onClick {
                curOnTap.value()
                true
            }
        }
        .pointerInput(Unit) {
            awaitEachGesture {
                val down = awaitFirstDown(requireUnconsumed = false)
                val slop = viewConfiguration.touchSlop
                val downOrigin = curOrigin.value()
                val startRootX = downOrigin.x + down.position.x
                val startRootY = downOrigin.y + down.position.y
                var dragging = false
                var cancelled = false
                var finished = false
                var ended = false
                try {
                    while (!finished) {
                        val event = awaitPointerEvent()
                        val change = event.changes.firstOrNull { it.id == down.id }
                        if (change == null) {
                            cancelled = true
                            finished = true
                            break
                        }
                        if (!change.pressed) {
                            finished = true
                            break
                        }
                        val origin = curOrigin.value()
                        val rx = origin.x + change.position.x
                        val ry = origin.y + change.position.y
                        if (!dragging && curEnabled.value() &&
                            ColorDropMath.isDragExceededSlop(rx - startRootX, ry - startRootY, slop)
                        ) {
                            dragging = true
                            change.consume()
                            curOnStart.value(rx, ry)
                        } else if (dragging) {
                            change.consume()
                            curOnMove.value(rx, ry, density)
                        }
                    }
                    if (dragging) {
                        ended = true
                        if (cancelled) curOnCancel.value() else curOnEnd.value()
                    } else if (!cancelled) {
                        curOnTap.value()
                    }
                } finally {
                    // Pastille retirée en plein glissement (plein écran…) : le réticule ne doit pas rester.
                    if (dragging && !ended) curOnCancel.value()
                }
            }
        }
}
