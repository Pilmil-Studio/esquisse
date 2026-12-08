package fr.pilmil.esquisse.atelier

import fr.pilmil.esquisse.library.LayerFolder
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class LayerRowMathTest {
    private val hiddenFolder = LayerFolder("a", "Fond", listOf(1, 2), hidden = true)
    private val shownFolder = LayerFolder("b", "Traits", listOf(3, 2), hidden = false)

    @Test
    fun hiddenFolderDimsVisibleLayer() {
        assertEquals(LayerEyeState.VISIBLE_FOLDER_HIDDEN, LayerRowMath.eyeState(1, true, listOf(hiddenFolder)))
    }

    @Test
    fun visibleFolderKeepsNormalEye() {
        assertEquals(LayerEyeState.VISIBLE, LayerRowMath.eyeState(3, true, listOf(hiddenFolder, shownFolder)))
    }

    @Test
    fun layerWithoutFolderIsVisible() {
        assertEquals(LayerEyeState.VISIBLE, LayerRowMath.eyeState(9, true, listOf(hiddenFolder, shownFolder)))
        assertEquals(LayerEyeState.VISIBLE, LayerRowMath.eyeState(9, true, emptyList()))
    }

    @Test
    fun severalFoldersAnyHiddenWins() {
        assertEquals(LayerEyeState.VISIBLE_FOLDER_HIDDEN, LayerRowMath.eyeState(2, true, listOf(shownFolder, hiddenFolder)))
    }

    @Test
    fun hiddenLayerStaysHiddenWhateverTheFolder() {
        assertEquals(LayerEyeState.HIDDEN, LayerRowMath.eyeState(1, false, listOf(hiddenFolder)))
        assertEquals(LayerEyeState.HIDDEN, LayerRowMath.eyeState(9, false, emptyList()))
    }

    @Test
    fun dragMapsToPercentAndClamps() {
        assertEquals(0.75f, LayerRowMath.opacityFromDrag(0.5f, 25f, 100f), 1e-4f)
        assertEquals(1f, LayerRowMath.opacityFromDrag(0.9f, 80f, 100f), 0f)
        assertEquals(0f, LayerRowMath.opacityFromDrag(0.1f, -80f, 100f), 0f)
        assertEquals(0.33f, LayerRowMath.opacityFromDrag(0.3f, 3.2f, 100f), 1e-4f)
    }

    @Test
    fun zeroWidthKeepsStartValue() {
        assertEquals(0.4f, LayerRowMath.opacityFromDrag(0.4f, 50f, 0f), 0f)
    }

    @Test
    fun stepsAreBounded() {
        assertEquals(0.65f, LayerRowMath.stepped(0.6f, 1), 1e-4f)
        assertEquals(1f, LayerRowMath.stepped(0.98f, 1), 0f)
        assertEquals(0f, LayerRowMath.stepped(0.02f, -1), 0f)
    }

    @Test
    fun neutralOnlyAtFullOpacity() {
        assertTrue(LayerRowMath.isNeutral(1f))
        assertTrue(LayerRowMath.isNeutral(0.999f))
        assertFalse(LayerRowMath.isNeutral(0.95f))
        assertEquals(100, LayerRowMath.percent(1f))
    }
}
