package fr.pilmil.esquisse.color

import kotlin.math.abs
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertTrue

class ColorMathTest {
    @Test
    fun normalizeHueWrapsAndHandlesNonFinite() {
        assertEquals(330f, ColorMath.normalizeHue(-30f))
        assertEquals(0f, ColorMath.normalizeHue(360f))
        assertEquals(45f, ColorMath.normalizeHue(405f))
        assertEquals(0f, ColorMath.normalizeHue(Float.NaN))
    }

    @Test
    fun hslAndHsvRoundTripPrimaryColors() {
        val red = 0xFFFF0000.toInt()
        val hsl = ColorMath.argbToHsl(red)
        assertTrue(abs(hsl.h - 0f) < 1e-3f)
        assertTrue(abs(hsl.s - 1f) < 1e-3f)
        assertTrue(abs(hsl.l - 0.5f) < 1e-3f)
        assertEquals(red, ColorMath.hslToArgb(hsl.h, hsl.s, hsl.l))

        val blue = 0xFF1F6FEB.toInt()
        val hsv = ColorMath.argbToHsv(blue)
        assertEquals(blue, ColorMath.hsvToArgb(hsv.h, hsv.s, hsv.v))
    }

    @Test
    fun harmonyAnglesAndPointsAreConsistent() {
        assertEquals(listOf(30f), ColorMath.harmonyAngles(30f, HarmonyMode.NONE))
        assertEquals(listOf(30f, 210f), ColorMath.harmonyAngles(30f, HarmonyMode.COMPLEMENTARY))
        assertEquals(listOf(30f, 150f, 270f), ColorMath.harmonyAngles(30f, HarmonyMode.TRIAD))
        assertEquals(listOf(30f, 120f, 210f, 300f), ColorMath.harmonyAngles(30f, HarmonyMode.TETRAD))

        val pts = ColorMath.harmonyPoints(100f, 100f, 50f, 0f, HarmonyMode.COMPLEMENTARY)
        assertEquals(2, pts.size)
        assertTrue(abs(pts[0].x - 150f) < 1e-3f)
        assertTrue(abs(pts[1].x - 50f) < 1e-3f)
        assertTrue(BuiltInPalettes.ALL.isNotEmpty())
        assertTrue(BuiltInPalettes.ALL.all { it.colors.size == 8 })
    }
}
