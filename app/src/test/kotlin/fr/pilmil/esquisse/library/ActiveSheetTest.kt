package fr.pilmil.esquisse.library

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.File

/** Feuillet actif par carnet (repli vers l'original) et adoption de variante récupérable après arrêt brutal. */
class ActiveSheetTest {

    @get:Rule
    val tempFolder = TemporaryFolder()

    private var now = 1_000L
    private val repo by lazy { LibraryRepository(tempFolder.root) { now += 10; now } }

    private class Setup(val carnetId: String, val original: FeuilletEntry, val variant: FeuilletEntry)

    private fun setup(): Setup {
        val cid = repo.createCarnet("Carnet").meta.id
        val original = repo.createFeuillet(cid, "Portrait")!!
        val variant = repo.createFeuillet(cid, "Portrait (variante)")!!
        repo.setVariantInfo(cid, variant.meta.id, original.meta.id, 12, "Cheveux courts")
        return Setup(cid, original, variant)
    }

    private fun entry(id: String, parent: String? = null, updated: Long) = FeuilletEntry(
        carnetId = "c",
        meta = FeuilletMeta(id = id, title = id, createdAtMs = 1, updatedAtMs = updated, parentId = parent),
        dir = File(id),
        thumbFile = File(id, "thumb.png"),
    )

    // ---- Résolution pure ----

    @Test
    fun resolveKeepsStoredSheetWhenPresent() {
        val sheets = listOf(entry("o", updated = 5), entry("v", parent = "o", updated = 9))
        assertEquals("o", LibraryRepository.resolveActiveSheet("o", sheets)?.meta?.id)
        assertEquals("v", LibraryRepository.resolveActiveSheet("v", sheets)?.meta?.id)
    }

    @Test
    fun resolveWithoutStoredPicksMostRecent() {
        val sheets = listOf(entry("o", updated = 5), entry("v", parent = "o", updated = 9))
        assertEquals("v", LibraryRepository.resolveActiveSheet(null, sheets)?.meta?.id)
    }

    @Test
    fun resolveFallsBackToMostRecentOriginalWhenVariantIsGone() {
        val sheets = listOf(
            entry("o1", updated = 5),
            entry("o2", updated = 8),
            entry("v", parent = "o1", updated = 99),
        )
        assertEquals("o2", LibraryRepository.resolveActiveSheet("deleted", sheets)?.meta?.id)
    }

    @Test
    fun resolveHandlesEmptyAndOrphans() {
        assertNull(LibraryRepository.resolveActiveSheet("x", emptyList()))
        // Variante dont le parent n'existe plus : elle compte comme un original.
        val orphan = listOf(entry("v", parent = "gone", updated = 3))
        assertEquals("v", LibraryRepository.resolveActiveSheet("deleted", orphan)?.meta?.id)
    }

    // ---- Persistance ----

    @Test
    fun openingASheetMakesItActiveAndSurvivesRestart() {
        val s = setup()
        assertNull(repo.readActiveSheetId(s.carnetId))
        repo.markFeuilletOpened(s.carnetId, s.variant.meta.id)

        val reopened = LibraryRepository(tempFolder.root)
        assertEquals(s.variant.meta.id, reopened.readActiveSheetId(s.carnetId))
        assertEquals(s.variant.meta.id, reopened.activeFeuillet(s.carnetId)?.meta?.id)

        repo.markFeuilletOpened(s.carnetId, s.original.meta.id)
        assertEquals(s.original.meta.id, repo.activeFeuillet(s.carnetId)?.meta?.id)
    }

    @Test
    fun activeIsPerCarnet() {
        val s = setup()
        val other = repo.createCarnet("Autre").meta.id
        val otherSheet = repo.createFeuillet(other, "Autre feuillet")!!
        repo.markFeuilletOpened(s.carnetId, s.variant.meta.id)
        repo.markFeuilletOpened(other, otherSheet.meta.id)
        assertEquals(s.variant.meta.id, repo.activeFeuillet(s.carnetId)?.meta?.id)
        assertEquals(otherSheet.meta.id, repo.activeFeuillet(other)?.meta?.id)
    }

