package fr.pilmil.esquisse.ui

import android.graphics.Bitmap
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.gestures.detectHorizontalDragGestures
import androidx.compose.foundation.gestures.detectTransformGestures
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.safeDrawingPadding
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.graphics.drawscope.clipRect
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.layout.onSizeChanged
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.IntOffset
import androidx.compose.ui.unit.IntSize
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.compose.ui.window.Dialog
import androidx.compose.ui.window.DialogProperties
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.export.HeadlessSheetBands
import fr.pilmil.esquisse.library.FeuilletEntry
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import java.nio.ByteBuffer
import kotlin.math.max
import kotlin.math.min
import kotlin.math.roundToInt

object VariantCompareModel {
    const val DEFAULT_MAX_SIDE = 1024
    const val MIN_SPLIT = 0.05f
    const val MAX_SPLIT = 0.95f
    const val MIN_ZOOM = 1f
    const val MAX_ZOOM = 6f

    fun computeRenderSize(docWidth: Int, docHeight: Int, maxSide: Int = DEFAULT_MAX_SIDE): Pair<Int, Int> {
        if (docWidth <= 0 || docHeight <= 0 || maxSide <= 0) return 0 to 0
        val longest = max(docWidth, docHeight)
        if (longest <= maxSide) return docWidth to docHeight
        val scale = maxSide.toFloat() / longest.toFloat()
        return (docWidth * scale).roundToInt().coerceAtLeast(1) to
            (docHeight * scale).roundToInt().coerceAtLeast(1)
    }

    fun clampSplit(ratio: Float): Float =
        if (ratio.isFinite()) ratio.coerceIn(MIN_SPLIT, MAX_SPLIT) else 0.5f

    fun clampZoom(zoom: Float): Float =
        if (zoom.isFinite()) zoom.coerceIn(MIN_ZOOM, MAX_ZOOM) else MIN_ZOOM
}

@Composable
fun VariantCompareDialog(
    variants: List<FeuilletEntry>,
    initialLeftId: String,
    onDismiss: () -> Unit,
) {
    if (variants.size < 2) return
    var leftEntry by remember(variants, initialLeftId) {
        mutableStateOf(variants.firstOrNull { it.meta.id == initialLeftId } ?: variants.first())
    }
    var rightEntry by remember(variants, leftEntry) {
        mutableStateOf(variants.firstOrNull { it.meta.id != leftEntry.meta.id } ?: variants.last())
    }
    var leftBitmap by remember { mutableStateOf<Bitmap?>(null) }
    var rightBitmap by remember { mutableStateOf<Bitmap?>(null) }
    var splitRatio by remember { mutableFloatStateOf(0.5f) }
    var zoom by remember { mutableFloatStateOf(1f) }
    var pan by remember { mutableStateOf(Offset.Zero) }
    var viewportSize by remember { mutableStateOf(IntSize.Zero) }

    LaunchedEffect(leftEntry.meta.id) {
        val loaded = withContext(Dispatchers.IO) { renderVariantPreview(leftEntry) }
        leftBitmap?.recycle()
        leftBitmap = loaded
    }
    LaunchedEffect(rightEntry.meta.id) {
        val loaded = withContext(Dispatchers.IO) { renderVariantPreview(rightEntry) }
        rightBitmap?.recycle()
        rightBitmap = loaded
    }
    DisposableEffect(Unit) {
        onDispose {
            leftBitmap?.recycle()
            rightBitmap?.recycle()
        }
    }

    Dialog(onDismissRequest = onDismiss, properties = DialogProperties(usePlatformDefaultWidth = false)) {
        Column(
            modifier = Modifier
                .fillMaxSize()
                .background(EsquisseColors.StudioFloatingBg)
                .safeDrawingPadding(),
        ) {
            Row(
                verticalAlignment = Alignment.CenterVertically,
                modifier = Modifier.fillMaxWidth().padding(horizontal = 12.dp, vertical = 6.dp),
            ) {
                Text(
                    text = stringResource(R.string.ux_compare_title),
                    color = EsquisseColors.StudioPaperDefault,
                    fontFamily = FontFamily.Serif,
                    fontSize = 18.sp,
                    fontWeight = FontWeight.SemiBold,
                    modifier = Modifier.weight(1f),
                )
                TextButton(
                    onClick = {
                        zoom = 1f
                        pan = Offset.Zero
                        splitRatio = 0.5f
                    },
                    modifier = Modifier.heightIn(min = 48.dp),
                ) {
                    Text(stringResource(R.string.ux_compare_reset), color = EsquisseColors.StudioAccent)
                }
                TextButton(onClick = onDismiss, modifier = Modifier.heightIn(min = 48.dp)) {
                    Text(stringResource(R.string.action_close), color = EsquisseColors.StudioPaperDefault)
                }
            }
            Row(
                horizontalArrangement = Arrangement.spacedBy(8.dp),
                modifier = Modifier.fillMaxWidth().padding(horizontal = 12.dp, vertical = 4.dp),
            ) {
                VariantSelectorButton(
                    label = stringResource(R.string.ux_compare_left, branchLabel(leftEntry)),
                    onClick = {
                        val idx = variants.indexOfFirst { it.meta.id == leftEntry.meta.id }
                        leftEntry = variants[(idx + 1) % variants.size]
                    },
                    modifier = Modifier.weight(1f),
                )
                VariantSelectorButton(
                    label = stringResource(R.string.ux_compare_right, branchLabel(rightEntry)),
                    onClick = {
                        val idx = variants.indexOfFirst { it.meta.id == rightEntry.meta.id }
                        rightEntry = variants[(idx + 1) % variants.size]
                    },
                    modifier = Modifier.weight(1f),
                )
            }
            HorizontalDivider(thickness = 1.dp, color = EsquisseColors.StudioBorder)
            Box(
                modifier = Modifier
                    .fillMaxWidth()
                    .weight(1f)
                    .onSizeChanged { viewportSize = it }
                    .pointerInput(Unit) {
                        detectTransformGestures { _, panDelta, zoomDelta, _ ->
                            zoom = VariantCompareModel.clampZoom(zoom * zoomDelta)
                            pan += panDelta
                        }
                    }
                    .pointerInput(viewportSize) {
                        detectHorizontalDragGestures { change, dragAmount ->
                            if (viewportSize.width > 0) {
                                val splitX = viewportSize.width * splitRatio
                                if (kotlin.math.abs(change.position.x - splitX) <= 64f) {
                                    change.consume()
                                    splitRatio = VariantCompareModel.clampSplit(
                                        splitRatio + dragAmount / viewportSize.width.toFloat(),
                                    )
                                }
                            }
                        }
                    },
            ) {
                val lBmp = leftBitmap
                val rBmp = rightBitmap
                Canvas(modifier = Modifier.fillMaxSize()) {
                    val splitX = size.width * splitRatio
                    if (lBmp != null) {
                        clipRect(left = 0f, top = 0f, right = splitX, bottom = size.height) {
                            drawFittedBitmap(lBmp, zoom, pan)
                        }
                    }
                    if (rBmp != null) {
                        clipRect(left = splitX, top = 0f, right = size.width, bottom = size.height) {
                            drawFittedBitmap(rBmp, zoom, pan)
                        }
                    }
                    drawLine(
                        color = Color.White,
                        start = Offset(splitX, 0f),
                        end = Offset(splitX, size.height),
                        strokeWidth = 3f,
                    )
                }
            }
        }
    }
}

