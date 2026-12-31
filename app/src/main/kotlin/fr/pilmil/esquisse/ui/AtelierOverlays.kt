package fr.pilmil.esquisse.ui

import android.graphics.Bitmap
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.Image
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
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.offset
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.selection.selectable
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.Slider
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
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.saveable.rememberSaveable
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
import androidx.compose.ui.platform.LocalConfiguration
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.IntOffset
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.atelier.AtelierController
import fr.pilmil.esquisse.atelier.DisplayOptions
import fr.pilmil.esquisse.atelier.HistoryTimeline
import fr.pilmil.esquisse.atelier.PerspectiveGuideState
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
        CanvasHandle(
            at = handle,
            color = EsquisseColors.StudioAccent,
            description = cd,
            onDrag = { drag ->
                // La position de la poignée évolue de [drag] : on la reconvertit en point de toile.
                val next = handleState.value + drag
                val sx = if (display.mirror) boxSize.width - next.x else next.x
                val c = transformState.value.screenToCanvas(sx, next.y)
                onCenterChange(c.x, c.y)
            },
        )
    }
}

/** Rayons de perspective en surimpression (1–3 points de fuite) et poignées déplaçables. */
@Composable
fun PerspectiveOverlay(
    state: PerspectiveGuideState,
    transform: ViewTransform,
    mirror: Boolean,
    canvasW: Int,
    canvasH: Int,
    showHandles: Boolean,
    onPointMove: (index: Int, x: Float, y: Float) -> Unit,
) {
    if (state.vpCount <= 0) return
    var boxSize by remember { mutableStateOf(androidx.compose.ui.unit.IntSize.Zero) }
    fun toScreen(x: Float, y: Float): Offset {
        val p = transform.canvasToScreen(x, y)
        return Offset(if (mirror) boxSize.width - p.x else p.x, p.y)
    }
    val transformState = androidx.compose.runtime.rememberUpdatedState(transform)
    Box(modifier = Modifier.fillMaxSize().onSizeChanged { boxSize = it }) {
        Canvas(modifier = Modifier.fillMaxSize()) {
            val rayColors = listOf(Color(0x667EC8E3), Color(0x66A5D6A7), Color(0x66CE93D8))
            for (k in 0 until state.vpCount.coerceAtMost(3)) {
                val (vx, vy) = state.pointAt(k)
                val center = toScreen(vx, vy)
                val col = rayColors[k]
                val len = perspectiveRayLength(vx, vy, canvasW, canvasH)
                for (ang in perspectiveRayAngles(vx, vy, canvasW, canvasH)) {
                    val end = toScreen(vx + (cos(ang) * len).toFloat(), vy + (sin(ang) * len).toFloat())
                    drawLine(col, center, end, strokeWidth = 1.dp.toPx())
                }
            }
            if (state.vpCount >= 2) {
                val p0 = toScreen(state.vp1X, state.vp1Y)
                val p1 = toScreen(state.vp2X, state.vp2Y)
                drawLine(Color(0x88FFD580), p0, p1, strokeWidth = 1.5.dp.toPx())
            }
        }
        if (showHandles) {
            val handleColors = listOf(Color(0xFF7EC8E3), Color(0xFFA5D6A7), Color(0xFFCE93D8))
            for (k in 0 until state.vpCount.coerceAtMost(3)) {
                val (vx, vy) = state.pointAt(k)
                val sp = toScreen(vx, vy)
                val spState = androidx.compose.runtime.rememberUpdatedState(sp)
                CanvasHandle(
                    at = sp,
                    color = handleColors[k],
                    description = stringResource(R.string.persp_handle, k + 1),
                    onDrag = { drag ->
                        val next = spState.value + drag
                        val sx = if (mirror) boxSize.width - next.x else next.x
                        val c = transformState.value.screenToCanvas(sx, next.y)
                        onPointMove(k, c.x, c.y)
                    },
                )
            }
        }
    }
}

