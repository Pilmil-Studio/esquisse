package fr.pilmil.esquisse.canvas

import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

class TipCountersTest {
    @Test
    fun positionEnDixiemesDePixel() {
        assertEquals(1234L, TipCounters.position(123.4f))
        assertEquals(0L, TipCounters.position(0f))
    }

    @Test
    fun tempsEnMicrosecondesModulo2Puissance31() {
        assertEquals(1_500_000L, TipCounters.time(1500.0))
        val grand = TipCounters.time(5_000_000_000.0 / 1000.0 * 1000.0)
        assertTrue(grand in 0L..0x7FFFFFFFL)
        assertEquals((3_000_000_000L) and 0x7FFFFFFFL, TipCounters.time(3_000_000.0))
    }
}
