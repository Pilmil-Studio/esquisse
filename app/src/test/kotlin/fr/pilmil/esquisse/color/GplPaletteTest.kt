package fr.pilmil.esquisse.color

import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.File

class GplPaletteTest {

    @get:Rule
    val tempFolder = TemporaryFolder()

    @Test
    fun roundTripGpl() {
        val file = File(tempFolder.root, "test.gpl")
        val palette = GplPalette(
            name = "Test Palette",
            columns = 4,
            entries = listOf(
                GplPalette.GplEntry(255, 0, 0, "Red"),
                GplPalette.GplEntry(0, 255, 0, "Green"),
            )
        )

        GplPalette.write(palette, file)
        assertTrue(file.isFile)

        val loaded = GplPalette.read(file)
        assertNotNull(loaded)
        assertEquals("Test Palette", loaded!!.name)
        assertEquals(4, loaded.columns)
        assertEquals(2, loaded.entries.size)
        assertEquals("Red", loaded.entries[0].name)
        assertEquals(255, loaded.entries[0].r)
        assertEquals(0, loaded.entries[0].g)
        assertEquals(0, loaded.entries[0].b)
        assertEquals(0xFFFF0000.toInt(), loaded.entries[0].argb)
    }

    @Test
    fun invalidGplReturnsNull() {
        val file = File(tempFolder.root, "invalid.gpl")
        file.writeText("Not a GIMP Palette header\n255 0 0 Red")
        assertNull(GplPalette.read(file))

        val emptyFile = File(tempFolder.root, "empty.gpl")
        emptyFile.writeText("")
        assertNull(GplPalette.read(emptyFile))
    }

    @Test
    fun parseAndFormatRoundTrip() {
        val palette = GplPalette(
            name = "Sketch",
            columns = 0,
            entries = listOf(
                GplPalette.GplEntry(12, 34, 56, "#0C2238"),
                GplPalette.GplEntry(255, 128, 0, "#FF8000"),
            ),
        )

        val formatted = GplPalette.format(palette)
        val parsed = GplPalette.parse(formatted.lines())

        assertNotNull(parsed)
        assertEquals("Sketch", parsed!!.name)
        assertEquals(2, parsed.entries.size)
        assertEquals(12, parsed.entries[0].r)
        assertEquals(34, parsed.entries[0].g)
        assertEquals(56, parsed.entries[0].b)
        assertEquals("#0C2238", parsed.entries[0].name)
        assertEquals("#FF8000", parsed.entries[1].name)
        assertNull(GplPalette.parse(emptyList()))
        assertNull(GplPalette.parse(listOf("Invalid header", "255 0 0 Red")))
    }
}
