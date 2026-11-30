package fr.pilmil.esquisse.color

import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test
import kotlin.math.abs
import kotlin.math.hypot

class ColorMathTest {

    @Test
    fun hslToRgbRoundTripPreservesColors() {
        val samples = listOf(
            0xFFFF0000.toInt(),
            0xFF00FF00.toInt(),
            0xFF0000FF.toInt(),
            0xFFFFFF00.toInt(),
            0xFF00FFFF.toInt(),
            0xFFFF00FF.toInt(),
            0xFF000000.toInt(),
            0xFFFFFFFF.toInt(),
            0xFF808080.toInt(),
            0xFFC78A28.toInt(),
            0xFF2D4A6E.toInt(),
            0xFFE8B4A2.toInt(),
        )

        for (argb in samples) {
            val hsl = ColorMath.argbToHsl(argb)
            val roundTrip = ColorMath.hslToArgb(hsl.h, hsl.s, hsl.l)
            assertChannelClose(argb, roundTrip, tolerance = 2)
        }
    }

    @Test
    fun hsvToRgbRoundTripPreservesColors() {
        val samples = listOf(
            0xFF1E1E20.toInt(),
            0xFF8C3B2B.toInt(),
            0xFF3E6B48.toInt(),
            0xFFFFD580.toInt(),
            0xFFFFFFFF.toInt(),
            0xFF000000.toInt(),
        )
        for (argb in samples) {
            val hsv = ColorMath.argbToHsv(argb)
            val roundTrip = ColorMath.hsvToArgb(hsv.h, hsv.s, hsv.v)
            assertChannelClose(argb, roundTrip, tolerance = 2)
        }
    }

    @Test
    fun harmonyMaskAnglesAndGeometryAreExact() {
        assertEquals(listOf(30f), ColorMath.harmonyAngles(30f, HarmonyMode.NONE))
        assertEquals(listOf(350f, 170f), ColorMath.harmonyAngles(-10f, HarmonyMode.COMPLEMENTARY))
        assertEquals(listOf(40f, 160f, 280f), ColorMath.harmonyAngles(400f, HarmonyMode.TRIAD))
        assertEquals(listOf(15f, 105f, 195f, 285f), ColorMath.harmonyAngles(15f, HarmonyMode.TETRAD))

        // Vérifie que les points de triade forment un triangle équilatéral inscrit sur l'anneau
        val pts = ColorMath.harmonyPoints(
            centerX = 100f,
            centerY = 100f,
            radius = 80f,
            baseHueDeg = 25f,
            mode = HarmonyMode.TRIAD,
        )
        assertEquals(3, pts.size)
        for (p in pts) {
            assertEquals(80f, hypot(p.x - 100f, p.y - 100f), 1e-3f)
        }
        val d01 = hypot(pts[1].x - pts[0].x, pts[1].y - pts[0].y)
        val d12 = hypot(pts[2].x - pts[1].x, pts[2].y - pts[1].y)
        val d20 = hypot(pts[0].x - pts[2].x, pts[0].y - pts[2].y)
        assertEquals(d01, d12, 1e-3f)
        assertEquals(d12, d20, 1e-3f)

        // Vérifie que la tétrade forme un carré orthogonal
        val quad = ColorMath.harmonyPoints(0f, 0f, 50f, 0f, HarmonyMode.TETRAD)
        assertEquals(4, quad.size)
        assertTrue(abs(quad[0].x + quad[2].x) < 1e-3f)
        assertTrue(abs(quad[1].y + quad[3].y) < 1e-3f)
    }

    @Test
    fun builtInHasFourReadyPalettes() {
        assertEquals(4, BuiltInPalettes.ALL.size)
        assertTrue(BuiltInPalettes.ALL.all { it.colors.size == 8 })
    }

    private fun assertChannelClose(expected: Int, actual: Int, tolerance: Int) {
        val er = (expected ushr 16) and 0xFF
        val eg = (expected ushr 8) and 0xFF
        val eb = expected and 0xFF
        val ar = (actual ushr 16) and 0xFF
        val ag = (actual ushr 8) and 0xFF
        val ab = actual and 0xFF
        assertTrue("R mismatch: $er vs $ar", abs(er - ar) <= tolerance)
        assertTrue("G mismatch: $eg vs $ag", abs(eg - ag) <= tolerance)
        assertTrue("B mismatch: $eb vs $ab", abs(eb - ab) <= tolerance)
    }
}
