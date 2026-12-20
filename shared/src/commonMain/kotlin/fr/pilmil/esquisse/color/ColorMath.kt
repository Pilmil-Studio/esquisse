package fr.pilmil.esquisse.color

import kotlin.math.PI
import kotlin.math.abs
import kotlin.math.cos
import kotlin.math.max
import kotlin.math.min
import kotlin.math.roundToInt
import kotlin.math.sin

/** Couleur TSL (Teinte 0..360, Saturation 0..1, Luminosité 0..1). */
data class HslColor(
    val h: Float,
    val s: Float,
    val l: Float,
)

/** Couleur TSV (Teinte 0..360, Saturation 0..1, Valeur 0..1) pour le carré sélecteur. */
data class HsvColor(
    val h: Float,
    val s: Float,
    val v: Float,
)

enum class HarmonyMode {
    NONE,
    COMPLEMENTARY,
    TRIAD,
    TETRAD,
}

data class RingPoint(
    val x: Float,
    val y: Float,
    val hueDeg: Float,
)

data class BuiltInPalette(
    val id: String,
    val colors: List<Int>,
)

/**
 * Fonctions chromatiques pures en Kotlin (TSL/TSV <-> ARGB et géométrie des masques de gamme),
 * testables sur JVM.
 */
object ColorMath {

    fun normalizeHue(hueDeg: Float): Float {
        if (!hueDeg.isFinite()) return 0f
        var h = hueDeg % 360f
        if (h < 0f) h += 360f
        if (h >= 360f) h = 0f
        return h
    }

    fun hslToArgb(h: Float, s: Float, l: Float, alpha: Int = 0xFF): Int {
        val hue = normalizeHue(h)
        val sat = s.coerceIn(0f, 1f)
        val lig = l.coerceIn(0f, 1f)
        val c = (1f - abs(2f * lig - 1f)) * sat
        val x = c * (1f - abs((hue / 60f) % 2f - 1f))
        val m = lig - c * 0.5f

        val (r1, g1, b1) = sectorRgb(hue, c, x)
        return packArgb(
            alpha = alpha,
            r = ((r1 + m) * 255f).roundToInt(),
            g = ((g1 + m) * 255f).roundToInt(),
            b = ((b1 + m) * 255f).roundToInt(),
        )
    }

    fun argbToHsl(argb: Int): HslColor {
        val r = ((argb ushr 16) and 0xFF) / 255f
        val g = ((argb ushr 8) and 0xFF) / 255f
        val b = (argb and 0xFF) / 255f

        val cMax = max(r, max(g, b))
        val cMin = min(r, min(g, b))
        val delta = cMax - cMin
        val l = (cMax + cMin) * 0.5f

        val s = if (delta <= 1e-6f) {
            0f
        } else {
            (delta / (1f - abs(2f * l - 1f))).coerceIn(0f, 1f)
        }
        val h = computeHue(r, g, b, cMax, delta)
        return HslColor(h = h, s = s, l = l.coerceIn(0f, 1f))
    }

    fun hsvToArgb(h: Float, s: Float, v: Float, alpha: Int = 0xFF): Int {
        val hue = normalizeHue(h)
        val sat = s.coerceIn(0f, 1f)
        val value = v.coerceIn(0f, 1f)
        val c = value * sat
        val x = c * (1f - abs((hue / 60f) % 2f - 1f))
        val m = value - c

        val (r1, g1, b1) = sectorRgb(hue, c, x)
        return packArgb(
            alpha = alpha,
            r = ((r1 + m) * 255f).roundToInt(),
            g = ((g1 + m) * 255f).roundToInt(),
            b = ((b1 + m) * 255f).roundToInt(),
        )
    }

    fun argbToHsv(argb: Int): HsvColor {
        val r = ((argb ushr 16) and 0xFF) / 255f
        val g = ((argb ushr 8) and 0xFF) / 255f
        val b = (argb and 0xFF) / 255f

        val cMax = max(r, max(g, b))
        val cMin = min(r, min(g, b))
        val delta = cMax - cMin

        val s = if (cMax <= 1e-6f) 0f else (delta / cMax).coerceIn(0f, 1f)
        val h = computeHue(r, g, b, cMax, delta)
        return HsvColor(h = h, s = s, v = cMax.coerceIn(0f, 1f))
    }

