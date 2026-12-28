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
    fun swatchIdentitySurvivesLegacyLoadReorderReplacementAndRemoval() {
        val file = File(tempFolder.root, "palettes.json")
        file.writeText("""{"version":1,"palettes":[{"id":"p","name":"Carnet","colors":[1,2,3]}]}""")
        val store = UserPalettesStore(file)
        val target = store.load().single().swatchIds[1]
        store.arrange("p", PaletteArrange.REVERSE)
        store.moveColor("p", 1, 0)
        store.replaceColor("p", target, 4)
        store.removeColor("p", 1)
        val palette = store.load().single()
        assertEquals(listOf(4, 1), palette.colors)
        assertEquals(target, palette.swatchIds.first())
        store.addColor("p", 2)
        assertFalse(store.load().single().swatchIds.last() == target)
    }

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

    @Test
    fun createWithColorsDeduplicatesAndCapsAt30() {
        val file = File(tempFolder.root, "palettes.json")
        val store = UserPalettesStore(file)
        store.create("First")

        val inputColors = listOf(10, 20, 10) + (100..135).toList()
        val result = store.createWithColors("From Drawing", inputColors)

        assertEquals(2, result.size)
        val created = result.last()
        assertEquals("From Drawing", created.name)
        assertEquals(30, created.colors.size)
        assertEquals(10, created.colors[0])
        assertEquals(20, created.colors[1])
        assertEquals(100, created.colors[2])
        assertEquals(127, created.colors[29])
    }

    @Test
    fun restoreReinsertsAtBoundedIndexAndSkipsExistingId() {
        val file = File(tempFolder.root, "palettes.json")
        val store = UserPalettesStore(file)
        val p1 = store.create("One")[0]
        val p2 = store.create("Two")[1]
        val p3 = store.create("Three")[2]

        store.delete(p2.id)
        assertEquals(2, store.load().size)

        // Restore at original index
        val restored = store.restore(p2, 1)
        assertEquals(listOf(p1.id, p2.id, p3.id), restored.map { it.id })

        // Restoring an already existing id does nothing
        val unchanged = store.restore(p2.copy(name = "Modified"), 0)
        assertEquals(listOf(p1.id, p2.id, p3.id), unchanged.map { it.id })
        assertEquals("Two", unchanged[1].name)

        // Out-of-bounds index is clamped
        store.delete(p1.id)
        val clamped = store.restore(p1, 99)
        assertEquals(listOf(p2.id, p3.id, p1.id), clamped.map { it.id })
    }
}
