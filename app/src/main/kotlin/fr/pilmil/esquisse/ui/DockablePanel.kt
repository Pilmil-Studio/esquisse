package fr.pilmil.esquisse.ui

import android.provider.Settings
import androidx.compose.animation.core.Animatable
import androidx.compose.animation.core.Spring
import androidx.compose.animation.core.VectorConverter
import androidx.compose.animation.core.spring
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.gestures.detectDragGestures
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.offset
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material3.Icon
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.semantics.stateDescription
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.layout.layout
import androidx.compose.ui.layout.onSizeChanged
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.unit.Constraints
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.IntOffset
import androidx.compose.ui.unit.IntSize
import androidx.compose.ui.unit.dp
import kotlinx.coroutines.launch
import kotlin.math.roundToInt

/** Bord où la barre de curseurs est aimantée. */
enum class DockEdge { LEFT, RIGHT, TOP, BOTTOM }

/**
 * Position d'un panneau aimanté : un bord, et la place le long de ce bord (0 = début, 1 = fin, centre du panneau).
 * Format enregistré : `BORD:fraction`.
 */
data class PanelDock(val edge: DockEdge, val along: Float) {
    val horizontal: Boolean get() = edge == DockEdge.TOP || edge == DockEdge.BOTTOM

    fun encode(): String = "${edge.name}:${"%.3f".format(java.util.Locale.ROOT, along)}"

    companion object {
        fun decode(raw: String?): PanelDock? {
            val parts = raw?.split(':') ?: return null
            val edge = DockEdge.entries.firstOrNull { it.name == parts.getOrNull(0) } ?: return null
            val along = parts.getOrNull(1)?.toFloatOrNull()?.takeIf { it.isFinite() } ?: 0.5f
            return PanelDock(edge, along.coerceIn(0f, 1f))
        }

        /**
         * Bord le plus proche du centre ([cx], [cy]) du panneau dans une zone [w] × [h] : c'est là qu'il s'aimante,
         * à la même hauteur (ou largeur) que là où on l'a lâché.
         */
        fun nearest(cx: Float, cy: Float, w: Float, h: Float): PanelDock {
            val dLeft = cx
            val dRight = w - cx
            val dTop = cy
            val dBottom = h - cy
            val min = minOf(dLeft, dRight, dTop, dBottom)
            val alongV = if (h > 0f) (cy / h).coerceIn(0f, 1f) else 0.5f
            val alongH = if (w > 0f) (cx / w).coerceIn(0f, 1f) else 0.5f
            return when (min) {
                dLeft -> PanelDock(DockEdge.LEFT, alongV)
                dRight -> PanelDock(DockEdge.RIGHT, alongV)
                dTop -> PanelDock(DockEdge.TOP, alongH)
                else -> PanelDock(DockEdge.BOTTOM, alongH)
            }
        }
    }
}

/**
 * Panneau aimanté aux bords (retour du 3 décembre : « aimanté sur les bords, qu'on peut mettre de tous les côtés
 * assez librement »). On le saisit par sa poignée et on le lâche où l'on veut : il glisse jusqu'au bord le plus proche
 * et y reste à l'endroit choisi. En haut ou en bas, [content] reçoit `horizontal = true` pour se disposer en ligne.
 *
 * [topInset] / [bottomInset] : place laissée à la barre du haut et aux barres système.
 */