data class ShapeGuideState(
    val type: Int = 0, // 0 = off, 1 = règle, 2 = ellipse, 3 = règles parallèles, 4 = lignes de vitesse
    val cx: Float = 600f,
    val cy: Float = 960f,
    val rx: Float = 260f,
    val ry: Float = 150f,
    val angleDeg: Float = 0f,
    val snap: Boolean = true,
)

/**
 * Surimpression du guide Règle / Ellipse (hors document). Tant que le guide est actif, deux poignées restent sur la
 * toile : la ronde le déplace, la carrée le fait pivoter autour de son centre.
 */
@Composable
fun ShapeGuideOverlay(
    state: ShapeGuideState,
    transform: ViewTransform,
    mirror: Boolean,
    canvasW: Int,
    canvasH: Int,
    onMoveCenter: (Float, Float) -> Unit,
    onRotate: (angleDeg: Float) -> Unit,
) {
    if (state.type == 0) return
    var boxSize by remember { mutableStateOf(androidx.compose.ui.unit.IntSize.Zero) }
    fun toScreen(x: Float, y: Float): Offset {
        val p = transform.canvasToScreen(x, y)
        return Offset(if (mirror) boxSize.width - p.x else p.x, p.y)
    }
    val transformState = androidx.compose.runtime.rememberUpdatedState(transform)
    Box(modifier = Modifier.fillMaxSize().onSizeChanged { boxSize = it }) {
        Canvas(modifier = Modifier.fillMaxSize()) {
            val rad = state.angleDeg * PI.toFloat() / 180f
            val cs = cos(rad)
            val sn = sin(rad)
            if (state.type == 1) {
                val len = hypot(canvasW.toFloat(), canvasH.toFloat())
                val a = toScreen(state.cx - cs * len, state.cy - sn * len)
                val b = toScreen(state.cx + cs * len, state.cy + sn * len)
                drawLine(Color(0xAA000000), a, b, strokeWidth = 3.5.dp.toPx())
                drawLine(EsquisseColors.StudioAccent, a, b, strokeWidth = 2.dp.toPx())
            } else if (state.type == 2) {
                val path = Path()
                val steps = 64
                for (i in 0..steps) {
                    val t = (2.0 * PI * i / steps).toFloat()
                    val lx = state.rx * cos(t)
                    val ly = state.ry * sin(t)
                    val sp = toScreen(state.cx + cs * lx - sn * ly, state.cy + sn * lx + cs * ly)
                    if (i == 0) path.moveTo(sp.x, sp.y) else path.lineTo(sp.x, sp.y)
                }
                path.close()
                drawPath(path, Color(0xAA000000), style = Stroke(3.5.dp.toPx()))
                drawPath(path, EsquisseColors.StudioAccent, style = Stroke(2.dp.toPx()))
            } else {
                ruledGuideLines(state, canvasW, canvasH).forEach { (from, to) ->
                    val a = toScreen(from.x, from.y)
                    val b = toScreen(to.x, to.y)
                    drawLine(Color(0x66000000), a, b, strokeWidth = 2.dp.toPx())
                    drawLine(EsquisseColors.StudioAccent.copy(alpha = 0.7f), a, b, strokeWidth = 1.dp.toPx())
                }
            }
        }
        if (boxSize == androidx.compose.ui.unit.IntSize.Zero) return@Box
        val density = LocalDensity.current
        val margin = with(density) { 36.dp.toPx() }
        val reach = with(density) { 88.dp.toPx() }
        val w = boxSize.width.toFloat()
        val h = boxSize.height.toFloat()
        val center = toScreen(state.cx, state.cy)
        val rad = state.angleDeg * PI.toFloat() / 180f
        // Direction à l'écran : la rotation et le miroir de la vue comptent.
        val toward = toScreen(state.cx + cos(rad) * 100f, state.cy + sin(rad) * 100f)
        val screenAngle = GuideGeometry.angleTo(center.x, center.y, toward.x, toward.y) ?: 0f
        val screenRad = screenAngle * PI.toFloat() / 180f
        val anchor = if (state.type == 1) {
            GuideGeometry.rulerAnchor(center, screenAngle, w, h, margin)
        } else {
            GuideGeometry.clampInside(center, w, h, margin)
        }
        val along = Offset(cos(screenRad) * reach, sin(screenRad) * reach)
        // Du côté où la poignée de rotation reste à l'écran.
        val ahead = anchor + along
        val flipped = ahead.x !in margin..(w - margin) || ahead.y !in margin..(h - margin)
        val turnAt = GuideGeometry.clampInside(if (flipped) anchor - along else ahead, w, h, margin)
        val anchorState = androidx.compose.runtime.rememberUpdatedState(anchor)
        val turnState = androidx.compose.runtime.rememberUpdatedState(turnAt)
        val guide = androidx.compose.runtime.rememberUpdatedState(state)
        fun toCanvas(p: Offset) = transformState.value.screenToCanvas(if (mirror) boxSize.width - p.x else p.x, p.y)
        // Une parallèle se trace où l’on pose le doigt : rien à déplacer. Un foyer ne pivote pas.
        if (state.type != 3) {
            CanvasHandle(
                at = anchor,
                color = EsquisseColors.StudioAccent,
                description = stringResource(
                    if (state.type == 4) R.string.shape_guide_focus_handle else R.string.shape_guide_move_handle,
                ),
                onDrag = { drag ->
                    val from = toCanvas(anchorState.value)
                    val to = toCanvas(anchorState.value + drag)
                    onMoveCenter(guide.value.cx + to.x - from.x, guide.value.cy + to.y - from.y)
                },
                extraActions = listOf(
                    HandleAction(stringResource(R.string.shape_guide_center_action)) { onMoveCenter(canvasW / 2f, canvasH / 2f) },
                ),
            )
        }
        if (state.type != 4) {
            CanvasHandle(
                at = turnAt,
                color = EsquisseColors.StudioAccent,
                description = stringResource(R.string.shape_guide_rotate_handle),
                axes = HandleAxes.NONE,
                square = true,
                state = stringResource(R.string.angle_value, GuideGeometry.displayDegrees(state.angleDeg)),
                onDrag = { drag ->
                    val p = toCanvas(turnState.value + drag)
                    val angle = GuideGeometry.angleTo(guide.value.cx, guide.value.cy, p.x, p.y)
                    if (angle != null) onRotate(GuideGeometry.nearestHalfTurn(angle, guide.value.angleDeg))
                },
                extraActions = listOf(
                    HandleAction(stringResource(R.string.shape_guide_turn_plus)) { onRotate(guide.value.angleDeg + 15f) },
                    HandleAction(stringResource(R.string.shape_guide_turn_minus)) { onRotate(guide.value.angleDeg - 15f) },
                    HandleAction(stringResource(R.string.shape_guide_set_horizontal)) { onRotate(0f) },
                    HandleAction(stringResource(R.string.shape_guide_set_vertical)) { onRotate(90f) },
                ),
            )
        }
    }
}

