package fr.pilmil.esquisse.prefs

import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.ByteArrayInputStream
import java.io.ByteArrayOutputStream
import java.io.DataOutputStream
import java.io.File
import java.io.IOException
import java.io.InputStream

class FontCatalogTest {
    @get:Rule
    val tmp = TemporaryFolder()

    private val dir by lazy { File(tmp.root, "fonts") }
    private val catalog by lazy { FontCatalog(dir) }

    @Test
    fun acceptsTheFourSfntSignatures() {
        val expected = mapOf(TRUETYPE to "ttf", APPLE to "ttf", OPENTYPE to "otf")
        for ((signature, extension) in expected) {
            val font = success(font(signature), "Police $signature.ttf")
            assertTrue(font.id, font.id.endsWith(".$extension"))
        }
        assertTrue(success(collection(), "Famille.ttc").id.endsWith(".ttc"))
        assertEquals(4, catalog.list().size)
    }

    @Test
    fun identifiersAreAcceptedByTheEngine() {
        val font = success(font(TRUETYPE), "../Élégante & très très très longue police d'écriture/Été.ttf")

        assertTrue(font.id, Regex("[A-Za-z0-9._-]{1,63}").matches(font.id))
        assertFalse(".." in font.id)
        assertEquals("Été", font.displayName)
        assertEquals(font, catalog.find(font.id))
    }

    @Test
    fun foreignAndDamagedFilesAreRefused() {
        assertEquals(FontImportError.NOT_A_FONT, failure("wOFF".toByteArray() + ByteArray(64)))
        assertEquals(FontImportError.NOT_A_FONT, failure(ByteArray(2)))
        assertEquals(FontImportError.DAMAGED, failure(byteArrayOf(0, 1, 0, 0)))
        assertEquals(FontImportError.DAMAGED, failure(font(TRUETYPE).let { it.copyOf(it.size - 1) }))
        assertEquals(FontImportError.DAMAGED, failure(font(TRUETYPE, tables = listOf("cmap", "head", "hhea", "hmtx", "maxp"))))
        assertEquals(FontImportError.DAMAGED, failure(collection().copyOf(14)))
        assertTrue(dir.listFiles().orEmpty().isEmpty())
    }

    @Test
    fun oversizedFileIsRefusedWithoutBeingReadToTheEnd() {
        var served = 0L
        val endless = object : InputStream() {
            override fun read() = 0
            override fun read(b: ByteArray, off: Int, len: Int): Int {
                served += len
                return len
            }
        }

        assertEquals(FontImportResult.Failure(FontImportError.TOO_LARGE), catalog.import(endless, "a.ttf"))
        assertTrue(served <= FontCatalog.MAX_FONT_BYTES + 128 * 1024)
        assertTrue(dir.listFiles().orEmpty().isEmpty())
    }

    @Test
    fun interruptedReadLeavesNoTrace() {
        val broken = object : InputStream() {
            override fun read(): Int = throw IOException("coupé")
        }

        assertEquals(FontImportResult.Failure(FontImportError.UNREADABLE), catalog.import(broken, "a.ttf"))
        assertTrue(dir.listFiles().orEmpty().isEmpty())
    }

    @Test
    fun sameFileIsStoredOnce() {
        val first = success(font(TRUETYPE), "Un.ttf")
        val again = catalog.import(ByteArrayInputStream(font(TRUETYPE)), "Deux.ttf")

        assertEquals(FontImportResult.Success(first, alreadyPresent = true), again)
        assertEquals(listOf(first), catalog.list())
    }

    @Test
    fun listIsSortedAndDeleteRemovesEverything() {
        val b = success(font(TRUETYPE), "banane.ttf")
        val a = success(font(OPENTYPE), "Abricot.otf")
        assertEquals(listOf("Abricot", "banane"), catalog.list().map { it.displayName })

        assertTrue(catalog.delete(a.id))
        assertFalse(catalog.delete(a.id))
        assertFalse(catalog.delete("../${b.id}"))
        assertEquals(listOf(b), catalog.list())
        assertTrue(catalog.delete(b.id))
        assertTrue(dir.listFiles().orEmpty().isEmpty())
    }

    @Test
    fun documentCopyIsAtomicAndReused() {
        val font = success(font(TRUETYPE), "Un.ttf")
        val doc = File(tmp.root, "feuillet/fonts")

        assertNull(FontCatalog.copyInto(doc, font.id) { throw IOException("disque plein") })
        assertTrue(doc.listFiles().orEmpty().isEmpty())

        val copy = checkNotNull(FontCatalog.copyInto(doc, font.id) { font.file.inputStream() })
        assertArrayEquals(font.file.readBytes(), copy.readBytes())
        catalog.delete(font.id)
        assertNotNull(FontCatalog.copyInto(doc, font.id) { error("déjà copiée") })
        assertNull(FontCatalog.copyInto(doc, "../x.ttf") { ByteArrayInputStream(ByteArray(1)) })
    }

    private fun success(bytes: ByteArray, name: String): ImportedFont =
        (catalog.import(ByteArrayInputStream(bytes), name) as FontImportResult.Success).font

    private fun failure(bytes: ByteArray): FontImportError =
        (catalog.import(ByteArrayInputStream(bytes), "a.ttf") as FontImportResult.Failure).error

    /** Répertoire SFNT cohérent avec des tables factices d'un octet. */
    private fun font(
        signature: Int,
        tables: List<String> = REQUIRED + if (signature == OPENTYPE) listOf("CFF ") else listOf("glyf", "loca"),
        start: Int = 0,
    ): ByteArray {
        val out = ByteArrayOutputStream()
        DataOutputStream(out).use { d ->
            d.writeInt(signature)
            d.writeShort(tables.size)
            repeat(3) { d.writeShort(0) }
            tables.forEachIndexed { i, tag ->
                d.writeBytes(tag)
                d.writeInt(0)
                d.writeInt(start + 12 + 16 * tables.size + i)
                d.writeInt(1)
            }
            d.write(ByteArray(tables.size) { 1 })
        }
        return out.toByteArray()
    }

    private fun collection(): ByteArray {
        val out = ByteArrayOutputStream()
        DataOutputStream(out).use { d ->
            d.writeInt(COLLECTION)
            d.writeInt(0x00010000)
            d.writeInt(1)
            d.writeInt(16)
            d.write(font(TRUETYPE, start = 16))
        }
        return out.toByteArray()
    }

    private companion object {
        const val TRUETYPE = 0x00010000
        const val OPENTYPE = 0x4F54544F
        const val APPLE = 0x74727565
        const val COLLECTION = 0x74746366
        val REQUIRED = listOf("cmap", "head", "hhea", "hmtx", "maxp")
    }
}
