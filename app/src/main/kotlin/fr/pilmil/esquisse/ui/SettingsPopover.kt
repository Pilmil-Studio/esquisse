package fr.pilmil.esquisse.ui

import androidx.compose.foundation.border
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Slider
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.input.PressureCurve
import fr.pilmil.esquisse.prefs.Handedness
import fr.pilmil.esquisse.prefs.UserPrefsData
import kotlin.math.roundToInt

/** Petit panneau Réglages : options d'entrée (stylet, paume, corde tirée, QuickShape) et côté des curseurs. */
@Composable
fun SettingsPopover(
    stylusOnlyMode: Boolean,
    palmThresholdMm: Float,
    handedness: Handedness,
    stringPullDp: Float,
    quickShape: Boolean,
    stabilizationPct: Float,
    quickPinchReset: Boolean = false,
    shadingMode: Boolean = false,
    shadingAngleDeg: Float = UserPrefsData.DEFAULT_SHADING_ANGLE_DEG,
    pressureCurve: PressureCurve = PressureCurve.LINEAR,
    onToggleStylusOnly: (Boolean) -> Unit,
    onPalmThresholdChange: (Float) -> Unit,
    onChangeHandedness: (Handedness) -> Unit,
    onStringPullChange: (Float) -> Unit,
    onQuickShapeChange: (Boolean) -> Unit,
    onStabilizationChange: (Float) -> Unit,
    onQuickPinchResetChange: (Boolean) -> Unit = {},
    onShadingModeChange: (Boolean) -> Unit = {},
    onShadingAngleChange: (Float) -> Unit = {},
    onPressureCurveChange: (PressureCurve) -> Unit = {},
    onReplayGestures: () -> Unit,
    onShowAbout: () -> Unit = {},
    modifier: Modifier = Modifier,
) {
    val sliderColors = studioSliderColors()
    Surface(
        color = EsquisseColors.StudioFloatingBg,
        shape = RoundedCornerShape(20.dp),
        tonalElevation = 6.dp,
        modifier = modifier
            .width(330.dp)
            .border(1.dp, EsquisseColors.StudioBorder, RoundedCornerShape(20.dp)),
    ) {
        Column(
            verticalArrangement = Arrangement.spacedBy(6.dp),
            modifier = Modifier
                .heightIn(max = 460.dp)
                .verticalScroll(rememberScrollState())
                .padding(14.dp),
        ) {
            Text(
                stringResource(R.string.settings_title),
                color = EsquisseColors.StudioPaperDefault,
                fontSize = 13.sp,
                fontWeight = FontWeight.SemiBold,
            )
            SwitchRow(stringResource(R.string.stylus_only_title), stylusOnlyMode, onToggleStylusOnly)
            Text(stringResource(R.string.stylus_only_desc), color = EsquisseColors.StudioMutedLight, fontSize = 11.sp)

            val displayMm = ((palmThresholdMm * 10f).roundToInt() / 10f)
            Row(horizontalArrangement = Arrangement.SpaceBetween, modifier = Modifier.fillMaxWidth()) {
                Text(stringResource(R.string.palm_threshold_label), color = EsquisseColors.StudioPaperDefault, fontSize = 12.sp)
                Text("$displayMm mm", color = EsquisseColors.StudioAccent, fontSize = 12.sp)
            }
            Slider(value = palmThresholdMm, onValueChange = onPalmThresholdChange, valueRange = 2.0f..6.5f, colors = sliderColors)

            val stab = stabilizationPct.roundToInt()
            Row(horizontalArrangement = Arrangement.SpaceBetween, modifier = Modifier.fillMaxWidth()) {
                Text(stringResource(R.string.settings_stabilization), color = EsquisseColors.StudioPaperDefault, fontSize = 12.sp)
                Text(stringResource(R.string.settings_stabilization_fmt, stab), color = EsquisseColors.StudioAccent, fontSize = 12.sp)
            }
            Slider(value = stabilizationPct, onValueChange = { onStabilizationChange(it.roundToInt().toFloat()) }, valueRange = 0f..100f, colors = sliderColors)
            Text(stringResource(R.string.settings_stabilization_desc), color = EsquisseColors.StudioMutedLight, fontSize = 11.sp)

            val pull = stringPullDp.roundToInt()
            Row(horizontalArrangement = Arrangement.SpaceBetween, modifier = Modifier.fillMaxWidth()) {
                Text(stringResource(R.string.settings_pull), color = EsquisseColors.StudioPaperDefault, fontSize = 12.sp)
                Text(
                    if (pull == 0) stringResource(R.string.settings_pull_off) else stringResource(R.string.settings_pull_fmt, pull),
                    color = EsquisseColors.StudioAccent,
                    fontSize = 12.sp,
                )
            }
            Slider(value = stringPullDp, onValueChange = { onStringPullChange(it.roundToInt().toFloat()) }, valueRange = 0f..30f, colors = sliderColors)

            SwitchRow(stringResource(R.string.settings_quickshape), quickShape, onQuickShapeChange)
            Text(stringResource(R.string.settings_quickshape_desc), color = EsquisseColors.StudioMutedLight, fontSize = 11.sp)

            SwitchRow(stringResource(R.string.settings_shading), shadingMode, onShadingModeChange)
            Text(stringResource(R.string.settings_shading_desc), color = EsquisseColors.StudioMutedLight, fontSize = 11.sp)
            if (shadingMode) {
                val angle = shadingAngleDeg.roundToInt()
                Row(horizontalArrangement = Arrangement.SpaceBetween, modifier = Modifier.fillMaxWidth()) {
                    Text(stringResource(R.string.settings_shading_angle), color = EsquisseColors.StudioPaperDefault, fontSize = 12.sp)
                    Text(stringResource(R.string.settings_shading_angle_fmt, angle), color = EsquisseColors.StudioAccent, fontSize = 12.sp)
                }
                Slider(
                    value = shadingAngleDeg,
                    onValueChange = { onShadingAngleChange(it.roundToInt().toFloat()) },
                    valueRange = UserPrefsData.MIN_SHADING_ANGLE_DEG..UserPrefsData.MAX_SHADING_ANGLE_DEG,
                    colors = sliderColors,
                )
            }

            SwitchRow(stringResource(R.string.settings_quick_pinch_reset), quickPinchReset, onQuickPinchResetChange)

            HorizontalDivider(color = EsquisseColors.StudioBorder)
            Text(
                stringResource(R.string.pressure_curve_title),
                color = EsquisseColors.StudioPaperDefault,
                fontSize = 12.sp,
                fontWeight = FontWeight.SemiBold,
            )
            Text(stringResource(R.string.pressure_curve_desc), color = EsquisseColors.StudioMutedLight, fontSize = 11.sp)
            PressureCurveEditor(curve = pressureCurve, onCurveChange = onPressureCurveChange)

            HorizontalDivider(color = EsquisseColors.StudioBorder)
            Row(
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.SpaceBetween,
                modifier = Modifier.fillMaxWidth(),
            ) {
                Text(stringResource(R.string.sliders_side_label), color = EsquisseColors.StudioPaperDefault, fontSize = 12.sp)
                Row(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                    AtelierChip(stringResource(R.string.hand_right_short), handedness == Handedness.RIGHT_HANDED) {
                        onChangeHandedness(Handedness.RIGHT_HANDED)
                    }
                    AtelierChip(stringResource(R.string.hand_left_short), handedness == Handedness.LEFT_HANDED) {
                        onChangeHandedness(Handedness.LEFT_HANDED)
                    }
                }
            }
            Row(horizontalArrangement = Arrangement.spacedBy(6.dp), modifier = Modifier.fillMaxWidth()) {
                AtelierChip(stringResource(R.string.help_gestures_button), false, onReplayGestures)
                AtelierChip(stringResource(R.string.about_button), false, onShowAbout)
            }
        }
    }
}
