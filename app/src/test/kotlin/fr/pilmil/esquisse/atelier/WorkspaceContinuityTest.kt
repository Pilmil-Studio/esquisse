package fr.pilmil.esquisse.atelier

import fr.pilmil.esquisse.library.LibraryRepository
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder

/** Continuité Carnet → Atelier → Carnet (spécification 18, lot 0, partie JVM). */
class WorkspaceContinuityTest {
    @get:Rule
    val tempFolder = TemporaryFolder()

    @Test
    fun newSheetOpensInCarnet() {
        val repo = LibraryRepository(tempFolder.root) { 1_000L }
        val carnet = repo.createCarnet("Carnet")
        val sheet = repo.createFeuillet(carnet.meta.id, "Neuf")!!
        assertEquals(WorkspaceMode.CARNET, sheet.meta.workspaceMode)
        assertEquals(WorkspaceMode.CARNET, repo.readFeuilletMeta(sheet.dir).workspaceMode)
    }

    @Test
    fun savedModeIsRestoredOnReopen() {
        val repo = LibraryRepository(tempFolder.root) { 1_000L }
        val carnet = repo.createCarnet("Carnet")
        val sheet = repo.createFeuillet(carnet.meta.id, "Illustration")!!

        repo.saveFeuilletWorkspaceMode(sheet.dir, WorkspaceMode.ATELIER)
        assertEquals(WorkspaceMode.ATELIER, repo.readFeuilletMeta(sheet.dir).workspaceMode)

        repo.saveFeuilletWorkspaceMode(sheet.dir, WorkspaceMode.CARNET)
        assertEquals(WorkspaceMode.CARNET, repo.readFeuilletMeta(sheet.dir).workspaceMode)
    }

    @Test
    fun everyModeSurvivesStorageRoundTrip() {
        WorkspaceMode.entries.forEach {
            assertEquals(it, WorkspaceMode.fromStorage(it.toStorage()))
        }
    }

    @Test
    fun atelierIsASupersetOfCarnet() {
        WorkspaceFeature.entries
            .filter { it.availableIn(WorkspaceMode.CARNET) }
            .forEach { assertTrue("$it doit rester disponible dans l'Atelier", it.availableIn(WorkspaceMode.ATELIER)) }
    }

    @Test
    fun roundTripKeepsBasicBrushAndColorFeaturesInBothModes() {
        listOf(WorkspaceFeature.BASIC_BRUSHES, WorkspaceFeature.COLOR_AND_RECENT_HISTORY).forEach { feature ->
            WorkspaceMode.entries.forEach { assertTrue(feature.availableIn(it)) }
        }
    }

    @Test
    fun exitAtelierKeepsEachKindOfActiveBrush() {
        val extended = onExitAtelier(activeBrushId = 3, hasActiveSelection = false, activeExtendedBrushId = "atelier_encre")
        assertEquals(3, extended.activeBrushId)
        assertEquals("atelier_encre", extended.activeExtendedBrushId)
        assertNull(extended.activeCustomBrushId)

        val custom = onExitAtelier(activeBrushId = 2, hasActiveSelection = false, activeCustomBrushId = "perso-1")
        assertEquals(2, custom.activeBrushId)
        assertNull(custom.activeExtendedBrushId)
        assertEquals("perso-1", custom.activeCustomBrushId)
    }

    @Test
    fun exitAtelierAlwaysReturnsCarnetAndIsStable() {
        val first = onExitAtelier(activeBrushId = 5, hasActiveSelection = true, activeExtendedBrushId = "x")
        val second = onExitAtelier(
            activeBrushId = first.activeBrushId,
            hasActiveSelection = false,
            activeExtendedBrushId = first.activeExtendedBrushId,
        )
        assertEquals(WorkspaceMode.CARNET, first.mode)
        assertEquals(WorkspaceMode.CARNET, second.mode)
        assertEquals(first.activeBrushId, second.activeBrushId)
        assertEquals(first.activeExtendedBrushId, second.activeExtendedBrushId)
    }
}
