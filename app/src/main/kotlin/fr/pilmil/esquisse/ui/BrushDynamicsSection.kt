package fr.pilmil.esquisse.ui

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.padding
import androidx.compose.material3.FilterChip
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.engine.BrushDynamics
import kotlin.math.roundToInt

private val DUAL_TIP_CHOICES = listOf(
    -1 to R.string.brush_dual_tip_none,
    0 to R.string.brush_tip_circle,
    1 to R.string.brush_tip_flat,
    2 to R.string.brush_tip_square,
    3 to R.string.brush_editor_dry_tip,
)

/** Réglages de dynamique étendue d'une brosse personnelle : jitters de couleur, contour, double pointe, pression. */
@Composable
internal fun BrushDynamicsSection(dynamics: BrushDynamics, onChange: (BrushDynamics) -> Unit) {
    Column(verticalArrangement = Arrangement.spacedBy(4.dp)) {
        Text(
            stringResource(R.string.brush_dynamics_extra_section),
            color = EsquisseColors.StudioAccent,
            fontSize = 12.sp,
            fontWeight = FontWeight.SemiBold,
            modifier = Modifier.padding(top = 4.dp),
        )
        PercentBrushSlider(R.string.brush_jitter_hue, dynamics.hueJitter) { onChange(dynamics.copy(hueJitter = it)) }
        PercentBrushSlider(R.string.brush_jitter_sat, dynamics.satJitter) { onChange(dynamics.copy(satJitter = it)) }
        PercentBrushSlider(R.string.brush_jitter_light, dynamics.lightJitter) { onChange(dynamics.copy(lightJitter = it)) }
        PercentBrushSlider(R.string.brush_jitter_opacity, dynamics.opacityJitter) {
            onChange(dynamics.copy(opacityJitter = it))
        }
        PercentBrushSlider(R.string.brush_contour_noise, dynamics.contourNoise) { onChange(dynamics.copy(contourNoise = it)) }
        Text(stringResource(R.string.brush_dual_tip), color = EsquisseColors.StudioPaperDefault, fontSize = 13.sp)
        DUAL_TIP_CHOICES.chunked(3).forEach { choices ->
            Row(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                choices.forEach { (shape, label) ->
                    FilterChip(
                        selected = dynamics.dualTipShape == shape,
                        onClick = { onChange(dynamics.copy(dualTipShape = shape)) },
                        label = { Text(stringResource(label), maxLines = 1) },
                    )
                }
            }
        }
        if (dynamics.dualTipShape >= 0) {
            LabeledBrushSlider(
                label = stringResource(R.string.brush_dual_tip_scale),
                valueText = "${(dynamics.dualTipScale * 100f).roundToInt()} %",
                value = dynamics.dualTipScale,
                range = BrushDynamics.DUAL_SCALE_MIN..BrushDynamics.DUAL_SCALE_MAX,
                onValueChange = { onChange(dynamics.copy(dualTipScale = it)) },
            )
            PercentBrushSlider(R.string.brush_dual_tip_strength, dynamics.dualTipStrength) {
                onChange(dynamics.copy(dualTipStrength = it))
            }
        }
        LabeledBrushSlider(
            label = stringResource(R.string.brush_pressure_gamma),
            valueText = "%.2f".format(dynamics.pressureGamma),
            value = dynamics.pressureGamma,
            range = BrushDynamics.GAMMA_MIN..BrushDynamics.GAMMA_MAX,
            onValueChange = { onChange(dynamics.copy(pressureGamma = it)) },
        )
        if (dynamics.bitmapTipId >= 0) {
            Text(stringResource(R.string.brush_bitmap_tip_note), color = EsquisseColors.StudioMutedLight, fontSize = 11.sp)
        }
    }
}

@Composable
private fun PercentBrushSlider(label: Int, value: Float, onChange: (Float) -> Unit) {
    LabeledBrushSlider(
        label = stringResource(label),
        valueText = "${(value * 100f).roundToInt()} %",
        value = value,
        range = 0f..1f,
        onValueChange = onChange,
    )
}
