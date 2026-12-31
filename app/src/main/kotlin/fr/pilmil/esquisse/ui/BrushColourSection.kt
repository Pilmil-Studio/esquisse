package fr.pilmil.esquisse.ui

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.heightIn
import androidx.compose.material3.FilterChip
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.engine.BrushDynamics
import fr.pilmil.esquisse.engine.ColorShift
import kotlin.math.roundToInt

private enum class ColourSource(val label: Int, val min: Float) {
    STROKE(R.string.brush_colour_per_stroke, 0f),
    PRESSURE(R.string.brush_colour_pressure, -1f),
    TILT(R.string.brush_colour_tilt, -1f),
    SPEED(R.string.brush_colour_speed, -1f),
    ;

    fun of(d: BrushDynamics): ColorShift = when (this) {
        STROKE -> d.strokeColor
        PRESSURE -> d.pressureColor
        TILT -> d.tiltColor
        SPEED -> d.speedColor
    }

    fun set(d: BrushDynamics, shift: ColorShift): BrushDynamics = when (this) {
        STROKE -> d.copy(strokeColor = shift)
        PRESSURE -> d.copy(pressureColor = shift)
        TILT -> d.copy(tiltColor = shift)
        SPEED -> d.copy(speedColor = shift)
    }
}

/** Ce que la couleur suit : une source à la fois à l'écran, les quatre s'additionnent sur le trait. */
@OptIn(ExperimentalLayoutApi::class)
@Composable
internal fun BrushColourSection(dynamics: BrushDynamics, onChange: (BrushDynamics) -> Unit) {
    var source by remember { mutableStateOf(ColourSource.STROKE) }
    Column(verticalArrangement = Arrangement.spacedBy(4.dp)) {
        Text(stringResource(R.string.brush_colour_source), color = EsquisseColors.StudioPaperDefault, fontSize = 13.sp)
        FlowRow(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
            ColourSource.entries.forEach { entry ->
                FilterChip(
                    selected = source == entry,
                    onClick = { source = entry },
                    label = { Text(stringResource(entry.label)) },
                    colors = studioFilterChipColors(),
                    modifier = Modifier.heightIn(min = 48.dp),
                )
            }
        }
        val shift = source.of(dynamics)
        ShiftSlider(R.string.brush_colour_hue, shift.hue, source.min) {
            onChange(source.set(dynamics, shift.copy(hue = it)))
        }
        ShiftSlider(R.string.brush_colour_sat, shift.sat, source.min) {
            onChange(source.set(dynamics, shift.copy(sat = it)))
        }
        ShiftSlider(R.string.brush_colour_light, shift.light, source.min) {
            onChange(source.set(dynamics, shift.copy(light = it)))
        }
    }
}

@Composable
private fun ShiftSlider(label: Int, value: Float, min: Float, onChange: (Float) -> Unit) {
    LabeledBrushSlider(
        label = stringResource(label),
        valueText = "${(value * 100f).roundToInt()} %",
        value = value,
        range = min..1f,
        // Près de zéro, on revient au neutre : le réglage n'est alors ni enregistré ni calculé.
        onValueChange = { onChange(if (it in -0.03f..0.03f) 0f else it) },
    )
}

@Composable
internal fun DualGrainSliders(dynamics: BrushDynamics, onChange: (BrushDynamics) -> Unit) {
    PercentBrushSlider(R.string.brush_dual_grain, dynamics.dualGrain) { onChange(dynamics.copy(dualGrain = it)) }
    if (dynamics.dualGrain > 0f) {
        LabeledBrushSlider(
            label = stringResource(R.string.brush_dual_grain_scale),
            valueText = "${(dynamics.dualGrainScale * 100f).roundToInt()} %",
            value = dynamics.dualGrainScale,
            range = BrushDynamics.DUAL_GRAIN_SCALE_MIN..BrushDynamics.DUAL_GRAIN_SCALE_MAX,
            onValueChange = { onChange(dynamics.copy(dualGrainScale = it)) },
        )
    }
}
