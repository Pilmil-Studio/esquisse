package fr.pilmil.esquisse.prefs

import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class SizePresetsTest {
    @Test
    fun decodeAndEncodeHandleDefaultsEmptyAndInvalid() {
        assertEquals(SizePresets.DEFAULTS, SizePresets.decode(null))
        assertEquals(emptyList<Float>(), SizePresets.decode(""))
        assertEquals(listOf(4f, 12f, 30f), SizePresets.decode("30, abc, 4, 12, 12, -2"))
        assertEquals("4,12,28,64", SizePresets.encode(listOf(64f, 4f, 28f, 12f, 99f)))
    }

    @Test
    fun addDeduplicatesAndReplacesClosestWhenFull() {
        val added = SizePresets.addPreset(listOf(4f, 20f), 10f)
        assertEquals(listOf(4f, 10f, 20f), added)

        val dedup = SizePresets.addPreset(added, 10.2f)
        assertEquals(listOf(4f, 10f, 20f), dedup)

        val replaced = SizePresets.addPreset(listOf(4f, 12f, 28f, 64f), 30f)
        assertEquals(listOf(4f, 12f, 30f, 64f), replaced)
    }

    @Test
    fun removeAndCycleWorkWithinRange() {
        assertEquals(listOf(4f, 28f), SizePresets.removePreset(listOf(4f, 12f, 28f), 12f))
        assertEquals(12f, SizePresets.cycleNextPreset(4f, listOf(4f, 12f, 28f, 64f), 2f, 40f))
        assertEquals(28f, SizePresets.cycleNextPreset(12f, listOf(4f, 12f, 28f, 64f), 2f, 40f))
        assertEquals(4f, SizePresets.cycleNextPreset(28f, listOf(4f, 12f, 28f, 64f), 2f, 40f))
        assertNull(SizePresets.cycleNextPreset(10f, listOf(2f, 80f), 5f, 50f))
    }

    @Test
    fun containsMatchesWhatRemoveWouldDrop() {
        assertTrue(SizePresets.contains(listOf(12f), 12.4f))
        assertFalse(SizePresets.contains(listOf(12f), 12.6f))
    }
}
