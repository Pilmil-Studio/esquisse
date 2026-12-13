package fr.pilmil.esquisse.ui

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Test

class ColorCompareTest {
    private val red = 0xFFFF0000.toInt()
    private val blue = 0xFF0000FF.toInt()
    private val green = 0xFF00FF00.toInt()
    private val yellow = 0xFFFFFF00.toInt()

    @Test
    fun dragPreviewsKeepInitialPreviousUntilCommit() {
        var c = ColorCompare(previous = red, current = blue)

        c = c.onPreview(green)
        assertEquals(blue, c.previous)
        assertEquals(green, c.current)

        c = c.onPreview(yellow)
        assertEquals(blue, c.previous)
        assertEquals(yellow, c.current)

        c = c.onCommit(yellow)
        assertEquals(blue, c.previous)
        assertEquals(yellow, c.current)
        assertFalse(c.editing)
    }

    @Test
    fun commitPreviousRestoresItAndSwaps() {
        var c = ColorCompare(previous = red, current = blue)

        c = c.onCommit(c.previous)
        assertEquals(blue, c.previous)
        assertEquals(red, c.current)

        c = c.onCommit(c.previous)
        assertEquals(red, c.previous)
        assertEquals(blue, c.current)
    }

    @Test
    fun externalChangeUpdatesPreviousUnlessAlreadyCurrent() {
        var c = ColorCompare(previous = red, current = blue)

        c = c.onExternal(blue)
        assertEquals(red, c.previous)
        assertEquals(blue, c.current)

        c = c.onExternal(green)
        assertEquals(blue, c.previous)
        assertEquals(green, c.current)
    }

    @Test
    fun recentSwatchesDeduplicatesPreservesOrderAndCapsAtEight() {
        val raw = listOf(
            0x80112233.toInt(),
            0xFF112233.toInt(),
            0xFF445566.toInt(),
            0xFF112233.toInt(),
            0xFF778899.toInt(),
            0xFFAAAAAA.toInt(),
            0xFFBBBBBB.toInt(),
            0xFFCCCCCC.toInt(),
            0xFFDDDDDD.toInt(),
            0xFFEEEEEE.toInt(),
            0xFFFFFFFF.toInt(),
        )
        val shown = RecentSwatches.display(raw)
        assertEquals(RecentSwatches.MAX, shown.size)
        assertEquals(
            listOf(
                0xFF112233.toInt(),
                0xFF445566.toInt(),
                0xFF778899.toInt(),
                0xFFAAAAAA.toInt(),
                0xFFBBBBBB.toInt(),
                0xFFCCCCCC.toInt(),
                0xFFDDDDDD.toInt(),
                0xFFEEEEEE.toInt(),
            ),
            shown,
        )
    }
}