    @Test
    fun setActiveRejectsUnknownOrUnsafeIds() {
        val s = setup()
        assertFalse(repo.setActiveFeuillet(s.carnetId, "inconnu"))
        assertFalse(repo.setActiveFeuillet(s.carnetId, ""))
        assertFalse(repo.setActiveFeuillet(s.carnetId, "../${s.original.meta.id}"))
        assertFalse(repo.setActiveFeuillet(s.carnetId, ".hidden"))
        assertNull(repo.readActiveSheetId(s.carnetId))
    }

    @Test
    fun deletingTheActiveVariantFallsBackToItsOriginal() {
        val s = setup()
        repo.markFeuilletOpened(s.carnetId, s.variant.meta.id)
        assertTrue(repo.deleteFeuillet(s.carnetId, s.variant.meta.id))
        assertEquals(s.original.meta.id, repo.readActiveSheetId(s.carnetId))
        assertEquals(s.original.meta.id, repo.activeFeuillet(s.carnetId)?.meta?.id)
    }

    @Test
    fun deletingAnotherSheetKeepsTheActiveOne() {
        val s = setup()
        repo.markFeuilletOpened(s.carnetId, s.original.meta.id)
        assertTrue(repo.deleteFeuillet(s.carnetId, s.variant.meta.id))
        assertEquals(s.original.meta.id, repo.readActiveSheetId(s.carnetId))
    }

    @Test
    fun activeVariantRemovedBehindOurBackFallsBackToOriginal() {
        val s = setup()
        repo.markFeuilletOpened(s.carnetId, s.variant.meta.id)
        s.variant.dir.deleteRecursively()
        assertEquals(s.original.meta.id, repo.activeFeuillet(s.carnetId)?.meta?.id)
    }

    @Test
    fun activeMarkerIsNotListedAsASheet() {
        val s = setup()
        repo.markFeuilletOpened(s.carnetId, s.original.meta.id)
        assertEquals(2, repo.listFeuillets(s.carnetId).size)
    }

    // ---- Adoption atomique ----

    @Test
    fun adoptionSwapsRolesLeavesNoJournalAndActivatesTheVariant() {
        val s = setup()
        assertTrue(repo.adoptVariant(s.carnetId, s.variant.meta.id, "Avant adoption"))
        val adopted = repo.findFeuillet(s.carnetId, s.variant.meta.id)!!.meta
        val former = repo.findFeuillet(s.carnetId, s.original.meta.id)!!.meta
        assertNull(adopted.parentId)
        assertEquals("Portrait", adopted.title)
        assertEquals(s.variant.meta.id, former.parentId)
        assertEquals("Portrait (variante)", former.title)
        assertEquals("Avant adoption", former.branchName)
        assertEquals(s.variant.meta.id, repo.readActiveSheetId(s.carnetId))
        assertFalse(File(repo.carnetsRoot, "${s.carnetId}/.adoption.json").exists())
    }

    @Test
    fun adoptingTwiceIsRefusedWithoutDamage() {
        val s = setup()
        assertTrue(repo.adoptVariant(s.carnetId, s.variant.meta.id, "Avant"))
        assertFalse(repo.adoptVariant(s.carnetId, s.variant.meta.id, "Avant"))
        assertEquals(s.variant.meta.id, repo.findFeuillet(s.carnetId, s.original.meta.id)!!.meta.parentId)
    }

