package fr.pilmil.esquisse.backup

import androidx.test.ext.junit.runners.AndroidJUnit4
import androidx.test.platform.app.InstrumentationRegistry
import fr.pilmil.esquisse.color.UserPalette
import fr.pilmil.esquisse.color.UserPalettesStore
import fr.pilmil.esquisse.library.LibraryRepository
import org.junit.Assert.assertEquals
import org.junit.Test
import org.junit.runner.RunWith
import java.io.File
import java.nio.file.Files

@RunWith(AndroidJUnit4::class)
class PaletteBackupInstrumentedTest {
    @Test
    fun restoresPalettesIntoFreshLibrary() {
        val cache = InstrumentationRegistry.getInstrumentation().targetContext.cacheDir
        val root = Files.createTempDirectory(cache.toPath(), "palettes").toFile()
        try {
            val source = LibraryRepository(root)
            val carnet = source.createCarnet("Essai")
            val palettes = listOf(UserPalette("mer", "Océan", listOf(-1, -16777216), listOf("sel", "nuit")))
            UserPalettesStore(File(root, "palettes.json")).save(palettes)
            val bytes = CarnetBackupVault(source).exportCarnetToBytes(carnet.dir, "essai-palettes".toCharArray())
            val target = File(root, "destination")
            CarnetBackupVault(LibraryRepository(target)).restoreCarnetFromBytes(bytes, "essai-palettes".toCharArray())
            assertEquals(palettes, UserPalettesStore(File(target, "palettes.json")).load())
        } finally {
            root.deleteRecursively()
        }
    }
}
