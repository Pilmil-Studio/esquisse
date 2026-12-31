package fr.pilmil.esquisse.transform

import kotlin.math.hypot

/** Épingle de déformation marionnette : associe un point source sur la toile à sa position déplacée. */
data class PuppetPin(
    val id: Int,
    val srcX: Float,
    val srcY: Float,
    val dstX: Float,
    val dstY: Float,
)

/**
 * Solveur MLS rigide 2D (Schaefer, McPhail & Warren 2006, §2.3) pour la déformation marionnette.
 * Projette une grille 3×3 envoyée directement au moteur via `es_transform_update_mesh`, sans changer
 * ni le moteur C++ ni le format du journal.
 */
object PuppetWarpSolver {
    const val MAX_PINS = 12
    private const val EPS = 1e-4
    private const val EXACT_HIT_D2 = 1e-8

    fun solvePoint(x: Float, y: Float, pins: List<PuppetPin>): Pair<Float, Float> {
        if (pins.isEmpty()) return x to y
        if (pins.size == 1) {
            val p0 = pins[0]
            return (x + (p0.dstX - p0.srcX)) to (y + (p0.dstY - p0.srcY))
        }

        val qx = x.toDouble()
        val qy = y.toDouble()
        var wSum = 0.0
        var pStarX = 0.0
        var pStarY = 0.0
        var qStarX = 0.0
        var qStarY = 0.0

        for (pin in pins) {
            val dx = qx - pin.srcX.toDouble()
            val dy = qy - pin.srcY.toDouble()
            val d2 = dx * dx + dy * dy
            if (d2 <= EXACT_HIT_D2) {
                return pin.dstX to pin.dstY
            }
            val w = 1.0 / (d2 + EPS)
            wSum += w
            pStarX += w * pin.srcX.toDouble()
            pStarY += w * pin.srcY.toDouble()
            qStarX += w * pin.dstX.toDouble()
            qStarY += w * pin.dstY.toDouble()
        }

        if (wSum <= 0.0) return x to y
        pStarX /= wSum
        pStarY /= wSum
        qStarX /= wSum
        qStarY /= wSum

        var cosSum = 0.0
        var sinSum = 0.0
        for (pin in pins) {
            val dx = qx - pin.srcX.toDouble()
            val dy = qy - pin.srcY.toDouble()
            val w = 1.0 / (dx * dx + dy * dy + EPS)
            val phx = pin.srcX.toDouble() - pStarX
            val phy = pin.srcY.toDouble() - pStarY
            val qhx = pin.dstX.toDouble() - qStarX
            val qhy = pin.dstY.toDouble() - qStarY
            cosSum += w * (phx * qhx + phy * qhy)
            sinSum += w * (phx * qhy - phy * qhx)
        }

        val vx = qx - pStarX
        val vy = qy - pStarY
        val norm = hypot(cosSum, sinSum)
        if (norm <= 1e-12) {
            return (vx + qStarX).toFloat() to (vy + qStarY).toFloat()
        }
        val c = cosSum / norm
        val s = sinSum / norm
        val rx = c * vx - s * vy
        val ry = s * vx + c * vy
        return (rx + qStarX).toFloat() to (ry + qStarY).toFloat()
    }

    fun solveMesh3x3(baseMesh18: FloatArray, pins: List<PuppetPin>): FloatArray {
        require(baseMesh18.size >= 18) { "baseMesh18 must contain at least 18 floats" }
        val out = FloatArray(18)
        for (i in 0 until 9) {
            val (tx, ty) = solvePoint(baseMesh18[2 * i], baseMesh18[2 * i + 1], pins)
            out[2 * i] = tx
            out[2 * i + 1] = ty
        }
        return out
    }

    /** Retourne l'identifiant de l'épingle la plus proche dans [maxRadius], ou -1. */
    fun findNearestPinId(pins: List<PuppetPin>, x: Float, y: Float, maxRadius: Float): Int {
        var bestId = -1
        var bestD2 = maxRadius.toDouble() * maxRadius.toDouble()
        for (pin in pins) {
            val dx = x.toDouble() - pin.dstX.toDouble()
            val dy = y.toDouble() - pin.dstY.toDouble()
            val d2 = dx * dx + dy * dy
            if (d2 <= bestD2) {
                bestD2 = d2
                bestId = pin.id
            }
        }
        return bestId
    }

    /**
     * Inverse approchée initialisée par la transformation MLS inverse (src/dst permutés), puis affinée
     * par point fixe amorti (8 itérations max) : gère aussi les grandes rotations sans saut lors de
     * la pose d'une nouvelle épingle sur une grille déjà déformée. Retombe sur ([dstX], [dstY]) si le
     * résidu dépasse 4 px.
     */
    fun invertPoint(dstX: Float, dstY: Float, pins: List<PuppetPin>): Pair<Float, Float> {
        if (pins.isEmpty() || pins.all { it.srcX == it.dstX && it.srcY == it.dstY }) return dstX to dstY
        val inversePins = pins.map { PuppetPin(it.id, srcX = it.dstX, srcY = it.dstY, dstX = it.srcX, dstY = it.srcY) }
        var (sx, sy) = solvePoint(dstX, dstY, inversePins)
        var bestErr = Float.POSITIVE_INFINITY
        var bestX = sx
        var bestY = sy
        repeat(8) {
            val (fx, fy) = solvePoint(sx, sy, pins)
            val ex = dstX - fx
            val ey = dstY - fy
            val err = hypot(ex.toDouble(), ey.toDouble()).toFloat()
            if (err < bestErr) {
                bestErr = err
                bestX = sx
                bestY = sy
            }
            if (err < 1e-2f) return sx to sy
            sx += ex * 0.8f
            sy += ey * 0.8f
        }
        return if (bestErr <= 4f) bestX to bestY else dstX to dstY
    }
}
