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
        var holds = 0
        val constrains = ArrayList<Boolean>()
        override fun onShapeHold() { holds++ }
        override fun onStrokeConstrain(constrained: Boolean) { constrains += constrained }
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
    fun contactGrowingWhilePressingStillStartsPicker() {
        val l = Rec()
        val a = GestureArbiter(l, palmTouchMajorPx = 40f)
        a.onTouchEvent(TouchAction.DOWN, 1, 1000.0, PointerTool.FINGER, 100f, 200f, touchMajor0 = 20f)
        a.onTouchEvent(TouchAction.MOVE, 1, 1150.0, PointerTool.FINGER, 101f, 201f, touchMajor0 = 45f)
        a.onTouchEvent(TouchAction.MOVE, 1, 1300.0, PointerTool.FINGER, 102f, 201f, touchMajor0 = 55f)
        assertTrue(a.onLongPressTimeout(1450.0))
        assertTrue(a.isPicking)
    }

    @Test
    fun movementBeyondSlopKeepsDrawing() {
        val l = Rec()
        val a = GestureArbiter(l)
        a.onTouchEvent(TouchAction.DOWN, 1, 0.0, PointerTool.FINGER, 100f, 200f)
        a.onTouchEvent(TouchAction.MOVE, 1, 200.0, PointerTool.FINGER, 160f, 200f)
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

    @Test
    fun longPressWithFingerJitterStartsPicker() {
        val l = Rec()
        val a = GestureArbiter(l)
        a.onTouchEvent(TouchAction.DOWN, 1, 0.0, PointerTool.FINGER, 300f, 400f)
        // Écrasement du doigt : le centre glisse de 25 px pendant la pose, puis tremblement de +-2 px à 120 Hz.
        a.onTouchEvent(TouchAction.MOVE, 1, 30.0, PointerTool.FINGER, 312f, 410f)
        a.onTouchEvent(TouchAction.MOVE, 1, 60.0, PointerTool.FINGER, 322f, 418f)
        var t = 90.0
        var i = 0
        while (t < 440.0) {
            val jx = if (i % 2 == 0) 2f else -2f
            val jy = if (i % 3 == 0) -2f else 1.5f
            a.onTouchEvent(TouchAction.MOVE, 1, t, PointerTool.FINGER, 322f + jx, 418f + jy)
            t += 8.3
            i++
        }
        assertTrue(a.onLongPressTimeout(450.0))
        assertTrue(a.isPicking)
        assertEquals(1, l.cancels)
    }

    @Test
    fun strokeThenHoldNeverStartsPicker() {
        val l = Rec()
        val a = GestureArbiter(l)
        a.onTouchEvent(TouchAction.DOWN, 1, 0.0, PointerTool.FINGER, 100f, 100f)
        var t = 8.0
        var x = 100f
        while (t < 300.0) {
            x += 6f
            a.onTouchEvent(TouchAction.MOVE, 1, t, PointerTool.FINGER, x, 100f)
            t += 8.3
        }
        // Le doigt s'immobilise avec tremblement : le moteur rattrape puis QuickShape ; pas de pipette.
        while (t < 800.0) {
            a.onTouchEvent(TouchAction.MOVE, 1, t, PointerTool.FINGER, x + (if (t.toInt() % 2 == 0) 2f else -2f), 100f)
            t += 8.3
        }
        assertFalse(a.onLongPressTimeout(900.0))
        assertTrue(a.isDrawingStroke)
        assertEquals(0, l.cancels)
    }

    @Test
    fun constraintStaysActiveUntilStrokeEndsRegardlessOfLiftOrder() {
        checkConstraintOnRelease(drawingFingerFirst = false)
        checkConstraintOnRelease(drawingFingerFirst = true)
    }

    private fun checkConstraintOnRelease(drawingFingerFirst: Boolean) {
        val l = Rec()
        val a = GestureArbiter(l)
        a.onTouchEvent(TouchAction.DOWN, 1, 0.0, PointerTool.FINGER, 100f, 100f)
        var t = 8.0
        var x = 100f
        while (t < 300.0) {
            x += 6f
            a.onTouchEvent(TouchAction.MOVE, 1, t, PointerTool.FINGER, x, 100f)
            t += 8.3
        }
        while (t < 1400.0) { // doigt immobile (QuickShape : 1 s) avec tremblement de +-2 px
            a.onTouchEvent(TouchAction.MOVE, 1, t, PointerTool.FINGER, x + (if (t.toInt() % 2 == 0) 2f else -2f), 100f)
            t += 8.3
        }
        assertEquals(1, l.holds)
        a.onTouchEvent(TouchAction.POINTER_DOWN, 2, t, PointerTool.FINGER, x, 100f, sx1 = 50f, sy1 = 300f)
        assertEquals(listOf(true), l.constrains)
        assertTrue(a.isConstraining)
        assertEquals(0, l.cancels)
        assertEquals(0, l.ends)
        a.onTouchEvent(
            TouchAction.POINTER_UP, 2, t + 100, PointerTool.FINGER, x, 100f,
            sx1 = 50f, sy1 = 300f, isActiveStrokePointerUp = drawingFingerFirst,
        )
        assertEquals(listOf(true), l.constrains)
        assertFalse(a.isConstraining)
        assertEquals(!drawingFingerFirst, a.isDrawingStroke)
        assertEquals(if (drawingFingerFirst) 1 else 0, l.ends)
        a.onTouchEvent(TouchAction.UP, 1, t + 200, PointerTool.FINGER, x, 100f)
        assertEquals(1, l.ends)
        assertEquals(listOf(true), l.constrains)
    }

    @Test
    fun secondFingerWhileDrawingStillEndsStroke() {
        val l = Rec()
        val a = GestureArbiter(l)
        a.onTouchEvent(TouchAction.DOWN, 1, 0.0, PointerTool.FINGER, 100f, 100f)
        a.onTouchEvent(TouchAction.MOVE, 1, 100.0, PointerTool.FINGER, 160f, 100f)
        a.onTouchEvent(TouchAction.POINTER_DOWN, 2, 200.0, PointerTool.FINGER, 160f, 100f, sx1 = 50f, sy1 = 300f)
        assertEquals(0, l.constrains.size)
        assertEquals(1, l.ends)
    }

    @Test
    fun holdTickWithoutMoveEventTriggersShapeHoldAfterOneSecond() {
        val l = Rec()
        val a = GestureArbiter(l)
        a.onTouchEvent(TouchAction.DOWN, 1, 0.0, PointerTool.FINGER, 100f, 100f)
        var t = 8.0
        var x = 100f
        while (t < 300.0) {
            x += 6f
            a.onTouchEvent(TouchAction.MOVE, 1, t, PointerTool.FINGER, x, 100f)
            t += 8.3
        }
        val lastMove = t - 8.3
        // Le doigt ne bouge plus : Android n'envoie aucun MOVE, seul le battement de l'hôte avance.
        a.onHoldTick(lastMove + 400.0)
        assertEquals(0, l.holds)
        a.onHoldTick(lastMove + 550.0)
        assertEquals(1, l.holds)
        a.onHoldTick(lastMove + 1100.0)
        assertEquals(1, l.holds) // une seule fois
    }

    @Test
    fun unrecognizedHoldIsAbandonedWhenFingerMovesAgain() {
        val l = Rec()
        val a = GestureArbiter(l)
        a.onTouchEvent(TouchAction.DOWN, 1, 0.0, PointerTool.FINGER, 100f, 100f)
        var t = 8.0
        var x = 100f
        while (t < 300.0) {
            x += 6f
            a.onTouchEvent(TouchAction.MOVE, 1, t, PointerTool.FINGER, x, 100f)
            t += 8.3
        }
        val lastMove = t - 8.3
        a.onHoldTick(lastMove + 1050.0)
        assertEquals(1, l.holds)
        // Le moteur n'a pas reconnu de forme (shapeRecognized reste faux) : le doigt repart, le délai recommence.
        val t1 = lastMove + 1100.0
        a.onTouchEvent(TouchAction.MOVE, 1, t1, PointerTool.FINGER, x + 40f, 100f)
        a.onHoldTick(t1 + 400.0)
        assertEquals(1, l.holds)
        a.onHoldTick(t1 + 550.0)
        assertEquals(2, l.holds)
    }

    @Test
    fun recognizedShapeStaysHeldWhenFingerMoves() {
        val l = Rec()
        val a = GestureArbiter(l)
        a.onTouchEvent(TouchAction.DOWN, 1, 0.0, PointerTool.FINGER, 100f, 100f)
        a.onTouchEvent(TouchAction.MOVE, 1, 100.0, PointerTool.FINGER, 160f, 100f)
        a.onHoldTick(1200.0)
        assertEquals(1, l.holds)
        a.shapeRecognized = true
        a.onTouchEvent(TouchAction.MOVE, 1, 1300.0, PointerTool.FINGER, 200f, 140f)
        a.onHoldTick(2500.0)
        assertEquals(1, l.holds) // la forme reste tenue : l'édition continue, pas de nouveau maintien
    }
}
