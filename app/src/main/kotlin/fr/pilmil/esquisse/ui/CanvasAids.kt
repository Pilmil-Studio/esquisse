package fr.pilmil.esquisse.ui

import androidx.compose.ui.graphics.nativeCanvas
import android.graphics.Bitmap
import android.graphics.Matrix
import android.graphics.Paint
import android.graphics.PorterDuff
import android.graphics.PorterDuffXfermode
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.border
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.Close
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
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
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.PathEffect
import androidx.compose.ui.graphics.drawscope.drawIntoCanvas
import androidx.compose.ui.layout.onSizeChanged
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.IntSize
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.input.ViewTransform
import kotlin.math.roundToInt

/**
 * Décalque (retour d'essai : « mode oignon pour décalquer ») : un autre feuillet affiché en transparence par-dessus la
 * toile, aligné sur elle (zoom, rotation, miroir). Mélange « produit » : le papier du calque s'efface, seuls ses traits
 * restent visibles. Affichage seulement, rien n'entre dans le dessin.
 */
@Composable
fun TraceOverlay(
    bitmap: Bitmap?,
    opacity: Float,
    transform: ViewTransform,
    mirror: Boolean,
    canvasW: Int,
    canvasH: Int,
) {
    if (bitmap == null || bitmap.isRecycled || canvasW <= 0 || canvasH <= 0) return
    val paint = remember {
        Paint(Paint.ANTI_ALIAS_FLAG or Paint.FILTER_BITMAP_FLAG).apply {
            xfermode = PorterDuffXfermode(PorterDuff.Mode.MULTIPLY)
        }
    }
    val matrix = remember { Matrix() }
    val src = remember { FloatArray(6) }
    val dst = remember { FloatArray(6) }
    Canvas(modifier = Modifier.fillMaxSize()) {
        fun put(i: Int, x: Float, y: Float) {
            val p = transform.canvasToScreen(x, y)
            dst[i] = if (mirror) size.width - p.x else p.x
            dst[i + 1] = p.y
        }
        src[0] = 0f; src[1] = 0f
        src[2] = bitmap.width.toFloat(); src[3] = 0f
        src[4] = 0f; src[5] = bitmap.height.toFloat()
        put(0, 0f, 0f)
        put(2, canvasW.toFloat(), 0f)
        put(4, 0f, canvasH.toFloat())
        matrix.setPolyToPoly(src, 0, dst, 0, 3)
        paint.alpha = (opacity.coerceIn(0f, 1f) * 255f).roundToInt()
        drawIntoCanvas { it.nativeCanvas.drawBitmap(bitmap, matrix, paint) }
    }
}

/**
 * Repères (retour d'essai : « avoir des repères ») : lignes verticales ([guidesX]) et horizontales ([guidesY]) en
 * pixels de toile. Avec [editable], chaque repère a une poignée : on le glisse ; lâché hors de la feuille, il disparaît.
 */
