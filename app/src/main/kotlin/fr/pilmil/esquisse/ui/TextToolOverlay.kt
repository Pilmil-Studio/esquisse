package fr.pilmil.esquisse.ui

import android.graphics.Typeface
import androidx.compose.foundation.border
import androidx.compose.foundation.gestures.detectDragGestures
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.imePadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.Check
import androidx.compose.material.icons.filled.Close
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.layout.onSizeChanged
import androidx.compose.ui.platform.LocalConfiguration
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.LiveRegionMode
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.heading
import androidx.compose.ui.semantics.liveRegion
import androidx.compose.ui.semantics.selected
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.IntSize
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.em
import androidx.compose.ui.unit.sp
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.engine.TextLayerInfo
import fr.pilmil.esquisse.input.ViewTransform
import fr.pilmil.esquisse.prefs.FontCatalog
import fr.pilmil.esquisse.prefs.FontImportError
import fr.pilmil.esquisse.prefs.FontImportResult
import fr.pilmil.esquisse.prefs.ImportedFont
import kotlin.math.cos
import kotlin.math.roundToInt
import kotlin.math.sin

data class TextToolState(
    val active: Boolean = false,
    val text: String = "",
    val fontIndex: Int = 0,
    val fontSizePx: Float = 72f,
    val align: Int = 0,
    val angleDeg: Float = 0f,
    val canvasX: Float = 200f,
    val canvasY: Float = 200f,
    val newLayer: Boolean = true,
    /** Crée un calque texte rééditable (sinon le texte est rendu dans les pixels d'un calque). */
    val editable: Boolean = true,
    /** Calque texte en cours de reprise ; -1 pour un nouveau texte. */
    val editingLayerId: Int = -1,
    /** Couleur gardée du calque repris ; `null` = couleur active. */
    val argb: Int? = null,
    /** Police importée ([ImportedFont.id]) ; `null` = police livrée désignée par [fontIndex]. */
    val importedFontId: String? = null,
    /** Espacement des lettres, en fraction de la taille. */
    val letterSpacing: Float = 0f,
) {
    val fontId: String get() = importedFontId ?: TEXT_FONTS.getOrElse(fontIndex) { TEXT_FONTS[0] }.assetName

    fun withBuiltInFont(index: Int): TextToolState = copy(fontIndex = index, importedFontId = null)

    fun withImportedFont(id: String): TextToolState = copy(importedFontId = id)

    /** La police [id] quitte le catalogue : un nouveau texte revient à la première police livrée, un calque repris garde la sienne. */
    fun afterFontRemoved(id: String): TextToolState =
        if (importedFontId == id && editingLayerId < 0) withBuiltInFont(0) else this

    fun toLayerInfo(activeArgb: Int) = TextLayerInfo(
        x = canvasX, y = canvasY, fontPx = fontSizePx, angleDeg = angleDeg,
        argb = argb ?: activeArgb, align = align, fontId = fontId, text = text, letterSpacing = letterSpacing,
    )

    companion object {
        /** Outil Texte rouvert sur un calque texte existant. */
        fun editing(id: Int, info: TextLayerInfo) = TextToolState(
            active = true,
            text = info.text,
            fontIndex = TEXT_FONTS.indexOfFirst { it.assetName == info.fontId }.coerceAtLeast(0),
            fontSizePx = info.fontPx,
            align = info.align,
            angleDeg = info.angleDeg,
            canvasX = info.x,
            canvasY = info.y,
            editingLayerId = id,
            argb = info.argb,
            letterSpacing = info.letterSpacing,
            // Une police importée n'est pas dans la liste livrée : sans cela, valider la remplacerait par la première.
            importedFontId = info.fontId.takeIf(FontCatalog::isImportedId),
        )
    }
}

data class TextFontSpec(val assetName: String, val labelRes: Int)

val TEXT_FONTS = listOf(
    TextFontSpec("sans.ttf", R.string.text_font_sans),
    TextFontSpec("serif.ttf", R.string.text_font_serif),
    TextFontSpec("mono.ttf", R.string.text_font_mono),
    TextFontSpec("display.ttf", R.string.text_font_display),
)

