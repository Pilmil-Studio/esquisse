package fr.pilmil.esquisse.atelier

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class StrokeEraserLockTest {
    // Dossier 1 > dossier 2 > calque 3 ; calque 4 à la racine.
    private val parents = mapOf(1 to 0, 2 to 1, 3 to 2, 4 to 0)

    @Test
    fun aLayerOrAnyOfItsFoldersLocksIt() {
        assertTrue(lockedInTree(3, setOf(3), parents))
        assertTrue(lockedInTree(3, setOf(2), parents))
        assertTrue(lockedInTree(3, setOf(1), parents))
        assertFalse(lockedInTree(3, setOf(4), parents))
        assertFalse(lockedInTree(4, setOf(1), parents))
        assertFalse(lockedInTree(3, emptySet(), parents))
    }

    @Test
    fun aBrokenParentChainStops() {
        assertFalse(lockedInTree(1, setOf(9), mapOf(1 to 2, 2 to 1)))
    }

    @Test
    fun anEmptyVariantNameKeepsTheSuggestedOne() {
        assertEquals("Variante 2", variantName("   ", "Variante 2"))
        assertEquals("Cheveux courts", variantName("  Cheveux courts ", "Variante 2"))
        assertEquals(60, variantName("x".repeat(80), null)?.length)
        assertEquals(null, variantName("", null))
    }

    @Test
    fun removalFromTheTimelineIsRefusedWhenTheStepLayerIsLockedEvenIfAnotherIsActive() {
        var commits = 0
        // L'étape porte sur le calque 3, dans le dossier 1 ; le calque actif (4) n'intervient pas.
        assertEquals(null, unlessLocked(3, setOf(1), parents) { ++commits })
        assertEquals(null, unlessLocked(3, setOf(3), parents) { ++commits })
        assertEquals(0, commits)
        assertEquals(1, unlessLocked(3, setOf(4), parents) { ++commits })
    }

    @Test
    fun pendingPreviewRequestsCollapseIntoTheLatestOne() {
        val latest = LatestRequest<Int>()
        listOf(25, 50, 75).forEach { latest.put(it) }
        assertEquals(75, latest.take())
        assertEquals(null, latest.take())
        latest.put(50)
        latest.clear()
        assertEquals(null, latest.take())
    }
}
