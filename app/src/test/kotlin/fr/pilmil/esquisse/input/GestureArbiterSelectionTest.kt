package fr.pilmil.esquisse.input

import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

/** Modes « sélection » et « transformation » de l'arbitre : le doigt n'y trace jamais de trait. */
class GestureArbiterSelectionTest {

    private class Recorder : GestureArbiter.Listener {
        var strokeBegins = 0
        var strokeMoves = 0
        var strokeEnds = 0
        var strokeCancels = 0
        var undos = 0
        var redos = 0
        var lassoBegins = 0
        var lassoMoves = 0
        var lassoEnds = 0
        var lassoCancels = 0
        var xformDowns = 0
        var xformMoves = 0
        var xformEnds = 0
        var xformLongPresses = 0
        var pinches = 0
        var cancelRequests = 0
        var lastScaleFactor = 1f
        var lastViewTransform: ViewTransform? = null

        override fun onStrokeBegin(
            sx: Float, sy: Float, tMs: Double, pressure: Float, touchMajor: Float,
            tilt: Float, orientation: Float, isEraser: Boolean,
        ) { strokeBegins++ }
        override fun onStrokeMove() { strokeMoves++ }
        override fun onStrokeEnd() { strokeEnds++ }
        override fun onStrokeCancel() { strokeCancels++ }
        override fun onTransformChanged(transform: ViewTransform) { lastViewTransform = transform }
        override fun onUndo() { undos++ }
        override fun onRedo() { redos++ }
        override fun onResetView() = Unit

        override fun onLassoBegin(sx: Float, sy: Float) { lassoBegins++ }
        override fun onLassoMove(sx: Float, sy: Float) { lassoMoves++ }
        override fun onLassoEnd() { lassoEnds++ }
        override fun onLassoCancel() { lassoCancels++ }
        override fun onTransformDown(sx: Float, sy: Float) { xformDowns++ }
        override fun onTransformDragMove(sx: Float, sy: Float) { xformMoves++ }
        override fun onTransformDragEnd() { xformEnds++ }
        override fun onTransformLongPress() { xformLongPresses++ }
        override fun onTransformPinch(
            prevMidX: Float, prevMidY: Float, midX: Float, midY: Float, scaleFactor: Float, deltaAngleRad: Float,
        ) {
            pinches++
            lastScaleFactor = scaleFactor
        }
        override fun onTransformCancelRequest() { cancelRequests++ }
    }

    private fun GestureArbiter.finger(action: TouchAction, count: Int, t: Double, x: Float, y: Float, x1: Float = 0f, y1: Float = 0f) =
        onTouchEvent(action, count, t, PointerTool.FINGER, x, y, sx1 = x1, sy1 = y1)

    @Test
    fun lassoNeverProducesAStroke() {
        val l = Recorder()
        val a = GestureArbiter(l)
        a.interaction = InteractionMode.SELECT
        a.finger(TouchAction.DOWN, 1, 100.0, 200f, 300f)
        a.finger(TouchAction.MOVE, 1, 120.0, 240f, 310f)
        a.finger(TouchAction.MOVE, 1, 140.0, 280f, 350f)
        a.finger(TouchAction.UP, 1, 160.0, 280f, 350f)
        assertEquals(1, l.lassoBegins)
        assertEquals(2, l.lassoMoves)
        assertEquals(1, l.lassoEnds)
        assertEquals(0, l.lassoCancels)
        assertEquals(0, l.strokeBegins)
        assertEquals(0, l.strokeMoves)
        assertEquals(0, l.strokeEnds)
        assertEquals(0, l.strokeCancels)
    }

    @Test
    fun lassoStillRunsWhenTheFingerStaysStillForALongTime() {
        val l = Recorder()
        val a = GestureArbiter(l)
        a.interaction = InteractionMode.SELECT
        a.finger(TouchAction.DOWN, 1, 100.0, 200f, 300f)
        // Pas d'appui long « pipette » en mode sélection.
        assertTrue(!a.onLongPressTimeout(900.0))
        a.finger(TouchAction.UP, 1, 1000.0, 200f, 300f)
        assertEquals(1, l.lassoEnds)
    }

    @Test
    fun twoFingersInSelectionModeCancelTheLassoAndNavigate() {
        val l = Recorder()
        val a = GestureArbiter(l)
        a.interaction = InteractionMode.SELECT
        a.finger(TouchAction.DOWN, 1, 100.0, 200f, 300f)
        a.finger(TouchAction.MOVE, 1, 110.0, 205f, 305f)
        a.finger(TouchAction.POINTER_DOWN, 2, 200.0, 200f, 300f, 400f, 300f)
        assertEquals(1, l.lassoCancels)
        assertEquals(0, l.lassoEnds)
        a.finger(TouchAction.MOVE, 2, 230.0, 180f, 300f, 420f, 300f)
        assertNotNull(l.lastViewTransform)
        assertTrue(l.lastViewTransform!!.zoom > 1f)
        assertEquals(0, l.pinches)
        assertEquals(0, l.strokeBegins)
    }