@Composable
private fun VariantSelectorButton(
    label: String,
    onClick: () -> Unit,
    modifier: Modifier = Modifier,
) {
    TextButton(
        onClick = onClick,
        shape = RoundedCornerShape(4.dp),
        modifier = modifier.heightIn(min = 48.dp),
    ) {
        Text(
            text = label,
            color = MaterialTheme.colorScheme.onSurface,
            fontFamily = FontFamily.Monospace,
            fontSize = 12.sp,
            maxLines = 1,
        )
    }
}

private fun androidx.compose.ui.graphics.drawscope.DrawScope.drawFittedBitmap(
    bmp: Bitmap,
    zoom: Float,
    pan: Offset,
) {
    val baseScale = min(size.width / bmp.width.toFloat(), size.height / bmp.height.toFloat())
    val drawW = (bmp.width * baseScale * zoom).roundToInt().coerceAtLeast(1)
    val drawH = (bmp.height * baseScale * zoom).roundToInt().coerceAtLeast(1)
    val dstX = ((size.width - drawW) * 0.5f + pan.x).roundToInt()
    val dstY = ((size.height - drawH) * 0.5f + pan.y).roundToInt()
    drawImage(
        image = bmp.asImageBitmap(),
        dstOffset = IntOffset(dstX, dstY),
        dstSize = IntSize(drawW, drawH),
    )
}

private fun renderVariantPreview(entry: FeuilletEntry): Bitmap? {
    val bands = HeadlessSheetBands(entry)
    return try {
        val (outW, outH) = VariantCompareModel.computeRenderSize(bands.width, bands.height)
        if (outW <= 0 || outH <= 0) return null
        val scale = outW.toFloat() / bands.width.toFloat()
        val raw = ByteArray(outW * outH * 4)
        bands.readBand(scale, 0, outH, raw)
        Bitmap.createBitmap(outW, outH, Bitmap.Config.ARGB_8888).apply {
            copyPixelsFromBuffer(ByteBuffer.wrap(raw))
        }
    } catch (_: Throwable) {
        null
    } finally {
        bands.close()
    }
}
