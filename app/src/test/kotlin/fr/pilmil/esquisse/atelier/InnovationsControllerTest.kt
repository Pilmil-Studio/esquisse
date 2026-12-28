package fr.pilmil.esquisse.atelier

import fr.pilmil.esquisse.ui.HarmonyChoice
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

class InnovationsControllerTest {

    @Test
    fun extractSwatchesIgnoresTransparentAndRanksDominant() {
        val px = intArrayOf(
            0x00000000,
            0x00FFFFFF,
            0xFF204080.toInt(),
            0xFF204080.toInt(),
            0xFF204080.toInt(),
            0xFFD0A020.toInt(),
        )
        val swatches = InnovationsController.extractSwatchesFromPixels(px, maxSwatches = 4)
        assertEquals(2, swatches.size)
        assertEquals(0xFF204080.toInt(), swatches[0])
    }

    @Test
    fun harmonyGeneratesDistinctSwatches() {
        val zorn = InnovationsController.harmonySwatches(0xFF336699.toInt(), HarmonyChoice.ZORN)
        val triad = InnovationsController.harmonySwatches(0xFFFF0000.toInt(), HarmonyChoice.TRIAD)
        assertEquals(5, zorn.size)
        assertEquals(3, triad.size)
        assertTrue(triad.distinct().size == 3)
    }

    @Test
    fun livePaletteKeepsEveryHarmonyColour() {
        val canvas = (1..6).map { 0xFF000000.toInt() or (it shl 3) }
        val zorn = InnovationsController.harmonySwatches(0xFF336699.toInt(), HarmonyChoice.ZORN)
        val palette = InnovationsController.livePalette(canvas, 0xFF336699.toInt(), HarmonyChoice.ZORN)
        assertEquals(canvas, palette.take(6))
        assertTrue(palette.containsAll(zorn))
        assertEquals(palette.distinct(), palette)
    }
}
