package fr.pilmil.esquisse.input

import fr.pilmil.esquisse.engine.EsquisseConstants
import fr.pilmil.esquisse.engine.RawSampleBuffer
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

class TipPredictorTest {

    private val out = RawSampleBuffer(32)

    private fun TipPredictor.point(x: Float, y: Float, t: Double) = add(x, y, t, 0.5f, -1f, 0f, 0f)

    private fun lastX() = out.floats[(out.count - 1) * EsquisseConstants.SAMPLE_FLOAT_STRIDE]

    /** Doigt à 1 px/ms, échantillonné à 125 Hz ; images toutes les 8 ms, 8 ms après le dernier point. */
    private fun straight(p: TipPredictor, samples: Int): Double {
        var t = 0.0
        for (i in 0 until samples) {
            t = i * 8.0
            p.point(t.toFloat(), 100f, t)
            p.predict(t + 8.0, t, out)
        }
        return t
    }

    @Test
    fun straightLineReachesLeadTime() {
        val p = TipPredictor()
        val t = straight(p, 12)
        assertEquals(1, out.count)
        assertEquals((t + 8.0 + TipPredictor.LEAD_MS).toFloat(), lastX(), 0.01f)
    }

    @Test
    fun unsentRealSamplesComeFirst() {
        val p = TipPredictor()
        val t = straight(p, 12)
        p.predict(t + 8.0, t - 12.0, out)
        assertEquals(3, out.count)
        assertEquals((t - 8.0).toFloat(), out.floats[0], 0.01f)
        assertTrue(out.timestamps[1] > out.timestamps[0] && out.timestamps[2] > out.timestamps[1])
    }

    @Test
    fun slowGestureIsNotExtrapolated() {
        val p = TipPredictor()
        for (i in 0 until 12) {
            p.point(i * 0.2f, 0f, i * 8.0)
            p.predict(i * 8.0 + 8.0, i * 8.0, out)
        }
        assertEquals(0, out.count)
    }

    @Test
    fun stoppedFingerIsNotExtrapolated() {
        val p = TipPredictor()
        val t = straight(p, 12)
        p.predict(t + 60.0, t, out)
        assertEquals(0, out.count)
    }

    @Test
    fun sharpTurnDoesNotOvershoot() {
        val p = TipPredictor()
        val t = straight(p, 12)
        p.point(t.toFloat(), 108f, t + 8.0)
        p.point(t.toFloat(), 116f, t + 16.0)
        p.predict(t + 24.0, t + 16.0, out)
        assertEquals(0, out.count)
    }

    @Test
    fun gainComesBackProgressively() {
        val p = TipPredictor()
        p.point(0f, 0f, 0.0)
        p.point(8f, 0f, 8.0)
        p.point(16f, 0f, 16.0)
        p.predict(24.0, 16.0, out)
        assertEquals(16f + 0.25f * (8f + TipPredictor.LEAD_MS.toFloat()), lastX(), 0.01f)
    }

    @Test
    fun curvedArcPredictionFollowsCircle() {
        val p = TipPredictor()
        val r = 150f
        val cx = 300f
        val cy = 300f
        val omega = 1.0f / r // ~1 px/ms
        var t = 0.0
        for (i in 0 until 15) {
            t = i * 8.0
            val a = omega * t.toFloat()
            p.point(cx + r * kotlin.math.cos(a), cy + r * kotlin.math.sin(a), t)
            p.predict(t + 8.0, t, out)
        }
        assertTrue("Prédiction courbe multi-points attendue, reçu ${out.count}", out.count in 2..3)
        for (i in 0 until out.count) {
            val b = i * EsquisseConstants.SAMPLE_FLOAT_STRIDE
            val px = out.floats[b]
            val py = out.floats[b + 1]
            val radialError = kotlin.math.abs(kotlin.math.hypot(px - cx, py - cy) - r)
            assertTrue("Erreur radiale trop grande sur cercle (pt $i) : $radialError", radialError < 2.5f)
        }
    }

