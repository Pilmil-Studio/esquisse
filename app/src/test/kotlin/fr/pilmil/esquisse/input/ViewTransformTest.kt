package fr.pilmil.esquisse.input

import org.junit.Assert.assertEquals
import org.junit.Test
import kotlin.math.PI

class ViewTransformTest {

    @Test
    fun roundTripCanvasToScreenToCanvasMatchesOriginalPoint() {
        val transform = ViewTransform(
            panX = 145.5f,
            panY = -72.25f,
            zoom = 2.35f,
            rotationRad = (PI / 3.0).toFloat(),
        )
        val cx = 812.4f
        val cy = 537.9f

        val screen = transform.canvasToScreen(cx, cy)
        val back = transform.screenToCanvas(screen.x, screen.y)

        assertEquals(cx, back.x, 1e-3f)
        assertEquals(cy, back.y, 1e-3f)
    }

    @Test
    fun matricesAreExactInverses() {
        val transform = ViewTransform(
            panX = -320f,
            panY = 480f,
            zoom = 0.65f,
            rotationRad = -1.2f,
        )
        val c2s = transform.canvasToScreenMatrix()
        val s2c = transform.screenToCanvasMatrix()
        val product = FloatArray(9)
        ViewTransform.multiply3x3(s2c, c2s, product)

        val expected = floatArrayOf(
            1f, 0f, 0f,
            0f, 1f, 0f,
            0f, 0f, 1f,
        )
        for (i in 0 until 9) {
            assertEquals(expected[i], product[i], 1e-4f)
        }
    }

    @Test
    fun zoomIsClampedToValidBounds() {
        val base = ViewTransform(zoom = 1f)
        val zoomedOut = base.applyTwoFingerGesture(100f, 100f, 100f, 100f, 0.01f, 0f)
        val zoomedIn = base.applyTwoFingerGesture(100f, 100f, 100f, 100f, 100f, 0f)

        assertEquals(ViewTransform.MIN_ZOOM, zoomedOut.zoom, 1e-6f)
        assertEquals(ViewTransform.MAX_ZOOM, zoomedIn.zoom, 1e-6f)
    }

    @Test
    fun twoFingerGestureKeepsAnchorUnderMidpoint() {
        val base = ViewTransform(panX = 50f, panY = 80f, zoom = 1.5f, rotationRad = 0.3f)
        val prevMidX = 400f
        val prevMidY = 300f
        val anchorBefore = base.screenToCanvas(prevMidX, prevMidY)

        val updated = base.applyTwoFingerGesture(
            prevMidX = prevMidX,
            prevMidY = prevMidY,
            midX = 430f,
            midY = 325f,
            scaleFactor = 1.4f,
            deltaAngleRad = 0.5f,
        )
        val anchorScreenAfter = updated.canvasToScreen(anchorBefore.x, anchorBefore.y)

        assertEquals(430f, anchorScreenAfter.x, 1e-3f)
        assertEquals(325f, anchorScreenAfter.y, 1e-3f)
    }
}
