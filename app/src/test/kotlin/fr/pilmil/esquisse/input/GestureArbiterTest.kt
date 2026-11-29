package fr.pilmil.esquisse.input

import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test
import kotlin.math.PI

class GestureArbiterTest {

    private class RecordingListener : GestureArbiter.Listener {
        var begins = 0
        var moves = 0
        var ends = 0
        var cancels = 0
        var undos = 0
        var redos = 0
        var resets = 0
        var lastTransform: ViewTransform? = null

        override fun onStrokeBegin(
            sx: Float,
            sy: Float,
            tMs: Double,
            pressure: Float,
            touchMajor: Float,
            tilt: Float,
            orientation: Float,
            isEraser: Boolean,
        ) {
            begins++
        }

        override fun onStrokeMove() {
            moves++
        }

        override fun onStrokeEnd() {
            ends++
        }

        override fun onStrokeCancel() {
            cancels++
        }

        override fun onTransformChanged(transform: ViewTransform) {
            lastTransform = transform
        }

        override fun onUndo() {
            undos++
        }

        override fun onRedo() {
            redos++
        }

        override fun onResetView() {
            resets++
        }
    }

    @Test
    fun secondFingerAt20MsCancelsProvisionalStroke() {
        val listener = RecordingListener()
        val arbiter = GestureArbiter(listener)

        arbiter.onTouchEvent(TouchAction.DOWN, 1, 100.0, PointerTool.FINGER, 200f, 300f)
        arbiter.onTouchEvent(TouchAction.MOVE, 1, 110.0, PointerTool.FINGER, 205f, 305f)
        arbiter.onTouchEvent(
            TouchAction.POINTER_DOWN,
            2,
            120.0,
            PointerTool.FINGER,
            205f,
            305f,
            sx1 = 400f,
            sy1 = 300f,
        )

        assertEquals(1, listener.begins)
        assertEquals(1, listener.cancels)
        assertEquals(0, listener.ends)
    }

    @Test
    fun secondFingerAt80MsKeepsStroke() {
        val listener = RecordingListener()
        val arbiter = GestureArbiter(listener)

        arbiter.onTouchEvent(TouchAction.DOWN, 1, 100.0, PointerTool.FINGER, 200f, 300f)
        arbiter.onTouchEvent(TouchAction.MOVE, 1, 140.0, PointerTool.FINGER, 250f, 320f)
        arbiter.onTouchEvent(
            TouchAction.POINTER_DOWN,
            2,
            180.0,
            PointerTool.FINGER,
            250f,
            320f,
            sx1 = 500f,
            sy1 = 320f,
        )

        assertEquals(1, listener.begins)
        assertEquals(0, listener.cancels)
        assertEquals(1, listener.ends)
    }

    @Test
    fun twoFingerQuickTapTriggersUndo() {
        val listener = RecordingListener()
        val arbiter = GestureArbiter(listener)

        arbiter.onTouchEvent(TouchAction.DOWN, 1, 100.0, PointerTool.FINGER, 200f, 300f)
        arbiter.onTouchEvent(
            TouchAction.POINTER_DOWN,
            2,
            120.0,
            PointerTool.FINGER,
            200f,
            300f,
            sx1 = 350f,
            sy1 = 300f,
        )
        arbiter.onTouchEvent(
            TouchAction.POINTER_UP,
            2,
            190.0,
            PointerTool.FINGER,
            200f,
            300f,
            sx1 = 350f,
            sy1 = 300f,
        )
        arbiter.onTouchEvent(TouchAction.UP, 1, 200.0, PointerTool.FINGER, 200f, 300f)

        assertEquals(1, listener.cancels)
        assertEquals(1, listener.undos)
        assertEquals(0, listener.redos)
    }

    @Test
    fun threeFingerQuickTapTriggersRedo() {
        val listener = RecordingListener()
        val arbiter = GestureArbiter(listener)

        arbiter.onTouchEvent(TouchAction.DOWN, 1, 100.0, PointerTool.FINGER, 200f, 300f)
        arbiter.onTouchEvent(
            TouchAction.POINTER_DOWN,
            2,
            115.0,
            PointerTool.FINGER,
            200f,
            300f,
            sx1 = 350f,
            sy1 = 300f,
        )
        arbiter.onTouchEvent(
            TouchAction.POINTER_DOWN,
            3,
            130.0,
            PointerTool.FINGER,
            200f,
            300f,
            sx1 = 350f,
            sy1 = 300f,
        )
        arbiter.onTouchEvent(
            TouchAction.POINTER_UP,
            3,
            190.0,
            PointerTool.FINGER,
            200f,
            300f,
            sx1 = 350f,
            sy1 = 300f,
        )
        arbiter.onTouchEvent(
            TouchAction.POINTER_UP,
            2,
            205.0,
            PointerTool.FINGER,
            200f,
            300f,
            sx1 = 350f,
            sy1 = 300f,
        )
        arbiter.onTouchEvent(TouchAction.UP, 1, 220.0, PointerTool.FINGER, 200f, 300f)

        assertEquals(1, listener.cancels)
        assertEquals(0, listener.undos)
        assertEquals(1, listener.redos)
    }

    @Test
    fun twoFingerPinchZoomsRotatesAndRapidDoublePinchResetsView() {
        val listener = RecordingListener()
        val arbiter = GestureArbiter(listener, initialTransform = ViewTransform(zoom = 1f))

        // Premier pincement rapide (écart 100 -> 200)
        arbiter.onTouchEvent(TouchAction.DOWN, 1, 100.0, PointerTool.FINGER, 400f, 400f)
        arbiter.onTouchEvent(
            TouchAction.POINTER_DOWN,
            2,
            115.0,
            PointerTool.FINGER,
            400f,
            400f,
            sx1 = 500f,
            sy1 = 400f,
        )
        arbiter.onTouchEvent(
            TouchAction.MOVE,
            2,
            160.0,
            PointerTool.FINGER,
            350f,
            400f,
            sx1 = 550f,
            sy1 = 450f,
        )
        arbiter.onTouchEvent(TouchAction.UP, 1, 220.0, PointerTool.FINGER, 350f, 400f)

        val afterFirst = listener.lastTransform
        assertTrue(afterFirst != null && afterFirst.zoom > 1.5f)
        assertTrue(afterFirst != null && afterFirst.rotationRad > 0f && afterFirst.rotationRad < PI.toFloat())
        assertEquals(0, listener.undos)
        assertEquals(0, listener.resets)

        // Deuxième pincement rapide dans la fenêtre de 500 ms
        arbiter.onTouchEvent(TouchAction.DOWN, 1, 350.0, PointerTool.FINGER, 350f, 400f)
        arbiter.onTouchEvent(
            TouchAction.POINTER_DOWN,
            2,
            365.0,
            PointerTool.FINGER,
            350f,
            400f,
            sx1 = 550f,
            sy1 = 400f,
        )
        arbiter.onTouchEvent(
            TouchAction.MOVE,
            2,
            410.0,
            PointerTool.FINGER,
            400f,
            400f,
            sx1 = 500f,
            sy1 = 400f,
        )
        arbiter.onTouchEvent(TouchAction.UP, 1, 450.0, PointerTool.FINGER, 400f, 400f)

        assertEquals(1, listener.resets)
    }
}
