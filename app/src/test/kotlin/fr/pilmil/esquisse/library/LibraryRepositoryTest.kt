package fr.pilmil.esquisse.library

import fr.pilmil.esquisse.atelier.SheetOps
import fr.pilmil.esquisse.engine.MemoryBudgetResult
import kotlinx.coroutines.runBlocking
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.File

class LibraryRepositoryTest {

    @get:Rule
    val tempFolder = TemporaryFolder()

    @Test
    fun paperMetadataSurvivesReopeningDuplicationAndVariant() {
        val repo = LibraryRepository(tempFolder.root)
        val carnet = repo.createCarnet("Carnet")
        val paper = fr.pilmil.esquisse.engine.PaperFormat(210.0, 297.0, 200)
        val sheet = repo.createFeuillet(carnet.meta.id, "A4", widthPx = 1654, heightPx = 2339, physicalPaper = paper)!!
        assertEquals(paper, repo.readFeuilletMeta(sheet.dir).physicalPaper)
        assertEquals(paper, repo.duplicateFeuillet(carnet.meta.id, sheet.meta.id)!!.meta.physicalPaper)
        val draft = repo.prepareVariant(sheet, "Variante", 1654, 2339, 0, "Variante")!!
        assertEquals(paper, draft.meta.physicalPaper)
        val changed = repo.updateFeuilletSize(carnet.meta.id, sheet.meta.id, 1000, 2000)!!
        assertEquals(1000 to 2000, changed.physicalPaper!!.pixels())
        assertEquals(changed.physicalPaper, repo.readFeuilletMeta(sheet.dir).physicalPaper)
        val old = repo.createFeuillet(carnet.meta.id, "Ancien")!!
        assertEquals(null, repo.readFeuilletMeta(old.dir).physicalPaper)
    }

    @Test
    fun animationTimingSurvivesClosingAndReopeningTheSheet() {
        val repo = LibraryRepository(tempFolder.root)
        val carnet = repo.createCarnet("Carnet")
        val sheet = repo.createFeuillet(carnet.meta.id, "Animation")!!
        assertTrue(sheet.meta.animationHolds.isEmpty())

        repo.saveFeuilletAnimation(sheet.dir, false, 18, 5, mapOf(6 to 3, 11 to 120))
        val reopened = LibraryRepository(tempFolder.root).readFeuilletMeta(sheet.dir)
        assertFalse(reopened.animationMode)
        assertEquals(18, reopened.animationFps)
        assertEquals(5, reopened.animationBgLayerId)
        assertEquals(mapOf(6 to 3, 11 to 120), reopened.animationHolds)
    }

    @Test
    fun createRenameDuplicateDeleteCarnetAndFeuillet() {
        var now = 1_000L
        val repo = LibraryRepository(tempFolder.root) {
            now += 100L
            now
        }

        val carnet = repo.createCarnet("Croquis de voyage")
        assertTrue(File(tempFolder.root, "carnets/${carnet.meta.id}/meta.json").isFile)

        val feuillet = repo.createFeuillet(
            carnetId = carnet.meta.id,
            title = "Gare du Nord",
            paperColorArgb = PaperTint.GOLDEN_CREAM.argb,
            gridType = GridType.DOTS,
            widthPx = 1200,
            heightPx = 1920,
        )
        assertNotNull(feuillet)
        val sheet = feuillet!!
        assertTrue(File(tempFolder.root, "carnets/${carnet.meta.id}/${sheet.meta.id}/meta.json").isFile)

        // Simule un fichier moteur dans le dossier du feuillet
        File(sheet.dir, "journal.bin").writeBytes(byteArrayOf(1, 2, 3, 4))

        // Renommage
        val renamedSheet = repo.renameFeuillet(carnet.meta.id, sheet.meta.id, "Quai 4")
        assertEquals("Quai 4", renamedSheet?.title)
        val renamedCarnet = repo.renameCarnet(carnet.meta.id, "Paris")
        assertEquals("Paris", renamedCarnet?.title)

        // Duplication de feuillet
        val dupSheet = repo.duplicateFeuillet(carnet.meta.id, sheet.meta.id, "copie")
        assertNotNull(dupSheet)
        assertEquals("Quai 4 (copie)", dupSheet!!.meta.title)
        assertEquals(PaperTint.GOLDEN_CREAM.argb, dupSheet.meta.paperColorArgb)
        assertEquals(GridType.DOTS, dupSheet.meta.gridType)
        assertTrue(File(dupSheet.dir, "journal.bin").isFile)

        // Duplication de carnet
        val dupCarnet = repo.duplicateCarnet(carnet.meta.id, "copie")
        assertNotNull(dupCarnet)
        assertEquals("Paris (copie)", dupCarnet!!.meta.title)
        assertEquals(2, dupCarnet.feuillets.size)

        // Suppression feuillet puis carnet
        assertTrue(repo.deleteFeuillet(carnet.meta.id, dupSheet.meta.id))
        assertEquals(1, repo.listFeuillets(carnet.meta.id).size)
        assertTrue(repo.deleteCarnet(dupCarnet.meta.id))
        assertEquals(1, repo.listCarnets().size)
    }

