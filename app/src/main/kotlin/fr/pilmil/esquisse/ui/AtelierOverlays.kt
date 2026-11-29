package fr.pilmil.esquisse.ui

import android.graphics.Bitmap
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.gestures.detectDragGestures
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.offset
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Slider
import androidx.compose.material3.SliderDefaults
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateMapOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.graphics.drawscope.clipPath
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.layout.onSizeChanged
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.IntOffset
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.atelier.AtelierController
import fr.pilmil.esquisse.atelier.DisplayOptions
import fr.pilmil.esquisse.atelier.HistoryTimeline
import fr.pilmil.esquisse.canvas.EsquisseCanvasView
import fr.pilmil.esquisse.canvas.PICKER_PATCH
import fr.pilmil.esquisse.engine.EsquisseConstants
import fr.pilmil.esquisse.input.LoupeGeometry
import fr.pilmil.esquisse.input.ViewTransform
import kotlin.coroutines.resume
import kotlin.coroutines.suspendCoroutine
import kotlin.math.PI
import kotlin.math.cos
import kotlin.math.hypot
import kotlin.math.roundToInt
import kotlin.math.sin

/**
 * Loupe de la pipette : pavé 21 x 21 agrandi, décalé au-dessus du doigt ; l'anneau montre la couleur courante (gauche)
 * et la nouvelle (droite). [tick] change à chaque lecture pour provoquer le redessin.
 */
@Composable
fun PickerLoupe(
    view: EsquisseCanvasView,
    tick: Int,
    fingerX: Float,
    fingerY: Float,
    screenW: Float,
    screenH: Float,
    currentColor: Int,
) {
    val density = LocalDensity.current
    val sizePx = with(density) { 132.dp.toPx() }
    val place = LoupeGeometry.place(fingerX, fingerY, screenW, screenH, sizePx, with(density) { 56.dp.toPx() })
    val cd = stringResource(R.string.picker_loupe_cd)
    Canvas(
        modifier = Modifier
            .offset { IntOffset(place.left.roundToInt(), place.top.roundToInt()) }
            .size(132.dp)
            .semantics { contentDescription = cd },
    ) {
        tick.hashCode()
        val ring = 8.dp.toPx()
        val inner = size.width - 2 * ring
        val circle = Path().apply { addOval(androidx.compose.ui.geometry.Rect(ring, ring, ring + inner, ring + inner)) }
        clipPath(circle) {
            val cell = inner / PICKER_PATCH
            for (i in 0 until PICKER_PATCH * PICKER_PATCH) {
                drawRect(
                    Color(view.pickerPatch[i]),
                    topLeft = Offset(ring + (i % PICKER_PATCH) * cell, ring + (i / PICKER_PATCH) * cell),
                    size = Size(cell + 0.5f, cell + 0.5f),
                )
            }
        }
        val half = PICKER_PATCH / 2
        drawRect(
            Color.White,
            topLeft = Offset(ring + half * inner / PICKER_PATCH, ring + half * inner / PICKER_PATCH),
            size = Size(inner / PICKER_PATCH, inner / PICKER_PATCH),
            style = Stroke(2.dp.toPx()),
        )
        val arcBox = Size(size.width - ring, size.height - ring)
        drawArc(Color(currentColor), 90f, 180f, false, Offset(ring / 2, ring / 2), arcBox, style = Stroke(ring))
        drawArc(Color(view.pickerColor), 270f, 180f, false, Offset(ring / 2, ring / 2), arcBox, style = Stroke(ring))
        drawCircle(Color(0x99000000), radius = size.width / 2 - 0.5f, style = Stroke(1.dp.toPx()))
    }
}

