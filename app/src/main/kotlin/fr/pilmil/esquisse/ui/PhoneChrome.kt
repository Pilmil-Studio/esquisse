package fr.pilmil.esquisse.ui

import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.gestures.detectHorizontalDragGestures
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.RowScope
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.sizeIn
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.filled.ArrowBack
import androidx.compose.material.icons.filled.MoreVert
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.Icon
import androidx.compose.material3.Slider
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.draw.drawBehind
import androidx.compose.ui.geometry.CornerRadius
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.CustomAccessibilityAction
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.customActions
import androidx.compose.ui.semantics.selected
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.semantics.stateDescription
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.prefs.SizePresets
import kotlin.math.roundToInt

/** Barre fine : le fond dessiné fait 36 dp de haut, les boutons gardent leurs 48 dp de zone tactile. */
private fun Modifier.slimChrome(): Modifier = drawBehind {
    val inset = 6.dp.toPx()
    val h = (size.height - 2 * inset).coerceAtLeast(1f)
    val radius = CornerRadius(h / 2f, h / 2f)
    drawRoundRect(EsquisseColors.StudioFloatingBg, Offset(0f, inset), Size(size.width, h), radius)
    drawRoundRect(EsquisseColors.StudioBorder, Offset(0f, inset), Size(size.width, h), radius, style = Stroke(1.dp.toPx()))
}

/** Bouton des barres du téléphone : 48 dp au toucher, 34 dp à l'œil. */
@Composable
internal fun PhoneBarButton(
    description: String,
    onClick: () -> Unit,
    modifier: Modifier = Modifier,
    selected: Boolean? = null,
    enabled: Boolean = true,
    state: String? = null,
    content: @Composable (tint: Color) -> Unit,
) {
    val on = selected == true
    Box(
        contentAlignment = Alignment.Center,
        modifier = modifier
            .sizeIn(minWidth = 48.dp, minHeight = 48.dp)
            .clip(CircleShape)
            .clickable(enabled = enabled, role = Role.Button, onClick = onClick)
            .semantics {
                contentDescription = description
                if (selected != null) this.selected = selected
                if (state != null) stateDescription = state
            },
    ) {
        Box(
            contentAlignment = Alignment.Center,
            modifier = Modifier
                .size(34.dp)
                .clip(CircleShape)
                .background(if (on) EsquisseColors.StudioSelectedBg else Color.Transparent)
                .then(if (on) Modifier.border(1.5.dp, EsquisseColors.StudioAccent, CircleShape) else Modifier),
        ) {
            content(
                when {
                    !enabled -> DISABLED_TINT
                    on -> EsquisseColors.StudioAccent
                    else -> EsquisseColors.StudioPaperDefault
                },
            )
        }
    }
}

/** Entrée du menu « Plus » : les actions secondaires du téléphone. */
internal class PhoneMenuEntry(val label: Int, val onClick: () -> Unit)

/** Barre haute du téléphone : retour, enregistrement, historique, Atelier, et le reste dans « Plus ». */
@Composable
internal fun PhoneTopBar(
    onBack: () -> Unit,
    backEnabled: Boolean,
    canUndo: Boolean,
    canRedo: Boolean,
    onUndo: () -> Unit,
    onRedo: () -> Unit,
    inAtelier: Boolean,
    onAtelier: () -> Unit,
    menu: List<PhoneMenuEntry>,
    modifier: Modifier = Modifier,
    saveIndicator: @Composable () -> Unit,
) {
    var menuOpen by remember { mutableStateOf(false) }
    Row(
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.SpaceBetween,
        modifier = modifier.fillMaxWidth().slimChrome(),
    ) {
        PhoneBarButton(stringResource(R.string.action_back_gallery), onBack, enabled = backEnabled) { tint ->
            Icon(Icons.AutoMirrored.Filled.ArrowBack, null, tint = tint, modifier = Modifier.size(20.dp))
        }
        saveIndicator()
        PhoneBarButton(stringResource(R.string.action_undo), onUndo, enabled = canUndo) { tint ->
            Icon(Icons.AutoMirrored.Filled.Undo, null, tint = tint, modifier = Modifier.size(20.dp))
        }
        PhoneBarButton(stringResource(R.string.action_redo), onRedo, enabled = canRedo) { tint ->
            Icon(Icons.AutoMirrored.Filled.Redo, null, tint = tint, modifier = Modifier.size(20.dp))
        }
        PhoneBarButton(
            stringResource(R.string.atelier_button_cd),
            onAtelier,
            selected = inAtelier,
            state = stringResource(if (inAtelier) R.string.workspace_state_atelier else R.string.workspace_state_carnet),
        ) { tint ->
            Icon(Icons.Default.Tune, null, tint = tint, modifier = Modifier.size(20.dp))
        }
        Box {
            PhoneBarButton(stringResource(R.string.phone_more), { menuOpen = true }) { tint ->
                Icon(Icons.Default.MoreVert, null, tint = tint, modifier = Modifier.size(20.dp))
            }
            DropdownMenu(expanded = menuOpen, onDismissRequest = { menuOpen = false }) {
                menu.forEach { entry ->
                    DropdownMenuItem(
                        text = { Text(stringResource(entry.label)) },
                        onClick = {
                            menuOpen = false
                            entry.onClick()
                        },
                    )
                }
            }
        }
    }
}

