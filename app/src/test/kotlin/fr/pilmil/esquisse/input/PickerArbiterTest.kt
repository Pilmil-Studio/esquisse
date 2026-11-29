package fr.pilmil.esquisse.input

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

/** Machine d'états de la pipette : appui long immobile -> pipette ; mouvement -> trait. */
class PickerArbiterTest {

    private class Rec : GestureArbiter.Listener {
        var begins = 0
        var cancels = 0
        var ends = 0
        val pickBegins = ArrayList<Pair<Float, Float>>()
        val pickMoves = ArrayList<Pair<Float, Float>>()
        val pickEnds = ArrayList<Pair<Float, Float>>()
        var pickCancels = 0

        override fun onStrokeBegin(sx: Float, sy: Float, tMs: Double, pressure: Float, touchMajor: Float, tilt: Float, orientation: Float, isEraser: Boolean) { begins++ }
        override fun onStrokeMove() = Unit
        override fun onStrokeEnd() { ends++ }
        override fun onStrokeCancel() { cancels++ }
        override fun onTransformChanged(transform: ViewTransform) = Unit
        override fun onUndo() = Unit
        override fun onRedo() = Unit
        override fun onResetView() = Unit
        override fun onPickerBegin(sx: Float, sy: Float) { pickBegins += sx to sy }
        override fun onPickerMove(sx: Float, sy: Float) { pickMoves += sx to sy }
        override fun onPickerEnd(sx: Float, sy: Float) { pickEnds += sx to sy }
        override fun onPickerCancel() { pickCancels++ }
    }

    @Test
    fun longPressWithoutMovementStartsPickerAndCancelsStroke() {
        val l = Rec()
        val a = GestureArbiter(l)
        a.onTouchEvent(TouchAction.DOWN, 1, 1000.0, PointerTool.FINGER, 100f, 200f)
        a.onTouchEvent(TouchAction.MOVE, 1, 1100.0, PointerTool.FINGER, 103f, 202f)
        assertTrue(a.onLongPressTimeout(1450.0))
        assertTrue(a.isPicking)
        assertEquals(1, l.cancels)
        assertEquals(listOf(103f to 202f), l.pickBegins)
        a.onTouchEvent(TouchAction.MOVE, 1, 1500.0, PointerTool.FINGER, 150f, 260f)
        assertEquals(listOf(150f to 260f), l.pickMoves)
        a.onTouchEvent(TouchAction.UP, 1, 1600.0, PointerTool.FINGER, 150f, 260f)
        assertEquals(listOf(150f to 260f), l.pickEnds)
        assertEquals(0, l.ends)
        assertFalse(a.isPicking)
    }

    @Test
    fun movementBeyondSlopKeepsDrawing() {
        val l = Rec()
        val a = GestureArbiter(l)
        a.onTouchEvent(TouchAction.DOWN, 1, 0.0, PointerTool.FINGER, 100f, 200f)
        a.onTouchEvent(TouchAction.MOVE, 1, 100.0, PointerTool.FINGER, 160f, 200f)
        assertFalse(a.onLongPressTimeout(500.0))
        assertTrue(a.isDrawingStroke)
        assertEquals(0, l.pickBegins.size)
        assertEquals(0, l.cancels)
    }

    @Test
    fun timeoutBeforeDelayDoesNothing() {
        val l = Rec()
        val a = GestureArbiter(l)
        a.onTouchEvent(TouchAction.DOWN, 1, 0.0, PointerTool.FINGER, 10f, 10f)
        assertFalse(a.onLongPressTimeout(200.0))
        assertEquals(0, l.cancels)
    }

    @Test
    fun eraserNeverStartsPicker() {
        val l = Rec()
        val a = GestureArbiter(l)
        a.onTouchEvent(TouchAction.DOWN, 1, 0.0, PointerTool.ERASER, 10f, 10f)
        assertFalse(a.onLongPressTimeout(600.0))
    }

    @Test
    fun secondFingerCancelsPicker() {
        val l = Rec()
        val a = GestureArbiter(l)
        a.onTouchEvent(TouchAction.DOWN, 1, 0.0, PointerTool.FINGER, 10f, 10f)
        a.onLongPressTimeout(500.0)
        a.onTouchEvent(TouchAction.POINTER_DOWN, 2, 600.0, PointerTool.FINGER, 10f, 10f, sx1 = 80f, sy1 = 80f)
        assertEquals(1, l.pickCancels)
        assertEquals(0, l.pickEnds.size)
        assertFalse(a.isPicking)
    }

    @Test
    fun cancelEventCancelsPicker() {
        val l = Rec()
        val a = GestureArbiter(l)
        a.onTouchEvent(TouchAction.DOWN, 1, 0.0, PointerTool.FINGER, 10f, 10f)
        a.onLongPressTimeout(500.0)
        a.onTouchEvent(TouchAction.CANCEL, 1, 600.0, PointerTool.FINGER, 10f, 10f)
        assertEquals(1, l.pickCancels)
    }
}
