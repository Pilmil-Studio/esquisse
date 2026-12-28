package fr.pilmil.esquisse.atelier

import androidx.test.ext.junit.runners.AndroidJUnit4
import androidx.test.platform.app.InstrumentationRegistry
import fr.pilmil.esquisse.engine.EsquisseConstants
import fr.pilmil.esquisse.engine.EsquisseEngine
import fr.pilmil.esquisse.engine.EsquisseFiles
import fr.pilmil.esquisse.library.LibraryRepository
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import java.io.File

@RunWith(AndroidJUnit4::class)
class SheetLinkInstrumentedTest {

    @Test
    fun linkSurvivesReopeningProtectsItsSourceAndDetaches() {
        val context = InstrumentationRegistry.getInstrumentation().targetContext
        val root = File(context.cacheDir, "sheet-link-test").apply { deleteRecursively() }
        try {
            val repository = LibraryRepository(root)
            val carnet = repository.createCarnet("Essai")
            val source = repository.createFeuillet(carnet.meta.id, "Source")!!
            val target = repository.createFeuillet(carnet.meta.id, "Cible")!!

            withDocument(source.dir) { assertEquals(EsquisseConstants.ES_OK, it.layerSetName(1, "Encre")) }
            val linkable = EsquisseFiles.linkableLayers(source.dir.absolutePath).single()
            assertEquals("Encre", linkable.name)

            var linked = 0
            withDocument(target.dir) { engine ->
                linked = engine.addSheetLink(source.dir.name, linkable.id, 1)
                assertTrue("lien refusé : $linked", linked > 0)
            }
            assertEquals(setOf(source.dir.name), EsquisseFiles.sheetDependencies(target.dir.absolutePath))
            assertFalse(repository.deleteFeuillet(carnet.meta.id, source.meta.id))
            assertTrue(source.dir.isDirectory)

            withDocument(target.dir) { engine ->
                val link = engine.sheetLink(linked)!!
                assertEquals(source.dir.name, link.sheetId)
                assertTrue(link.readable)
                val copy = engine.layerDuplicate(linked)
                assertEquals(source.dir.name, engine.sheetLink(copy)?.sheetId)
                assertEquals(EsquisseConstants.ES_OK, engine.detachLinkedRaster(copy))
                assertEquals(EsquisseConstants.ES_OK, engine.detachLinkedRaster(linked))
                assertNull(engine.sheetLink(linked))
            }
            assertTrue(EsquisseFiles.sheetDependencies(target.dir.absolutePath).isEmpty())
            assertTrue(repository.deleteFeuillet(carnet.meta.id, source.meta.id))
        } finally {
            root.deleteRecursively()
        }
    }

    private fun withDocument(dir: File, block: (EsquisseEngine) -> Unit) {
        val engine = EsquisseEngine(64L shl 20, 512, 512, 1f, headless = true)
        try {
            assertEquals(EsquisseConstants.ES_OK, engine.docOpen(dir.absolutePath))
            block(engine)
            assertEquals(EsquisseConstants.ES_OK, engine.docCheckpoint())
            assertEquals(EsquisseConstants.ES_OK, engine.docClose())
        } finally {
            engine.destroy()
        }
    }
}