    @Test
    fun layerFoldersPersistInTheSheetAndSurviveDuplication() {
        val repo = LibraryRepository(tempFolder.root)
        val carnet = repo.createCarnet("Carnet")
        val sheet = repo.createFeuillet(carnet.meta.id, "Feuille")!!
        assertEquals(emptyList<LayerFolder>(), repo.readFeuilletMeta(sheet.dir).layerFolders)

        val folders = listOf(
            LayerFolder("decor", "Décor", listOf(1, 4), hidden = true),
            LayerFolder("color", "Couleur", listOf(5)),
        )
        repo.saveLayerFolders(sheet.dir, folders)
        val copy = repo.duplicateFeuillet(carnet.meta.id, sheet.meta.id, "copie")!!
        assertEquals(folders, repo.readFeuilletMeta(sheet.dir).layerFolders)
        assertEquals(folders, repo.readFeuilletMeta(copy.dir).layerFolders)
        assertEquals(listOf(1, 4), copy.meta.layerFolders.groupHiddenLayerIds().toList())

        repo.saveLayerFolders(copy.dir, emptyList())
        assertEquals(folders, repo.readFeuilletMeta(sheet.dir).layerFolders)
        assertEquals(emptyList<LayerFolder>(), repo.readFeuilletMeta(copy.dir).layerFolders)
    }

    @Test
    fun variantAppearsOnlyAfterTheForkAndKeepsCurrentPaperSettings() {
        val repo = LibraryRepository(tempFolder.root)
        val carnet = repo.createCarnet("Carnet")
        val source = repo.createFeuillet(carnet.meta.id, "Original")!!
        repo.saveFeuilletPaper(source.dir, 0.08f, PaperTexture.WATERCOLOR.code)

        val draft = repo.prepareVariant(source, "Essai", 128, 256, 3, "Variante")!!
        assertEquals(listOf(source.meta.id), repo.listFeuillets(carnet.meta.id).map { it.meta.id })
        assertEquals(null, repo.publishVariant(draft))
        File(draft.dir, "state.bin").writeText("état natif simulé")
        val result = repo.publishVariant(draft)!!
        assertFalse(draft.dir.exists())
        assertTrue(File(result.dir, "state.bin").isFile)
        val metadata = repo.findFeuillet(carnet.meta.id, result.meta.id)!!.meta
        assertEquals(source.meta.id, metadata.parentId)
        assertEquals(3, metadata.forkStep)
        assertEquals(0.08f, metadata.paperGrain, 1e-5f)
        assertEquals(PaperTexture.WATERCOLOR.code, metadata.paperTexture)

        repo.saveFeuilletPaper(result.dir, 0f, PaperTexture.SMOOTH.code)
        assertEquals(0.08f, repo.readFeuilletMeta(source.dir).paperGrain, 1e-5f)
    }

    @Test
    fun corruptedMetaJsonFallsBackGracefullyWithoutCrashing() {
        val repo = LibraryRepository(tempFolder.root) { 5000L }
        val carnet = repo.createCarnet("Test")
        val sheet = repo.createFeuillet(carnet.meta.id, "Feuille")!!

        // Fichier JSON tronqué, fichier binaire aléatoire, et JSON avec mauvais types
        File(carnet.dir, LibraryRepository.META_FILE).writeText("{ \"title\": \"abc")
        File(sheet.dir, LibraryRepository.META_FILE).writeText(
            """{"title": 42, "paperColorArgb": "not_int", "gridType": "bad", "widthPx": -10}""",
        )

        val carnets = repo.listCarnets()
        assertEquals(1, carnets.size)
        assertEquals(carnet.meta.id, carnets[0].meta.title)
        val loadedSheet = carnets[0].feuillets.first()
        assertEquals(sheet.meta.id, loadedSheet.meta.title)
        assertEquals(PaperTint.DEFAULT.argb, loadedSheet.meta.paperColorArgb)
        assertEquals(GridType.NONE, loadedSheet.meta.gridType)
        assertEquals(0, loadedSheet.meta.widthPx)
    }