    @Test
    fun gainRampMatchesAcrossRefreshRates() {
        val p60 = TipPredictor(dpPerPx = 1.5f)
        val p120 = TipPredictor(dpPerPx = 1.5f)
        val p144 = TipPredictor(dpPerPx = 1.5f)
        val out60 = RawSampleBuffer(32)
        val out120 = RawSampleBuffer(32)
        val out144 = RawSampleBuffer(32)

        // Flux tactile réaliste à 125 Hz : age = 8 ms aux deux instants de mesure (24 ms et 40 ms).
        for (p in listOf(p60, p120, p144)) {
            p.point(0f, 0f, 0.0)
            p.point(8f, 0f, 8.0)
            p.point(16f, 0f, 16.0)
        }
        fun horizonFor(periodMs: Double, frameMs: Double, newestT: Double): Float {
            val safePeriod = periodMs.coerceIn(4.0, 33.4)
            val lead = (safePeriod * 0.24).coerceIn(1.5, TipPredictor.LEAD_MS)
            val staleStart = kotlin.math.max(10.5, 8.0 * 1.15 + 4.5)
            val maxH = kotlin.math.min(TipPredictor.MAX_HORIZON_MS, kotlin.math.min(staleStart + lead, safePeriod * 1.45))
            val age = kotlin.math.max(0.0, frameMs - newestT)
            return (kotlin.math.min(age, staleStart) + lead).coerceIn(0.0, maxH).toFloat()
        }
        fun impliedGain(buf: RawSampleBuffer, periodMs: Double, frameMs: Double, newestT: Double): Float {
            assertTrue("Prédiction vide à t=$frameMs (période=$periodMs)", buf.count > 0)
            val leadPx = buf.floats[(buf.count - 1) * EsquisseConstants.SAMPLE_FLOAT_STRIDE] - newestT.toFloat()
            return leadPx / horizonFor(periodMs, frameMs, newestT)
        }

        val per60 = 1000.0 / 60.0
        val per120 = 1000.0 / 120.0
        val per144 = 1000.0 / 144.0

        p60.predict(24.0, 16.0, out60, per60)
        val g60Start = impliedGain(out60, per60, 24.0, 16.0)
        p120.predict(24.0, 16.0, out120, per120)
        val g120Start = impliedGain(out120, per120, 24.0, 16.0)
        p144.predict(24.0, 16.0, out144, per144)
        val g144Start = impliedGain(out144, per144, 24.0, 16.0)

        for (p in listOf(p60, p120, p144)) p.point(24f, 0f, 24.0)
        p120.predict(32.0, 24.0, out120, per120)
        p144.predict(30.94, 24.0, out144, per144)

        for (p in listOf(p60, p120, p144)) p.point(32f, 0f, 32.0)
        p144.predict(37.88, 32.0, out144, per144)

        p60.predict(40.0, 32.0, out60, per60)
        val g60End = impliedGain(out60, per60, 40.0, 32.0)
        p120.predict(40.0, 32.0, out120, per120)
        val g120End = impliedGain(out120, per120, 40.0, 32.0)
        p144.predict(40.0, 32.0, out144, per144)
        val g144End = impliedGain(out144, per144, 40.0, 32.0)

        // Même pente temporelle de rampe (16 ms / 64 ms = 0,25) sur les trois fréquences.
        assertEquals(0.25f, g60End - g60Start, 0.01f)
        assertEquals(0.25f, g120End - g120Start, 0.01f)
        assertEquals(0.25f, g144End - g144Start, 0.01f)
    }

    @Test
    fun backwardClockAndRepeatedCallsDoNotDoubleRamp() {
        val p = TipPredictor()
        p.point(0f, 0f, 0.0)
        p.point(8f, 0f, 8.0)
        p.point(16f, 0f, 16.0)
        p.predict(24.0, 16.0, out)
        val firstX = lastX()
        p.predict(24.0, 16.0, out)
        assertEquals(firstX, lastX(), 0.001f)
        p.predict(20.0, 16.0, out)
        assertEquals(firstX, lastX(), 0.001f)
    }

