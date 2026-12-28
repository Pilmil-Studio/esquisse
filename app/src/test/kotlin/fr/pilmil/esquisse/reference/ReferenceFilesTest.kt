package fr.pilmil.esquisse.reference

import fr.pilmil.esquisse.library.SimpleJson
import kotlinx.coroutines.runBlocking
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.File

class ReferenceFilesTest {
    @get:Rule
    val tmp = TemporaryFolder()

    private fun sheet(vararg files: String): File = tmp.newFolder().also { dir ->
        files.forEach { File(dir, it).writeText(it) }
    }

    private fun cite(dir: File, vararg images: String) {
        val fields = if (images.isEmpty()) {
            mapOf("id" to "f")
        } else {
            ReferenceState(0f, 0f, 0.3f, images = images.toList()).toJsonFields()
        }
        File(dir, "meta.json").writeText(SimpleJson.formatObject(fields))
    }

    private fun left(dir: File) = ReferenceBoard.FILES.filter { File(dir, it).isFile }

    @Test
    fun aFullBoardReservesNothingSoNoImageIsOverwritten() {
        assertNull(ReferenceFiles.reserve(sheet(), ReferenceBoard.FILES))
    }

    @Test
    fun reservedSlotsAreDistinctUntilReleased() = runBlocking {
        val dir = sheet()
        val first = ReferenceFiles.reserve(dir, listOf("reference.jpg"))!!
        val second = ReferenceFiles.reserve(dir, listOf("reference.jpg"))!!
        assertEquals(listOf("reference-2.jpg", "reference-3.jpg"), listOf(first, second))

        ReferenceFiles.release(dir, first).join()

        assertEquals(first, ReferenceFiles.reserve(dir, listOf("reference.jpg")))
    }

    // Retirer B puis importer C et D avant le nettoyage : C, écrit dans la place de B, n'est pas encore cité.
    @Test
    fun cleanupKeepsAnImportInProgress() = runBlocking {
        val dir = sheet("reference.jpg", "reference-2.jpg")
        cite(dir, "reference.jpg")
        val file = ReferenceFiles.reserve(dir, listOf("reference.jpg"))!!
        File(dir, file).writeText("C")

        ReferenceFiles.cleanupLater(dir, 0L).join()

        assertEquals("C", File(dir, file).readText())

        ReferenceFiles.persist { cite(dir, "reference.jpg", file) }
        ReferenceFiles.release(dir, file).join()
        ReferenceFiles.cleanupLater(dir, 0L).join()
        assertEquals(listOf("reference.jpg", "reference-2.jpg"), left(dir))
    }

    @Test
    fun cleanupFollowsTheMetadataWrittenBeforeIt() = runBlocking {
        val dir = sheet("reference.jpg", "reference-2.jpg")
        cite(dir, "reference.jpg", "reference-2.jpg")
        val pending = ReferenceFiles.cleanupLater(dir, 50L)

        ReferenceFiles.persist { cite(dir, "reference.jpg") }
        pending.join()

        assertEquals(listOf("reference.jpg"), left(dir))
    }

    @Test
    fun aClosedReferenceIsErasedButUnreadableMetadataErasesNothing() {
        val closed = sheet("reference.jpg")
        cite(closed)
        ReferenceFiles.cleanup(closed)
        assertEquals(emptyList<String>(), left(closed))

        val unreadable = sheet("reference.jpg")
        File(unreadable, "meta.json").writeText("{")
        ReferenceFiles.cleanup(unreadable)
        assertNotNull(left(unreadable).singleOrNull())
    }
}
