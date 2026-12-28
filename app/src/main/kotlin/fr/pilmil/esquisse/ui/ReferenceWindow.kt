package fr.pilmil.esquisse.ui

import android.graphics.Bitmap
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.gestures.awaitEachGesture
import androidx.compose.foundation.gestures.awaitFirstDown
import androidx.compose.foundation.gestures.calculateCentroid
import androidx.compose.foundation.gestures.calculatePan
import androidx.compose.foundation.gestures.calculateZoom
import androidx.compose.foundation.gestures.detectDragGestures
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.offset
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.Close
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.Slider
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.draw.clipToBounds
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.FilterQuality
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.graphics.drawscope.clipPath
import androidx.compose.ui.graphics.graphicsLayer
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.platform.LocalViewConfiguration
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.IntOffset
import androidx.compose.ui.unit.IntSize
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.input.LoupeGeometry
import fr.pilmil.esquisse.reference.ReferenceGeometry
import fr.pilmil.esquisse.reference.ReferenceState
import kotlin.math.roundToInt

private const val LONG_PRESS_MS = 450L
private const val LOUPE_PATCH = 21

/**
 * Fenêtre flottante de l'image de référence (`specs/evolutions/03-image-reference.md`), au-dessus de la toile et
 * indépendante de son zoom. Les gestes commencés dans la fenêtre ne tracent jamais (ils sont consommés ici) ; un
 * trait commencé sur la toile passe dessous sans être interrompu, et la fenêtre s'estompe alors à 40 %.
 *
 * L'état vivant (déplacement, zoom en cours) reste local : seule cette fenêtre se recompose pendant un geste.
 * [onCommit] reçoit l'état à la fin de chaque geste, pour la mémorisation.
 */
