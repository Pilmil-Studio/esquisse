package fr.pilmil.esquisse.ui

import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.gestures.detectDragGestures
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.offset
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.CustomAccessibilityAction
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.customActions
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.semantics.stateDescription
import androidx.compose.ui.unit.IntOffset
import androidx.compose.ui.unit.dp
import fr.pilmil.esquisse.R
import kotlin.math.PI
import kotlin.math.abs
import kotlin.math.atan2
import kotlin.math.cos
import kotlin.math.hypot
import kotlin.math.sin

/** Géométrie pure des guides : angles en degrés, positions en pixels d'écran ou de toile. */
internal object GuideGeometry {
    /** Une règle ou une ellipse se répète tous les demi-tours : angle ramené dans [-90, 90] pour l'affichage. */
    fun halfTurn(angleDeg: Float): Float {
        var a = angleDeg % 180f
        if (a > 90f) a -= 180f
        if (a < -90f) a += 180f
        return a
    }

    /** [candidate] ou son opposé, le plus proche de [current] : la poignée ne saute pas de l'autre côté du guide. */
    fun nearestHalfTurn(candidate: Float, current: Float): Float {
        val gap = halfTurn(candidate - current)
        return current + gap
    }

    /** Un repère se déplace en travers de sa ligne [a]-[b], telle qu'elle apparaît à l'écran (vue tournée comprise). */
    fun nudgeAxes(a: Offset, b: Offset): HandleAxes =
        if (abs(b.x - a.x) < abs(b.y - a.y)) HandleAxes.HORIZONTAL else HandleAxes.VERTICAL

    /** Direction du centre vers ([x], [y]) ; null quand le point est sur le centre. */
    fun angleTo(cx: Float, cy: Float, x: Float, y: Float): Float? {
        val dx = x - cx
        val dy = y - cy
        if (hypot(dx, dy) < 1e-3f) return null
        return (atan2(dy, dx) * 180f / PI.toFloat())
    }

    /**
     * Où montrer la poignée d'une règle : son centre s'il est à l'écran, sinon le point de la règle le plus proche du
     * milieu de l'écran. Si la règle ne traverse pas l'écran, le bord le plus proche.
     */
    fun rulerAnchor(center: Offset, directionDeg: Float, width: Float, height: Float, margin: Float): Offset {
        if (inside(center, width, height, margin)) return center
        val rad = directionDeg * PI.toFloat() / 180f
        val ux = cos(rad)
        val uy = sin(rad)
        val t = (width / 2f - center.x) * ux + (height / 2f - center.y) * uy
        return clampInside(Offset(center.x + ux * t, center.y + uy * t), width, height, margin)
    }

    fun clampInside(p: Offset, width: Float, height: Float, margin: Float): Offset = Offset(
        p.x.coerceIn(margin, (width - margin).coerceAtLeast(margin)),
        p.y.coerceIn(margin, (height - margin).coerceAtLeast(margin)),
    )

    private fun inside(p: Offset, width: Float, height: Float, margin: Float): Boolean =
        p.x in margin..(width - margin) && p.y in margin..(height - margin)

    /** Angle affiché : arrondi, sans « -0 ». */
    fun displayDegrees(angleDeg: Float): Int = halfTurn(angleDeg).let { if (abs(it) < 0.5f) 0 else Math.round(it) }
}

/** Entrée du menu d'une poignée, reprise telle quelle en action de lecteur d'écran. */
internal class HandleAction(val label: String, val run: () -> Unit)

/**
 * Poignée posée sur la toile (cible de 48 dp) : on la glisse, ou on la touche pour ouvrir un menu qui la déplace par
 * pas. [onDrag] reçoit chaque déplacement en pixels d'écran. [axes] limite les déplacements proposés.
 */
@Composable
internal fun CanvasHandle(
    at: Offset,
    color: Color,
    description: String,
    onDrag: (Offset) -> Unit,
    modifier: Modifier = Modifier,
    axes: HandleAxes = HandleAxes.BOTH,
    state: String? = null,
    square: Boolean = false,
    extraActions: List<HandleAction> = emptyList(),
    onDragEnd: () -> Unit = {},
) {
    var menuOpen by remember { mutableStateOf(false) }
    val drag = rememberUpdatedState(onDrag)
    val dragEnd = rememberUpdatedState(onDragEnd)
    val step = with(LocalDensity.current) { NUDGE.toPx() }
    fun nudge(dx: Float, dy: Float): () -> Unit = {
        drag.value(Offset(dx * step, dy * step))
        dragEnd.value()
    }
    val actions = buildList {
        if (axes != HandleAxes.VERTICAL && axes != HandleAxes.NONE) {
            add(HandleAction(stringResource(R.string.handle_left), nudge(-1f, 0f)))
            add(HandleAction(stringResource(R.string.handle_right), nudge(1f, 0f)))
        }
        if (axes != HandleAxes.HORIZONTAL && axes != HandleAxes.NONE) {
            add(HandleAction(stringResource(R.string.handle_up), nudge(0f, -1f)))
            add(HandleAction(stringResource(R.string.handle_down), nudge(0f, 1f)))
        }
        addAll(extraActions)
    }
    val menuLabel = stringResource(R.string.handle_menu)
    val shape = if (square) RoundedCornerShape(5.dp) else CircleShape
    Box(
        contentAlignment = Alignment.Center,
        modifier = modifier
            .offset { IntOffset(Math.round(at.x - 24.dp.toPx()), Math.round(at.y - 24.dp.toPx())) }
            .size(48.dp)
            .pointerInput(Unit) {
                detectDragGestures(
                    onDragEnd = { dragEnd.value() },
                    onDragCancel = { dragEnd.value() },
                    onDrag = { change, d ->
                        change.consume()
                        drag.value(d)
                    },
                )
            }
            .clip(CircleShape)
            .clickable(role = Role.Button, onClickLabel = menuLabel) { menuOpen = true }
            .semantics {
                contentDescription = description
                if (state != null) stateDescription = state
                customActions = actions.map { a -> CustomAccessibilityAction(a.label) { a.run(); true } }
            },
    ) {
        // Liseré sombre sous le trait de couleur : la poignée se lit sur un papier clair comme sur un aplat foncé.
        Box(
            modifier = Modifier
                .size(24.dp)
                .clip(shape)
                .background(Color(0xAA000000))
                .border(3.dp, color, shape),
        )
        DropdownMenu(expanded = menuOpen, onDismissRequest = { menuOpen = false }) {
            actions.forEach { a ->
                // Le menu reste ouvert : on avance de plusieurs pas sans le rouvrir.
                DropdownMenuItem(text = { Text(a.label) }, onClick = a.run)
            }
        }
    }
}

internal enum class HandleAxes { BOTH, HORIZONTAL, VERTICAL, NONE }

private val NUDGE = 24.dp