    @Test
    fun leavingSelectionModeRestoresStrokes() {
        val l = Recorder()
        val a = GestureArbiter(l)
        a.interaction = InteractionMode.SELECT
        a.finger(TouchAction.DOWN, 1, 100.0, 200f, 300f)
        a.finger(TouchAction.UP, 1, 150.0, 200f, 300f)
        a.interaction = InteractionMode.DRAW
        a.finger(TouchAction.DOWN, 1, 300.0, 200f, 300f)
        a.finger(TouchAction.UP, 1, 350.0, 200f, 300f)
        assertEquals(1, l.lassoBegins)
        assertEquals(1, l.strokeBegins)
        assertEquals(1, l.strokeEnds)
    }

    @Test
    fun switchingToTransformAfterALassoRoutesTheFingerToTheFrame() {
        val l = Recorder()
        val a = GestureArbiter(l)
        a.interaction = InteractionMode.SELECT
        a.finger(TouchAction.DOWN, 1, 100.0, 200f, 300f)
        a.finger(TouchAction.UP, 1, 150.0, 200f, 300f)
        a.interaction = InteractionMode.TRANSFORM
        a.finger(TouchAction.DOWN, 1, 300.0, 200f, 300f)
        a.finger(TouchAction.MOVE, 1, 320.0, 230f, 330f)
        a.finger(TouchAction.UP, 1, 340.0, 230f, 330f)
        assertEquals(1, l.xformDowns)
        assertEquals(1, l.xformMoves)
        assertEquals(1, l.xformEnds)
        assertEquals(0, l.strokeBegins)
        a.interaction = InteractionMode.SELECT
        a.finger(TouchAction.DOWN, 1, 500.0, 200f, 300f)
        assertEquals(2, l.lassoBegins)
    }

    @Test
    fun oneFingerInTransformModeMovesTheSelectionNotTheView() {
        val l = Recorder()
        val a = GestureArbiter(l)
        a.interaction = InteractionMode.TRANSFORM
        a.finger(TouchAction.DOWN, 1, 100.0, 200f, 300f)
        a.finger(TouchAction.MOVE, 1, 120.0, 260f, 340f)
        a.finger(TouchAction.UP, 1, 140.0, 260f, 340f)
        assertEquals(1, l.xformDowns)
        assertEquals(1, l.xformMoves)
        assertEquals(1, l.xformEnds)
        assertEquals(0, l.strokeBegins)
        assertNull(l.lastViewTransform)
    }

    @Test
    fun twoFingersInTransformModeTransformTheSelectionAndLeaveTheViewAlone() {
        val l = Recorder()
        val a = GestureArbiter(l)
        a.interaction = InteractionMode.TRANSFORM
        a.finger(TouchAction.DOWN, 1, 100.0, 200f, 300f)
        a.finger(TouchAction.POINTER_DOWN, 2, 150.0, 200f, 300f, 400f, 300f)
        assertEquals(1, l.xformEnds)
        a.finger(TouchAction.MOVE, 2, 180.0, 150f, 300f, 450f, 300f)
        a.finger(TouchAction.MOVE, 2, 210.0, 100f, 300f, 500f, 300f)
        assertEquals(2, l.pinches)
        assertTrue(l.lastScaleFactor > 1f)
        assertNull("la vue ne doit pas bouger", l.lastViewTransform)
        a.finger(TouchAction.POINTER_UP, 2, 300.0, 100f, 300f, 500f, 300f)
        a.finger(TouchAction.UP, 1, 310.0, 100f, 300f)
        assertEquals(0, l.undos)
        assertEquals(0, l.cancelRequests)
    }

