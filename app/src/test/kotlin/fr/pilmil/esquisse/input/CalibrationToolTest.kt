package fr.pilmil.esquisse.input

import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class CalibrationToolTest {

    @Test
    fun stylusWithoutPressureAxisTargetsTheStylusProfile() {
        val tool = CalibrationTool()
        assertTrue(tool.accept(0, PointerTool.STYLUS))
        assertTrue(tool.isStylus)
    }

    @Test
    fun secondGestureWithAnotherToolIsRefused() {
        val tool = CalibrationTool()
        assertTrue(tool.accept(0, PointerTool.FINGER))
        assertFalse(tool.accept(1, PointerTool.STYLUS))
        assertFalse(tool.isStylus)
        assertTrue(tool.accept(1, PointerTool.FINGER))
    }

    @Test
    fun restartingTheFirstGestureMayChangeTool() {
        val tool = CalibrationTool()
        tool.accept(0, PointerTool.FINGER)
        assertTrue(tool.accept(0, PointerTool.ERASER))
        assertTrue(tool.isStylus)
    }
}