@Composable
fun GuidesOverlay(
    guidesX: List<Float>,
    guidesY: List<Float>,
    transform: ViewTransform,
    mirror: Boolean,
    canvasW: Int,
    canvasH: Int,
    editable: Boolean,
    onChange: (guidesX: List<Float>, guidesY: List<Float>) -> Unit,
) {
    if (guidesX.isEmpty() && guidesY.isEmpty()) return
    var boxSize by remember { mutableStateOf(IntSize.Zero) }
    val transformState = rememberUpdatedState(transform)
    val xs = rememberUpdatedState(guidesX)
    val ys = rememberUpdatedState(guidesY)
    val change = rememberUpdatedState(onChange)
    fun toScreen(x: Float, y: Float): Offset {
        val p = transform.canvasToScreen(x, y)
        return Offset(if (mirror) boxSize.width - p.x else p.x, p.y)
    }
    val guideColor = Color(0xFF3FA7D6)
    Box(modifier = Modifier.fillMaxSize().onSizeChanged { boxSize = it }) {
        Canvas(modifier = Modifier.fillMaxSize()) {
            val dash = PathEffect.dashPathEffect(floatArrayOf(10.dp.toPx(), 6.dp.toPx()))
            guidesX.forEach { gx ->
                drawLine(guideColor, toScreen(gx, 0f), toScreen(gx, canvasH.toFloat()), strokeWidth = 1.5.dp.toPx(), pathEffect = dash)
            }
            guidesY.forEach { gy ->
                drawLine(guideColor, toScreen(0f, gy), toScreen(canvasW.toFloat(), gy), strokeWidth = 1.5.dp.toPx(), pathEffect = dash)
            }
        }
        if (!editable || boxSize == IntSize.Zero) return@Box
        // Poignée : premier point du repère visible à l'écran, un peu en retrait du bord.
        fun handleFor(a: Offset, b: Offset): Offset? {
            val margin = 72f
            for (i in 1 until 40) {
                val t = i / 40f
                val p = Offset(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t)
                if (p.x in margin..(boxSize.width - margin) && p.y in (margin * 1.8f)..(boxSize.height - margin)) return p
            }
            return null
        }
        fun commitDrop() {
            // Repère lâché hors de la feuille : retiré (geste habituel des logiciels de dessin).
            val keptX = xs.value.filter { it in 0f..canvasW.toFloat() }
            val keptY = ys.value.filter { it in 0f..canvasH.toFloat() }
            if (keptX.size != xs.value.size || keptY.size != ys.value.size) change.value(keptX, keptY)
        }
        guidesX.forEachIndexed { i, gx ->
            val top = toScreen(gx, 0f)
            val bottom = toScreen(gx, canvasH.toFloat())
            val h = handleFor(top, bottom) ?: return@forEachIndexed
            androidx.compose.runtime.key("x$i") {
                val hState = rememberUpdatedState(h)
                CanvasHandle(
                    at = h,
                    color = guideColor,
                    description = stringResource(R.string.guide_line_vertical, i + 1),
                    axes = GuideGeometry.nudgeAxes(top, bottom),
                    onDragEnd = { commitDrop() },
                    extraActions = listOf(
                        HandleAction(stringResource(R.string.guide_line_remove)) {
                            change.value(xs.value.filterIndexed { k, _ -> k != i }, ys.value)
                        },
                    ),
                    onDrag = { delta ->
                        if (xs.value.getOrNull(i) == null) return@CanvasHandle
                        val target = hState.value + delta
                        val c = transformState.value.screenToCanvas(if (mirror) boxSize.width - target.x else target.x, target.y)
                        val list = xs.value.toMutableList()
                        list[i] = c.x
                        change.value(list, ys.value)
                    },
                )
            }
        }
        guidesY.forEachIndexed { i, gy ->
            val start = toScreen(0f, gy)
            val end = toScreen(canvasW.toFloat(), gy)
            val h = handleFor(start, end) ?: return@forEachIndexed
            androidx.compose.runtime.key("y$i") {
                val hState = rememberUpdatedState(h)
                CanvasHandle(
                    at = h,
                    color = guideColor,
                    description = stringResource(R.string.guide_line_horizontal, i + 1),
                    axes = GuideGeometry.nudgeAxes(start, end),
                    onDragEnd = { commitDrop() },
                    extraActions = listOf(
                        HandleAction(stringResource(R.string.guide_line_remove)) {
                            change.value(xs.value, ys.value.filterIndexed { k, _ -> k != i })
                        },
                    ),
                    onDrag = { delta ->
                        if (ys.value.getOrNull(i) == null) return@CanvasHandle
                        val target = hState.value + delta
                        val c = transformState.value.screenToCanvas(if (mirror) boxSize.width - target.x else target.x, target.y)
                        val list = ys.value.toMutableList()
                        list[i] = c.y
                        change.value(xs.value, list)
                    },
                )
            }
        }
    }
}

/** Réglage du décalque en cours : nom du feuillet, opacité, retirer. */
@Composable
fun TracePill(
    title: String,
    opacity: Float,
    onOpacity: (Float) -> Unit,
    onOpacityDone: () -> Unit,
    onClose: () -> Unit,
) {
    val shape = RoundedCornerShape(16.dp)
    Surface(
        color = EsquisseColors.StudioFloatingBg,
        shape = shape,
        modifier = Modifier.widthIn(max = 520.dp).border(1.dp, EsquisseColors.StudioBorder, shape),
    ) {
        Row(
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(6.dp),
            modifier = Modifier.padding(start = 12.dp, end = 4.dp, top = 4.dp, bottom = 4.dp),
        ) {
            Icon(Icons.Default.Layers, null, tint = EsquisseColors.StudioAccent, modifier = Modifier.size(16.dp))
            Text(
                stringResource(R.string.trace_pill_fmt, title),
                color = EsquisseColors.StudioPaperDefault,
                fontSize = 12.sp,
                maxLines = 1,
                overflow = TextOverflow.Ellipsis,
                modifier = Modifier.widthIn(max = 150.dp),
            )
            Slider(
                value = opacity,
                onValueChange = onOpacity,
                onValueChangeFinished = onOpacityDone,
                valueRange = 0.1f..0.9f,
                colors = studioSliderColors(),
                modifier = Modifier.width(140.dp),
            )
            IconButton(onClick = onClose, modifier = Modifier.size(48.dp)) {
                Icon(Icons.Default.Close, stringResource(R.string.trace_remove), tint = EsquisseColors.StudioMutedLight)
            }
        }
    }
}

/** Mode repères : ajouter un repère vertical ou horizontal (au centre), tout effacer, terminer. */
@OptIn(ExperimentalLayoutApi::class)
@Composable
fun GuidesPill(onAddVertical: () -> Unit, onAddHorizontal: () -> Unit, onClear: () -> Unit, onDone: () -> Unit) {
    val shape = RoundedCornerShape(16.dp)
    Surface(
        color = EsquisseColors.StudioFloatingBg,
        shape = shape,
        modifier = Modifier.border(1.dp, EsquisseColors.StudioBorder, shape),
    ) {
        FlowRow(
            horizontalArrangement = Arrangement.spacedBy(6.dp),
            verticalArrangement = Arrangement.spacedBy(2.dp),
            modifier = Modifier.padding(horizontal = 8.dp, vertical = 4.dp),
        ) {
            AtelierChip(stringResource(R.string.guides_add_vertical), false, onClick = onAddVertical)
            AtelierChip(stringResource(R.string.guides_add_horizontal), false, onClick = onAddHorizontal)
            AtelierChip(stringResource(R.string.guides_clear), false, onClick = onClear)
            AtelierChip(stringResource(R.string.guides_done), true, onClick = onDone)
        }
    }
}
