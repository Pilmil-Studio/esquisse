package fr.pilmil.esquisse.ui

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.gestures.detectDragGestures
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Slider
import androidx.compose.material3.SliderDefaults
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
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
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.input.PressureCurve
import kotlin.math.roundToInt

/**
 * Éditeur de la courbe de pression du stylet : graphe à point central déplaçable, préréglages, bornes min/max,
 * réinitialisation et zone d'essai. Le point déplacé est validé au relâchement (une seule écriture de préférence).
 */
@Composable
fun PressureCurveEditor(
    curve: PressureCurve,
    onCurveChange: (PressureCurve) -> Unit,
    modifier: Modifier = Modifier,
) {
    // Courbe en cours de glissement : affichée à la place de [curve] jusqu'à ce que la préférence la rattrape.
    var draft by remember { mutableStateOf<PressureCurve?>(null) }
    var dragging by remember { mutableStateOf(false) }
    LaunchedEffect(curve) {
        if (!dragging) draft = null
    }
    val shown = draft ?: curve
    val latestCurve by rememberUpdatedState(curve)
    val latestOnChange by rememberUpdatedState(onCurveChange)
    val sliderColors = SliderDefaults.colors(
        thumbColor = EsquisseColors.StudioAccent,
        activeTrackColor = EsquisseColors.StudioAccent,
    )

    Column(verticalArrangement = Arrangement.spacedBy(6.dp), modifier = modifier) {
        Row(horizontalArrangement = Arrangement.spacedBy(6.dp), verticalAlignment = Alignment.CenterVertically) {
            AtelierChip(stringResource(R.string.pressure_preset_soft), curve == PressureCurve.SOFT) {
                onCurveChange(PressureCurve.SOFT)
            }
            AtelierChip(stringResource(R.string.pressure_preset_linear), curve == PressureCurve.LINEAR) {
                onCurveChange(PressureCurve.LINEAR)
            }
            AtelierChip(stringResource(R.string.pressure_preset_firm), curve == PressureCurve.FIRM) {
                onCurveChange(PressureCurve.FIRM)
            }
            AtelierChip(stringResource(R.string.pressure_reset), false) {
                onCurveChange(PressureCurve.LINEAR)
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
                            dragging = true
                            draft = (draft ?: latestCurve).movedTo(
                                start.x / size.width.toFloat(),
                                1f - start.y / size.height.toFloat(),
                            )
                        },
                        onDrag = { change, _ ->
                            change.consume()
                            draft = (draft ?: latestCurve).movedTo(
                                change.position.x / size.width.toFloat(),
                                1f - change.position.y / size.height.toFloat(),
                            )
                        },
                        onDragEnd = {
                            dragging = false
                            draft?.let(latestOnChange)
                        },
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
            val handleP = shown.minP + shown.x * (shown.maxP - shown.minP)
            drawCircle(curveColor, radius = 9.dp.toPx(), center = Offset(handleP * w, h - shown.y * h))
        }

        PressureBoundRow(
            label = stringResource(R.string.pressure_min_label),
            value = curve.minP,
            range = 0f..PressureCurve.MIN_BOUND_MAX,
            colors = sliderColors,
            onChange = { onCurveChange(curve.withBounds(it, curve.maxP)) },
        )
        PressureBoundRow(
            label = stringResource(R.string.pressure_max_label),
            value = curve.maxP,
            range = PressureCurve.MAX_BOUND_MIN..1f,
            colors = sliderColors,
            onChange = { onCurveChange(curve.withBounds(curve.minP, it)) },
        )

        PressureTestZone(curve = shown)
    }
}

/** Déplace le point de contrôle vers la position (pression brute [pRaw], sortie [out]) du graphe. */
private fun PressureCurve.movedTo(pRaw: Float, out: Float): PressureCurve =
    withControl((pRaw - minP) / (maxP - minP), out)

@Composable
private fun PressureBoundRow(
    label: String,
    value: Float,
    range: ClosedFloatingPointRange<Float>,
    colors: androidx.compose.material3.SliderColors,
    onChange: (Float) -> Unit,
) {
    Row(horizontalArrangement = Arrangement.SpaceBetween, modifier = Modifier.fillMaxWidth()) {
        Text(label, color = EsquisseColors.StudioPaperDefault, fontSize = 12.sp)
        Text("${(value * 100f).roundToInt()} %", color = EsquisseColors.StudioAccent, fontSize = 12.sp)
    }
    Slider(value = value, onValueChange = onChange, valueRange = range, colors = colors)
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
