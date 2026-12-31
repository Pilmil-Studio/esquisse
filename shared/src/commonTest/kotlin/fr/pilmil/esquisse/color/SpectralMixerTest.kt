package fr.pilmil.esquisse.color

import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertTrue

class SpectralMixerTest {
    @Test
    fun blueAndYellowProduceVibrantGreenNotGray() {
        val blue = 0xFF1B4F9C.toInt()
        val yellow = 0xFFF2D024.toInt()
        val mid = SpectralMixer.mixPair(blue, yellow, 0.5f)
        val r = (mid ushr 16) and 0xFF
        val g = (mid ushr 8) and 0xFF
        val b = mid and 0xFF
        assertTrue(g > r && g > b, "Attendu dominant vert, reçu R=$r G=$g B=$b")
        val hsv = ColorMath.argbToHsv(mid)
        assertTrue(hsv.h in 70f..170f, "Teinte attendue dans le vert, reçue ${hsv.h}")
        assertTrue(hsv.s > 0.25f, "Saturation insuffisante : ${hsv.s}")
    }

    @Test
    fun endpointsStayCloseToInputs() {
        val a = 0xFFC78A28.toInt()
        val b = 0xFF2E4B57.toInt()
        assertEquals(a, SpectralMixer.mixPair(a, b, 0f))
        assertEquals(b, SpectralMixer.mixPair(a, b, 1f))
    }

    @Test
    fun stripHasExpectedCountAndRespectsEndpoints() {
        val blue = 0xFF1B4F9C.toInt()
        val yellow = 0xFFF2D024.toInt()
        val strip = SpectralMixer.mixStrip(blue, yellow, 7)
        assertEquals(7, strip.size)
        assertEquals(blue, strip.first())
        assertEquals(yellow, strip.last())
    }

    @Test
    fun weightedWellsHandleZeroWeightsAndCombineMultiplePigments() {
        val red = 0xFFD93829.toInt()
        val yellow = 0xFFF2C824.toInt()
        assertEquals(red, SpectralMixer.mixWells(listOf(red, yellow), listOf(0f, 0f)))
        val orange = SpectralMixer.mixWells(listOf(red, yellow), listOf(1f, 1f))
        val pair = SpectralMixer.mixPair(red, yellow, 0.5f)
        assertEquals(pair, orange)
    }
}