    @Test
    fun pureWhitePaperTintIsNeverStored() {
        val repo = LibraryRepository(tempFolder.root) { 1000L }
        val carnet = repo.createCarnet("Carnet")
        val sheet = repo.createFeuillet(
            carnetId = carnet.meta.id,
            title = "Test",
            paperColorArgb = 0xFFFFFFFF.toInt(),
        )!!
        assertFalse(sheet.meta.paperColorArgb == 0xFFFFFFFF.toInt())
        assertEquals(PaperTint.DEFAULT.argb, sheet.meta.paperColorArgb)

        val updated = repo.updateFeuilletStyle(
            carnet.meta.id,
            sheet.meta.id,
            paperColorArgb = 0xFFFFFFFF.toInt(),
            gridType = GridType.ISO,
        )!!
        assertEquals(PaperTint.DEFAULT.argb, updated.paperColorArgb)
        assertEquals(GridType.ISO, updated.gridType)
    }

    @Test
    fun perspectiveGuidesPersistInMetaWithoutChangingUpdatedAt() {
        val repo = LibraryRepository(tempFolder.root) { 1000L }
        val carnet = repo.createCarnet("Carnet")
        val sheet = repo.createFeuillet(carnet.meta.id, "Persp")!!
        val guides = fr.pilmil.esquisse.atelier.PerspectiveGuideState(
            vpCount = 2,
            snap = false,
            vp1X = 120f,
            vp1Y = 340f,
            vp2X = 980f,
            vp2Y = 350f,
            vp3X = 500f,
            vp3Y = 1200f,
        )
        repo.saveFeuilletPerspective(sheet.dir, guides)
        val reloaded = repo.readFeuilletMeta(sheet.dir)
        assertEquals(guides, reloaded.perspective)
        assertEquals(sheet.meta.updatedAtMs, reloaded.updatedAtMs)
    }

    @Test
    fun deleteFeuilletIsRefusedWhileAnotherSheetDependsOnIt() {
        val dependencies = mutableMapOf<String, Set<String>>()
        val repo = LibraryRepository(tempFolder.newFolder("liens"), sheetDependencies = { dependencies[it.name].orEmpty() })
        val carnet = repo.createCarnet("Carnet")
        val source = repo.createFeuillet(carnet.meta.id, "Source")!!
        val target = repo.createFeuillet(carnet.meta.id, "Cible")!!
        dependencies[target.meta.id] = setOf(source.meta.id)

        assertEquals(listOf(target.meta.id), repo.feuilletDependents(carnet.meta.id, source.meta.id).map { it.meta.id })
        assertFalse(repo.deleteFeuillet(carnet.meta.id, source.meta.id))
        assertTrue(source.dir.isDirectory)

        dependencies.clear()
        assertTrue(repo.deleteFeuillet(carnet.meta.id, source.meta.id))
        assertFalse(source.dir.exists())
    }

    @Test
    fun discardingASheetLinkedElsewhereReportsTheRefusal() {
        val repo = LibraryRepository(tempFolder.newFolder("refus"), sheetDependencies = { dir ->
            if (dir.parentFile?.listFiles().orEmpty().any { File(dir, "lien").isFile }) {
                setOf(File(dir, "lien").readText())
            } else {
                emptySet()
            }
        })
        val carnet = repo.createCarnet("Carnet")
        val source = repo.createFeuillet(carnet.meta.id, "Source")!!
        val linked = repo.createFeuillet(carnet.meta.id, "Cible")!!
        File(linked.dir, "lien").writeText(source.dir.name)
        val ops = SheetOps(repo, MemoryBudgetResult(200L shl 20, 100L shl 20, 2048, 2048))
        assertFalse(runBlocking { ops.discardSheet(source) })
        assertTrue(runBlocking { ops.discardSheet(linked) })
    }

