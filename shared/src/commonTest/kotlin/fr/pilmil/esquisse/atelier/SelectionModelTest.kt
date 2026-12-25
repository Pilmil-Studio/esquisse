package fr.pilmil.esquisse.atelier

import fr.pilmil.esquisse.engine.EsquisseConstants
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertFalse
import kotlin.test.assertNotNull
import kotlin.test.assertNull
import kotlin.test.assertTrue

class SelectionModelTest {
    @Test
    fun lassoSelectAllInvertClearAndTransform() {
        val model = SelectionModel()
        assertTrue(model.whole)
        assertFalse(model.hasSelection)

        val square = floatArrayOf(0f, 0f, 100f, 0f, 100f, 100f, 0f, 100f)
        assertTrue(SelectionModel.isUsable(square))
        assertEquals(10_000f, SelectionModel.area(square))

        model.applyLasso(square, EsquisseConstants.SELECTION_REPLACE)
        assertTrue(model.hasSelection)
        assertEquals(1, model.polygons.size)
        assertFalse(model.polygons[0].subtract)

        model.invert()
        assertTrue(model.inverted)
        model.applyLasso(square, EsquisseConstants.SELECTION_ADD)
        assertTrue(model.polygons[1].subtract)

        val snap = model.transformedSnapshot(floatArrayOf(2f, 0f, 0f, 2f, 10f, 20f))
        assertNotNull(snap)
        assertEquals(10f, snap.polygons[0].xy[0])
        assertEquals(20f, snap.polygons[0].xy[1])
        assertEquals(210f, snap.polygons[0].xy[2])

        model.selectAll()
        assertTrue(model.inverted)
        assertTrue(model.polygons.isEmpty())

        model.restore(snap)
        assertEquals(2, model.polygons.size)

        model.clear()
        assertTrue(model.whole)
        assertNull(model.transformedSnapshot(floatArrayOf(1f, 0f, 0f, 1f, 0f, 0f)))
    }

    @Test
    fun rejectsTinyOrNonFiniteContoursAndChecksLocks() {
        assertFalse(SelectionModel.isUsable(floatArrayOf(0f, 0f, 1f, 0f, 1f, 1f)))
        assertFalse(SelectionModel.isUsable(floatArrayOf(0f, 0f, Float.NaN, 0f, 100f, 100f)))
        assertTrue(SelectionModel.isFarEnough(0f, 0f, 3f, 4f, minStep = 5f))
        assertFalse(SelectionModel.isFarEnough(0f, 0f, 2f, 2f, minStep = 5f))

        assertEquals(SelectionMode.ADD, SelectionMode.NEW.next())
        assertEquals(SelectionLayerBlock.LAYER_LOCKED, SelectionAutoAction.FILL.layerBlock(layerLocked = true, alphaLocked = false))
        assertNull(SelectionAutoAction.FILL.layerBlock(layerLocked = false, alphaLocked = true))
        assertEquals(SelectionLayerBlock.ALPHA_LOCKED, SelectionAutoAction.ERASE.layerBlock(layerLocked = false, alphaLocked = true))
    }
}