/** Barre basse du téléphone, à portée du pouce. */
@Composable
internal fun PhoneBottomBar(modifier: Modifier = Modifier, content: @Composable RowScope.() -> Unit) {
    Row(
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.SpaceBetween,
        modifier = modifier.widthIn(max = 420.dp).fillMaxWidth().slimChrome().padding(horizontal = 6.dp),
        content = content,
    )
}

/** Calculs purs du réglage direct de la taille par glissement sur la puce. */
internal object PhoneSizeDrag {
    /** Course, en dp, pour parcourir toute l'échelle. */
    const val TRAVEL_DP = 220f

    fun size(startFraction: Float, dragDp: Float, min: Float, max: Float): Float =
        BrushSizeScale.fractionToSize((startFraction + dragDp / TRAVEL_DP).coerceIn(0f, 1f), min, max)
}

/**
 * Puce de taille : un appui déploie les curseurs, un glissement horizontal règle la taille et les replie au relâchement.
 */
@Composable
internal fun PhoneSizeChip(
    sizePx: Float,
    opacity: Float,
    minSizePx: Float,
    maxSizePx: Float,
    open: Boolean,
    onToggle: () -> Unit,
    onSizeChange: (Float) -> Unit,
    onOpacityChange: (Float) -> Unit,
    onDragActive: (Boolean) -> Unit,
) {
    val size = rememberUpdatedState(sizePx)
    val change = rememberUpdatedState(onSizeChange)
    val active = rememberUpdatedState(onDragActive)
    val description = stringResource(R.string.phone_size_chip)
    val state = stringResource(R.string.phone_size_state, sizePx.roundToInt(), (opacity * 100).roundToInt())
    val bigger = stringResource(R.string.phone_size_bigger)
    val smaller = stringResource(R.string.phone_size_smaller)
    val more = stringResource(R.string.layer_opacity_increase)
    val less = stringResource(R.string.layer_opacity_decrease)
    fun stepSize(steps: Int): Boolean {
        val f = BrushSizeScale.sizeToFraction(sizePx, minSizePx, maxSizePx)
        onSizeChange(BrushSizeScale.fractionToSize(SliderAccessibilityMath.stepFraction(f, steps), minSizePx, maxSizePx))
        return true
    }
    Box(
        contentAlignment = Alignment.Center,
        modifier = Modifier
            .sizeIn(minWidth = 56.dp, minHeight = 48.dp)
            .clip(CircleShape)
            .pointerInput(minSizePx, maxSizePx) {
                var start = 0f
                var total = 0f
                detectHorizontalDragGestures(
                    onDragStart = {
                        start = BrushSizeScale.sizeToFraction(size.value, minSizePx, maxSizePx)
                        total = 0f
                        active.value(true)
                    },
                    onDragEnd = { active.value(false) },
                    onDragCancel = { active.value(false) },
                ) { input, dx ->
                    input.consume()
                    total += dx
                    change.value(PhoneSizeDrag.size(start, total / density, minSizePx, maxSizePx))
                }
            }
            .clickable(role = Role.Button, onClick = onToggle)
            .semantics {
                contentDescription = description
                stateDescription = state
                customActions = listOf(
                    CustomAccessibilityAction(bigger) { stepSize(1) },
                    CustomAccessibilityAction(smaller) { stepSize(-1) },
                    CustomAccessibilityAction(more) { onOpacityChange((opacity + 0.1f).coerceIn(0.1f, 1f)); true },
                    CustomAccessibilityAction(less) { onOpacityChange((opacity - 0.1f).coerceIn(0.1f, 1f)); true },
                )
            },
    ) {
        Text(
            stringResource(R.string.palette_size_value_px, sizePx.roundToInt()),
            color = if (open) EsquisseColors.StudioAccent else EsquisseColors.StudioPaperDefault,
            fontSize = 12.sp,
            fontWeight = FontWeight.SemiBold,
            maxLines = 1,
            softWrap = false,
        )
    }
}