/** Axes de symétrie en surimpression (hors document) et poignée du centre, déplaçable. */
@Composable
fun SymmetryOverlay(
    display: DisplayOptions,
    transform: ViewTransform,
    canvasW: Int,
    canvasH: Int,
    onCenterChange: (Float, Float) -> Unit,
) {
    if (!display.hasSymmetry) return
    var boxSize by remember { mutableStateOf(androidx.compose.ui.unit.IntSize.Zero) }
    val (cx, cy) = display.resolvedCenter(canvasW, canvasH)
    fun toScreen(x: Float, y: Float): Offset {
        val p = transform.canvasToScreen(x, y)
        return Offset(if (display.mirror) boxSize.width - p.x else p.x, p.y)
    }
    val handle = toScreen(cx, cy)
    val handleState = androidx.compose.runtime.rememberUpdatedState(handle)
    val transformState = androidx.compose.runtime.rememberUpdatedState(transform)
    val cd = stringResource(R.string.sym_center_handle)
    Box(modifier = Modifier.fillMaxSize().onSizeChanged { boxSize = it }) {
        Canvas(modifier = Modifier.fillMaxSize()) {
            val axis = Color(0xCCFFD580)
            val dash = Stroke(2.dp.toPx(), pathEffect = androidx.compose.ui.graphics.PathEffect.dashPathEffect(floatArrayOf(16f, 10f)))
            val len = hypot(canvasW.toFloat(), canvasH.toFloat())
            fun line(angle: Double) {
                val dx = (cos(angle) * len).toFloat()
                val dy = (sin(angle) * len).toFloat()
                drawLine(axis, toScreen(cx - dx, cy - dy), toScreen(cx + dx, cy + dy), strokeWidth = 2.dp.toPx(),
                    pathEffect = dash.pathEffect)
            }
            when (display.symmetryMode) {
                EsquisseConstants.SYM_VERTICAL -> line(PI / 2)
                EsquisseConstants.SYM_HORIZONTAL -> line(0.0)
                EsquisseConstants.SYM_BOTH -> { line(PI / 2); line(0.0) }
                EsquisseConstants.SYM_RADIAL -> for (k in 0 until display.radialCount) line(PI * k / display.radialCount)
            }
        }
        Box(
            modifier = Modifier
                .offset { IntOffset((handle.x - 24.dp.toPx()).roundToInt(), (handle.y - 24.dp.toPx()).roundToInt()) }
                .size(48.dp)
                .semantics { contentDescription = cd }
                .pointerInput(display.mirror) {
                    detectDragGestures { change, drag ->
                        change.consume()
                        // La position de la poignée évolue de [drag] : on la reconvertit en point de toile.
                        val cur = handleState.value
                        val nx = cur.x + drag.x
                        val ny = cur.y + drag.y
                        val sx = if (display.mirror) boxSize.width - nx else nx
                        val c = transformState.value.screenToCanvas(sx, ny)
                        onCenterChange(c.x, c.y)
                    }
                },
            contentAlignment = Alignment.Center,
        ) {
            Box(
                Modifier
                    .size(22.dp)
                    .clip(CircleShape)
                    .background(Color(0x66FFD580))
                    .border(2.dp, Color(0xFFFFD580), CircleShape),
            )
        }
    }
}