@Composable
fun DockablePanel(
    dock: PanelDock,
    onDockChange: (PanelDock) -> Unit,
    onSnap: () -> Unit,
    modifier: Modifier = Modifier,
    margin: Dp = 10.dp,
    topInset: Dp = 0.dp,
    bottomInset: Dp = 0.dp,
    content: @Composable (horizontal: Boolean, grip: Modifier) -> Unit,
) {
    val context = LocalContext.current
    fun reduceMotion(): Boolean = runCatching {
        Settings.Global.getFloat(context.contentResolver, Settings.Global.ANIMATOR_DURATION_SCALE, 1f) == 0f
    }.getOrDefault(false)
    val density = LocalDensity.current
    val marginPx = with(density) { margin.toPx() }
    val topPx = with(density) { topInset.toPx() }
    val bottomPx = with(density) { bottomInset.toPx() }
    var panelSize by remember { mutableStateOf(IntSize.Zero) }
    var dragging by remember { mutableStateOf(false) }
    var preview by remember { mutableStateOf<PanelDock?>(null) }
    val pos = remember { Animatable(Offset.Zero, Offset.VectorConverter) }
    val scope = rememberCoroutineScope()
    val dockState = rememberUpdatedState(dock)
    val change = rememberUpdatedState(onDockChange)
    val snap = rememberUpdatedState(onSnap)
    var placed by remember { mutableStateOf(false) }

    BoxWithConstraints(modifier = modifier.fillMaxSize()) {
        val w = constraints.maxWidth.toFloat()
        val h = constraints.maxHeight.toFloat()

        fun target(d: PanelDock, size: IntSize): Offset {
            val pw = size.width.toFloat()
            val ph = size.height.toFloat()
            val minY = topPx + marginPx
            val maxY = (h - bottomPx - marginPx - ph).coerceAtLeast(minY)
            val minX = marginPx
            val maxX = (w - marginPx - pw).coerceAtLeast(minX)
            return when (d.edge) {
                DockEdge.LEFT -> Offset(minX, (d.along * h - ph / 2f).coerceIn(minY, maxY))
                DockEdge.RIGHT -> Offset(maxX, (d.along * h - ph / 2f).coerceIn(minY, maxY))
                DockEdge.TOP -> Offset((d.along * w - pw / 2f).coerceIn(minX, maxX), minY)
                DockEdge.BOTTOM -> Offset((d.along * w - pw / 2f).coerceIn(minX, maxX), maxY)
            }
        }

        // Le panneau change de forme en passant de vertical à horizontal : on se recale sur sa nouvelle taille.
        LaunchedEffect(dock, panelSize, w, h, topPx, bottomPx, marginPx) {
            if (panelSize == IntSize.Zero || dragging) return@LaunchedEffect
            val t = target(dock, panelSize)
            if (!placed || reduceMotion()) {
                pos.snapTo(t)
                placed = true
            } else {
                pos.animateTo(t, spring(dampingRatio = Spring.DampingRatioLowBouncy, stiffness = Spring.StiffnessMediumLow))
            }
        }

        // Pendant le glissement : un trait sur le bord où le panneau va s'aimanter.
        preview?.takeIf { dragging }?.let { p ->
            val accent = EsquisseColors.StudioAccent
            Canvas(modifier = Modifier.fillMaxSize()) {
                val stroke = 4.dp.toPx()
                val inset = stroke
                val (a, b) = when (p.edge) {
                    DockEdge.LEFT -> Offset(inset, topPx) to Offset(inset, h - bottomPx)
                    DockEdge.RIGHT -> Offset(w - inset, topPx) to Offset(w - inset, h - bottomPx)
                    DockEdge.TOP -> Offset(0f, topPx + inset) to Offset(w, topPx + inset)
                    DockEdge.BOTTOM -> Offset(0f, h - bottomPx - inset) to Offset(w, h - bottomPx - inset)
                }
                drawLine(accent.copy(alpha = 0.55f), a, b, strokeWidth = stroke, cap = StrokeCap.Round)
            }
        }

        val grip = Modifier.pointerInput(w, h, topPx, bottomPx, marginPx) {
            detectDragGestures(
                onDragStart = {
                    dragging = true
                    preview = dockState.value
                },
                onDrag = { ch, amount ->
                    ch.consume()
                    val next = pos.value + amount
                    scope.launch { pos.snapTo(next) }
                    preview = PanelDock.nearest(
                        next.x + panelSize.width / 2f,
                        next.y + panelSize.height / 2f,
                        w,
                        h,
                    )
                },
                onDragEnd = {
                    val p = preview ?: dockState.value
                    dragging = false
                    preview = null
                    snap.value()
                    change.value(p)
                    scope.launch {
                        val dest = target(p, panelSize)
                        if (reduceMotion()) {
                            pos.snapTo(dest)
                        } else {
                            pos.animateTo(dest, spring(dampingRatio = Spring.DampingRatioLowBouncy))
                        }
                    }
                },
                onDragCancel = {
                    dragging = false
                    preview = null
                    scope.launch {
                        val dest = target(dockState.value, panelSize)
                        if (reduceMotion()) pos.snapTo(dest) else pos.animateTo(dest)
                    }
                },
            )
        }

        val maxPanelWidth = (maxWidth - margin * 2).coerceAtLeast(48.dp)
        val maxPanelHeight = (maxHeight - topInset - bottomInset - margin * 2).coerceAtLeast(48.dp)
        Box(
            modifier = Modifier
                .offset { IntOffset(pos.value.x.roundToInt(), pos.value.y.roundToInt()) }
                .widthIn(max = maxPanelWidth)
                .heightIn(max = maxPanelHeight)
                .onSizeChanged { panelSize = it },
        ) {
            content(dock.horizontal, grip)
        }
    }
}

