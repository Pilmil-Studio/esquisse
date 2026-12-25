package fr.pilmil.esquisse.input

import fr.pilmil.esquisse.engine.EsquisseConstants
import fr.pilmil.esquisse.engine.RawSampleBuffer
import kotlin.math.abs
import kotlin.math.atan2
import kotlin.math.cos
import kotlin.math.hypot
import kotlin.math.max
import kotlin.math.min
import kotlin.math.sin

/**
 * Prédit la pointe du trait, pour l'affichage seulement (rien n'entre dans le dessin enregistré).
 *
 * À chaque image, [predict] donne les échantillons réels pas encore envoyés au moteur (retenus par le
 * rééchantillonneur), puis 1 à 3 points extrapolés sur l'arc jusqu'à `frameMs + leadMs`. La vitesse vient
 * d'une droite ajustée (moindres carrés) sur les [WINDOW_MS] dernières millisecondes, ce qui filtre le bruit
 * du doigt.
 *
 * L'extrapolation est réduite à zéro quand elle risque de dépasser : geste lent, virage, freinage, doigt sans
 * nouvelle. Le gain baisse d'un coup et remonte en fonction du temps écoulé ([GAIN_RAMP_MS]), pour un ressenti
 * identique de 60 à 144 Hz et de 1 à 3 px/dp.
 *
 * Sans allocation après construction ; un seul thread (thread UI).
 */
