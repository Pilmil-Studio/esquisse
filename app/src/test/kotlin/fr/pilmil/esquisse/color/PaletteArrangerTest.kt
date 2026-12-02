package fr.pilmil.esquisse.color

import org.junit.Assert.assertEquals
import org.junit.Test

class PaletteArrangerTest {
    private val red = 0xFFE53935.toInt()
    private val blue = 0xFF1E88E5.toInt()
    private val green = 0xFF43A047.toInt()
    private val grey = 0xFF808080.toInt()
    private val black = 0xFF101010.toInt()

    @Test
    fun sortsByHueWithGreysLast() {
        assertEquals(listOf(red, green, blue, black, grey), PaletteArranger.arrange(listOf(grey, blue, red, black, green), PaletteArrange.BY_HUE))
    }

    @Test
    fun sortsByLightnessRemovesDuplicatesAndReverses() {
        assertEquals(listOf(black, grey), PaletteArranger.arrange(listOf(grey, black), PaletteArrange.BY_LIGHTNESS))
        assertEquals(listOf(red, blue), PaletteArranger.arrange(listOf(red, blue, red), PaletteArrange.REMOVE_DUPLICATES))
        assertEquals(listOf(blue, red), PaletteArranger.arrange(listOf(red, blue), PaletteArrange.REVERSE))
    }
}
