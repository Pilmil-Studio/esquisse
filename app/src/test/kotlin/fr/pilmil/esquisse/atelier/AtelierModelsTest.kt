package fr.pilmil.esquisse.atelier

import fr.pilmil.esquisse.engine.EsquisseConstants
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

class AtelierModelsTest {
    @Test
    fun displayIndexMapsToEngineIndexFromTheBottom() {
        assertEquals(3, LayerListModel.engineIndex(4, 0))
        assertEquals(0, LayerListModel.engineIndex(4, 3))
    }

    @Test
    fun dragDropGivesEngineTarget() {
        // 4 calques, l'élément du haut (affichage 0) déposé en bas (affichage 3) -> indice moteur 0.
        assertEquals(0, LayerListModel.moveTarget(4, 0, 3))
        // Dépôt en haut -> indice moteur 3.
        assertEquals(3, LayerListModel.moveTarget(4, 2, 0))
        // Au-delà de la liste : borné.
        assertEquals(0, LayerListModel.moveTarget(4, 1, 9))
    }

    @Test
    fun reorderedMovesTheItem() {
        assertEquals(listOf("b", "c", "a"), LayerListModel.reordered(listOf("a", "b", "c"), 0, 2))
        assertEquals(listOf("c", "a", "b"), LayerListModel.reordered(listOf("a", "b", "c"), 2, 0))
        assertEquals(listOf("a", "b"), LayerListModel.reordered(listOf("a", "b"), 5, 0))
    }

    @Test
    fun insertsAboveTheActiveLayer() {
        assertEquals(3, LayerListModel.insertAbove(2, 3))
    }

    @Test
    fun deletingAnotherLayerPreservesTheTargetOfTheNextStroke() {
        assertEquals(10, LayerListModel.activeAfterRemove(listOf(10, 20, 30), 10, 30))
    }

    @Test
    fun deletingTheActiveLayerUsesTheSameNeighborAsTheEngine() {
        val layerIds = listOf(10, 20, 30)
        assertEquals(20, LayerListModel.activeAfterRemove(layerIds, 10, 10))
        assertEquals(30, LayerListModel.activeAfterRemove(layerIds, 20, 20))
        assertEquals(20, LayerListModel.activeAfterRemove(layerIds, 30, 30))
        assertEquals(10, LayerListModel.activeAfterRemove(listOf(10), 10, 10))
    }

    @Test
    fun displayOptionsDefaultsAndClamps() {
        val d = DisplayOptions()
        assertEquals(100f to 50f, d.resolvedCenter(200, 100))
        assertEquals(DisplayOptions.MAX_RADIAL, d.withRadialCount(99).radialCount)
        assertEquals(DisplayOptions.MIN_GRID_SPACING, d.withGridSpacing(1f).gridSpacing, 0f)
        val c = d.withCenter(-5f, 500f, 200, 100)
        assertEquals(0f to 100f, c.resolvedCenter(200, 100))
        assertTrue(d.toggleMirror().mirror)
        assertTrue(d.toggleGrayscale().grayscale)
        assertTrue(d.copy(symmetryMode = EsquisseConstants.SYM_RADIAL).hasSymmetry)
    }

    @Test
    fun displayOptionsSurviveSaverRoundTrip() {
        val d = DisplayOptions(symmetryMode = 4, radialCount = 8, centerX = 10f, centerY = 20f, gridType = 2, gridSpacing = 32f, grayscale = true, mirror = true)
        assertEquals(d, DisplayOptions.fromList(d.toList()))
    }

    @Test
    fun historySamplesSpanTheTimeline() {
        assertEquals(listOf(1, 2, 3), HistoryTimeline.sampleSteps(3, 7))
        val s = HistoryTimeline.sampleSteps(100, 5)
        assertEquals(1, s.first())
        assertEquals(100, s.last())
        assertEquals(5, s.size)
        assertTrue(HistoryTimeline.sampleSteps(0, 5).isEmpty())
    }
}
