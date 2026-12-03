package fr.pilmil.esquisse.canvas

import org.junit.Assert.assertEquals
import org.junit.Test

class TipCountersTest {
    @Test
    fun positionEnDixiemesDePixel() {
        assertEquals(1234L, TipCounters.position(123.4f))
        assertEquals(0L, TipCounters.position(0f))
    }
}
