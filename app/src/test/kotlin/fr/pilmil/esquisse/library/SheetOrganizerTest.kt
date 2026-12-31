package fr.pilmil.esquisse.library

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.File

class SheetOrganizerTest {

    @get:Rule
    val tempFolder = TemporaryFolder()

    private fun sheet(id: String, title: String, created: Long, updated: Long = created, parent: String? = null) =
        FeuilletEntry(
            carnetId = "c",
            meta = FeuilletMeta(id = id, title = title, createdAtMs = created, updatedAtMs = updated, parentId = parent),
            dir = File(id),
            thumbFile = File(id, "thumb.png"),
        )

    private val a = sheet("a", "Arbre", created = 10, updated = 50)
    private val b = sheet("b", "Bateau", created = 20, updated = 90)
    private val c = sheet("c", "chat", created = 30, updated = 10)
    private val av1 = sheet("av1", "Arbre (variante)", created = 40, updated = 100, parent = "a")
    private val av2 = sheet("av2", "Arbre (variante)", created = 60, updated = 5, parent = "a")
    private val av1x = sheet("av1x", "Arbre (variante)", created = 70, parent = "av1")
    private val all = listOf(c, av2, b, av1x, a, av1)

    private fun ids(list: List<FeuilletEntry>) = list.map { it.meta.id }

    @Test
    fun variantsStayRightAfterTheirOriginalWhateverTheSort() {
        assertEquals(listOf("b", "a", "av1", "av1x", "av2", "c"), ids(SheetOrganizer.order(all, SheetSort.RECENT)))
        assertEquals(listOf("a", "av1", "av1x", "av2", "b", "c"), ids(SheetOrganizer.order(all, SheetSort.CREATED)))
        // Tri par nom insensible à la casse : « chat » après « Bateau ».
        assertEquals(listOf("a", "av1", "av1x", "av2", "b", "c"), ids(SheetOrganizer.order(all, SheetSort.NAME)))
    }

    @Test
    fun manualOrderPutsUnknownSheetsAtTheEnd() {
        val order = SheetOrganizer.order(all, SheetSort.MANUAL, listOf("c", "a"))
        assertEquals(listOf("c", "a", "av1", "av1x", "av2", "b"), ids(order))
        assertEquals(listOf("a", "c", "b"), SheetOrganizer.moved(listOf("c", "a", "b"), "a", 0))
    }

    @Test
    fun variantTreeIsDepthFirstFromTheOriginal() {
        val tree = SheetOrganizer.variantTree(all, "av1x")
        assertEquals(listOf("a", "av1", "av1x", "av2"), tree.map { it.entry.meta.id })
        assertEquals(listOf(0, 1, 2, 1), tree.map { it.depth })
        assertTrue(tree.last().isLast)
        assertEquals(3, SheetOrganizer.variantCount(all, "a"))
        assertEquals(0, SheetOrganizer.variantCount(all, "b"))
    }

    @Test
    fun cyclesAndMissingParentsNeverHideASheet() {
        val x = sheet("x", "X", 1, parent = "y")
        val y = sheet("y", "Y", 2, parent = "x")
        val orphan = sheet("o", "O", 3, parent = "gone")
        val order = SheetOrganizer.order(listOf(x, y, orphan), SheetSort.CREATED)
        assertEquals(3, order.size)
        assertEquals(setOf("x", "y", "o"), ids(order).toSet())
    }

    @Test
    fun nextBranchNameSkipsUsedNumbers() {
        val named = all.map {
            if (it.meta.id == "av1") it.copy(meta = it.meta.copy(branchName = "Variante 1")) else it
        }
        assertEquals("Variante 2", SheetOrganizer.nextBranchName(named, "a", "Variante"))
    }

