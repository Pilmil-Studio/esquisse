package fr.pilmil.esquisse.ui

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.layout.size
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.StrokeJoin
import androidx.compose.ui.graphics.drawscope.DrawScope
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.unit.dp
import fr.pilmil.esquisse.engine.EsquisseConstants

/** Icône vectorielle fine (grille 24×24) dédiée à chaque outil de dessin. */
@Composable
fun ToolIcon(
    brushId: Int,
    tint: Color,
    modifier: Modifier = Modifier.size(22.dp),
) {
    Canvas(modifier = modifier) {
        val stroke = Stroke(
            width = 1.8.dp.toPx(),
            cap = StrokeCap.Round,
            join = StrokeJoin.Round,
        )
        when (brushId) {
            EsquisseConstants.BRUSH_PENCIL -> drawPencilIcon(tint, stroke)
            EsquisseConstants.BRUSH_PEN -> drawPenIcon(tint, stroke)
            EsquisseConstants.BRUSH_BRUSH -> drawBrushIcon(tint, stroke)
            EsquisseConstants.BRUSH_MARKER -> drawMarkerIcon(tint, stroke)
            EsquisseConstants.BRUSH_SOFT -> drawSoftBrushIcon(tint, stroke)
            EsquisseConstants.BRUSH_WATERCOLOR -> drawWatercolorIcon(tint, stroke)
            EsquisseConstants.BRUSH_SMUDGE -> drawSmudgeIcon(tint, stroke)
            EsquisseConstants.BRUSH_ERASER -> drawEraserIcon(tint, stroke)
            else -> drawBrushIcon(tint, stroke)
        }
    }
}

private fun DrawScope.drawPencilIcon(tint: Color, stroke: Stroke) {
    val u = size.minDimension / 24f
    val body = Path().apply {
        moveTo(15.5f * u, 4.5f * u)
        lineTo(19.5f * u, 8.5f * u)
        lineTo(8.5f * u, 19.5f * u)
        lineTo(4f * u, 20f * u)
        lineTo(4.5f * u, 15.5f * u)
        close()
    }
    drawPath(body, tint, style = stroke)
    drawLine(tint, Offset(13.5f * u, 6.5f * u), Offset(17.5f * u, 10.5f * u), strokeWidth = stroke.width, cap = StrokeCap.Round)
    drawLine(tint, Offset(5.2f * u, 15.2f * u), Offset(8.8f * u, 18.8f * u), strokeWidth = stroke.width * 0.8f, cap = StrokeCap.Round)
}

private fun DrawScope.drawPenIcon(tint: Color, stroke: Stroke) {
    val u = size.minDimension / 24f
    val nib = Path().apply {
        moveTo(12f * u, 3f * u)
        lineTo(17.5f * u, 11.5f * u)
        lineTo(15.2f * u, 17.5f * u)
        lineTo(8.8f * u, 17.5f * u)
        lineTo(6.5f * u, 11.5f * u)
        close()
    }
    drawPath(nib, tint, style = stroke)
    // Fente et œillet
    drawLine(tint, Offset(12f * u, 3.2f * u), Offset(12f * u, 11.2f * u), strokeWidth = stroke.width * 0.85f, cap = StrokeCap.Round)
    drawCircle(tint, radius = 1.5f * u, center = Offset(12f * u, 12.6f * u), style = stroke)
    // Virole de base
    drawLine(tint, Offset(8.2f * u, 20.5f * u), Offset(15.8f * u, 20.5f * u), strokeWidth = stroke.width, cap = StrokeCap.Round)
}

private fun DrawScope.drawBrushIcon(tint: Color, stroke: Stroke) {
    val u = size.minDimension / 24f
    // Manche court + virole
    val handle = Path().apply {
        moveTo(18.5f * u, 3.5f * u)
        lineTo(20.5f * u, 5.5f * u)
        lineTo(13.5f * u, 12.5f * u)
        lineTo(11.5f * u, 10.5f * u)
        close()
    }
    drawPath(handle, tint, style = stroke)
    // Touffe de poils souple
    val bristles = Path().apply {
        moveTo(11.5f * u, 10.5f * u)
        lineTo(13.5f * u, 12.5f * u)
        cubicTo(12.2f * u, 16.5f * u, 9.2f * u, 19.6f * u, 4.2f * u, 20f * u)
        cubicTo(5.6f * u, 15.6f * u, 7.8f * u, 12.5f * u, 11.5f * u, 10.5f * u)
        close()
    }
    drawPath(bristles, tint, style = stroke)
}

private fun DrawScope.drawMarkerIcon(tint: Color, stroke: Stroke) {
    val u = size.minDimension / 24f
    val body = Path().apply {
        moveTo(15f * u, 3.5f * u)
        lineTo(20.5f * u, 9f * u)
        lineTo(11.5f * u, 18f * u)
        lineTo(6f * u, 12.5f * u)
        close()
    }
    drawPath(body, tint, style = stroke)
    // Pointe biseautée franche
    val chisel = Path().apply {
        moveTo(6.2f * u, 13f * u)
        lineTo(11f * u, 17.8f * u)
        lineTo(6.8f * u, 20.2f * u)
        lineTo(3.8f * u, 19.6f * u)
        lineTo(4.4f * u, 16.2f * u)
        close()
    }
    drawPath(chisel, tint, style = stroke)
    drawLine(tint, Offset(12.6f * u, 5.9f * u), Offset(18.1f * u, 11.4f * u), strokeWidth = stroke.width * 0.85f, cap = StrokeCap.Round)
}