    @Test
    fun twoAndThreeFingerTapsCancelTheTransformationInsteadOfUndoRedo() {
        val l = Recorder()
        val a = GestureArbiter(l)
        a.interaction = InteractionMode.TRANSFORM
        // Tape à deux doigts.
        a.finger(TouchAction.DOWN, 1, 100.0, 200f, 300f)
        a.finger(TouchAction.POINTER_DOWN, 2, 115.0, 200f, 300f, 350f, 300f)
        a.finger(TouchAction.POINTER_UP, 2, 190.0, 200f, 300f, 350f, 300f)
        a.finger(TouchAction.UP, 1, 200.0, 200f, 300f)
        assertEquals(1, l.cancelRequests)
        // Tape à trois doigts.
        a.finger(TouchAction.DOWN, 1, 1000.0, 200f, 300f)
        a.finger(TouchAction.POINTER_DOWN, 2, 1015.0, 200f, 300f, 350f, 300f)
        a.finger(TouchAction.POINTER_DOWN, 3, 1030.0, 200f, 300f, 350f, 300f)
        a.finger(TouchAction.POINTER_UP, 3, 1090.0, 200f, 300f, 350f, 300f)
        a.finger(TouchAction.POINTER_UP, 2, 1100.0, 200f, 300f, 350f, 300f)
        a.finger(TouchAction.UP, 1, 1110.0, 200f, 300f)
        assertEquals(2, l.cancelRequests)
        assertEquals(0, l.undos)
        assertEquals(0, l.redos)
    }

    @Test
    fun twoFingerTapStillUndoesOutsideTheTransformation() {
        val l = Recorder()
        val a = GestureArbiter(l)
        a.interaction = InteractionMode.SELECT
        a.finger(TouchAction.DOWN, 1, 100.0, 200f, 300f)
        a.finger(TouchAction.POINTER_DOWN, 2, 115.0, 200f, 300f, 350f, 300f)
        a.finger(TouchAction.POINTER_UP, 2, 190.0, 200f, 300f, 350f, 300f)
        a.finger(TouchAction.UP, 1, 200.0, 200f, 300f)
        assertEquals(1, l.undos)
        assertEquals(0, l.cancelRequests)
    }

    @Test
    fun longPressOnAHandleEnablesFreeScaling() {
        val l = Recorder()
        val a = GestureArbiter(l)
        a.interaction = InteractionMode.TRANSFORM
        a.finger(TouchAction.DOWN, 1, 100.0, 200f, 300f)
        assertTrue(a.onLongPressTimeout(100.0 + a.longPressMs + 5.0))
        assertEquals(1, l.xformLongPresses)
        // Une seule fois par toucher.
        assertTrue(!a.onLongPressTimeout(100.0 + a.longPressMs + 50.0))
    }

    @Test
    fun aFingerThatSlidesIsNotALongPress() {
        val l = Recorder()
        val a = GestureArbiter(l)
        a.interaction = InteractionMode.TRANSFORM
        a.finger(TouchAction.DOWN, 1, 100.0, 200f, 300f)
        a.finger(TouchAction.MOVE, 1, 200.0, 320f, 300f)
        assertTrue(!a.onLongPressTimeout(100.0 + a.longPressMs + 5.0))
        assertEquals(0, l.xformLongPresses)
    }

    @Test
    fun stylusDrawsTheLassoAndAFingerLandingDuringItIsIgnored() {
        val l = Recorder()
        val a = GestureArbiter(l)
        a.interaction = InteractionMode.SELECT
        a.onTouchEvent(TouchAction.DOWN, 1, 100.0, PointerTool.STYLUS, 200f, 300f)
        a.onTouchEvent(TouchAction.POINTER_DOWN, 2, 120.0, PointerTool.STYLUS, 200f, 300f, sx1 = 400f, sy1 = 300f, secondaryTool = PointerTool.FINGER)
        assertEquals(0, l.lassoCancels)
        a.onTouchEvent(TouchAction.UP, 1, 200.0, PointerTool.STYLUS, 220f, 320f)
        assertEquals(1, l.lassoEnds)
    }

    @Test
    fun palmIsRejectedInSelectionMode() {
        val l = Recorder()
        val a = GestureArbiter(l)
        a.interaction = InteractionMode.SELECT
        a.onTouchEvent(TouchAction.DOWN, 1, 100.0, PointerTool.FINGER, 200f, 300f, touchMajor0 = 400f)
        assertEquals(0, l.lassoBegins)
    }

    @Test
    fun isLassoingIsTrueOnlyWhileAContourIsBeingTraced() {
        val l = Recorder()
        val a = GestureArbiter(l)
        assertTrue(!a.isLassoing)
        a.interaction = InteractionMode.SELECT
        a.finger(TouchAction.DOWN, 1, 100.0, 200f, 300f)
        assertTrue(a.isLassoing)
        a.finger(TouchAction.UP, 1, 150.0, 200f, 300f)
        assertTrue(!a.isLassoing)
        a.finger(TouchAction.DOWN, 1, 300.0, 200f, 300f)
        a.finger(TouchAction.POINTER_DOWN, 2, 320.0, 200f, 300f, 400f, 300f)
        assertTrue(!a.isLassoing)
    }
}
