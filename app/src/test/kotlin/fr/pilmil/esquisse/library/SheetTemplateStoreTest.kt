package fr.pilmil.esquisse.library

import fr.pilmil.esquisse.engine.PaperFormat
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.File

class SheetTemplateStoreTest {
    @get:Rule
    val tmp = TemporaryFolder()

    private val dir: File by lazy { File(tmp.root, SheetTemplateStore.DIRECTORY) }
    private val store by lazy { SheetTemplateStore(dir) }

    private fun template(id: String = "t1", name: String = "Planche A5") = SheetTemplate(
        id = id,
        name = name,
        widthPx = 1240,
        heightPx = 1754,
        physicalPaper = PaperFormat(148.0, 210.0, 213),
        paperColorArgb = PaperTint.GOLDEN_CREAM.argb,
        paperTexture = PaperTexture.WATERCOLOR.code,
        paperGrain = 0.07f,
        layers = listOf(
            SheetTemplateLayer("Encrage \"fin\"", 1f, 0, visible = true),
            SheetTemplateLayer("Ombres", 0.5f, 1, visible = false),
        ),
        createdAtMs = 10L,
    )

    @Test
    fun emptyWhenNothingSaved() {
        assertTrue(store.list().isEmpty())
    }

    @Test
    fun savedTemplateSurvivesReopeningWithEverySettingAndLayerOrder() {
        assertTrue(store.save(template()))
        assertEquals(listOf(template()), SheetTemplateStore(dir).list())
    }

    @Test
    fun templateWithoutPhysicalPaperAndDefaultGrainRoundTrips() {
        val screen = template().copy(physicalPaper = null, paperGrain = -1f)
        assertTrue(store.save(screen))
        assertEquals(listOf(screen), store.list())
    }

    @Test
    fun listIsSortedByNameIgnoringCase() {
        store.save(template("a", "zine"))
        store.save(template("b", "Affiche"))
        store.save(template("c", "carte"))
        assertEquals(listOf("Affiche", "carte", "zine"), store.list().map { it.name })
    }

    @Test
    fun savingSameIdReplacesAndLeavesNoTemporaryFile() {
        store.save(template())
        store.save(template(name = "Autre"))
        assertEquals(listOf("Autre"), store.list().map { it.name })
        assertEquals(listOf("t1.json"), dir.list().orEmpty().toList())
    }

    @Test
    fun renameTrimsAndKeepsContent() {
        store.save(template())
        assertTrue(store.rename("t1", "  Storyboard  "))
        assertEquals(listOf(template(name = "Storyboard")), store.list())
    }

    @Test
    fun renameRefusesBlankNameAndUnknownId() {
        store.save(template())
        assertFalse(store.rename("t1", "   "))
        assertFalse(store.rename("absent", "Nom"))
        assertEquals(listOf("Planche A5"), store.list().map { it.name })
    }

    @Test
    fun deleteRemovesOnlyTheTargetedTemplate() {
        store.save(template("a", "a"))
        store.save(template("b", "b"))
        assertTrue(store.delete("a"))
        assertEquals(listOf("b"), store.list().map { it.id })
        assertFalse(store.delete("a"))
    }

    @Test
    fun corruptedFilesAreSkippedAndKeptOnDisk() {
        store.save(template())
        val broken = listOf(
            "tronque.json" to "{\"version\": 1, \"name\": ",
            "vide.json" to "",
            "types.json" to "{\"version\": 1, \"name\": \"x\", \"widthPx\": \"large\"}",
            "futur.json" to File(dir, "t1.json").readText().replace("\"version\": 1", "\"version\": 99"),
        )
        broken.forEach { (name, text) -> File(dir, name).writeText(text) }
        File(dir, "binaire.json").writeBytes(byteArrayOf(0, -1, 7, 123))

        assertEquals(listOf("t1"), store.list().map { it.id })
        assertTrue(broken.all { File(dir, it.first).exists() })
    }

    @Test
    fun invalidTemplatesAreRefused() {
        assertFalse(store.save(template(name = " ")))
        assertFalse(store.save(template().copy(widthPx = 0)))
        assertFalse(store.save(template().copy(layers = emptyList())))
        assertFalse(store.save(template(id = "../evasion")))
        assertFalse(File(tmp.root, "evasion.json").exists())
        assertTrue(store.list().isEmpty())
    }

    @Test
    fun saveFailsWithoutCrashWhenDirectoryCannotExist() {
        val blocker = tmp.newFile("bloque")
        assertFalse(SheetTemplateStore(File(blocker, "gabarits")).save(template()))
    }

    @Test
    fun outOfRangeValuesAreBoundedOnRead() {
        store.save(template())
        val file = File(dir, "t1.json")
        file.writeText(file.readText().replace("\"opacity\": 0.5", "\"opacity\": 7.0"))
        assertEquals(1f, store.list().single().layers[1].opacity, 0f)
    }

    @Test
    fun deviceLimitsAreReported() {
        val t = template()
        assertEquals(null, t.limitExceeded(maxSide = 2048, maxArea = 2048L * 2048, maxLayers = 24))
        assertEquals(TemplateLimit.CANVAS, t.limitExceeded(maxSide = 1500, maxArea = 2048L * 2048, maxLayers = 24))
        assertEquals(TemplateLimit.CANVAS, t.limitExceeded(maxSide = 2048, maxArea = 1_000_000, maxLayers = 24))
        assertEquals(TemplateLimit.LAYERS, t.limitExceeded(maxSide = 2048, maxArea = 2048L * 2048, maxLayers = 1))
    }
}
