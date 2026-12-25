package fr.pilmil.esquisse.atelier

import fr.pilmil.esquisse.engine.EsquisseConstants
import fr.pilmil.esquisse.engine.GridSnap
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class DisplayOptionsGridSnapTest {
    private val options = DisplayOptions(gridType = EsquisseConstants.GRID_ISO, gridSpacing = 48f, mirror = true, gridSnap = true)

    @Test
    fun snapSurvivesSaving() {
        assertEquals(options, DisplayOptions.fromList(options.toList()))
        assertEquals(DisplayOptions(), DisplayOptions.fromList(DisplayOptions().toList()))
    }

    @Test
    fun stateSavedBeforeTheOptionStillLoads() {
        val old = options.toList().take(8)
        assertEquals(options.copy(gridSnap = false), DisplayOptions.fromList(old))
    }

    @Test
    fun snapFollowsTheDisplayedGrid() {
        assertEquals(GridSnap(true, EsquisseConstants.GRID_ISO, 48f), options.toGridSnap())
        assertTrue(options.toGridSnap().isActive)
        assertFalse(options.copy(gridType = EsquisseConstants.GRID_NONE).toGridSnap().isActive)
        assertFalse(options.toggleGridSnap().gridSnap)
    }
}
