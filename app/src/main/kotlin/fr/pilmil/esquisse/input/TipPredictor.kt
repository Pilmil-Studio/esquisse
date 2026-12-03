package fr.pilmil.esquisse.input

import fr.pilmil.esquisse.engine.EsquisseConstants
import fr.pilmil.esquisse.engine.RawSampleBuffer
import kotlin.math.atan2
import kotlin.math.cos
import kotlin.math.hypot
import kotlin.math.min
import kotlin.math.sin

/**
 * Prédit la pointe du trait, pour l'affichage seulement (rien n'entre dans le dessin enregistré).
 *
 * À chaque image, [predict] donne les échantillons réels pas encore envoyés au moteur (retenus par le
 * rééchantillonneur), puis un point extrapolé à `frameMs + LEAD_MS`. La date visée avance avec les images, pas avec
 * les événements tactiles : la pointe reste régulière. La vitesse vient d'une droite ajustée (moindres carrés) sur
 * les [WINDOW_MS] dernières millisecondes, ce qui filtre le bruit du doigt.
 *
 * L'extrapolation est réduite à zéro quand elle risque de dépasser : geste lent, virage, freinage, doigt sans
 * nouvelle. Le gain baisse d'un coup et remonte progressivement ([GAIN_RISE] par image).
 *
 * Sans allocation après construction ; un seul thread (thread UI).
 */
class TipPredictor {

    private val floats = FloatArray(CAPACITY * STRIDE)
    private val times = DoubleArray(CAPACITY)
    private var count = 0
    private var next = 0
    private var gain = 0f

    fun reset() {
        count = 0
        next = 0
        gain = 0f
    }

    fun add(
        sx: Float,
        sy: Float,
        tMs: Double,
        pressure: Float,
        touchMajor: Float,
        tilt: Float,
        orientation: Float,
    ) {
        if (count > 0 && !(tMs > times[index(0)])) return
        val b = next * STRIDE
        floats[b] = sx
        floats[b + 1] = sy
        floats[b + 2] = pressure
        floats[b + 3] = touchMajor
        floats[b + 4] = tilt
        floats[b + 5] = orientation
        times[next] = tMs
        next = (next + 1) % CAPACITY
        if (count < CAPACITY) count++
    }

    fun add(src: RawSampleBuffer) {
        for (i in 0 until src.count) {
            val b = i * STRIDE
            add(
                src.floats[b], src.floats[b + 1], src.timestamps[i],
                src.floats[b + 2], src.floats[b + 3], src.floats[b + 4], src.floats[b + 5],
            )
        }
    }

