package fr.pilmil.esquisse.ui

import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.size
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.PathEffect
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.hapticfeedback.HapticFeedbackType
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.platform.LocalHapticFeedback
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.drawText
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.rememberTextMeasurer
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.atelier.AtelierController
import fr.pilmil.esquisse.atelier.ComicPanelSettings
import fr.pilmil.esquisse.atelier.StudioAids
import fr.pilmil.esquisse.input.ViewTransform
import kotlin.math.atan2
import kotlin.math.cos
import kotlin.math.roundToInt
import kotlin.math.sin

/** Planche calée sur la feuille : cases numérotées dans le sens de lecture, coupe du fond perdu en tirets. */
@Composable
internal fun ComicPanelOverlay(
    aids: StudioAids,
    transform: ViewTransform,
    mirror: Boolean,
    canvasW: Int,
    canvasH: Int,
) {
    val settings = aids.comic ?: return
    if (canvasW <= 0 || canvasH <= 0) return
    val measurer = rememberTextMeasurer()
    Canvas(Modifier.fillMaxSize()) {
        fun screen(x: Float, y: Float): Offset {
            val s = transform.canvasToScreen(x, y)
            return Offset(if (mirror) size.width - s.x else s.x, s.y)
        }
        fun outline(left: Float, top: Float, right: Float, bottom: Float) = Path().apply {
            val corners = listOf(screen(left, top), screen(right, top), screen(right, bottom), screen(left, bottom))
            moveTo(corners[0].x, corners[0].y)
            corners.drop(1).forEach { lineTo(it.x, it.y) }
            close()
        }
        val dpi = ComicPanelSettings.dpiFor(aids.paperDpi, canvasW)
        val halo = Color(0xB3F9F8F6)
        val ink = Color(0xCC141413)
        settings.panels(canvasW, canvasH, dpi).forEachIndexed { index, panel ->
            val path = outline(panel.x, panel.y, panel.x + panel.w, panel.y + panel.h)
            drawPath(path, halo, style = Stroke(3.dp.toPx()))
            drawPath(path, ink, style = Stroke(1.dp.toPx()))
            val at = screen(panel.x + panel.w / 2f, panel.y + panel.h / 2f)
            val label = measurer.measure(
                (index + 1).toString(),
                TextStyle(color = ink, fontSize = 14.sp, fontFamily = FontFamily.Monospace, background = halo),
            )
            drawText(label, topLeft = Offset(at.x - label.size.width / 2f, at.y - label.size.height / 2f))
        }
        val bleed = settings.bleedPx(dpi)
        if (bleed > 0f) {
            val trim = outline(bleed, bleed, canvasW - bleed, canvasH - bleed)
            drawPath(trim, halo, style = Stroke(3.dp.toPx()))
            drawPath(
                trim,
                ink,
                style = Stroke(1.dp.toPx(), pathEffect = PathEffect.dashPathEffect(floatArrayOf(12f, 8f))),
            )
        }
    }
}

/** Planches, ombrage et process-book dans l'onglet Toile de l'Atelier. */
@Composable
internal fun StudioAidsSection(controller: AtelierController) {
    ComicSection(controller.aids)
    ShadowSection(controller.aids)
    BookSection(controller.aids)
}

@Composable
private fun Stepper(label: String, value: Int, shown: String, range: IntRange, onChange: (Int) -> Unit) {
    Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(6.dp)) {
        Text(label, color = EsquisseColors.StudioPaperDefault, fontSize = 12.sp, modifier = Modifier.weight(1f))
        AtelierChip("−", false, enabled = value > range.first) { onChange(value - 1) }
        Text(shown, color = EsquisseColors.StudioPaperDefault, fontSize = 12.sp, fontFamily = FontFamily.Monospace)
        AtelierChip("+", false, enabled = value < range.last) { onChange(value + 1) }
    }
}

