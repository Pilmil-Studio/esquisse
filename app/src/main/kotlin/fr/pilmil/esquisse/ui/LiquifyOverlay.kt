package fr.pilmil.esquisse.ui

import android.os.SystemClock
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.border
import androidx.compose.foundation.gestures.detectDragGestures
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.navigationBarsPadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Slider
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.input.pointer.PointerType
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.platform.LocalView
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.heading
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.semantics.stateDescription
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.atelier.AtelierController
import fr.pilmil.esquisse.atelier.LiquifyGesture
import fr.pilmil.esquisse.atelier.PreviewThrottle
import fr.pilmil.esquisse.engine.LiquifyMode
import fr.pilmil.esquisse.input.ViewTransform
import kotlin.math.roundToInt

private const val PREVIEW_INTERVAL_MS = 16L

/** Réglages de l'outil Fluidité, gardés tant que l'écran de dessin est ouvert. */
data class LiquifySettings(
    val mode: LiquifyMode = LiquifyMode.PUSH,
    val radiusPx: Float = 72f,
    val strength: Float = 0.65f,
) {
    /** Le mode Reconstruire a besoin d'une référence en mémoire : sans elle, on revient à Pousser. */
    fun allowed(canReconstruct: Boolean): LiquifySettings =
        if (mode.needsSession && !canReconstruct) copy(mode = LiquifyMode.PUSH) else this

    companion object {
        const val MIN_RADIUS_PX = 12f
        const val MAX_RADIUS_PX = 320f
        const val MIN_STRENGTH = 0.1f
    }
}

private fun LiquifyMode.labelRes(): Int = when (this) {
    LiquifyMode.PUSH -> R.string.liquify_push
    LiquifyMode.BLOAT -> R.string.liquify_bloat
    LiquifyMode.PINCH -> R.string.liquify_pinch
    LiquifyMode.SWIRL -> R.string.liquify_swirl
    LiquifyMode.RECONSTRUCT -> R.string.liquify_reconstruct
}

/**
 * Outil Fluidité : le doigt déforme le calque actif. La session du moteur s'ouvre et se ferme avec la surimpression ;
 * elle garde l'état de départ que le mode Reconstruire fait revenir.
 */
