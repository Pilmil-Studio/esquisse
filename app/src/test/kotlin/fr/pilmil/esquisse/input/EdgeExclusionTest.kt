package fr.pilmil.esquisse.input

import org.junit.Assert.assertEquals
import org.junit.Test

class EdgeExclusionTest {
    @Test
    fun `une bande de 200 dp centree par bord actif`() {
        assertEquals(
            listOf(EdgeRect(0, 760, 36, 1060), EdgeRect(1164, 760, 1200, 1060)),
            edgeExclusionRects(1200, 1820, 1.5f, left = true, right = true),
        )
        assertEquals(listOf(EdgeRect(1164, 760, 1200, 1060)), edgeExclusionRects(1200, 1820, 1.5f, false, true))
    }

    @Test
    fun `rien sans bord actif ni avant la mise en page`() {
        assertEquals(emptyList<EdgeRect>(), edgeExclusionRects(1200, 1820, 1.5f, left = false, right = false))
        assertEquals(emptyList<EdgeRect>(), edgeExclusionRects(0, 0, 1.5f, left = true, right = true))
    }

    @Test
    fun `vue plus basse que la limite`() {
        assertEquals(listOf(EdgeRect(0, 0, 36, 240)), edgeExclusionRects(800, 240, 1.5f, left = true, right = false))
    }
}
