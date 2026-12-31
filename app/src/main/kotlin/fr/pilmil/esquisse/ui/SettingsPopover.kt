package fr.pilmil.esquisse.ui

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
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Slider
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.heading
import androidx.compose.ui.semantics.selected
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.semantics.stateDescription
import androidx.compose.ui.text.font.FontFamily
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
import java.util.Locale
import kotlin.math.roundToInt

/** États résumés dans les en-têtes fermés des 3 sections de réglages (issue #55). */
internal object SettingsSummary {
    fun activeGestures(bindings: Map<QuickGesture, QuickMenuAction?>): Int =
        QuickGesture.entries.count { bindings[it] != null }

    fun palmMm(thresholdMm: Float, locale: Locale = Locale.getDefault()): String =
        String.format(locale, "%.1f", (thresholdMm * 10f).roundToInt() / 10f)

    fun stylusSection(
        stylusOnly: Boolean,
        palmText: String,
        onText: String,
        offText: String,
        fmt: (String, String) -> String = { state, palm -> "$state · $palm" },
    ): String = fmt(if (stylusOnly) onText else offText, palmText)

    fun gesturesAidsSection(
        pullText: String,
        quickShape: Boolean,
        bindings: Map<QuickGesture, QuickMenuAction?>,
        onText: String,
        offText: String,
        fmt: (String, String, Int, Int) -> String = { pull, shape, active, total ->
            "$pull · $shape · $active/$total"
        },
    ): String = fmt(pullText, if (quickShape) onText else offText, activeGestures(bindings), QuickGesture.entries.size)

    fun interfaceSection(
        handLabel: String,
        deviceLabel: String,
        fmt: (String, String) -> String = { hand, device -> "$hand · $device" },
    ): String = fmt(handLabel, deviceLabel)
}

private val SETTINGS_CONTROL_SHAPE = RoundedCornerShape(4.dp)

