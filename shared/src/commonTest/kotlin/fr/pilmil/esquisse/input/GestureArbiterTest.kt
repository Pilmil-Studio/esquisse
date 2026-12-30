package fr.pilmil.esquisse.input

import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertFalse
import kotlin.test.assertTrue

private class RecordingListener : GestureArbiter.Listener {
    val events = ArrayList<String>()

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
        events += "begin:$isEraser"
    }

    override fun onStrokeMove() {
        events += "move"
    }

    override fun onStrokeEnd() {
        events += "end"
    }

    override fun onStrokeCancel() {
        events += "cancel"
    }

    override fun onTransformChanged(transform: ViewTransform) {
        events += "transform"
    }

    override fun onUndo() {
        events += "undo"
    }

    override fun onRedo() {
        events += "redo"
    }

    override fun onResetView() {
        events += "reset"
    }

    override fun onPickerBegin(sx: Float, sy: Float) {
        events += "pickerBegin"
    }

    override fun onPickerEnd(sx: Float, sy: Float) {
        events += "pickerEnd"
    }

    override fun onLassoBegin(sx: Float, sy: Float) {
        events += "lassoBegin"
    }

    override fun onLassoEnd() {
        events += "lassoEnd"
    }
}

class GestureArbiterTest {
    @Test
    fun singleStrokeLifecycle() {
        val listener = RecordingListener()
        val arbiter = GestureArbiter(listener)
        arbiter.onTouchEvent(TouchAction.DOWN, 1, 100.0, PointerTool.STYLUS, 50f, 60f, pressure0 = 0.5f)
        assertTrue(arbiter.isDrawingStroke)
        arbiter.onTouchEvent(TouchAction.MOVE, 1, 116.0, PointerTool.STYLUS, 60f, 70f, pressure0 = 0.6f)
        arbiter.onTouchEvent(TouchAction.UP, 1, 132.0, PointerTool.STYLUS, 65f, 75f)
        assertFalse(arbiter.isDrawingStroke)
        assertEquals(listOf("begin:false", "move", "end"), listener.events)
    }

    @Test
    fun twoFingerTapTriggersUndoAndCancelsShortStroke() {
        val listener = RecordingListener()
        val arbiter = GestureArbiter(listener)
        arbiter.onTouchEvent(TouchAction.DOWN, 1, 100.0, PointerTool.FINGER, 100f, 100f)
        arbiter.onTouchEvent(
            TouchAction.POINTER_DOWN,
            2,
            115.0,
            PointerTool.FINGER,
            100f,
            100f,
            sx1 = 200f,
            sy1 = 100f,
        )
        arbiter.onTouchEvent(TouchAction.POINTER_UP, 2, 160.0, PointerTool.FINGER, 100f, 100f, sx1 = 200f, sy1 = 100f)
        arbiter.onTouchEvent(TouchAction.UP, 1, 170.0, PointerTool.FINGER, 100f, 100f)
        assertEquals(listOf("begin:false", "cancel", "undo"), listener.events)
    }

    @Test
    fun palmAndFingerDuringStylusAreRejected() {
        val listener = RecordingListener()
        val arbiter = GestureArbiter(listener, palmTouchMajorPx = 120f)
        arbiter.onTouchEvent(TouchAction.DOWN, 1, 10.0, PointerTool.FINGER, 50f, 50f, touchMajor0 = 150f)
        assertTrue(listener.events.isEmpty())

        arbiter.onTouchEvent(TouchAction.DOWN, 1, 50.0, PointerTool.STYLUS, 80f, 80f)
        arbiter.onTouchEvent(
            TouchAction.POINTER_DOWN,
            2,
            60.0,
            PointerTool.FINGER,
            80f,
            80f,
            sx1 = 250f,
            sy1 = 250f,
            secondaryTool = PointerTool.FINGER,
        )
        assertTrue(arbiter.isDrawingStroke)
        assertEquals(listOf("begin:false"), listener.events)
    }

    @Test
    fun stationaryContactThatSpreadsDuringProvisionalStrokeIsCanceled() {
        val listener = RecordingListener()
        val arbiter = GestureArbiter(listener, palmTouchMajorPx = 120f, usePalmContactGrowth = true)
        arbiter.onTouchEvent(TouchAction.DOWN, 1, 0.0, PointerTool.FINGER, 50f, 50f, touchMajor0 = 66f)
        arbiter.onTouchEvent(TouchAction.MOVE, 1, 16.0, PointerTool.FINGER, 52f, 50f, touchMajor0 = 104f)
        arbiter.onTouchEvent(TouchAction.UP, 1, 30.0, PointerTool.FINGER, 52f, 50f)

        assertEquals(listOf("begin:false", "cancel"), listener.events)
        assertFalse(arbiter.isDrawingStroke)
    }