/** Curseurs taille et opacité du téléphone : couchés, au-dessus de la barre basse, repliés le reste du temps. */
@Composable
internal fun PhoneSliderPanel(
    sizePx: Float,
    opacity: Float,
    minSizePx: Float,
    maxSizePx: Float,
    onSizeChange: (Float) -> Unit,
    onOpacityChange: (Float) -> Unit,
    onSizeDragActive: (Boolean) -> Unit,
    onOpacityDragActive: (Boolean) -> Unit,
    modifier: Modifier = Modifier,
    sizePresets: List<Float> = emptyList(),
    onSavePreset: (() -> Unit)? = null,
    onRemovePreset: ((Float) -> Unit)? = null,
) {
    val shape = RoundedCornerShape(18.dp)
    Surface(
        color = EsquisseColors.StudioFloatingBg,
        shape = shape,
        modifier = modifier.widthIn(max = 420.dp).fillMaxWidth().border(1.dp, EsquisseColors.StudioBorder, shape),
    ) {
        Column(modifier = Modifier.padding(horizontal = 14.dp, vertical = 6.dp)) {
            PhoneSliderRow(
                label = stringResource(R.string.slider_size),
                valueText = stringResource(R.string.palette_size_value_px, sizePx.roundToInt()),
                fraction = BrushSizeScale.sizeToFraction(sizePx, minSizePx, maxSizePx),
                range = 0f..1f,
                onChange = { onSizeChange(BrushSizeScale.fractionToSize(it, minSizePx, maxSizePx)) },
                onDragActive = onSizeDragActive,
            )
            if (onSavePreset != null) {
                @OptIn(ExperimentalLayoutApi::class)
                FlowRow(
                    horizontalArrangement = Arrangement.spacedBy(6.dp),
                    verticalArrangement = Arrangement.spacedBy(4.dp),
                    modifier = Modifier.fillMaxWidth().padding(bottom = 4.dp),
                ) {
                    SizePresets.presetsInRange(sizePresets, minSizePx, maxSizePx).forEach { preset ->
                        val px = preset.roundToInt()
                        AtelierChoiceChip(
                            label = "$px px",
                            selected = kotlin.math.abs(sizePx - preset) < 0.75f,
                            onClick = { onSizeChange(preset) },
                        )
                    }
                    AtelierChip(
                        label = stringResource(R.string.ux_plaisir_presets_add, sizePx.roundToInt()),
                        selected = false,
                        onClick = onSavePreset,
                    )
                    if (onRemovePreset != null && sizePresets.any { kotlin.math.abs(it - sizePx) < 0.75f }) {
                        AtelierChip(
                            label = stringResource(R.string.ux_plaisir_presets_remove_cd, sizePx.roundToInt()),
                            selected = false,
                            onClick = { onRemovePreset(sizePx) },
                        )
                    }
                }
            }
            PhoneSliderRow(
                label = stringResource(R.string.slider_opacity),
                valueText = stringResource(R.string.palette_opacity_value_pct, (opacity * 100).roundToInt()),
                fraction = opacity,
                range = 0.1f..1f,
                onChange = onOpacityChange,
                onDragActive = onOpacityDragActive,
            )
        }
    }
}

@Composable
private fun PhoneSliderRow(
    label: String,
    valueText: String,
    fraction: Float,
    range: ClosedFloatingPointRange<Float>,
    onChange: (Float) -> Unit,
    onDragActive: (Boolean) -> Unit,
) {
    Column {
        Row(modifier = Modifier.fillMaxWidth()) {
            Text(label, color = EsquisseColors.StudioPaperDefault, fontSize = 12.sp, modifier = Modifier.weight(1f))
            Text(valueText, color = EsquisseColors.StudioAccent, fontSize = 12.sp)
        }
        Slider(
            value = fraction,
            onValueChange = {
                onDragActive(true)
                onChange(it)
            },
            onValueChangeFinished = { onDragActive(false) },
            valueRange = range,
            colors = studioSliderColors(),
            modifier = Modifier.heightIn(min = 48.dp).semantics {
                contentDescription = label
                stateDescription = valueText
            },
        )
    }
}

private val DISABLED_TINT = Color(0xFF77777C)
