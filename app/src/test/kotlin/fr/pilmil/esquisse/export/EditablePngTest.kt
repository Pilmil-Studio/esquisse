package fr.pilmil.esquisse.export

import fr.pilmil.esquisse.color.UserPalettesStore
import fr.pilmil.esquisse.library.LibraryRepository
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertThrows
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.ByteArrayOutputStream
import java.io.File
import java.util.Base64
import java.util.zip.ZipEntry
import java.util.zip.ZipOutputStream

class EditablePngTest {
    @get:Rule val folder = TemporaryFolder()

    @Test
    fun projectPreservesPixelsAndIsProtectedByPngCrc() {
        val plain = plainPng()
        val payload = byteArrayOf(11, 22, 33, 44)
        val archive = folder.newFile().apply { writeBytes(payload) }
        val png = ByteArrayOutputStream().apply {
            EditablePng.attachProject(plain.inputStream(), this, archive)
        }.toByteArray()

        assertArrayEquals(plain.copyOf(plain.size - 12), png.copyOf(plain.size - 12))
        val extracted = ByteArrayOutputStream()
        EditablePng.extractProject(png.inputStream(), extracted)
        assertArrayEquals(payload, extracted.toByteArray())

        png[png.size - 17] = (png[png.size - 17].toInt() xor 1).toByte()
        assertThrows(IllegalArgumentException::class.java) {
            EditablePng.extractProject(png.inputStream(), ByteArrayOutputStream())
        }
        assertThrows(IllegalArgumentException::class.java) {
            EditablePng.extractProject(plain.inputStream(), ByteArrayOutputStream())
        }
    }

    @Test
    fun corruptMetadataWithValidCrcLeavesCarnetAndPalettesUntouched() {
        val root = folder.newFolder()
        val repository = LibraryRepository(root)
        val carnet = repository.createCarnet("Destination")
        checkNotNull(repository.createFeuillet(carnet.meta.id, "Dessin existant"))
        val beforeCarnet = carnet.dir.walkTopDown().associate {
            it.relativeTo(carnet.dir).path to if (it.isFile) it.readText() else null
        }
        val paletteFile = File(root, "palettes.json")
        UserPalettesStore(paletteFile).createWithColors("Encre", listOf(0xFF112233.toInt()))
        val beforePalettes = paletteFile.readBytes()

        val importedPalettes = folder.newFile()
        UserPalettesStore(importedPalettes).createWithColors("Ocre", listOf(0xFFAA5500.toInt()))
        val archive = folder.newFile()
        ZipOutputStream(archive.outputStream()).use { zip ->
            val entries = mapOf(
                "meta.json" to """{"title":""".toByteArray(),
                "state.bin" to byteArrayOf(1), // La validation du JSON précède la lecture native du document.
                "palettes.json" to importedPalettes.readBytes(),
            )
            for ((path, bytes) in entries) {
                zip.putNextEntry(ZipEntry("v1/$path"))
                zip.write(bytes)
                zip.closeEntry()
            }
        }
        val png = ByteArrayOutputStream().apply {
            EditablePng.attachProject(plainPng().inputStream(), this, archive)
        }.toByteArray()

        val failure = assertThrows(IllegalArgumentException::class.java) {
            EditablePng.restore(png.inputStream(), repository, carnet.meta.id, root)
        }
        assertEquals("meta.json illisible", failure.message)
        assertEquals(beforeCarnet, carnet.dir.walkTopDown().associate {
            it.relativeTo(carnet.dir).path to if (it.isFile) it.readText() else null
        })
        assertArrayEquals(beforePalettes, paletteFile.readBytes())
    }

    private fun plainPng(): ByteArray = Base64.getDecoder().decode(
        "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAIAAACQd1PeAAAADElEQVR4nGNQckkDAAFYAM11wf4aAAAAAElFTkSuQmCC",
    )

}
