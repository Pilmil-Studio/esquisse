package fr.pilmil.esquisse.ui

import androidx.compose.animation.AnimatedContent
import androidx.compose.animation.core.Animatable
import androidx.compose.animation.core.LinearEasing
import androidx.compose.animation.core.Spring
import androidx.compose.animation.core.spring
import androidx.compose.animation.core.tween
import androidx.compose.animation.fadeIn
import androidx.compose.animation.fadeOut
import androidx.compose.animation.scaleIn
import androidx.compose.animation.slideInVertically
import androidx.compose.animation.slideOutVertically
import androidx.compose.animation.togetherWith
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.Check
import androidx.compose.material.icons.filled.Info
import androidx.compose.material.icons.filled.Warning
import androidx.compose.material3.Icon
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.Stable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.graphicsLayer
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import fr.pilmil.core.designsystem.components.pilmilShake
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.collectLatest
import kotlinx.coroutines.flow.drop

/** Nature d'un retour : simple information, action réussie ou avertissement (action refusée). */
enum class FeedbackKind { INFO, SUCCESS, WARNING }

/** Un retour affiché après une action ; [nonce] distingue deux messages identiques successifs. */
data class FeedbackMessage(
    val text: String,
    val kind: FeedbackKind,
    val actionLabel: String?,
    val onAction: (() -> Unit)?,
    val nonce: Int,
) {
    /** Durée d'affichage : plus longue quand on peut annuler, pour laisser le temps d'atteindre le bouton. */
    val durationMs: Long
        get() = when {
            actionLabel != null -> 4000L
            kind == FeedbackKind.WARNING -> 2400L
            else -> 1600L
        }
}

/**
 * Retours d'action (retour d'essai : « ajouter des retours utilisateurs quand on fait des actions »). Un seul message à
 * la fois ; le suivant remplace le précédent avec une courte animation.
 */
@Stable
class FeedbackState {
    var current by mutableStateOf<FeedbackMessage?>(null)
        private set
    private var nonce by mutableIntStateOf(0)

    fun show(
        text: String,
        kind: FeedbackKind = FeedbackKind.INFO,
        actionLabel: String? = null,
        onAction: (() -> Unit)? = null,
    ) {
        nonce++
        current = FeedbackMessage(text, kind, actionLabel, onAction, nonce)
    }

    fun dismiss(n: Int) {
        if (current?.nonce == n) current = null
    }
}

/** Pastille animée : glisse depuis le bas, l'icône « saute », une fine barre montre le temps restant. */
@Composable
fun ActionFeedbackHost(state: FeedbackState, modifier: Modifier = Modifier) {
    val message = state.current
    LaunchedEffect(message?.nonce) {
        val m = message ?: return@LaunchedEffect
        delay(m.durationMs)
        state.dismiss(m.nonce)
    }
    AnimatedContent(
        targetState = message,
        transitionSpec = {
            (slideInVertically(spring(dampingRatio = Spring.DampingRatioMediumBouncy)) { it / 2 } +
                fadeIn(tween(160)) + scaleIn(initialScale = 0.92f))
                .togetherWith(slideOutVertically(tween(160)) { it / 3 } + fadeOut(tween(160)))
        },
        contentKey = { it?.nonce },
        modifier = modifier,
        label = "feedback",
    ) { m ->
        if (m != null) FeedbackPill(m) { state.dismiss(m.nonce) }
    }
}

@Composable
private fun FeedbackPill(m: FeedbackMessage, onDone: () -> Unit) {
    val accent = when (m.kind) {
        FeedbackKind.SUCCESS -> Color(0xFF8FD19E)
        FeedbackKind.WARNING -> Color(0xFFFFB74D)
        FeedbackKind.INFO -> EsquisseColors.StudioAccent
    }
    val iconScale = remember(m.nonce) { Animatable(0f) }
    val remaining = remember(m.nonce) { Animatable(1f) }
    LaunchedEffect(m.nonce) {
        iconScale.animateTo(1f, spring(dampingRatio = 0.35f, stiffness = Spring.StiffnessMedium))
    }
    LaunchedEffect(m.nonce) {
        remaining.animateTo(0f, tween(m.durationMs.toInt(), easing = LinearEasing))
    }
    val shape = RoundedCornerShape(18.dp)
    Surface(
        color = EsquisseColors.StudioFloatingBg,
        shape = shape,
        modifier = Modifier
            .widthIn(max = 460.dp)
            .border(1.dp, EsquisseColors.StudioBorder, shape)
            .pilmilShake(if (m.kind == FeedbackKind.WARNING) m.nonce else 0),
    ) {
        Column {
            Row(
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.spacedBy(10.dp),
                modifier = Modifier
                    .heightIn(min = 40.dp)
                    .padding(start = 10.dp, end = if (m.actionLabel != null) 4.dp else 16.dp),
            ) {
                Box(
                    contentAlignment = Alignment.Center,
                    modifier = Modifier
                        .size(24.dp)
                        .graphicsLayer {
                            scaleX = iconScale.value
                            scaleY = iconScale.value
                        }
                        .clip(CircleShape)
                        .background(accent.copy(alpha = 0.22f)),
                ) {
                    Icon(
                        when (m.kind) {
                            FeedbackKind.SUCCESS -> Icons.Default.Check
                            FeedbackKind.WARNING -> Icons.Default.Warning
                            FeedbackKind.INFO -> Icons.Default.Info
                        },
                        contentDescription = null,
                        tint = accent,
                        modifier = Modifier.size(15.dp),
                    )
                }
                Text(
                    m.text,
                    color = EsquisseColors.StudioPaperDefault,
                    fontSize = 13.sp,
                    modifier = Modifier.padding(vertical = 9.dp),
                )
                if (m.actionLabel != null && m.onAction != null) {
                    TextButton(onClick = { m.onAction.invoke(); onDone() }, modifier = Modifier.heightIn(min = 48.dp)) {
                        Text(m.actionLabel, color = accent, fontSize = 13.sp, fontWeight = FontWeight.SemiBold)
                    }
                }
            }
            Box(
                modifier = Modifier
                    .fillMaxWidth(remaining.value.coerceIn(0f, 1f))
                    .height(2.dp)
                    .background(accent.copy(alpha = 0.55f)),
            )
        }
    }
}

