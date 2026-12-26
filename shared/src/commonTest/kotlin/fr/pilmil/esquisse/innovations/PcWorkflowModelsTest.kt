package fr.pilmil.esquisse.innovations

import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertFalse
import kotlin.test.assertTrue

class PcWorkflowModelsTest {

    @Test
    fun wrapAroundGeneratesNineTiles() {
        val tiles = WrapAroundPreview.tileOffsets(100f, 200f)
        assertEquals(9, tiles.size)
        assertTrue(tiles.contains(Point2D(-100f, -200f)))
        assertTrue(tiles.contains(Point2D(100f, 200f)))
    }

    @Test
    fun multiReferenceBoardCapsAtFourCards() {
        val board = MultiReferenceBoard(maxCards = 4)
        for (i in 1..4) assertTrue(board.pin(PinnedReferenceCard("r$i", i * 10f, 0f)))
        assertFalse(board.pin(PinnedReferenceCard("r5", 50f, 0f)))
        assertTrue(board.remove("r2"))
        assertTrue(board.pin(PinnedReferenceCard("r5", 50f, 0f)))
        assertEquals(4, board.items().size)
    }
}
