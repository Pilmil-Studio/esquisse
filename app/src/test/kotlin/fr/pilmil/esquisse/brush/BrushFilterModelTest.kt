package fr.pilmil.esquisse.brush

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class BrushFilterModelTest {
    @Test
    fun matchesIgnoresCaseAccentsAndChecksAllTokens() {
        assertTrue(BrushFilterModel.matches("Crayon à grain 6B", "crayon"))
        assertTrue(BrushFilterModel.matches("Éponge texturée", "eponge texturee"))
        assertTrue(BrushFilterModel.matches("Plume technique fine", "fine plume"))
        assertFalse(BrushFilterModel.matches("Aquarelle douce", "fusain"))
        assertTrue(BrushFilterModel.matches("Fusain", "   "))
    }

    @Test
    fun toggleFavoriteAddsRemovesAndCapsAtMax() {
        val k1 = BrushFilterModel.presetKey(1)
        val afterAdd = BrushFilterModel.toggleFavorite(emptySet(), k1)
        assertEquals(setOf(k1), afterAdd)
        assertTrue(BrushFilterModel.toggleFavorite(afterAdd, k1).isEmpty())

        var many = emptySet<String>()
        for (i in 1..(BrushFilterModel.MAX_FAVORITES + 5)) {
            many = BrushFilterModel.toggleFavorite(many, BrushFilterModel.extendedKey("b$i"))
        }
        assertEquals(BrushFilterModel.MAX_FAVORITES, many.size)
    }

    @Test
    fun recordRecentMaintainsMruWithoutDuplicates() {
        var recents = emptyList<String>()
        listOf("p:1", "p:2", "p:3", "p:2", "p:4", "p:5", "p:6", "p:7").forEach {
            recents = BrushFilterModel.recordRecent(recents, it)
        }
        assertEquals(listOf("p:7", "p:6", "p:5", "p:4", "p:2", "p:3"), recents)
    }

    @Test
    fun encodeAndDecodeRoundTripValidKeysOnly() {
        val encoded = BrushFilterModel.encodeKeys(listOf("p:0", "e:dry_ink", "c:abc"))
        assertEquals(listOf("p:0", "e:dry_ink", "c:abc"), BrushFilterModel.decodeKeys(encoded))
        assertEquals(listOf("p:1"), BrushFilterModel.decodeKeys("garbage,p:1,,p:1,x:2"))
    }
}
