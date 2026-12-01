package fr.pilmil.esquisse.color

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.File

class UserPalettesStoreTest {

    @get:Rule
    val tempFolder = TemporaryFolder()

    @Test
    fun roundTripSaveAndLoad() {
        val file = File(tempFolder.root, "palettes.json")
        val store = UserPalettesStore(file)
        
        val palettes = listOf(
            UserPalette(id = "p1", name = "Test Palette", colors = listOf(0xFFFF0000.toInt(), 0xFF00FF00.toInt()))
        )
        store.save(palettes)
        
        val loaded = store.load()
        assertEquals(1, loaded.size)
        assertEquals("p1", loaded[0].id)
        assertEquals("Test Palette", loaded[0].name)
        assertEquals(2, loaded[0].colors.size)
        assertEquals(0xFFFF0000.toInt(), loaded[0].colors[0])
    }

    @Test
    fun limitTo30ColorsAndNoDuplicates() {
        val file = File(tempFolder.root, "palettes.json")
        val store = UserPalettesStore(file)
        
        store.create("My Palette")
        val palettes = store.load()
        val id = palettes[0].id

        // Add colors up to 35, checking limit 30 and no duplicate
        for (i in 0..34) {
            store.addColor(id, i + 100)
        }
        // Try adding duplicate
        store.addColor(id, 101)

        val updated = store.load()[0]
        assertEquals(30, updated.colors.size)
        assertEquals(100, updated.colors[0])
        assertEquals(129, updated.colors[29])
    }

    @Test
    fun moveColorInPalette() {
        val file = File(tempFolder.root, "palettes.json")
        val store = UserPalettesStore(file)
        store.create("Move Test")
        val id = store.load()[0].id
        store.addColor(id, 10)
        store.addColor(id, 20)
        store.addColor(id, 30)

        store.moveColor(id, 0, 2)
        val colors = store.load()[0].colors
        assertEquals(listOf(20, 30, 10), colors)
    }

    @Test
    fun corruptedFileKeptAsAbimeAndUnknownVersionHandled() {
        val file = File(tempFolder.root, "palettes.json")
        file.writeText("invalid json content")
        val store = UserPalettesStore(file)

        val loaded = store.load()
        assertTrue(loaded.isEmpty())
        assertTrue(File(tempFolder.root, "palettes.json.abime").isFile)
        assertFalse(file.exists())

        // Test unknown version
        val file2 = File(tempFolder.root, "palettes2.json")
        file2.writeText("""{"version": 99, "palettes": []}""")
        val store2 = UserPalettesStore(file2)
        val loaded2 = store2.load()
        assertTrue(loaded2.isEmpty())
        assertTrue(File(tempFolder.root, "palettes2.json.abime").isFile)
    }
}
