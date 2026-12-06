package fr.pilmil.esquisse.input

import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test
import kotlin.math.PI

class GestureArbiterTest {

    private class RecordingListener : GestureArbiter.Listener {
        var begins = 0
        var lastIsEraser = false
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
            lastIsEraser = isEraser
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
    fun reservedEdgeDoesNotStartAStrokeAndStillAllowsAPinch() {
        val listener = RecordingListener()
        val arbiter = GestureArbiter(listener = listener)
        arbiter.onTouchEvent(TouchAction.DOWN, 1, 0.0, PointerTool.FINGER, 14f, 100f, reserveForEdgeSwipe = true)
        arbiter.onTouchEvent(TouchAction.POINTER_DOWN, 2, 30.0, PointerTool.FINGER, 14f, 100f, sx1 = 90f, sy1 = 100f)
        arbiter.onTouchEvent(TouchAction.MOVE, 2, 70.0, PointerTool.FINGER, 14f, 100f, sx1 = 130f, sy1 = 100f)
        assertEquals(0, listener.begins)
        assertTrue(checkNotNull(listener.lastTransform).zoom > 1f)
    }

    @Test
    fun quickSwipeDoesNotAlsoRedoWhenTheFingersLift() {
        val listener = RecordingListener()
        val arbiter = GestureArbiter(listener = listener)
        arbiter.onTouchEvent(TouchAction.DOWN, 1, 0.0, PointerTool.FINGER, 200f, 100f)
        arbiter.onTouchEvent(TouchAction.POINTER_DOWN, 2, 20.0, PointerTool.FINGER, 200f, 100f, sx1 = 250f, sy1 = 100f)
        arbiter.onTouchEvent(TouchAction.POINTER_DOWN, 3, 40.0, PointerTool.FINGER, 200f, 100f, sx1 = 250f, sy1 = 100f)
        arbiter.onTouchEvent(TouchAction.UP, 1, 150.0, PointerTool.FINGER, 70f, 100f, quickGestureConsumed = true)
        assertEquals(0, listener.redos)
        assertEquals(0, listener.undos)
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
    fun doublePinchWithQuickPinchResetDisabledDoesNotResetView() {
        val listener = RecordingListener()
        // allowQuickPinchReset est false par défaut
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

        // Deuxième pincement rapide dans la fenêtre de 500 ms : zoome normalement, pas de reset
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

        val afterSecond = listener.lastTransform
        assertTrue(afterSecond != null)
        assertEquals(0, listener.resets)
    }

    @Test
    fun doublePinchWithQuickPinchResetEnabledResetsView() {
        val listener = RecordingListener()
        val arbiter = GestureArbiter(
            listener,
            initialTransform = ViewTransform(zoom = 1f),
            allowQuickPinchReset = true,
        )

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

        assertEquals(0, listener.resets)

        // Deuxième pincement rapide dans la fenêtre de 500 ms : déclenche onResetView()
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

    @Test
    fun dynamicToggleOfAllowQuickPinchReset() {
        val listener = RecordingListener()
        val arbiter = GestureArbiter(listener, initialTransform = ViewTransform(zoom = 1f))
        assertEquals(false, arbiter.allowQuickPinchReset)

        arbiter.allowQuickPinchReset = true
        assertEquals(true, arbiter.allowQuickPinchReset)
    }

    @Test
    fun palmTouchMajorExceedingThresholdIsRejectedAtDownAndMove() {
        val listener = RecordingListener()
        val thresholdPx = GestureArbiter.mmToPx(3.5f, 224f)
        assertTrue(thresholdPx in 28f..34f)
        val arbiter = GestureArbiter(listener, palmTouchMajorPx = thresholdPx)
        val events = mutableListOf<GestureEvent>()
        arbiter.gestureEventObserver = { events.add(it) }

        // Contact paume au DOWN : ignoré sans commencer de trait
        arbiter.onTouchEvent(
            TouchAction.DOWN,
            1,
            100.0,
            PointerTool.FINGER,
            300f,
            300f,
            touchMajor0 = thresholdPx + 5f,
        )
        arbiter.onTouchEvent(
            TouchAction.MOVE,
            1,
            120.0,
            PointerTool.FINGER,
            320f,
            320f,
            touchMajor0 = thresholdPx + 5f,
        )
        arbiter.onTouchEvent(TouchAction.UP, 1, 140.0, PointerTool.FINGER, 320f, 320f)

        assertEquals(0, listener.begins)
        assertTrue(events.contains(GestureEvent.PalmRejected))

        // Contact normal qui s'aplatit en paume dans les 40 ms : annulé
        arbiter.onTouchEvent(
            TouchAction.DOWN,
            1,
            200.0,
            PointerTool.FINGER,
            300f,
            300f,
            touchMajor0 = thresholdPx - 10f,
        )
        arbiter.onTouchEvent(
            TouchAction.MOVE,
            1,
            215.0,
            PointerTool.FINGER,
            305f,
            305f,
            touchMajor0 = thresholdPx + 2f,
        )
        arbiter.onTouchEvent(TouchAction.UP, 1, 240.0, PointerTool.FINGER, 305f, 305f)

        assertEquals(1, listener.begins)
        assertEquals(1, listener.cancels)
    }

    @Test
    fun defaultPalmThresholdAllowsFingerOnHighDpiPhoneAndRejectsPalm() {
        val listener = RecordingListener()
        val thresholdPx = GestureArbiter.mmToPx(GestureArbiter.DEFAULT_PALM_THRESHOLD_MM, 392f)
        val arbiter = GestureArbiter(listener, palmTouchMajorPx = thresholdPx)
        val fingerMajorPx = GestureArbiter.mmToPx(10f, 392f)

        arbiter.onTouchEvent(
            TouchAction.DOWN,
            1,
            100.0,
            PointerTool.FINGER,
            400f,
            1200f,
            touchMajor0 = fingerMajorPx,
        )
        arbiter.onTouchEvent(
            TouchAction.MOVE,
            1,
            130.0,
            PointerTool.FINGER,
            600f,
            1200f,
            touchMajor0 = fingerMajorPx,
        )
        arbiter.onTouchEvent(TouchAction.UP, 1, 160.0, PointerTool.FINGER, 600f, 1200f)

        assertEquals(1, listener.begins)
        assertEquals(1, listener.ends)
        assertEquals(0, listener.cancels)
    }

    @Test
    fun stylusOnlyModeIgnoresSingleFingerDrawButAllowsGesturesAndStylus() {
        val listener = RecordingListener()
        val arbiter = GestureArbiter(listener, stylusOnly = true)

        // 1 doigt ignoré pour tracer
        arbiter.onTouchEvent(TouchAction.DOWN, 1, 100.0, PointerTool.FINGER, 200f, 200f)
        arbiter.onTouchEvent(TouchAction.MOVE, 1, 120.0, PointerTool.FINGER, 240f, 240f)
        arbiter.onTouchEvent(TouchAction.UP, 1, 140.0, PointerTool.FINGER, 240f, 240f)
        assertEquals(0, listener.begins)

        // 2 doigts : tap annuler + zoom fonctionnent toujours
        arbiter.onTouchEvent(TouchAction.DOWN, 1, 200.0, PointerTool.FINGER, 200f, 200f)
        arbiter.onTouchEvent(
            TouchAction.POINTER_DOWN,
            2,
            210.0,
            PointerTool.FINGER,
            200f,
            200f,
            sx1 = 350f,
            sy1 = 200f,
        )
        arbiter.onTouchEvent(
            TouchAction.POINTER_UP,
            2,
            260.0,
            PointerTool.FINGER,
            200f,
            200f,
            sx1 = 350f,
            sy1 = 200f,
        )
        arbiter.onTouchEvent(TouchAction.UP, 1, 270.0, PointerTool.FINGER, 200f, 200f)
        assertEquals(1, listener.undos)

        // Stylet dessine normalement
        arbiter.onTouchEvent(TouchAction.DOWN, 1, 300.0, PointerTool.STYLUS, 250f, 250f, pressure0 = 0.5f)
        arbiter.onTouchEvent(TouchAction.MOVE, 1, 320.0, PointerTool.STYLUS, 280f, 260f, pressure0 = 0.7f)
        arbiter.onTouchEvent(TouchAction.UP, 1, 340.0, PointerTool.STYLUS, 280f, 260f)
        assertEquals(1, listener.begins)
        assertEquals(1, listener.ends)
        assertEquals(false, listener.lastIsEraser)
    }

    @Test
    fun fingerContactDuringStylusStrokeIsIgnoredAndEraserInputsAreDetected() {
        val listener = RecordingListener()
        val arbiter = GestureArbiter(listener)

        // Tracé au stylet avec paume/doigt posé ensuite : ne doit ni annuler ni passer en multitouch
        arbiter.onTouchEvent(TouchAction.DOWN, 1, 100.0, PointerTool.STYLUS, 200f, 200f, pressure0 = 0.4f)
        arbiter.onTouchEvent(
            TouchAction.POINTER_DOWN,
            2,
            115.0,
            PointerTool.STYLUS,
            200f,
            200f,
            sx1 = 420f,
            sy1 = 300f,
            secondaryTool = PointerTool.FINGER,
        )
        arbiter.onTouchEvent(TouchAction.MOVE, 2, 130.0, PointerTool.STYLUS, 240f, 220f, pressure0 = 0.6f)
        arbiter.onTouchEvent(
            TouchAction.POINTER_UP,
            2,
            150.0,
            PointerTool.STYLUS,
            240f,
            220f,
            isActiveStrokePointerUp = true,
        )
        arbiter.onTouchEvent(TouchAction.UP, 1, 180.0, PointerTool.FINGER, 420f, 300f)

        assertEquals(1, listener.begins)
        assertEquals(1, listener.moves)
        assertEquals(1, listener.ends)
        assertEquals(0, listener.cancels)
        assertEquals(0, listener.undos)

        // Gomme arrière et bouton primaire du stylet maintenu
        arbiter.onTouchEvent(TouchAction.DOWN, 1, 200.0, PointerTool.ERASER, 100f, 100f)
        arbiter.onTouchEvent(TouchAction.UP, 1, 240.0, PointerTool.ERASER, 100f, 100f)
        assertEquals(true, listener.lastIsEraser)

        arbiter.onTouchEvent(
            TouchAction.DOWN,
            1,
            300.0,
            PointerTool.STYLUS,
            100f,
            100f,
            isStylusPrimaryButton = true,
        )
        arbiter.onTouchEvent(TouchAction.UP, 1, 340.0, PointerTool.STYLUS, 100f, 100f)
        assertEquals(true, listener.lastIsEraser)
    }

    @Test
    fun disablingUndoRedoGesturesBlocksTwoAndThreeFingerTaps() {
        val listener = RecordingListener()
        val arbiter = GestureArbiter(listener, allowUndoRedoGestures = false)

        arbiter.onTouchEvent(TouchAction.DOWN, 1, 100.0, PointerTool.FINGER, 200f, 200f)
        arbiter.onTouchEvent(
            TouchAction.POINTER_DOWN,
            2,
            115.0,
            PointerTool.FINGER,
            200f,
            200f,
            sx1 = 350f,
            sy1 = 200f,
        )
        arbiter.onTouchEvent(TouchAction.UP, 1, 160.0, PointerTool.FINGER, 200f, 200f)

        assertEquals(0, listener.undos)
        assertEquals(0, listener.redos)
    }
}
