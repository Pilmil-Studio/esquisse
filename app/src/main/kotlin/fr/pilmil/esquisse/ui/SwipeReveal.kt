package fr.pilmil.esquisse.ui

import androidx.compose.animation.core.Animatable
import androidx.compose.animation.core.Spring
import androidx.compose.animation.core.spring
import androidx.compose.foundation.background
import androidx.compose.foundation.gestures.detectHorizontalDragGestures
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.offset
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.graphicsLayer
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.input.pointer.util.VelocityTracker
import androidx.compose.ui.layout.onSizeChanged
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.IntOffset
import androidx.compose.ui.unit.dp
import kotlin.math.abs
import kotlin.math.roundToInt
import kotlinx.coroutines.launch

/** Côté ouvert d'une ligne glissable : START = glissée vers la droite, END = glissée vers la gauche. */
enum class SwipeSide { START, END }

/** Action révélée par un glissement. */
class SwipeRowAction(
    val icon: ImageVector,
    val label: String,
    val tint: Color,
    val enabled: Boolean = true,
    val onClick: () -> Unit,
)

private val ACTION_WIDTH = 52.dp

/**
 * Ligne glissable des deux côtés (retour d'essai : « swapper les calques pour supprimer, verrouiller, dupliquer »).
 *
 * - glisser vers la gauche révèle [endActions], vers la droite [startActions] ; le ressort choisit ouvert ou fermé
 *   selon la distance et la vitesse ;
 * - un glissement complet (au-delà de 60 % de la largeur) déclenche [fullSwipeEnd] / [fullSwipeStart] directement ;
 * - les icônes grossissent à mesure qu'elles apparaissent, le fond se colore au-delà du seuil, [onThreshold] part une
 *   fois au passage du seuil (vibration) ;
 * - [open] est hoisté : l'écran n'ouvre qu'une ligne à la fois.
 */
