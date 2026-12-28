package fr.pilmil.esquisse.ui

import androidx.compose.ui.semantics.selected
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.ArrowDropDown
import androidx.compose.material.icons.filled.Check
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.Slider
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.pluralStringResource
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.semantics.stateDescription
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.engine.DeviceProfile
import fr.pilmil.esquisse.input.GestureArbiter
import fr.pilmil.esquisse.prefs.AppLocaleManager
import fr.pilmil.esquisse.prefs.GestureProfiles
import fr.pilmil.esquisse.prefs.Handedness
import fr.pilmil.esquisse.prefs.QuickGesture
import fr.pilmil.esquisse.prefs.QuickMenuAction
import fr.pilmil.esquisse.prefs.UserPrefsData
import kotlin.math.roundToInt

/** Rubriques du panneau Réglages. */
private enum class SettingsTab(val titleRes: Int) {
    DRAWING(R.string.ux_f_tab_drawing),
    GESTURES(R.string.ux_f_tab_gestures),
    INTERFACE(R.string.ux_f_tab_interface),
}

/** États affichés dans les en-têtes repliés. */
internal object SettingsSummary {
    fun activeGestures(bindings: Map<QuickGesture, QuickMenuAction?>): Int = QuickGesture.entries.count { bindings[it] != null }

    fun palmMm(thresholdMm: Float): String = ((thresholdMm * 10f).roundToInt() / 10f).toString()
}

/**
 * Petit panneau Réglages en trois rubriques : Dessin (tracé et profils), Gestes (entrée tactile et raccourcis),
 * Interface (côté des curseurs, langue, profil matériel). Chaque rubrique est faite de sections repliées dont l'en-tête
 * résume l'état. Langue et latéralité restent globales.
 */
