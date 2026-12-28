package fr.pilmil.esquisse.color

import kotlin.test.Test
import kotlin.test.assertContentEquals
import kotlin.test.assertEquals

class LegibilitySampleTest {
    @Test
    fun recolorsOneFamilyAndKeepsRareAndTransparentPixels() {
        val first = 0xFF707070.toInt()
        val second = 0xFF818181.toInt()
        val rare = 0xFFFF0000.toInt()
        val source = intArrayOf(first, second, rare, first, second, 0)
        val sample = LegibilitySample.fromArgb(source, 3)
        val palette = sample.palette
        assertEquals(1, sample.warnings(palette, null, 1.5).size)
        assertContentEquals(source, sample.render(palette, null))
        palette[palette.indexOf(second)] = -1
        assertEquals(0, sample.warnings(palette, null, 1.5).size)
        assertContentEquals(intArrayOf(first, -1, rare, first, -1, 0), sample.render(palette, null))
    }
}
