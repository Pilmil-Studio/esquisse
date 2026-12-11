package fr.pilmil.esquisse.atelier

import fr.pilmil.esquisse.engine.MemoryBudgetResult
import fr.pilmil.esquisse.library.LibraryRepository
import kotlinx.coroutines.runBlocking
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.File

class SheetWorkspaceModeTest {
    @get:Rule
    val tempFolder = TemporaryFolder()

    @Test
    fun legacyMetaJsonWithoutWorkspaceModeDefaultsToCarnet() {
        val repo = LibraryRepository(tempFolder.root) { 1_000L }
        val carnet = repo.createCarnet("Carnet")
        val sheet = repo.createFeuillet(carnet.meta.id, "Ancien feuillet")
        assertNotNull(sheet)
        val sheetDir = sheet!!.dir

        File(sheetDir, LibraryRepository.META_FILE).writeText(
            """{"id":"${sheet.meta.id}","title":"Ancien feuillet","createdAtMs":1000,"updatedAtMs":1000}""",
            Charsets.UTF_8,
        )

        val loaded = repo.readFeuilletMeta(sheetDir)
        assertEquals(WorkspaceMode.CARNET, loaded.workspaceMode)
        assertEquals("Ancien feuillet", loaded.title)
    }

    @Test
    fun unknownWorkspaceModeInJsonDefaultsToCarnet() {
        val repo = LibraryRepository(tempFolder.root) { 1_000L }
        val carnet = repo.createCarnet("Carnet")
        val sheet = repo.createFeuillet(carnet.meta.id, "Feuillet inconnu")!!

        File(sheet.dir, LibraryRepository.META_FILE).writeText(
            """{"id":"${sheet.meta.id}","title":"Feuillet inconnu","workspaceMode":"STUDIO_V9","createdAtMs":1000,"updatedAtMs":1000}""",
            Charsets.UTF_8,
        )

        assertEquals(WorkspaceMode.CARNET, repo.readFeuilletMeta(sheet.dir).workspaceMode)
    }

    @Test
    fun roundTripAtelierAndBackToCarnetPreservesOtherMetadata() = runBlocking {
        var now = 1_000L
        val repo = LibraryRepository(tempFolder.root) {
            now += 100L
            now
        }
        val carnet = repo.createCarnet("Carnet")
        val sheet = repo.createFeuillet(carnet.meta.id, "Illustration")!!
        val initialUpdatedAt = sheet.meta.updatedAtMs
        val ops = SheetOps(repo, MemoryBudgetResult(200L shl 20, 100L shl 20, 2048, 2048))

        ops.saveWorkspaceMode(sheet, WorkspaceMode.ATELIER)
        val metaFile = File(sheet.dir, LibraryRepository.META_FILE)
        val atelierJson = metaFile.readText(Charsets.UTF_8)
        assertTrue(atelierJson.contains("\"workspaceMode\""))
        assertTrue(atelierJson.contains("ATELIER"))

        val reloadedAtelier = repo.readFeuilletMeta(sheet.dir)
        assertEquals(WorkspaceMode.ATELIER, reloadedAtelier.workspaceMode)
        assertEquals(initialUpdatedAt, reloadedAtelier.updatedAtMs)

        ops.saveWorkspaceMode(sheet, WorkspaceMode.CARNET)
        val carnetJson = metaFile.readText(Charsets.UTF_8)
        assertFalse(carnetJson.contains("\"workspaceMode\""))
        assertEquals(WorkspaceMode.CARNET, repo.readFeuilletMeta(sheet.dir).workspaceMode)
    }
}
