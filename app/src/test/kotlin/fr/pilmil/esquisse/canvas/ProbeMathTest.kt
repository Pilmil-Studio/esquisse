package fr.pilmil.esquisse.canvas

import org.junit.Assert.assertEquals
import org.junit.Test

class ProbeMathTest {
    @Test
    fun codeOutil() {
        assertEquals(1L, ProbeMath.toolCode(1))
        assertEquals(2L, ProbeMath.toolCode(2))
        assertEquals(3L, ProbeMath.toolCode(3))
        assertEquals(4L, ProbeMath.toolCode(4))
        assertEquals(0L, ProbeMath.toolCode(0))
        assertEquals(0L, ProbeMath.toolCode(99))
    }

    @Test
    fun hzArrondi() {
        assertEquals(60L, ProbeMath.roundHz(59.94f))
        assertEquals(120L, ProbeMath.roundHz(120.0f))
        assertEquals(90L, ProbeMath.roundHz(90.2f))
    }

    @Test
    fun ageEnMicrosecondes() {
        assertEquals(2500L, ProbeMath.ageUs(10_002_500_000L, 10_000_000_000L))
        assertEquals(0L, ProbeMath.ageUs(1_000L, 5_000_000L))
    }

    @Test
    fun changementDeFrequenceSignaleUneSeuleFois() {
        val t = RefreshRateTracker()
        assertEquals(120L, t.changed(120f))
        assertEquals(-1L, t.changed(119.99f))
        assertEquals(60L, t.changed(60f))
        t.reset()
        assertEquals(60L, t.changed(60f))
    }

    @Test
    fun gesteSansImage() {
        val g = GestureFrameTracker()
        g.down()
        assertEquals(1L, g.end())
        g.down()
        g.frame()
        assertEquals(1L, g.end())
        g.down()
        assertEquals(2L, g.end())
        assertEquals(2L, g.end())
    }
}
