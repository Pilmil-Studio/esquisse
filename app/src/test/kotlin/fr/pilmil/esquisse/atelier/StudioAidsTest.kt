package fr.pilmil.esquisse.atelier

import fr.pilmil.esquisse.engine.VectorNodeData
import fr.pilmil.esquisse.engine.VectorPathData
import fr.pilmil.esquisse.export.ProcessBook
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class StudioAidsTest {
    private fun corner(x: Float, y: Float) = VectorNodeData(x, y, x, y, x, y, 4f)

    private fun path(vararg nodes: VectorNodeData, closed: Boolean = false) = VectorPathData(
        id = 1, strokeArgb = -16777216, fillArgb = 0, strokeWidth = 4f, opacity = 1f, cap = 0, join = 0,
        closed = closed, variableWidth = false, nodes = nodes.toList(),
    )

    private fun pointAt(a: VectorNodeData, b: VectorNodeData, t: Float): Pair<Float, Float> {
        fun axis(p0: Float, p1: Float, p2: Float, p3: Float): Float {
            val u = 1 - t
            return u * u * u * p0 + 3 * u * u * t * p1 + 3 * u * t * t * p2 + t * t * t * p3
        }
        return axis(a.x, a.outX, b.inX, b.x) to axis(a.y, a.outY, b.inY, b.y)
    }

    @Test
    fun insertNodeKeepsTheCurve() {
        val a = VectorNodeData(0f, 0f, 0f, 0f, 0f, 100f, 4f)
        val b = VectorNodeData(100f, 0f, 100f, 100f, 100f, 0f, 4f)
        val (split, index) = VectorPathOps.insertNode(path(a, b), 0)
        assertEquals(1, index)
        val before = pointAt(a, b, 0.25f)
        val after = pointAt(split.nodes[0], split.nodes[1], 0.5f)
        assertEquals(before.first, after.first, 1e-3f)
        assertEquals(before.second, after.second, 1e-3f)
        assertEquals(75f, split.nodes[1].y, 1e-3f)
    }

    @Test
    fun simplifyDropsAlignedPointsAndKeepsCorners() {
        val original = path(corner(0f, 0f), corner(50f, 0.5f), corner(100f, 0f), corner(100f, 100f))
        val simple = VectorPathOps.simplify(original, 2f)
        assertEquals(listOf(0f, 100f, 100f), simple.nodes.map { it.x })
        val square = path(corner(0f, 0f), corner(10f, 0f), corner(10f, 10f), corner(0f, 10f), closed = true)
        assertEquals(square, VectorPathOps.simplify(square, 1f))
    }

    @Test
    fun resizeScalesFromTheTopLeftCorner() {
        val resized = VectorPathOps.resize(path(corner(10f, 10f), corner(30f, 20f)), 50f, 40f)
        assertEquals(10f, resized.nodes[0].x, 1e-3f)
        assertEquals(50f, resized.nodes[1].x, 1e-3f)
        assertEquals(40f, resized.nodes[1].y, 1e-3f)
        val flat = VectorPathOps.resize(path(corner(0f, 5f), corner(10f, 5f)), 20f, 90f)
        assertEquals(5f, flat.nodes[1].y, 1e-3f)
    }

    @Test
    fun comicPanelsStayInsideTheTrimAndFollowTheReadingDirection() {
        val settings = ComicPanelSettings(cols = 2, rows = 1, bleedMm = 3, gutterMm = 4)
        val western = settings.panels(2100, 2970, 254.0)
        val manga = settings.copy(manga = true).panels(2100, 2970, 254.0)
        assertEquals(70f, western[0].x, 0.01f)
        assertEquals(30f, settings.bleedPx(254.0), 0.01f)
        assertTrue(western[0].x < western[1].x)
        assertTrue(manga[0].x > manga[1].x)
        assertEquals(254.0, ComicPanelSettings.dpiFor(null, 2100), 1e-6)
    }

    @Test
    fun comicSettingsRoundTripAndAreBounded() {
        val settings = ComicPanelSettings(3, 4, 5, 6, true)
        assertEquals(settings, ComicPanelSettings.fromJson(settings.toJson()))
        assertNull(ComicPanelSettings.fromJson(null))
        assertEquals(ComicPanelSettings.MAX_COLS, ComicPanelSettings.fromJson(mapOf("cols" to 99))?.cols)
    }

    @Test
    fun processBookWithAMissingStepIsNotASuccess() {
        assertTrue(ProcessBook.isComplete(listOf(1, 2, 3), listOf(1, 2, 3)))
        assertFalse(ProcessBook.isComplete(listOf(1, 2, 3), listOf(1, 2)))
        assertFalse(ProcessBook.isComplete(emptyList(), emptyList()))
    }

    @Test
    fun processBookStepsEndOnTheCurrentDrawing() {
        assertEquals(listOf(17, 34, 50, 67, 84, 100), ProcessBook.steps(100))
        assertEquals(listOf(1, 2, 3), ProcessBook.steps(3))
        assertTrue(ProcessBook.steps(0).isEmpty())
        assertEquals("#00FF10", ProcessBook.hex(0xFF00FF10.toInt()))
    }
}