@Composable
internal fun ReferenceOverlay(
    bitmap: Bitmap?,
    state: ReferenceState,
    screenW: Float,
    screenH: Float,
    drawingFade: () -> Float,
    onCommit: (ReferenceState) -> Unit,
    onColorPicked: (Float, Float, Int) -> Unit,
    onClose: () -> Unit,
    onAddImages: () -> Unit = {},
    onRemoveImage: () -> Unit = {},
    /** Contenu de la zone d'image quand la planche entière est demandée. */
    boardContent: @Composable () -> Unit = {},
) {
    if (screenW <= 0f || screenH <= 0f) return
    val density = LocalDensity.current
    val marginPx = with(density) { 8.dp.toPx() }
    val snapPx = with(density) { 24.dp.toPx() }
    val titlePx = with(density) { 48.dp.toPx() }
    // Trois boutons de 48 dp tiennent toujours dans la barre de titre.
    val minWidthPx = with(density) { 148.dp.toPx() }.coerceAtMost(screenW)
    val commit by rememberUpdatedState(onCommit)
    val picked by rememberUpdatedState(onColorPicked)

    var live by remember { mutableStateOf(state) }
    LaunchedEffect(state) { live = state }
    // Pipette : doigt (coordonnées d'écran) et pixel de l'image.
    var loupe by remember { mutableStateOf<Pair<Offset, IntOffset>?>(null) }

    val image = remember(bitmap) { bitmap?.asImageBitmap() }
    val imgW = bitmap?.width ?: 4
    val imgH = bitmap?.height ?: 3

    val wPx = ReferenceGeometry.clampWidth(live.widthFrac * screenW, screenW).coerceAtLeast(minWidthPx)
    val imageHPx = ReferenceGeometry.imageHeight(wPx, imgW, imgH).coerceAtMost(screenH * 0.8f)
    val totalHPx = titlePx + imageHPx
    val (winX, winY) = ReferenceGeometry.snap(live.xFrac * screenW, live.yFrac * screenH, wPx, totalHPx, screenW, screenH, marginPx, 0f)
    // Coin haut-gauche de la zone d'image à l'écran, lu à jour par le geste en cours (pipette).
    val imageOrigin by rememberUpdatedState(Offset(winX, winY + titlePx))

    fun snapAndCommit(s: ReferenceState) {
        val w = ReferenceGeometry.clampWidth(s.widthFrac * screenW, screenW).coerceAtLeast(minWidthPx)
        val h = if (s.minimized) with(density) { 48.dp.toPx() } else titlePx + ReferenceGeometry.imageHeight(w, imgW, imgH)
        val (x, y) = ReferenceGeometry.snap(s.xFrac * screenW, s.yFrac * screenH, if (s.minimized) h else w, h, screenW, screenH, marginPx, snapPx)
        val next = s.copy(xFrac = x / screenW, yFrac = y / screenH, widthFrac = w / screenW).sanitized()
        live = next
        commit(next)
    }

    Box(modifier = Modifier.fillMaxSize()) {
        val fadeAlpha: () -> Float = { live.opacity * (0.4f + 0.6f * drawingFade()) }
        if (live.minimized) {
            val restoreCd = stringResource(R.string.reference_restore)
            Box(
                modifier = Modifier
                    .offset { IntOffset(winX.roundToInt(), winY.roundToInt()) }
                    .size(48.dp)
                    .graphicsLayer { alpha = fadeAlpha() }
                    .clip(CircleShape)
                    .background(EsquisseColors.StudioFloatingElevated)
                    .border(2.dp, EsquisseColors.StudioAccent, CircleShape)
                    .clickable(role = Role.Button) { snapAndCommit(live.copy(minimized = false)) }
                    .semantics { contentDescription = restoreCd }
                    .pointerInput(Unit) {
                        detectDragGestures(
                            onDrag = { change, drag ->
                                change.consume()
                                live = live.copy(xFrac = live.xFrac + drag.x / screenW, yFrac = live.yFrac + drag.y / screenH)
                            },
                            onDragEnd = { snapAndCommit(live) },
                        )
                    },
            ) {
                if (image != null) {
                    Image(bitmap = image, contentDescription = null, contentScale = ContentScale.Crop, modifier = Modifier.fillMaxSize())
                }
            }
            return@Box
        }

        val wDp = with(density) { wPx.toDp() }
        val imageHDp = with(density) { imageHPx.toDp() }
        Column(
            modifier = Modifier
                .offset { IntOffset(winX.roundToInt(), winY.roundToInt()) }
                .width(wDp)
                .graphicsLayer { alpha = fadeAlpha() }
                .clip(RoundedCornerShape(12.dp))
                .background(EsquisseColors.StudioFloatingBg)
                .border(1.dp, EsquisseColors.StudioBorder, RoundedCornerShape(12.dp)),
        ) {
            ReferenceTitleBar(
                opacity = live.opacity,
                onDrag = { dx, dy -> live = live.copy(xFrac = live.xFrac + dx / screenW, yFrac = live.yFrac + dy / screenH) },
                onDragEnd = { snapAndCommit(live) },
                onOpacity = { live = live.copy(opacity = it) },
                onOpacityDone = { snapAndCommit(live) },
                onMinimize = { snapAndCommit(live.copy(minimized = true)) },
                onResize = { factor ->
                    val w = ReferenceGeometry.clampWidth(live.widthFrac * screenW * factor, screenW)
                    snapAndCommit(live.copy(widthFrac = w / screenW))
                },
                onOtherSide = {
                    val onLeft = live.xFrac * screenW + wPx / 2f < screenW / 2f
                    snapAndCommit(live.copy(xFrac = if (onLeft) 1f else 0f))
                },
                onClose = onClose,
                imageCount = live.images.size,
                board = live.board,
                onAddImages = onAddImages,
                onToggleBoard = { snapAndCommit(live.copy(board = !live.board)) },
                onRemoveImage = onRemoveImage,
            )
            Box(
                modifier = Modifier
                    .width(wDp)
                    .height(imageHDp)
                    .clipToBounds()
                    .background(EsquisseColors.StudioWorkspaceBg),
            ) {
                val viewConfig = LocalViewConfiguration.current
                if (live.board) boardContent() else Canvas(
                    modifier = Modifier
                        .fillMaxSize()
                        .pointerInput(bitmap, wPx, imageHPx, screenW, screenH) {
                            awaitEachGesture {
                                val down = awaitFirstDown(requireUnconsumed = false)
                                down.consume()
                                var picking = false
                                var multi = false
                                var moved = false
                                var lastTime = down.uptimeMillis
                                while (true) {
                                    val waiting = !picking && !multi && !moved && bitmap != null
                                    val event = if (waiting) {
                                        // Délai d'appui long compté depuis le toucher, même si de petits mouvements arrivent.
                                        val remaining = (down.uptimeMillis + LONG_PRESS_MS - lastTime).coerceAtLeast(1L)
                                        withTimeoutOrNull(remaining) { awaitPointerEvent() }
                                    } else {
                                        awaitPointerEvent()
                                    }
                                    if (event == null) {
                                        // Doigt immobile pendant l'appui long : pipette.
                                        picking = true
                                        loupe = pickAt(down.position, bitmap, wPx, imageHPx, live, imageOrigin)
                                        continue
                                    }
                                    lastTime = event.changes.first().uptimeMillis
                                    val pressed = event.changes.filter { it.pressed }
                                    if (pressed.isEmpty()) {
                                        val l = loupe
                                        if (picking && l != null && bitmap != null) {
                                            picked(
                                                (l.second.x + 0.5f) / bitmap.width,
                                                (l.second.y + 0.5f) / bitmap.height,
                                                bitmap.getPixel(l.second.x, l.second.y) or 0xFF000000.toInt(),
                                            )
                                        }
                                        loupe = null
                                        event.changes.forEach { it.consume() }
                                        if (multi) snapAndCommit(live)
                                        break
                                    }
                                    if (pressed.size >= 2 && !picking) {
                                        multi = true
                                        val centroid = event.calculateCentroid()
                                        val pan = event.calculatePan()
                                        val (z, px, py) = ReferenceGeometry.transform(
                                            live.zoom, live.panX, live.panY,
                                            centroid.x, centroid.y, pan.x, pan.y,
                                            event.calculateZoom(), wPx, imageHPx, imgW, imgH,
                                        )
                                        live = live.copy(zoom = z, panX = px, panY = py)
                                    } else if (picking) {
                                        loupe = pickAt(pressed.first().position, bitmap, wPx, imageHPx, live, imageOrigin) ?: loupe
                                    } else if ((pressed.first().position - down.position).getDistance() > viewConfig.touchSlop) {
                                        moved = true   // un doigt qui glisse dans l'image ne fait rien (et ne trace jamais)
                                    } else if (waiting && lastTime - down.uptimeMillis >= LONG_PRESS_MS) {
                                        picking = true
                                        loupe = pickAt(pressed.first().position, bitmap, wPx, imageHPx, live, imageOrigin)
                                    }
                                    event.changes.forEach { it.consume() }
                                }
                            }
                        },
                ) {
                    val img = image ?: return@Canvas
                    val dst = ReferenceGeometry.imageDestRect(size.width, size.height, imgW, imgH, live.zoom, live.panX, live.panY)
                    drawImage(
                        image = img,
                        dstOffset = IntOffset(ReferenceGeometry.px(dst.left), ReferenceGeometry.px(dst.top)),
                        dstSize = IntSize(ReferenceGeometry.px(dst.width).coerceAtLeast(1), ReferenceGeometry.px(dst.height).coerceAtLeast(1)),
                        filterQuality = FilterQuality.Low,
                    )
                }
                // Poignée d'angle : redimensionne (20 à 70 % de la largeur de l'écran).
                val resizeCd = stringResource(R.string.reference_resize)
                Box(
                    modifier = Modifier
                        .align(Alignment.BottomEnd)
                        .size(48.dp)
                        .semantics { contentDescription = resizeCd }
                        .pointerInput(Unit) {
                            detectDragGestures(
                                onDrag = { change, drag ->
                                    change.consume()
                                    val w = ReferenceGeometry.clampWidth(live.widthFrac * screenW + drag.x, screenW)
                                    live = live.copy(widthFrac = w / screenW)
                                },
                                onDragEnd = { snapAndCommit(live) },
                            )
                        },
                ) {
                    Canvas(modifier = Modifier.fillMaxSize().padding(start = 26.dp, top = 26.dp, end = 6.dp, bottom = 6.dp)) {
                        val c = EsquisseColors.StudioPaperDefault.copy(alpha = 0.8f)
                        drawLine(c, Offset(size.width, 0f), Offset(0f, size.height), strokeWidth = 2.dp.toPx())
                        drawLine(c, Offset(size.width, size.height * 0.5f), Offset(size.width * 0.5f, size.height), strokeWidth = 2.dp.toPx())
                    }
                }
            }
        }

        // Loupe de la pipette, au-dessus du doigt (même placement que la pipette de la toile).
        val l = loupe
        if (l != null && image != null) {
            ReferenceLoupe(image = image, bitmap = bitmap, finger = l.first, pixel = l.second, screenW = screenW, screenH = screenH)
        }
    }
}

