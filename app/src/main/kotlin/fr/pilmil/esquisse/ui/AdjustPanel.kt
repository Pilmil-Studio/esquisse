package fr.pilmil.esquisse.ui

import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Slider
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.selected
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.atelier.LayerKind
import fr.pilmil.esquisse.atelier.StudioOps
import fr.pilmil.esquisse.engine.AdjustV2
import fr.pilmil.esquisse.engine.ColorBalance
import fr.pilmil.esquisse.engine.Rgb
import fr.pilmil.esquisse.engine.ToneCurve
import kotlin.math.roundToInt
import kotlinx.coroutines.delay

private enum class AdjustSection(val label: Int) {
    BASIC(R.string.adjust_section_basic),
    CURVES(R.string.adjust_section_curves),
    BALANCE(R.string.adjust_section_balance),
    GRADIENT(R.string.adjust_section_gradient),
    BLUR(R.string.adjust_section_blur),
    DETAIL(R.string.adjust_section_detail),
}

private enum class CurveChannel(val label: Int) {
    LUMA(R.string.adjust_channel_luma),
    RED(R.string.adjust_channel_red),
    GREEN(R.string.adjust_channel_green),
    BLUE(R.string.adjust_channel_blue),
}

private enum class BalanceRange(val label: Int) {
    SHADOWS(R.string.adjust_range_shadows),
    MIDS(R.string.adjust_range_mids),
    HIGHLIGHTS(R.string.adjust_range_highlights),
}

private const val PREVIEW_DELAY_MS = 150L
private const val HALFTONE_MIN_CELL = 2f

private val GRADIENT_SWATCHES = listOf(
    0xFF000000, 0xFF1B2A49, 0xFF6A1B4D, 0xFFB3261E, 0xFFE8A33D, 0xFF3F7D4E, 0xFFBFD8E8, 0xFFFFFFFF,
).map { it.toInt() }

/**
 * Réglages d'un calque : aperçu en direct sur les pixels, puis Appliquer (une entrée d'historique) ou création d'un
 * calque de réglage, que l'on peut ensuite retoucher sans rien perdre. Sur un calque de réglage existant, chaque
 * changement est écrit dans ce calque.
 */
@Composable
internal fun AdjustPanel(
    studio: StudioOps,
    layerId: Int,
    kind: LayerKind,
    initial: AdjustV2?,
    onClose: () -> Unit,
) {
    var params by remember(layerId) { mutableStateOf(initial ?: AdjustV2()) }
    var sent by remember(layerId) { mutableStateOf(params) }
    var editingId by remember(layerId) { mutableIntStateOf(if (kind == LayerKind.ADJUSTMENT) layerId else -1) }
    var section by rememberSaveable { mutableIntStateOf(0) }

    LaunchedEffect(params, editingId) {
        if (params == sent) return@LaunchedEffect
        delay(PREVIEW_DELAY_MS)
        if (editingId > 0) studio.setAdjustLayer(editingId, params) else studio.previewAdjust(params)
        sent = params
    }
    DisposableEffect(layerId) {
        onDispose { if (studio.adjustPreviewing) studio.previewAdjust(null) }
    }

    Column(
        verticalArrangement = Arrangement.spacedBy(4.dp),
        modifier = Modifier
            .fillMaxWidth()
            .clip(RoundedCornerShape(10.dp))
            .background(EsquisseColors.StudioFloatingElevated)
            .padding(8.dp),
    ) {
        AdjustSection.entries.chunked(3).forEach { row ->
            Row(horizontalArrangement = Arrangement.spacedBy(6.dp), modifier = Modifier.fillMaxWidth()) {
                row.forEach { s ->
                    AtelierChip(stringResource(s.label), section == s.ordinal) { section = s.ordinal }
                }
            }
        }
        when (AdjustSection.entries[section]) {
            AdjustSection.BASIC -> BasicSection(params) { params = it }
            AdjustSection.CURVES -> CurvesSection(params) { params = it }
            AdjustSection.BALANCE -> BalanceSection(params) { params = it }
            AdjustSection.GRADIENT -> GradientSection(params) { params = it }
            AdjustSection.BLUR -> BlurSection(params, studio.canvasCenterX, studio.canvasCenterY) { params = it }
            AdjustSection.DETAIL -> DetailSection(params) { params = it }
        }
        AdjustActions(
            studio = studio,
            params = params,
            editing = editingId > 0,
            onLayerCreated = { editingId = it },
            onClose = onClose,
        )
    }
}

