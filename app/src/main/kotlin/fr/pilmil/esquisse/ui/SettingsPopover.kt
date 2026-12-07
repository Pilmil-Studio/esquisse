package fr.pilmil.esquisse.ui

import androidx.compose.animation.AnimatedVisibility
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ColumnScope
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.ArrowDropDown
import androidx.compose.material.icons.filled.Check
import androidx.compose.material.icons.filled.KeyboardArrowDown
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.Slider
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.rotate
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.semantics.stateDescription
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.input.GestureArbiter
import fr.pilmil.esquisse.input.PressureCurve
import fr.pilmil.esquisse.prefs.AppLocaleManager
import fr.pilmil.esquisse.prefs.Handedness
import fr.pilmil.esquisse.prefs.UserPrefsData
import kotlin.math.roundToInt

/** Petit panneau Réglages : options d'entrée (stylet, paume, corde tirée, QuickShape) et côté des curseurs. */
@OptIn(ExperimentalLayoutApi::class)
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
    quickGestures: Map<fr.pilmil.esquisse.prefs.QuickGesture, fr.pilmil.esquisse.prefs.QuickMenuAction?> =
        fr.pilmil.esquisse.prefs.QuickGesture.DEFAULTS,
    onQuickGestureChange: (fr.pilmil.esquisse.prefs.QuickGesture, fr.pilmil.esquisse.prefs.QuickMenuAction?) -> Unit = { _, _ -> },
    onResetTips: () -> Unit = {},
    quickMenuTipEnabled: Boolean = true,
    onQuickMenuTipChange: (Boolean) -> Unit = {},
    onShowGuide: () -> Unit = {},
    onShowAbout: () -> Unit = {},
    modifier: Modifier = Modifier,
) {
    val sliderColors = studioSliderColors()
    var openSection by rememberSaveable { mutableStateOf("input") }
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
            SettingsAccordion(
                title = stringResource(R.string.settings_title),
                open = openSection == "input",
                onToggle = { openSection = if (openSection == "input") "" else "input" },
            ) {
                SwitchRow(stringResource(R.string.stylus_only_title), stylusOnlyMode, onToggleStylusOnly)
                Text(stringResource(R.string.stylus_only_desc), color = EsquisseColors.StudioMutedLight, fontSize = 11.sp)

                val displayMm = ((palmThresholdMm * 10f).roundToInt() / 10f)
                Row(horizontalArrangement = Arrangement.SpaceBetween, modifier = Modifier.fillMaxWidth()) {
                    Text(stringResource(R.string.palm_threshold_label), color = EsquisseColors.StudioPaperDefault, fontSize = 12.sp)
                    Text(stringResource(R.string.palm_threshold_mm_fmt, displayMm.toString()), color = EsquisseColors.StudioAccent, fontSize = 12.sp)
                }
                Slider(
                    value = palmThresholdMm,
                    onValueChange = onPalmThresholdChange,
                    valueRange = GestureArbiter.MIN_PALM_THRESHOLD_MM..GestureArbiter.MAX_PALM_THRESHOLD_MM,
                    colors = sliderColors,
                )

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

                DrawingAidControls(stabilizationPct, onStabilizationChange, quickShape, onQuickShapeChange)
            }

            HorizontalDivider(color = EsquisseColors.StudioBorder)
            SettingsAccordion(
                title = stringResource(R.string.settings_gestures_title),
                open = openSection == "gestures",
                onToggle = { openSection = if (openSection == "gestures") "" else "gestures" },
            ) {
                QuickGestureSettings(quickGestures, onQuickGestureChange)
                SwitchRow(stringResource(R.string.settings_quick_menu_tip), quickMenuTipEnabled, onQuickMenuTipChange)
                AtelierChip(stringResource(R.string.settings_reset_tips), false, onClick = onResetTips)
                SwitchRow(stringResource(R.string.settings_quick_pinch_reset), quickPinchReset, onQuickPinchResetChange)
            }

            HorizontalDivider(color = EsquisseColors.StudioBorder)
            SettingsAccordion(
                title = stringResource(R.string.pressure_curve_title),
                open = openSection == "curve",
                onToggle = { openSection = if (openSection == "curve") "" else "curve" },
            ) {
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
                Text(stringResource(R.string.pressure_curve_desc), color = EsquisseColors.StudioMutedLight, fontSize = 11.sp)
                PressureCurveEditor(curve = pressureCurve, onCurveChange = onPressureCurveChange)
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
                LanguageSelectorRow()
            }

            HorizontalDivider(color = EsquisseColors.StudioBorder)
            FlowRow(
                horizontalArrangement = Arrangement.spacedBy(6.dp),
                verticalArrangement = Arrangement.spacedBy(6.dp),
                modifier = Modifier.fillMaxWidth(),
            ) {
                AtelierChip(stringResource(R.string.guide_button), false, onClick = onShowGuide)
                AtelierChip(stringResource(R.string.help_gestures_button), false, onClick = onReplayGestures)
                AtelierChip(stringResource(R.string.about_button), false, onClick = onShowAbout)
            }
        }
    }
}