/** Message d'un import de police, avec la suite à donner. */
internal fun fontImportMessage(result: FontImportResult): Int = when (result) {
    is FontImportResult.Success -> if (result.alreadyPresent) R.string.font_import_present else R.string.font_import_done
    is FontImportResult.Failure -> when (result.error) {
        FontImportError.TOO_LARGE -> R.string.font_import_too_large
        FontImportError.UNREADABLE -> R.string.font_import_unreadable
        FontImportError.NOT_A_FONT -> R.string.font_import_not_a_font
        FontImportError.DAMAGED -> R.string.font_import_damaged
        FontImportError.STORAGE -> R.string.font_import_storage
    }
}

internal val FONT_LIMIT_MIB: Int = (FontCatalog.MAX_FONT_BYTES / (1024L * 1024L)).toInt()

/** Famille d'affichage d'une police importée ; `null` si Android ne sait pas la lire (le rendu final vient du moteur). */
@Composable
private fun rememberImportedFamily(font: ImportedFont?): FontFamily? = remember(font?.id) {
    font?.let { runCatching { FontFamily(Typeface.createFromFile(it.file)) }.getOrNull() }
}

/** Surimpression interactive pour positionner le texte sur la toile au doigt ou par pas. */
@Composable
fun TextPlacementOverlay(
    state: TextToolState,
    colorArgb: Int,
    transform: ViewTransform,
    mirror: Boolean,
    onMove: (Float, Float) -> Unit,
    modifier: Modifier = Modifier,
    fonts: List<ImportedFont> = emptyList(),
    canvasWidth: Int = 0,
    canvasHeight: Int = 0,
) {
    val importedFamily = rememberImportedFamily(fonts.firstOrNull { it.id == state.importedFontId })
    var boxSize by remember { mutableStateOf(IntSize.Zero) }
    val density = LocalDensity.current
    val current = rememberUpdatedState(state)
    val transformState = rememberUpdatedState(transform)

    fun project(cx: Float, cy: Float): Offset {
        val p = transform.canvasToScreen(cx, cy)
        return Offset(if (mirror) boxSize.width - p.x else p.x, p.y)
    }

    fun moveByScreenDelta(drag: Offset) {
        val t = transformState.value
        val sx = if (mirror) -drag.x else drag.x
        val dx = (sx * cos(-t.rotationRad) - drag.y * sin(-t.rotationRad)) / t.zoom
        val dy = (sx * sin(-t.rotationRad) + drag.y * cos(-t.rotationRad)) / t.zoom
        onMove(current.value.canvasX + dx, current.value.canvasY + dy)
    }

    Box(
        modifier = modifier
            .fillMaxSize()
            .onSizeChanged { boxSize = it }
            .pointerInput(mirror) {
                detectDragGestures { change, drag ->
                    change.consume()
                    moveByScreenDelta(drag)
                }
            },
    ) {
        val anchor = project(state.canvasX, state.canvasY)
        if (state.text.isNotEmpty() && boxSize.width > 0) {
            val approxSp = with(density) { (state.fontSizePx * transform.zoom).coerceIn(10f, 360f).toSp() }
            val family = importedFamily ?: when (state.fontIndex) {
                1 -> FontFamily.Serif
                2 -> FontFamily.Monospace
                else -> FontFamily.SansSerif
            }
            val weight = if (state.importedFontId == null && state.fontIndex == 3) FontWeight.Black else FontWeight.Normal
            val align = when (state.align) {
                1 -> TextAlign.Center
                2 -> TextAlign.End
                else -> TextAlign.Start
            }
            val offsetDp = with(density) {
                Offset(anchor.x.toDp().value, anchor.y.toDp().value)
            }
            Text(
                text = state.text,
                color = Color(colorArgb).copy(alpha = 0.85f),
                fontSize = approxSp,
                fontFamily = family,
                fontWeight = weight,
                textAlign = align,
                letterSpacing = state.letterSpacing.em,
                modifier = Modifier.padding(start = offsetDp.x.coerceAtLeast(0f).dp, top = offsetDp.y.coerceAtLeast(0f).dp),
            )
        }
        val margin = with(density) { 24.dp.toPx() }
        val handlePos = if (boxSize.width > 0 && boxSize.height > 0) {
            GuideGeometry.clampInside(anchor, boxSize.width.toFloat(), boxSize.height.toFloat(), margin)
        } else {
            anchor
        }
        CanvasHandle(
            at = handlePos,
            color = EsquisseColors.StudioAccent,
            description = stringResource(R.string.canvas_anchor),
            onDrag = ::moveByScreenDelta,
            extraActions = listOf(
                HandleAction(stringResource(R.string.shape_guide_center_action)) {
                    if (canvasWidth > 0 && canvasHeight > 0) {
                        onMove(canvasWidth / 2f, canvasHeight / 2f)
                    } else if (boxSize.width > 0 && boxSize.height > 0) {
                        val c = transformState.value.screenToCanvas(boxSize.width / 2f, boxSize.height / 2f)
                        onMove(c.x, c.y)
                    }
                },
            ),
        )
    }
}

