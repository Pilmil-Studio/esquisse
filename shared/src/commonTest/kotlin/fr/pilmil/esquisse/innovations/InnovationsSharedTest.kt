package fr.pilmil.esquisse.innovations

import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertNotNull
import kotlin.test.assertNull
import kotlin.test.assertTrue

class InnovationsSharedTest {

    @Test
    fun vanishingPointDetectsConvergingLinesAndRejectsParallel() {
        val a = listOf(Point2D(0f, 0f), Point2D(50f, 50f))
        val b = listOf(Point2D(200f, 0f), Point2D(150f, 50f))
        val vp = GestureGuideInference.inferVanishingPoint(a, b)
        assertNotNull(vp)
        assertEquals(100f, vp.point.x, 1e-2f)
        assertEquals(100f, vp.point.y, 1e-2f)

        val parallel = listOf(Point2D(10f, 0f), Point2D(60f, 50f))
        assertNull(GestureGuideInference.inferVanishingPoint(a, parallel))
    }

    @Test
    fun gapTolerantFillBridgesSmallGapWithoutLeaking() {
        val w = 16
        val h = 16
        val ref = IntArray(w * h)
        val target = IntArray(w * h)
        val black = 0xFF000000.toInt()
        val blue = 0xFF2266CC.toInt()
        // Cadre fermé avec une micro-brèche d'1 pixel en (8, 3)
        for (x in 3..12) {
            if (x != 8) ref[3 * w + x] = black
            ref[12 * w + x] = black
        }
        for (y in 3..12) {
            ref[y * w + 3] = black
            ref[y * w + 12] = black
        }
        val filled = GapTolerantFloodFill.fillUnderLineart(
            refArgb = ref,
            targetArgb = target,
            width = w,
            height = h,
            seedX = 7,
            seedY = 7,
            fillArgb = blue,
            gapCloseRadiusPx = 1,
            expandUnderLinePx = 1,
        )
        assertTrue(filled > 0)
        // Ne doit pas fuir à l'extérieur (0, 0)
        assertEquals(0, target[0])
        // Doit déborder 1 px sous le trait en (3, 7)
        assertEquals(blue, target[7 * w + 3])
    }

    @Test
    fun blindRadialAndComicPanelsWorkDeterministically() {
        assertEquals(-1, BlindRadialHitTest.resolveSector(5f, 5f))
        assertEquals(0, BlindRadialHitTest.resolveSector(100f, 0f))
        assertEquals(2, BlindRadialHitTest.resolveSector(0f, 100f))

        val ltr = ComicPanelLayout.grid(2, 2, 100f, 100f, 5f, 2f, manga = false)
        val manga = ComicPanelLayout.grid(2, 2, 100f, 100f, 5f, 2f, manga = true)
        assertEquals(4, ltr.size)
        assertTrue(ltr[0].x < ltr[1].x)
        assertTrue(manga[0].x > manga[1].x)
    }
}
