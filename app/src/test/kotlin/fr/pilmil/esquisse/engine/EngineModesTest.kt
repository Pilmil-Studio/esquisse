package fr.pilmil.esquisse.engine

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class EngineModesTest {
    @Test
    fun tileableModesFollowTheEngineCodes() {
        assertEquals(listOf(0, 1, 2, 3), TileableMode.entries.map { it.engineCode })
        TileableMode.entries.forEach { assertEquals(it, TileableMode.fromCode(it.engineCode)) }
        assertEquals(TileableMode.OFF, TileableMode.fromCode(4))
        assertEquals(TileableMode.BOTH, TileableMode.of(true))
        assertEquals(TileableMode.OFF, TileableMode.of(false))
    }

    @Test
    fun cloneSourceKeepsTheThreeKindsOfLayer() {
        val nodes = listOf(1, 5)
        assertEquals(-1, CloneSourceMode.resolveLayerId(CloneSourceMode.ACTIVE_LAYER, nodes))
        assertEquals(0, CloneSourceMode.resolveLayerId(CloneSourceMode.VISIBLE_COMPOSITE, nodes))
        assertEquals(5, CloneSourceMode.resolveLayerId(5, nodes))
    }

    @Test
    fun cloneSourceFallsBackToTheActiveLayer() {
        assertEquals(CloneSourceMode.ACTIVE_LAYER, CloneSourceMode.resolveLayerId(9, listOf(1, 5)))
        assertEquals(CloneSourceMode.ACTIVE_LAYER, CloneSourceMode.resolveLayerId(-7, listOf(1, 5)))
    }

    @Test
    fun onlyReconstructNeedsASession() {
        assertEquals(LiquifyMode.RECONSTRUCT, LiquifyMode.fromCode(4))
        assertEquals(listOf(LiquifyMode.RECONSTRUCT), LiquifyMode.entries.filter { it.needsSession })
        assertNull(LiquifyMode.fromCode(5))
        assertNull(LiquifyMode.fromCode(-1))
    }

    @Test
    fun gridSnapNeedsAGrid() {
        assertFalse(GridSnap(enabled = true).isActive)
        assertFalse(GridSnap(enabled = false, gridType = EsquisseConstants.GRID_ISO).isActive)
        assertTrue(GridSnap(enabled = true, gridType = EsquisseConstants.GRID_ISO, spacingPx = 32f).isActive)
    }
}