/** Barre flottante de saisie et réglage de l'outil Texte. */
@OptIn(ExperimentalLayoutApi::class)
@Composable
fun TextToolBar(
    state: TextToolState,
    onChange: (TextToolState) -> Unit,
    onCancel: () -> Unit,
    onApply: () -> Unit,
    modifier: Modifier = Modifier,
    fonts: List<ImportedFont> = emptyList(),
    onImportFont: (() -> Unit)? = null,
    onDeleteFont: (ImportedFont) -> Unit = {},
    /** Échec du dernier import, gardé sous les yeux tant que l'outil est ouvert ou qu'un autre import n'a pas réussi. */
    fontNotice: String? = null,
) {
    var toDelete by remember { mutableStateOf<ImportedFont?>(null) }
    val maxHeight = (LocalConfiguration.current.screenHeightDp * 0.55f).dp
    Surface(
        color = EsquisseColors.StudioFloatingBg,
        shape = RoundedCornerShape(20.dp),
        modifier = modifier
            .widthIn(max = 520.dp)
            .imePadding()
            .border(1.dp, EsquisseColors.StudioBorder, RoundedCornerShape(20.dp)),
    ) {
        Column(
            verticalArrangement = Arrangement.spacedBy(6.dp),
            modifier = Modifier.heightIn(max = maxHeight).verticalScroll(rememberScrollState()).padding(12.dp),
        ) {
            Row(verticalAlignment = Alignment.CenterVertically, modifier = Modifier.fillMaxWidth()) {
                Text(
                    text = stringResource(R.string.tool_text),
                    style = MaterialTheme.typography.titleSmall,
                    color = EsquisseColors.StudioPaperDefault,
                    modifier = Modifier.weight(1f).semantics { heading() },
                )
                IconButton(onClick = onCancel, modifier = Modifier.size(48.dp)) {
                    Icon(Icons.Default.Close, contentDescription = stringResource(R.string.text_discard), tint = EsquisseColors.StudioPaperDefault)
                }
                val canApply = state.text.isNotBlank()
                IconButton(onClick = onApply, enabled = canApply, modifier = Modifier.size(48.dp)) {
                    Icon(
                        Icons.Default.Check,
                        contentDescription = stringResource(R.string.text_apply),
                        tint = if (canApply) EsquisseColors.StudioAccent else EsquisseColors.StudioDimmed,
                    )
                }
            }
            OutlinedTextField(
                value = state.text,
                onValueChange = { onChange(state.copy(text = it)) },
                label = { Text(stringResource(R.string.text_placeholder)) },
                maxLines = 3,
                modifier = Modifier.fillMaxWidth(),
            )
            FontPicker(state, fonts, onChange, onImportFont) { toDelete = it }
            if (fontNotice != null) {
                Text(
                    fontNotice,
                    color = EsquisseColors.StudioDanger,
                    fontSize = 13.sp,
                    modifier = Modifier.semantics { liveRegion = LiveRegionMode.Polite },
                )
            }
            LabeledBrushSlider(
                label = stringResource(R.string.slider_size),
                valueText = stringResource(R.string.text_size, state.fontSizePx.roundToInt()),
                value = state.fontSizePx,
                range = 16f..240f,
                onValueChange = { onChange(state.copy(fontSizePx = it)) },
            )
            // Le texte rendu directement dans les pixels n'a pas d'espacement : le réglage suit le calque modifiable.
            if (state.editable || state.editingLayerId >= 0) {
                val percent = (state.letterSpacing * 100f).roundToInt()
                LabeledBrushSlider(
                    label = stringResource(R.string.text_spacing_label),
                    valueText = stringResource(R.string.text_spacing, percent),
                    value = state.letterSpacing,
                    range = -0.1f..0.5f,
                    onValueChange = { onChange(state.copy(letterSpacing = (it * 100f).roundToInt() / 100f)) },
                )
            }
            Row {
                listOf(
                    Triple(Icons.AutoMirrored.Filled.FormatAlignLeft, R.string.text_align_left, 0),
                    Triple(Icons.Default.FormatAlignCenter, R.string.text_align_center, 1),
                    Triple(Icons.AutoMirrored.Filled.FormatAlignRight, R.string.text_align_right, 2),
                ).forEach { (icon, label, value) ->
                    val selected = state.align == value
                    IconButton(
                        onClick = { onChange(state.copy(align = value)) },
                        modifier = Modifier.size(48.dp).semantics { this.selected = selected },
                    ) {
                        Icon(
                            icon,
                            contentDescription = stringResource(label),
                            tint = if (selected) EsquisseColors.StudioAccent else EsquisseColors.StudioPaperDefault,
                        )
                    }
                }
            }
            LabeledBrushSlider(
                label = stringResource(R.string.text_angle_label),
                valueText = stringResource(R.string.text_angle, state.angleDeg.roundToInt()),
                value = state.angleDeg,
                range = -45f..45f,
                onValueChange = { onChange(state.copy(angleDeg = it)) },
            )
            if (state.angleDeg != 0f) {
                AtelierChip(stringResource(R.string.text_angle_reset), false) { onChange(state.copy(angleDeg = 0f)) }
            }
            if (state.editingLayerId < 0) {
                SwitchRow(stringResource(R.string.text_editable_layer), state.editable) { onChange(state.copy(editable = it)) }
                if (!state.editable) {
                    SwitchRow(stringResource(R.string.text_new_layer), state.newLayer) { onChange(state.copy(newLayer = it)) }
                }
            } else if (state.argb != null) {
                AtelierChip(stringResource(R.string.text_use_active_color), false) { onChange(state.copy(argb = null)) }
            }
        }
    }
    toDelete?.let { font ->
        AlertDialog(
            onDismissRequest = { toDelete = null },
            title = { Text(stringResource(R.string.font_delete_title)) },
            text = { Text(stringResource(R.string.font_delete_message, font.displayName)) },
            confirmButton = {
                TextButton(onClick = {
                    toDelete = null
                    onDeleteFont(font)
                }) { Text(stringResource(R.string.font_delete_confirm)) }
            },
            dismissButton = { TextButton(onClick = { toDelete = null }) { Text(stringResource(R.string.action_cancel)) } },
        )
    }
}

