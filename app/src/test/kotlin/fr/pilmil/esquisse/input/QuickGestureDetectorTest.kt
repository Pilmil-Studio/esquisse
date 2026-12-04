package fr.pilmil.esquisse.input

import fr.pilmil.esquisse.prefs.QuickGesture
import fr.pilmil.esquisse.prefs.QuickMenuAction
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

class QuickGestureDetectorTest {

    private val seen = mutableListOf<QuickGesture>()
    private val d = QuickGestureDetector(dpToPx = 2f) { seen += it }

    @Test
    fun fourFingerTapFires() {
        d.onEvent(0.0, 1, 100f, 100f, false)
        d.onEvent(20.0, 2, 110f, 100f, false)
        d.onEvent(30.0, 3, 120f, 100f, false)
        d.onEvent(40.0, 4, 130f, 100f, false)
        d.onEvent(200.0, 3, 130f, 101f, false)
        d.onEvent(210.0, 0, 0f, 0f, true)
        assertEquals(listOf(QuickGesture.FOUR_FINGER_TAP), seen)
    }

    @Test
    fun slowOrMovingFourFingersDoNotFire() {
        d.onEvent(0.0, 4, 100f, 100f, false)
        d.onEvent(600.0, 0, 0f, 0f, true)
        d.onEvent(1000.0, 4, 100f, 100f, false)
        d.onEvent(1100.0, 4, 300f, 100f, false)
        d.onEvent(1150.0, 0, 0f, 0f, true)
        assertTrue(seen.isEmpty())
    }

    @Test
    fun threeFingerSwipeDownFiresOnce() {
        d.onEvent(0.0, 3, 200f, 100f, false)
        d.onEvent(100.0, 3, 205f, 200f, false)
        d.onEvent(200.0, 3, 210f, 320f, false)
        d.onEvent(250.0, 3, 210f, 400f, false)
        d.onEvent(300.0, 0, 0f, 0f, true)
        assertEquals(listOf(QuickGesture.THREE_FINGER_SWIPE_DOWN), seen)
    }

    @Test
    fun twoFingerHoldFiresButPinchDoesNot() {
        d.onEvent(0.0, 2, 200f, 200f, false)
        d.tick(400.0)
        assertTrue(seen.isEmpty())
        d.tick(750.0)
        assertEquals(listOf(QuickGesture.TWO_FINGER_LONG_PRESS), seen)
        d.onEvent(800.0, 0, 0f, 0f, true)
        seen.clear()
        d.onEvent(1000.0, 2, 200f, 200f, false)
        d.onEvent(1100.0, 2, 260f, 200f, false)
        d.tick(1800.0)
        assertTrue(seen.isEmpty())
    }

    @Test
    fun horizontalSwipeRepeatsInBothDirectionsAndStopsWhenAFingerLifts() {
        d.onEvent(0.0, 3, 500f, 200f, false)
        d.onEvent(100.0, 3, 250f, 208f, false)
        d.onEvent(900.0, 3, 410f, 208f, false)
        d.onEvent(1000.0, 2, 600f, 208f, false)
        d.onEvent(1100.0, 0, 0f, 0f, true)
        assertEquals(
            listOf(
                QuickGesture.THREE_FINGER_SWIPE_LEFT,
                QuickGesture.THREE_FINGER_SWIPE_LEFT,
                QuickGesture.THREE_FINGER_SWIPE_RIGHT,
            ),
            seen,
        )
    }

    @Test
    fun centeredTwoFingerPinchAndPanDoNotFireQuickGestures() {
        d.onEvent(0.0, 2, 200f, 200f, false, span = 100f)
        d.onEvent(100.0, 2, 200f, 200f, false, span = 180f)
        d.tick(800.0)
        d.onEvent(900.0, 2, 400f, 200f, false, span = 180f)
        d.onEvent(1000.0, 0, 0f, 0f, true)
        assertTrue(seen.isEmpty())
    }

    @Test
    fun edgesOnlyActInwardAndRespectHandednessAndDisabledBindings() {
        val edge = EdgeSwipeDetector(1f, { it != QuickGesture.SWIPE_FROM_BOTTOM }, { seen += it })
        assertTrue(edge.begin(790f, 200f, 800f, 600f, leftHanded = false))
        edge.move(720f, 205f)
        edge.move(600f, 205f)
        assertTrue(edge.begin(12f, 200f, 800f, 600f, leftHanded = true))
        edge.move(90f, 208f)
        assertTrue(edge.begin(790f, 200f, 800f, 600f, leftHanded = true))
        edge.move(780f, 270f)
        edge.move(700f, 270f)
        assertTrue(!edge.begin(400f, 590f, 800f, 600f, leftHanded = false))
        assertTrue(!edge.begin(400f, 200f, 800f, 600f, leftHanded = false))
        assertEquals(listOf(QuickGesture.SWIPE_FROM_LAYERS_EDGE, QuickGesture.SWIPE_FROM_LAYERS_EDGE), seen)
    }

    @Test
    fun bindingsRoundTrip() {
        val map = QuickGesture.DEFAULTS.toMutableMap()
        map[QuickGesture.TWO_FINGER_LONG_PRESS] = QuickMenuAction.SAVE
        map[QuickGesture.FOUR_FINGER_TAP] = null
        assertEquals(map, QuickGesture.decode(QuickGesture.encode(map)))
        assertEquals(QuickGesture.DEFAULTS, QuickGesture.decode(null))
    }
}
