package fr.pilmil.esquisse.library

import java.io.File
import org.junit.Assert.assertEquals
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder

class VariantDiskTest {
    @get:Rule
    val tmp = TemporaryFolder()

    @Test
    fun countsEveryFileOfTheSheetIncludingSubfolders() {
        val dir = tmp.newFolder("feuillet")
        File(dir, "state.bin").writeBytes(ByteArray(10))
        File(dir, "tiles").mkdir()
        File(dir, "tiles/a.pack").writeBytes(ByteArray(32))
        assertEquals(42L, sheetDiskBytes(dir))
        assertEquals(0L, sheetDiskBytes(File(dir, "absent")))
    }
}
