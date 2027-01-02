package fr.pilmil.esquisse.export

import android.graphics.BitmapFactory
import androidx.test.ext.junit.runners.AndroidJUnit4
import androidx.test.platform.app.InstrumentationRegistry
import fr.pilmil.esquisse.color.UserPalettesStore
import fr.pilmil.esquisse.engine.EsquisseConstants
import fr.pilmil.esquisse.engine.EsquisseEngine
import fr.pilmil.esquisse.library.LibraryRepository
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotEquals
import org.junit.Assert.assertTrue
import org.junit.Assert.assertThrows
import org.junit.Test
import org.junit.runner.RunWith
import java.io.File
import java.nio.file.Files
import java.util.zip.ZipEntry
import java.util.zip.ZipFile
import java.util.zip.ZipOutputStream

@RunWith(AndroidJUnit4::class)
class EditablePngInstrumentedTest {
    @Test
    fun exportedPngDisplaysAndRestoresAnEditableCopy() {
        val cache = InstrumentationRegistry.getInstrumentation().targetContext.cacheDir
        val root = Files.createTempDirectory(cache.toPath(), "editable-png").toFile()
        try {
            val repository = LibraryRepository(root)
            val carnet = repository.createCarnet("Essai")
            val sheet = checkNotNull(repository.createFeuillet(carnet.meta.id, "Traits"))
            val paletteFile = File(root, "palettes.json")
            val palettes = UserPalettesStore(paletteFile).createWithColors("Encre", listOf(-1, -16777216))
            var history = 0
            withDocument(sheet.dir) { engine ->
                val layer = engine.layerAdd(1)
                assertTrue(layer > 0)
                assertEquals(EsquisseConstants.ES_OK, engine.layerSetActive(layer))
                assertEquals(EsquisseConstants.ES_OK, engine.layerSetName(layer, "Encre"))
                assertEquals(EsquisseConstants.ES_OK, engine.maskAdd(layer, 0))
                assertTrue(engine.fill(32f, 32f, 0xFF224466.toInt(), 0f, 0, false) >= 0)
                history = engine.historyCount()
                assertEquals(EsquisseConstants.ES_OK, engine.docCheckpoint())
            }
            val png = File(root, "traits.png")
            png.outputStream().use { EditablePng.export(repository.findFeuillet(carnet.meta.id, sheet.meta.id)!!, paletteFile, root, it) }
            val preview = checkNotNull(BitmapFactory.decodeFile(png.path))
            assertEquals(512, preview.width)
            assertEquals(0xFF224466.toInt(), preview.getPixel(32, 32))
            preview.recycle()

            val targetRoot = File(root, "destination")
            val target = LibraryRepository(targetRoot)
            val destination = target.createCarnet("Import")
            val broken = pngWithBrokenMetadata(png, root)
            assertThrows(IllegalArgumentException::class.java) {
                broken.inputStream().buffered().use { EditablePng.restore(it, target, destination.meta.id, root) }
            }
            assertTrue(target.listFeuillets(destination.meta.id).isEmpty())
            assertTrue(!File(targetRoot, "palettes.json").exists())
            val restored = png.inputStream().buffered().use { EditablePng.restore(it, target, destination.meta.id, root) }
            assertNotEquals(sheet.meta.id, restored.meta.id)
            assertEquals(palettes, UserPalettesStore(File(targetRoot, "palettes.json")).load())
            withDocument(restored.dir) { engine ->
                assertTrue(engine.layers().any { it.name == "Encre" && it.hasMask })
                assertEquals(history, engine.historyCount())
            }
            val bytes = png.readBytes()
            assertTrue(runCatching {
                EditablePng.restore(bytes.copyOf(bytes.size - 5).inputStream(), target, destination.meta.id, root)
            }.isFailure)
            assertEquals(1, target.listFeuillets(destination.meta.id).size)
        } finally {
            root.deleteRecursively()
        }
    }

    private fun pngWithBrokenMetadata(png: File, root: File): File {
        val archive = File(root, "source.zip")
        archive.outputStream().use { output ->
            png.inputStream().buffered().use { EditablePng.extractProject(it, output) }
        }
        val invalid = File(root, "broken.zip")
        ZipFile(archive).use { source ->
            ZipOutputStream(invalid.outputStream()).use { output ->
                for (entry in source.entries()) {
                    output.putNextEntry(ZipEntry(entry.name))
                    if (entry.name == "v1/meta.json") {
                        output.write("{".toByteArray())
                    } else {
                        source.getInputStream(entry).use { it.copyTo(output) }
                    }
                    output.closeEntry()
                }
            }
        }
        val raster = File(root, "raster.png")
        val bitmap = checkNotNull(BitmapFactory.decodeFile(png.path))
        try {
            raster.outputStream().use { check(bitmap.compress(android.graphics.Bitmap.CompressFormat.PNG, 100, it)) }
        } finally {
            bitmap.recycle()
        }
        return File(root, "broken.png").apply {
            outputStream().use { output ->
                raster.inputStream().buffered().use { EditablePng.attachProject(it, output, invalid) }
            }
        }
    }

    private fun withDocument(dir: File, action: (EsquisseEngine) -> Unit) {
        val engine = EsquisseEngine(64L shl 20, 512, 512, 1f, headless = true)
        try {
            assertEquals(EsquisseConstants.ES_OK, engine.docOpen(dir.absolutePath))
            action(engine)
            assertEquals(EsquisseConstants.ES_OK, engine.docClose())
        } finally {
            engine.destroy()
        }
    }
}