    @Test
    fun movingFingerCanReturnToItsOriginWithALargerContact() {
        val listener = RecordingListener()
        val arbiter = GestureArbiter(listener, palmTouchMajorPx = 120f, usePalmContactGrowth = true)
        arbiter.onTouchEvent(TouchAction.DOWN, 1, 0.0, PointerTool.FINGER, 50f, 50f, touchMajor0 = 66f)
        arbiter.onTouchEvent(TouchAction.MOVE, 1, 12.0, PointerTool.FINGER, 70f, 50f)
        arbiter.onTouchEvent(TouchAction.MOVE, 1, 24.0, PointerTool.FINGER, 50f, 50f, touchMajor0 = 104f)
        arbiter.onTouchEvent(TouchAction.UP, 1, 36.0, PointerTool.FINGER, 50f, 50f)

        assertEquals(listOf("begin:false", "move", "move", "end"), listener.events)
    }

    @Test
    fun baselineKeepsDotWithContactGrowthBelowThreshold() {
        val listener = RecordingListener()
        val arbiter = GestureArbiter(listener, palmTouchMajorPx = 120f)
        arbiter.onTouchEvent(TouchAction.DOWN, 1, 0.0, PointerTool.FINGER, 50f, 50f, touchMajor0 = 66f)
        arbiter.onTouchEvent(TouchAction.MOVE, 1, 16.0, PointerTool.FINGER, 52f, 50f, touchMajor0 = 104f)
        arbiter.onTouchEvent(TouchAction.UP, 1, 30.0, PointerTool.FINGER, 52f, 50f)

        assertEquals(listOf("begin:false", "move", "end"), listener.events)
    }

    @Test
    fun contactAboveThresholdStillTriggersRejectionWhileMoving() {
        val listener = RecordingListener()
        val arbiter = GestureArbiter(listener, palmTouchMajorPx = 120f, usePalmContactGrowth = true)
        arbiter.onTouchEvent(TouchAction.DOWN, 1, 0.0, PointerTool.FINGER, 50f, 50f, touchMajor0 = 66f)
        arbiter.onTouchEvent(TouchAction.MOVE, 1, 16.0, PointerTool.FINGER, 75f, 50f, touchMajor0 = 200f)
        arbiter.onTouchEvent(TouchAction.UP, 1, 30.0, PointerTool.FINGER, 75f, 50f)
        arbiter.onTouchEvent(TouchAction.DOWN, 1, 60.0, PointerTool.FINGER, 50f, 50f, touchMajor0 = 66f)
        arbiter.onTouchEvent(TouchAction.MOVE, 1, 110.0, PointerTool.FINGER, 95f, 50f, touchMajor0 = 200f)
        arbiter.onTouchEvent(TouchAction.UP, 1, 125.0, PointerTool.FINGER, 95f, 50f)

        assertEquals(listOf("begin:false", "cancel", "begin:false", "end"), listener.events)
    }

    @Test
    fun longPressTriggersPickerAndSelectModeDrawsLasso() {
        val listener = RecordingListener()
        val arbiter = GestureArbiter(listener)
        arbiter.onTouchEvent(TouchAction.DOWN, 1, 0.0, PointerTool.FINGER, 100f, 100f)
        assertTrue(arbiter.onLongPressTimeout(500.0))
        assertTrue(arbiter.isPicking)
        arbiter.onTouchEvent(TouchAction.UP, 1, 520.0, PointerTool.FINGER, 100f, 100f)
        assertEquals(listOf("begin:false", "cancel", "pickerBegin", "pickerEnd"), listener.events)

        listener.events.clear()
        arbiter.interaction = InteractionMode.SELECT
        arbiter.onTouchEvent(TouchAction.DOWN, 1, 600.0, PointerTool.FINGER, 10f, 10f)
        assertTrue(arbiter.isLassoing)
        arbiter.onTouchEvent(TouchAction.UP, 1, 650.0, PointerTool.FINGER, 30f, 30f)
        assertEquals(listOf("lassoBegin", "lassoEnd"), listener.events)
    }
}