    /** Angles de teinte (en degrés `[0, 360)`) pour le masque de gamme choisi. */
    fun harmonyAngles(baseHueDeg: Float, mode: HarmonyMode): List<Float> {
        val h = normalizeHue(baseHueDeg)
        return when (mode) {
            HarmonyMode.NONE -> listOf(h)
            HarmonyMode.COMPLEMENTARY -> listOf(h, normalizeHue(h + 180f))
            HarmonyMode.TRIAD -> listOf(h, normalizeHue(h + 120f), normalizeHue(h + 240f))
            HarmonyMode.TETRAD -> listOf(
                h,
                normalizeHue(h + 90f),
                normalizeHue(h + 180f),
                normalizeHue(h + 270f),
            )
        }
    }

    /**
     * Calcule les sommets sur l'anneau de teinte (0° à droite, sens trigonométrique horaire
     * aligné avec l'espace écran : `cos(rad)` en X, `sin(rad)` en Y).
     */
    fun harmonyPoints(
        centerX: Float,
        centerY: Float,
        radius: Float,
        baseHueDeg: Float,
        mode: HarmonyMode,
    ): List<RingPoint> = harmonyAngles(baseHueDeg, mode).map { angleDeg ->
        val rad = angleDeg * (PI / 180.0)
        RingPoint(
            x = centerX + radius * cos(rad).toFloat(),
            y = centerY + radius * sin(rad).toFloat(),
            hueDeg = angleDeg,
        )
    }

    private fun sectorRgb(hue: Float, c: Float, x: Float): Triple<Float, Float, Float> = when {
        hue < 60f -> Triple(c, x, 0f)
        hue < 120f -> Triple(x, c, 0f)
        hue < 180f -> Triple(0f, c, x)
        hue < 240f -> Triple(0f, x, c)
        hue < 300f -> Triple(x, 0f, c)
        else -> Triple(c, 0f, x)
    }

    private fun computeHue(
        r: Float,
        g: Float,
        b: Float,
        cMax: Float,
        delta: Float,
    ): Float {
        if (delta <= 1e-6f) return 0f
        val raw = when (cMax) {
            r -> 60f * (((g - b) / delta) % 6f)
            g -> 60f * (((b - r) / delta) + 2f)
            else -> 60f * (((r - g) / delta) + 4f)
        }
        return normalizeHue(raw)
    }

    private fun packArgb(alpha: Int, r: Int, g: Int, b: Int): Int {
        val a = alpha.coerceIn(0, 255)
        val rr = r.coerceIn(0, 255)
        val gg = g.coerceIn(0, 255)
        val bb = b.coerceIn(0, 255)
        return (a shl 24) or (rr shl 16) or (gg shl 8) or bb
    }
}

object BuiltInPalettes {
    val ALL: List<BuiltInPalette> = listOf(
        BuiltInPalette(
            id = "ink_graphite",
            colors = listOf(
                0xFF1E1E20.toInt(),
                0xFF4B4742.toInt(),
                0xFF70513D.toInt(),
                0xFF8C3B2B.toInt(),
                0xFF2D4A6E.toInt(),
                0xFFC78A28.toInt(),
                0xFF5E6C4E.toInt(),
                0xFFEAE4D8.toInt(),
            ),
        ),
        BuiltInPalette(
            id = "studio_pastels",
            colors = listOf(
                0xFFE8B4A2.toInt(),
                0xFFDFB6C4.toInt(),
                0xFFC4B7D9.toInt(),
                0xFFA8C6DA.toInt(),
                0xFFB3D1BE.toInt(),
                0xFFE6D5A9.toInt(),
                0xFFE7DFD3.toInt(),
                0xFF9EA3A8.toInt(),
            ),
        ),
        BuiltInPalette(
            id = "botanical_earth",
            colors = listOf(
                0xFF3E6B48.toInt(),
                0xFF264734.toInt(),
                0xFF7D9A78.toInt(),
                0xFFB0583A.toInt(),
                0xFF9F6B2F.toInt(),
                0xFFD4A74A.toInt(),
                0xFF5D4332.toInt(),
                0xFFDCD3C2.toInt(),
            ),
        ),
        BuiltInPalette(
            id = "vivid_primaries",
            colors = listOf(
                0xFFB8293D.toInt(),
                0xFFD95B26.toInt(),
                0xFFE5B822.toInt(),
                0xFF2D8A4E.toInt(),
                0xFF2066B0.toInt(),
                0xFF2B3B8C.toInt(),
                0xFF6E3B8C.toInt(),
                0xFF161618.toInt(),
            ),
        ),
    )
}