    @Test
    fun interruptedAdoptionIsReplayedOnNextRead() {
        val s = setup()
        val carnetDir = File(repo.carnetsRoot, s.carnetId)
        // Arrêt brutal après l'écriture du journal, avant toute modification des feuillets.
        File(carnetDir, ".adoption.json").writeText(journal(s, "Avant adoption"))

        val sheets = repo.listFeuillets(s.carnetId).associateBy { it.meta.id }
        assertNull(sheets.getValue(s.variant.meta.id).meta.parentId)
        assertEquals("Portrait", sheets.getValue(s.variant.meta.id).meta.title)
        assertEquals(s.variant.meta.id, sheets.getValue(s.original.meta.id).meta.parentId)
        assertEquals("Avant adoption", sheets.getValue(s.original.meta.id).meta.branchName)
        assertFalse(File(carnetDir, ".adoption.json").exists())
        assertEquals(s.variant.meta.id, repo.readActiveSheetId(s.carnetId))
    }

    @Test
    fun adoptionInterruptedBetweenTheTwoWritesIsCompleted() {
        val s = setup()
        val carnetDir = File(repo.carnetsRoot, s.carnetId)
        File(carnetDir, ".adoption.json").writeText(journal(s, "Avant adoption"))
        // Seul le feuillet variante a été réécrit : l'arbre est incohérent (deux racines, deux titres identiques).
        repo.setVariantInfo(s.carnetId, s.variant.meta.id, null, 0, null)
        repo.renameFeuillet(s.carnetId, s.variant.meta.id, "Portrait")

        val former = repo.listFeuillets(s.carnetId).first { it.meta.id == s.original.meta.id }.meta
        assertEquals(s.variant.meta.id, former.parentId)
        assertEquals("Portrait (variante)", former.title)
        assertEquals("Avant adoption", former.branchName)
        assertFalse(File(carnetDir, ".adoption.json").exists())
    }

    @Test
    fun replayingAnAdoptionTwiceGivesTheSameResult() {
        val s = setup()
        val carnetDir = File(repo.carnetsRoot, s.carnetId)
        repo.adoptVariant(s.carnetId, s.variant.meta.id, "Avant adoption")
        val first = repo.listFeuillets(s.carnetId).associate { it.meta.id to (it.meta.title to it.meta.parentId) }
        File(carnetDir, ".adoption.json").writeText(journal(s, "Avant adoption"))
        val second = repo.listFeuillets(s.carnetId).associate { it.meta.id to (it.meta.title to it.meta.parentId) }
        assertEquals(first, second)
    }

    @Test
    fun corruptJournalIsDroppedAndTreeStaysUntouched() {
        val s = setup()
        val carnetDir = File(repo.carnetsRoot, s.carnetId)
        File(carnetDir, ".adoption.json").writeText("{ pas du json")
        val sheets = repo.listFeuillets(s.carnetId).associateBy { it.meta.id }
        assertEquals(s.original.meta.id, sheets.getValue(s.variant.meta.id).meta.parentId)
        assertNull(sheets.getValue(s.original.meta.id).meta.parentId)
        assertFalse(File(carnetDir, ".adoption.json").exists())
        assertNotNull(repo.findFeuillet(s.carnetId, s.variant.meta.id))
    }

    @Test
    fun journalForMissingSheetIsDiscarded() {
        val s = setup()
        val carnetDir = File(repo.carnetsRoot, s.carnetId)
        File(carnetDir, ".adoption.json").writeText(journal(s, "Avant adoption"))
        s.variant.dir.deleteRecursively()
        assertEquals(1, repo.listFeuillets(s.carnetId).size)
        assertFalse(File(carnetDir, ".adoption.json").exists())
        assertNull(repo.findFeuillet(s.carnetId, s.original.meta.id)!!.meta.parentId)
    }

    /** Plan d'adoption tel que `adoptVariant` l'écrit : la variante prend le rôle de l'original, et inversement. */
    private fun journal(s: Setup, previousBranchName: String): String = """
        {
          "variantId": "${s.variant.meta.id}",
          "parentId": "${s.original.meta.id}",
          "nowMs": 5000,
          "variant": {"title": "Portrait", "forkStep": 0},
          "parent": {"title": "Portrait (variante)", "parentId": "${s.variant.meta.id}", "forkStep": 12, "branchName": "$previousBranchName"}
        }
    """.trimIndent()
}