/**
 * Panneau Réglages à divulgation progressive (issue #55) : trois sections repliables fermées par défaut
 * (« Stylet & paume », « Gestes & aides », « Interface & matériel ») avec un résumé d'état en monospace.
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
    quickGestures: Map<QuickGesture, QuickMenuAction?> = QuickGesture.DEFAULTS,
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
    val colors = MaterialTheme.colorScheme
    val on = stringResource(R.string.state_on)
    val off = stringResource(R.string.state_off)
    val palmText = stringResource(R.string.palm_threshold_mm_fmt, SettingsSummary.palmMm(palmThresholdMm))
    val pull = stringPullDp.roundToInt()
    val pullText = if (pull == 0) stringResource(R.string.settings_pull_off) else stringResource(R.string.settings_pull_fmt, pull)
    val rightHanded = handedness == Handedness.RIGHT_HANDED
    val handLabel = stringResource(if (rightHanded) R.string.hand_right_short else R.string.hand_left_short)
    val deviceClass by DeviceProfile.resolvedClassFlow.collectAsState()
    val deviceLabel = stringResource(deviceClassLabel(deviceClass))

    Surface(
        color = colors.surface,
        shape = SETTINGS_CONTROL_SHAPE,
        shadowElevation = 0.dp,
        tonalElevation = 0.dp,
        modifier = modifier.studioPanel(336.dp, SETTINGS_CONTROL_SHAPE),
    ) {
        Column(
            modifier = Modifier
                .studioPanelHeight(480.dp)
                .verticalScroll(rememberScrollState())
                .padding(14.dp),
        ) {
            if (!LocalPanelInSheet.current) {
                Text(
                    stringResource(R.string.settings_title),
                    color = colors.onSurface,
                    fontFamily = FontFamily.Serif,
                    fontSize = 18.sp,
                    fontWeight = FontWeight.SemiBold,
                    modifier = Modifier.padding(bottom = 8.dp).semantics { heading() },
                )
                HorizontalDivider(thickness = 1.dp, color = colors.outlineVariant)
            }

            // 1. Stylet & paume (inclut profils et courbe de pression)
            val stylusSummaryFmt = stringResource(R.string.settings_stylus_summary_fmt)
            CollapsibleSection(
                title = stringResource(R.string.settings_section_stylus_palm),
                summary = SettingsSummary.stylusSection(
                    stylusOnly = stylusOnlyMode,
                    palmText = palmText,
                    onText = on,
                    offText = off,
                    fmt = { state, palm -> String.format(Locale.getDefault(), stylusSummaryFmt, state, palm) },
                ),
                stateKey = "settings-stylus-palm",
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
                HorizontalDivider(thickness = 1.dp, color = colors.outlineVariant)
                GestureProfilePanel(gestureProfiles, pressureAvailable, onGestureProfilesChange)
            }

            // 2. Gestes & aides (corde tirée, formes, ombrage, gestes rapides, astuces)
            val gesturesSummaryFmt = stringResource(R.string.settings_gestures_aids_summary_fmt)
            CollapsibleSection(
                title = stringResource(R.string.settings_section_gestures_aids),
                summary = SettingsSummary.gesturesAidsSection(
                    pullText = pullText,
                    quickShape = quickShape,
                    bindings = quickGestures,
                    onText = on,
                    offText = off,
                    fmt = { p, q, a, t -> String.format(Locale.getDefault(), gesturesSummaryFmt, p, q, a, t) },
                ),
                stateKey = "settings-gestures-aids",
            ) {
                SettingSlider(
                    label = stringResource(R.string.settings_pull),
                    valueText = pullText,
                    value = stringPullDp,
                    range = 0f..30f,
                    onChange = { onStringPullChange(it.roundToInt().toFloat()) },
                )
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
                HorizontalDivider(thickness = 1.dp, color = colors.outlineVariant)
                QuickGestureSettings(quickGestures, onQuickGestureChange)
                SwitchRow(stringResource(R.string.settings_quick_pinch_reset), quickPinchReset, onChange = onQuickPinchResetChange)
                HorizontalDivider(thickness = 1.dp, color = colors.outlineVariant)
                SwitchRow(stringResource(R.string.settings_quick_menu_tip), quickMenuTipEnabled, onChange = onQuickMenuTipChange)
                AtelierChip(stringResource(R.string.settings_reset_tips), false, onClick = onResetTips)
            }

            // 3. Interface & matériel (latéralité, langue, profil matériel adaptatif)
            val interfaceSummaryFmt = stringResource(R.string.settings_interface_hw_summary_fmt)
            CollapsibleSection(
                title = stringResource(R.string.settings_section_interface_hw),
                summary = SettingsSummary.interfaceSection(
                    handLabel = handLabel,
                    deviceLabel = deviceLabel,
                    fmt = { hand, device -> String.format(Locale.getDefault(), interfaceSummaryFmt, hand, device) },
                ),
                stateKey = "settings-interface-hw",
            ) {
                Text(stringResource(R.string.sliders_side_label), color = colors.onSurface, fontSize = 12.sp)
                FlowRow(horizontalArrangement = Arrangement.spacedBy(6.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
                    AtelierChoiceChip(stringResource(R.string.hand_right_short), rightHanded) {
                        onChangeHandedness(Handedness.RIGHT_HANDED)
                    }
                    AtelierChoiceChip(stringResource(R.string.hand_left_short), !rightHanded) {
                        onChangeHandedness(Handedness.LEFT_HANDED)
                    }
                }
                HorizontalDivider(thickness = 1.dp, color = colors.outlineVariant)
                LanguageSelectorRow()
                HorizontalDivider(thickness = 1.dp, color = colors.outlineVariant)
                HardwareProfileBlock(
                    labelColor = colors.onSurfaceVariant,
                    valueColor = colors.onSurface,
                )
            }

            FlowRow(
                horizontalArrangement = Arrangement.spacedBy(6.dp),
                verticalArrangement = Arrangement.spacedBy(6.dp),
                modifier = Modifier.fillMaxWidth().padding(top = 10.dp),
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
    Text(text, color = MaterialTheme.colorScheme.onSurfaceVariant, fontSize = 12.sp)
}

@Composable
private fun SettingSlider(
    label: String,
    valueText: String,
    value: Float,
    range: ClosedFloatingPointRange<Float>,
    onChange: (Float) -> Unit,
) {
    val colors = MaterialTheme.colorScheme
    Column {
        Row(horizontalArrangement = Arrangement.SpaceBetween, modifier = Modifier.fillMaxWidth()) {
            Text(label, color = colors.onSurface, fontSize = 12.sp, modifier = Modifier.weight(1f))
            Text(valueText, color = colors.primary, fontFamily = FontFamily.Monospace, fontSize = 12.sp)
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
    val colors = MaterialTheme.colorScheme

    Row(
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.SpaceBetween,
        modifier = Modifier.fillMaxWidth(),
    ) {
        Text(
            stringResource(R.string.settings_language_label),
            color = colors.onSurface,
            fontSize = 12.sp,
        )
        Box {
            Surface(
                color = colors.surfaceVariant,
                shape = SETTINGS_CONTROL_SHAPE,
                shadowElevation = 0.dp,
                tonalElevation = 0.dp,
                modifier = Modifier
                    .heightIn(min = 48.dp)
                    .border(1.dp, colors.outline, SETTINGS_CONTROL_SHAPE)
                    .clickable(role = Role.DropdownList) { expanded = true },
            ) {
                Row(
                    verticalAlignment = Alignment.CenterVertically,
                    horizontalArrangement = Arrangement.spacedBy(4.dp),
                    modifier = Modifier.heightIn(min = 48.dp).padding(start = 10.dp, end = 6.dp, top = 6.dp, bottom = 6.dp),
                ) {
                    Text(
                        currentLabel,
                        color = colors.onSurface,
                        fontSize = 12.sp,
                    )
                    Icon(
                        Icons.Default.ArrowDropDown,
                        contentDescription = null,
                        tint = colors.onSurfaceVariant,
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
                HorizontalDivider(thickness = 1.dp, color = colors.outlineVariant)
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
    val colors = MaterialTheme.colorScheme
    DropdownMenuItem(
        text = {
            Text(
                label,
                color = if (selected) colors.primary else colors.onSurface,
                fontSize = 13.sp,
                fontWeight = if (selected) FontWeight.SemiBold else FontWeight.Normal,
            )
        },
        trailingIcon = if (selected) {
            {
                Icon(
                    Icons.Default.Check,
                    contentDescription = null,
                    tint = colors.primary,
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
    val colors = MaterialTheme.colorScheme
    SettingNote(stringResource(R.string.settings_gestures_desc))
    QuickGesture.entries.forEach { g ->
        val current = bindings[g]
        var open by remember(g) { mutableStateOf(false) }
        Row(verticalAlignment = Alignment.CenterVertically, modifier = Modifier.fillMaxWidth()) {
            Text(
                stringResource(gestureLabel(g)),
                color = colors.onSurface,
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