    @Test
    fun densityInvariantThresholds() {
        val p1 = TipPredictor(dpPerPx = 1f)
        val p3 = TipPredictor(dpPerPx = 3f)
        val o1 = RawSampleBuffer(32)
        val o3 = RawSampleBuffer(32)
        for (i in 0 until 12) {
            val t = i * 8.0
            val xDp = (t * 0.5).toFloat()
            p1.add(xDp * 1f, 0f, t, 0.5f, -1f, 0f, 0f)
            p3.add(xDp * 3f, 0f, t, 0.5f, -1f, 0f, 0f)
            p1.predict(t + 8.0, t, o1)
            p3.predict(t + 8.0, t, o3)
        }
        val x1Dp = o1.floats[(o1.count - 1) * EsquisseConstants.SAMPLE_FLOAT_STRIDE] / 1f
        val x3Dp = o3.floats[(o3.count - 1) * EsquisseConstants.SAMPLE_FLOAT_STRIDE] / 3f
        assertEquals(x1Dp, x3Dp, 0.05f)
    }

    @Test
    fun denoisedAnchorReducesPerpendicularNoise() {
        val p = TipPredictor(dpPerPx = 1.5f)
        var maxErr = 0f
        for (i in 0 until 16) {
            val t = i * 8.0
            val jitter = if (i % 2 == 0) 1.0f else -1.0f
            p.point(t.toFloat(), 100f + jitter, t)
            p.predict(t + 8.0, t, out)
        }
        for (i in 0 until out.count) {
            val y = out.floats[i * EsquisseConstants.SAMPLE_FLOAT_STRIDE + 1]
            maxErr = kotlin.math.max(maxErr, kotlin.math.abs(y - 100f))
        }
        assertTrue("Ancre débruitée devrait atténuer ±1 px : maxErr=$maxErr", maxErr < 0.7f)
    }

    @Test
    fun legacyModeMatchesSinglePointPrediction() {
        val p = TipPredictor(dpPerPx = 1.5f, legacyMode = true)
        val t = straight(p, 12)
        assertEquals(1, out.count)
        assertEquals((t + 8.0 + TipPredictor.LEGACY_LEAD_MS).toFloat(), lastX(), 0.01f)
    }

    @Test
    fun pauseResetsRampClock() {
        val p = TipPredictor(dpPerPx = 1.5f)
        // Trait établi : lastPredictMs est renseigné et gain est monté.
        val t = straight(p, 10)
        val tPause = t + 120.0
        p.point(100f, 100f, tPause)
        p.point(108f, 100f, tPause + 8.0)
        // Sortie anticipée (n < 3 dans la fenêtre) : doit remettre lastPredictMs à NaN.
        p.predict(tPause + 16.0, tPause + 8.0, out)
        assertEquals(0, out.count)
        p.point(116f, 100f, tPause + 16.0)
        p.predict(tPause + 24.0, tPause + 16.0, out)
        assertEquals(116f + 0.25f * (8f + TipPredictor.LEAD_MS.toFloat()), lastX(), 0.01f)
    }

    @Test
    fun abruptStopRetractsSmoothlyAndStops() {
        val p = TipPredictor(dpPerPx = 1.5f)
        val period = 1000.0 / 60.0
        var lastT = 0.0
        var prevTip = 0f
        var maxRetreat = 0f
        for (i in 0 until 10) {
            lastT = i * 8.0
            p.point((lastT * 1.5).toFloat(), 100f, lastT)
            p.predict(lastT + 8.0, lastT, out, period)
            if (out.count > 0) prevTip = lastX()
        }
        val finalRawX = (lastT * 1.5).toFloat()
        for (dt in listOf(16.0, 24.0, 32.0, 40.0)) {
            p.predict(lastT + dt, lastT, out, period)
            val tip = if (out.count > 0) lastX() else finalRawX
            if (tip < prevTip) maxRetreat = kotlin.math.max(maxRetreat, prevTip - tip)
            prevTip = tip
        }
        assertTrue("Recul trop brutal à l'arrêt net : $maxRetreat px", maxRetreat < 15f)
        assertEquals(0, out.count)
    }