/**
 * Validation QuickShape (retour d'essai : « mini animation pour validation QuickShape ») : un anneau s'ouvre et
 * s'efface sous la pointe quand la forme est reconnue.
 */
@Composable
fun QuickShapePulse(x: Float, y: Float, nonce: Int, modifier: Modifier = Modifier) {
    if (nonce <= 0) return
    val progress = remember(nonce) { Animatable(0f) }
    LaunchedEffect(nonce) {
        progress.snapTo(0f)
        progress.animateTo(1f, tween(520))
    }
    val accent = EsquisseColors.StudioAccent
    androidx.compose.foundation.Canvas(modifier = modifier) {
        val p = progress.value
        if (p >= 1f) return@Canvas
        val center = androidx.compose.ui.geometry.Offset(x, y)
        val r = (14.dp.toPx() + 34.dp.toPx() * p)
        val alpha = (1f - p).coerceIn(0f, 1f)
        drawCircle(
            color = accent.copy(alpha = 0.9f * alpha),
            radius = r,
            center = center,
            style = androidx.compose.ui.graphics.drawscope.Stroke(width = (3.dp.toPx() * (1f - 0.5f * p))),
        )
        drawCircle(color = accent.copy(alpha = 0.25f * alpha), radius = r * 0.55f, center = center)
    }
}

/**
 * Pastille d'enregistrement (retour d'essai : « logo enregistrer »). Le dessin s'enregistre tout seul à chaque trait :
 * la pastille le montre (point qui pulse pendant l'écriture, coche ensuite). Un appui force un point de sauvegarde
 * complet et le confirme.
 */
@Composable
fun SaveIndicator(
    changeTick: () -> Int,
    onSaveNow: () -> Unit,
    contentDescription: String,
    modifier: Modifier = Modifier,
) {
    var saving by remember { mutableStateOf(false) }
    val pulse = remember { Animatable(0f) }
    // Lu par snapshotFlow : la fin d'un trait n'oblige pas l'écran entier à se recomposer.
    LaunchedEffect(Unit) {
        androidx.compose.runtime.snapshotFlow { changeTick() }
            .drop(1)
            .collectLatest {
                saving = true
                pulse.snapTo(0f)
                pulse.animateTo(1f, tween(650))
                saving = false
            }
    }
    val tint = if (saving) EsquisseColors.StudioAccent else EsquisseColors.StudioMutedLight
    androidx.compose.material3.IconButton(onClick = onSaveNow, modifier = modifier.size(48.dp)) {
        Box(contentAlignment = Alignment.Center) {
            Icon(
                androidx.compose.material.icons.Icons.Default.Save,
                contentDescription = contentDescription,
                tint = tint,
                modifier = Modifier
                    .size(22.dp)
                    .graphicsLayer {
                        val k = if (saving) 1f + 0.12f * kotlin.math.sin(pulse.value * kotlin.math.PI.toFloat()) else 1f
                        scaleX = k
                        scaleY = k
                    },
            )
            if (!saving) {
                Box(
                    contentAlignment = Alignment.Center,
                    modifier = Modifier
                        .align(Alignment.BottomEnd)
                        .size(11.dp)
                        .clip(CircleShape)
                        .background(Color(0xFF8FD19E)),
                ) {
                    Icon(Icons.Default.Check, null, tint = Color(0xFF1E1E20), modifier = Modifier.size(9.dp))
                }
            }
        }
    }
}