/** Frise d'historique escamotable : vignettes chargées à la demande, curseur, variante à partir de l'étape choisie. */
@Composable
fun HistoryStrip(
    controller: AtelierController,
    onFork: (step: Int) -> Unit,
    onRestyle: (step: Int, recolor: Boolean) -> Unit = { _, _ -> },
    onExportRange: (startStep: Int, endStep: Int) -> Unit = { _, _ -> },
    onClose: () -> Unit,
    modifier: Modifier = Modifier,
    showIntroTip: Boolean = false,
    onIntroTipSeen: () -> Unit = {},
    onOpenVariants: () -> Unit = {},
    onMessage: (String) -> Unit = {},
    onStepTick: () -> Unit = {},
) {
    var helpOpen by remember { mutableStateOf(false) }
    var tipVisible by remember { mutableStateOf(showIntroTip) }
    val count = controller.historyCount
    val samples = remember(count) { HistoryTimeline.sampleSteps(count, 7) }
    val cache = remember(count) { mutableStateMapOf<Int, Bitmap>() }
    var step by remember(count) { mutableIntStateOf(count) }
    var rangeStart by remember(count) { mutableIntStateOf(0) }
    var rangeEnd by remember(count) { mutableIntStateOf(count) }
    var big by remember(count) { mutableStateOf<Bitmap?>(null) }
    var bigStep by remember(count) { mutableIntStateOf(-1) }
    var legibility by remember(count) { mutableStateOf<Bitmap?>(null) }

    // Fermeture de la frise : libère le moteur d'aperçu persistant.
    DisposableEffect(controller) {
        controller.loadHistoryMarkers()
        onDispose { controller.endPreview() }
    }

    var isPlaying by remember(count) { mutableStateOf(false) }
    var speed by remember { mutableIntStateOf(1) }
    var canSelUndo by remember(step, count) { mutableStateOf(false) }

    // Un cran léger à chaque étape parcourue à la main (pas pendant la lecture, trop rapide).
    val firstStep = remember { booleanArrayOf(true) }
    LaunchedEffect(step) {
        if (firstStep[0]) firstStep[0] = false else if (!isPlaying) onStepTick()
    }
    LaunchedEffect(step, count) {
        canSelUndo = false
        if (count > 0 && step in 1..count) {
            controller.canSelectiveUndo(step) { canSelUndo = it }
        }
    }

    // Lecture cadencée : attend chaque aperçu avant de passer au suivant (aucune file d'attente).
    LaunchedEffect(isPlaying, speed, count) {
        if (!isPlaying || count <= 1) return@LaunchedEffect
        if (step >= count) step = 1
        while (isPlaying && step < count) {
            val next = (step + speed).coerceAtMost(count)
            val bmp = suspendCoroutine<Bitmap?> { k -> controller.requestPreview(next, 192) { k.resume(it) } }
            if (bmp != null) { big = bmp; bigStep = next }
            step = next
            kotlinx.coroutines.delay(140L)
        }
        isPlaying = false
    }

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
        val requestedStep = step
        // Basse résolution pendant le glissement, résolution finale quand le curseur s'arrête.
        val low = suspendCoroutine<Bitmap?> { k -> controller.requestPreview(requestedStep, 128) { k.resume(it) } }
        if (low != null) { big = low; bigStep = requestedStep }
        kotlinx.coroutines.delay(300)
        val bmp = suspendCoroutine<Bitmap?> { k -> controller.requestPreview(requestedStep, 192) { k.resume(it) } }
        if (bmp != null) { big = bmp; bigStep = requestedStep }
    }

    Surface(
        color = EsquisseColors.StudioFloatingBg,
        shape = RoundedCornerShape(18.dp),
        modifier = modifier
            .widthIn(max = 660.dp)
            .border(1.dp, EsquisseColors.StudioBorder, RoundedCornerShape(18.dp)),
    ) {
        Column(modifier = Modifier.padding(10.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
            Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                Column(modifier = Modifier.weight(1f)) {
                    Text(
                        if (count <= 0) stringResource(R.string.history_empty)
                        else stringResource(R.string.history_step_fmt, step, count),
                        color = EsquisseColors.StudioPaperDefault,
                        fontSize = 13.sp,
                    )
                    Text(
                        stringResource(if (step < count) R.string.history_subtitle_past else R.string.history_subtitle_now),
                        color = EsquisseColors.StudioMutedLight,
                        fontSize = 11.sp,
                    )
                }
                AtelierChip(stringResource(R.string.variants_title), false, onClick = onOpenVariants)
                androidx.compose.material3.IconButton(onClick = { helpOpen = true }, modifier = Modifier.size(48.dp)) {
                    androidx.compose.material3.Icon(
                        androidx.compose.material.icons.Icons.AutoMirrored.Filled.HelpOutline,
                        contentDescription = stringResource(R.string.history_help_title),
                        tint = EsquisseColors.StudioAccent,
                    )
                }
                AtelierChip(stringResource(R.string.history_close), false, onClick = onClose)
            }
            if (tipVisible && count > 0) {
                TipBubble(
                    text = stringResource(R.string.tip_history_intro),
                    onDismiss = { tipVisible = false; onIntroTipSeen() },
                    onMore = { tipVisible = false; onIntroTipSeen(); helpOpen = true },
                )
            }
            if (count > 0) {
                Row(horizontalArrangement = Arrangement.spacedBy(6.dp), verticalAlignment = Alignment.CenterVertically) {
                    big?.let {
                        var dragAcc by remember { mutableFloatStateOf(0f) }
                        Image(
                            it.asImageBitmap(), null, contentScale = ContentScale.Fit,
                            modifier = Modifier
                                .size(96.dp)
                                .clip(RoundedCornerShape(8.dp))
                                .background(Color(0xFFF7F4EE))
                                .pointerInput(count) {
                                    detectHorizontalDragGestures(
                                        onDragStart = { dragAcc = 0f; isPlaying = false },
                                        onHorizontalDrag = { _, dx ->
                                            dragAcc += dx
                                            val deltaSteps = (dragAcc / 18f).toInt()
                                            if (deltaSteps != 0) {
                                                dragAcc -= deltaSteps * 18f
                                                step = (step + deltaSteps).coerceIn(1, count)
                                            }
                                        },
                                    )
                                },
                        )
                    }
                    Row(horizontalArrangement = Arrangement.spacedBy(4.dp), modifier = Modifier.weight(1f)) {
                        samples.forEach { s ->
                            val stepLabel = stringResource(R.string.history_step_fmt, s, count)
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
                                    .selectable(s == step, role = Role.Button) { isPlaying = false; step = s }
                                    .semantics { contentDescription = stepLabel },
                            ) {
                                cache[s]?.let { Image(it.asImageBitmap(), null, contentScale = ContentScale.Crop, modifier = Modifier.fillMaxSize()) }
                            }
                        }
                    }
                }
                if (count > 1) {
                    Slider(
                        value = step.toFloat(),
                        onValueChange = { isPlaying = false; step = it.roundToInt().coerceIn(1, count) },
                        valueRange = 1f..count.toFloat(),
                        colors = studioSliderColors(),
                    )
                    // Passage choisi pour le clip vidéo : surligné sous le curseur.
                    if (rangeStart > 0 || rangeEnd < count) {
                        val rs = rangeStart.coerceAtLeast(1)
                        Canvas(modifier = Modifier.fillMaxWidth().height(6.dp)) {
                            val span = (count - 1).coerceAtLeast(1).toFloat()
                            val x0 = (rs - 1) / span * size.width
                            val x1 = (rangeEnd - 1).coerceAtLeast(rs - 1) / span * size.width
                            drawRoundRect(
                                color = EsquisseColors.StudioAccent.copy(alpha = 0.75f),
                                topLeft = Offset(x0, 0f),
                                size = androidx.compose.ui.geometry.Size((x1 - x0).coerceAtLeast(4.dp.toPx()), size.height),
                                cornerRadius = androidx.compose.ui.geometry.CornerRadius(3.dp.toPx()),
                            )
                        }
                        Text(
                            stringResource(R.string.history_range_fmt, rs, rangeEnd),
                            color = EsquisseColors.StudioAccent,
                            fontSize = 11.sp,
                        )
                    }
                    val markers = controller.historyMarkers
                    if (markers.isNotEmpty()) {
                        Canvas(
                            modifier = Modifier
                                .fillMaxWidth()
                                .height(10.dp),
                        ) {
                            val span = (count - 1).coerceAtLeast(1).toFloat()
                            markers.forEach { m ->
                                val frac = ((m.step - 1).coerceIn(0, count - 1)) / span
                                val cx = frac * size.width
                                val color = when (m.kind) {
                                    1, 2 -> Color(0xFF7EC8E3) // calque
                                    3 -> Color(0xFFFFD580)    // remplissage
                                    4 -> Color(0xFFA5D6A7)    // transformation
                                    else -> Color(0xFFCE93D8)
                                }
                                drawCircle(color = color, radius = 3.5.dp.toPx(), center = Offset(cx, size.height / 2f))
                            }
                        }
                    }
                }
                @OptIn(ExperimentalLayoutApi::class)
                FlowRow(
                    horizontalArrangement = Arrangement.spacedBy(6.dp),
                    verticalArrangement = Arrangement.spacedBy(6.dp),
                ) {
                    if (count > 1) {
                        AtelierChip(
                            stringResource(if (isPlaying) R.string.history_pause else R.string.history_play),
                            isPlaying,
                        ) { isPlaying = !isPlaying }
                        AtelierChip("×$speed", false) {
                            speed = when (speed) { 1 -> 2; 2 -> 5; else -> 1 }
                        }
                        AtelierChip("-1", false) { isPlaying = false; step = (step - 1).coerceAtLeast(1) }
                        AtelierChip("+1", false) { isPlaying = false; step = (step + 1).coerceAtMost(count) }
                    }
                    big?.takeIf { bigStep == step }?.let { preview ->
                        AtelierChip(stringResource(R.string.legibility_title), false) {
                            isPlaying = false
                            legibility = preview
                        }
                    }
                    AtelierChip(stringResource(R.string.history_fork), true) { isPlaying = false; onFork(step) }
                    AtelierChip(stringResource(R.string.restyle_color), false) { isPlaying = false; onRestyle(step, true) }
                    AtelierChip(stringResource(R.string.restyle_size), false) { isPlaying = false; onRestyle(step, false) }
                    if (controller.activeLayerId > 0) {
                        AtelierChip(stringResource(R.string.history_fork_layer), false) {
                            isPlaying = false
                            controller.forkHistoryLayer(step, controller.activeLayerId) {}
                        }
                    }
                    if (canSelUndo) {
                        AtelierChip(stringResource(R.string.history_selective_undo), false) {
                            isPlaying = false
                            controller.selectiveUndo(step) { ok -> if (ok) onClose() }
                        }
                    }
                    if (count > 1) {
                        val msgStart = stringResource(R.string.history_msg_start_fmt, step)
                        val msgEnd = stringResource(R.string.history_msg_end_fmt, step)
                        val msgExport = stringResource(R.string.history_msg_export)
                        AtelierChip(stringResource(R.string.history_mark_start), rangeStart > 0) {
                            rangeStart = step.coerceAtMost(rangeEnd)
                            onMessage(msgStart)
                        }
                        AtelierChip(stringResource(R.string.history_mark_end), rangeEnd < count) {
                            rangeEnd = step.coerceAtLeast(rangeStart)
                            onMessage(msgEnd)
                        }
                        AtelierChip(stringResource(R.string.history_export_range), false) {
                            isPlaying = false
                            onMessage(msgExport)
                            onExportRange(rangeStart, rangeEnd)
                        }
                    }
                }
            }
        }
    }
    legibility?.let { preview -> LegibilityDialog(preview) { legibility = null } }
    if (helpOpen) HistoryHelpDialog(onDismiss = { helpOpen = false })
}