/** Pixel de l'image sous [pos] (coordonnées de la zone d'image) et position du doigt à l'écran ; null hors image. */
private fun pickAt(
    pos: Offset,
    bitmap: Bitmap?,
    winW: Float,
    winH: Float,
    s: ReferenceState,
    areaOrigin: Offset,
): Pair<Offset, IntOffset>? {
    val bmp = bitmap ?: return null
    val px = ReferenceGeometry.imagePixelAt(pos.x, pos.y, winW, winH, bmp.width, bmp.height, s.zoom, s.panX, s.panY)
        ?: return null
    return Offset(areaOrigin.x + pos.x, areaOrigin.y + pos.y) to IntOffset(px.first, px.second)
}

@Composable
private fun ReferenceTitleBar(
    opacity: Float,
    onDrag: (Float, Float) -> Unit,
    onDragEnd: () -> Unit,
    onOpacity: (Float) -> Unit,
    onOpacityDone: () -> Unit,
    onMinimize: () -> Unit,
    onResize: (factor: Float) -> Unit,
    onOtherSide: () -> Unit,
    onClose: () -> Unit,
    imageCount: Int,
    board: Boolean,
    onAddImages: () -> Unit,
    onToggleBoard: () -> Unit,
    onRemoveImage: () -> Unit,
) {
    var menuOpen by remember { mutableStateOf(false) }
    Row(
        verticalAlignment = Alignment.CenterVertically,
        modifier = Modifier
            .height(48.dp)
            .pointerInput(Unit) {
                detectDragGestures(
                    onDrag = { change, drag ->
                        change.consume()
                        onDrag(drag.x, drag.y)
                    },
                    onDragEnd = onDragEnd,
                )
            },
    ) {
        // Poignée (repère visuel du déplacement)
        Box(
            modifier = Modifier
                .weight(1f, fill = false)
                .size(width = 28.dp, height = 4.dp)
                .clip(RoundedCornerShape(2.dp))
                .background(EsquisseColors.StudioMutedLight),
        )
        Spacer(modifier = Modifier.weight(1f))
        Box {
            IconButton(onClick = { menuOpen = true }, modifier = Modifier.size(48.dp)) {
                Icon(Icons.Default.Opacity, stringResource(R.string.reference_options), tint = EsquisseColors.StudioPaperDefault, modifier = Modifier.size(18.dp))
            }
            DropdownMenu(
                expanded = menuOpen,
                onDismissRequest = {
                    menuOpen = false
                    onOpacityDone()
                },
            ) {
                Column(modifier = Modifier.width(200.dp).padding(horizontal = 12.dp, vertical = 4.dp)) {
                    Text(
                        stringResource(R.string.reference_opacity) + " " + (opacity * 100).roundToInt() + " %",
                        color = EsquisseColors.StudioPaperDefault,
                        fontSize = 12.sp,
                    )
                    Slider(
                        value = opacity,
                        onValueChange = onOpacity,
                        onValueChangeFinished = onOpacityDone,
                        valueRange = ReferenceState.MIN_OPACITY..1f,
                        colors = studioSliderColors(),
                    )
                }
                // Déplacer et redimensionner sans glisser.
                DropdownMenuItem(text = { Text(stringResource(R.string.reference_bigger)) }, onClick = { onResize(1.25f) })
                DropdownMenuItem(text = { Text(stringResource(R.string.reference_smaller)) }, onClick = { onResize(0.8f) })
                DropdownMenuItem(text = { Text(stringResource(R.string.reference_other_side)) }, onClick = onOtherSide)
                fun item(action: () -> Unit): () -> Unit = {
                    menuOpen = false
                    action()
                }
                DropdownMenuItem(text = { Text(stringResource(R.string.planche_add)) }, onClick = item(onAddImages))
                if (imageCount > 1) {
                    DropdownMenuItem(
                        text = { Text(stringResource(if (board) R.string.planche_single else R.string.planche_board)) },
                        onClick = item(onToggleBoard),
                    )
                    if (!board) {
                        DropdownMenuItem(text = { Text(stringResource(R.string.planche_remove)) }, onClick = item(onRemoveImage))
                    }
                }
            }
        }
        IconButton(onClick = onMinimize, modifier = Modifier.size(48.dp)) {
            Icon(Icons.Default.Remove, stringResource(R.string.reference_minimize), tint = EsquisseColors.StudioPaperDefault, modifier = Modifier.size(18.dp))
        }
        IconButton(onClick = onClose, modifier = Modifier.size(48.dp)) {
            Icon(Icons.Default.Close, stringResource(R.string.reference_close), tint = EsquisseColors.StudioPaperDefault, modifier = Modifier.size(18.dp))
        }
    }
}