    /**
     * Remplit [out] (vidé d'abord) pour l'image de date [frameMs]. [sentMs] : date du dernier échantillon déjà envoyé
     * au moteur. [out] reste vide s'il n'y a rien à ajouter.
     */
    fun predict(frameMs: Double, sentMs: Double, out: RawSampleBuffer) {
        out.clear()
        if (count == 0) return
        for (back in count - 1 downTo 0) {
            val i = index(back)
            if (times[i] > sentMs) copy(i, floats[i * STRIDE], floats[i * STRIDE + 1], times[i], out)
        }

        val last = index(0)
        val newestT = times[last]
        var n = 0
        var sumT = 0.0
        var sumX = 0.0
        var sumY = 0.0
        while (n < count && newestT - times[index(n)] <= WINDOW_MS) {
            val i = index(n)
            sumT += times[i] - newestT
            sumX += floats[i * STRIDE]
            sumY += floats[i * STRIDE + 1]
            n++
        }
        if (n < MIN_SAMPLES || newestT - times[index(n - 1)] < MIN_SPAN_MS) {
            gain = 0f
            return
        }
        val meanT = sumT / n
        var stt = 0.0
        var stx = 0.0
        var sty = 0.0
        for (back in 0 until n) {
            val i = index(back)
            val dt = times[i] - newestT - meanT
            stt += dt * dt
            stx += dt * (floats[i * STRIDE] - sumX / n)
            sty += dt * (floats[i * STRIDE + 1] - sumY / n)
        }
        val vx = (stx / stt).toFloat()
        val vy = (sty / stt).toFloat()
        val speed = hypot(vx, vy)

        // Vitesse récente (environ RECENT_MS) : elle trahit un virage ou un freinage avant la droite ajustée.
        var back = 1
        while (back < n - 1 && newestT - times[index(back)] < RECENT_MS) back++
        val old = index(back)
        val recentDt = (newestT - times[old]).toFloat()
        val rx = (floats[last * STRIDE] - floats[old * STRIDE]) / recentDt
        val ry = (floats[last * STRIDE + 1] - floats[old * STRIDE + 1]) / recentDt
        val recent = hypot(rx, ry)

        var target = 0f
        var dirX = if (speed > 1e-6f) vx / speed else 0f
        var dirY = if (speed > 1e-6f) vy / speed else 0f
        if (speed > SLOW_SPEED && recent > 0f) {
            val moving = ((speed - SLOW_SPEED) / (FULL_SPEED - SLOW_SPEED)).coerceIn(0f, 1f)
            val dot = vx * rx + vy * ry
            val cosAngle = dot / (speed * recent)
            val straight = ((cosAngle - MIN_COS) / (1f - MIN_COS)).coerceIn(0f, 1f)
            val steady = min(1f, recent / speed)
            val age = (frameMs - newestT).toFloat()
            val fresh = ((STALE_END_MS - age) / (STALE_END_MS - STALE_START_MS)).coerceIn(0f, 1f)
            target = moving * straight * steady * steady * fresh

            // Extrapolation curviligne amortie : en courbe douce, on part de la tangente récente
            // et on applique la demi-rotation angulaire sur l'horizon pour suivre l'arc sans tangenter.
            if (cosAngle >= MIN_COS) {
                val cross = vx * ry - vy * rx
                val dTheta = atan2(cross.toDouble(), dot.toDouble()).toFloat()
                val dtAngle = (-0.5f * recentDt - meanT.toFloat()).coerceAtLeast(4f)
                val omega = (dTheta / dtAngle).coerceIn(-MAX_OMEGA, MAX_OMEGA)
                val horizonEst = (frameMs + LEAD_MS - newestT).coerceIn(0.0, MAX_HORIZON_MS).toFloat()
                val rot = omega * (0.5f * recentDt + 0.5f * horizonEst)
                val rxN = rx / recent
                val ryN = ry / recent
                val c = cos(rot)
                val s = sin(rot)
                dirX = rxN * c - ryN * s
                dirY = rxN * s + ryN * c
            }
        }
        gain = min(target, gain + GAIN_RISE)

        val horizon = (frameMs + LEAD_MS - newestT).coerceIn(0.0, MAX_HORIZON_MS)
        val dist = speed * gain * horizon.toFloat()
        var dx = dirX * dist
        var dy = dirY * dist
        val length = hypot(dx, dy)
        if (length < MIN_STEP_PX) return
        if (length > MAX_STEP_PX) {
            dx *= MAX_STEP_PX / length
            dy *= MAX_STEP_PX / length
        }
        copy(last, floats[last * STRIDE] + dx, floats[last * STRIDE + 1] + dy, newestT + horizon, out)
    }

    /** Case du [back]-ième échantillon en partant du plus récent (0). */
    private fun index(back: Int): Int = (next - 1 - back + 2 * CAPACITY) % CAPACITY

    private fun copy(i: Int, x: Float, y: Float, t: Double, out: RawSampleBuffer) {
        val b = i * STRIDE
        out.add(x, y, t, floats[b + 2], floats[b + 3], floats[b + 4], floats[b + 5])
    }

    companion object {
        /** Avance visée au-delà de la date de l'image : principal réglage entre traîne et dépassement. */
        const val LEAD_MS = 12.0
        const val MAX_HORIZON_MS = 32.0
        const val MAX_STEP_PX = 96f
        private const val MIN_STEP_PX = 0.5f
        private const val WINDOW_MS = 45.0
        private const val RECENT_MS = 16.0
        private const val MIN_SPAN_MS = 12.0
        private const val MIN_SAMPLES = 3
        private const val SLOW_SPEED = 0.08f // px/ms
        private const val FULL_SPEED = 0.4f
        private const val MIN_COS = 0.8f
        private const val MAX_OMEGA = 0.02f // rad/ms
        private const val STALE_START_MS = 24f
        private const val STALE_END_MS = 48f
        private const val GAIN_RISE = 0.25f
        private const val CAPACITY = 24
        private const val STRIDE = EsquisseConstants.SAMPLE_FLOAT_STRIDE
    }
}
