package fr.pilmil.esquisse.ui

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.material3.FilterChip
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.heading
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.brush.BrushDynamicsProfile
import fr.pilmil.esquisse.engine.BrushDynamics
import kotlin.math.roundToInt

private val DUAL_TIP_CHOICES = listOf(
    -1 to R.string.brush_dual_tip_none,
    0 to R.string.brush_tip_circle,
    1 to R.string.brush_tip_flat,
    2 to R.string.brush_tip_square,
    3 to R.string.brush_editor_dry_tip,
)

/** Traits distinctifs d'une brosse, en clair ; une réponse neutre n'est pas citée. */
@Composable
internal fun brushDynamicsLines(profile: BrushDynamicsProfile): List<String> {
    fun pct(v: Float) = (v * 100f).roundToInt()
    return buildList {
        if (profile.pressureGamma < 0.98f) add(stringResource(R.string.brush_profile_pressure_light))
        if (profile.pressureGamma > 1.02f) add(stringResource(R.string.brush_profile_pressure_firm))
        // Même échelle que le curseur « Réaction à la vitesse ».
        add(stringResource(R.string.brush_profile_speed, pct(((profile.velocityResponse - 0.1f) / 1.4f).coerceIn(0f, 1f))))
        if (profile.tiltResponse > 0f) add(stringResource(R.string.brush_profile_tilt, pct(profile.tiltResponse)))
        if (profile.hasColorJitter) add(stringResource(R.string.brush_profile_color_jitter))
        if (profile.contourNoise > 0f) add(stringResource(R.string.brush_profile_contour, pct(profile.contourNoise)))
        profile.dualTip?.let { add(stringResource(R.string.brush_profile_dual_tip, pct(it.strength))) }
    }
}

/** Résumé lisible de la dynamique, tenu à jour pendant le réglage. */
@Composable
internal fun BrushDynamicsSummary(profile: BrushDynamicsProfile, modifier: Modifier = Modifier) {
    Text(
        brushDynamicsLines(profile).joinToString(" · "),
        color = EsquisseColors.StudioMutedLight,
        fontSize = 12.sp,
        lineHeight = 16.sp,
        modifier = modifier,
    )
}

/** Réglages de dynamique étendue d'une brosse personnelle : jitters de couleur, contour, double pointe, pression. */
@OptIn(ExperimentalLayoutApi::class)
@Composable
internal fun BrushDynamicsSection(dynamics: BrushDynamics, onChange: (BrushDynamics) -> Unit) {
    Column(verticalArrangement = Arrangement.spacedBy(4.dp)) {
        Text(
            stringResource(R.string.brush_dynamics_extra_section),
            color = EsquisseColors.StudioAccent,
            fontSize = 12.sp,
            fontWeight = FontWeight.SemiBold,
            modifier = Modifier.padding(top = 4.dp).semantics { heading() },
        )
        PercentBrushSlider(R.string.brush_jitter_hue, dynamics.hueJitter) { onChange(dynamics.copy(hueJitter = it)) }
        PercentBrushSlider(R.string.brush_jitter_sat, dynamics.satJitter) { onChange(dynamics.copy(satJitter = it)) }
        PercentBrushSlider(R.string.brush_jitter_light, dynamics.lightJitter) { onChange(dynamics.copy(lightJitter = it)) }
        BrushColourSection(dynamics, onChange)
        PercentBrushSlider(R.string.brush_jitter_opacity, dynamics.opacityJitter) {
            onChange(dynamics.copy(opacityJitter = it))
        }
        PercentBrushSlider(R.string.brush_contour_noise, dynamics.contourNoise) { onChange(dynamics.copy(contourNoise = it)) }
        PercentBrushSlider(R.string.brush_lift_taper, dynamics.liftTaper) { onChange(dynamics.copy(liftTaper = it)) }
        BrushToggle(R.string.brush_spectral_mix, dynamics.spectralMix) { onChange(dynamics.copy(spectralMix = it)) }
        BrushToggle(R.string.brush_dry_build_up, dynamics.dryAccumulation) { onChange(dynamics.copy(dryAccumulation = it)) }
        BrushToggle(R.string.brush_wet_evolve, dynamics.wetEvolve) { onChange(dynamics.copy(wetEvolve = it)) }
        Text(stringResource(R.string.brush_dual_tip), color = EsquisseColors.StudioPaperDefault, fontSize = 13.sp)
        DUAL_TIP_CHOICES.chunked(3).forEach { choices ->
            FlowRow(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                choices.forEach { (shape, label) ->
                    FilterChip(
                        selected = dynamics.dualTipShape == shape,
                        onClick = { onChange(dynamics.copy(dualTipShape = shape)) },
                        label = { Text(stringResource(label)) },
                        colors = studioFilterChipColors(),
                        modifier = Modifier.heightIn(min = 48.dp),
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
            DualGrainSliders(dynamics, onChange)
        }
        LabeledBrushSlider(
            label = stringResource(R.string.brush_pressure_gamma),
            valueText = "%.2f".format(dynamics.pressureGamma),
            value = dynamics.pressureGamma,
            range = BrushDynamics.GAMMA_MIN..BrushDynamics.GAMMA_MAX,
            onValueChange = { onChange(dynamics.copy(pressureGamma = it)) },
        )
        if (dynamics.bitmapTipId >= 0) {
            Text(stringResource(R.string.brush_bitmap_tip_note), color = EsquisseColors.StudioMutedLight, fontSize = 12.sp)
        }
    }
}

@Composable
private fun BrushToggle(label: Int, checked: Boolean, onChange: (Boolean) -> Unit) {
    FilterChip(
        selected = checked,
        onClick = { onChange(!checked) },
        label = { Text(stringResource(label)) },
        colors = studioFilterChipColors(),
        modifier = Modifier.heightIn(min = 48.dp),
    )
}

@Composable
internal fun PercentBrushSlider(label: Int, value: Float, onChange: (Float) -> Unit) {
    LabeledBrushSlider(
        label = stringResource(label),
        valueText = "${(value * 100f).roundToInt()} %",
        value = value,
        range = 0f..1f,
        onValueChange = onChange,
    )
}