    @Test
    fun repositoryKeepsBranchInfoAdoptsAndReparentsOnDelete() {
        var now = 1_000L
        val repo = LibraryRepository(tempFolder.root) { now += 10; now }
        val carnet = repo.createCarnet("Carnet")
        val cid = carnet.meta.id
        val original = repo.createFeuillet(cid, "Portrait")!!
        val v1 = repo.createFeuillet(cid, "Portrait (variante)")!!
        val v2 = repo.createFeuillet(cid, "Portrait (variante)")!!
        repo.setVariantInfo(cid, v1.meta.id, original.meta.id, 12, "Cheveux courts")
        repo.setVariantInfo(cid, v2.meta.id, v1.meta.id, 30, "Fond bleu")

        val read = repo.findFeuillet(cid, v1.meta.id)!!.meta
        assertEquals(original.meta.id, read.parentId)
        assertEquals(12, read.forkStep)
        assertEquals("Cheveux courts", read.branchName)

        // Adopter la variante : elle prend le titre et la place de l'original, qui devient sa variante.
        assertTrue(repo.adoptVariant(cid, v1.meta.id, "Avant adoption"))
        val adopted = repo.findFeuillet(cid, v1.meta.id)!!.meta
        val former = repo.findFeuillet(cid, original.meta.id)!!.meta
        assertNull(adopted.parentId)
        assertEquals("Portrait", adopted.title)
        assertEquals(v1.meta.id, former.parentId)
        assertEquals("Avant adoption", former.branchName)

        // Supprimer un intermédiaire rattache ses variantes à son parent.
        repo.setVariantInfo(cid, original.meta.id, v2.meta.id, 5, "Avant adoption")
        repo.deleteFeuillet(cid, v2.meta.id)
        assertEquals(v1.meta.id, repo.findFeuillet(cid, original.meta.id)!!.meta.parentId)

        // Ordre manuel et tri persistés dans le carnet.
        repo.setSheetOrder(cid, listOf(original.meta.id, v1.meta.id))
        val meta = repo.readCarnetMeta(File(repo.carnetsRoot, cid))
        assertEquals(SheetSort.MANUAL, meta.sheetSort)
        assertEquals(listOf(original.meta.id, v1.meta.id), meta.sheetOrder)
    }

    @Test
    fun pinnedFamiliesLeadGalleryWhilePreservingVariantsAndInnerSortOrder() {
        // Tri récent : sans épingle [b (90), a (50)+variantes, c (10)].
        assertEquals(
            listOf("c", "b", "a", "av1", "av1x", "av2"),
            ids(SheetOrganizer.order(all, SheetSort.RECENT, pinnedIds = setOf("c"))),
        )
        assertEquals(
            listOf("a", "av1", "av1x", "av2", "c", "b"),
            ids(SheetOrganizer.order(all, SheetSort.RECENT, pinnedIds = setOf("c", "a"))),
        )

        // Tri par date de création : b (20) avant c (30) dans le groupe épinglé.
        assertEquals(
            listOf("b", "c", "a", "av1", "av1x", "av2"),
            ids(SheetOrganizer.order(all, SheetSort.CREATED, pinnedIds = setOf("c", "b"))),
        )

        // Tri par nom : c épinglé passe devant, a et b restent triés par nom derrière.
        assertEquals(
            listOf("c", "a", "av1", "av1x", "av2", "b"),
            ids(SheetOrganizer.order(all, SheetSort.NAME, pinnedIds = setOf("c"))),
        )

        // Tri manuel : l'ordre manuel enregistré est respecté dans chaque groupe et retrouvé au désépinglage.
        val manual = listOf("b", "a", "c")
        assertEquals(
            listOf("c", "b", "a", "av1", "av1x", "av2"),
            ids(SheetOrganizer.order(all, SheetSort.MANUAL, manualOrder = manual, pinnedIds = setOf("c"))),
        )
        assertEquals(
            listOf("b", "a", "av1", "av1x", "av2", "c"),
            ids(SheetOrganizer.order(all, SheetSort.MANUAL, manualOrder = manual, pinnedIds = emptySet())),
        )
    }

    @Test
    fun pinningAnyVariantPinsItsWholeFamilyAndIgnoresMissingIds() {
        val pins = setOf("av1x", "inconnu")
        assertEquals(
            listOf("a", "av1", "av1x", "av2", "b", "c"),
            ids(SheetOrganizer.order(all, SheetSort.RECENT, pinnedIds = pins)),
        )
        assertEquals(setOf("a"), SheetOrganizer.pinnedRootIds(all, pins))
        assertEquals(setOf("a", "av1", "av1x", "av2"), SheetOrganizer.pinnedMemberIds(all, pins))
        assertTrue(SheetOrganizer.isFamilyPinned(all, "a", pins))
        assertTrue(SheetOrganizer.isFamilyPinned(all, "av2", pins))
        assertFalse(SheetOrganizer.isFamilyPinned(all, "b", pins))
        assertFalse(SheetOrganizer.isFamilyPinned(all, "inconnu", pins))
    }
}
