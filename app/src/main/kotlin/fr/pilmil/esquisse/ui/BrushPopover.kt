package fr.pilmil.esquisse.ui

import androidx.annotation.StringRes
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.StrokeJoin
import androidx.compose.ui.graphics.drawscope.DrawScope
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.graphics.luminance
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.engine.EsquisseConstants
import kotlin.math.PI
import kotlin.math.sin

data class BrushDescriptor(
    val id: Int,
    @StringRes val nameRes: Int,
    val minSizePx: Float = 2f,
    val maxSizePx: Float = 64f,
    val defaultSizePx: Float = 16f,
    val defaultOpacity: Float = 1.0f,
)

val ERASER_DESCRIPTOR: BrushDescriptor = BrushDescriptor(
    id = EsquisseConstants.BRUSH_ERASER,
    nameRes = R.string.tool_eraser,
    minSizePx = 2f,
    maxSizePx = 128f,
    defaultSizePx = 16f,
    defaultOpacity = 1.0f,
)

val ALL_BRUSHES: List<BrushDescriptor> = listOf(
    BrushDescriptor(
        id = EsquisseConstants.BRUSH_PENCIL,
        nameRes = R.string.tool_pencil,
        minSizePx = 1f,
        maxSizePx = 32f,
        defaultSizePx = 4f,
        defaultOpacity = 0.90f,
    ),
    BrushDescriptor(
        id = EsquisseConstants.BRUSH_PEN,
        nameRes = R.string.tool_pen,
        minSizePx = 1f,
        maxSizePx = 24f,
        defaultSizePx = 3f,
        defaultOpacity = 1.0f,
    ),
    BrushDescriptor(
        id = EsquisseConstants.BRUSH_BRUSH,
        nameRes = R.string.tool_brush,
        minSizePx = 2f,
        maxSizePx = 96f,
        defaultSizePx = 16f,
        defaultOpacity = 0.85f,
    ),
    BrushDescriptor(
        id = EsquisseConstants.BRUSH_MARKER,
        nameRes = R.string.tool_marker,
        minSizePx = 4f,
        maxSizePx = 64f,
        defaultSizePx = 14f,
        defaultOpacity = 1.0f,
    ),
    BrushDescriptor(
        id = EsquisseConstants.BRUSH_SOFT,
        nameRes = R.string.tool_soft_brush,
        minSizePx = 2f,
        maxSizePx = 96f,
        defaultSizePx = 24f,
        defaultOpacity = 0.60f,
    ),
    BrushDescriptor(
        id = EsquisseConstants.BRUSH_WATERCOLOR,
        nameRes = R.string.tool_watercolor,
        minSizePx = 8f,
        maxSizePx = 160f,
        defaultSizePx = 40f,
        defaultOpacity = 0.60f,
    ),
    BrushDescriptor(
        id = EsquisseConstants.BRUSH_SMUDGE,
        nameRes = R.string.tool_smudge,
        minSizePx = 4f,
        maxSizePx = 128f,
        defaultSizePx = 24f,
        defaultOpacity = 0.70f,
    ),
)

val ALL_BRUSHES_INCLUDING_ERASER: List<BrushDescriptor> = ALL_BRUSHES + ERASER_DESCRIPTOR

fun getBrushDescriptor(brushId: Int): BrushDescriptor {
    if (brushId == EsquisseConstants.BRUSH_ERASER) return ERASER_DESCRIPTOR
    return ALL_BRUSHES.firstOrNull { it.id == brushId } ?: ALL_BRUSHES.first()
}

@Composable
fun BrushPopover(
    selectedBrushId: Int,
    isEraserActive: Boolean,
    previewColorArgb: Int,
    onSelectBrush: (Int) -> Unit,
    modifier: Modifier = Modifier,
) {
    val rawColor = Color(previewColorArgb)
    // Assure un contraste lisible sur le fond sombre du popover si la couleur active est très sombre
    val strokeColor = if (rawColor.luminance() < 0.16f) EsquisseColors.StudioPaperDefault else rawColor

    Surface(
        color = EsquisseColors.StudioFloatingBg,
        shape = RoundedCornerShape(20.dp),
        tonalElevation = 6.dp,
        modifier = modifier
            .width(276.dp)
            .border(1.dp, EsquisseColors.StudioBorder, RoundedCornerShape(20.dp)),
    ) {
        Column(
            verticalArrangement = Arrangement.spacedBy(4.dp),
            modifier = Modifier.padding(10.dp),
        ) {
            ALL_BRUSHES.forEach { brush ->
                val isSelected = !isEraserActive && selectedBrushId == brush.id
                Row(
                    verticalAlignment = Alignment.CenterVertically,
                    modifier = Modifier
                        .fillMaxWidth()
                        .height(50.dp)
                        .clip(RoundedCornerShape(14.dp))
                        .background(
                            if (isSelected) Color(0x28FFD580) else Color.Transparent,
                        )
                        .border(
                            width = if (isSelected) 1.5.dp else 0.dp,
                            color = if (isSelected) EsquisseColors.StudioAccent else Color.Transparent,
                            shape = RoundedCornerShape(14.dp),
                        )
                        .clickable(role = Role.Button) { onSelectBrush(brush.id) }
                        .padding(horizontal = 12.dp),
                ) {
                    Text(
                        text = stringResource(brush.nameRes),
                        color = if (isSelected) EsquisseColors.StudioAccent else EsquisseColors.StudioPaperDefault,
                        fontSize = 14.sp,
                        fontWeight = if (isSelected) FontWeight.SemiBold else FontWeight.Normal,
                        modifier = Modifier.width(104.dp),
                    )
                    Spacer(modifier = Modifier.width(8.dp))
                    Canvas(
                        modifier = Modifier
                            .weight(1f)
                            .height(30.dp),
                    ) {
                        drawBrushPreviewStroke(brush.id, strokeColor)
                    }
                }
            }
        }
    }
}

