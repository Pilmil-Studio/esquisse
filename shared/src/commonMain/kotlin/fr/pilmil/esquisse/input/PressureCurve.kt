package fr.pilmil.esquisse.input

/**
 * Courbe globale de pression du stylet (jamais appliquée au doigt, dont la pression est simulée par le moteur).
 *
 * Deux étages :
 * 1. bornes « pression min / max » : une pression normalisée `p` devient `u = (p - minP) / (maxP - minP)` bornée à
 *    `[0, 1]` (sous `minP` le trait reste au minimum, au-dessus de `maxP` il est plein) ;
 * 2. spline cubique monotone (Hermite, pentes de Fritsch-Carlson) passant par `(0, 0)`, `(x, y)` et `(1, 1)`.
 *
 * Les pentes d'extrémité valent la pente du segment voisin et la pente du point central est la moyenne harmonique
 * des deux pentes de segment : les rapports pente/sécante restent ≤ 2, ce qui garantit la monotonie. La courbe
 * linéaire (`x == y`, bornes 0 et 1) est l'identité exacte.
 *
 * Instance immuable ; [apply] est pure, sans allocation, utilisable depuis n'importe quel thread.
 */
class PressureCurve private constructor(
    val x: Float,
    val y: Float,
    val minP: Float,
    val maxP: Float,
) {
    private val identity: Boolean = x == y && minP == 0f && maxP == 1f
    private val invRange: Float = 1f / (maxP - minP)

    // Pentes des deux segments et tangentes de Hermite (pas d'allocation dans apply).
    private val s0: Float = y / x
    private val s1: Float = (1f - y) / (1f - x)
    private val m0: Float = s0
    private val m1: Float = 2f * s0 * s1 / (s0 + s1)
    private val m2: Float = s1

    val isLinear: Boolean get() = identity

    /** Pression normalisée `[0, 1]` en entrée, pression corrigée `[0, 1]` en sortie. Monotone croissante. */
    fun apply(p: Float): Float {
        val clamped = if (p > 0f) (if (p < 1f) p else 1f) else 0f // NaN -> 0
        if (identity) return clamped
        val scaled = (clamped - minP) * invRange
        val u = if (scaled > 0f) (if (scaled < 1f) scaled else 1f) else 0f
        val out = if (u <= x) {
            hermite(u / x, 0f, y, x * m0, x * m1)
        } else {
            val h = 1f - x
            hermite((u - x) / h, y, 1f, h * m1, h * m2)
        }
        return if (out > 0f) (if (out < 1f) out else 1f) else 0f
    }

    fun withControl(newX: Float, newY: Float): PressureCurve = of(newX, newY, minP, maxP)

    fun withBounds(newMin: Float, newMax: Float): PressureCurve = of(x, y, newMin, newMax)

    override fun equals(other: Any?): Boolean =
        other is PressureCurve && x == other.x && y == other.y && minP == other.minP && maxP == other.maxP

    override fun hashCode(): Int {
        var h = x.hashCode()
        h = 31 * h + y.hashCode()
        h = 31 * h + minP.hashCode()
        h = 31 * h + maxP.hashCode()
        return h
    }

    override fun toString(): String = "PressureCurve(x=$x, y=$y, min=$minP, max=$maxP)"

    companion object {
        const val CONTROL_MIN = 0.02f
        const val CONTROL_MAX = 0.98f
        const val MIN_BOUND_MAX = 0.4f
        const val MAX_BOUND_MIN = 0.6f

        val LINEAR: PressureCurve = PressureCurve(0.5f, 0.5f, 0f, 1f)
        val SOFT: PressureCurve = PressureCurve(0.5f, 0.68f, 0f, 1f)
        val FIRM: PressureCurve = PressureCurve(0.5f, 0.32f, 0f, 1f)

        /** Construit une courbe en ramenant chaque paramètre dans sa plage valide (valeur non finie : défaut). */
        fun of(x: Float, y: Float, minP: Float = 0f, maxP: Float = 1f): PressureCurve {
            val cx = if (x.isFinite()) x.coerceIn(CONTROL_MIN, CONTROL_MAX) else 0.5f
            val cy = if (y.isFinite()) y.coerceIn(CONTROL_MIN, CONTROL_MAX) else 0.5f
            val lo = if (minP.isFinite()) minP.coerceIn(0f, MIN_BOUND_MAX) else 0f
            val hi = if (maxP.isFinite()) maxP.coerceIn(MAX_BOUND_MIN, 1f) else 1f
            return PressureCurve(cx, cy, lo, hi)
        }

        private fun hermite(t: Float, p0: Float, p1: Float, tan0: Float, tan1: Float): Float {
            val t2 = t * t
            val t3 = t2 * t
            return (2f * t3 - 3f * t2 + 1f) * p0 +
                (t3 - 2f * t2 + t) * tan0 +
                (-2f * t3 + 3f * t2) * p1 +
                (t3 - t2) * tan1
        }
    }
}