@Composable
private fun AdjustActions(
    studio: StudioOps,
    params: AdjustV2,
    editing: Boolean,
    onLayerCreated: (Int) -> Unit,
    onClose: () -> Unit,
) {
    Row(horizontalArrangement = Arrangement.spacedBy(6.dp), modifier = Modifier.fillMaxWidth()) {
        if (editing) {
            AtelierChip(stringResource(R.string.adjust_done), true, onClick = onClose)
        } else {
            AtelierChip(stringResource(R.string.adjust_apply), !params.isIdentity) {
                if (!params.isIdentity) {
                    studio.commitAdjust(params)
                    onClose()
                }
            }
            AtelierChip(stringResource(R.string.adjust_make_layer), false) {
                if (!params.isIdentity) studio.addAdjustLayer(params, onLayerCreated)
            }
            AtelierChip(stringResource(R.string.action_cancel), false) {
                studio.previewAdjust(null)
                onClose()
            }
        }
    }
}

@Composable
private fun AdjustSlider(
    label: String,
    value: Float,
    range: ClosedFloatingPointRange<Float>,
    unit: String = "",
    onChange: (Float) -> Unit,
) {
    Text("$label : ${value.roundToInt()}$unit", color = EsquisseColors.StudioPaperDefault, fontSize = 11.sp)
    Slider(
        value = value.coerceIn(range.start, range.endInclusive),
        onValueChange = onChange,
        valueRange = range,
        colors = studioSliderColors(),
        modifier = Modifier.semantics { contentDescription = label },
    )
}

/** Valeur 0..1 affichée en pourcentage. */
@Composable
private fun PercentSlider(label: String, value: Float, onChange: (Float) -> Unit) =
    AdjustSlider(label, value * 100f, 0f..100f, "%") { onChange(it / 100f) }

@Composable
private fun BasicSection(a: AdjustV2, onChange: (AdjustV2) -> Unit) {
    AdjustSlider(stringResource(R.string.adjust_hue), a.hueDeg, -180f..180f, "°") { onChange(a.copy(hueDeg = it)) }
    AdjustSlider(stringResource(R.string.adjust_sat), a.saturation, -100f..100f, "%") { onChange(a.copy(saturation = it)) }
    AdjustSlider(stringResource(R.string.adjust_light), a.lightness, -100f..100f, "%") { onChange(a.copy(lightness = it)) }
    AdjustSlider(stringResource(R.string.adjust_contrast), a.contrast, -100f..100f, "%") { onChange(a.copy(contrast = it)) }
}

@Composable
private fun CurvesSection(a: AdjustV2, onChange: (AdjustV2) -> Unit) {
    var channel by rememberSaveable { mutableIntStateOf(0) }
    Row(horizontalArrangement = Arrangement.spacedBy(6.dp), modifier = Modifier.fillMaxWidth()) {
        CurveChannel.entries.forEach { c ->
            AtelierChip(stringResource(c.label), channel == c.ordinal) { channel = c.ordinal }
        }
    }
    val curve = when (CurveChannel.entries[channel]) {
        CurveChannel.LUMA -> a.lumaCurve
        CurveChannel.RED -> a.redCurve
        CurveChannel.GREEN -> a.greenCurve
        CurveChannel.BLUE -> a.blueCurve
    }
    fun put(c: ToneCurve) = onChange(
        when (CurveChannel.entries[channel]) {
            CurveChannel.LUMA -> a.copy(lumaCurve = c)
            CurveChannel.RED -> a.copy(redCurve = c)
            CurveChannel.GREEN -> a.copy(greenCurve = c)
            CurveChannel.BLUE -> a.copy(blueCurve = c)
        },
    )
    PercentSlider(stringResource(R.string.adjust_curve_shadows), curve.shadows) { put(curve.copy(shadows = it)) }
    PercentSlider(stringResource(R.string.adjust_curve_mids), curve.mids) { put(curve.copy(mids = it)) }
    PercentSlider(stringResource(R.string.adjust_curve_highlights), curve.highlights) { put(curve.copy(highlights = it)) }
    AtelierChip(stringResource(R.string.adjust_curve_reset), false) { put(ToneCurve()) }
}

