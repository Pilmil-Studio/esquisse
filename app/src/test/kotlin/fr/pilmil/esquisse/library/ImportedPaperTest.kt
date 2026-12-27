package fr.pilmil.esquisse.library

import fr.pilmil.esquisse.engine.ImportedPaper
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder

class ImportedPaperTest {
    @get:Rule
    val tmp = TemporaryFolder()

    private val repo by lazy { LibraryRepository(tmp.root) }

    private fun apply(paper: ImportedPaper): FeuilletMeta {
        val carnet = repo.createCarnet("Carnet").meta.id
        val sheet = checkNotNull(repo.createFeuillet(carnet, "Import"))
        repo.applyImportedPaper(carnet, sheet.meta.id, paper)
        return repo.readFeuilletMeta(sheet.dir)
    }

    @Test
    fun paperIsKeptInTheSheet() {
        val meta = apply(ImportedPaper(0x80ECE0C8.toInt(), 0.09f, "aquarelle"))

        assertEquals(0xFFECE0C8.toInt(), meta.paperColorArgb)
        assertEquals(0.09f, meta.paperGrain, 1e-6f)
        assertEquals(PaperTexture.WATERCOLOR.code, meta.paperTexture)
        assertEquals("aquarelle", meta.paperGrainId)
    }

    @Test
    fun foreignValuesAreBroughtBackInRange() {
        val meta = apply(ImportedPaper(0x00FFFFFF, 1f, " "))

        assertEquals(PaperTint.DEFAULT.argb, meta.paperColorArgb)
        assertEquals(PaperTexture.MAX_GRAIN, meta.paperGrain, 1e-6f)
        assertNull(meta.paperGrainId)
        assertEquals(0f, apply(ImportedPaper(0, Float.NaN, "")).paperGrain, 0f)
    }

    @Test
    fun nearestTextureMatchesTheKnownGrains() {
        PaperTexture.entries.forEach { assertEquals(it, PaperTexture.nearest(it.grain)) }
    }
}
