package fr.pilmil.esquisse.ui

import fr.pilmil.esquisse.engine.EsquisseConstants
import fr.pilmil.esquisse.prefs.BrushAdjustment
import fr.pilmil.esquisse.prefs.BrushTipStore
import fr.pilmil.esquisse.prefs.CustomBrush
import fr.pilmil.esquisse.prefs.CustomBrushStore
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.File
import java.nio.ByteBuffer

class BrushBatchImportTest {
    @get:Rule
    val folder = TemporaryFolder()

    private lateinit var store: CustomBrushStore
    private lateinit var tipDir: File
    private lateinit var tips: BrushTipStore

    @Before
    fun setUp() {
        store = CustomBrushStore(File(folder.root, "brushes.json"))
        tipDir = File(folder.root, "tips")
        tips = BrushTipStore(tipDir)
    }

    private fun brush(name: String) =
        CustomBrush(id = name, name = name, basePresetId = EsquisseConstants.BRUSH_PENCIL, adjustment = BrushAdjustment(grain = 0.3f))

    private fun esq(name: String) = BrushFile("$name.esqbrush", CustomBrushStore.encodeEsqBrush(brush(name)).toByteArray())

    /** Pointe GIMP version 1, 4 × 4, un octet par pixel. */
    private fun gbr(): BrushFile {
        val buf = ByteBuffer.allocate(20 + 16).putInt(20).putInt(1).putInt(4).putInt(4).putInt(1)
        repeat(16) { buf.put((it * 16).toByte()) }
        return BrushFile("pointe.gbr", buf.array())
    }

    @Test
    fun severalFormatsAreImportedTogether() {
        val result = BrushBatchImport.run(sequenceOf(esq("A"), gbr(), esq("B")), tips, store)
        assertEquals(3, result.added.size)
        assertEquals(result.brushes, store.loadAll())
        assertTrue(result.rejected.isEmpty())
        assertFalse(result.libraryFull)
    }

    @Test
    fun aBrokenFileDoesNotStopTheOthers() {
        val result = BrushBatchImport.run(
            sequenceOf(BrushFile("illisible.abr", null), BrushFile("casse.esqbrush", "{".toByteArray()), esq("A")),
            tips,
            store,
        )
        assertEquals(listOf("illisible.abr", "casse.esqbrush"), result.rejected)
        assertEquals(listOf("A"), result.added.map { it.name })
    }

    @Test
    fun aFullLibraryIsReportedAndLeavesNoOrphanTip() {
        store.saveAll((1..CustomBrushStore.MAX_CUSTOM_BRUSHES).map { brush("b$it") })
        val result = BrushBatchImport.run(sequenceOf(gbr()), tips, store)
        assertTrue(result.libraryFull)
        assertTrue(result.added.isEmpty())
        assertTrue(tipDir.listFiles().orEmpty().isEmpty())
    }
}
