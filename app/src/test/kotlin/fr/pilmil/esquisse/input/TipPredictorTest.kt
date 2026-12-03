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
        assertEquals(1, out.count)
        val px = out.floats[0]
        val py = out.floats[1]
        val radialError = kotlin.math.abs(kotlin.math.hypot(px - cx, py - cy) - r)
        assertTrue("Erreur radiale trop grande sur cercle : $radialError", radialError < 2.5f)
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
