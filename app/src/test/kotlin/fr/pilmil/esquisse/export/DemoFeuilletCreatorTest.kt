package fr.pilmil.esquisse.export

import fr.pilmil.esquisse.atelier.WorkspaceMode
import fr.pilmil.esquisse.library.LibraryRepository
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder

class DemoFeuilletCreatorTest {

    @get:Rule
    val tempFolder = TemporaryFolder()

    @Test
    fun createsThreeLayerDemoOnlyWhenLibraryIsEmpty() {
        val repo = LibraryRepository(tempFolder.newFolder("lib"))
        var recordedLayers: List<DemoLayerSpec> = emptyList()
        val writer = DemoDocumentWriter { _, _, _, layers ->
            recordedLayers = layers
        }

        val demo = DemoFeuilletCreator.ensureDemoIfLibraryEmpty(
            repository = repo,
            writer = writer,
            carnetTitle = "Découverte",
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

        // Ne doit jamais écraser ni ajouter si un carnet existe déjà.
        val second = DemoFeuilletCreator.ensureDemoIfLibraryEmpty(
            repository = repo,
            writer = writer,
            carnetTitle = "Découverte",
            feuilletTitle = "Exemple 2",
            layerColorsName = "Couleurs",
            layerSketchName = "Croquis",
            layerInkName = "Encrage",
        )
        assertNull(second)
        assertEquals(1, repo.listCarnets().size)
    }
}
