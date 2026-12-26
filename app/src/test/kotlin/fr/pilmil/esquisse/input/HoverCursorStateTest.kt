package fr.pilmil.esquisse.input

import android.view.MotionEvent
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class HoverCursorStateTest {
    @Test
    fun filtersToolTypesToStylusEraserAndMouse() {
        assertTrue(HoverCursorState.isHoverToolType(MotionEvent.TOOL_TYPE_STYLUS))
        assertTrue(HoverCursorState.isHoverToolType(MotionEvent.TOOL_TYPE_ERASER))
        assertTrue(HoverCursorState.isHoverToolType(MotionEvent.TOOL_TYPE_MOUSE))
        assertFalse(HoverCursorState.isHoverToolType(MotionEvent.TOOL_TYPE_FINGER))
        assertFalse(HoverCursorState.isHoverToolType(MotionEvent.TOOL_TYPE_UNKNOWN))
    }

    @Test
    fun radiusScalesWithZoomAndClamps() {
        assertEquals(30f, HoverCursorState.computeHoverCursorRadiusPx(15f, 2f), 1e-4f)
        assertEquals(4f, HoverCursorState.computeHoverCursorRadiusPx(1f, 0.5f, minPx = 4f), 1e-4f)
        assertEquals(200f, HoverCursorState.computeHoverCursorRadiusPx(200f, 3f, maxPx = 200f), 1e-4f)
        assertEquals(6f, HoverCursorState.computeHoverCursorRadiusPx(Float.NaN, 2f, minPx = 6f), 1e-4f)
    }

    @Test
    fun updateAndHideTrackVisibilityAndTick() {
        val state = HoverCursorState()
        assertFalse(state.visible)
        assertEquals(0, state.tick)

        state.update(120f, 240f, MotionEvent.TOOL_TYPE_STYLUS, tilt = 0.4f, orientation = 1.1f)
        assertTrue(state.visible)
        assertFalse(state.isEraser)
        assertEquals(120f, state.screenX, 1e-4f)
        assertEquals(240f, state.screenY, 1e-4f)
        assertEquals(1, state.tick)

        state.update(130f, 250f, MotionEvent.TOOL_TYPE_ERASER)
        assertTrue(state.isEraser)
        assertEquals(2, state.tick)

        state.update(130f, 250f, MotionEvent.TOOL_TYPE_FINGER)
        assertFalse(state.visible)
        assertEquals(3, state.tick)

        // Masquer à nouveau n'incrémente pas inutilement tick.
        state.hide()
        assertEquals(3, state.tick)
    }
}
