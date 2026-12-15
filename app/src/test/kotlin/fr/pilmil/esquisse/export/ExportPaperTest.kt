package fr.pilmil.esquisse.export

import fr.pilmil.esquisse.atelier.DisplayOptions
import fr.pilmil.esquisse.library.FeuilletMeta
import fr.pilmil.esquisse.library.PaperTexture
import fr.pilmil.esquisse.library.PaperTint
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class ExportPaperTest {
    private fun meta(grain: Float, paper: Int = PaperTint.GOLDEN_CREAM.argb) =
        FeuilletMeta(id = "f", title = "F", createdAtMs = 1, updatedAtMs = 1, paperColorArgb = paper, paperGrain = grain)

    @Test
    fun screenDefaultGrainMatchesDrawingTexture() {
        assertEquals(PaperTexture.DRAWING.grain, DisplayOptions.PAPER_GRAIN, 0f)
    }

    @Test
    fun unsetGrainUsesTheScreenDefault() {
        assertEquals(DisplayOptions.PAPER_GRAIN, ExportPaper.grain(-1f), 0f)
        assertEquals(DisplayOptions.PAPER_GRAIN, ExportPaper.forPdf(meta(-1f)).grain, 0f)
    }

    @Test
    fun storedGrainIsKeptIncludingSmoothPaper() {
        assertEquals(0.09f, ExportPaper.grain(0.09f), 0f)
        assertEquals(0f, ExportPaper.grain(0f), 0f)
    }

    @Test
    fun everyTextureGrainSurvivesExportUnchanged() {
        PaperTexture.entries.forEach { t ->
            assertEquals(t.grain, ExportPaper.forPdf(meta(t.grain)).grain, 0f)
            assertEquals(t.grain, ExportPaper.forPng(meta(t.grain), withPaper = true).grain, 0f)
        }
    }

    @Test
    fun pdfAlwaysCarriesPaperColorAndGrain() {
        val o = ExportPaper.forPdf(meta(0.05f))
        assertTrue(o.withPaper)
        assertEquals(PaperTint.GOLDEN_CREAM.argb, o.paperArgb)
        assertEquals(0.05f, o.grain, 0f)
    }

    @Test
    fun pngWithPaperIsSameAsPdfPaper() {
        val m = meta(0.07f)
        assertEquals(ExportPaper.forPdf(m), ExportPaper.forPng(m, withPaper = true))
    }

    @Test
    fun transparentPngHasNoPaperAndNoGrain() {
        val o = ExportPaper.forPng(meta(0.09f), withPaper = false)
        assertFalse(o.withPaper)
        assertEquals(0f, o.grain, 0f)
    }

    @Test
    fun pngTakesTheLivePaperOfTheScreenNotTheStoredOne() {
        // AtelierController exporte avec le papier et le grain courants (réglés mais pas encore enregistrés).
        val stored = meta(-1f, PaperTint.GOLDEN_CREAM.argb)
        val live = stored.copy(paperColorArgb = 0xFFE8DFC8.toInt(), paperGrain = PaperTexture.MAX_GRAIN)
        val o = ExportPaper.forPng(live, withPaper = true)
        assertEquals(0xFFE8DFC8.toInt(), o.paperArgb)
        assertEquals(PaperTexture.MAX_GRAIN, o.grain, 0f)
        assertEquals(ExportPaper.forPdf(live), o)
    }

    @Test
    fun transparentPngKeepsThePaperColorButNoGrain() {
        val live = meta(0.05f, 0xFF112233.toInt())
        val o = ExportPaper.forPng(live, withPaper = false)
        assertEquals(0xFF112233.toInt(), o.paperArgb)
        assertEquals(0f, o.grain, 0f)
        assertFalse(o.withPaper)
    }

    @Test
    fun corruptGrainAboveOneIsBounded() {
        assertEquals(1f, ExportPaper.grain(5f), 0f)
    }
}
