package fr.pilmil.esquisse.atelier

import fr.pilmil.esquisse.engine.PaperFormat
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

class ComicBoardConfigTest {

    @Test
    fun `panels respect bleed, gutter and reading direction`() {
        val ltr = ComicBoardConfig(
            cols = 2,
            rows = 2,
            bleedMm = 5,
            gutterMm = 4,
            direction = ReadingDirection.LEFT_TO_RIGHT,
        )
        val ltrPanels = ltr.panels(widthPx = 2480, heightPx = 3508, dpi = 300.0)
        assertEquals(4, ltrPanels.size)
        assertTrue(ltrPanels[0].leftPx < ltrPanels[1].leftPx)
        assertEquals(1, ltrPanels[0].index)
        assertEquals(2, ltrPanels[1].index)

        val rtl = ltr.copy(direction = ReadingDirection.RIGHT_TO_LEFT)
        val rtlPanels = rtl.panels(widthPx = 2480, heightPx = 3508, dpi = 300.0)
        assertEquals(4, rtlPanels.size)
        assertTrue(rtlPanels[0].leftPx > rtlPanels[1].leftPx)
        assertEquals(1, rtlPanels[0].index)
        assertEquals(2, rtlPanels[1].index)
    }

    @Test
    fun `pdfPagePoints returns exact physical dimensions for A4 and fallback`() {
        val a4 = PaperFormat(210.0, 297.0, 300)
        val (wPx, hPx) = a4.pixels()!!
        assertEquals(595 to 842, ComicBoardConfig.pdfPagePoints(a4, wPx, hPx))
        assertEquals(842 to 595, ComicBoardConfig.pdfPagePoints(null, 2000, 1000))
        assertEquals(595 to 842, ComicBoardConfig.pdfPagePoints(null, 1000, 2000))
    }
}
