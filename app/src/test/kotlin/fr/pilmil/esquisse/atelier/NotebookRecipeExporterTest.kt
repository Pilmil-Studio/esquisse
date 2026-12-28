package fr.pilmil.esquisse.atelier

import java.io.File
import kotlinx.coroutines.runBlocking
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder

class NotebookRecipeExporterTest {
    @get:Rule val folder = TemporaryFolder()

    @Test
    fun createsTheExportFolderAndItsMissingParent() {
        val directory = File(folder.root, "exports/lot")
        runBlocking { NotebookRecipeExporter.export(NotebookExportPlan(emptyList(), emptyList()), directory) }
        assertTrue(directory.isDirectory)
    }
}