/** Explication de la frise d'historique (retour d'essai : « on n'a pas bien compris comment il fonctionnait »). */
@Composable
fun HistoryHelpDialog(onDismiss: () -> Unit) {
    androidx.compose.material3.AlertDialog(
        onDismissRequest = onDismiss,
        title = { Text(stringResource(R.string.history_help_title)) },
        text = {
            Column(
                verticalArrangement = Arrangement.spacedBy(10.dp),
                modifier = Modifier.verticalScroll(androidx.compose.foundation.rememberScrollState()),
            ) {
                HelpItem(R.string.history_help_review_title, R.string.history_help_review_body)
                HelpItem(R.string.history_help_video_title, R.string.history_help_video_body)
                HelpItem(R.string.history_help_variant_title, R.string.history_help_variant_body)
                HelpItem(R.string.history_help_layer_title, R.string.history_help_layer_body)
                HelpItem(R.string.history_help_remove_title, R.string.history_help_remove_body)
            }
        },
        confirmButton = {
            androidx.compose.material3.TextButton(onClick = onDismiss) { Text(stringResource(R.string.action_close)) }
        },
    )
}

@Composable
private fun HelpItem(title: Int, body: Int) {
    Column(verticalArrangement = Arrangement.spacedBy(2.dp)) {
        Text(stringResource(title), fontSize = 14.sp, fontWeight = androidx.compose.ui.text.font.FontWeight.SemiBold)
        Text(stringResource(body), fontSize = 13.sp)
    }
}

