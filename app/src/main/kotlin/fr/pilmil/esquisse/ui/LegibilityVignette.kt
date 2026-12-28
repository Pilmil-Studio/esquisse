package fr.pilmil.esquisse.ui

import android.graphics.Bitmap
import android.os.SystemClock
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.gestures.detectDragGestures
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxScope
import androidx.compose.foundation.layout.offset
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.Close
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.State
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.runtime.snapshotFlow
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.graphics.graphicsLayer
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.IntOffset
import androidx.compose.ui.unit.dp
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.canvas.EsquisseCanvasView
import fr.pilmil.esquisse.engine.EsquisseConstants
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.collectLatest
import kotlinx.coroutines.suspendCancellableCoroutine
import java.nio.ByteBuffer
import kotlin.coroutines.resume
import kotlin.math.roundToInt

private const val SIDE = 192
private const val STEP_GAP_MS = 8L

/** Repos demandé après la levée du trait avant de recalculer. */
private const val SETTLE_MS = 1_200L

/** Un calcul lent espace les suivants, dans cette limite. */
private const val MAX_COOLDOWN_MS = 6_000L
private const val TRIES = 5

/**
 * Vignette du dessin entier, recalculée après la levée du trait. Un nouveau trait annule l'attente ou les tranches
 * restantes ; la tranche déjà commencée se termine. [drawing] et [revision] ne sont lus que hors composition : un trait
 * ne recompose rien. Toucher la vignette ouvre l'étude de lisibilité.
 */
@Composable
internal fun BoxScope.LegibilityVignette(
    canvasView: EsquisseCanvasView,
    drawing: State<Boolean>,
    revision: () -> Int,
    topPadding: Dp,
    fade: () -> Float,
    onClose: () -> Unit,
) {
    var image by remember { mutableStateOf<Bitmap?>(null) }
    var study by remember { mutableStateOf<Bitmap?>(null) }
    var dragX by rememberSaveable { mutableStateOf(0f) }
    var dragY by rememberSaveable { mutableStateOf(0f) }
    val currentRevision by rememberUpdatedState(revision)

    LaunchedEffect(canvasView) {
        var cooldown = 0L
        snapshotFlow { drawing.value to currentRevision() }.collectLatest { (busy, _) ->
            if (busy) return@collectLatest
            repeat(TRIES) {
                delay(maxOf(SETTLE_MS, cooldown))
                val start = SystemClock.elapsedRealtime()
                val next = captureBySteps(canvasView)
                if (next != null) {
                    cooldown = minOf(SystemClock.elapsedRealtime() - start, MAX_COOLDOWN_MS)
                    image = next
                    return@collectLatest
                }
            }
        }
    }

    val shown = image
    if (shown != null) {
        val shape = RoundedCornerShape(4.dp)
        val description = stringResource(R.string.planche_vignette)
        val ratio = shown.width.toFloat() / shown.height
        Box(
            modifier = Modifier
                .align(Alignment.TopStart)
                .padding(top = topPadding + 64.dp, start = 72.dp)
                .offset { IntOffset(dragX.roundToInt(), dragY.roundToInt()) }
                .graphicsLayer { alpha = fade() }
                .size(width = if (ratio >= 1f) 160.dp else 160.dp * ratio, height = if (ratio >= 1f) 160.dp / ratio else 160.dp)
                .background(MaterialTheme.colorScheme.surface, shape)
                .border(1.dp, MaterialTheme.colorScheme.outline, shape)
                .pointerInput(Unit) {
                    detectDragGestures { change, drag ->
                        change.consume()
                        dragX += drag.x
                        dragY += drag.y
                    }
                }
                .clickable(role = Role.Button) { study = shown }
                .semantics { contentDescription = description },
        ) {
            Image(shown.asImageBitmap(), null, Modifier.size(160.dp).align(Alignment.Center), contentScale = ContentScale.Fit)
            IconButton(onClick = onClose, modifier = Modifier.align(Alignment.TopEnd).size(48.dp)) {
                Icon(
                    Icons.Default.Close,
                    stringResource(R.string.action_close),
                    tint = MaterialTheme.colorScheme.onSurface,
                    modifier = Modifier.background(MaterialTheme.colorScheme.surface, shape).size(20.dp),
                )
            }
        }
    }
    study?.let { LegibilityDialog(it) { study = null } }
}

/** Image entière, une tranche par passage sur le thread de rendu ; null si le dessin a repris. */
private suspend fun captureBySteps(canvasView: EsquisseCanvasView): Bitmap? {
    val pixels = ByteArray(SIDE * SIDE * 4)
    var restart = true
    while (true) {
        val (rc, w, h) = suspendCancellableCoroutine<Triple<Int, Int, Int>> { continuation ->
            canvasView.captureThumbnailStep(SIDE, restart, pixels) { rc, w, h -> continuation.resume(Triple(rc, w, h)) }
        }
        if (rc < 0) return null
        if (rc == EsquisseConstants.ES_OK) {
            if (w <= 0 || h <= 0 || w > SIDE || h > SIDE) return null
            return Bitmap.createBitmap(w, h, Bitmap.Config.ARGB_8888)
                .apply { copyPixelsFromBuffer(ByteBuffer.wrap(pixels, 0, w * h * 4)) }
        }
        restart = false
        delay(STEP_GAP_MS)
    }
}
