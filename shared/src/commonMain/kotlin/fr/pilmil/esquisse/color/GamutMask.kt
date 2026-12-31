package fr.pilmil.esquisse.color

import kotlin.math.PI
import kotlin.math.atan2
import kotlin.math.cos
import kotlin.math.hypot
import kotlin.math.sin

/** Formes classiques de masques de gamme chromatique (James Gurney / Krita). */
enum class GamutMaskPreset {
    NONE,
    ATMOSPHERIC_TRIAD,
    COMPLEMENTARY_BAND,
    Y_SPLIT,
    MOOD_DIAMOND,
}

/** Point normalisé dans le disque chromatique de rayon 1. */
data class GamutPoint(val x: Float, val y: Float)

/** Définition pure d'un masque de gamme chromatique tournable et verrouillable. */
data class GamutMaskSpec(
    val preset: GamutMaskPreset = GamutMaskPreset.NONE,
    val rotationDeg: Float = 0f,
    val locked: Boolean = false,
) {
    val isActive: Boolean get() = preset != GamutMaskPreset.NONE
}

/**
 * Masque de gamme chromatique pur (multiplateforme) : définit un polygone convexe sur le disque
 * teinte/saturation, teste l'appartenance et projette une couleur hors gamme sur le bord le plus proche.
 */
object GamutMask {
    private const val EPS = 1e-5f

    /** Sommets normalisés (dans le disque unité) après rotation de [spec.rotationDeg]. */
    fun polygonPoints(spec: GamutMaskSpec): List<GamutPoint> {
        val base = basePolygon(spec.preset)
        if (base.isEmpty()) return emptyList()
        val rot = ColorMath.normalizeHue(spec.rotationDeg) * PI.toFloat() / 180f
        val c = cos(rot)
        val s = sin(rot)
        return base.map { pt -> GamutPoint(pt.x * c - pt.y * s, pt.x * s + pt.y * c) }
    }

    /** Vrai si la couleur ([hueDeg], [sat]) est à l'intérieur du masque (ou si aucun masque n'est actif). */
    fun contains(spec: GamutMaskSpec, hueDeg: Float, sat: Float): Boolean {
        val poly = polygonPoints(spec)
        if (poly.size < 3) return true
        val target = toDisk(hueDeg, sat)
        var sign = 0
        for (i in poly.indices) {
            val a = poly[i]
            val b = poly[(i + 1) % poly.size]
            val cross = (b.x - a.x) * (target.y - a.y) - (b.y - a.y) * (target.x - a.x)
            if (cross > EPS) {
                if (sign < 0) return false
                sign = 1
            } else if (cross < -EPS) {
                if (sign > 0) return false
                sign = -1
            }
        }
        return true
    }

    /**
     * Ramène ([hueDeg], [sat]) dans le polygone du masque par projection orthogonale sur l'arête la plus proche
     * si le masque est actif et que la couleur sort du polygone.
     */
    fun clampToGamut(spec: GamutMaskSpec, hueDeg: Float, sat: Float): Pair<Float, Float> {
        val cleanH = ColorMath.normalizeHue(hueDeg)
        val cleanS = sat.coerceIn(0f, 1f)
        val poly = polygonPoints(spec)
        if (poly.size < 3 || contains(spec, cleanH, cleanS)) return cleanH to cleanS
        val target = toDisk(cleanH, cleanS)
        var best = poly[0]
        var bestDistSq = Float.POSITIVE_INFINITY
        for (i in poly.indices) {
            val projected = projectOntoSegment(target, poly[i], poly[(i + 1) % poly.size])
            val dx = projected.x - target.x
            val dy = projected.y - target.y
            val distSq = dx * dx + dy * dy
            if (distSq < bestDistSq) {
                bestDistSq = distSq
                best = projected
            }
        }
        val radius = hypot(best.x, best.y).coerceIn(0f, 1f)
        val angle = if (radius < 1e-4f) {
            cleanH
        } else {
            ColorMath.normalizeHue(atan2(best.y.toDouble(), best.x.toDouble()).toFloat() * 180f / PI.toFloat())
        }
        return angle to radius
    }

    /** Coordonnées dans le disque unité pour une teinte et une saturation données. */
    fun toDisk(hueDeg: Float, sat: Float): GamutPoint {
        val rad = ColorMath.normalizeHue(hueDeg) * PI.toFloat() / 180f
        val r = sat.coerceIn(0f, 1f)
        return GamutPoint(r * cos(rad), r * sin(rad))
    }

    /** Convertit un sommet normalisé en coordonnées d'écran sur un disque de centre ([cx], [cy]) et rayon [radius]. */
    fun toCanvas(pt: GamutPoint, cx: Float, cy: Float, radius: Float): GamutPoint =
        GamutPoint(cx + pt.x * radius, cy + pt.y * radius)

    private fun basePolygon(preset: GamutMaskPreset): List<GamutPoint> = when (preset) {
        GamutMaskPreset.NONE -> emptyList()
        GamutMaskPreset.ATMOSPHERIC_TRIAD -> listOf(
            polar(0f, 0.94f),
            polar(142f, 0.72f),
            polar(228f, 0.64f),
        )
        GamutMaskPreset.COMPLEMENTARY_BAND -> listOf(
            polar(-20f, 0.92f),
            polar(20f, 0.92f),
            polar(162f, 0.80f),
            polar(198f, 0.80f),
        )
        GamutMaskPreset.Y_SPLIT -> listOf(
            polar(0f, 0.94f),
            polar(55f, 0.52f),
            polar(150f, 0.84f),
            polar(210f, 0.84f),
            polar(305f, 0.52f),
        )
        GamutMaskPreset.MOOD_DIAMOND -> listOf(
            polar(0f, 0.90f),
            polar(72f, 0.45f),
            polar(180f, 0.68f),
            polar(288f, 0.45f),
        )
    }

    private fun polar(angleDeg: Float, radius: Float): GamutPoint {
        val rad = angleDeg * PI.toFloat() / 180f
        return GamutPoint(radius * cos(rad), radius * sin(rad))
    }

    private fun projectOntoSegment(p: GamutPoint, a: GamutPoint, b: GamutPoint): GamutPoint {
        val vx = b.x - a.x
        val vy = b.y - a.y
        val lenSq = vx * vx + vy * vy
        if (lenSq <= EPS) return a
        val t = (((p.x - a.x) * vx + (p.y - a.y) * vy) / lenSq).coerceIn(0f, 1f)
        return GamutPoint(a.x + vx * t, a.y + vy * t)
    }
}
