package fr.pilmil.esquisse.atelier

import fr.pilmil.esquisse.engine.VectorNodeData
import fr.pilmil.esquisse.engine.VectorPathData
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class VectorEditStateTest {
    private fun samplePath(closed: Boolean = false, variableWidth: Boolean = false): VectorPathData =
        VectorPathData(
            id = 7,
            strokeArgb = 0xFF112233.toInt(),
            fillArgb = 0,
            strokeWidth = 10f,
            opacity = 1f,
            closed = closed,
            variableWidth = variableWidth,
            nodes = listOf(
                VectorNodeData(10f, 20f, 5f, 20f, 15f, 20f, 8f),
                VectorNodeData(50f, 20f, 45f, 20f, 55f, 20f, 12f),
                VectorNodeData(50f, 60f, 50f, 55f, 50f, 65f, 10f),
            ),
        )

    @Test
    fun moveNodeShiftsHandlesBySameDeltaAndIgnoresNonFinite() {
        val p = samplePath()
        val moved = VectorEditState.moveNode(p, 1, 70f, 35f)
        val n = moved.nodes[1]
        assertEquals(70f, n.x, 1e-4f)
        assertEquals(35f, n.y, 1e-4f)
        assertEquals(65f, n.inX, 1e-4f)
        assertEquals(35f, n.inY, 1e-4f)
        assertEquals(75f, n.outX, 1e-4f)
        assertEquals(35f, n.outY, 1e-4f)
        assertEquals(moved, VectorEditState.moveNode(moved, 1, Float.NaN, 10f))
        assertEquals(moved, VectorEditState.moveNode(moved, 99, 10f, 10f))
    }

    @Test
    fun moveHandlesOnlyUpdatesTargetedHandle() {
        val p = samplePath()
        val withIn = VectorEditState.moveInHandle(p, 0, 1f, 2f)
        assertEquals(1f, withIn.nodes[0].inX, 1e-4f)
        assertEquals(2f, withIn.nodes[0].inY, 1e-4f)
        assertEquals(10f, withIn.nodes[0].x, 1e-4f)
        assertEquals(15f, withIn.nodes[0].outX, 1e-4f)

        val withOut = VectorEditState.moveOutHandle(withIn, 0, 22f, 25f)
        assertEquals(22f, withOut.nodes[0].outX, 1e-4f)
        assertEquals(25f, withOut.nodes[0].outY, 1e-4f)
        assertEquals(1f, withOut.nodes[0].inX, 1e-4f)
    }

    @Test
    fun translateStrokeWidthClosedFillAndRemoveRespectBounds() {
        val p = samplePath(closed = false, variableWidth = true)
        val translated = VectorEditState.translatePath(p, -5f, 15f)
        assertEquals(5f, translated.nodes[0].x, 1e-4f)
        assertEquals(35f, translated.nodes[0].y, 1e-4f)
        assertEquals(0f, translated.nodes[0].inX, 1e-4f)

        val widened = VectorEditState.setStrokeWidth(translated, 20f)
        assertEquals(20f, widened.strokeWidth, 1e-4f)
        assertEquals(16f, widened.nodes[0].width, 1e-4f)
        assertEquals(24f, widened.nodes[1].width, 1e-4f)
        assertEquals(VectorEditState.MAX_STROKE_WIDTH, VectorEditState.setStrokeWidth(widened, 9999f).strokeWidth, 1e-4f)

        val closed = VectorEditState.toggleClosed(widened)
        assertTrue(closed.closed)
        // Un chemin fermé à 3 nœuds ne peut pas descendre sous 3 nœuds.
        assertEquals(3, VectorEditState.removeNode(closed, 0).nodes.size)

        val opened = VectorEditState.toggleClosed(closed)
        assertFalse(opened.closed)
        assertEquals(2, VectorEditState.removeNode(opened, 0).nodes.size)

        val filled = VectorEditState.toggleFill(opened, 0x00AABBCC)
        assertEquals(0xFFAABBCC.toInt(), filled.fillArgb)
        assertEquals(0, VectorEditState.toggleFill(filled, 0x00112233).fillArgb)
    }

    @Test
    fun dirtyTracksChangesAgainstOriginal() {
        val p = samplePath()
        val state = VectorEditState.selectPath(layerId = 3, pathIndex = 0, path = p)
        assertFalse(state.dirty)
        val edited = state.copy(workingPath = VectorEditState.translatePath(p, 10f, 0f))
        assertTrue(edited.dirty)
    }
}