@Composable
private fun BalanceSection(a: AdjustV2, onChange: (AdjustV2) -> Unit) {
    var range by rememberSaveable { mutableIntStateOf(1) }
    Row(horizontalArrangement = Arrangement.spacedBy(6.dp), modifier = Modifier.fillMaxWidth()) {
        BalanceRange.entries.forEach { r ->
            AtelierChip(stringResource(r.label), range == r.ordinal) { range = r.ordinal }
        }
    }
    val rgb = when (BalanceRange.entries[range]) {
        BalanceRange.SHADOWS -> a.balance.shadows
        BalanceRange.MIDS -> a.balance.mids
        BalanceRange.HIGHLIGHTS -> a.balance.highlights
    }
    fun put(c: Rgb) = onChange(
        a.copy(
            balance = when (BalanceRange.entries[range]) {
                BalanceRange.SHADOWS -> a.balance.copy(shadows = c)
                BalanceRange.MIDS -> a.balance.copy(mids = c)
                BalanceRange.HIGHLIGHTS -> a.balance.copy(highlights = c)
            },
        ),
    )
    AdjustSlider(stringResource(R.string.adjust_channel_red), rgb.r * 100f, -100f..100f) { put(rgb.copy(r = it / 100f)) }
    AdjustSlider(stringResource(R.string.adjust_channel_green), rgb.g * 100f, -100f..100f) { put(rgb.copy(g = it / 100f)) }
    AdjustSlider(stringResource(R.string.adjust_channel_blue), rgb.b * 100f, -100f..100f) { put(rgb.copy(b = it / 100f)) }
    AtelierChip(stringResource(R.string.adjust_curve_reset), false) { onChange(a.copy(balance = ColorBalance())) }
}

@Composable
private fun GradientSection(a: AdjustV2, onChange: (AdjustV2) -> Unit) {
    SwitchRow(stringResource(R.string.adjust_gradient_map), a.gradientMapEnabled) {
        onChange(a.copy(gradientMapEnabled = it))
    }
    if (a.gradientMapEnabled) {
        Text(stringResource(R.string.adjust_gradient_dark), color = EsquisseColors.StudioPaperDefault, fontSize = 11.sp)
        SwatchRow(a.gradientColor0) { onChange(a.copy(gradientColor0 = it)) }
        Text(stringResource(R.string.adjust_gradient_light), color = EsquisseColors.StudioPaperDefault, fontSize = 11.sp)
        SwatchRow(a.gradientColor1) { onChange(a.copy(gradientColor1 = it)) }
    }
}

@Composable
private fun SwatchRow(selected: Int, onPick: (Int) -> Unit) {
    Row(horizontalArrangement = Arrangement.spacedBy(4.dp), modifier = Modifier.fillMaxWidth()) {
        GRADIENT_SWATCHES.forEach { argb ->
            val hex = "#%06X".format(argb and 0xFFFFFF)
            Box(
                contentAlignment = Alignment.Center,
                modifier = Modifier
                    .heightIn(min = 48.dp)
                    .weight(1f)
                    .clickable(role = Role.Button) { onPick(argb) }
                    .semantics {
                        contentDescription = hex
                        this.selected = argb == selected
                    },
            ) {
                Box(
                    Modifier
                        .size(28.dp)
                        .clip(RoundedCornerShape(6.dp))
                        .background(Color(argb))
                        .border(
                            width = if (argb == selected) 2.dp else 1.dp,
                            color = if (argb == selected) EsquisseColors.StudioAccent else EsquisseColors.StudioOutline,
                            shape = RoundedCornerShape(6.dp),
                        ),
                )
            }
        }
    }
}

@Composable
private fun BlurSection(a: AdjustV2, centerX: Float, centerY: Float, onChange: (AdjustV2) -> Unit) {
    AdjustSlider(stringResource(R.string.adjust_blur), a.blurPx, 0f..50f, " px") { onChange(a.copy(blurPx = it)) }
    AdjustSlider(stringResource(R.string.adjust_motion_blur), a.motionBlurPx, 0f..50f, " px") {
        onChange(a.copy(motionBlurPx = it))
    }
    if (a.motionBlurPx > 0f) {
        AdjustSlider(stringResource(R.string.adjust_motion_angle), a.motionAngleDeg, -180f..180f, "°") {
            onChange(a.copy(motionAngleDeg = it))
        }
    }
    AdjustSlider(stringResource(R.string.adjust_radial_blur), a.radialBlurPx, 0f..50f, " px") {
        // Le centre du flou radial est celui de la toile.
        onChange(a.copy(radialBlurPx = it, radialCx = centerX, radialCy = centerY))
    }
}

@Composable
private fun DetailSection(a: AdjustV2, onChange: (AdjustV2) -> Unit) {
    AdjustSlider(stringResource(R.string.adjust_sharpen), a.sharpen * 100f / 3f, 0f..100f, "%") {
        onChange(a.copy(sharpen = it * 3f / 100f))
    }
    PercentSlider(stringResource(R.string.adjust_grain), a.grain) { onChange(a.copy(grain = it)) }
    AdjustSlider(stringResource(R.string.adjust_halftone), a.halftonePx, 0f..40f, " px") {
        onChange(a.copy(halftonePx = if (it < HALFTONE_MIN_CELL) 0f else it))
    }
}
