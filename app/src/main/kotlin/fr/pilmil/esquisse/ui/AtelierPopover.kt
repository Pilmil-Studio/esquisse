package fr.pilmil.esquisse.ui

import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Slider
import androidx.compose.material3.SliderDefaults
import androidx.compose.material3.Surface
import androidx.compose.material3.Switch
import androidx.compose.material3.SwitchDefaults
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.prefs.Handedness
import kotlin.math.roundToInt

/**
 * Popover Atelier : n'affiche que les entrées actives et fonctionnelles dès maintenant.
 */
@Composable
fun AtelierPopover(
    stylusOnlyMode: Boolean,
    palmThresholdMm: Float,
    handedness: Handedness,
    onToggleStylusOnly: (Boolean) -> Unit,
    onPalmThresholdChange: (Float) -> Unit,
    onChangeHandedness: (Handedness) -> Unit,
    onStartFreeSketch: (minutes: Int) -> Unit,
    onResetView: () -> Unit,
    onReplayGestures: () -> Unit,
    modifier: Modifier = Modifier,
) {
    Surface(
        color = EsquisseColors.StudioFloatingBg,
        shape = RoundedCornerShape(20.dp),
        tonalElevation = 6.dp,
        modifier = modifier
            .width(310.dp)
            .border(1.dp, EsquisseColors.StudioBorder, RoundedCornerShape(20.dp)),
    ) {
        Column(
            verticalArrangement = Arrangement.spacedBy(10.dp),
            modifier = Modifier.padding(14.dp),
        ) {
            Text(
                text = stringResource(R.string.free_sketch_title),
                color = EsquisseColors.StudioPaperDefault,
                fontSize = 13.sp,
                fontWeight = FontWeight.SemiBold,
            )
            Text(
                text = stringResource(R.string.free_sketch_desc),
                color = EsquisseColors.StudioMutedLight,
                fontSize = 11.sp,
            )
            Row(
                horizontalArrangement = Arrangement.spacedBy(8.dp),
                modifier = Modifier.fillMaxWidth(),
            ) {
                listOf(2, 3, 5).forEach { minutes ->
                    Box(
                        contentAlignment = Alignment.Center,
                        modifier = Modifier
                            .weight(1f)
                            .height(42.dp)
                            .clip(RoundedCornerShape(12.dp))
                            .background(EsquisseColors.StudioFloatingElevated)
                            .border(1.dp, EsquisseColors.StudioBorder, RoundedCornerShape(12.dp))
                            .clickable(role = Role.Button) { onStartFreeSketch(minutes) },
                    ) {
                        Text(
                            text = stringResource(R.string.free_sketch_minutes_fmt, minutes),
                            color = EsquisseColors.StudioAccent,
                            fontSize = 13.sp,
                            fontWeight = FontWeight.Medium,
                        )
                    }
                }
            }

            HorizontalDivider(color = EsquisseColors.StudioBorder)

            Row(
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.SpaceBetween,
                modifier = Modifier.fillMaxWidth(),
            ) {
                Column(modifier = Modifier.weight(1f)) {
                    Text(
                        text = stringResource(R.string.stylus_only_title),
                        color = EsquisseColors.StudioPaperDefault,
                        fontSize = 13.sp,
                    )
                    Text(
                        text = stringResource(R.string.stylus_only_desc),
                        color = EsquisseColors.StudioMutedLight,
                        fontSize = 11.sp,
                    )
                }
                Spacer(modifier = Modifier.width(8.dp))
                Switch(
                    checked = stylusOnlyMode,
                    onCheckedChange = onToggleStylusOnly,
                    colors = SwitchDefaults.colors(
                        checkedThumbColor = EsquisseColors.StationeryInk,
                        checkedTrackColor = EsquisseColors.StudioAccent,
                    ),
                )
            }

            Column(modifier = Modifier.fillMaxWidth()) {
                val displayMm = ((palmThresholdMm * 10f).roundToInt() / 10f)
                Row(
                    horizontalArrangement = Arrangement.SpaceBetween,
                    modifier = Modifier.fillMaxWidth(),
                ) {
                    Text(
                        text = stringResource(R.string.palm_threshold_label),
                        color = EsquisseColors.StudioPaperDefault,
                        fontSize = 12.sp,
                    )
                    Text(
                        text = "$displayMm mm",
                        color = EsquisseColors.StudioAccent,
                        fontSize = 12.sp,
                        fontWeight = FontWeight.Medium,
                    )
                }
                Slider(
                    value = palmThresholdMm,
                    onValueChange = onPalmThresholdChange,
                    valueRange = 2.0f..6.5f,
                    colors = SliderDefaults.colors(
                        thumbColor = EsquisseColors.StudioAccent,
                        activeTrackColor = EsquisseColors.StudioAccent,
                    ),
                )
            }

            Row(
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.SpaceBetween,
                modifier = Modifier.fillMaxWidth(),
            ) {
                Text(
                    text = stringResource(R.string.sliders_side_label),
                    color = EsquisseColors.StudioPaperDefault,
                    fontSize = 12.sp,
                )
                Row(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                    AtelierChip(
                        label = stringResource(R.string.hand_right_short),
                        selected = handedness == Handedness.RIGHT_HANDED,
                        onClick = { onChangeHandedness(Handedness.RIGHT_HANDED) },
                    )
                    AtelierChip(
                        label = stringResource(R.string.hand_left_short),
                        selected = handedness == Handedness.LEFT_HANDED,
                        onClick = { onChangeHandedness(Handedness.LEFT_HANDED) },
                    )
                }
            }

            HorizontalDivider(color = EsquisseColors.StudioBorder)

            Row(
                horizontalArrangement = Arrangement.spacedBy(8.dp),
                modifier = Modifier.fillMaxWidth(),
            ) {
                Box(
                    contentAlignment = Alignment.Center,
                    modifier = Modifier
                        .weight(1f)
                        .height(44.dp)
                        .clip(RoundedCornerShape(12.dp))
                        .background(EsquisseColors.StudioFloatingElevated)
                        .clickable(role = Role.Button, onClick = onResetView),
                ) {
                    Text(
                        text = stringResource(R.string.action_reset_view),
                        color = EsquisseColors.StudioPaperDefault,
                        fontSize = 12.sp,
                    )
                }
                Box(
                    contentAlignment = Alignment.Center,
                    modifier = Modifier
                        .weight(1f)
                        .height(44.dp)
                        .clip(RoundedCornerShape(12.dp))
                        .background(EsquisseColors.StudioFloatingElevated)
                        .clickable(role = Role.Button, onClick = onReplayGestures),
                ) {
                    Text(
                        text = stringResource(R.string.help_gestures_button),
                        color = EsquisseColors.StudioAccent,
                        fontSize = 12.sp,
                    )
                }
            }
        }
    }
}

@Composable
private fun AtelierChip(
    label: String,
    selected: Boolean,
    onClick: () -> Unit,
) {
    Box(
        contentAlignment = Alignment.Center,
        modifier = Modifier
            .height(34.dp)
            .clip(RoundedCornerShape(10.dp))
            .background(if (selected) Color(0x33FFD580) else EsquisseColors.StudioFloatingElevated)
            .border(
                width = if (selected) 1.dp else 0.dp,
                color = if (selected) EsquisseColors.StudioAccent else Color.Transparent,
                shape = RoundedCornerShape(10.dp),
            )
            .clickable(role = Role.Button, onClick = onClick)
            .padding(horizontal = 10.dp),
    ) {
        Text(
            text = label,
            color = if (selected) EsquisseColors.StudioAccent else EsquisseColors.StudioMutedLight,
            fontSize = 12.sp,
        )
    }
}