@Composable
fun SwipeRevealRow(
    open: SwipeSide?,
    onOpenChange: (SwipeSide?) -> Unit,
    minHeight: Dp,
    modifier: Modifier = Modifier,
    startActions: List<SwipeRowAction> = emptyList(),
    endActions: List<SwipeRowAction> = emptyList(),
    fullSwipeStart: SwipeRowAction? = null,
    fullSwipeEnd: SwipeRowAction? = null,
    onThreshold: () -> Unit = {},
    content: @Composable () -> Unit,
) {
    val density = LocalDensity.current
    val startReveal = with(density) { (ACTION_WIDTH * startActions.size).toPx() }
    val endReveal = with(density) { (ACTION_WIDTH * endActions.size).toPx() }
    val offset = remember { Animatable(0f) }
    val scope = rememberCoroutineScope()
    var beyond by remember { mutableStateOf(false) }
    val openState = rememberUpdatedState(open)
    val change = rememberUpdatedState(onOpenChange)
    val threshold = rememberUpdatedState(onThreshold)
    val fullStart = rememberUpdatedState(fullSwipeStart)
    val fullEnd = rememberUpdatedState(fullSwipeEnd)
    val settle = spring<Float>(dampingRatio = Spring.DampingRatioLowBouncy, stiffness = Spring.StiffnessMediumLow)

    LaunchedEffect(open, startReveal, endReveal) {
        val target = when (open) {
            SwipeSide.START -> startReveal
            SwipeSide.END -> -endReveal
            null -> 0f
        }
        if (offset.value != target) offset.animateTo(target, settle)
    }

    var widthPx by remember { mutableFloatStateOf(1f) }
    // La hauteur vient du contenu : une ligne grandit avec la taille des caractères.
    Box(
        modifier = modifier
            .fillMaxWidth()
            .heightIn(min = minHeight)
            .onSizeChanged { widthPx = it.width.toFloat().coerceAtLeast(1f) }
            .clip(RoundedCornerShape(12.dp)),
    ) {
        val fullPx = widthPx * 0.6f
        val x = offset.value
        val revealFrac = when {
            x > 0f && startReveal > 0f -> (x / startReveal).coerceIn(0f, 1f)
            x < 0f && endReveal > 0f -> (-x / endReveal).coerceIn(0f, 1f)
            else -> 0f
        }
        val armed = (x > fullPx && fullSwipeStart != null) || (-x > fullPx && fullSwipeEnd != null)
        val armedTint = if (x > 0f) fullSwipeStart?.tint else fullSwipeEnd?.tint
        Box(
            modifier = Modifier
                .matchParentSize()
                .background(if (armed && armedTint != null) armedTint.copy(alpha = 0.35f) else Color(0xFF2E2E33)),
        ) {
            if (x > 0f) {
                ActionStrip(startActions, revealFrac, Modifier.align(Alignment.CenterStart)) { change.value(null) }
            } else if (x < 0f) {
                ActionStrip(endActions, revealFrac, Modifier.align(Alignment.CenterEnd)) { change.value(null) }
            }
        }
        Box(
            modifier = Modifier
                .offset { IntOffset(offset.value.roundToInt(), 0) }
                .fillMaxWidth()
                .pointerInput(startReveal, endReveal, fullPx) {
                    val tracker = VelocityTracker()
                    detectHorizontalDragGestures(
                        onDragStart = { tracker.resetTracking(); beyond = false },
                        onHorizontalDrag = { ch, dx ->
                            ch.consume()
                            tracker.addPosition(ch.uptimeMillis, ch.position)
                            val maxRight = if (fullStart.value != null) widthPx else startReveal * 1.25f
                            val maxLeft = if (fullEnd.value != null) widthPx else endReveal * 1.25f
                            val next = (offset.value + dx).coerceIn(-maxLeft, maxRight)
                            val nowBeyond = (next > fullPx && fullStart.value != null) || (-next > fullPx && fullEnd.value != null)
                            if (nowBeyond != beyond) {
                                beyond = nowBeyond
                                threshold.value()
                            }
                            scope.launch { offset.snapTo(next) }
                        },
                        onDragEnd = {
                            val v = tracker.calculateVelocity().x
                            val projected = offset.value + v * 0.12f
                            val cur = offset.value
                            when {
                                cur > fullPx && fullStart.value != null -> {
                                    val a = fullStart.value
                                    scope.launch {
                                        offset.animateTo(widthPx, settle)
                                        a?.onClick?.invoke()
                                        offset.animateTo(0f, settle)
                                    }
                                    change.value(null)
                                }
                                -cur > fullPx && fullEnd.value != null -> {
                                    val a = fullEnd.value
                                    scope.launch {
                                        offset.animateTo(-widthPx, settle)
                                        a?.onClick?.invoke()
                                        offset.animateTo(0f, settle)
                                    }
                                    change.value(null)
                                }
                                projected > startReveal / 2f && startReveal > 0f -> {
                                    scope.launch { offset.animateTo(startReveal, settle) }
                                    change.value(SwipeSide.START)
                                }
                                projected < -endReveal / 2f && endReveal > 0f -> {
                                    scope.launch { offset.animateTo(-endReveal, settle) }
                                    change.value(SwipeSide.END)
                                }
                                else -> {
                                    scope.launch { offset.animateTo(0f, settle) }
                                    if (openState.value != null) change.value(null)
                                }
                            }
                            beyond = false
                        },
                        onDragCancel = {
                            scope.launch { offset.animateTo(0f, settle) }
                            beyond = false
                        },
                    )
                },
        ) {
            content()
        }
    }
}

@Composable
private fun ActionStrip(actions: List<SwipeRowAction>, reveal: Float, modifier: Modifier, onDone: () -> Unit) {
    Row(horizontalArrangement = Arrangement.spacedBy(0.dp), verticalAlignment = Alignment.CenterVertically, modifier = modifier) {
        actions.forEach { a ->
            IconButton(
                onClick = {
                    if (a.enabled) {
                        a.onClick()
                        onDone()
                    }
                },
                modifier = Modifier.size(ACTION_WIDTH),
            ) {
                // L'icône grossit en apparaissant : le geste montre ce qu'il va proposer.
                val k = 0.55f + 0.45f * reveal
                Icon(
                    a.icon,
                    a.label,
                    tint = if (a.enabled) a.tint else a.tint.copy(alpha = 0.35f),
                    modifier = Modifier.graphicsLayer {
                        scaleX = k
                        scaleY = k
                        alpha = (0.3f + 0.7f * reveal).coerceIn(0f, 1f) * if (abs(reveal) > 0f) 1f else 0f
                    },
                )
            }
        }
    }
}
