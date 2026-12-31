package fr.pilmil.esquisse.library

import fr.pilmil.esquisse.engine.MemoryBudget
import fr.pilmil.esquisse.engine.MemoryBudgetResult
import fr.pilmil.esquisse.export.PdfImportError
import fr.pilmil.esquisse.export.PdfImportOptions
import fr.pilmil.esquisse.export.PdfImportResult
import fr.pilmil.esquisse.export.PdfImportSession
import fr.pilmil.esquisse.export.PdfPageHandle
import fr.pilmil.esquisse.export.PdfPagePlan
import fr.pilmil.esquisse.export.PdfPageSize
import fr.pilmil.esquisse.export.PdfPageSource
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.File
import java.io.IOException

private const val PAGE_LAYER = 3

class PdfCarnetImportTest {
    @get:Rule
    val tmp = TemporaryFolder()

    private val repo by lazy { LibraryRepository(tmp.root) }

    @Test
    fun newNotebookHoldsThePagesInOrder() {
        val writer = FakeWriter()
        val progress = mutableListOf<Pair<Int, Int>>()

        val import = import(pages = 3, writer = writer, onProgress = { i, n -> progress += i to n })

        assertEquals(PdfImportResult.Success(3, null), import.result)
        val carnet = repo.listCarnets().single()
        assertEquals("Cours", carnet.meta.title)
        assertEquals(import.carnetId, carnet.meta.id)
        val ordered = SheetOrganizer.order(carnet.feuillets, carnet.meta.sheetSort, carnet.meta.sheetOrder)
        assertEquals(listOf("Cours 1", "Cours 2", "Cours 3"), ordered.map { it.meta.title })
        assertEquals("Cours 1", repo.activeFeuillet(carnet.meta.id)?.meta?.title)
        assertEquals(1447 to 2048, ordered[0].meta.widthPx to ordered[0].meta.heightPx)
        assertTrue(ordered.all { File(it.dir, "state.bin").isFile })
        assertEquals(listOf(0 to 3, 1 to 3, 2 to 3), progress)
        assertTrue(writer.closed)
    }

    @Test
    fun thePageLayerOfEveryImportedSheetIsLocked() {
        val import = import(pages = 2)

        assertEquals(
            listOf(listOf(PAGE_LAYER), listOf(PAGE_LAYER)),
            repo.listFeuillets(checkNotNull(import.carnetId)).map { it.meta.lockedLayers },
        )
    }

    @Test
    fun pagesJoinAnExistingNotebookWithoutTouchingItsSheets() {
        val carnet = repo.createCarnet("Carnet").meta.id
        val mine = checkNotNull(repo.createFeuillet(carnet, "À moi"))

        val import = import(carnetId = carnet, pages = 2)

        assertEquals(carnet, import.carnetId)
        assertEquals(3, repo.listFeuillets(carnet).size)
        assertEquals(mine.meta, repo.findFeuillet(carnet, mine.meta.id)?.meta)
    }

    @Test
    fun longDocumentResumesInTheSameNotebook() {
        val first = import(pages = 5, options = PdfImportOptions(maxPages = 3))
        assertEquals(3, first.nextPage)

        val rest = import(first.carnetId, pages = 5, options = PdfImportOptions(maxPages = 3, firstPage = 3))

        assertNull(rest.nextPage)
        assertEquals(
            listOf("Cours 1", "Cours 2", "Cours 3", "Cours 4", "Cours 5"),
            repo.listFeuillets(checkNotNull(first.carnetId)).map { it.meta.title }.sorted(),
        )
    }

    @Test
    fun failingPageRemovesTheNewNotebook() {
        val import = import(pages = 4, writer = FakeWriter(failAt = 2))

        assertEquals(PdfImportError.PAGE_FAILED, (import.result as PdfImportResult.Failed).error)
        assertNull(import.carnetId)
        assertTrue(import.pages.isEmpty())
        assertTrue(repo.listCarnets().isEmpty())
        assertTrue(repo.carnetsRoot.listFiles().orEmpty().isEmpty())
    }

