package fr.pilmil.esquisse.atelier

import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertFalse
import kotlin.test.assertTrue

class WorkspaceModeTest {
    @Test
    fun storageRoundTripAndFallback() {
        assertEquals("CARNET", WorkspaceMode.CARNET.toStorage())
        assertEquals("ATELIER", WorkspaceMode.ATELIER.toStorage())
        assertEquals(WorkspaceMode.ATELIER, WorkspaceMode.fromStorage(" atelier "))
        assertEquals(WorkspaceMode.CARNET, WorkspaceMode.fromStorage("carnet"))
        assertEquals(WorkspaceMode.CARNET, WorkspaceMode.fromStorage(null))
        assertEquals(WorkspaceMode.CARNET, WorkspaceMode.fromStorage("inconnu"))
    }

    @Test
    fun featureAvailabilityMatchesMode() {
        assertTrue(WorkspaceFeature.BASIC_BRUSHES.availableIn(WorkspaceMode.CARNET))
        assertTrue(WorkspaceFeature.BASIC_BRUSHES.availableIn(WorkspaceMode.ATELIER))
        assertFalse(WorkspaceFeature.LAYERS.availableIn(WorkspaceMode.CARNET))
        assertTrue(WorkspaceFeature.LAYERS.availableIn(WorkspaceMode.ATELIER))
        assertFalse(WorkspaceFeature.EXTENDED_BRUSHES.availableIn(WorkspaceMode.CARNET))
        assertTrue(WorkspaceFeature.EXTENDED_BRUSHES.availableIn(WorkspaceMode.ATELIER))
        assertFalse(WorkspaceFeature.CANVAS_FORMAT_ADVANCED_IO.availableIn(WorkspaceMode.CARNET))
        assertTrue(WorkspaceFeature.CANVAS_FORMAT_ADVANCED_IO.availableIn(WorkspaceMode.ATELIER))
    }

    @Test
    fun exitAtelierPreservesBrushAndCommitsSelection() {
        val withSelection = onExitAtelier(
            activeBrushId = 6,
            hasActiveSelection = true,
            activeExtendedBrushId = "gouache",
            activeCustomBrushId = "perso-1",
        )
        assertEquals(WorkspaceMode.CARNET, withSelection.mode)
        assertEquals(6, withSelection.activeBrushId)
        assertEquals("gouache", withSelection.activeExtendedBrushId)
        assertEquals("perso-1", withSelection.activeCustomBrushId)
        assertTrue(withSelection.shouldCommitSelection)
        assertTrue(withSelection.shouldClearSelection)

        val noSelection = onExitAtelier(activeBrushId = 0, hasActiveSelection = false)
        assertFalse(noSelection.shouldCommitSelection)
        assertFalse(noSelection.shouldClearSelection)
    }
}
