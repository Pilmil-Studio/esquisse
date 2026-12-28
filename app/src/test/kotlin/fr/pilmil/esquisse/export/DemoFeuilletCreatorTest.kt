package fr.pilmil.esquisse.export

import fr.pilmil.esquisse.atelier.WorkspaceMode
import fr.pilmil.esquisse.library.LibraryRepository
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.File
import java.io.IOException

class DemoFeuilletCreatorTest {

    @get:Rule
    val tempFolder = TemporaryFolder()

    @Test
    fun addsThreeLayerDemoBesideTheBlankSheet() {
        val repo = LibraryRepository(tempFolder.newFolder("lib"))
        val blank = repo.ensureInitialFeuillet()
        repo.setActiveFeuillet(blank.carnetId, blank.meta.id)
        var recordedLayers: List<DemoLayerSpec> = emptyList()
        val writer = DemoDocumentWriter { dir, _, _, layers ->
            recordedLayers = layers
            File(dir, "state.bin").writeText("document fabriqué")
        }

        val demo = DemoFeuilletCreator.addDemo(
            repository = repo,
            writer = writer,
            carnetId = blank.carnetId,
            feuilletTitle = "Exemple",
            layerColorsName = "Couleurs",
            layerSketchName = "Croquis",
            layerInkName = "Encrage",
        )

        assertNotNull(demo)
        assertEquals(3, recordedLayers.size)
        assertEquals("Couleurs", recordedLayers[0].name)
        assertEquals("Croquis", recordedLayers[1].name)
        assertEquals(0.6f, recordedLayers[1].opacity, 0.001f)
        assertEquals("Encrage", recordedLayers[2].name)
        assertEquals(WorkspaceMode.ATELIER, demo!!.meta.workspaceMode)
        // La feuille vierge reste celle que le carnet rouvre.
        assertEquals(setOf(blank.meta.id, demo.meta.id), repo.listFeuillets(blank.carnetId).map { it.meta.id }.toSet())
        assertEquals(blank.meta.id, repo.activeFeuillet(blank.carnetId)?.meta?.id)
    }

    @Test
    fun failedDemoLeavesNoEmptySheet() {
        val repo = LibraryRepository(tempFolder.newFolder("lib"))
        val blank = repo.ensureInitialFeuillet()
        val failure = runCatching {
            DemoFeuilletCreator.addDemo(
                repository = repo,
                writer = { _, _, _, _ -> throw IOException("disque plein") },
                carnetId = blank.carnetId,
                feuilletTitle = "Exemple",
                layerColorsName = "Couleurs",
                layerSketchName = "Croquis",
                layerInkName = "Encrage",
            )
        }

        assertTrue(failure.isFailure)
        assertEquals(listOf(blank.meta.id), repo.listCarnets().single().feuillets.map { it.meta.id })
    }
}
