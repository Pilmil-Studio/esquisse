package fr.pilmil.esquisse.export

import fr.pilmil.esquisse.engine.MemoryBudget
import fr.pilmil.esquisse.engine.MemoryBudgetResult
import org.junit.Assert.assertEquals
import org.junit.Test

class ExternalImageImporterTest {
    private val budget = MemoryBudgetResult(200L shl 20, 100L shl 20, 1200, 1920)

    @Test
    fun importedCanvasReopensWithTheSameDimensions() {
        // Carrée, panoramique, minuscule, photo de téléphone : l'écran de dessin ne doit pas retailler la toile écrite.
        for ((w, h) in listOf(1900 to 1900, 4000 to 500, 16 to 16, 3024 to 4032, 1200 to 1920)) {
            val plan = ExternalImageImporter.planFor(w, h, budget)
            val size = plan.canvasWidth to plan.canvasHeight
            assertEquals("$w x $h", size, MemoryBudget.clampDimensionsToBudget(size.first, size.second, budget))
        }
    }

    @Test
    fun samplingNeverGoesBelowTheCanvasSide() {
        assertEquals(1, ExternalImageImporter.sampleSizeFor(1920, 1200, 1920))
        assertEquals(1, ExternalImageImporter.sampleSizeFor(3839, 1200, 1920))
        assertEquals(2, ExternalImageImporter.sampleSizeFor(3024, 4032, 1920))
        assertEquals(4, ExternalImageImporter.sampleSizeFor(8000, 6000, 1920))
    }
}
