package fr.pilmil.esquisse.prefs

import android.graphics.BitmapFactory
import fr.pilmil.esquisse.engine.BrushDynamics
import fr.pilmil.esquisse.engine.EsquisseConstants
import java.nio.ByteBuffer
import java.nio.ByteOrder
import kotlin.math.abs
import kotlin.math.sqrt

/**
 * Importe une pointe de brosse depuis un fichier `.gbr` (GIMP Brush v1/v2) ou une image PNG/WebP/JPEG,
 * et en déduit un préréglage [CustomBrush] compatible avec le moteur de pinceau paramétrique.
 */
object BrushTipImporter {

    data class TipMask(
        val name: String,
        val width: Int,
        val height: Int,
        val alpha: ByteArray,
    )

    /**
     * Brosse paramétrique déduite de la pointe ; avec [tips], la pointe elle-même est gardée et la brosse
     * la fait enregistrer dans le moteur (`bitmapTipId`).
     */
    fun importFromBytes(bytes: ByteArray, fallbackName: String, tips: BrushTipStore? = null): CustomBrush? {
        val mask = decodeGbr(bytes) ?: decodeImage(bytes, fallbackName) ?: return null
        val brush = buildCustomBrush(mask)
        val tipId = tips?.save(mask.width, mask.height, mask.alpha) ?: return brush
        return brush.copy(adjustment = brush.adjustment.copy(dynamics = BrushDynamics(bitmapTipId = tipId)))
    }

    /** Décode le format binaire GIMP Brush (`.gbr`, version 1 ou 2, niveaux de gris 1 o ou RGBA 4 o). */
    fun decodeGbr(bytes: ByteArray): TipMask? {
        if (bytes.size < 24) return null
        val buf = ByteBuffer.wrap(bytes).order(ByteOrder.BIG_ENDIAN)
        val headerSize = buf.int
        val version = buf.int
        val width = buf.int
        val height = buf.int
        val bpp = buf.int
        if (headerSize < 20 || headerSize > bytes.size) return null
        if (width !in 1..2048 || height !in 1..2048) return null
        if (bpp != 1 && bpp != 4) return null

        val nameOffset = if (version == 2) {
            if (headerSize < 28 || bytes.size < 28) return null
            val magic = buf.int
            if (magic != GBR_MAGIC) return null
            buf.int // spacing
            28
        } else if (version == 1) {
            20
        } else {
            return null
        }

        val pixelCount = width.toLong() * height.toLong()
        val expectedBytes = headerSize.toLong() + pixelCount * bpp.toLong()
        if (expectedBytes > bytes.size.toLong()) return null

        val rawName = if (headerSize > nameOffset) {
            val len = (headerSize - nameOffset).coerceAtMost(128)
            String(bytes, nameOffset, len, Charsets.UTF_8).substringBefore('\u0000').trim()
        } else {
            ""
        }
        val alpha = ByteArray(pixelCount.toInt())
        val pOff = headerSize
        if (bpp == 1) {
            for (i in alpha.indices) {
                alpha[i] = bytes[pOff + i]
            }
        } else {
            for (i in alpha.indices) {
                alpha[i] = bytes[pOff + i * 4 + 3]
            }
        }
        return TipMask(
            name = rawName.ifBlank { "GIMP Brush" },
            width = width,
            height = height,
            alpha = alpha,
        )
    }

    private fun decodeImage(bytes: ByteArray, fallbackName: String): TipMask? {
        val bmp = BitmapFactory.decodeByteArray(bytes, 0, bytes.size) ?: return null
        return try {
            val w = bmp.width.coerceAtMost(512)
            val h = bmp.height.coerceAtMost(512)
            if (w <= 0 || h <= 0) return null
            val scaled = if (bmp.width != w || bmp.height != h) {
                android.graphics.Bitmap.createScaledBitmap(bmp, w, h, true)
            } else {
                bmp
            }
            val pixels = IntArray(w * h)
            scaled.getPixels(pixels, 0, w, 0, 0, w, h)
            if (scaled !== bmp) scaled.recycle()

            val hasAlpha = pixels.any { ((it ushr 24) and 0xFF) < 250 }
            val alpha = ByteArray(w * h)
            for (i in pixels.indices) {
                val p = pixels[i]
                alpha[i] = if (hasAlpha) {
                    ((p ushr 24) and 0xFF).toByte()
                } else {
                    val r = (p ushr 16) and 0xFF
                    val g = (p ushr 8) and 0xFF
                    val b = p and 0xFF
                    val luma = (r * 77 + g * 150 + b * 29) shr 8
                    (255 - luma).coerceIn(0, 255).toByte()
                }
            }
            TipMask(
                name = fallbackName.substringBeforeLast('.').ifBlank { "Pointe PNG" },
                width = w,
                height = h,
                alpha = alpha,
            )
        } finally {
            bmp.recycle()
        }
    }

    fun buildCustomBrush(mask: TipMask): CustomBrush {
        val w = mask.width
        val h = mask.height
        var sum = 0.0
        var sumSq = 0.0
        var nonZero = 0
        var minX = w
        var maxX = -1
        var minY = h
        var maxY = -1
        for (y in 0 until h) {
            for (x in 0 until w) {
                val v = (mask.alpha[y * w + x].toInt() and 0xFF) / 255.0
                if (v > 0.04) {
                    nonZero++
                    sum += v
                    sumSq += v * v
                    if (x < minX) minX = x
                    if (x > maxX) maxX = x
                    if (y < minY) minY = y
                    if (y > maxY) maxY = y
                }
            }
        }
        val mean = if (nonZero > 0) sum / nonZero else 0.8
        val variance = if (nonZero > 0) (sumSq / nonZero - mean * mean).coerceAtLeast(0.0) else 0.0
        val stdDev = sqrt(variance).toFloat()
        val bw = if (maxX >= minX) (maxX - minX + 1).toFloat() else w.toFloat()
        val bh = if (maxY >= minY) (maxY - minY + 1).toFloat() else h.toFloat()
        val aspect = (minOf(bw, bh) / maxOf(bw, bh).coerceAtLeast(1f)).coerceIn(0.15f, 1.0f)

        val hardness = mean.toFloat().coerceIn(0.25f, 1.0f)
        val grain = (stdDev * 2.2f).coerceIn(0.0f, 0.85f)
        val cleanName = mask.name.take(CustomBrushStore.MAX_NAME_LENGTH).ifBlank { "Pointe" }
        return CustomBrush(
            id = "tip_${abs(cleanName.hashCode())}_${System.currentTimeMillis() % 100000}",
            name = cleanName,
            basePresetId = EsquisseConstants.BRUSH_CHARCOAL,
            adjustment = BrushAdjustment(
                hardness = hardness,
                grain = grain,
                fixedAspect = aspect,
            ),
        )
    }

    private const val GBR_MAGIC = 0x47494D50 // "GIMP"
}