    @Test
    fun goldenParityVectorsMatchCppPort() {
        fun assertPt(expectedCount: Int, x: Float = 0f, y: Float = 0f, tMs: Double = 0.0, idx: Int = out.count - 1) {
            assertEquals(expectedCount, out.count)
            if (expectedCount > 0) {
                val b = idx * EsquisseConstants.SAMPLE_FLOAT_STRIDE
                assertEquals(x, out.floats[b], 1e-3f)
                assertEquals(y, out.floats[b + 1], 1e-3f)
                assertEquals(tMs, out.timestamps[idx], 1e-3)
            }
        }
        fun verifyRate(hz: Double, exp: Map<String, List<Triple<Float, Float, Double>>>) {
            val period = 1000.0 / hz
            val pred = TipPredictor(dpPerPx = 1.5f)
            for (i in 0 until 6) {
                val t = i * 8.0
                pred.point(t.toFloat(), 100f, t)
                pred.predict(t + 8.0, t, out, period)
                val key = when (i) {
                    2 -> "start_2"
                    5 -> "straight_5"
                    else -> null
                }
                if (key != null) {
                    val v = exp.getValue(key)
                    assertEquals(v.size, out.count)
                    v.forEachIndexed { idx, (ex, ey, et) -> assertPt(v.size, ex, ey, et, idx) }
                }
            }
            val r = 150f
            val cx = 40f
            val cy = 250f
            for (i in 1..12) {
                val t = 40.0 + i * 8.0
                val a = (-1.57079632679 + (i * 8.0) / r).toFloat()
                pred.point(cx + r * kotlin.math.cos(a), cy + r * kotlin.math.sin(a), t)
                pred.predict(t + 8.0, t, out, period)
                if (i == 12) {
                    val v = exp.getValue("curve_12")
                    assertEquals(v.size, out.count)
                    v.forEachIndexed { idx, (ex, ey, et) -> assertPt(v.size, ex, ey, et, idx) }
                }
            }
            pred.reset()
            var x = 0f
            var t = 0.0
            for (i in 0 until 10) {
                x += 12f
                t = i * 8.0
                pred.point(x, 100f, t)
                pred.predict(t + 8.0, t, out, period)
            }
            val brakeV = floatArrayOf(1.1f, 0.7f, 0.3f, 0.05f)
            for (i in brakeV.indices) {
                x += brakeV[i] * 8f
                t += 8.0
                pred.point(x, 100f, t)
                pred.predict(t + 8.0, t, out, period)
                val key = when (i) {
                    1 -> "brake_1"
                    3 -> "brake_3"
                    else -> null
                }
                if (key != null) {
                    val v = exp.getValue(key)
                    assertEquals(v.size, out.count)
                    v.forEachIndexed { idx, (ex, ey, et) -> assertPt(v.size, ex, ey, et, idx) }
                }
            }
            pred.reset()
            var kx = 0.0
            var kt = 0.0
            var kv = 1.5
            for (i in 0 until 10) {
                kx += kv * 8.0
                kt = i * 8.0
                pred.point(kx.toFloat(), 100f, kt)
                pred.predict(kt + 8.0, kt, out, period)
            }
            for (i in 0 until 3) {
                kv *= 0.82
                kx += kv * 8.0
                kt += 8.0
                pred.point(kx.toFloat(), 100f, kt)
                pred.predict(kt + 8.0, kt, out, period)
                val v = exp.getValue("kin_brake_${i + 1}")
                assertEquals(v.size, out.count)
                v.forEachIndexed { idx, (ex, ey, et) -> assertPt(v.size, ex, ey, et, idx) }
            }
            pred.reset()
            for (i in 0 until 10) {
                val ti = i * 8.0
                pred.point((ti * 1.5).toFloat(), 100f, ti)
                pred.predict(ti + 8.0, ti, out, period)
                if (i == 9) {
                    val v = exp.getValue("fast_9")
                    assertEquals(v.size, out.count)
                    v.forEachIndexed { idx, (ex, ey, et) -> assertPt(v.size, ex, ey, et, idx) }
                }
            }
            for ((dt, key) in listOf(16.0 to "abrupt_16", 24.0 to "abrupt_24", 32.0 to "abrupt_32", 56.0 to "abrupt_56")) {
                pred.predict(72.0 + dt, 72.0, out, period)
                val v = exp.getValue(key)
                assertEquals(v.size, out.count)
                v.forEachIndexed { idx, (ex, ey, et) -> assertPt(v.size, ex, ey, et, idx) }
            }
        }

        verifyRate(
            60.0,
            mapOf(
                "start_2" to listOf(Triple(19.0f, 100.0f, 28.0)),
                "straight_5" to listOf(Triple(47.5f, 100.0f, 52.0)),
                "curve_12" to listOf(
                    Triple(134.54102f, 132.95807f, 142.0),
                    Triple(139.11894f, 136.81401f, 148.0),
                ),
                "brake_1" to listOf(Triple(142.09155f, 100.0f, 94.0)),
                "brake_3" to emptyList(),
                "kin_brake_1" to listOf(Triple(147.61792f, 100.0f, 92.0)),
                "kin_brake_2" to listOf(Triple(147.61792f, 100.0f, 100.0)),
                "kin_brake_3" to listOf(Triple(147.61792f, 100.0f, 108.0)),
                "fast_9" to listOf(Triple(126.0f, 100.0f, 84.0)),
                "abrupt_16" to listOf(Triple(131.93292f, 100.0f, 89.7)),
                "abrupt_24" to listOf(Triple(122.83007f, 100.0f, 89.7)),
                "abrupt_32" to listOf(Triple(114.67353f, 100.0f, 89.7)),
                "abrupt_56" to emptyList(),
            ),
        )
        verifyRate(
            120.0,
            mapOf(
                "start_2" to listOf(Triple(17.30208f, 100.0f, 26.0)),
                "straight_5" to listOf(Triple(45.05208f, 100.0f, 50.0)),
                "curve_12" to listOf(
                    Triple(133.76318f, 132.33336f, 141.0),
                    Triple(137.61015f, 135.50839f, 146.0),
                ),
                "brake_1" to listOf(Triple(141.72147f, 100.0f, 93.0)),
                "brake_3" to emptyList(),
                "kin_brake_1" to listOf(Triple(144.88792f, 100.0f, 90.0)),
                "kin_brake_2" to listOf(Triple(144.88792f, 100.0f, 98.0)),
                "kin_brake_3" to emptyList(),
                "fast_9" to listOf(Triple(123.0f, 100.0f, 82.0)),
                "abrupt_16" to listOf(Triple(123.51953f, 100.0f, 84.083)),
                "abrupt_24" to listOf(Triple(114.98379f, 100.0f, 84.083)),
                "abrupt_32" to emptyList(),
                "abrupt_56" to emptyList(),
            ),
        )
    }

