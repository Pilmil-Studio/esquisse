package fr.pilmil.esquisse.innovations

import kotlin.math.abs
import kotlin.math.hypot

data class Point2D(val x: Float, val y: Float)

data class VanishingPointResult(val point: Point2D, val confidence: Float)

/** Piste 4 : Guides inférés du geste (point de fuite depuis 2 fuyantes). */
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

}
