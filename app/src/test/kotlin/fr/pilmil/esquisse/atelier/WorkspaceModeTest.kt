package fr.pilmil.esquisse.atelier

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class WorkspaceModeTest {
    @Test
    fun fromStorageDefaultsToCarnetOnNullEmptyOrUnknown() {
        assertEquals(WorkspaceMode.CARNET, WorkspaceMode.fromStorage(null))
        assertEquals(WorkspaceMode.CARNET, WorkspaceMode.fromStorage(""))
        assertEquals(WorkspaceMode.CARNET, WorkspaceMode.fromStorage("   "))
        assertEquals(WorkspaceMode.CARNET, WorkspaceMode.fromStorage("STUDIO"))
        assertEquals(WorkspaceMode.CARNET, WorkspaceMode.fromStorage("unknown"))
    }

    @Test
    fun fromStorageParsesKnownModesCaseInsensitively() {
        assertEquals(WorkspaceMode.CARNET, WorkspaceMode.fromStorage("CARNET"))
        assertEquals(WorkspaceMode.CARNET, WorkspaceMode.fromStorage("carnet"))
        assertEquals(WorkspaceMode.ATELIER, WorkspaceMode.fromStorage("ATELIER"))
        assertEquals(WorkspaceMode.ATELIER, WorkspaceMode.fromStorage(" atelier "))
    }

    @Test
    fun storageRoundTripPreservesMode() {
        WorkspaceMode.entries.forEach { mode ->
            assertEquals(mode, WorkspaceMode.fromStorage(mode.toStorage()))
        }
    }

    @Test
    fun everyFeatureDeclaresCarnetAndAtelierAvailability() {
        val carnetOnlyOrShared = setOf(
            WorkspaceFeature.BASIC_BRUSHES,
            WorkspaceFeature.COLOR_AND_RECENT_HISTORY,
            WorkspaceFeature.UNDO_REDO_GESTURES,
            WorkspaceFeature.EXPORT_SHARE,
            // Écart avec le tableau de la spécification : encore accessibles dans le Carnet (menu Outils).
            WorkspaceFeature.SELECTION_AND_LASSO,
            WorkspaceFeature.GUIDES_SYMMETRY_PERSPECTIVE,
        )
        val atelierOnly = setOf(
            WorkspaceFeature.EXTENDED_BRUSHES,
            WorkspaceFeature.LAYERS,
            WorkspaceFeature.CANVAS_FORMAT_ADVANCED_IO,
        )

        assertEquals(WorkspaceFeature.entries.toSet(), carnetOnlyOrShared + atelierOnly)

        carnetOnlyOrShared.forEach { feature ->
            assertTrue("$feature doit être disponible dans le Carnet", feature.availableIn(WorkspaceMode.CARNET))
            assertTrue("$feature doit être disponible dans l'Atelier", feature.availableIn(WorkspaceMode.ATELIER))
        }
        atelierOnly.forEach { feature ->
            assertFalse("$feature doit être réservé à l'Atelier", feature.availableIn(WorkspaceMode.CARNET))
            assertTrue("$feature doit être disponible dans l'Atelier", feature.availableIn(WorkspaceMode.ATELIER))
        }
    }

    @Test
    fun onExitAtelierPreservesActiveBrushAndCommitsActiveSelection() {
        val result = onExitAtelier(
            activeBrushId = 4,
            hasActiveSelection = true,
            activeExtendedBrushId = "atelier_gouache",
            activeCustomBrushId = null,
        )

        assertEquals(WorkspaceMode.CARNET, result.mode)
        assertEquals(4, result.activeBrushId)
        assertEquals("atelier_gouache", result.activeExtendedBrushId)
        assertNull(result.activeCustomBrushId)
        assertTrue(result.shouldCommitSelection)
        assertTrue(result.shouldClearSelection)
    }

    @Test
    fun onExitAtelierWithoutSelectionDoesNotCommitOrClear() {
        val result = onExitAtelier(
            activeBrushId = 1,
            hasActiveSelection = false,
        )

        assertEquals(WorkspaceMode.CARNET, result.mode)
        assertEquals(1, result.activeBrushId)
        assertNull(result.activeExtendedBrushId)
        assertNull(result.activeCustomBrushId)
        assertFalse(result.shouldCommitSelection)
        assertFalse(result.shouldClearSelection)
    }
}
