package fr.pilmil.esquisse.ui

import android.graphics.Bitmap
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.FilterQuality
import androidx.compose.ui.graphics.ImageBitmap
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.graphics.toArgb
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.unit.IntOffset
import androidx.compose.ui.unit.IntSize
import fr.pilmil.esquisse.brush.BrushPreviewCache
import fr.pilmil.esquisse.brush.BrushPreviewKey
import fr.pilmil.esquisse.brush.BrushPreviewRenderer
import fr.pilmil.esquisse.brush.LocalBrushPreviewRenderer
import fr.pilmil.esquisse.engine.EsquisseEngine
import fr.pilmil.esquisse.prefs.BrushAdjustment
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.withContext
import java.nio.ByteBuffer
import kotlin.math.roundToInt

/** Fournit le moteur C++ sans verrou pour les aperçus de brosses (suréchantillonnés 2×). */
@Composable
internal fun ProvideBrushPreviewRenderer(content: @Composable () -> Unit) {
    val renderer = remember {
        BrushPreviewRenderer { brushId, baseRadiusPx, colorArgb, opacity, overrides, dynamics, w, h, outRgba ->
            BrushPreviewCache.isEngineOk(
                EsquisseEngine.renderBrushPreviewStateless(
                    brush = brushId,
                    baseRadius = baseRadiusPx,
                    colorArgb = colorArgb,
                    opacity = opacity,
                    overrides = overrides,
                    dynamics = dynamics,
                    outW = w,
                    outH = h,
                    outRgba = outRgba,
                ),
            )
        }
    }
    CompositionLocalProvider(LocalBrushPreviewRenderer provides renderer, content = content)
}

/**
 * Aperçu de trait de brosse rendu par le moteur C++ suréchantillonné (2×) et mis en cache LRU.
 * Utilise automatiquement [drawEffectiveBrushPreview] en repli immédiat ou hors contexte natif (Paparazzi/JUnit).
 */
@Composable
internal fun BrushStrokePreview(
    base: BrushDescriptor,
    adjustment: BrushAdjustment,
    color: Color,
    modifier: Modifier = Modifier,
    opacity: Float = base.defaultOpacity,
    debounceMs: Long = 0L,
) {
    val renderer = LocalBrushPreviewRenderer.current
    val density = LocalDensity.current
    val colorArgb = color.toArgb()

    BoxWithConstraints(modifier = modifier) {
        val rawW = with(density) { maxWidth.toPx() }.roundToInt()
        val rawH = with(density) { maxHeight.toPx() }.roundToInt()
        // Arrondi par palier de 16 px pour maximiser les succès du cache LRU.
        val targetW = ((rawW.coerceAtLeast(BrushPreviewCache.MIN_WIDTH_PX) + 15) / 16 * 16)
            .coerceIn(BrushPreviewCache.MIN_WIDTH_PX, BrushPreviewCache.MAX_WIDTH_PX)
        val targetH = ((rawH.coerceAtLeast(BrushPreviewCache.MIN_HEIGHT_PX) + 7) / 8 * 8)
            .coerceIn(BrushPreviewCache.MIN_HEIGHT_PX, BrushPreviewCache.MAX_HEIGHT_PX)

        val key = remember(base.id, adjustment, colorArgb, opacity, targetW, targetH) {
            BrushPreviewKey.of(
                presetId = base.id,
                adjustment = adjustment,
                colorArgb = colorArgb,
                opacity = opacity,
                widthPx = targetW,
                heightPx = targetH,
            )
        }

        var imageBitmap by remember(key) {
            mutableStateOf(
                BrushPreviewCache.shared.get(key)?.let { rgbaToImageBitmap(it, targetW, targetH) },
            )
        }

        LaunchedEffect(key, renderer, debounceMs) {
            if (renderer == null || imageBitmap != null) return@LaunchedEffect
            if (debounceMs > 0L) {
                delay(debounceMs)
            }
            val rgba = withContext(Dispatchers.Default) {
                BrushPreviewCache.shared.getOrRender(key, renderer)
            }
            if (rgba != null) {
                imageBitmap = rgbaToImageBitmap(rgba, targetW, targetH)
            }
        }

        Canvas(modifier = Modifier.fillMaxSize()) {
            val bmp = imageBitmap
            if (bmp != null) {
                drawImage(
                    image = bmp,
                    dstOffset = IntOffset.Zero,
                    dstSize = IntSize(size.width.roundToInt().coerceAtLeast(1), size.height.roundToInt().coerceAtLeast(1)),
                    filterQuality = FilterQuality.High,
                )
            } else {
                drawEffectiveBrushPreview(base, adjustment, color)
            }
        }
    }
}

private fun rgbaToImageBitmap(rgba: ByteArray, width: Int, height: Int): ImageBitmap? {
    if (rgba.size != width * height * 4 || width <= 0 || height <= 0) return null
    val bmp = Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888)
    bmp.isPremultiplied = true
    bmp.copyPixelsFromBuffer(ByteBuffer.wrap(rgba))
    return bmp.asImageBitmap()
}
