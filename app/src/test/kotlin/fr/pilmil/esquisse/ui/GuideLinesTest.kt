package fr.pilmil.esquisse.ui

import fr.pilmil.esquisse.atelier.PerspectiveGuideState
import androidx.compose.ui.geometry.Offset
import fr.pilmil.esquisse.input.ViewTransform
import kotlin.math.abs
import kotlin.math.atan2
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class GuideLinesTest {
    private val across = Offset(0f, 0f) to Offset(100f, 100f)
    private val level = Offset(0f, 300f) to Offset(100f, 300f)
    private val plain = ViewTransform()

    @Test
    fun `deux fuyantes posent le point vise et activent l'aimant`() {
        val state = PerspectiveGuideState(snap = false, tracing = true)
        val next = withTracedPoint(state, 1, across, level, plain)!!
        assertEquals(300f, next.vp2X, 0.01f)
        assertEquals(300f, next.vp2Y, 0.01f)
        assertEquals(2, next.vpCount)
        assertTrue(next.snap)
    }

    @Test
    fun `regler le premier point garde les autres`() {
        val state = PerspectiveGuideState(vpCount = 3, vp3X = 7f)
        val next = withTracedPoint(state, defaultTraceSlot(state.vpCount), across, level, plain)!!
        assertEquals(3, next.vpCount)
        assertEquals(7f, next.vp3X, 0f)
        assertEquals(300f, next.vp1X, 0.01f)
    }

    @Test
    fun `fuyantes paralleles refusees`() {
        val other = Offset(0f, 50f) to Offset(100f, 150f)
        assertNull(withTracedPoint(PerspectiveGuideState(), 0, across, other, plain))
    }

    @Test
    fun `a fort zoom des fuyantes courtes sur la toile restent valides`() {
        val zoomed = ViewTransform(panX = 30f, panY = -20f, zoom = 12f, rotationRad = 0.4f)
        // 60 px d'écran, soit 5 px de toile : sous le seuil si l'inférence se faisait sur la toile.
        val first = Offset(100f, 100f) to Offset(105f, 100f)
        val second = Offset(110f, 90f) to Offset(110f, 95f)
        val next = withTracedPoint(PerspectiveGuideState(), 0, first, second, zoomed)!!
        assertEquals(110f, next.vp1X, 0.01f)
        assertEquals(100f, next.vp1Y, 0.01f)
    }

    @Test
    fun `le mode de trace ne s'enregistre pas`() {
        val saved = PerspectiveGuideState(vpCount = 1, tracing = true).toJsonFields()
        assertEquals(false, PerspectiveGuideState.fromJson(saved)!!.tracing)
    }

    @Test
    fun `un point lointain garde ses seize rayons sur la toile`() {
        val angles = perspectiveRayAngles(-20_000f, 500f, 1000, 1000)
        val limit = atan2(500f, 20_000f) + 1e-4f
        assertEquals(16, angles.size)
        assertTrue(angles.all { abs(it) <= limit })
    }

    @Test
    fun `les paralleles suivent l'angle et les lignes de vitesse partent du foyer`() {
        val parallel = ruledGuideLines(ShapeGuideState(type = 3, angleDeg = 0f), 1200, 1920)
        assertTrue(parallel.all { (a, b) -> abs(a.y - b.y) < 0.01f })
        val speed = ruledGuideLines(ShapeGuideState(type = 4, cx = 10f, cy = 20f), 1200, 1920)
        assertTrue(speed.all { (from, _) -> from.x == 10f && from.y == 20f })
        assertTrue(ruledGuideLines(ShapeGuideState(type = 1), 1200, 1920).isEmpty())
    }
}