@Composable
private fun SettingsAccordion(
    title: String,
    open: Boolean,
    onToggle: () -> Unit,
    content: @Composable ColumnScope.() -> Unit,
) {
    Row(
        verticalAlignment = Alignment.CenterVertically,
        modifier = Modifier
            .fillMaxWidth()
            .heightIn(min = 48.dp)
            .clickable(role = Role.Button, onClick = onToggle)
            .semantics { stateDescription = if (open) "open" else "closed" },
    ) {
        Text(
            title,
            color = EsquisseColors.StudioPaperDefault,
            fontSize = 13.sp,
            fontWeight = FontWeight.SemiBold,
            modifier = Modifier.weight(1f),
        )
        Icon(
            Icons.Default.KeyboardArrowDown,
            contentDescription = null,
            tint = EsquisseColors.StudioMutedLight,
            modifier = Modifier.size(18.dp).rotate(if (open) 180f else 0f),
        )
    }
    AnimatedVisibility(visible = open) {
        Column(verticalArrangement = Arrangement.spacedBy(6.dp), content = content)
    }
}

@Composable
private fun LanguageSelectorRow() {
    val context = LocalContext.current
    val currentTag = AppLocaleManager.getCurrentLanguageTag(context)
    val systemLabel = stringResource(R.string.settings_language_system)
    val currentLabel = AppLocaleManager.labelForTag(currentTag, systemLabel)
    var expanded by remember { mutableStateOf(false) }

    Row(
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.SpaceBetween,
        modifier = Modifier.fillMaxWidth(),
    ) {
        Text(
            stringResource(R.string.settings_language_label),
            color = EsquisseColors.StudioPaperDefault,
            fontSize = 12.sp,
        )
        Box {
            Surface(
                color = EsquisseColors.StudioFloatingElevated,
                shape = RoundedCornerShape(10.dp),
                modifier = Modifier
                    .border(1.dp, EsquisseColors.StudioBorder, RoundedCornerShape(10.dp))
                    .clickable { expanded = true },
            ) {
                Row(
                    verticalAlignment = Alignment.CenterVertically,
                    horizontalArrangement = Arrangement.spacedBy(4.dp),
                    modifier = Modifier.padding(start = 10.dp, end = 6.dp, top = 6.dp, bottom = 6.dp),
                ) {
                    Text(
                        currentLabel,
                        color = EsquisseColors.StudioPaperDefault,
                        fontSize = 12.sp,
                    )
                    Icon(
                        Icons.Default.ArrowDropDown,
                        contentDescription = null,
                        tint = EsquisseColors.StudioMutedLight,
                        modifier = Modifier.size(16.dp),
                    )
                }
            }
            DropdownMenu(
                expanded = expanded,
                onDismissRequest = { expanded = false },
                containerColor = EsquisseColors.StudioFloatingBg,
                modifier = Modifier.heightIn(max = 300.dp),
            ) {
                LanguageMenuItem(
                    label = systemLabel,
                    selected = currentTag.isEmpty(),
                    onClick = {
                        expanded = false
                        if (currentTag.isNotEmpty()) AppLocaleManager.setLanguage(context, "")
                    },
                )
                HorizontalDivider(color = EsquisseColors.StudioBorder)
                AppLocaleManager.supportedLanguages.forEach { option ->
                    LanguageMenuItem(
                        label = option.nativeLabel,
                        selected = currentTag == option.tag,
                        onClick = {
                            expanded = false
                            if (currentTag != option.tag) AppLocaleManager.setLanguage(context, option.tag)
                        },
                    )
                }
            }
        }
    }
}

@Composable
private fun LanguageMenuItem(
    label: String,
    selected: Boolean,
    onClick: () -> Unit,
) {
    DropdownMenuItem(
        text = {
            Text(
                label,
                color = if (selected) EsquisseColors.StudioAccent else EsquisseColors.StudioPaperDefault,
                fontSize = 13.sp,
                fontWeight = if (selected) FontWeight.SemiBold else FontWeight.Normal,
            )
        },
        trailingIcon = if (selected) {
            {
                Icon(
                    Icons.Default.Check,
                    contentDescription = null,
                    tint = EsquisseColors.StudioAccent,
                    modifier = Modifier.size(16.dp),
                )
            }
        } else {
            null
        },
        onClick = onClick,
    )
}