class TipPredictor(
    private val dpPerPx: Float = DEFAULT_DP_PER_PX,
    private val legacyMode: Boolean = false,
) {

    private val floats = FloatArray(CAPACITY * STRIDE)
    private val times = DoubleArray(CAPACITY)
    private var count = 0
    private var next = 0
    private var gain = 0f
    private var smoothSpeed = 0f
    private var hasPrevTip = false
    private var prevTipX = 0f
    private var prevTipY = 0f
    private var lastPredictMs = Double.NaN

    fun reset() {
        count = 0
        next = 0
        gain = 0f
        smoothSpeed = 0f
        hasPrevTip = false
        prevTipX = 0f
        prevTipY = 0f
        lastPredictMs = Double.NaN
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
     * Remplit [out] (vidé d'abord) pour l'image de date [frameMs] et période [framePeriodMs].
     * [sentMs] : date du dernier échantillon déjà envoyé au moteur. [out] reste vide s'il n'y a rien à ajouter.
     */
    fun predict(
        frameMs: Double,
        sentMs: Double,
        out: RawSampleBuffer,
        framePeriodMs: Double = DEFAULT_FRAME_PERIOD_MS,
    ) {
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
        val spanMs = newestT - times[index(n - 1)]
        if (n < MIN_SAMPLES || spanMs < MIN_SPAN_MS) {
            gain = 0f
            smoothSpeed = 0f
            hasPrevTip = false
            lastPredictMs = Double.NaN
            return
        }
        val meanT = sumT / n
        val meanX = sumX / n
        val meanY = sumY / n
        var stt = 0.0
        var stx = 0.0
        var sty = 0.0
        for (back in 0 until n) {
            val i = index(back)
            val dt = times[i] - newestT - meanT
            stt += dt * dt
            stx += dt * (floats[i * STRIDE] - meanX)
            sty += dt * (floats[i * STRIDE + 1] - meanY)
        }
        if (stt <= 1e-9) {
            gain = 0f
            smoothSpeed = 0f
            hasPrevTip = false
            lastPredictMs = Double.NaN
            return
        }
        val vx = (stx / stt).toFloat()
        val vy = (sty / stt).toFloat()
        val speed = hypot(vx, vy)

        // Vitesse récente (environ RECENT_MS, ou LEGACY_RECENT_MS en mode legacy) : elle trahit un virage ou un freinage.
        val recentWindowMs = if (legacyMode) LEGACY_RECENT_MS else RECENT_MS
        var back = 1
        while (back < n - 1 && newestT - times[index(back)] < recentWindowMs) back++
        val old = index(back)
        val recentDt = (newestT - times[old]).toFloat()
        if (recentDt <= 1e-4f) {
            gain = 0f
            smoothSpeed = 0f
            hasPrevTip = false
            lastPredictMs = Double.NaN
            return
        }
        val lastX = floats[last * STRIDE]
        val lastY = floats[last * STRIDE + 1]
        val rx = (lastX - floats[old * STRIDE]) / recentDt
        val ry = (lastY - floats[old * STRIDE + 1]) / recentDt
        val recent = hypot(rx, ry)

        if (legacyMode) {
            predictLegacy(frameMs, newestT, last, lastX, lastY, vx, vy, speed, rx, ry, recent, recentDt, meanT, out)
            return
        }

        val scale = dpPerPx.coerceAtLeast(0.5f)
        val slowSpeed = SLOW_SPEED_DP_PER_MS * scale
        val fullSpeed = FULL_SPEED_DP_PER_MS * scale
        val maxStepPx = MAX_STEP_DP * scale
        val minStepPx = MIN_STEP_DP * scale
        val safePeriod = framePeriodMs.coerceIn(4.0, 33.4)
        val leadMs = (safePeriod * LEAD_FRAME_FRACTION).coerceIn(MIN_LEAD_MS, LEAD_MS)
        val sampleDt = (spanMs / max(1, n - 1)).coerceIn(3.5, 18.0)
        val staleStartMs = max(STALE_MIN_START_MS, sampleDt * STALE_SAMPLE_MULT + STALE_PAD_MS)
        val staleSpanMs = max(STALE_MIN_SPAN_MS, safePeriod * STALE_PERIOD_MULT)
        val staleEndMs = staleStartMs + staleSpanMs
        val maxHorizonMs = min(MAX_HORIZON_MS, min(staleStartMs + leadMs, safePeriod * MAX_HORIZON_PERIOD_MULT))

        val effectiveFrameMs = if (lastPredictMs.isNaN()) frameMs else max(frameMs, lastPredictMs)
        val dtPredictMs = if (lastPredictMs.isNaN()) {
            min(safePeriod, spanMs.coerceAtLeast(1.0))
        } else {
            (effectiveFrameMs - lastPredictMs).coerceIn(0.0, 100.0)
        }
        lastPredictMs = effectiveFrameMs

        val age = max(0.0, effectiveFrameMs - newestT)
        val effAge = min(age, staleStartMs)
        val horizon = (effAge + leadMs).coerceIn(0.0, maxHorizonMs)
        var target = 0f
        var straight = 0f
        var fresh = 0f
        var hasArc = false
        var omega = 0f
        var rxN = if (speed > 1e-6f) vx / speed else 0f
        var ryN = if (speed > 1e-6f) vy / speed else 0f

        if (speed > slowSpeed && recent > 0f) {
            val moving = ((speed - slowSpeed) / (fullSpeed - slowSpeed)).coerceIn(0f, 1f)
            val dot = vx * rx + vy * ry
            val cosAngle = dot / (speed * recent)
            straight = ((cosAngle - MIN_COS) / (STRAIGHT_FULL_COS - MIN_COS)).coerceIn(0f, 1f)
            val steady = ((recent / speed - BRAKE_CUTOFF_RATIO) / (STEADY_FULL_RATIO - BRAKE_CUTOFF_RATIO)).coerceIn(0f, 1f)
            fresh = ((staleEndMs - age) / (staleEndMs - staleStartMs)).toFloat().coerceIn(0f, 1f)
            target = moving * straight * steady * steady * fresh

            if (cosAngle >= MIN_COS) {
                val cross = vx * ry - vy * rx
                val dTheta = atan2(cross.toDouble(), dot.toDouble()).toFloat()
                val dtAngle = (-0.5f * recentDt - meanT.toFloat()).coerceAtLeast(4f)
                omega = (dTheta / dtAngle).coerceIn(-MAX_OMEGA, MAX_OMEGA)
                rxN = rx / recent
                ryN = ry / recent
                hasArc = true
            }
            if (smoothSpeed > 0f && straight >= 0.99f && abs(recent - speed) <= 0.15f * speed) {
                val emaAlpha = (dtPredictMs / (dtPredictMs + SPEED_EMA_TAU_MS)).toFloat().coerceIn(0f, 1f)
                smoothSpeed += (speed - smoothSpeed) * emaAlpha
            } else {
                smoothSpeed = speed
            }
        } else {
            smoothSpeed = 0f
        }

        val predSpeed = if (smoothSpeed > 0f) smoothSpeed else speed
        val effSpeed = if (recent > 0f) min(predSpeed, recent) else predSpeed
        val gainStep = (dtPredictMs / GAIN_RAMP_MS).toFloat()
        gain = if (target <= gain) target else min(target, gain + gainStep)

        if (speed <= 1e-6f || horizon <= 0.0) {
            hasPrevTip = false
            return
        }

        var rawDist = effSpeed * gain * horizon.toFloat()
        if (speed > slowSpeed && recent > 0f && recent < KINEMATIC_BRAKE_RATIO * speed && rawDist > 0f) {
            val dtAngleBrake = (-0.5f * recentDt - meanT.toFloat()).coerceAtLeast(4f)
            val aPar = (recent - speed) / dtAngleBrake
            val tStop = -recent / aPar
            val hEff = min(horizon.toFloat(), tStop)
            val kinDist = max(0f, recent * hEff + 0.5f * aPar * hEff * hEff) * gain
            rawDist = min(rawDist, kinDist)
        }

        // Ancre débruitée décomposée (tangentielle / normale) : gomme la gigue d'horodatage sans écraser les courbes.
        val ux = vx / speed
        val uy = vy / speed
        val fitX = (meanX - (ux * predSpeed) * meanT).toFloat()
        val fitY = (meanY - (uy * predSpeed) * meanT).toFloat()
        val errX = fitX - lastX
        val errY = fitY - lastY
        val errPar = errX * ux + errY * uy
        val errPerp = -errX * uy + errY * ux
        val wPar = straight * 0.92f
        val wPerp = (straight * straight * 0.85f) * (1f - (abs(errPerp) / (2.0f * scale)).coerceIn(0f, 1f))
        val anchorX = lastX + (ux * (errPar * wPar) - uy * (errPerp * wPerp))
        val anchorY = lastY + (uy * (errPar * wPar) + ux * (errPerp * wPerp))

        val baseAngle = if (hasArc) 0.5f * omega * recentDt else 0f
        val endHalfArc = if (hasArc) 0.5f * omega * horizon.toFloat() else 0f
        val endRot = baseAngle + endHalfArc
        val endC = cos(endRot)
        val endS = sin(endRot)
        val dirEndX = rxN * endC - ryN * endS
        val dirEndY = rxN * endS + ryN * endC

        var finalDist = min(rawDist, maxStepPx)
        // Résorption progressive du maintien au freinage et à l'arrêt : aucun blocage suivi d'un saut arrière.
        if (hasPrevTip && straight >= 0.85f && fresh > 0f && speed > slowSpeed && horizon > 0.0) {
            val prevAhead = (prevTipX - anchorX) * dirEndX + (prevTipY - anchorY) * dirEndY
            if (prevAhead > finalDist && prevAhead <= maxStepPx) {
                if (age <= staleStartMs && recent >= HOLD_MIN_RECENT_RATIO * speed &&
                    (prevAhead - finalDist) <= HOLD_MAX_EXCESS_DP * scale
                ) {
                    finalDist = prevAhead
                } else {
                    val dropRate = (RETRACT_FRACTION * (dtPredictMs / 16.67)).toFloat().coerceIn(0.12f, 0.50f)
                    val maxDrop = max(RETRACT_MIN_DROP_DP * scale, prevAhead * dropRate)
                    val retracted = max(finalDist, prevAhead - maxDrop)
                    val freshCap = max(rawDist, prevAhead * max(0.45f, fresh))
                    finalDist = min(retracted, freshCap)
                }
            }
        } else {
            hasPrevTip = false
        }
        if (finalDist < minStepPx || horizon <= 0.0) {
            hasPrevTip = false
            return
        }

        if (rawDist <= 1e-5f) {
            val tipX = anchorX + dirEndX * finalDist
            val tipY = anchorY + dirEndY * finalDist
            copy(last, tipX, tipY, newestT + max(1.0, horizon * 0.5), out)
            prevTipX = tipX
            prevTipY = tipY
            hasPrevTip = true
            return
        }

        val arcSweep = if (hasArc) abs(omega * horizon.toFloat()) else 0f
        val steps = when {
            arcSweep > 0.14f -> 3
            arcSweep > 0.05f -> 2
            else -> 1
        }
        for (k in 1..steps) {
            val u = k.toDouble() / steps.toDouble()
            val dtK = (horizon * u).toFloat()
            val halfArc = if (hasArc) 0.5f * omega * dtK else 0f
            val rot = baseAngle + halfArc
            val c = cos(rot)
            val s = sin(rot)
            val dirX = rxN * c - ryN * s
            val dirY = rxN * s + ryN * c
            val chordFactor = if (hasArc && abs(halfArc) > 1e-3f) sin(halfArc) / halfArc else 1f
            val distK = finalDist * u.toFloat() * chordFactor
            val tipX = anchorX + dirX * distK
            val tipY = anchorY + dirY * distK
            copy(last, tipX, tipY, newestT + horizon * u, out)
            if (k == steps) {
                prevTipX = tipX
                prevTipY = tipY
                hasPrevTip = true
            }
        }
    }

    @Suppress("LongParameterList")
    private fun predictLegacy(
        frameMs: Double,
        newestT: Double,
        last: Int,
        lastX: Float,
        lastY: Float,
        vx: Float,
        vy: Float,
        speed: Float,
        rx: Float,
        ry: Float,
        recent: Float,
        recentDt: Float,
        meanT: Double,
        out: RawSampleBuffer,
    ) {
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

            if (cosAngle >= MIN_COS) {
                val cross = vx * ry - vy * rx
                val dTheta = atan2(cross.toDouble(), dot.toDouble()).toFloat()
                val dtAngle = (-0.5f * recentDt - meanT.toFloat()).coerceAtLeast(4f)
                val omega = (dTheta / dtAngle).coerceIn(-MAX_OMEGA, MAX_OMEGA)
                val horizonEst = (frameMs + LEGACY_LEAD_MS - newestT).coerceIn(0.0, LEGACY_MAX_HORIZON_MS).toFloat()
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

        val horizon = (frameMs + LEGACY_LEAD_MS - newestT).coerceIn(0.0, LEGACY_MAX_HORIZON_MS)
        val dist = speed * gain * horizon.toFloat()
        var dx = dirX * dist
        var dy = dirY * dist
        val length = hypot(dx, dy)
        if (length < MIN_STEP_PX) return
        if (length > MAX_STEP_PX) {
            dx *= MAX_STEP_PX / length
            dy *= MAX_STEP_PX / length
        }
        copy(last, lastX + dx, lastY + dy, newestT + horizon, out)
    }

    /** Case du [back]-ième échantillon en partant du plus récent (0). */
    private fun index(back: Int): Int = (next - 1 - back + 2 * CAPACITY) % CAPACITY

    private fun copy(i: Int, x: Float, y: Float, t: Double, out: RawSampleBuffer) {
        val b = i * STRIDE
        out.add(x, y, t, floats[b + 2], floats[b + 3], floats[b + 4], floats[b + 5])
    }

    companion object {
        /** Avance visée au-delà de la date de l'image (réf. 60 Hz) : principal réglage entre traîne et dépassement. */
        const val LEAD_MS = 4.0
        const val LEGACY_LEAD_MS = 12.0
        const val MAX_HORIZON_MS = 18.5
        private const val LEGACY_MAX_HORIZON_MS = 32.0
        const val MAX_STEP_PX = 96f
        const val DEFAULT_DP_PER_PX = 1.5f
        const val DEFAULT_FRAME_PERIOD_MS = 1000.0 / 60.0
        const val GAIN_RAMP_MS = 64.0
        private const val SPEED_EMA_TAU_MS = 14.0
        private const val LEAD_FRAME_FRACTION = 0.24
        private const val MIN_LEAD_MS = 1.5
        private const val STALE_MIN_START_MS = 10.5
        private const val STALE_SAMPLE_MULT = 1.15
        private const val STALE_PAD_MS = 4.5
        private const val STALE_MIN_SPAN_MS = 16.0
        private const val STALE_PERIOD_MULT = 1.40
        private const val MAX_HORIZON_PERIOD_MULT = 1.45
        private const val KINEMATIC_BRAKE_RATIO = 0.88f
        private const val HOLD_MAX_EXCESS_DP = 3.5f
        private const val HOLD_MIN_RECENT_RATIO = 0.65f
        private const val RETRACT_MIN_DROP_DP = 1.2f
        private const val RETRACT_FRACTION = 0.45f
        private const val MAX_STEP_DP = 64f
        private const val MIN_STEP_DP = 0.5f / 1.5f
        private const val SLOW_SPEED_DP_PER_MS = 0.08f / 1.5f
        private const val FULL_SPEED_DP_PER_MS = 0.4f / 1.5f
        private const val MIN_STEP_PX = 0.5f
        private const val WINDOW_MS = 45.0
        private const val RECENT_MS = 12.0
        private const val LEGACY_RECENT_MS = 16.0
        private const val BRAKE_CUTOFF_RATIO = 0.70f
        private const val STEADY_FULL_RATIO = 0.92f
        private const val MIN_SPAN_MS = 12.0
        private const val MIN_SAMPLES = 3
        private const val SLOW_SPEED = 0.08f // px/ms (mode legacy)
        private const val FULL_SPEED = 0.4f
        private const val MIN_COS = 0.8f
        private const val STRAIGHT_FULL_COS = 0.94f
        private const val MAX_OMEGA = 0.02f // rad/ms
        private const val STALE_START_MS = 24f
        private const val STALE_END_MS = 48f
        private const val GAIN_RISE = 0.25f
        private const val CAPACITY = 24
        private const val STRIDE = EsquisseConstants.SAMPLE_FLOAT_STRIDE
    }
}
