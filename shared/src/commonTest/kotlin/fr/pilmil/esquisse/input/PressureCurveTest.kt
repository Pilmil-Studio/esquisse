package fr.pilmil.esquisse.input

import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertFalse
import kotlin.test.assertTrue

class PressureCurveTest {
    @Test
    fun linearCurveIsExactIdentity() {
        assertTrue(PressureCurve.LINEAR.isLinear)
        assertEquals(0f, PressureCurve.LINEAR.apply(-0.5f))
        assertEquals(0f, PressureCurve.LINEAR.apply(Float.NaN))
        assertEquals(0.25f, PressureCurve.LINEAR.apply(0.25f))
        assertEquals(0.75f, PressureCurve.LINEAR.apply(0.75f))
        assertEquals(1f, PressureCurve.LINEAR.apply(1.5f))
    }

    @Test
    fun softAndFirmCurvesShiftMidtones() {
        assertFalse(PressureCurve.SOFT.isLinear)
        assertFalse(PressureCurve.FIRM.isLinear)
        assertTrue(PressureCurve.SOFT.apply(0.5f) > 0.5f)
        assertTrue(PressureCurve.FIRM.apply(0.5f) < 0.5f)
    }

    @Test
    fun boundedCustomCurveIsMonotonicAndClamped() {
        val curve = PressureCurve.of(0.3f, 0.8f, minP = 0.1f, maxP = 0.9f)
        assertEquals(0f, curve.apply(0.05f))
        assertEquals(1f, curve.apply(0.95f))
        var prev = 0f
        for (i in 0..100) {
            val out = curve.apply(i / 100f)
            assertTrue(out >= prev - 1e-6f, "Non monotone à $i: $out < $prev")
            assertTrue(out in 0f..1f)
            prev = out
        }
    }
}
