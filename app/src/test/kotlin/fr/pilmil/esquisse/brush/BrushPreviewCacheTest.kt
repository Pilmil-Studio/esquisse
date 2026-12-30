package fr.pilmil.esquisse.brush

import fr.pilmil.esquisse.prefs.BrushAdjustment
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Test

class BrushPreviewCacheTest {

    private fun solidRenderer(fill: Byte): BrushPreviewRenderer =
        BrushPreviewRenderer { _, _, _, _, _, _, _, _, outRgba ->
            outRgba.fill(fill)
            true
        }

    @Test
    fun getOrRenderCachesByKey() {
        val cache = BrushPreviewCache(maxEntries = 4)
        var calls = 0
        val renderer = BrushPreviewRenderer { _, _, _, _, _, _, _, _, outRgba ->
            calls += 1
            outRgba.fill(0x7F.toByte())
            true
        }
        val key = BrushPreviewKey.of(
            presetId = 0,
            adjustment = BrushAdjustment(),
            colorArgb = 0xFF141413.toInt(),
            opacity = 0.9f,
            widthPx = 64,
            heightPx = 32,
        )
        val first = cache.getOrRender(key, renderer)
        val second = cache.getOrRender(key, renderer)
        assertNotNull(first)
        assertArrayEquals(first, second)
        assertEquals(1, calls)
        assertEquals(1, cache.size())
    }

    @Test
    fun lruEvictsLeastRecentlyUsedEntry() {
        val cache = BrushPreviewCache(maxEntries = 2)
        val k1 = BrushPreviewKey.of(0, BrushAdjustment(), 0xFF000000.toInt(), 1f, 32, 16)
        val k2 = BrushPreviewKey.of(1, BrushAdjustment(), 0xFF000000.toInt(), 1f, 32, 16)
        val k3 = BrushPreviewKey.of(2, BrushAdjustment(), 0xFF000000.toInt(), 1f, 32, 16)

        cache.getOrRender(k1, solidRenderer(1))
        cache.getOrRender(k2, solidRenderer(2))
        // Rafraîchit k1 pour que k2 devienne le plus ancien.
        assertNotNull(cache.get(k1))
        cache.getOrRender(k3, solidRenderer(3))

        assertNotNull(cache.get(k1))
        assertNull(cache.get(k2))
        assertNotNull(cache.get(k3))
        assertEquals(2, cache.size())
    }

    @Test
    fun failedRenderIsNotCachedAndWrongSizeIsIgnored() {
        val cache = BrushPreviewCache(maxEntries = 4)
        val key = BrushPreviewKey.of(0, BrushAdjustment(grain = 0.4f), 0xFF112233.toInt(), 1f, 32, 16)
        val failing = BrushPreviewRenderer { _, _, _, _, _, _, _, _, _ -> false }

        assertNull(cache.getOrRender(key, failing))
        assertEquals(0, cache.size())

        cache.put(key, ByteArray(10))
        assertEquals(0, cache.size())
    }
}
