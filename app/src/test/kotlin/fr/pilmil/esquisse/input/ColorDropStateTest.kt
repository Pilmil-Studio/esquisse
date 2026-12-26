package fr.pilmil.esquisse.input

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class ColorDropStateTest {
    @Test
    fun dragSlopRequiresStrictExceedance() {
        assertFalse(ColorDropMath.isDragExceededSlop(0f, 0f, 10f))
        assertFalse(ColorDropMath.isDragExceededSlop(6f, 8f, 10f))
        assertTrue(ColorDropMath.isDragExceededSlop(6.1f, 8f, 10f))
    }

    @Test
    fun reticleFlipsBelowNearTopEdgeAndClampsToRoot() {
        val normal = ColorDropMath.reticleOffset(200f, 300f, 56f, 1000f, 1000f)
        assertEquals(200f, normal.first, 0.01f)
        assertEquals(244f, normal.second, 0.01f)

        val topEdge = ColorDropMath.reticleOffset(200f, 40f, 56f, 1000f, 1000f)
        assertEquals(96f, topEdge.second, 0.01f)

        val corner = ColorDropMath.reticleOffset(-50f, 1200f, 56f, 400f, 800f)
        assertTrue(corner.first >= 16f && corner.first <= 384f)
        assertTrue(corner.second >= 16f && corner.second <= 784f)
    }

    @Test
    fun toleranceFromHorizontalDragIsClamped() {
        assertEquals(0.15f, ColorDropMath.toleranceFromHorizontalDrag(0.15f, 0f, 240f), 1e-4f)
        assertEquals(0.40f, ColorDropMath.toleranceFromHorizontalDrag(0.15f, 60f, 240f), 1e-4f)
        assertEquals(ColorDropUiState.MAX_TOLERANCE, ColorDropMath.toleranceFromHorizontalDrag(0.5f, 500f, 240f), 1e-4f)
        assertEquals(ColorDropUiState.MIN_TOLERANCE, ColorDropMath.toleranceFromHorizontalDrag(0.2f, -500f, 240f), 1e-4f)
        assertEquals(0.3f, ColorDropMath.toleranceFromHorizontalDrag(0.3f, 50f, 0f), 1e-4f)
    }

    @Test
    fun mirroredScreenToCanvasInvertsX() {
        val t = ViewTransform(panX = 0f, panY = 0f, zoom = 2f, rotationRad = 0f)
        val unmirrored = ColorDropMath.screenToCanvasMirrored(100f, 40f, 400f, false, t)
        assertEquals(50f, unmirrored.first, 1e-3f)
        assertEquals(20f, unmirrored.second, 1e-3f)

        val mirrored = ColorDropMath.screenToCanvasMirrored(100f, 40f, 400f, true, t)
        assertEquals(150f, mirrored.first, 1e-3f)
        assertEquals(20f, mirrored.second, 1e-3f)
    }

    @Test
    fun insideCanvasChecksExclusiveUpperBounds() {
        assertTrue(ColorDropMath.isInsideCanvas(0f, 0f, 100, 100))
        assertTrue(ColorDropMath.isInsideCanvas(99.9f, 99.9f, 100, 100))
        assertFalse(ColorDropMath.isInsideCanvas(-0.1f, 50f, 100, 100))
        assertFalse(ColorDropMath.isInsideCanvas(100f, 50f, 100, 100))
        assertFalse(ColorDropMath.isInsideCanvas(50f, 50f, 0, 100))
    }

    @Test
    fun holdAnchorIgnoresMicroJitterAndResetsPastThreshold() {
        assertFalse(ColorDropMath.shouldResetHoldAnchor(205f, 305f, 200f, 300f, 12f))
        assertFalse(ColorDropMath.shouldResetHoldAnchor(212f, 300f, 200f, 300f, 12f))
        assertTrue(ColorDropMath.shouldResetHoldAnchor(212.5f, 300f, 200f, 300f, 12f))
    }
}
