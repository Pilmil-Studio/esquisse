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

        // Même geste initial (points à 0, 8, 16 ms), puis même durée écoulée (32 ms) à 60/120/144 Hz.
        for (p in listOf(p60, p120, p144)) {
            p.point(0f, 0f, 0.0)
            p.point(8f, 0f, 8.0)
            p.point(16f, 0f, 16.0)
        }
        p60.predict(24.0, 16.0, out60, 1000.0 / 60.0)
        p60.predict(40.0, 16.0, out60, 1000.0 / 60.0)

        p120.predict(24.0, 16.0, out120, 1000.0 / 120.0)
        p120.predict(32.0, 16.0, out120, 1000.0 / 120.0)
        p120.predict(40.0, 16.0, out120, 1000.0 / 120.0)

        p144.predict(24.0, 16.0, out144, 1000.0 / 144.0)
        p144.predict(30.94, 16.0, out144, 1000.0 / 144.0)
        p144.predict(37.88, 16.0, out144, 1000.0 / 144.0)
        p144.predict(40.0, 16.0, out144, 1000.0 / 144.0)

        fun lead(buf: RawSampleBuffer): Float = buf.floats[(buf.count - 1) * EsquisseConstants.SAMPLE_FLOAT_STRIDE] - 16f
        // À t=40 ms, le gain vaut 0,5 partout (32 ms / 64 ms) ; l'horizon diffère légèrement selon la période.
        assertEquals(0.5f * 32f, lead(out60), 0.1f)
        assertTrue(lead(out120) < lead(out60))
        assertTrue(lead(out144) <= lead(out120))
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
        assertEquals((t + 8.0 + TipPredictor.LEAD_MS).toFloat(), lastX(), 0.01f)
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
                assertTrue("Recul au freinage (v=$v) : ${lastX()} < $prevX", lastX() >= prevX - 0.05f)
                prevX = lastX()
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