@OptIn(ExperimentalLayoutApi::class)
@Composable
internal fun LiquifyOverlay(
    controller: AtelierController,
    settings: LiquifySettings,
    onSettings: (LiquifySettings) -> Unit,
    transform: ViewTransform,
    mirror: Boolean,
    bottomInset: Dp,
    onClose: () -> Unit,
) {
    val studio = controller.studio
    val canReconstruct = studio.liquifyCanReconstruct
    LaunchedEffect(canReconstruct, settings) {
        val allowed = settings.allowed(canReconstruct)
        if (allowed != settings) onSettings(allowed)
    }
    var finger by remember { mutableStateOf<Offset?>(null) }
    val gesture = remember { LiquifyGesture() }
    val current = rememberUpdatedState(settings)
    val view = rememberUpdatedState(transform)
    val host = LocalView.current
    val preview = remember(controller) {
        PreviewThrottle(
            minIntervalMs = PREVIEW_INTERVAL_MS,
            now = SystemClock::uptimeMillis,
            schedule = { delay, action -> host.postDelayed({ action() }, delay) },
            run = { done ->
                val s = current.value
                controller.liquifyPreview(s.mode.engineCode, s.radiusPx, s.strength, gesture, done)
            },
        )
    }
    DisposableEffect(studio, preview) {
        studio.beginLiquifySession()
        onDispose {
            // Avant de fermer la session : un rappel différé relancerait l'aperçu après elle.
            preview.close()
            studio.endLiquifySession()
        }
    }
    Box(
        modifier = Modifier
            .fillMaxSize()
            .pointerInput(mirror) {
                fun add(pos: Offset, pressure: Float) {
                    val c = view.value.screenToCanvas(if (mirror) size.width - pos.x else pos.x, pos.y)
                    gesture.add(c.x, c.y, pressure)
                }
                // La pose ne porte pas de pression : elle prend celle du premier déplacement.
                var start: Offset? = null
                detectDragGestures(
                    onDragStart = { pos ->
                        preview.reset()
                        gesture.clear()
                        start = pos
                        finger = pos
                    },
                    onDrag = { change, _ ->
                        change.consume()
                        val pressure = if (change.type == PointerType.Stylus) {
                            controller.studio.pressureCurve.apply(change.pressure)
                        } else {
                            1f
                        }
                        start?.let { add(it, pressure) }
                        start = null
                        add(change.position, pressure)
                        finger = change.position
                        preview.request()
                    },
                    onDragEnd = {
                        finger = null
                        preview.reset()
                        start?.let { add(it, 1f) }
                        start = null
                        if (gesture.count > 0) {
                            val s = current.value
                            controller.liquifyStroke(
                                s.mode.engineCode, s.radiusPx, s.strength,
                                gesture.xy(), gesture.count, gesture.pressures(),
                            )
                        }
                        gesture.clear()
                    },
                    onDragCancel = {
                        finger = null
                        preview.reset()
                        start = null
                        gesture.clear()
                        controller.studio.cancelLiquifyPreview()
                    },
                )
            },
    ) {
        Canvas(Modifier.fillMaxSize()) {
            val at = finger ?: return@Canvas
            val radius = (settings.radiusPx * transform.zoom).coerceAtLeast(8f)
            drawCircle(Color(0xAA000000), radius, at, style = Stroke(4.dp.toPx()))
            drawCircle(EsquisseColors.StudioAccent, radius, at, style = Stroke(2.dp.toPx()))
        }
        val shape = RoundedCornerShape(16.dp)
        Surface(
            color = EsquisseColors.StudioFloatingBg,
            shape = shape,
            modifier = Modifier
                .align(Alignment.BottomCenter)
                .navigationBarsPadding()
                .padding(start = 12.dp, end = 12.dp, bottom = 12.dp + bottomInset)
                .widthIn(max = 520.dp)
                .border(1.dp, EsquisseColors.StudioBorder, shape),
        ) {
            Column(
                verticalArrangement = Arrangement.spacedBy(4.dp),
                modifier = Modifier.padding(horizontal = 12.dp, vertical = 6.dp),
            ) {
                Row(verticalAlignment = Alignment.CenterVertically) {
                    Text(
                        stringResource(R.string.liquify_title),
                        color = EsquisseColors.StudioPaperDefault,
                        fontSize = 13.sp,
                        fontWeight = FontWeight.SemiBold,
                        modifier = Modifier.weight(1f).semantics { heading() },
                    )
                    TextButton(onClick = onClose) {
                        Text(stringResource(R.string.action_close), color = EsquisseColors.StudioAccent)
                    }
                }
                FlowRow(
                    horizontalArrangement = Arrangement.spacedBy(6.dp),
                    verticalArrangement = Arrangement.spacedBy(4.dp),
                    modifier = Modifier.fillMaxWidth(),
                ) {
                    LiquifyMode.entries.forEach { mode ->
                        AtelierChoiceChip(
                            stringResource(mode.labelRes()),
                            settings.mode == mode,
                            enabled = !mode.needsSession || canReconstruct,
                        ) { onSettings(settings.copy(mode = mode)) }
                    }
                }
                if (!canReconstruct) {
                    Text(
                        stringResource(R.string.liquify_reconstruct_unavailable),
                        color = EsquisseColors.StudioMutedLight,
                        fontSize = 12.sp,
                    )
                }
                val radiusText = stringResource(R.string.liquify_radius_fmt, settings.radiusPx.roundToInt())
                val strengthText = stringResource(R.string.liquify_strength_fmt, (settings.strength * 100).roundToInt())
                LiquifySlider(
                    radiusText,
                    settings.radiusPx,
                    LiquifySettings.MIN_RADIUS_PX..LiquifySettings.MAX_RADIUS_PX,
                ) { onSettings(settings.copy(radiusPx = it)) }
                LiquifySlider(strengthText, settings.strength, LiquifySettings.MIN_STRENGTH..1f) {
                    onSettings(settings.copy(strength = it))
                }
            }
        }
    }
}

@Composable
private fun LiquifySlider(text: String, value: Float, range: ClosedFloatingPointRange<Float>, onChange: (Float) -> Unit) {
    Column {
        Text(text, color = EsquisseColors.StudioPaperDefault, fontSize = 12.sp)
        Slider(
            value = value,
            onValueChange = onChange,
            valueRange = range,
            colors = studioSliderColors(),
            modifier = Modifier.heightIn(min = 48.dp).semantics {
                contentDescription = text
                stateDescription = text
            },
        )
    }
}