/** Gestes rapides : chaque geste lié à une action (ou désactivé) ; un appui fait défiler les choix. */
@Composable
private fun QuickGestureSettings(
    bindings: Map<fr.pilmil.esquisse.prefs.QuickGesture, fr.pilmil.esquisse.prefs.QuickMenuAction?>,
    onChange: (fr.pilmil.esquisse.prefs.QuickGesture, fr.pilmil.esquisse.prefs.QuickMenuAction?) -> Unit,
) {
    val choices: List<fr.pilmil.esquisse.prefs.QuickMenuAction?> = listOf(null) + fr.pilmil.esquisse.prefs.QuickMenuAction.entries
    Text(stringResource(R.string.settings_gestures_title), color = EsquisseColors.StudioPaperDefault, fontSize = 13.sp, fontWeight = FontWeight.SemiBold)
    Text(stringResource(R.string.settings_gestures_desc), color = EsquisseColors.StudioMutedLight, fontSize = 11.sp)
    fr.pilmil.esquisse.prefs.QuickGesture.entries.forEach { g ->
        val current = bindings[g]
        Row(verticalAlignment = Alignment.CenterVertically, modifier = Modifier.fillMaxWidth()) {
            Text(
                stringResource(
                    when (g) {
                        fr.pilmil.esquisse.prefs.QuickGesture.FOUR_FINGER_TAP -> R.string.gesture_four_tap
                        fr.pilmil.esquisse.prefs.QuickGesture.THREE_FINGER_SWIPE_DOWN -> R.string.gesture_three_swipe
                        fr.pilmil.esquisse.prefs.QuickGesture.TWO_FINGER_LONG_PRESS -> R.string.gesture_two_hold
                        fr.pilmil.esquisse.prefs.QuickGesture.THREE_FINGER_SWIPE_LEFT -> R.string.gesture_three_left
                        fr.pilmil.esquisse.prefs.QuickGesture.THREE_FINGER_SWIPE_RIGHT -> R.string.gesture_three_right
                        fr.pilmil.esquisse.prefs.QuickGesture.SWIPE_FROM_LAYERS_EDGE -> R.string.gesture_layers_edge
                        fr.pilmil.esquisse.prefs.QuickGesture.SWIPE_FROM_TOOLS_EDGE -> R.string.gesture_tools_edge
                        fr.pilmil.esquisse.prefs.QuickGesture.SWIPE_FROM_BOTTOM -> R.string.gesture_bottom_edge
                    },
                ),
                color = EsquisseColors.StudioPaperDefault,
                fontSize = 12.sp,
                modifier = Modifier.weight(1f),
            )
            AtelierChip(
                if (current == null) stringResource(R.string.gesture_off) else stringResource(quickMenuLabelRes(current)),
                current != null,
            ) {
                val i = choices.indexOf(current)
                onChange(g, choices[(i + 1) % choices.size])
            }
        }
    }
}


@Composable
internal fun DrawingAidControls(
    stabilizationPct: Float,
    onStabilizationChange: (Float) -> Unit,
    quickShape: Boolean,
    onQuickShapeChange: (Boolean) -> Unit,
) {
    val sliderColors = studioSliderColors()
    val stab = stabilizationPct.roundToInt()
    Row(horizontalArrangement = Arrangement.SpaceBetween, modifier = Modifier.fillMaxWidth()) {
        Text(stringResource(R.string.settings_stabilization), color = EsquisseColors.StudioPaperDefault, fontSize = 12.sp)
        Text(stringResource(R.string.settings_stabilization_fmt, stab), color = EsquisseColors.StudioAccent, fontSize = 12.sp)
    }
    Slider(value = stabilizationPct, onValueChange = { onStabilizationChange(it.roundToInt().toFloat()) }, valueRange = 0f..100f, colors = sliderColors)
    Text(stringResource(R.string.settings_stabilization_desc), color = EsquisseColors.StudioMutedLight, fontSize = 11.sp)

    SwitchRow(stringResource(R.string.settings_quickshape), quickShape, onQuickShapeChange)
    Text(stringResource(R.string.settings_quickshape_desc), color = EsquisseColors.StudioMutedLight, fontSize = 11.sp)
}
