package fr.pilmil.esquisse.color

import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertTrue

class PaletteLegibilityTest {
    @Test
    fun deduplicatesLowContrastBoundariesAndSkipsTransparency() {
        val palette = intArrayOf(0, 0xFF808080.toInt(), 0xFF858585.toInt(), 0xFF000000.toInt())
        val result = PaletteLegibility.lowContrastBoundaries(
            byteArrayOf(1, 2, 0, 2, 1, 3), 3, palette, 2.0,
        )
        assertEquals(1, result.size)
        assertEquals(1, result.single().first)
        assertEquals(2, result.single().second)
        assertTrue(result.single().contrast in 1.0..1.2)
    }

    @Test
    fun rowEndsDoNotCreateArtificialBoundaries() {
        val palette = intArrayOf(0, 0xFF808080.toInt(), 0xFF858585.toInt())
        assertTrue(PaletteLegibility.lowContrastBoundaries(byteArrayOf(0, 1, 2, 0), 2, palette, 2.0).isEmpty())
    }
}
