package fr.pilmil.esquisse.atelier

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class CanvasOpsModelTest {

    @Test
    fun `sides are integers from 1 to 4096`() {
        assertEquals(800, CanvasOpsModel.parseSide("  800 "))
        assertEquals(4096, CanvasOpsModel.parseSide("4096"))
        assertNull(CanvasOpsModel.parseSide("0"))
        assertNull(CanvasOpsModel.parseSide("4097"))
        assertNull(CanvasOpsModel.parseSide("abc"))
        assertNull(CanvasOpsModel.parseSide(""))
    }

    @Test
    fun `offsets are not negative`() {
        assertEquals(0, CanvasOpsModel.parseOffset("0"))
        assertNull(CanvasOpsModel.parseOffset("-3"))
        assertNull(CanvasOpsModel.parseOffset(""))
    }

    @Test
    fun `proportions are kept in both directions`() {
        assertEquals(400, CanvasOpsModel.heightForWidth(500, 1000, 800))
        assertEquals(266, CanvasOpsModel.heightForWidth(333, 1000, 800))
        assertEquals(500, CanvasOpsModel.widthForHeight(400, 1000, 800))
        assertEquals(4096, CanvasOpsModel.heightForWidth(4096, 100, 10000))
        assertEquals(1, CanvasOpsModel.heightForWidth(1, 10000, 100))
    }

    @Test
    fun `a crop frame must fit in the canvas`() {
        assertTrue(CanvasOpsModel.validCrop(0, 0, 1000, 800, 1000, 800))
        assertTrue(CanvasOpsModel.validCrop(100, 50, 200, 100, 1000, 800))
        assertFalse(CanvasOpsModel.validCrop(900, 0, 200, 100, 1000, 800))
        assertFalse(CanvasOpsModel.validCrop(0, 0, 0, 100, 1000, 800))
        assertFalse(CanvasOpsModel.validCrop(-1, 0, 10, 10, 1000, 800))
    }
}
