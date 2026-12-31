package fr.pilmil.esquisse.export

import org.junit.Assert.assertEquals
import org.junit.Test

class BatchExporterTest {

    @Test
    fun `uniquePngFileNames deduplicates identical and case-insensitive titles`() {
        val names = BatchExporter.uniquePngFileNames(
            listOf("Planche", "planche", "Croquis / Final", "Planche", "  "),
        )
        assertEquals(
            listOf("Planche.png", "planche_2.png", "Croquis_Final.png", "Planche_3.png", "feuillet.png"),
            names,
        )
    }

    @Test
    fun `reorderIds moves element cleanly and ignores out of bounds`() {
        val ids = listOf("a", "b", "c", "d")
        assertEquals(listOf("b", "c", "a", "d"), BatchExporter.reorderIds(ids, 0, 2))
        assertEquals(listOf("a", "d", "b", "c"), BatchExporter.reorderIds(ids, 3, 1))
        assertEquals(ids, BatchExporter.reorderIds(ids, -1, 2))
        assertEquals(ids, BatchExporter.reorderIds(ids, 1, 9))
    }
}