/** Bulle d'astuce affichée une seule fois : « Compris » la range, « En savoir plus » ouvre l'aide. */
@Composable
fun TipBubble(text: String, onDismiss: () -> Unit, onMore: (() -> Unit)? = null, modifier: Modifier = Modifier) {
    val compactByDefault = LocalConfiguration.current.screenWidthDp < 600
    var collapsed by rememberSaveable(text) { mutableStateOf(compactByDefault) }
    if (collapsed) {
        Surface(
            color = EsquisseColors.StudioFloatingBg,
            shape = RoundedCornerShape(16.dp),
            modifier = modifier
                .border(1.dp, EsquisseColors.StudioAccent.copy(alpha = 0.7f), RoundedCornerShape(16.dp))
                .clickable(role = Role.Button) { collapsed = false },
        ) {
            Row(
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.spacedBy(4.dp),
                modifier = Modifier.heightIn(min = 48.dp).padding(start = 12.dp, end = 8.dp, top = 6.dp, bottom = 6.dp),
            ) {
                Text(stringResource(R.string.tip_badge), color = EsquisseColors.StudioAccent, fontSize = 12.sp)
                Icon(
                    imageVector = Icons.Default.ExpandMore,
                    contentDescription = stringResource(R.string.action_expand),
                    tint = EsquisseColors.StudioAccent,
                    modifier = Modifier.size(16.dp),
                )
            }
        }
        return
    }
    Row(
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(4.dp),
        modifier = modifier
            .fillMaxWidth()
            .clip(RoundedCornerShape(12.dp))
            .background(EsquisseColors.StudioFloatingBg)
            .border(1.dp, EsquisseColors.StudioAccent.copy(alpha = 0.7f), RoundedCornerShape(12.dp))
            .padding(start = 12.dp, end = 4.dp, top = 4.dp, bottom = 4.dp),
    ) {
        Text(text, color = EsquisseColors.StudioPaperDefault, fontSize = 12.sp, modifier = Modifier.weight(1f))
        if (onMore != null) {
            androidx.compose.material3.TextButton(onClick = onMore) {
                Text(stringResource(R.string.tip_more), color = EsquisseColors.StudioAccent, fontSize = 12.sp)
            }
        }
        androidx.compose.material3.TextButton(onClick = onDismiss) {
            Text(stringResource(R.string.tip_got_it), color = EsquisseColors.StudioAccent, fontSize = 12.sp)
        }
        IconButton(onClick = { collapsed = true }, modifier = Modifier.size(48.dp)) {
            Icon(
                imageVector = Icons.Default.ExpandLess,
                contentDescription = stringResource(R.string.action_collapse),
                tint = EsquisseColors.StudioMutedLight,
                modifier = Modifier.size(18.dp),
            )
        }
    }
}

/** Pastille d'état : travail en cours (avec annulation) ou outil de remplissage actif. */
@Composable
fun StatusPill(text: String, actionLabel: String?, onAction: () -> Unit, modifier: Modifier = Modifier) {
    StatusPillContainer(modifier, hasAction = actionLabel != null) {
        Text(text, color = EsquisseColors.StudioPaperDefault, fontSize = 13.sp, modifier = Modifier.weight(1f, fill = false))
        if (actionLabel != null) AtelierChip(actionLabel, false, onClick = onAction)
    }
}

@Composable
internal fun StatusPillContainer(modifier: Modifier, hasAction: Boolean, content: @Composable RowScope.() -> Unit) {
    Surface(
        color = EsquisseColors.StudioFloatingBg,
        shape = RoundedCornerShape(18.dp),
        modifier = modifier.border(1.dp, EsquisseColors.StudioBorder, RoundedCornerShape(18.dp)),
    ) {
        Row(
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(8.dp),
            modifier = if (hasAction) {
                Modifier.padding(start = 16.dp, end = 6.dp)
            } else {
                Modifier.padding(horizontal = 16.dp, vertical = 8.dp)
            },
            content = content,
        )
    }
}
