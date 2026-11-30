package fr.pilmil.esquisse.library

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.File

class ThumbnailTest {

    @get:Rule
    val tempFolder = TemporaryFolder()

    @Test
    fun thumbnailPathMatchesFeuilletDirectoryAndStandardName() {
        val sheetDir = File(tempFolder.root, "carnet-1/feuillet-42")
        val expected = File(sheetDir, "thumb.png")

        val resolved = ThumbnailService.thumbnailFileFor(sheetDir)
        assertEquals(expected.absolutePath, resolved.absolutePath)
        assertEquals(LibraryRepository.THUMB_FILE, resolved.name)

        val repo = LibraryRepository(tempFolder.root) { 1000L }
        val carnet = repo.createCarnet("Carnet Test")
        val feuillet = repo.createFeuillet(carnet.meta.id, "Feuillet Test")
        assertNotNull(feuillet)
        assertEquals("thumb.png", feuillet!!.thumbFile.name)
        assertEquals(feuillet.dir.absolutePath, feuillet.thumbFile.parentFile?.absolutePath)
    }

    @Test
    fun atomicWriteWritesCorrectlyAndCleansTemporaryFiles() {
        val target = File(tempFolder.root, "feuillet-1/thumb.png")
        val samplePngBytes = byteArrayOf(-119, 80, 78, 71, 13, 10, 26, 10, 0, 0, 0, 13)

        // Écriture initiale avec création des dossiers parents
        LibraryRepository.atomicWriteBytes(target, samplePngBytes)
        assertTrue("Le fichier cible doit exister", target.isFile)
        assertEquals(samplePngBytes.size.toLong(), target.length())
        org.junit.Assert.assertArrayEquals(samplePngBytes, target.readBytes())

        val tmpFile = File(target.parentFile, ".${target.name}.tmp")
        assertFalse("Le fichier temporaire .tmp doit avoir été renommé/supprimé", tmpFile.exists())

        // Écriture écrasant le fichier existant de façon atomique
        val updatedBytes = byteArrayOf(-119, 80, 78, 71, 99, 98, 97)
        LibraryRepository.atomicWriteBytes(target, updatedBytes)
        assertTrue(target.isFile)
        assertEquals(updatedBytes.size.toLong(), target.length())
        org.junit.Assert.assertArrayEquals(updatedBytes, target.readBytes())
        assertFalse(tmpFile.exists())
    }

    @Test
    fun decisionVignetteManquanteIdentifiesMissingEmptyOrDirectory() {
        val nonExistent = File(tempFolder.root, "does_not_exist/thumb.png")
        assertTrue("Fichier inexistant -> vignette manquante", ThumbnailService.isThumbnailMissing(nonExistent))
        assertTrue("Null -> vignette manquante", ThumbnailService.isThumbnailMissing(null as File?))

        val emptyFile = File(tempFolder.root, "empty_thumb.png").apply { createNewFile() }
        assertTrue("Fichier de 0 octet -> vignette manquante", ThumbnailService.isThumbnailMissing(emptyFile))

        val directoryAsThumb = File(tempFolder.root, "dir_thumb.png").apply { mkdirs() }
        assertTrue("Répertoire au lieu d'un fichier -> vignette manquante", ThumbnailService.isThumbnailMissing(directoryAsThumb))

        val validFile = File(tempFolder.root, "valid_thumb.png").apply {
            writeBytes(byteArrayOf(-119, 80, 78, 71))
        }
        assertFalse("Fichier non vide -> vignette présente", ThumbnailService.isThumbnailMissing(validFile))
    }

    @Test
    fun findFeuilletsMissingThumbnailsFiltersCorrectly() {
        val carnetDir = File(tempFolder.root, "carnet-1")
        val sheet1Dir = File(carnetDir, "sheet-1").apply { mkdirs() }
        val sheet2Dir = File(carnetDir, "sheet-2").apply { mkdirs() }
        val sheet3Dir = File(carnetDir, "sheet-3").apply { mkdirs() }
        val sheet4Dir = File(carnetDir, "sheet-4").apply { mkdirs() }

        // Feuillet 1 : aucun fichier thumb.png
        val f1 = FeuilletEntry("carnet-1", FeuilletMeta("sheet-1", "Sheet 1", createdAtMs = 1000L, updatedAtMs = 1000L), sheet1Dir, File(sheet1Dir, "thumb.png"))

        // Feuillet 2 : thumb.png vide (0 octet)
        val f2Thumb = File(sheet2Dir, "thumb.png").apply { createNewFile() }
        val f2 = FeuilletEntry("carnet-1", FeuilletMeta("sheet-2", "Sheet 2", createdAtMs = 1000L, updatedAtMs = 1000L), sheet2Dir, f2Thumb)

        // Feuillet 3 : thumb.png valide avec des octets
        val f3Thumb = File(sheet3Dir, "thumb.png").apply { writeBytes(byteArrayOf(-119, 80, 78, 71)) }
        val f3 = FeuilletEntry("carnet-1", FeuilletMeta("sheet-3", "Sheet 3", createdAtMs = 1000L, updatedAtMs = 1000L), sheet3Dir, f3Thumb)

        // Feuillet 4 : aucun fichier thumb.png
        val f4 = FeuilletEntry("carnet-1", FeuilletMeta("sheet-4", "Sheet 4", createdAtMs = 1000L, updatedAtMs = 1000L), sheet4Dir, File(sheet4Dir, "thumb.png"))

        val allFeuillets = listOf(f1, f2, f3, f4)
        val missing = ThumbnailService.findFeuilletsMissingThumbnails(allFeuillets)

        assertEquals(3, missing.size)
        assertEquals(listOf("sheet-1", "sheet-2", "sheet-4"), missing.map { it.meta.id })
    }
}