    @Test
    fun brakingDoesNotPullTipBackwards() {
        val p = TipPredictor(dpPerPx = 1.5f)
        var x = 0f
        var t = 0.0
        var prevX = 0f
        for (i in 0 until 10) {
            x += 12f // 1.5 px/ms
            t += 8.0
            p.point(x, 100f, t)
            p.predict(t + 8.0, t, out)
            if (out.count > 0) {
                assertTrue("Recul en régime établi : ${lastX()} < $prevX", lastX() >= prevX - 0.01f)
                prevX = lastX()
            }
        }
        val speeds = listOf(1.2f, 0.9f, 0.6f, 0.4f, 0.25f, 0.15f, 0.10f, 0.08f)
        for (v in speeds) {
            x += v * 8f
            t += 8.0
            p.point(x, 100f, t)
            p.predict(t + 8.0, t, out)
            if (out.count > 0) {
                assertTrue("Recul au freinage (v=$v) : ${lastX()} < $prevX", lastX() >= prevX - 2.0f)
                prevX = lastX()
            } else {
                assertTrue("Recul à la disparition de la prédiction (v=$v) : $x < $prevX", x >= prevX - 6.0f)
                prevX = x
            }
        }
        // Une fois le doigt immobile (échantillon périmé), la prédiction s'éteint proprement.
        p.predict(t + 60.0, t, out)
        assertEquals(0, out.count)
    }

    @Test
    fun resetForgetsTheStroke() {
        val p = TipPredictor()
        straight(p, 12)
        p.reset()
        p.predict(200.0, 0.0, out)
        assertEquals(0, out.count)
    }
}
