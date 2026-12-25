package fr.pilmil.esquisse.input

import kotlin.math.PI
import kotlin.math.abs
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertTrue

class ViewTransformTest {
    @Test
    fun screenAndCanvasTransformsInvertCleanly() {
        val vt = ViewTransform(panX = 120f, panY = -45f, zoom = 2.5f, rotationRad = (PI / 6.0).toFloat())
        val screen = vt.canvasToScreen(400f, 300f)
        val back = vt.screenToCanvas(screen.x, screen.y)
        assertTrue(abs(back.x - 400f) < 1e-3f)
        assertTrue(abs(back.y - 300f) < 1e-3f)

        val c2s = vt.canvasToScreenMatrix()
        val s2c = vt.screenToCanvasMatrix()
        val prod = FloatArray(9)
        ViewTransform.multiply3x3(c2s, s2c, prod)
        val expected = floatArrayOf(1f, 0f, 0f, 0f, 1f, 0f, 0f, 0f, 1f)
        for (i in 0 until 9) {
            assertTrue(abs(prod[i] - expected[i]) < 1e-4f, "index $i: ${prod[i]}")
        }
    }

    @Test
    fun fitToScreenCentersCanvasWithinMargins() {
        val vt = ViewTransform.fitToScreen(
            canvasWidth = 2000,
            canvasHeight = 1000,
            viewWidth = 1000,
            viewHeight = 1000,
            marginRatio = 0.9f,
        )
        assertTrue(abs(vt.zoom - 0.45f) < 1e-5f)
        val center = vt.canvasToScreen(1000f, 500f)
        assertTrue(abs(center.x - 500f) < 1e-3f)
        assertTrue(abs(center.y - 500f) < 1e-3f)
    }

    @Test
    fun twoFingerGesturePreservesAnchorPoint() {
        val vt = ViewTransform(panX = 50f, panY = 80f, zoom = 1.5f, rotationRad = 0.2f)
        val anchorBefore = vt.screenToCanvas(300f, 400f)
        val updated = vt.applyTwoFingerGesture(
            prevMidX = 300f,
            prevMidY = 400f,
            midX = 350f,
            midY = 440f,
            scaleFactor = 1.4f,
            deltaAngleRad = 0.35f,
        )
        val screenAfter = updated.canvasToScreen(anchorBefore.x, anchorBefore.y)
        assertTrue(abs(screenAfter.x - 350f) < 1e-2f)
        assertTrue(abs(screenAfter.y - 440f) < 1e-2f)
    }

    @Test
    fun clampedRespectsZoomBounds() {
        assertEquals(ViewTransform.MIN_ZOOM, ViewTransform(zoom = 0.01f).clamped().zoom)
        assertEquals(ViewTransform.MAX_ZOOM, ViewTransform(zoom = 99f).clamped().zoom)
    }
}
