package fr.pilmil.esquisse.atelier

import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.ColorMatrix
import android.graphics.Paint
import fr.pilmil.esquisse.ui.HarmonyChoice
import kotlin.math.abs
import kotlin.math.max
import kotlin.math.min
import kotlin.math.roundToInt

/**
 * Aides pures pour les innovations Atelier côté Android (palette vivante, filtres rétroviseur, planche contact).
 */
object InnovationsController {

    /** Extrait jusqu'à [maxSwatches] couleurs dominantes non transparentes d'un aperçu de toile. */
    fun extractSwatchesFromBitmap(bitmap: Bitmap?, maxSwatches: Int = 6): List<Int> {
        if (bitmap == null || bitmap.width <= 0 || bitmap.height <= 0 || maxSwatches <= 0) return emptyList()
        val px = IntArray(bitmap.width * bitmap.height)
        bitmap.getPixels(px, 0, bitmap.width, 0, 0, bitmap.width, bitmap.height)
        return extractSwatchesFromPixels(px, maxSwatches)
    }

    internal fun extractSwatchesFromPixels(pixels: IntArray, maxSwatches: Int = 6): List<Int> {
        if (pixels.isEmpty() || maxSwatches <= 0) return emptyList()
        val counts = HashMap<Int, Int>()
        for (c in pixels) {
            val a = (c ushr 24) and 0xFF
            if (a < 32) continue
            // Quantification 5 bits par canal pour regrouper les nuances proches.
            val r = ((c ushr 16) and 0xF8)
            val g = ((c ushr 8) and 0xF8)
            val b = (c and 0xF8)
            val bucket = (0xFF shl 24) or (r shl 16) or (g shl 8) or b
            counts[bucket] = (counts[bucket] ?: 0) + 1
        }
        return counts.entries
            .sortedByDescending { it.value }
            .take(maxSwatches)
            .map { it.key }
    }

    /** Génère une harmonie contrainte autour de [seedArgb] (Zorn, triade, complémentaire, analogue). */
    fun harmonySwatches(seedArgb: Int, choice: HarmonyChoice): List<Int> {
        val hsl = rgbToHsl(seedArgb)
        return when (choice) {
            HarmonyChoice.ZORN -> listOf(
                0xFFD4C4A8.toInt(), // ocre clair
                0xFFA63429.toInt(), // vermillon terre
                0xFF2B2B2B.toInt(), // noir d'ivoire
                0xFFF4EFE6.toInt(), // blanc chaud
                seedArgb,
            )
            HarmonyChoice.TRIAD -> listOf(
                seedArgb,
                hslToRgb((hsl[0] + 120f) % 360f, hsl[1], hsl[2]),
                hslToRgb((hsl[0] + 240f) % 360f, hsl[1], hsl[2]),
            )
            HarmonyChoice.COMPLEMENTARY -> listOf(
                seedArgb,
                hslToRgb((hsl[0] + 180f) % 360f, hsl[1], hsl[2]),
                hslToRgb(hsl[0], (hsl[1] * 0.5f).coerceIn(0f, 1f), (hsl[2] + 0.15f).coerceIn(0f, 1f)),
            )
            HarmonyChoice.ANALOGOUS -> listOf(
                hslToRgb((hsl[0] + 330f) % 360f, hsl[1], hsl[2]),
                seedArgb,
                hslToRgb((hsl[0] + 30f) % 360f, hsl[1], hsl[2]),
            )
        }
    }

    /** Matrice d'affichage non destructive pour rétroviseur négatif et pré-contrôle impression doux. */
    fun displayColorMatrix(negative: Boolean, softProofPrint: Boolean): ColorMatrix? {
        if (!negative && !softProofPrint) return null
        val matrix = ColorMatrix()
        if (softProofPrint) {
            // Simulation douce gamut papier mat : légère compression du contraste et des hautes lumières.
            matrix.postConcat(
                ColorMatrix(
                    floatArrayOf(
                        0.92f, 0.03f, 0.02f, 0f, 10f,
                        0.02f, 0.91f, 0.03f, 0f, 10f,
                        0.02f, 0.03f, 0.88f, 0f, 12f,
                        0f, 0f, 0f, 1f, 0f,
                    ),
                ),
            )
        }
        if (negative) {
            matrix.postConcat(
                ColorMatrix(
                    floatArrayOf(
                        -1f, 0f, 0f, 0f, 255f,
                        0f, -1f, 0f, 0f, 255f,
                        0f, 0f, -1f, 0f, 255f,
                        0f, 0f, 0f, 1f, 0f,
                    ),
                ),
            )
        }
        return matrix
    }

    /** Assemble une planche contact hors ligne pour les études chronométrées (Piste 14). */
    fun buildContactSheet(poses: List<Bitmap>, cols: Int = 3, cellPx: Int = 256, gapPx: Int = 12): Bitmap? {
        if (poses.isEmpty() || cols <= 0 || cellPx <= 0) return null
        val rows = (poses.size + cols - 1) / cols
        val w = cols * cellPx + (cols + 1) * gapPx
        val h = rows * cellPx + (rows + 1) * gapPx
        val out = Bitmap.createBitmap(w, h, Bitmap.Config.ARGB_8888)
        val canvas = Canvas(out)
        canvas.drawColor(0xFFF4EFE6.toInt())
        val paint = Paint(Paint.FILTER_BITMAP_FLAG)
        poses.forEachIndexed { idx, bmp ->
            val r = idx / cols
            val c = idx % cols
            val left = gapPx + c * (cellPx + gapPx)
            val top = gapPx + r * (cellPx + gapPx)
            val dst = android.graphics.Rect(left, top, left + cellPx, top + cellPx)
            canvas.drawBitmap(bmp, null, dst, paint)
        }
        return out
    }

    private fun rgbToHsl(argb: Int): FloatArray {
        val r = ((argb ushr 16) and 0xFF) / 255f
        val g = ((argb ushr 8) and 0xFF) / 255f
        val b = (argb and 0xFF) / 255f
        val cMax = max(r, max(g, b))
        val cMin = min(r, min(g, b))
        val d = cMax - cMin
        val l = (cMax + cMin) * 0.5f
        val s = if (d == 0f) 0f else d / (1f - abs(2f * l - 1f))
        var h = when {
            d == 0f -> 0f
            cMax == r -> 60f * (((g - b) / d) % 6f)
            cMax == g -> 60f * ((b - r) / d + 2f)
            else -> 60f * ((r - g) / d + 4f)
        }
        if (h < 0f) h += 360f
        return floatArrayOf(h, s.coerceIn(0f, 1f), l.coerceIn(0f, 1f))
    }

    private fun hslToRgb(hDeg: Float, s: Float, l: Float): Int {
        val h = ((hDeg % 360f) + 360f) % 360f
        val c = (1f - abs(2f * l - 1f)) * s
        val x = c * (1f - abs((h / 60f) % 2f - 1f))
        val m = l - c * 0.5f
        val (r1, g1, b1) = when {
            h < 60f -> Triple(c, x, 0f)
            h < 120f -> Triple(x, c, 0f)
            h < 180f -> Triple(0f, c, x)
            h < 240f -> Triple(0f, x, c)
            h < 300f -> Triple(x, 0f, c)
            else -> Triple(c, 0f, x)
        }
        val r = ((r1 + m) * 255f).roundToInt().coerceIn(0, 255)
        val g = ((g1 + m) * 255f).roundToInt().coerceIn(0, 255)
        val b = ((b1 + m) * 255f).roundToInt().coerceIn(0, 255)
        return (0xFF shl 24) or (r shl 16) or (g shl 8) or b
    }
}
