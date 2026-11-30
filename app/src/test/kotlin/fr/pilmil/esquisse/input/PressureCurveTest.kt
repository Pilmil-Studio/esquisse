package fr.pilmil.esquisse.input

import fr.pilmil.esquisse.prefs.UserPrefsData
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotEquals
import org.junit.Assert.assertTrue
import org.junit.Test

class PressureCurveTest {

    private val samples = 1001

    private fun assertMonotone(curve: PressureCurve) {
        var previous = curve.apply(0f)
        for (i in 1 until samples) {
            val v = curve.apply(i / (samples - 1).toFloat())
            assertTrue("$curve : recul à i=$i ($previous -> $v)", v >= previous - 1e-6f)
            previous = v
        }
    }

    @Test
    fun linearCurveIsExactIdentity() {
        assertTrue(PressureCurve.LINEAR.isLinear)
        for (i in 0 until samples) {
            val p = i / (samples - 1).toFloat()
            assertEquals(p, PressureCurve.LINEAR.apply(p), 0f)
        }
    }

    @Test
    fun defaultPreferenceIsLinear() {
        assertEquals(PressureCurve.LINEAR, UserPrefsData().pressureCurve)
    }

    @Test
    fun endpointsAreFixedForAnyControlPoint() {
        val controls = listOf(0.02f to 0.98f, 0.98f to 0.02f, 0.5f to 0.9f, 0.3f to 0.1f, 0.7f to 0.7f)
        for ((x, y) in controls) {
            val c = PressureCurve.of(x, y)
            assertEquals(0f, c.apply(0f), 1e-6f)
            assertEquals(1f, c.apply(1f), 1e-6f)
        }
    }

    @Test
    fun curvePassesThroughControlPoint() {
        for ((x, y) in listOf(0.5f to 0.68f, 0.25f to 0.6f, 0.8f to 0.3f)) {
            assertEquals(y, PressureCurve.of(x, y).apply(x), 1e-5f)
        }
    }

    @Test
    fun presetsHaveExpectedValues() {
        assertEquals(0.68f, PressureCurve.SOFT.apply(0.5f), 1e-5f)
        assertEquals(0.32f, PressureCurve.FIRM.apply(0.5f), 1e-5f)
        assertEquals(0.5f, PressureCurve.LINEAR.apply(0.5f), 0f)
        // Doux au-dessus de la diagonale, ferme en dessous, partout à l'intérieur de ]0, 1[.
        for (i in 1 until 20) {
            val p = i / 20f
            assertTrue(PressureCurve.SOFT.apply(p) > p)
            assertTrue(PressureCurve.FIRM.apply(p) < p)
        }
    }

    @Test
    fun allPresetsAndExtremeControlPointsAreMonotone() {
        assertMonotone(PressureCurve.SOFT)
        assertMonotone(PressureCurve.FIRM)
        assertMonotone(PressureCurve.LINEAR)
        val extremes = listOf(0.02f, 0.1f, 0.5f, 0.9f, 0.98f)
        for (x in extremes) for (y in extremes) {
            assertMonotone(PressureCurve.of(x, y))
            assertMonotone(PressureCurve.of(x, y, 0.3f, 0.7f))
        }
    }

    @Test
    fun outputStaysWithinUnitInterval() {
        for (c in listOf(PressureCurve.SOFT, PressureCurve.FIRM, PressureCurve.of(0.02f, 0.98f, 0.4f, 0.6f))) {
            for (i in -50..1050) {
                val v = c.apply(i / 1000f)
                assertTrue(v in 0f..1f)
            }
        }
    }

    @Test
    fun nonFiniteInputGivesZero() {
        assertEquals(0f, PressureCurve.SOFT.apply(Float.NaN), 0f)
        assertEquals(0f, PressureCurve.LINEAR.apply(Float.NaN), 0f)
        assertEquals(1f, PressureCurve.SOFT.apply(Float.POSITIVE_INFINITY), 1e-6f)
        assertEquals(0f, PressureCurve.SOFT.apply(Float.NEGATIVE_INFINITY), 0f)
    }

    @Test
    fun boundsClampThenRescale() {
        val c = PressureCurve.of(0.5f, 0.5f, minP = 0.2f, maxP = 0.8f)
        assertFalse(c.isLinear)
        assertEquals(0f, c.apply(0.1f), 1e-6f)
        assertEquals(0f, c.apply(0.2f), 1e-6f)
        assertEquals(1f, c.apply(0.8f), 1e-6f)
        assertEquals(1f, c.apply(0.95f), 1e-6f)
        // Milieu de [0,2 ; 0,8] -> point de contrôle (0,5 ; 0,5).
        assertEquals(0.5f, c.apply(0.5f), 1e-5f)
        assertMonotone(c)
    }

    @Test
    fun parametersAreClampedToValidRanges() {
        val c = PressureCurve.of(-1f, 5f, 0.9f, 0.1f)
        assertEquals(PressureCurve.CONTROL_MIN, c.x, 0f)
        assertEquals(PressureCurve.CONTROL_MAX, c.y, 0f)
        assertEquals(PressureCurve.MIN_BOUND_MAX, c.minP, 0f)
        assertEquals(PressureCurve.MAX_BOUND_MIN, c.maxP, 0f)
        assertEquals(PressureCurve.LINEAR, PressureCurve.of(Float.NaN, Float.NaN, Float.NaN, Float.NaN))
    }

    @Test
    fun equalityFollowsParameters() {
        assertEquals(PressureCurve.of(0.5f, 0.68f), PressureCurve.SOFT)
        assertEquals(PressureCurve.of(0.5f, 0.68f).hashCode(), PressureCurve.SOFT.hashCode())
        assertNotEquals(PressureCurve.SOFT, PressureCurve.FIRM)
        assertEquals(PressureCurve.SOFT.withControl(0.5f, 0.32f), PressureCurve.FIRM)
        assertEquals(PressureCurve.LINEAR, PressureCurve.SOFT.withControl(0.5f, 0.5f))
    }
}
