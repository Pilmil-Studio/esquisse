package fr.pilmil.esquisse.export

import fr.pilmil.esquisse.engine.MemoryBudget
import fr.pilmil.esquisse.engine.MemoryBudgetResult
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertThrows
import org.junit.Assert.assertTrue
import org.junit.Test
import java.io.IOException
import java.util.concurrent.CancellationException

class PdfNotebookImporterTest {

    @Test
    fun portraitAndLandscapeFillTheLongSide() {
        val portrait = plan(595, 842)
        val landscape = plan(842, 595)

        assertEquals(1447 to 2048, portrait.canvasWidth to portrait.canvasHeight)
        assertEquals(2048 to 1447, landscape.canvasWidth to landscape.canvasHeight)
        assertEquals(0 to 0, portrait.contentLeft to portrait.contentTop)
    }

    @Test
    fun hugePageIsReducedToTheCeiling() {
        val result = plan(14_400, 14_400)

        assertEquals(2048 to 2048, result.canvasWidth to result.canvasHeight)
        assertEquals(2048 to 2048, result.contentWidth to result.contentHeight)
    }

    @Test
    fun narrowStripIsCenteredOnTheMinimumCanvas() {
        val result = plan(10_000, 100)

        assertEquals(2048 to 256, result.canvasWidth to result.canvasHeight)
        assertEquals(2048 to 20, result.contentWidth to result.contentHeight)
        assertEquals(118, result.contentTop)
    }

    @Test
    fun plannedCanvasPassesTheMemoryBudgetUntouched() {
        val budgets = listOf(2048 to 2048, 1920 to 1200, 4096 to 4096).map { (w, h) ->
            MemoryBudgetResult(MemoryBudget.MAX_BUDGET_BYTES, MemoryBudget.MIN_ENGINE_BUDGET_BYTES, w, h)
        }
        val pages = listOf(595 to 842, 842 to 595, 100 to 100, 10_000 to 100, 100 to 10_000, 612 to 792)
        for (budget in budgets) {
            val options = PdfImportOptions.fromBudget(budget)
            for ((w, h) in pages) {
                val result = PdfImportPlanner.planPage(PdfPageSize(w, h), options.maxSidePx, options.maxPixels)
                val size = result.canvasWidth to result.canvasHeight
                assertEquals(size, MemoryBudget.clampDimensionsToBudget(size.first, size.second, budget))
            }
        }
    }

    @Test
    fun emptyPageSizeIsRejected() {
        assertThrows(IllegalArgumentException::class.java) { plan(0, 842) }
    }

    @Test
    fun paginationBoundsAndResumes() {
        val first = PdfImportPlanner.paginate(documentPageCount = 250, firstPage = 0, maxPages = 100)
        val last = PdfImportPlanner.paginate(250, checkNotNull(first.nextPage) + 100, 100)

        assertEquals(0 until 100, first.pageIndices)
        assertEquals(100, first.nextPage)
        assertEquals(200 until 250, last.pageIndices)
        assertNull(last.nextPage)
        assertEquals(0, PdfImportPlanner.paginate(3, 7, 100).pageCount)
    }

    @Test
    fun successRendersOnePageAtATimeAndReportsProgress() {
        val source = FakeSource(3)
        val sink = FakeSink()
        val progress = mutableListOf<Pair<Int, Int>>()

        val result = session(source, sink).run(onProgress = { index, count -> progress.add(index to count) })

        assertEquals(PdfImportResult.Success(3, null), result)
        assertEquals(listOf(0, 1, 2), sink.pages)
        assertEquals(listOf(0 to 3, 1 to 3, 2 to 3), progress)
        assertEquals(1, source.maxLiveImages)
        assertEquals(0, source.liveImages)
        assertEquals(0, source.openPages)
        assertEquals(0, sink.rollbacks)
    }

    @Test
    fun pageLimitGivesTheResumeIndex() {
        val sink = FakeSink()

        val result = session(FakeSource(5), sink, PdfImportOptions(maxPages = 2, firstPage = 2)).run()

        assertEquals(PdfImportResult.Success(2, 4), result)
        assertEquals(listOf(2, 3), sink.pages)
    }

