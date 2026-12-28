package fr.pilmil.esquisse.engine

import org.junit.Assert.*
import org.junit.Test

class CanvasFormatsTest {
    private val budget = MemoryBudgetResult(0, 0, 2048, 2048)

    @Test fun paperConversionAndOrientation() {
        val a4 = PaperFormat(210.0, 297.0, 200)
        assertEquals(1654 to 2339, a4.pixels())
        assertEquals(2339 to 1654, a4.landscape().pixels())
        assertEquals(4, CanvasFormats.paperSizes.size)
        assertEquals(595 to 842, a4.points())
        assertEquals(842 to 595, a4.landscape().points())
    }

    @Test fun rejectsInvalidAndOutOfBudget() {
        assertNull(PaperFormat(Double.NaN, 297.0, 200).pixels())
        assertNull(PaperFormat(210.0, 297.0, 0).pixels())
        assertFalse(CanvasFormats.fits(1654, 2339, budget))
        assertFalse(CanvasFormats.fits(0, 1000, budget))
        assertTrue(CanvasFormats.fits(1024, 2048, budget))
    }

    @Test fun reducesResolutionWithoutChangingPaperSize() {
        val poster = PaperFormat(420.0, 594.0, 1200)
        val dpi = CanvasFormats.lowerCompatibleDpi(poster, budget)!!
        val (width, height) = poster.copy(dpi = dpi).pixels()!!
        assertTrue(CanvasFormats.fits(width, height, budget))
        val (nextWidth, nextHeight) = poster.copy(dpi = dpi + 1).pixels()!!
        assertFalse(CanvasFormats.fits(nextWidth, nextHeight, budget))
        assertEquals(dpi, CanvasFormats.lowerCompatibleDpi(poster.landscape(), budget))
        assertNull(CanvasFormats.lowerCompatibleDpi(PaperFormat(1.0, 594.0, 1200), budget))
    }

    @Test fun screenOrientations() {
        assertEquals(900 to 1950, CanvasFormats.screenRatio(900, false, false, budget))
        assertEquals(1200 to 900, CanvasFormats.screenRatio(900, true, true, budget))
        val (w, h) = CanvasFormats.screenRatio(1200, false, false, budget)
        assertTrue(CanvasFormats.fits(w, h, budget))
        assertEquals(h to w, CanvasFormats.screenRatio(1200, false, true, budget))
    }
}