    @Test
    fun cancellingLeavesAnExistingNotebookAsItWas() {
        val carnet = repo.createCarnet("Carnet").meta.id
        repo.createFeuillet(carnet, "À moi")
        val writer = FakeWriter()

        val import = import(carnetId = carnet, pages = 4, writer = writer, isCancelled = { writer.count == 2 })

        assertEquals(PdfImportResult.Cancelled(2), import.result)
        assertEquals(listOf("À moi"), repo.listFeuillets(carnet).map { it.meta.title })
        assertNoDraft(carnet)
    }

    @Test
    fun documentLeftIncompleteByTheEngineIsNotPublished() {
        val carnet = repo.createCarnet("Carnet").meta.id

        val import = import(carnetId = carnet, pages = 1, writer = FakeWriter(writeState = false))

        assertTrue(import.result is PdfImportResult.Failed)
        assertTrue(repo.listFeuillets(carnet).isEmpty())
        assertNoDraft(carnet)
    }

    @Test
    fun keptPagesSurviveAFailure() {
        val import = import(pages = 4, writer = FakeWriter(failAt = 2), options = PdfImportOptions(keepPagesOnFailure = true))

        assertEquals(2, (import.result as PdfImportResult.Failed).keptPages)
        assertEquals(2, repo.listFeuillets(checkNotNull(import.carnetId)).size)
    }

    @Test
    fun aPageFitsTheMemoryLeftToTheEngine() {
        val mib = MemoryBudget.MIB
        val modest = MemoryBudget.calculate(availMemBytes = 1_200 * mib, largeMemoryClassMb = 512)
        val tight = MemoryBudget.calculate(availMemBytes = 300 * mib, largeMemoryClassMb = 256)
        for (budget in listOf(modest, tight, MemoryBudgetResult(512 * mib, 250 * mib, 4096, 4096))) {
            val options = PdfImportMemory.options(budget)
            val used = options.maxPixels * PdfImportMemory.WORK_BYTES_PER_PIXEL + PdfImportMemory.PAGE_ENGINE_BUDGET_BYTES
            assertTrue(used <= maxOf(budget.engineBudgetBytes, PdfImportMemory.MIN_WORK_BYTES))
            assertTrue(options.maxPixels <= budget.canvasWidth.toLong() * budget.canvasHeight)
        }
    }

    private fun assertNoDraft(carnetId: String) {
        val hidden = File(repo.carnetsRoot, carnetId).listFiles { f -> f.name.startsWith(".import-") }
        assertTrue(hidden.orEmpty().isEmpty())
    }

    private fun import(
        carnetId: String? = null,
        pages: Int,
        writer: FakeWriter = FakeWriter(),
        options: PdfImportOptions = PdfImportOptions(),
        isCancelled: () -> Boolean = { false },
        onProgress: (Int, Int) -> Unit = { _, _ -> },
    ): PdfCarnetImport = PdfCarnetImporter(repo).run(carnetId, "Cours", writer) { sink ->
        PdfImportSession(FakePdf(pages), sink, options).run(isCancelled, onProgress)
    }

    private class FakePdf(override val pageCount: Int) : PdfPageSource<String> {
        override fun openPage(index: Int) = object : PdfPageHandle<String> {
            override val size = PdfPageSize(595, 842)
            override fun render(plan: PdfPagePlan) = "page $index"
            override fun close() = Unit
        }

        override fun release(image: String) = Unit
    }

    private class FakeWriter(private val failAt: Int = -1, private val writeState: Boolean = true) : PageDocumentWriter<String> {
        var count = 0
        var closed = false

        override fun write(dir: File, image: String, plan: PdfPagePlan): List<Int> {
            if (count == failAt) throw IOException("écriture impossible")
            if (writeState) File(dir, "state.bin").writeText(image)
            count++
            return listOf(PAGE_LAYER)
        }

        override fun close() {
            closed = true
        }
    }
}
