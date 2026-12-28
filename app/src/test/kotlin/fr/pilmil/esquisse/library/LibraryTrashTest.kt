package fr.pilmil.esquisse.library

import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.File

class LibraryTrashTest {

    @get:Rule
    val tempFolder = TemporaryFolder()

    private val drawing = byteArrayOf(1, 2, 3, 4)

    private fun repo() = LibraryRepository(tempFolder.root, sheetDependencies = { dir ->
        File(dir, "deps").takeIf { it.isFile }?.readLines()?.toSet().orEmpty()
    })

    private fun LibraryRepository.sheet(carnetId: String, title: String): FeuilletEntry =
        createFeuillet(carnetId, title)!!.also {
            File(it.dir, "state.bin").writeBytes(drawing)
            File(it.dir, "journal").mkdir()
            File(it.dir, "journal/0001").writeBytes(drawing)
        }

    private fun LibraryRepository.meta(carnetId: String, id: String) = findFeuillet(carnetId, id)!!.meta

    @Test
    fun carnetComesBackWithItsContent() {
        val repo = repo()
        val carnet = repo.createCarnet("Voyage")
        val sheet = repo.sheet(carnet.meta.id, "Port")
        repo.setFeuilletPinned(carnet.meta.id, sheet.meta.id, true)

        assertTrue(repo.trashCarnet(carnet.meta.id))
        assertTrue(repo.listCarnets().isEmpty())
        val entry = repo().listTrash().single()
        assertEquals(TrashKind.CARNET, entry.kind)
        assertEquals("Voyage", entry.title)

        assertTrue(repo.restoreTrash(entry.id, "restauré"))
        assertTrue(repo.listTrash().isEmpty())
        val restored = repo.listCarnets().single()
        assertEquals("Voyage", restored.meta.title)
        assertEquals(setOf(sheet.meta.id), repo.readPinnedSheetIds(restored))
        assertArrayEquals(drawing, File(restored.feuillets.single().dir, "state.bin").readBytes())
        assertArrayEquals(drawing, File(restored.feuillets.single().dir, "journal/0001").readBytes())
    }

    @Test
    fun sheetRestoreRecreatesItsCarnetThenTheCarnetMergesBack() {
        val repo = repo()
        val id = repo.createCarnet("Voyage").meta.id
        val first = repo.sheet(id, "Port")
        val second = repo.sheet(id, "Phare")
        assertTrue(repo.trashFeuillet(id, first.meta.id))
        assertTrue(repo.trashCarnet(id))

        val entries = repo.listTrash()
        assertTrue(repo.restoreTrash(entries.single { it.kind == TrashKind.FEUILLET }.id, "restauré"))
        assertEquals("Voyage", repo.listCarnets().single().meta.title)
        assertEquals(listOf(first.meta.id), repo.listFeuillets(id).map { it.meta.id })

        assertTrue(repo.restoreTrash(entries.single { it.kind == TrashKind.CARNET }.id, "restauré"))
        assertEquals(setOf(first.meta.id, second.meta.id), repo.listFeuillets(id).map { it.meta.id }.toSet())
        assertTrue(repo.listTrash().isEmpty())
    }

    @Test
    fun parentSheetRecoversItsVariantsTraceAndPin() {
        val repo = repo()
        val id = repo.createCarnet("C").meta.id
        val root = repo.sheet(id, "Original")
        val middle = repo.sheet(id, "Branche")
        val leaf = repo.sheet(id, "Feuille")
        repo.setVariantInfo(id, middle.meta.id, root.meta.id, 3, "b")
        repo.setVariantInfo(id, leaf.meta.id, middle.meta.id, 7, "c")
        repo.saveFeuilletTrace(root.dir, middle.meta.id, 0.5f)

        assertTrue(repo.trashFeuillet(id, middle.meta.id))
        assertEquals(root.meta.id, repo.meta(id, leaf.meta.id).parentId)
        assertNull(repo.meta(id, root.meta.id).traceSheetId)

        assertTrue(repo.restoreTrash(repo.listTrash().single().id, "restauré"))
        assertEquals(root.meta.id, repo.meta(id, middle.meta.id).parentId)
        assertEquals(middle.meta.id, repo.meta(id, leaf.meta.id).parentId)
        assertEquals(7, repo.meta(id, leaf.meta.id).forkStep)
        assertEquals(middle.meta.id, repo.meta(id, root.meta.id).traceSheetId)
    }

