package fr.pilmil.esquisse.ui

import kotlinx.coroutines.async
import kotlinx.coroutines.awaitAll
import kotlinx.coroutines.delay
import kotlinx.coroutines.runBlocking
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import java.util.concurrent.atomic.AtomicInteger

class VariantSideBySideModelTest {
    @Test
    fun previewSizeFitsWithinMaxSideKeepingAspectRatio() {
        assertEquals(800 to 600, VariantSideBySideModel.previewSize(800, 600, 1024))
        assertEquals(1024 to 512, VariantSideBySideModel.previewSize(4096, 2048, 1024))
        assertEquals(512 to 1024, VariantSideBySideModel.previewSize(2048, 4096, 1024))
        assertEquals(0 to 0, VariantSideBySideModel.previewSize(0, 100))
    }

    @Test
    fun clampsCurtainAndZoomSafely() {
        assertEquals(VariantSideBySideModel.MIN_CURTAIN, VariantSideBySideModel.clampCurtain(-1f), 0f)
        assertEquals(VariantSideBySideModel.MAX_CURTAIN, VariantSideBySideModel.clampCurtain(2f), 0f)
        assertEquals(0.5f, VariantSideBySideModel.clampCurtain(Float.NaN), 0f)
        assertEquals(VariantSideBySideModel.MIN_ZOOM, VariantSideBySideModel.clampZoom(0.2f), 0f)
        assertEquals(VariantSideBySideModel.MAX_ZOOM, VariantSideBySideModel.clampZoom(99f), 0f)
        assertEquals(VariantSideBySideModel.MIN_ZOOM, VariantSideBySideModel.clampZoom(Float.POSITIVE_INFINITY), 0f)
    }

    @Test
    fun detectsCenterCrossingForHapticDetent() {
        assertTrue(VariantSideBySideModel.crossedCenter(0.45f, 0.52f))
        assertTrue(VariantSideBySideModel.crossedCenter(0.55f, 0.50f))
        assertFalse(VariantSideBySideModel.crossedCenter(0.20f, 0.40f))
        assertFalse(VariantSideBySideModel.crossedCenter(0.60f, 0.80f))
    }

    @Test
    fun previewLoaderNeverCallsClosedRendererForCurrentSheet() = runBlocking {
        val loader = VariantPreviewLoader<String>()
        var currentCalls = 0
        var closedCalls = 0
        val result = loader.load(
            entryId = "open-sheet",
            currentId = "open-sheet",
            renderCurrent = {
                currentCalls++
                "active"
            },
            renderClosed = {
                closedCalls++
                "headless"
            },
        )
        assertEquals("active", result)
        assertEquals(1, currentCalls)
        assertEquals(0, closedCalls)
    }

    @Test
    fun previewLoaderSerializesConcurrentClosedSheetRenders() = runBlocking {
        val loader = VariantPreviewLoader<String>()
        val active = AtomicInteger(0)
        val maxActive = AtomicInteger(0)
        val results = listOf("a", "b").map { id ->
            async {
                loader.load(
                    entryId = id,
                    currentId = "open-sheet",
                    renderCurrent = { "active" },
                    renderClosed = {
                        val now = active.incrementAndGet()
                        maxActive.accumulateAndGet(now, Math::max)
                        delay(40)
                        active.decrementAndGet()
                        id
                    },
                )
            }
        }.awaitAll()
        assertEquals(listOf("a", "b"), results)
        assertEquals(1, maxActive.get())
    }
}
