package fr.pilmil.esquisse.ui

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.gestures.detectDragGestures
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Slider
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.input.pointer.PointerEventType
import androidx.compose.ui.input.pointer.PointerType
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.semantics.stateDescription
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.input.PressureCurve
import kotlin.math.roundToInt

/**
 * Éditeur de la courbe de pression du stylet : graphe à point central déplaçable, préréglages, bornes min/max,
 * réinitialisation et zone d'essai. Le point déplacé est validé au relâchement (une seule écriture de préférence).
 */
@OptIn(ExperimentalLayoutApi::class)
@Composable
fun PressureCurveEditor(
    curve: PressureCurve,
    onCurveChange: (PressureCurve) -> Unit,
    modifier: Modifier = Modifier,
) {
    // L’aperçu reste local pendant un réglage et jusqu’à la mise à jour de la préférence.
    var draft by remember { mutableStateOf<PressureCurve?>(null) }
    var dragging by remember { mutableStateOf(false) }
    var showPreciseControls by rememberSaveable { mutableStateOf(false) }
    LaunchedEffect(curve) {
        if (!dragging) draft = null
    }
    val shown = draft ?: curve
    val latestCurve by rememberUpdatedState(curve)
    val latestOnChange by rememberUpdatedState(onCurveChange)
    val sliderColors = studioSliderColors()

    fun preview(updated: PressureCurve) {
        dragging = true
        draft = updated
    }

    fun commitDraft() {
        dragging = false
        val updated = draft ?: return
        if (updated == latestCurve) draft = null else latestOnChange(updated)
    }

    fun selectPreset(preset: PressureCurve) {
        draft = preset
        commitDraft()
    }

    Column(verticalArrangement = Arrangement.spacedBy(6.dp), modifier = modifier) {
        FlowRow(
            horizontalArrangement = Arrangement.spacedBy(6.dp),
            verticalArrangement = Arrangement.spacedBy(4.dp),
        ) {
            AtelierChip(stringResource(R.string.pressure_preset_soft), shown == PressureCurve.SOFT) {
                selectPreset(PressureCurve.SOFT)
            }
            AtelierChip(stringResource(R.string.pressure_preset_linear), shown == PressureCurve.LINEAR) {
                selectPreset(PressureCurve.LINEAR)
            }
            AtelierChip(stringResource(R.string.pressure_preset_firm), shown == PressureCurve.FIRM) {
                selectPreset(PressureCurve.FIRM)
            }
            AtelierChip(stringResource(R.string.pressure_reset), false) {
                selectPreset(PressureCurve.LINEAR)
            }
        }

        val gridColor = EsquisseColors.StudioBorder
        val diagonalColor = EsquisseColors.StudioMutedLight.copy(alpha = 0.35f)
        val curveColor = EsquisseColors.StudioAccent
        Canvas(
            modifier = Modifier
                .size(160.dp)
                .align(Alignment.CenterHorizontally)
                .background(EsquisseColors.StudioFloatingElevated, RoundedCornerShape(8.dp))
                .border(1.dp, EsquisseColors.StudioBorder, RoundedCornerShape(8.dp))
                .pointerInput(Unit) {
                    detectDragGestures(
                        onDragStart = { start ->
                            preview(
                                (draft ?: latestCurve).movedTo(
                                    start.x / size.width.toFloat(),
                                    1f - start.y / size.height.toFloat(),
                                ),
                            )
                        },
                        onDrag = { change, _ ->
                            change.consume()
                            preview(
                                (draft ?: latestCurve).movedTo(
                                    change.position.x / size.width.toFloat(),
                                    1f - change.position.y / size.height.toFloat(),
                                ),
                            )
                        },
                        onDragEnd = { commitDraft() },
                        onDragCancel = {
                            dragging = false
                            draft = null
                        },
                    )
                },
        ) {
            val w = size.width
            val h = size.height
            // Quadrillage 4 x 4 et diagonale de référence (courbe linéaire).
            for (i in 1..3) {
                val f = i / 4f
                drawLine(gridColor, Offset(w * f, 0f), Offset(w * f, h), strokeWidth = 1f)
                drawLine(gridColor, Offset(0f, h * f), Offset(w, h * f), strokeWidth = 1f)
            }
            drawLine(diagonalColor, Offset(0f, h), Offset(w, 0f), strokeWidth = 1.5f)

            val path = Path()
            val steps = 48
            for (i in 0..steps) {
                val p = i / steps.toFloat()
                val px = p * w
                val py = h - shown.apply(p) * h
                if (i == 0) path.moveTo(px, py) else path.lineTo(px, py)
            }
            drawPath(path, curveColor, style = Stroke(width = 3f))

            // Poignée : point de contrôle, placé là où la courbe le traverse après application des bornes.
            val handleP = shown.rawPressureAt(shown.x)
            drawCircle(curveColor, radius = 9.dp.toPx(), center = Offset(handleP * w, h - shown.y * h))
        }

        TextButton(onClick = { showPreciseControls = !showPreciseControls }) {
            Text(
                stringResource(
                    if (showPreciseControls) R.string.ux_e_hide_precise else R.string.ux_e_show_precise,
                ),
            )
        }
        if (showPreciseControls) {
            PressureSlider(
                label = stringResource(R.string.ux_e_input_control),
                value = shown.rawPressureAt(shown.x),
                range = shown.rawPressureAt(PressureCurve.CONTROL_MIN)..shown.rawPressureAt(PressureCurve.CONTROL_MAX),
                colors = sliderColors,
                onChange = {
                    val current = draft ?: latestCurve
                    preview(current.movedTo(it, current.y))
                },
                onChangeFinished = { commitDraft() },
            )
            PressureSlider(
                label = stringResource(R.string.ux_e_output_control),
                value = shown.y,
                range = PressureCurve.CONTROL_MIN..PressureCurve.CONTROL_MAX,
                colors = sliderColors,
                onChange = {
                    val current = draft ?: latestCurve
                    preview(current.movedTo(current.rawPressureAt(current.x), it))
                },
                onChangeFinished = { commitDraft() },
            )
        }

        PressureSlider(
            label = stringResource(R.string.pressure_min_label),
            value = shown.minP,
            range = 0f..PressureCurve.MIN_BOUND_MAX,
            colors = sliderColors,
            onChange = { preview((draft ?: latestCurve).withBounds(it, shown.maxP)) },
            onChangeFinished = { commitDraft() },
        )
        PressureSlider(
            label = stringResource(R.string.pressure_max_label),
            value = shown.maxP,
            range = PressureCurve.MAX_BOUND_MIN..1f,
            colors = sliderColors,
            onChange = { preview((draft ?: latestCurve).withBounds(shown.minP, it)) },
            onChangeFinished = { commitDraft() },
        )

        PressureTestZone(curve = shown)
    }
}