/**
 * Poignée de saisie du panneau : cible tactile 48 × 48 dp, glisser vers n'importe quel bord
 * ou appui simple pour basculer rapidement gauche ↔ droite (accessible TalkBack).
 */
@Composable
fun DockGrip(
    horizontal: Boolean,
    grip: Modifier,
    description: String,
    onQuickFlip: (() -> Unit)? = null,
    flipActionLabel: String? = null,
    stateDescriptionText: String? = null,
) {
    val tapModifier = if (onQuickFlip != null) {
        Modifier.clickable(
            onClickLabel = flipActionLabel,
            role = Role.Button,
            onClick = onQuickFlip,
        )
    } else {
        Modifier
    }
    Box(
        contentAlignment = Alignment.Center,
        modifier = Modifier
            .size(48.dp)
            .clip(CircleShape)
            .then(tapModifier)
            .then(grip)
            .semantics {
                contentDescription = description
                if (stateDescriptionText != null) {
                    stateDescription = stateDescriptionText
                }
            },
    ) {
        if (onQuickFlip != null) {
            if (horizontal) {
                Row(
                    verticalAlignment = Alignment.CenterVertically,
                    horizontalArrangement = Arrangement.spacedBy(3.dp),
                ) {
                    Box(
                        modifier = Modifier
                            .size(3.dp, 18.dp)
                            .clip(RoundedCornerShape(2.dp))
                            .background(EsquisseColors.StudioMutedLight),
                    )
                    Icon(
                        imageVector = Icons.Default.SwapHoriz,
                        contentDescription = null,
                        tint = EsquisseColors.StudioMutedLight,
                        modifier = Modifier.size(16.dp),
                    )
                }
            } else {
                Column(
                    horizontalAlignment = Alignment.CenterHorizontally,
                    verticalArrangement = Arrangement.spacedBy(2.dp),
                ) {
                    Box(
                        modifier = Modifier
                            .size(18.dp, 3.dp)
                            .clip(RoundedCornerShape(2.dp))
                            .background(EsquisseColors.StudioMutedLight),
                    )
                    Icon(
                        imageVector = Icons.Default.SwapHoriz,
                        contentDescription = null,
                        tint = EsquisseColors.StudioMutedLight,
                        modifier = Modifier.size(16.dp),
                    )
                }
            }
        } else {
            Box(
                modifier = Modifier
                    .size(if (horizontal) 4.dp else 22.dp, if (horizontal) 22.dp else 4.dp)
                    .clip(RoundedCornerShape(2.dp))
                    .background(EsquisseColors.StudioMutedLight.copy(alpha = 0.8f)),
            )
        }
    }
}

/** Fait tourner son contenu d'un quart de tour dans le sens horaire, en échangeant largeur et hauteur. */
fun Modifier.rotateClockwise(): Modifier = layout { measurable, constraints ->
    val p = measurable.measure(
        Constraints(
            minWidth = constraints.minHeight,
            maxWidth = constraints.maxHeight,
            minHeight = constraints.minWidth,
            maxHeight = constraints.maxWidth,
        ),
    )
    layout(p.height, p.width) {
        p.placeWithLayer((p.height - p.width) / 2, (p.width - p.height) / 2) { rotationZ = 90f }
    }
}
