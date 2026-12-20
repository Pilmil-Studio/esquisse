package fr.pilmil.esquisse.ui

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.gestures.detectDragGestures
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.imePadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.Check
import androidx.compose.material.icons.filled.Close
import androidx.compose.material3.Checkbox
import androidx.compose.material3.FilterChip
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Slider
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.layout.onSizeChanged
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.IntSize
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.engine.TextLayerInfo
import fr.pilmil.esquisse.input.ViewTransform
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
) {
    val fontId: String get() = TEXT_FONTS.getOrElse(fontIndex) { TEXT_FONTS[0] }.assetName

    fun toLayerInfo(activeArgb: Int) = TextLayerInfo(
        x = canvasX, y = canvasY, fontPx = fontSizePx, angleDeg = angleDeg,
        argb = argb ?: activeArgb, align = align, fontId = fontId, text = text,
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

/** Surimpression interactive pour positionner le texte sur la toile au doigt. */
@Composable
fun TextPlacementOverlay(
    state: TextToolState,
    colorArgb: Int,
    transform: ViewTransform,
    mirror: Boolean,
    onMove: (Float, Float) -> Unit,
    modifier: Modifier = Modifier,
) {
    var boxSize by remember { mutableStateOf(IntSize.Zero) }
    val density = LocalDensity.current

    fun project(cx: Float, cy: Float): Offset {
        val p = transform.canvasToScreen(cx, cy)
        return Offset(if (mirror) boxSize.width - p.x else p.x, p.y)
    }

    Box(
        modifier = modifier
            .fillMaxSize()
            .onSizeChanged { boxSize = it }
            .pointerInput(transform, mirror) {
                detectDragGestures { change, drag ->
                    change.consume()
                    val sx = if (mirror) -drag.x else drag.x
                    val dx = (sx * cos(-transform.rotationRad) - drag.y * sin(-transform.rotationRad)) / transform.zoom
                    val dy = (sx * sin(-transform.rotationRad) + drag.y * cos(-transform.rotationRad)) / transform.zoom
                    onMove(state.canvasX + dx, state.canvasY + dy)
                }
            },
    ) {
        val anchor = project(state.canvasX, state.canvasY)
        Canvas(Modifier.fillMaxSize()) {
            val r = 10.dp.toPx()
            drawCircle(Color(0xAA000000), r + 1.5.dp.toPx(), anchor, style = Stroke(3.dp.toPx()))
            drawCircle(EsquisseColors.StudioAccent, r, anchor, style = Stroke(2.dp.toPx()))
            drawLine(EsquisseColors.StudioAccent, Offset(anchor.x - r * 1.4f, anchor.y), Offset(anchor.x + r * 1.4f, anchor.y), 1.5.dp.toPx())
            drawLine(EsquisseColors.StudioAccent, Offset(anchor.x, anchor.y - r * 1.4f), Offset(anchor.x, anchor.y + r * 1.4f), 1.5.dp.toPx())
        }
        if (state.text.isNotEmpty() && boxSize.width > 0) {
            val approxSp = with(density) { (state.fontSizePx * transform.zoom).coerceIn(10f, 360f).toSp() }
            val family = when (state.fontIndex) {
                1 -> FontFamily.Serif
                2 -> FontFamily.Monospace
                else -> FontFamily.SansSerif
            }
            val weight = if (state.fontIndex == 3) FontWeight.Black else FontWeight.Normal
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
                modifier = Modifier.padding(start = offsetDp.x.coerceAtLeast(0f).dp, top = offsetDp.y.coerceAtLeast(0f).dp),
            )
        }
    }
}

/** Barre flottante de saisie et réglage de l'outil Texte. */
@Composable
fun TextToolBar(
    state: TextToolState,
    onChange: (TextToolState) -> Unit,
    onCancel: () -> Unit,
    onApply: () -> Unit,
    modifier: Modifier = Modifier,
) {
    Surface(
        color = EsquisseColors.StudioFloatingBg,
        shape = RoundedCornerShape(20.dp),
        modifier = modifier
            .widthIn(max = 520.dp)
            .imePadding()
            .border(1.dp, EsquisseColors.StudioBorder, RoundedCornerShape(20.dp)),
    ) {
        Column(verticalArrangement = Arrangement.spacedBy(6.dp), modifier = Modifier.padding(12.dp)) {
            Row(verticalAlignment = Alignment.CenterVertically, modifier = Modifier.fillMaxWidth()) {
                Text(
                    text = stringResource(R.string.tool_text),
                    style = MaterialTheme.typography.titleSmall,
                    color = Color.White,
                    modifier = Modifier.weight(1f),
                )
                IconButton(onClick = onCancel) {
                    Icon(Icons.Default.Close, contentDescription = stringResource(R.string.action_cancel), tint = Color.White)
                }
                IconButton(onClick = onApply, enabled = state.text.isNotBlank()) {
                    Icon(Icons.Default.Check, contentDescription = stringResource(R.string.text_apply), tint = EsquisseColors.StudioAccent)
                }
            }
            OutlinedTextField(
                value = state.text,
                onValueChange = { onChange(state.copy(text = it)) },
                placeholder = { Text(stringResource(R.string.text_placeholder)) },
                maxLines = 3,
                modifier = Modifier.fillMaxWidth().heightIn(max = 110.dp),
            )
            Row(horizontalArrangement = Arrangement.spacedBy(6.dp), modifier = Modifier.fillMaxWidth()) {
                TEXT_FONTS.forEachIndexed { idx, spec ->
                    FilterChip(
                        selected = state.fontIndex == idx,
                        onClick = { onChange(state.copy(fontIndex = idx)) },
                        label = { Text(stringResource(spec.labelRes), fontSize = 12.sp) },
                        modifier = Modifier.weight(1f),
                    )
                }
            }
            Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(4.dp)) {
                Text(stringResource(R.string.text_size, state.fontSizePx.roundToInt()), color = Color.White, fontSize = 12.sp)
                Slider(
                    value = state.fontSizePx,
                    onValueChange = { onChange(state.copy(fontSizePx = it)) },
                    valueRange = 16f..240f,
                    modifier = Modifier.weight(1f),
                )
                IconButton(onClick = { onChange(state.copy(align = 0)) }) {
                    Icon(Icons.AutoMirrored.Filled.FormatAlignLeft, contentDescription = null, tint = if (state.align == 0) EsquisseColors.StudioAccent else Color.White)
                }
                IconButton(onClick = { onChange(state.copy(align = 1)) }) {
                    Icon(Icons.Default.FormatAlignCenter, contentDescription = null, tint = if (state.align == 1) EsquisseColors.StudioAccent else Color.White)
                }
                IconButton(onClick = { onChange(state.copy(align = 2)) }) {
                    Icon(Icons.AutoMirrored.Filled.FormatAlignRight, contentDescription = null, tint = if (state.align == 2) EsquisseColors.StudioAccent else Color.White)
                }
            }
            Row(verticalAlignment = Alignment.CenterVertically, modifier = Modifier.fillMaxWidth()) {
                Text(
                    text = stringResource(R.string.text_angle, state.angleDeg.roundToInt()),
                    color = Color.White,
                    fontSize = 12.sp,
                    modifier = Modifier.clickable { onChange(state.copy(angleDeg = 0f)) },
                )
                Spacer(Modifier.width(8.dp))
                Slider(
                    value = state.angleDeg,
                    onValueChange = { onChange(state.copy(angleDeg = it)) },
                    valueRange = -45f..45f,
                    modifier = Modifier.weight(1f),
                )
                if (state.editingLayerId < 0 && !state.editable) {
                    Checkbox(checked = state.newLayer, onCheckedChange = { onChange(state.copy(newLayer = it)) })
                    Text(stringResource(R.string.text_new_layer), color = Color.White, fontSize = 12.sp)
                }
            }
            if (state.editingLayerId < 0) {
                Row(verticalAlignment = Alignment.CenterVertically, modifier = Modifier.fillMaxWidth()) {
                    Checkbox(checked = state.editable, onCheckedChange = { onChange(state.copy(editable = it)) })
                    Text(stringResource(R.string.text_editable_layer), color = Color.White, fontSize = 12.sp)
                }
            } else if (state.argb != null) {
                FilterChip(
                    selected = false,
                    onClick = { onChange(state.copy(argb = null)) },
                    label = { Text(stringResource(R.string.text_use_active_color), fontSize = 12.sp) },
                )
            }
        }
    }
}