/** Polices livrées, puis polices importées et leur gestion. */
@OptIn(ExperimentalLayoutApi::class)
@Composable
private fun FontPicker(
    state: TextToolState,
    fonts: List<ImportedFont>,
    onChange: (TextToolState) -> Unit,
    onImportFont: (() -> Unit)?,
    onDelete: (ImportedFont) -> Unit,
) {
    FlowRow(horizontalArrangement = Arrangement.spacedBy(6.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
        TEXT_FONTS.forEachIndexed { idx, spec ->
            AtelierChoiceChip(stringResource(spec.labelRes), state.importedFontId == null && state.fontIndex == idx) {
                onChange(state.withBuiltInFont(idx))
            }
        }
        fonts.forEach { font ->
            AtelierChoiceChip(font.displayName, state.importedFontId == font.id) { onChange(state.withImportedFont(font.id)) }
        }
        // Police retirée du catalogue mais encore copiée dans le feuillet : elle reste affichée et utilisable ici.
        val orphan = state.importedFontId?.takeIf { id -> fonts.none { it.id == id } }
        if (orphan != null) AtelierChoiceChip(stringResource(R.string.font_kept_in_sheet), true) {}
    }
    if (onImportFont != null) {
        FlowRow(horizontalArrangement = Arrangement.spacedBy(6.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
            AtelierChip(stringResource(R.string.font_import), false, onClick = onImportFont)
            fonts.firstOrNull { it.id == state.importedFontId }?.let { font ->
                AtelierChip(stringResource(R.string.font_delete_named, font.displayName), false) { onDelete(font) }
            }
        }
        Text(
            stringResource(R.string.font_import_note, FONT_LIMIT_MIB),
            color = EsquisseColors.StudioMutedLight,
            fontSize = 12.sp,
        )
    }
}