@Composable
private fun ReferenceLoupe(
    image: androidx.compose.ui.graphics.ImageBitmap,
    bitmap: Bitmap?,
    finger: Offset,
    pixel: IntOffset,
    screenW: Float,
    screenH: Float,
) {
    val density = LocalDensity.current
    val sizePx = with(density) { 132.dp.toPx() }
    val place = LoupeGeometry.place(finger.x, finger.y, screenW, screenH, sizePx, with(density) { 56.dp.toPx() })
    val picked = bitmap?.let { Color(it.getPixel(pixel.x, pixel.y) or 0xFF000000.toInt()) } ?: Color.Transparent
    Canvas(
        modifier = Modifier
            .offset { IntOffset(place.left.roundToInt(), place.top.roundToInt()) }
            .size(132.dp),
    ) {
        val ring = 8.dp.toPx()
        val inner = size.width - 2 * ring
        val half = LOUPE_PATCH / 2
        val srcX = (pixel.x - half).coerceIn(0, (image.width - LOUPE_PATCH).coerceAtLeast(0))
        val srcY = (pixel.y - half).coerceIn(0, (image.height - LOUPE_PATCH).coerceAtLeast(0))
        val circle = Path().apply { addOval(androidx.compose.ui.geometry.Rect(ring, ring, ring + inner, ring + inner)) }
        clipPath(circle) {
            drawImage(
                image = image,
                srcOffset = IntOffset(srcX, srcY),
                srcSize = IntSize(LOUPE_PATCH.coerceAtMost(image.width), LOUPE_PATCH.coerceAtMost(image.height)),
                dstOffset = IntOffset(ring.roundToInt(), ring.roundToInt()),
                dstSize = IntSize(inner.roundToInt(), inner.roundToInt()),
                filterQuality = FilterQuality.None,
            )
        }
        val cell = inner / LOUPE_PATCH
        drawRect(
            Color.White,
            topLeft = Offset(ring + (pixel.x - srcX) * cell, ring + (pixel.y - srcY) * cell),
            size = Size(cell, cell),
            style = Stroke(2.dp.toPx()),
        )
        drawCircle(picked, radius = size.width / 2f - ring / 2f, style = Stroke(ring))
    }
}
