package fr.pilmil.esquisse.input

import android.view.MotionEvent
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class MotionEventConverterTest {

    private class RecordingListener : GestureArbiter.Listener {
        var begins = 0
        var moves = 0
        var ends = 0
        var cancels = 0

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

        override fun onTransformChanged(transform: ViewTransform) = Unit
        override fun onUndo() = Unit
        override fun onRedo() = Unit
        override fun onResetView() = Unit
    }

    @Test
    fun `toTouchAction maps standard actions`() {
        assertEquals(TouchAction.DOWN, MotionEventConverter.toTouchAction(MotionEvent.ACTION_DOWN))
        assertEquals(TouchAction.POINTER_DOWN, MotionEventConverter.toTouchAction(MotionEvent.ACTION_POINTER_DOWN))
        assertEquals(TouchAction.MOVE, MotionEventConverter.toTouchAction(MotionEvent.ACTION_MOVE))
        assertEquals(TouchAction.POINTER_UP, MotionEventConverter.toTouchAction(MotionEvent.ACTION_POINTER_UP))
        assertEquals(TouchAction.UP, MotionEventConverter.toTouchAction(MotionEvent.ACTION_UP))
        assertEquals(TouchAction.CANCEL, MotionEventConverter.toTouchAction(MotionEvent.ACTION_CANCEL))
        assertNull(MotionEventConverter.toTouchAction(MotionEvent.ACTION_HOVER_MOVE))
    }

    @Test
    fun `toTouchAction maps FLAG_CANCELED on UP and active POINTER_UP to CANCEL`() {
        assertTrue(MotionEventConverter.isCanceled(MotionEvent.FLAG_CANCELED))
        assertFalse(MotionEventConverter.isCanceled(0))

        assertEquals(
            TouchAction.CANCEL,
            MotionEventConverter.toTouchAction(MotionEvent.ACTION_UP, MotionEvent.FLAG_CANCELED),
        )
        assertEquals(
            TouchAction.CANCEL,
            MotionEventConverter.toTouchAction(
                actionMasked = MotionEvent.ACTION_POINTER_UP,
                flags = MotionEvent.FLAG_CANCELED,
                isActivePointer = true,
            ),
        )
        assertEquals(
            TouchAction.POINTER_UP,
            MotionEventConverter.toTouchAction(
                actionMasked = MotionEvent.ACTION_POINTER_UP,
                flags = MotionEvent.FLAG_CANCELED,
                isActivePointer = false,
            ),
        )
        assertEquals(
            TouchAction.POINTER_UP,
            MotionEventConverter.toTouchAction(
                actionMasked = MotionEvent.ACTION_POINTER_UP,
                flags = 0,
                isActivePointer = true,
            ),
        )
    }

    @Test
    fun `canceled active stylus pointer_up cancels stroke instead of ending it`() {
        val listener = RecordingListener()
        val arbiter = GestureArbiter(listener)

        arbiter.onTouchEvent(
            action = MotionEventConverter.toTouchAction(MotionEvent.ACTION_DOWN)!!,
            pointerCount = 1,
            tMs = 0.0,
            primaryTool = PointerTool.STYLUS,
            sx0 = 100f,
            sy0 = 100f,
        )
        arbiter.onTouchEvent(
            action = MotionEventConverter.toTouchAction(MotionEvent.ACTION_MOVE)!!,
            pointerCount = 1,
            tMs = 10.0,
            primaryTool = PointerTool.STYLUS,
            sx0 = 130f,
            sy0 = 120f,
        )
        // Paume posée pendant le tracé au stylet (ignorée par l'arbitre).
        arbiter.onTouchEvent(
            action = MotionEventConverter.toTouchAction(MotionEvent.ACTION_POINTER_DOWN)!!,
            pointerCount = 2,
            tMs = 15.0,
            primaryTool = PointerTool.STYLUS,
            sx0 = 130f,
            sy0 = 120f,
            secondaryTool = PointerTool.FINGER,
        )
        // Le système annule le pointeur stylet actif (FLAG_CANCELED sur ACTION_POINTER_UP).
        val canceledStylusAction = MotionEventConverter.toTouchAction(
            actionMasked = MotionEvent.ACTION_POINTER_UP,
            flags = MotionEvent.FLAG_CANCELED,
            isActivePointer = true,
        )!!
        arbiter.onTouchEvent(
            action = canceledStylusAction,
            pointerCount = 2,
            tMs = 20.0,
            primaryTool = PointerTool.STYLUS,
            sx0 = 130f,
            sy0 = 120f,
            isActiveStrokePointerUp = true,
        )
        // Lever ultérieur de la paume : ne doit ni terminer ni ré-annuler un trait.
        arbiter.onTouchEvent(
            action = MotionEventConverter.toTouchAction(MotionEvent.ACTION_UP)!!,
            pointerCount = 1,
            tMs = 30.0,
            primaryTool = PointerTool.FINGER,
            sx0 = 400f,
            sy0 = 400f,
        )

        assertEquals(1, listener.begins)
        assertEquals(1, listener.cancels)
        assertEquals(0, listener.ends)
    }

    @Test
    fun `canceled secondary palm pointer_up keeps active stylus stroke alive`() {
        val listener = RecordingListener()
        val arbiter = GestureArbiter(listener)

        arbiter.onTouchEvent(
            action = MotionEventConverter.toTouchAction(MotionEvent.ACTION_DOWN)!!,
            pointerCount = 1,
            tMs = 0.0,
            primaryTool = PointerTool.STYLUS,
            sx0 = 100f,
            sy0 = 100f,
        )
        arbiter.onTouchEvent(
            action = MotionEventConverter.toTouchAction(MotionEvent.ACTION_POINTER_DOWN)!!,
            pointerCount = 2,
            tMs = 10.0,
            primaryTool = PointerTool.STYLUS,
            sx0 = 110f,
            sy0 = 100f,
            secondaryTool = PointerTool.FINGER,
        )
        // La paume secondaire est annulée (isActivePointer = false) : le stylet continue.
        val canceledPalmAction = MotionEventConverter.toTouchAction(
            actionMasked = MotionEvent.ACTION_POINTER_UP,
            flags = MotionEvent.FLAG_CANCELED,
            isActivePointer = false,
        )!!
        arbiter.onTouchEvent(
            action = canceledPalmAction,
            pointerCount = 2,
            tMs = 15.0,
            primaryTool = PointerTool.STYLUS,
            sx0 = 110f,
            sy0 = 100f,
            isActiveStrokePointerUp = false,
        )
        arbiter.onTouchEvent(
            action = MotionEventConverter.toTouchAction(MotionEvent.ACTION_MOVE)!!,
            pointerCount = 1,
            tMs = 20.0,
            primaryTool = PointerTool.STYLUS,
            sx0 = 160f,
            sy0 = 140f,
        )
        arbiter.onTouchEvent(
            action = MotionEventConverter.toTouchAction(MotionEvent.ACTION_UP)!!,
            pointerCount = 1,
            tMs = 30.0,
            primaryTool = PointerTool.STYLUS,
            sx0 = 160f,
            sy0 = 140f,
        )

        assertEquals(1, listener.begins)
        assertEquals(1, listener.moves)
        assertEquals(0, listener.cancels)
        assertEquals(1, listener.ends)
    }

    @Test
    fun `canceled ACTION_UP cancels stroke instead of ending it`() {
        val listener = RecordingListener()
        val arbiter = GestureArbiter(listener)

        arbiter.onTouchEvent(
            action = MotionEventConverter.toTouchAction(MotionEvent.ACTION_DOWN)!!,
            pointerCount = 1,
            tMs = 0.0,
            primaryTool = PointerTool.FINGER,
            sx0 = 50f,
            sy0 = 50f,
        )
        arbiter.onTouchEvent(
            action = MotionEventConverter.toTouchAction(MotionEvent.ACTION_UP, MotionEvent.FLAG_CANCELED)!!,
            pointerCount = 1,
            tMs = 20.0,
            primaryTool = PointerTool.FINGER,
            sx0 = 80f,
            sy0 = 80f,
        )

        assertEquals(1, listener.begins)
        assertEquals(1, listener.cancels)
        assertEquals(0, listener.ends)
    }

    @Test
    fun `normal active stylus pointer_up without FLAG_CANCELED still ends stroke`() {
        val listener = RecordingListener()
        val arbiter = GestureArbiter(listener)

        arbiter.onTouchEvent(
            action = MotionEventConverter.toTouchAction(MotionEvent.ACTION_DOWN)!!,
            pointerCount = 1,
            tMs = 0.0,
            primaryTool = PointerTool.STYLUS,
            sx0 = 10f,
            sy0 = 10f,
        )
        arbiter.onTouchEvent(
            action = MotionEventConverter.toTouchAction(MotionEvent.ACTION_POINTER_DOWN)!!,
            pointerCount = 2,
            tMs = 10.0,
            primaryTool = PointerTool.STYLUS,
            sx0 = 20f,
            sy0 = 20f,
            secondaryTool = PointerTool.FINGER,
        )
        arbiter.onTouchEvent(
            action = MotionEventConverter.toTouchAction(
                actionMasked = MotionEvent.ACTION_POINTER_UP,
                flags = 0,
                isActivePointer = true,
            )!!,
            pointerCount = 2,
            tMs = 20.0,
            primaryTool = PointerTool.STYLUS,
            sx0 = 20f,
            sy0 = 20f,
            isActiveStrokePointerUp = true,
        )

        assertEquals(1, listener.begins)
        assertEquals(0, listener.cancels)
        assertEquals(1, listener.ends)
    }
}