    @Test
    fun variantTrashedAfterItsParentIsStillReattached() {
        val repo = repo()
        val id = repo.createCarnet("C").meta.id
        val root = repo.sheet(id, "Original")
        val leaf = repo.sheet(id, "Feuille")
        repo.setVariantInfo(id, leaf.meta.id, root.meta.id, 2, "b")
        assertTrue(repo.trashFeuillet(id, root.meta.id))
        assertTrue(repo.trashFeuillet(id, leaf.meta.id))

        fun restore(sheetId: String) =
            assertTrue(repo.restoreTrash(repo.listTrash().single { it.itemId == sheetId }.id, "restauré"))
        restore(root.meta.id)
        restore(leaf.meta.id)
        assertEquals(root.meta.id, repo.meta(id, leaf.meta.id).parentId)
        assertEquals(2, repo.meta(id, leaf.meta.id).forkStep)
    }

    @Test
    fun linkedSheetsAreRestoredTogether() {
        val repo = repo()
        val id = repo.createCarnet("C").meta.id
        val source = repo.sheet(id, "Source")
        val linked = repo.sheet(id, "Lié")
        File(linked.dir, "deps").writeText(source.meta.id)

        assertFalse(repo.trashFeuillet(id, source.meta.id))
        assertTrue(repo.trashFeuillet(id, linked.meta.id))
        assertTrue(repo.trashFeuillet(id, source.meta.id))

        assertTrue(repo.restoreTrash(repo.listTrash().single { it.itemId == linked.meta.id }.id, "restauré"))
        assertEquals(setOf(source.meta.id, linked.meta.id), repo.listFeuillets(id).map { it.meta.id }.toSet())
        assertTrue(repo.listTrash().isEmpty())
    }

    @Test
    fun nameCollisionsAreSuffixedAndNothingIsOverwritten() {
        val repo = repo()
        val id = repo.createCarnet("Voyage").meta.id
        val old = repo.sheet(id, "Port")
        repo.trashFeuillet(id, old.meta.id)
        repo.sheet(id, "Port")
        assertTrue(repo.restoreTrash(repo.listTrash().single().id, "restauré"))
        assertEquals(setOf("Port", "Port (restauré)"), repo.listFeuillets(id).map { it.meta.title }.toSet())

        repo.trashCarnet(id)
        repo.createCarnet("Voyage")
        assertTrue(repo.restoreTrash(repo.listTrash().single().id, "restauré"))
        assertEquals(setOf("Voyage", "Voyage (restauré)"), repo.listCarnets().map { it.meta.title }.toSet())
    }

    @Test
    fun interruptedMoveIsCompletedOrAbandonedAtRestart() {
        val repo = repo()
        val id = repo.createCarnet("C").meta.id
        val root = repo.sheet(id, "Original")
        val leaf = repo.sheet(id, "Feuille")
        repo.setVariantInfo(id, leaf.meta.id, root.meta.id, 1, "b")
        val entry = File(repo.carnetsRoot, ".corbeille/element-1")

        // Fiche écrite, dossier pas encore déplacé : rien n'est perdu et l'entrée disparaît.
        entry.mkdirs()
        val json = """{"kind":"feuillet","carnetId":"$id","itemId":"${root.meta.id}",""" +
            """"children":{"${leaf.meta.id}":1},"pending":"delete"}"""
        File(entry, "entry.json").writeText(json)
        assertTrue(repo().listTrash().isEmpty())
        assertEquals(2, repo.listFeuillets(id).size)

        // Dossier déplacé, liens pas encore mis à jour : le déplacement est terminé.
        entry.mkdirs()
        File(entry, "entry.json").writeText(json)
        assertTrue(root.dir.renameTo(File(entry, "contenu")))
        val reopened = repo()
        assertNull(reopened.listCarnets().single().feuillets.single().meta.parentId)
        assertTrue(reopened.restoreTrash(reopened.listTrash().single().id, "restauré"))
        assertEquals(root.meta.id, reopened.meta(id, leaf.meta.id).parentId)

        // Restauration interrompue après le renommage.
        entry.mkdirs()
        File(entry, "entry.json").writeText(
            """{"kind":"feuillet","carnetId":"$id","itemId":"${root.meta.id}","targetId":"${root.meta.id}","pending":"restore"}""",
        )
        assertTrue(repo().listTrash().isEmpty())
        assertFalse(entry.exists())
        assertArrayEquals(drawing, File(root.dir, "state.bin").readBytes())
    }

    @Test
    fun permanentDeletionAndEmptying() {
        val repo = repo()
        repo.trashCarnet(repo.createCarnet("A").meta.id)
        repo.trashCarnet(repo.createCarnet("B").meta.id)
        assertFalse(repo.deleteTrash(".."))
        assertTrue(repo.deleteTrash(repo.listTrash().first().id))
        assertEquals(1, repo.listTrash().size)
        assertTrue(repo.emptyTrash())
        assertTrue(repo.listTrash().isEmpty())
    }
}
