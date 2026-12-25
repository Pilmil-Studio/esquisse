package fr.pilmil.esquisse.ui

import androidx.compose.ui.geometry.Offset
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import kotlin.math.abs

class GuideGeometryTest {
    @Test
    fun anglesAreShownWithinHalfATurn() {
        assertEquals(-80f, GuideGeometry.halfTurn(100f), 0.001f)
        assertEquals(80f, GuideGeometry.halfTurn(-100f), 0.001f)
        assertEquals(90f, GuideGeometry.halfTurn(270f), 0.001f)
        assertEquals(0, GuideGeometry.displayDegrees(-0.2f))
    }

    @Test
    fun angleToFollowsCanvasAxes() {
        assertEquals(0f, GuideGeometry.angleTo(10f, 10f, 20f, 10f)!!, 0.001f)
        assertEquals(90f, GuideGeometry.angleTo(10f, 10f, 10f, 20f)!!, 0.001f)
        assertNull(GuideGeometry.angleTo(10f, 10f, 10f, 10f))
    }

    @Test
    fun turningPastAQuarterDoesNotFlipTheHandle() {
        var angle = 0f
        for (finger in 0..720 step 5) {
            val raw = ((finger + 180) % 360 - 180).toFloat()
            val next = GuideGeometry.nearestHalfTurn(raw, angle)
            assertTrue("saut de $angle à $next", abs(next - angle) <= 5.001f)
            angle = next
        }
        assertEquals(720f, angle, 0.01f)
    }

    @Test
    fun rulerAnchorIsItsCenterWhenVisible() {
        val center = Offset(300f, 400f)
        assertEquals(center, GuideGeometry.rulerAnchor(center, 30f, 800f, 1200f, 36f))
    }

    @Test
    fun rulerAnchorSlidesAlongTheRulerWhenItsCenterIsOffScreen() {
        val anchor = GuideGeometry.rulerAnchor(Offset(-2000f, 500f), 0f, 800f, 1200f, 36f)
        assertEquals(400f, anchor.x, 0.5f)
        assertEquals(500f, anchor.y, 0.5f)
    }

    @Test
    fun rulerAnchorStaysOnScreenWhenTheRulerDoesNotCrossIt() {
        val anchor = GuideGeometry.rulerAnchor(Offset(400f, -900f), 0f, 800f, 1200f, 36f)
        assertEquals(36f, anchor.y, 0.5f)
    }

    @Test
    fun guidesMoveAcrossTheirLineEvenInARotatedView() {
        assertEquals(HandleAxes.HORIZONTAL, GuideGeometry.nudgeAxes(Offset(100f, 0f), Offset(100f, 900f)))
        assertEquals(HandleAxes.VERTICAL, GuideGeometry.nudgeAxes(Offset(0f, 100f), Offset(900f, 100f)))
    }
}