/** Frise d'historique escamotable : vignettes chargées à la demande, curseur, variante à partir de l'étape choisie. */
@Composable
fun HistoryStrip(
    controller: AtelierController,
    onFork: (step: Int) -> Unit,
    onClose: () -> Unit,
    modifier: Modifier = Modifier,
) {
    val count = controller.historyCount
    val samples = remember(count) { HistoryTimeline.sampleSteps(count, 7) }
    val cache = remember(count) { mutableStateMapOf<Int, Bitmap>() }
    var step by remember(count) { mutableIntStateOf(count) }
    var big by remember(count) { mutableStateOf<Bitmap?>(null) }

    // Fermeture de la frise : libère le moteur d'aperçu persistant.
    DisposableEffect(controller) { onDispose { controller.endPreview() } }

    // Les vignettes sont demandées une par une ; le moteur d'aperçu rejoue seulement les étapes manquantes.
    LaunchedEffect(samples) {
        for (s in samples) {
            if (cache.containsKey(s)) continue
            val bmp = suspendCoroutine<Bitmap?> { k -> controller.requestPreview(s, 96) { k.resume(it) } }
            if (bmp != null) cache[s] = bmp
        }
    }
    LaunchedEffect(step, count) {
        if (count <= 0) return@LaunchedEffect
        // Basse résolution pendant le glissement, résolution finale quand le curseur s'arrête.
        val low = suspendCoroutine<Bitmap?> { k -> controller.requestPreview(step, 128) { k.resume(it) } }
        if (low != null) big = low
        kotlinx.coroutines.delay(300)
        val bmp = suspendCoroutine<Bitmap?> { k -> controller.requestPreview(step, 192) { k.resume(it) } }
        if (bmp != null) big = bmp
    }

    Surface(
        color = EsquisseColors.StudioFloatingBg,
        shape = RoundedCornerShape(18.dp),
        modifier = modifier
            .widthIn(max = 660.dp)
            .border(1.dp, EsquisseColors.StudioBorder, RoundedCornerShape(18.dp)),
    ) {
        Column(modifier = Modifier.padding(10.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
            Row(verticalAlignment = Alignment.CenterVertically) {
                Text(
                    if (count <= 0) stringResource(R.string.history_empty)
                    else stringResource(R.string.history_step_fmt, step, count),
                    color = EsquisseColors.StudioPaperDefault,
                    fontSize = 13.sp,
                    modifier = Modifier.weight(1f),
                )
                AtelierChip(stringResource(R.string.history_close), false, onClose)
            }
            if (count > 0) {
                Row(horizontalArrangement = Arrangement.spacedBy(6.dp), verticalAlignment = Alignment.CenterVertically) {
                    big?.let {
                        Image(
                            it.asImageBitmap(), null, contentScale = ContentScale.Fit,
                            modifier = Modifier.size(96.dp).clip(RoundedCornerShape(8.dp)).background(Color(0xFFF7F4EE)),
                        )
                    }
                    Row(horizontalArrangement = Arrangement.spacedBy(4.dp), modifier = Modifier.weight(1f)) {
                        samples.forEach { s ->
                            Box(
                                modifier = Modifier
                                    .weight(1f)
                                    .heightIn(min = 48.dp, max = 64.dp)
                                    .clip(RoundedCornerShape(6.dp))
                                    .background(Color(0xFF3A3A40))
                                    .border(
                                        if (s == step) 2.dp else 0.dp,
                                        if (s == step) EsquisseColors.StudioAccent else Color.Transparent,
                                        RoundedCornerShape(6.dp),
                                    )
                                    .clickable { step = s },
                            ) {
                                cache[s]?.let { Image(it.asImageBitmap(), null, contentScale = ContentScale.Crop, modifier = Modifier.fillMaxSize()) }
                            }
                        }
                    }
                }
                if (count > 1) {
                    Slider(
                        value = step.toFloat(),
                        onValueChange = { step = it.roundToInt().coerceIn(1, count) },
                        valueRange = 1f..count.toFloat(),
                        colors = SliderDefaults.colors(thumbColor = EsquisseColors.StudioAccent, activeTrackColor = EsquisseColors.StudioAccent),
                    )
                }
                AtelierChip(stringResource(R.string.history_fork), true) { onFork(step) }
            }
        }
    }
}

/** Pastille d'état : travail en cours (avec annulation) ou outil de remplissage actif. */
@Composable
fun StatusPill(text: String, actionLabel: String?, onAction: () -> Unit, modifier: Modifier = Modifier) {
    Surface(
        color = EsquisseColors.StudioFloatingBg,
        shape = RoundedCornerShape(18.dp),
        modifier = modifier.border(1.dp, EsquisseColors.StudioBorder, RoundedCornerShape(18.dp)),
    ) {
        Row(
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(8.dp),
            modifier = Modifier.padding(start = 16.dp, end = 6.dp),
        ) {
            Text(text, color = EsquisseColors.StudioPaperDefault, fontSize = 13.sp)
            if (actionLabel != null) AtelierChip(actionLabel, false, onAction)
        }
    }
}