    @Test
    fun existingNotebookStartsUnpinnedAndPinsSurviveReopenAndUnpinWithoutTouchingUpdatedAt() {
        var now = 1_000L
        val repo = LibraryRepository(tempFolder.newFolder("epingles-base")) {
            now += 100L
            now
        }
        val carnet = repo.createCarnet("Carnet existant")
        val cid = carnet.meta.id
        val s1 = repo.createFeuillet(cid, "Premier")!!
        val s2 = repo.createFeuillet(cid, "Deuxième")!!
        val s3 = repo.createFeuillet(cid, "Troisième")!!
        val initialS2Updated = s2.meta.updatedAtMs

        // Un carnet sans fichier compagnon démarre sans aucune épingle.
        val pinsFile = File(carnet.dir, LibraryRepository.PINNED_SHEETS_FILE)
        assertFalse(pinsFile.exists())
        assertEquals(emptySet<String>(), repo.readPinnedSheetIds(cid))

        // Épingler s2 persiste dans le fichier compagnon sans modifier updatedAtMs du feuillet.
        assertEquals(setOf(s2.meta.id), repo.setFeuilletPinned(cid, s2.meta.id, true))
        assertTrue(pinsFile.isFile)
        assertEquals(initialS2Updated, repo.findFeuillet(cid, s2.meta.id)!!.meta.updatedAtMs)

        // Réouverture d'une instance neuve du dépôt.
        val reopened = LibraryRepository(repo.carnetsRoot.parentFile!!)
        assertEquals(setOf(s2.meta.id), reopened.readPinnedSheetIds(cid))
        val loadedCarnets = reopened.listCarnets()
        assertEquals(setOf(s2.meta.id), reopened.readPinnedByCarnet(loadedCarnets)[cid])
        assertEquals(
            listOf(s2.meta.id, s3.meta.id, s1.meta.id),
            SheetOrganizer.order(loadedCarnets.single().feuillets, SheetSort.RECENT, pinnedIds = reopened.readPinnedSheetIds(cid))
                .map { it.meta.id },
        )

        // Action inverse (désépingler) : le feuillet retrouve sa place initiale dans le tri récent.
        assertEquals(emptySet<String>(), reopened.setFeuilletPinned(cid, s2.meta.id, false))
        val afterUnpin = LibraryRepository(repo.carnetsRoot.parentFile!!)
        assertEquals(emptySet<String>(), afterUnpin.readPinnedSheetIds(cid))
        assertEquals(
            listOf(s3.meta.id, s2.meta.id, s1.meta.id),
            SheetOrganizer.order(afterUnpin.listFeuillets(cid), SheetSort.RECENT, pinnedIds = afterUnpin.readPinnedSheetIds(cid))
                .map { it.meta.id },
        )
    }

    @Test
    fun pinningVariantTargetsRootIgnoresStaleReferencesAndHandlesAdoptionDeletionAndCorruption() {
        var now = 2_000L
        val repo = LibraryRepository(tempFolder.newFolder("epingles-familles")) {
            now += 50L
            now
        }
        val carnet = repo.createCarnet("Études")
        val cid = carnet.meta.id
        val root = repo.createFeuillet(cid, "Portrait")!!
        val variant = repo.createFeuillet(cid, "Portrait (variante)")!!
        val solo = repo.createFeuillet(cid, "Paysage")!!
        repo.setVariantInfo(cid, variant.meta.id, root.meta.id, 4, "Lumière soir")

        // Épingler une variante enregistre la racine de sa famille.
        assertEquals(setOf(root.meta.id), repo.setFeuilletPinned(cid, variant.meta.id, true))
        assertEquals(setOf(root.meta.id), repo.readPinnedSheetIds(cid))

        // Références obsolètes ou vides ignorées sans erreur.
        val pinsFile = File(carnet.dir, LibraryRepository.PINNED_SHEETS_FILE)
        pinsFile.writeText("""{"pinnedSheetIds": ["feuillet-absent", "${variant.meta.id}", "", "autre-absent"]}""")
        assertEquals(setOf(root.meta.id), repo.readPinnedSheetIds(cid))

        // L'adoption d'une variante conserve l'épingle sur la nouvelle racine de la famille.
        assertTrue(repo.adoptVariant(cid, variant.meta.id, "Avant adoption"))
        assertEquals(setOf(variant.meta.id), repo.readPinnedSheetIds(cid))

        // Désépingler depuis l'ancien original (devenu variante) désépingle toute la famille.
        assertEquals(emptySet<String>(), repo.setFeuilletPinned(cid, root.meta.id, false))
        assertEquals(emptySet<String>(), repo.readPinnedSheetIds(cid))

        // Supprimer un feuillet épinglé nettoie son épingle.
        assertEquals(setOf(solo.meta.id), repo.setFeuilletPinned(cid, solo.meta.id, true))
        assertTrue(repo.deleteFeuillet(cid, solo.meta.id))
        assertEquals(emptySet<String>(), repo.readPinnedSheetIds(cid))

        // Fichier d'épingles corrompu : repli silencieux vers un ensemble vide.
        pinsFile.writeText("{ json tronqué")
        assertEquals(emptySet<String>(), repo.readPinnedSheetIds(cid))
    }
}