@Composable
private fun ComicSection(aids: StudioAids) {
    HorizontalDivider(color = EsquisseColors.StudioBorder)
    SectionTitle(stringResource(R.string.aids_comic_title))
    val settings = aids.comic
    SwitchRow(stringResource(R.string.aids_comic_show), settings != null) { on ->
        aids.setComicPanels(if (on) ComicPanelSettings() else null)
    }
    if (settings == null) return
    Stepper(stringResource(R.string.aids_comic_cols), settings.cols, "${settings.cols}", 1..ComicPanelSettings.MAX_COLS) {
        aids.setComicPanels(settings.copy(cols = it))
    }
    Stepper(stringResource(R.string.aids_comic_rows), settings.rows, "${settings.rows}", 1..ComicPanelSettings.MAX_ROWS) {
        aids.setComicPanels(settings.copy(rows = it))
    }
    Stepper(
        stringResource(R.string.aids_comic_bleed),
        settings.bleedMm,
        stringResource(R.string.aids_mm, settings.bleedMm),
        0..ComicPanelSettings.MAX_BLEED_MM,
    ) { aids.setComicPanels(settings.copy(bleedMm = it)) }
    Stepper(
        stringResource(R.string.aids_comic_gutter),
        settings.gutterMm,
        stringResource(R.string.aids_mm, settings.gutterMm),
        0..ComicPanelSettings.MAX_GUTTER_MM,
    ) { aids.setComicPanels(settings.copy(gutterMm = it)) }
    SwitchRow(stringResource(R.string.aids_comic_manga), settings.manga) {
        aids.setComicPanels(settings.copy(manga = it))
    }
}

/** Ombre bleutée à 40 %, posée en mode produit. */
private const val SHADOW_ARGB = 0x66303A66
private val SHADOW_DISTANCES = listOf(8, 16, 24, 40, 64, 96)

@OptIn(ExperimentalLayoutApi::class)
@Composable
private fun ShadowSection(aids: StudioAids) {
    var angle by rememberSaveable { mutableIntStateOf(225) }
    var distance by rememberSaveable { mutableIntStateOf(2) }
    HorizontalDivider(color = EsquisseColors.StudioBorder)
    SectionTitle(stringResource(R.string.aids_shadow_title))
    Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(12.dp)) {
        LightDial(angle) { angle = it }
        Text(
            "${stringResource(R.string.aids_shadow_light)} $angle°",
            color = EsquisseColors.StudioPaperDefault,
            fontSize = 12.sp,
            fontFamily = FontFamily.Monospace,
        )
    }
    Stepper(
        stringResource(R.string.aids_shadow_distance),
        distance,
        stringResource(R.string.aids_px, SHADOW_DISTANCES[distance]),
        0..SHADOW_DISTANCES.lastIndex,
    ) { distance = it }
    FlowRow {
        AtelierChip(stringResource(R.string.aids_shadow_apply), false) {
            aids.addShadow(angle, SHADOW_DISTANCES[distance], SHADOW_ARGB)
        }
    }
}

/** Cadran de la direction d'où vient la lumière, par crans de 15°. */
@Composable
private fun LightDial(angle: Int, onChange: (Int) -> Unit) {
    val haptics = LocalHapticFeedback.current
    val description = "${stringResource(R.string.aids_shadow_light)} $angle°"
    Canvas(
        Modifier
            .size(72.dp)
            .semantics { contentDescription = description }
            .pointerInput(Unit) {
                detectTapGestures { p ->
                    val degrees = Math.toDegrees(atan2(p.y - size.height / 2f, p.x - size.width / 2f).toDouble())
                    haptics.performHapticFeedback(HapticFeedbackType.TextHandleMove)
                    onChange(Math.floorMod((degrees / 15.0).roundToInt() * 15, 360))
                }
            },
    ) {
        val radius = size.minDimension / 2f - 8.dp.toPx()
        val radians = Math.toRadians(angle.toDouble())
        val sun = Offset(center.x + radius * cos(radians).toFloat(), center.y + radius * sin(radians).toFloat())
        drawCircle(EsquisseColors.StudioOutline, radius, style = Stroke(1.dp.toPx()))
        drawLine(EsquisseColors.StudioAccent, sun, center, strokeWidth = 2.dp.toPx())
        drawCircle(EsquisseColors.StudioAccent, 7.dp.toPx(), sun)
    }
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
private fun BookSection(aids: StudioAids) {
    val title = stringResource(R.string.aids_book_title)
    val saver = rememberLauncherForActivityResult(ActivityResultContracts.CreateDocument("application/pdf")) { uri ->
        if (uri != null) aids.exportProcessBook(uri, title)
    }
    HorizontalDivider(color = EsquisseColors.StudioBorder)
    SectionTitle(title)
    FlowRow {
        AtelierChip(stringResource(R.string.aids_book_export), false, enabled = !aids.exportingBook) {
            saver.launch("process-book.pdf")
        }
    }
}
