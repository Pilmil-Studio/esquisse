package fr.pilmil.esquisse.innovations

import kotlin.math.PI
import kotlin.math.abs
import kotlin.math.atan2
import kotlin.math.hypot
import kotlin.math.max
import kotlin.math.min

data class Point2D(val x: Float, val y: Float)

data class VanishingPointResult(val point: Point2D, val confidence: Float)

data class PerspectiveEllipseResult(
    val center: Point2D,
    val radiusMajor: Float,
    val radiusMinor: Float,
    val angleRad: Float,
)

/** Piste 4 : Guides inférés du geste (point de fuite depuis 2 fuyantes, ellipse en perspective). */
object GestureGuideInference {

    fun inferVanishingPoint(strokeA: List<Point2D>, strokeB: List<Point2D>): VanishingPointResult? {
        if (strokeA.size < 2 || strokeB.size < 2) return null
        val a0 = strokeA.first()
        val a1 = strokeA.last()
        val b0 = strokeB.first()
        val b1 = strokeB.last()
        val dax = a1.x - a0.x
        val day = a1.y - a0.y
        val dbx = b1.x - b0.x
        val dby = b1.y - b0.y
        val lenA = hypot(dax, day)
        val lenB = hypot(dbx, dby)
        if (lenA < 8f || lenB < 8f) return null

        val denom = dax * dby - day * dbx
        val sinAngle = abs(denom) / (lenA * lenB)
        if (sinAngle < 0.04f) return null

        val t = ((b0.x - a0.x) * dby - (b0.y - a0.y) * dbx) / denom
        val ix = a0.x + t * dax
        val iy = a0.y + t * day
        val conf = sinAngle.coerceIn(0f, 1f)
        return VanishingPointResult(Point2D(ix, iy), conf)
    }

    fun inferPerspectiveEllipse(points: List<Point2D>): PerspectiveEllipseResult? {
        if (points.size < 6) return null
        var minX = Float.POSITIVE_INFINITY
        var maxX = Float.NEGATIVE_INFINITY
        var minY = Float.POSITIVE_INFINITY
        var maxY = Float.NEGATIVE_INFINITY
        var sumX = 0f
        var sumY = 0f
        for (p in points) {
            minX = min(minX, p.x)
            maxX = max(maxX, p.x)
            minY = min(minY, p.y)
            maxY = max(maxY, p.y)
            sumX += p.x
            sumY += p.y
        }
        val cx = sumX / points.size
        val cy = sumY / points.size
        val rx = (maxX - minX) * 0.5f
        val ry = (maxY - minY) * 0.5f
        if (rx < 4f || ry < 4f) return null

        var sxx = 0.0
        var syy = 0.0
        var sxy = 0.0
        for (p in points) {
            val dx = (p.x - cx).toDouble()
            val dy = (p.y - cy).toDouble()
            sxx += dx * dx
            syy += dy * dy
            sxy += dx * dy
        }
        val angle = 0.5 * atan2(2.0 * sxy, sxx - syy)
        val major = max(rx, ry)
        val minor = min(rx, ry)
        return PerspectiveEllipseResult(
            center = Point2D(cx, cy),
            radiusMajor = major,
            radiusMinor = minor,
            angleRad = angle.toFloat().let { if (it < -PI.toFloat()) it + (2f * PI.toFloat()) else it },
        )
    }
}
