package fr.pilmil.esquisse.atelier

import fr.pilmil.esquisse.engine.EsquisseConstants
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class SelectionModelTest {
    private fun square(x: Float, y: Float, side: Float) =
        floatArrayOf(x, y, x + side, y, x + side, y + side, x, y + side)

    @Test
    fun startsWithoutSelection() {
        val m = SelectionModel()
        assertTrue(m.whole)
        assertFalse(m.hasSelection)
        assertFalse(m.inverted)
        assertEquals(SelectionMode.NEW, m.mode)
    }

    @Test
    fun replaceDropsPreviousPolygons() {
        val m = SelectionModel()
        m.applyLasso(square(0f, 0f, 50f), EsquisseConstants.SELECTION_REPLACE)
        m.applyLasso(square(100f, 100f, 50f), EsquisseConstants.SELECTION_ADD)
        assertEquals(2, m.polygons.size)
        m.applyLasso(square(10f, 10f, 20f), EsquisseConstants.SELECTION_REPLACE)
        assertEquals(1, m.polygons.size)
        assertFalse(m.polygons[0].subtract)
        assertTrue(m.hasSelection)
    }

    @Test
    fun addAndSubtractKeepTheirMode() {
        val m = SelectionModel()
        m.applyLasso(square(0f, 0f, 100f), EsquisseConstants.SELECTION_REPLACE)
        m.applyLasso(square(200f, 0f, 50f), EsquisseConstants.SELECTION_ADD)
        m.applyLasso(square(10f, 10f, 20f), EsquisseConstants.SELECTION_SUBTRACT)
        assertEquals(listOf(false, false, true), m.polygons.map { it.subtract })
        assertEquals(3, m.polygons.size)
    }

    @Test
    fun addOrSubtractWithoutSelectionFollowsTheEngine() {
        val m = SelectionModel()
        // Retirer d'une absence de sélection : rien.
        m.applyLasso(square(0f, 0f, 50f), EsquisseConstants.SELECTION_SUBTRACT)
        assertTrue(m.whole)
        assertEquals(0, m.polygons.size)
        // Ajouter sans sélection : équivaut à remplacer.
        m.applyLasso(square(0f, 0f, 50f), EsquisseConstants.SELECTION_ADD)
        assertFalse(m.whole)
        assertEquals(1, m.polygons.size)
    }

    @Test
    fun selectAllIsAnInvertedEmptyDescription() {
        val m = SelectionModel()
        m.selectAll()
        assertFalse(m.whole)
        assertTrue(m.inverted)
        assertEquals(0, m.polygons.size)
        // Retirer un contour d'une sélection inversée l'ajoute au support (l'inversion s'applique après).
        m.applyLasso(square(0f, 0f, 50f), EsquisseConstants.SELECTION_SUBTRACT)
        assertEquals(false, m.polygons[0].subtract)
        m.applyLasso(square(60f, 0f, 20f), EsquisseConstants.SELECTION_ADD)
        assertEquals(true, m.polygons[1].subtract)
    }

    @Test
    fun invertToggles() {
        val m = SelectionModel()
        m.applyLasso(square(0f, 0f, 50f), EsquisseConstants.SELECTION_REPLACE)
        m.invert()
        assertTrue(m.inverted)
        m.invert()
        assertFalse(m.inverted)
    }

    @Test
    fun invertWithoutSelectionGivesAnEmptySelection() {
        val m = SelectionModel()
        m.invert()
        assertFalse(m.whole)
        assertFalse(m.inverted)
        assertEquals(0, m.polygons.size)
    }

    @Test
    fun clearGoesBackToNoSelection() {
        val m = SelectionModel()
        m.applyLasso(square(0f, 0f, 50f), EsquisseConstants.SELECTION_REPLACE)
        m.invert()
        m.clear()
        assertTrue(m.whole)
        assertFalse(m.inverted)
        assertEquals(0, m.polygons.size)
    }

    @Test
    fun modeCyclesNewAddSubtract() {
        assertEquals(SelectionMode.ADD, SelectionMode.NEW.next())
        assertEquals(SelectionMode.SUBTRACT, SelectionMode.ADD.next())
        assertEquals(SelectionMode.NEW, SelectionMode.SUBTRACT.next())
        assertEquals(EsquisseConstants.SELECTION_REPLACE, SelectionMode.NEW.engineCode)
        assertEquals(EsquisseConstants.SELECTION_ADD, SelectionMode.ADD.engineCode)
        assertEquals(EsquisseConstants.SELECTION_SUBTRACT, SelectionMode.SUBTRACT.engineCode)
    }

    @Test
    fun defaultModeIsTheOneOfTheModel() {
        val m = SelectionModel()
        m.mode = SelectionMode.SUBTRACT
        m.applyLasso(square(0f, 0f, 50f))
        // Retirer sans sélection : rien.
        assertTrue(m.whole)
    }

    @Test
    fun rejectsContoursWithTooFewPoints() {
        assertFalse(SelectionModel.isUsable(floatArrayOf(0f, 0f, 100f, 100f)))
        assertFalse(SelectionModel.isUsable(floatArrayOf()))
    }

    @Test
    fun rejectsNearlyZeroArea() {
        // Trois points alignés, puis un contour minuscule.
        assertFalse(SelectionModel.isUsable(floatArrayOf(0f, 0f, 50f, 50f, 100f, 100f)))
        assertFalse(SelectionModel.isUsable(square(10f, 10f, 2f)))
    }

    @Test
    fun rejectsNonFinitePoints() {
        assertFalse(SelectionModel.isUsable(floatArrayOf(0f, 0f, Float.NaN, 10f, 20f, 40f)))
    }

    @Test
    fun acceptsAnOrdinaryContour() {
        assertTrue(SelectionModel.isUsable(square(0f, 0f, 30f)))
        assertTrue(SelectionModel.isUsable(floatArrayOf(0f, 0f, 40f, 0f, 20f, 30f)))
    }

    @Test
    fun areaIsIndependentOfWindingOrder() {
        val a = SelectionModel.area(square(0f, 0f, 10f))
        val reversed = floatArrayOf(0f, 10f, 10f, 10f, 10f, 0f, 0f, 0f)
        assertEquals(100f, a, 1e-4f)
        assertEquals(100f, SelectionModel.area(reversed), 1e-4f)
    }

    @Test
    fun snapshotAfterTranslationMovesEveryPolygonAndKeepsModes() {
        val m = SelectionModel()
        m.applyLasso(square(0f, 0f, 50f), EsquisseConstants.SELECTION_REPLACE)
        m.applyLasso(square(100f, 100f, 20f), EsquisseConstants.SELECTION_ADD)
        m.applyLasso(square(10f, 10f, 10f), EsquisseConstants.SELECTION_SUBTRACT)
        m.invert()
        val snap = m.transformedSnapshot(floatArrayOf(1f, 0f, 0f, 1f, 30f, -5f))!!
        assertTrue(snap.inverted)
        assertEquals(3, snap.polygons.size)
        assertEquals(listOf(false, false, true), snap.polygons.map { it.subtract })
        assertArrayEquals(floatArrayOf(30f, -5f, 80f, -5f, 80f, 45f, 30f, 45f), snap.polygons[0].xy, 1e-4f)
        assertArrayEquals(floatArrayOf(130f, 95f, 150f, 95f, 150f, 115f, 130f, 115f), snap.polygons[1].xy, 1e-4f)
        // Le modèle d'origine n'a pas bougé tant qu'on ne restaure pas.
        assertArrayEquals(square(0f, 0f, 50f), m.polygons[0].xy, 1e-6f)
        m.restore(snap)
        assertArrayEquals(floatArrayOf(30f, -5f, 80f, -5f, 80f, 45f, 30f, 45f), m.polygons[0].xy, 1e-4f)
        assertTrue(m.inverted)
        assertTrue(m.hasSelection)
    }

    @Test
    fun snapshotAfterARotationOf90DegreesAroundTheCenter() {
        val m = SelectionModel()
        m.applyLasso(floatArrayOf(10f, 20f, 110f, 20f, 110f, 80f, 10f, 80f), EsquisseConstants.SELECTION_REPLACE)
        // Rotation de 90° autour de (60, 50) : {cos, sin, -sin, cos, cx - cx cos + cy sin, cy - cx sin - cy cos}.
        val rot = floatArrayOf(0f, 1f, -1f, 0f, 110f, -10f)
        val snap = m.transformedSnapshot(rot)!!
        // (10, 20) -> (90, 0) ; (110, 20) -> (90, 100) ; (110, 80) -> (30, 100) ; (10, 80) -> (30, 0).
        assertArrayEquals(floatArrayOf(90f, 0f, 90f, 100f, 30f, 100f, 30f, 0f), snap.polygons[0].xy, 1e-4f)
    }

    @Test
    fun snapshotOfAnAbsenceOfSelectionIsNothing() {
        val m = SelectionModel()
        assertEquals(null, m.transformedSnapshot(floatArrayOf(1f, 0f, 0f, 1f, 5f, 5f)))
    }

    @Test
    fun snapshotOfSelectAllKeepsItsInversion() {
        val m = SelectionModel()
        m.selectAll()
        val snap = m.transformedSnapshot(floatArrayOf(2f, 0f, 0f, 2f, 0f, 0f))!!
        assertTrue(snap.inverted)
        assertEquals(0, snap.polygons.size)
        m.restore(snap)
        assertTrue(m.inverted)
        assertTrue(m.hasSelection)
    }

    @Test
    fun lassoStepIsAtLeastTheMinimumDistance() {
        assertFalse(SelectionModel.isFarEnough(0f, 0f, 1f, 1f, 2.5f))
        assertTrue(SelectionModel.isFarEnough(0f, 0f, 2.5f, 0f, 2.5f))
        assertTrue(SelectionModel.isFarEnough(10f, 10f, 10f, 7f, 2.5f))
        assertFalse(SelectionModel.isFarEnough(10f, 10f, 10f, 10f, 2.5f))
    }

    @Test
    fun autoActionToggleSwitchesAndResetsToSelect() {
        var action = SelectionAutoAction.SELECT
        action = action.toggle(SelectionAutoAction.FILL)
        assertEquals(SelectionAutoAction.FILL, action)

        action = action.toggle(SelectionAutoAction.ERASE)
        assertEquals(SelectionAutoAction.ERASE, action)

        action = action.toggle(SelectionAutoAction.ERASE)
        assertEquals(SelectionAutoAction.SELECT, action)

        action = action.toggle(SelectionAutoAction.FILL).toggle(SelectionAutoAction.SELECT)
        assertEquals(SelectionAutoAction.SELECT, action)
    }

    @Test
    fun autoActionLayerBlockRespectsLayerAndAlphaLocks() {
        assertEquals(null, SelectionAutoAction.SELECT.layerBlock(layerLocked = true, alphaLocked = true))

        assertEquals(
            SelectionLayerBlock.LAYER_LOCKED,
            SelectionAutoAction.FILL.layerBlock(layerLocked = true, alphaLocked = false),
        )
        assertEquals(
            SelectionLayerBlock.LAYER_LOCKED,
            SelectionAutoAction.ERASE.layerBlock(layerLocked = true, alphaLocked = true),
        )

        // Alpha lock allows fill (paints within existing alpha) but blocks erase.
        assertEquals(null, SelectionAutoAction.FILL.layerBlock(layerLocked = false, alphaLocked = true))
        assertEquals(
            SelectionLayerBlock.ALPHA_LOCKED,
            SelectionAutoAction.ERASE.layerBlock(layerLocked = false, alphaLocked = true),
        )

        assertEquals(null, SelectionAutoAction.FILL.layerBlock(layerLocked = false, alphaLocked = false))
        assertEquals(null, SelectionAutoAction.ERASE.layerBlock(layerLocked = false, alphaLocked = false))
    }
}