    @Test
    fun cancellationRemovesWrittenPages() {
        val source = FakeSource(5)
        val sink = FakeSink()

        val result = session(source, sink).run(isCancelled = { sink.pages.size == 2 })

        assertEquals(PdfImportResult.Cancelled(2), result)
        assertEquals(1, sink.rollbacks)
        assertEquals(0, source.liveImages)
    }

    @Test
    fun cancellationDuringRenderDoesNotWriteThePage() {
        val source = FakeSource(2)
        val sink = FakeSink()

        val result = session(source, sink).run(isCancelled = { source.liveImages > 0 })

        assertEquals(PdfImportResult.Cancelled(0), result)
        assertTrue(sink.pages.isEmpty())
        assertEquals(0, source.liveImages)
    }

    @Test
    fun coroutineCancellationIsRethrownAfterCleanup() {
        val source = FakeSource(2)
        val sink = FakeSink(failAt = 1, failure = CancellationException("stop"))

        assertThrows(CancellationException::class.java) { session(source, sink).run() }

        assertEquals(1, sink.rollbacks)
        assertEquals(0, source.liveImages)
    }

    @Test
    fun writeFailureRemovesWrittenPages() {
        val source = FakeSource(3)
        val sink = FakeSink(failAt = 1, failure = IOException("disque plein"))

        val result = session(source, sink).run() as PdfImportResult.Failed

        assertEquals(PdfImportError.PAGE_FAILED, result.error)
        assertEquals(1, result.pageIndex)
        assertEquals(0, result.keptPages)
        assertEquals(1, sink.rollbacks)
        assertEquals(0, source.liveImages)
    }

    @Test
    fun failureCanKeepThePagesToResume() {
        val source = FakeSource(3, brokenPage = 2)
        val sink = FakeSink()

        val result = session(source, sink, PdfImportOptions(keepPagesOnFailure = true)).run()
            as PdfImportResult.Failed

        assertEquals(2, result.pageIndex)
        assertEquals(2, result.keptPages)
        assertEquals(0, sink.rollbacks)
        assertEquals(0, source.openPages)
    }

    @Test
    fun outOfMemoryIsReportedAndCleaned() {
        val sink = FakeSink()

        val result = session(FakeSource(2, outOfMemoryPage = 1), sink).run() as PdfImportResult.Failed

        assertEquals(PdfImportError.OUT_OF_MEMORY, result.error)
        assertEquals(1, sink.rollbacks)
    }

    @Test
    fun emptyDocumentIsReported() {
        val result = session(FakeSource(0), FakeSink()).run() as PdfImportResult.Failed

        assertEquals(PdfImportError.NO_PAGE, result.error)
    }

    private fun plan(width: Int, height: Int): PdfPagePlan {
        val options = PdfImportOptions()
        return PdfImportPlanner.planPage(PdfPageSize(width, height), options.maxSidePx, options.maxPixels)
    }

    private fun session(source: FakeSource, sink: FakeSink, options: PdfImportOptions = PdfImportOptions()) =
        PdfImportSession(source, sink, options)

    private class FakeSource(
        override val pageCount: Int,
        private val brokenPage: Int = -1,
        private val outOfMemoryPage: Int = -1,
    ) : PdfPageSource<String> {
        var openPages = 0
        var liveImages = 0
        var maxLiveImages = 0

        override fun openPage(index: Int): PdfPageHandle<String> {
            check(openPages == 0) { "Une seule page ouverte à la fois" }
            openPages++
            return object : PdfPageHandle<String> {
                override val size = PdfPageSize(595, 842)

                override fun render(plan: PdfPagePlan): String {
                    if (index == brokenPage) throw IOException("page illisible")
                    if (index == outOfMemoryPage) throw OutOfMemoryError()
                    liveImages++
                    maxLiveImages = maxOf(maxLiveImages, liveImages)
                    return "page $index"
                }

                override fun close() {
                    openPages--
                }
            }
        }

        override fun release(image: String) {
            liveImages--
        }
    }

    private class FakeSink(
        private val failAt: Int = -1,
        private val failure: Exception? = null,
    ) : PdfPageSink<String> {
        val pages = mutableListOf<Int>()
        var rollbacks = 0

        override fun importPage(pageIndex: Int, image: String, plan: PdfPagePlan) {
            if (pageIndex == failAt) throw checkNotNull(failure)
            pages.add(pageIndex)
        }

        override fun rollback() {
            rollbacks++
        }
    }
}