private fun DrawScope.drawSoftBrushIcon(tint: Color, stroke: Stroke) {
    val u = size.minDimension / 24f
    // Dôme arrondi de pinceau doux
    val dome = Path().apply {
        moveTo(7.5f * u, 20f * u)
        lineTo(7.5f * u, 14f * u)
        cubicTo(7.5f * u, 10.5f * u, 16.5f * u, 10.5f * u, 16.5f * u, 14f * u)
        lineTo(16.5f * u, 20f * u)
        close()
    }
    drawPath(dome, tint, style = stroke)
    drawLine(tint, Offset(7.5f * u, 15.8f * u), Offset(16.5f * u, 15.8f * u), strokeWidth = stroke.width * 0.8f, cap = StrokeCap.Round)
    // Halo de 5 points en arc
    val dotR = 1.05f * u
    val dots = listOf(
        Offset(5.5f * u, 9.2f * u),
        Offset(8.3f * u, 6.2f * u),
        Offset(12f * u, 5.0f * u),
        Offset(15.7f * u, 6.2f * u),
        Offset(18.5f * u, 9.2f * u),
    )
    dots.forEach { c -> drawCircle(tint, radius = dotR, center = c) }
}

private fun DrawScope.drawWatercolorIcon(tint: Color, stroke: Stroke) {
    val u = size.minDimension / 24f
    val drop = Path().apply {
        moveTo(12f * u, 3.5f * u)
        cubicTo(16.5f * u, 9.2f * u, 18.5f * u, 12.2f * u, 18.5f * u, 15f * u)
        cubicTo(18.5f * u, 18.7f * u, 15.6f * u, 21f * u, 12f * u, 21f * u)
        cubicTo(8.4f * u, 21f * u, 5.5f * u, 18.7f * u, 5.5f * u, 15f * u)
        cubicTo(5.5f * u, 12.2f * u, 7.5f * u, 9.2f * u, 12f * u, 3.5f * u)
        close()
    }
    drawPath(drop, tint, style = stroke)
    val glint = Path().apply {
        moveTo(9f * u, 15.2f * u)
        cubicTo(9f * u, 17f * u, 10.2f * u, 18f * u, 11.8f * u, 18.2f * u)
    }
    drawPath(glint, tint, style = Stroke(width = stroke.width * 0.8f, cap = StrokeCap.Round))
}

private fun DrawScope.drawSmudgeIcon(tint: Color, stroke: Stroke) {
    val u = size.minDimension / 24f
    // Estompe inclinée vers le bas à gauche
    val tortillon = Path().apply {
        moveTo(16f * u, 4f * u)
        lineTo(19.5f * u, 7.5f * u)
        lineTo(10.5f * u, 16.5f * u)
        lineTo(5.2f * u, 18.2f * u)
        lineTo(7f * u, 13f * u)
        close()
    }
    drawPath(tortillon, tint, style = stroke)
    // Deux ondes courbes de fusion
    val wave1 = Path().apply {
        moveTo(4f * u, 20.5f * u)
        cubicTo(6.5f * u, 19.3f * u, 9.5f * u, 21.5f * u, 12.5f * u, 20.2f * u)
    }
    val wave2 = Path().apply {
        moveTo(13.8f * u, 17.5f * u)
        cubicTo(15.6f * u, 16.8f * u, 17.6f * u, 18.2f * u, 19.5f * u, 17.2f * u)
    }
    drawPath(wave1, tint, style = Stroke(width = stroke.width * 0.85f, cap = StrokeCap.Round))
    drawPath(wave2, tint, style = Stroke(width = stroke.width * 0.85f, cap = StrokeCap.Round))
}

private fun DrawScope.drawEraserIcon(tint: Color, stroke: Stroke) {
    val u = size.minDimension / 24f
    val block = Path().apply {
        moveTo(14.5f * u, 4f * u)
        lineTo(20f * u, 9.5f * u)
        lineTo(10.5f * u, 19f * u)
        lineTo(6.5f * u, 19f * u)
        lineTo(4f * u, 16.5f * u)
        lineTo(4f * u, 14.5f * u)
        close()
    }
    drawPath(block, tint, style = stroke)
    // Bague papier centrale
    drawLine(tint, Offset(9.2f * u, 9.3f * u), Offset(14.7f * u, 14.8f * u), strokeWidth = stroke.width * 0.85f, cap = StrokeCap.Round)
    // Trait d'effacement discret
    drawLine(tint, Offset(13.5f * u, 19.5f * u), Offset(19.5f * u, 19.5f * u), strokeWidth = stroke.width * 0.85f, cap = StrokeCap.Round)
}
