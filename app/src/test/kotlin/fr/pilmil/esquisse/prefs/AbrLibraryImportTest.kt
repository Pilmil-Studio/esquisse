package fr.pilmil.esquisse.prefs

import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.ByteArrayOutputStream
import java.io.DataOutputStream
import java.io.File

class AbrLibraryImportTest {
    @get:Rule
    val tmp = TemporaryFolder()

    private val tips by lazy { BrushTipStore(File(tmp.root, "brush-tips")) }
    private val brushes by lazy { CustomBrushStore(File(tmp.root, "brushes.json")) }

    @Test
    fun eachTipBecomesABrushTiedToItsBitmap() {
        val result = AbrBrushImporter.importIntoLibrary(pack(tip(8, 4, spacing = 25), tip(6, 6, spacing = 0)), "Encres.abr", tips, brushes)

        assertEquals(2, result.added.size)
        assertEquals(result.added, brushes.loadAll())
        val first = checkNotNull(result.added[0].adjustment.dynamics)
        // 25 % du diamètre = la moitié du rayon.
        assertEquals(0.5f, first.spacingRatio, 1e-6f)
        assertEquals(8 to 4, checkNotNull(tips.load(first.bitmapTipId)).let { it.width to it.height })
        val second = checkNotNull(result.added[1].adjustment.dynamics)
        assertEquals("espacement de la brosse de base", -1f, second.spacingRatio, 0f)
        assertEquals(6, tips.load(second.bitmapTipId)?.width)
    }

    @Test
    fun largeTipsAreReducedTo256Pixels() {
        val file = pack(tip(1024, 512, spacing = 10))

        assertTrue(AbrBrushImporter.parse(file, "a.abr").tips.all { it.mask.alpha.size <= 256 * 256 })
        val result = AbrBrushImporter.importIntoLibrary(file, "a.abr", tips, brushes)

        val stored = checkNotNull(tips.load(checkNotNull(result.added.single().adjustment.dynamics).bitmapTipId))
        assertEquals(256 to 128, stored.width to stored.height)
    }

    @Test
    fun fullLibraryKeepsItsBrushesAndReportsTheRest() {
        val existing = List(CustomBrushStore.MAX_CUSTOM_BRUSHES - 1) { CustomBrush("b$it", "Brosse $it", 0, BrushAdjustment()) }
        brushes.saveAll(existing)

        val result = AbrBrushImporter.importIntoLibrary(pack(tip(4, 4), tip(4, 4), tip(4, 4)), "a.abr", tips, brushes)

        assertEquals(1, result.added.size)
        assertTrue(result.libraryFull)
        assertEquals(existing, brushes.loadAll().dropLast(1))
        assertEquals(1, tipFiles())
    }

    @Test
    fun failedSaveRemovesTheTips() {
        val blocked = CustomBrushStore(File(tmp.newFile("fichier"), "brushes.json"))

        val result = AbrBrushImporter.importIntoLibrary(pack(tip(4, 4)), "a.abr", tips, blocked)

        assertTrue(result.saveFailed)
        assertTrue(result.added.isEmpty())
        assertEquals(0, tipFiles())
    }

    @Test
    fun unreadablePackAddsNothing() {
        val result = AbrBrushImporter.importIntoLibrary(byteArrayOf(9, 9, 9, 9), "a.abr", tips, brushes)

        assertNotNull(result.source.error)
        assertTrue(result.added.isEmpty())
        assertTrue(brushes.loadAll().isEmpty())
    }

    private fun tipFiles() = File(tmp.root, "brush-tips").listFiles().orEmpty().size

    private fun bytes(write: (DataOutputStream) -> Unit) = ByteArrayOutputStream().also { DataOutputStream(it).use(write) }.toByteArray()

    private fun pack(vararg records: ByteArray) = bytes { out ->
        out.writeShort(1)
        out.writeShort(records.size)
        records.forEach { out.write(it) }
    }

    private fun tip(width: Int, height: Int, spacing: Int = 10): ByteArray {
        val body = bytes { out ->
            out.writeInt(0)
            out.writeShort(spacing)
            out.writeByte(1)
            repeat(4) { out.writeShort(0) }
            out.writeInt(0)
            out.writeInt(0)
            out.writeInt(height)
            out.writeInt(width)
            out.writeShort(8)
            out.writeByte(0)
            out.write(ByteArray(width * height) { 200.toByte() })
        }
        return bytes { out ->
            out.writeShort(2)
            out.writeInt(body.size)
            out.write(body)
        }
    }
}
