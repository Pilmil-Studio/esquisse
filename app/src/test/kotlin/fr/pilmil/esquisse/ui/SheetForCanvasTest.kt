package fr.pilmil.esquisse.ui

import fr.pilmil.esquisse.library.LibraryRepository
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder

/** Quel feuillet la toile affiche-t-elle quand on rouvre un carnet ou que le feuillet demandé a disparu. */
class SheetForCanvasTest {

    @get:Rule
    val tempFolder = TemporaryFolder()

    private var now = 1_000L
    private val repo by lazy { LibraryRepository(tempFolder.root) { now += 10; now } }

    private class Setup(val carnetId: String, val originalId: String, val variantId: String)

    private fun setup(): Setup {
        val carnetId = repo.createCarnet("Carnet").meta.id
        val original = repo.createFeuillet(carnetId, "Portrait")!!
        val variant = repo.createFeuillet(carnetId, "Portrait (variante)")!!
        repo.setVariantInfo(carnetId, variant.meta.id, original.meta.id, 12, "Cheveux courts")
        return Setup(carnetId, original.meta.id, variant.meta.id)
    }

    @Test
    fun requestedSheetIsKeptWhenItExists() {
        val s = setup()
        repo.markFeuilletOpened(s.carnetId, s.variantId)
        val sheet = sheetForCanvas(repo, repo.listCarnets(), s.carnetId, s.originalId)
        assertEquals(s.originalId, sheet?.meta?.id)
    }

    @Test
    fun requestedSheetNotYetInTheLoadedListIsFoundOnDisk() {
        val s = setup()
        assertEquals(s.variantId, sheetForCanvas(repo, emptyList(), s.carnetId, s.variantId)?.meta?.id)
    }

    @Test
    fun deletedActiveVariantFallsBackToItsOriginal() {
        val s = setup()
        repo.markFeuilletOpened(s.carnetId, s.variantId)
        val loaded = repo.listCarnets()
        assertTrue(repo.deleteFeuillet(s.carnetId, s.variantId))
        // Liste en mémoire périmée ou rechargée : le résultat est le même.
        assertEquals(s.originalId, sheetForCanvas(repo, loaded, s.carnetId, s.variantId)?.meta?.id)
        assertEquals(s.originalId, sheetForCanvas(repo, repo.listCarnets(), s.carnetId, s.variantId)?.meta?.id)
    }

    @Test
    fun noRequestedSheetReopensTheActiveVariant() {
        val s = setup()
        repo.markFeuilletOpened(s.carnetId, s.variantId)
        assertEquals(s.variantId, sheetForCanvas(repo, repo.listCarnets(), s.carnetId, "")?.meta?.id)
        repo.markFeuilletOpened(s.carnetId, s.originalId)
        assertEquals(s.originalId, sheetForCanvas(repo, repo.listCarnets(), s.carnetId, "")?.meta?.id)
    }

    @Test
    fun missingCarnetGivesNothingSoTheAppReturnsToTheGallery() {
        setup()
        assertNull(sheetForCanvas(repo, repo.listCarnets(), "inconnu", "inconnu"))
        // Aucun carnet choisi : jamais le dossier racine des carnets pris pour un carnet.
        assertNull(sheetForCanvas(repo, repo.listCarnets(), "", ""))
    }
}