@OptIn(ExperimentalLayoutApi::class)
@Composable
fun SettingsPopover(
    stylusOnlyMode: Boolean,
    palmThresholdMm: Float,
    handedness: Handedness,
    stringPullDp: Float,
    quickShape: Boolean,
    gestureProfiles: GestureProfiles,
    pressureAvailable: Boolean,
    quickPinchReset: Boolean = false,
    shadingMode: Boolean = false,
    shadingAngleDeg: Float = UserPrefsData.DEFAULT_SHADING_ANGLE_DEG,
    showHoverCursor: Boolean = true,
    onToggleStylusOnly: (Boolean) -> Unit,
    onPalmThresholdChange: (Float) -> Unit,
    onChangeHandedness: (Handedness) -> Unit,
    onStringPullChange: (Float) -> Unit,
    onQuickShapeChange: (Boolean) -> Unit,
    onGestureProfilesChange: (GestureProfiles) -> Unit,
    onQuickPinchResetChange: (Boolean) -> Unit = {},
    onShadingModeChange: (Boolean) -> Unit = {},
    onShadingAngleChange: (Float) -> Unit = {},
    onShowHoverCursorChange: (Boolean) -> Unit = {},
    onReplayGestures: () -> Unit,
    quickGestures: Map<QuickGesture, QuickMenuAction?> =
        QuickGesture.DEFAULTS,
    onQuickGestureChange: (QuickGesture, QuickMenuAction?) -> Unit = { _, _ -> },
    onResetTips: () -> Unit = {},
    quickMenuTipEnabled: Boolean = true,
    onQuickMenuTipChange: (Boolean) -> Unit = {},
    onShowGuide: () -> Unit = {},
    onShowAbout: () -> Unit = {},
    onShowArtistIdentity: (() -> Unit)? = null,
    onShowVerifyArtwork: (() -> Unit)? = null,
    modifier: Modifier = Modifier,
) {
    var tab by rememberSaveable { mutableStateOf(SettingsTab.DRAWING) }
    Surface(
        color = EsquisseColors.StudioFloatingBg,
        shape = RoundedCornerShape(20.dp),
        tonalElevation = 6.dp,
        modifier = modifier.studioPanel(330.dp, RoundedCornerShape(20.dp)),
    ) {
        Column(
            verticalArrangement = Arrangement.spacedBy(6.dp),
            modifier = Modifier
                .studioPanelHeight(460.dp)
                .verticalScroll(rememberScrollState())
                .padding(14.dp),
        ) {
            if (!LocalPanelInSheet.current) SectionTitle(stringResource(R.string.settings_title))
            FlowRow(
                horizontalArrangement = Arrangement.spacedBy(6.dp),
                verticalArrangement = Arrangement.spacedBy(6.dp),
                modifier = Modifier.fillMaxWidth(),
            ) {
                SettingsTab.entries.forEach { t ->
                    AtelierChoiceChip(stringResource(t.titleRes), tab == t) { tab = t }
                }
            }
            HorizontalDivider(color = EsquisseColors.StudioBorder)

            val on = stringResource(R.string.state_on)
            val off = stringResource(R.string.state_off)
            when (tab) {
                SettingsTab.DRAWING -> {
                    CollapsibleSection(
                        title = stringResource(R.string.ux_f_profiles_title),
                        summary = stringResource(
                            R.string.ux_f_active_fmt,
                            gestureProfiles.effectiveFor(false).name,
                            gestureProfiles.effectiveFor(true).name,
                        ),
                        stateKey = "profiles",
                    ) { GestureProfilePanel(gestureProfiles, pressureAvailable, onGestureProfilesChange) }

                    val pull = stringPullDp.roundToInt()
                    val pullText = if (pull == 0) stringResource(R.string.settings_pull_off) else stringResource(R.string.settings_pull_fmt, pull)
                    CollapsibleSection(stringResource(R.string.settings_pull), pullText, "pull") {
                        SettingSlider(
                            label = stringResource(R.string.settings_pull),
                            valueText = pullText,
                            value = stringPullDp,
                            range = 0f..30f,
                            onChange = { onStringPullChange(it.roundToInt().toFloat()) },
                        )
                    }

                    CollapsibleSection(
                        stringResource(R.string.settings_section_shapes),
                        stringResource(
                            R.string.settings_section_shapes_summary,
                            if (quickShape) on else off,
                            if (shadingMode) on else off,
                        ),
                        "shapes",
                    ) {
                        SwitchRow(stringResource(R.string.settings_quickshape), quickShape, onChange = onQuickShapeChange)
                        SettingNote(stringResource(R.string.settings_quickshape_desc))
                        SwitchRow(stringResource(R.string.settings_shading), shadingMode, onChange = onShadingModeChange)
                        SettingNote(stringResource(R.string.settings_shading_desc))
                        if (shadingMode) {
                            SettingSlider(
                                label = stringResource(R.string.settings_shading_angle),
                                valueText = stringResource(R.string.settings_shading_angle_fmt, shadingAngleDeg.roundToInt()),
                                value = shadingAngleDeg,
                                range = UserPrefsData.MIN_SHADING_ANGLE_DEG..UserPrefsData.MAX_SHADING_ANGLE_DEG,
                                onChange = { onShadingAngleChange(it.roundToInt().toFloat()) },
                            )
                        }
                    }
                }

                SettingsTab.GESTURES -> {
                    val palmText = stringResource(R.string.palm_threshold_mm_fmt, SettingsSummary.palmMm(palmThresholdMm))
                    CollapsibleSection(
                        stringResource(R.string.settings_section_input),
                        stringResource(R.string.settings_section_input_summary, if (stylusOnlyMode) on else off, palmText),
                        "input",
                    ) {
                        SwitchRow(stringResource(R.string.stylus_only_title), stylusOnlyMode, onChange = onToggleStylusOnly)
                        SettingNote(stringResource(R.string.stylus_only_desc))
                        SwitchRow(stringResource(R.string.ux_plaisir_hover_cursor_label), showHoverCursor, onChange = onShowHoverCursorChange)
                        SettingNote(stringResource(R.string.ux_plaisir_hover_cursor_desc))
                        SettingSlider(
                            label = stringResource(R.string.palm_threshold_label),
                            valueText = palmText,
                            value = palmThresholdMm,
                            range = GestureArbiter.MIN_PALM_THRESHOLD_MM..GestureArbiter.MAX_PALM_THRESHOLD_MM,
                            onChange = onPalmThresholdChange,
                        )
                    }
                    val active = SettingsSummary.activeGestures(quickGestures)
                    CollapsibleSection(
                        stringResource(R.string.settings_gestures_title),
                        pluralStringResource(R.plurals.settings_gestures_summary, active, active, QuickGesture.entries.size),
                        "gestures",
                    ) {
                        QuickGestureSettings(quickGestures, onQuickGestureChange)
                        SwitchRow(stringResource(R.string.settings_quick_pinch_reset), quickPinchReset, onChange = onQuickPinchResetChange)
                    }
                    CollapsibleSection(
                        stringResource(R.string.settings_section_tips),
                        stringResource(R.string.settings_section_tips_summary, if (quickMenuTipEnabled) on else off),
                        "tips",
                    ) {
                        SwitchRow(stringResource(R.string.settings_quick_menu_tip), quickMenuTipEnabled, onChange = onQuickMenuTipChange)
                        AtelierChip(stringResource(R.string.settings_reset_tips), false, onClick = onResetTips)
                    }
                }

                SettingsTab.INTERFACE -> {
                    val rightHanded = handedness == Handedness.RIGHT_HANDED
                    CollapsibleSection(
                        stringResource(R.string.sliders_side_label),
                        stringResource(if (rightHanded) R.string.hand_right_short else R.string.hand_left_short),
                        "side",
                    ) {
                        FlowRow(horizontalArrangement = Arrangement.spacedBy(6.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
                            AtelierChoiceChip(stringResource(R.string.hand_right_short), rightHanded) {
                                onChangeHandedness(Handedness.RIGHT_HANDED)
                            }
                            AtelierChoiceChip(stringResource(R.string.hand_left_short), !rightHanded) {
                                onChangeHandedness(Handedness.LEFT_HANDED)
                            }
                        }
                    }
                    val context = LocalContext.current
                    CollapsibleSection(
                        stringResource(R.string.settings_language_label),
                        AppLocaleManager.labelForTag(
                            AppLocaleManager.getCurrentLanguageTag(context),
                            stringResource(R.string.settings_language_system),
                        ),
                        "language",
                    ) { LanguageSelectorRow() }
                    val deviceClass by DeviceProfile.resolvedClassFlow.collectAsState()
                    CollapsibleSection(
                        stringResource(R.string.hardware_title),
                        stringResource(deviceClassLabel(deviceClass)),
                        "hardware",
                    ) { HardwareProfileBlock(modifier = Modifier.padding(horizontal = 12.dp)) }
                }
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
                if (onShowArtistIdentity != null) {
                    AtelierChip(stringResource(R.string.prov_menu_artist_signature), false, onClick = onShowArtistIdentity)
                }
                if (onShowVerifyArtwork != null) {
                    AtelierChip(stringResource(R.string.prov_menu_verify_artwork), false, onClick = onShowVerifyArtwork)
                }
            }
        }
    }
}

@Composable
private fun SettingNote(text: String) {
    Text(text, color = EsquisseColors.StudioMutedLight, fontSize = 12.sp)
}

@Composable
private fun SettingSlider(
    label: String,
    valueText: String,
    value: Float,
    range: ClosedFloatingPointRange<Float>,
    onChange: (Float) -> Unit,
) {
    Column {
        Row(horizontalArrangement = Arrangement.SpaceBetween, modifier = Modifier.fillMaxWidth()) {
            Text(label, color = EsquisseColors.StudioPaperDefault, fontSize = 12.sp, modifier = Modifier.weight(1f))
            Text(valueText, color = EsquisseColors.StudioAccent, fontSize = 12.sp)
        }
        Slider(
            value = value,
            onValueChange = onChange,
            valueRange = range,
            colors = studioSliderColors(),
            modifier = Modifier.semantics {
                contentDescription = label
                stateDescription = valueText
            },
        )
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
                    .heightIn(min = 48.dp)
                    .border(1.dp, EsquisseColors.StudioOutline, RoundedCornerShape(10.dp))
                    .clickable(role = Role.DropdownList) { expanded = true },
            ) {
                Row(
                    verticalAlignment = Alignment.CenterVertically,
                    horizontalArrangement = Arrangement.spacedBy(4.dp),
                    modifier = Modifier.heightIn(min = 48.dp).padding(start = 10.dp, end = 6.dp, top = 6.dp, bottom = 6.dp),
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
                modifier = Modifier.heightIn(max = 300.dp),
            ) {
                ChoiceMenuItem(
                    label = systemLabel,
                    selected = currentTag.isEmpty(),
                    onClick = {
                        expanded = false
                        if (currentTag.isNotEmpty()) AppLocaleManager.setLanguage(context, "")
                    },
                )
                HorizontalDivider(color = EsquisseColors.StudioBorder)
                AppLocaleManager.supportedLanguages.forEach { option ->
                    ChoiceMenuItem(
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
private fun ChoiceMenuItem(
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
        modifier = Modifier.semantics { this.selected = selected },
    )
}

private fun gestureLabel(gesture: QuickGesture): Int = when (gesture) {
    QuickGesture.FOUR_FINGER_TAP -> R.string.gesture_four_tap
    QuickGesture.THREE_FINGER_SWIPE_DOWN -> R.string.gesture_three_swipe
    QuickGesture.TWO_FINGER_LONG_PRESS -> R.string.gesture_two_hold
    QuickGesture.THREE_FINGER_SWIPE_LEFT -> R.string.gesture_three_left
    QuickGesture.THREE_FINGER_SWIPE_RIGHT -> R.string.gesture_three_right
    QuickGesture.SWIPE_FROM_LAYERS_EDGE -> R.string.gesture_layers_edge
    QuickGesture.SWIPE_FROM_TOOLS_EDGE -> R.string.gesture_tools_edge
    QuickGesture.SWIPE_FROM_BOTTOM -> R.string.gesture_bottom_edge
}

/** Gestes rapides : chaque geste est lié à une action choisie dans une liste, ou désactivé. */
@Composable
private fun QuickGestureSettings(
    bindings: Map<QuickGesture, QuickMenuAction?>,
    onChange: (QuickGesture, QuickMenuAction?) -> Unit,
) {
    val choices: List<QuickMenuAction?> = listOf(null) + QuickMenuAction.entries
    SettingNote(stringResource(R.string.settings_gestures_desc))
    QuickGesture.entries.forEach { g ->
        val current = bindings[g]
        var open by remember(g) { mutableStateOf(false) }
        Row(verticalAlignment = Alignment.CenterVertically, modifier = Modifier.fillMaxWidth()) {
            Text(
                stringResource(gestureLabel(g)),
                color = EsquisseColors.StudioPaperDefault,
                fontSize = 12.sp,
                modifier = Modifier.weight(1f),
            )
            Box(modifier = Modifier.weight(1f)) {
                AtelierChip(
                    if (current == null) stringResource(R.string.gesture_off) else stringResource(quickMenuLabelRes(current)),
                    current != null,
                    modifier = Modifier.fillMaxWidth(),
                ) { open = true }
                DropdownMenu(expanded = open, onDismissRequest = { open = false }, modifier = Modifier.heightIn(max = 320.dp)) {
                    choices.forEach { choice ->
                        ChoiceMenuItem(
                            label = stringResource(if (choice == null) R.string.gesture_off else quickMenuLabelRes(choice)),
                            selected = choice == current,
                            onClick = {
                                open = false
                                onChange(g, choice)
                            },
                        )
                    }
                }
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
    SettingSlider(
        label = stringResource(R.string.settings_stabilization),
        valueText = stringResource(R.string.settings_stabilization_fmt, stabilizationPct.roundToInt()),
        value = stabilizationPct,
        range = 0f..100f,
        onChange = { onStabilizationChange(it.roundToInt().toFloat()) },
    )
    SettingNote(stringResource(R.string.settings_stabilization_desc))
    SwitchRow(stringResource(R.string.settings_quickshape), quickShape, onChange = onQuickShapeChange)
    SettingNote(stringResource(R.string.settings_quickshape_desc))
}
