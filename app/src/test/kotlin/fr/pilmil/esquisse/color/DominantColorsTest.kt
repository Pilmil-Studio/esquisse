package fr.pilmil.esquisse.color

import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test
import kotlin.math.abs

class DominantColorsTest {

    @Test
    fun syntheticImageThreePatches() {
        val width = 30
        val height = 30
        val rgba = ByteArray(width * height * 4)

        // 3 patches with distinct colors: Red (255, 0, 0), Green (0, 255, 0), Blue (0, 0, 255)
        for (y in 0 until height) {
            for (x in 0 until width) {
                val idx = (y * width + x) * 4
                val r: Int
                val g: Int
                val b: Int
                if (x < 10) {
                    r = 255; g = 0; b = 0
                } else if (x < 20) {
                    r = 0; g = 255; b = 0
                } else {
                    r = 0; g = 0; b = 255
                }
                rgba[idx] = r.toByte()
                rgba[idx + 1] = g.toByte()
                rgba[idx + 2] = b.toByte()
                rgba[idx + 3] = 255.toByte()
            }
        }

        val colors1 = dominantColors(rgba, width, height, max = 3, seed = 42L)
        val colors2 = dominantColors(rgba, width, height, max = 3, seed = 42L)
        assertEquals(3, colors1.size)
        assertEquals(colors1, colors2)

        // Verify we recovered 3 colors close to Red, Green, Blue within ±2 per channel
        for (color in colors1) {
            val cr = (color ushr 16) and 0xFF
            val cg = (color ushr 8) and 0xFF
            val cb = color and 0xFF

            val matchRed = abs(cr - 255) <= 2 && cg <= 2 && cb <= 2
            val matchGreen = cr <= 2 && abs(cg - 255) <= 2 && cb <= 2
            val matchBlue = cr <= 2 && cg <= 2 && abs(cb - 255) <= 2

            assertTrue(matchRed || matchGreen || matchBlue)
        }
    }

    @Test
    fun solidImageMax12SingleColorWithoutLockup() {
        val width = 20
        val height = 20
        val rgba = ByteArray(width * height * 4)
        for (i in rgba.indices step 4) {
            rgba[i] = 120.toByte()
            rgba[i + 1] = 140.toByte()
            rgba[i + 2] = 160.toByte()
            rgba[i + 3] = 255.toByte()
        }

        val colors = dominantColors(rgba, width, height, max = 12, seed = 1L)
        assertTrue(colors.size <= 1)
        if (colors.isNotEmpty()) {
            assertEquals(120, (colors[0] ushr 16) and 0xFF)
            assertEquals(140, (colors[0] ushr 8) and 0xFF)
            assertEquals(160, colors[0] and 0xFF)
        }
    }
}
