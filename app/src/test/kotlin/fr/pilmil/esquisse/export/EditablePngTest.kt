package fr.pilmil.esquisse.export

import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertThrows
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.ByteArrayOutputStream
import java.util.Base64

class EditablePngTest {
    @get:Rule val folder = TemporaryFolder()

    @Test
    fun projectPreservesPixelsAndIsProtectedByPngCrc() {
        val plain = Base64.getDecoder().decode(
            "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAIAAACQd1PeAAAADElEQVR4nGNQckkDAAFYAM11wf4aAAAAAElFTkSuQmCC",
        )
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
}
