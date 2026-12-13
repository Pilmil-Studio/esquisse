package fr.pilmil.esquisse.ui

import fr.pilmil.esquisse.input.PressureCurve
import fr.pilmil.esquisse.prefs.DrawingSettings
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test
import kotlin.math.abs

class GestureStrokePreviewTest {
    private fun roughness(s: DrawingSettings): Float {
        val ys = GestureStrokePreview.build(s).map { it.y }
        return ys.zipWithNext { a, b -> abs(b - a) }.sum()
    }

    @Test
    fun noStabilizationKeepsRawTrajectory() {
        val pts = GestureStrokePreview.build(DrawingSettings(0f, PressureCurve.LINEAR))
        assertEquals(GestureStrokePreview.SAMPLES, pts.size)
        pts.forEach { assertEquals(GestureStrokePreview.rawY(it.x), it.y, 1e-6f) }
    }

    @Test
    fun stabilizationSmoothsTheTrajectory() {
        val raw = roughness(DrawingSettings(0f, PressureCurve.LINEAR))
        val smooth = roughness(DrawingSettings(100f, PressureCurve.LINEAR))
        assertTrue(smooth < raw)
    }

    @Test
    fun pressureCurveChangesWidthButNotPath() {
        val a = GestureStrokePreview.build(DrawingSettings(25f, PressureCurve.LINEAR))
        val b = GestureStrokePreview.build(DrawingSettings(25f, PressureCurve.of(0.3f, 0.8f)))
        assertEquals(a.map { it.y }, b.map { it.y })
        assertTrue(a.indices.any { abs(a[it].width - b[it].width) > 1e-4f })
        assertTrue(b.all { it.width > 0f })
    }
}