/** Déplace le point de contrôle vers la position (pression brute [pRaw], sortie [out]) du graphe. */
private fun PressureCurve.movedTo(pRaw: Float, out: Float): PressureCurve =
    withControl((pRaw - minP) / (maxP - minP), out)

private fun PressureCurve.rawPressureAt(controlX: Float): Float = minP + controlX * (maxP - minP)

@Composable
private fun PressureSlider(
    label: String,
    value: Float,
    range: ClosedFloatingPointRange<Float>,
    colors: androidx.compose.material3.SliderColors,
    onChange: (Float) -> Unit,
    onChangeFinished: () -> Unit,
) {
    val percentage = stringResource(R.string.pressure_pct_fmt, (value * 100f).roundToInt())
    Row(horizontalArrangement = Arrangement.spacedBy(8.dp), modifier = Modifier.fillMaxWidth()) {
        Text(label, color = EsquisseColors.StudioPaperDefault, fontSize = 12.sp, modifier = Modifier.weight(1f))
        Text(percentage, color = EsquisseColors.StudioAccent, fontSize = 12.sp)
    }
    Slider(
        value = value,
        onValueChange = onChange,
        onValueChangeFinished = onChangeFinished,
        valueRange = range,
        colors = colors,
        modifier = Modifier.semantics {
            contentDescription = label
            stateDescription = percentage
        },
    )
}

/** Zone d'essai : une jauge montre la pression brute du stylet (trait fin) et la pression corrigée (remplissage). */
@Composable
private fun PressureTestZone(curve: PressureCurve) {
    var raw by remember { mutableFloatStateOf(0f) }
    var active by remember { mutableStateOf(false) }
    val barColor = EsquisseColors.StudioAccent
    val markColor = EsquisseColors.StudioPaperDefault
    Column(verticalArrangement = Arrangement.spacedBy(4.dp)) {
        Text(stringResource(R.string.pressure_test_hint), color = EsquisseColors.StudioMutedLight, fontSize = 11.sp)
        Box(
            contentAlignment = Alignment.Center,
            modifier = Modifier
                .fillMaxWidth()
                .height(48.dp)
                .background(EsquisseColors.StudioFloatingElevated, RoundedCornerShape(8.dp))
                .border(1.dp, EsquisseColors.StudioBorder, RoundedCornerShape(8.dp))
                .pointerInput(Unit) {
                    awaitPointerEventScope {
                        while (true) {
                            val event = awaitPointerEvent()
                            val change = event.changes.firstOrNull() ?: continue
                            val isStylus = change.type == PointerType.Stylus || change.type == PointerType.Eraser
                            val ended = event.type == PointerEventType.Release || event.type == PointerEventType.Exit
                            if (isStylus && change.pressed && !ended) {
                                raw = change.pressure.coerceIn(0f, 1f)
                                active = true
                            } else {
                                active = false
                            }
                        }
                    }
                },
        ) {
            Canvas(modifier = Modifier.fillMaxWidth().height(48.dp)) {
                if (active) {
                    drawRect(barColor.copy(alpha = 0.55f), size = Size(size.width * curve.apply(raw), size.height))
                    drawLine(markColor, Offset(size.width * raw, 0f), Offset(size.width * raw, size.height), strokeWidth = 3f)
                }
            }
            if (!active) {
                Text(stringResource(R.string.pressure_test_idle), color = EsquisseColors.StudioMutedLight, fontSize = 11.sp)
            }
        }
    }
}