private fun DrawScope.drawBrushPreviewStroke(brushId: Int, color: Color) {
    val w = size.width
    val h = size.height
    val midY = h * 0.5f
    val amp = h * 0.28f

    fun waveY(t: Float): Float = midY - sin(t * 2f * PI).toFloat() * amp

    when (brushId) {
        EsquisseConstants.BRUSH_PENCIL -> {
            // Trait granuleux discontinu évoquant la mine graphite sur papier
            val steps = 42
            for (i in 0..steps) {
                val t = i / steps.toFloat()
                val x = w * 0.06f + w * 0.88f * t
                val y = waveY(t)
                val taper = sin(t * PI).toFloat().coerceIn(0.25f, 1f)
                val grainAlpha = if (i % 3 == 0) 0.45f else 0.85f
                drawCircle(
                    color = color.copy(alpha = grainAlpha * taper),
                    radius = 1.8.dp.toPx() * (0.6f + 0.5f * taper),
                    center = Offset(x, y + if (i % 2 == 0) 0.7f else -0.7f),
                )
            }
        }

        EsquisseConstants.BRUSH_PEN -> {
            // Plume calligraphique : trait net avec fort effilement aux extrémités
            val steps = 28
            for (i in 0 until steps) {
                val t0 = i / steps.toFloat()
                val t1 = (i + 1) / steps.toFloat()
                val taper = sin(((t0 + t1) * 0.5f) * PI).toFloat().coerceIn(0.15f, 1f)
                drawLine(
                    color = color,
                    start = Offset(w * 0.06f + w * 0.88f * t0, waveY(t0)),
                    end = Offset(w * 0.06f + w * 0.88f * t1, waveY(t1)),
                    strokeWidth = (1.2.dp.toPx() + 3.2.dp.toPx() * taper),
                    cap = StrokeCap.Round,
                )
            }
        }

        EsquisseConstants.BRUSH_BRUSH -> {
            // Pinceau organique souple
            val steps = 28
            for (i in 0 until steps) {
                val t0 = i / steps.toFloat()
                val t1 = (i + 1) / steps.toFloat()
                val taper = sin(((t0 + t1) * 0.5f) * PI).toFloat().coerceIn(0.25f, 1f)
                drawLine(
                    color = color.copy(alpha = 0.92f),
                    start = Offset(w * 0.06f + w * 0.88f * t0, waveY(t0)),
                    end = Offset(w * 0.06f + w * 0.88f * t1, waveY(t1)),
                    strokeWidth = 2.4.dp.toPx() + 4.4.dp.toPx() * taper,
                    cap = StrokeCap.Round,
                )
            }
        }

        EsquisseConstants.BRUSH_MARKER -> {
            // Feutre uniforme net
            val path = Path().apply {
                moveTo(w * 0.06f, waveY(0f))
                for (i in 1..24) {
                    val t = i / 24f
                    lineTo(w * 0.06f + w * 0.88f * t, waveY(t))
                }
            }
            drawPath(
                path = path,
                color = color,
                style = Stroke(
                    width = 3.8.dp.toPx(),
                    cap = StrokeCap.Round,
                    join = StrokeJoin.Round,
                ),
            )
        }

        EsquisseConstants.BRUSH_SOFT -> {
            // Pinceau doux / aérographe à halo dégradé
            val steps = 22
            for (i in 0..steps) {
                val t = i / steps.toFloat()
                val cx = w * 0.08f + w * 0.84f * t
                val cy = waveY(t)
                val r = 9.dp.toPx()
                drawCircle(
                    brush = Brush.radialGradient(
                        colors = listOf(color.copy(alpha = 0.34f), Color.Transparent),
                        center = Offset(cx, cy),
                        radius = r,
                    ),
                    radius = r,
                    center = Offset(cx, cy),
                )
            }
        }

        EsquisseConstants.BRUSH_WATERCOLOR -> {
            // Aquarelle : lavis translucide à bords légèrement pigmentés
            val path = Path().apply {
                moveTo(w * 0.06f, waveY(0f))
                for (i in 1..24) {
                    val t = i / 24f
                    lineTo(w * 0.06f + w * 0.88f * t, waveY(t))
                }
            }
            drawPath(
                path = path,
                color = color.copy(alpha = 0.28f),
                style = Stroke(width = 10.dp.toPx(), cap = StrokeCap.Round, join = StrokeJoin.Round),
            )
            drawPath(
                path = path,
                color = color.copy(alpha = 0.42f),
                style = Stroke(width = 5.5.dp.toPx(), cap = StrokeCap.Round, join = StrokeJoin.Round),
            )
        }

        EsquisseConstants.BRUSH_SMUDGE -> {
            // Estompe : traînée fondue qui s'atténue vers la droite
            val steps = 24
            for (i in 0..steps) {
                val t = i / steps.toFloat()
                val cx = w * 0.08f + w * 0.84f * t
                val cy = waveY(t)
                val fade = (1f - t * 0.78f).coerceIn(0.1f, 1f)
                val r = 6.5.dp.toPx() * (1f - 0.25f * t)
                drawCircle(
                    brush = Brush.radialGradient(
                        colors = listOf(color.copy(alpha = 0.42f * fade), Color.Transparent),
                        center = Offset(cx, cy),
                        radius = r,
                    ),
                    radius = r,
                    center = Offset(cx, cy),
                )
            }
        }
    }
}
