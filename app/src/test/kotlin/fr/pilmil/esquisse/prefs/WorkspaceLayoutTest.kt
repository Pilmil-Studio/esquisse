package fr.pilmil.esquisse.prefs

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class WorkspaceLayoutTest {
    private val sample = WorkspaceLayout(
        favoriteBrushes = listOf(1, 4, 7),
        favoriteColors = listOf(-16777216, 0xFFFFD580.toInt()),
        pinned = PinnedPanel.COLOR,
        side = PanelSide.LEFT,
    )

    @Test
    fun roundTrip() {
        assertEquals(sample, WorkspaceLayout.decode(sample.encode()))
        assertEquals(WorkspaceLayout.DEFAULT, WorkspaceLayout.decode(WorkspaceLayout.DEFAULT.encode()))
    }

    @Test
    fun corruptedDataGivesDefault() {
        listOf(null, "", "   ", "n'importe quoi", "b=1,x;c=;p=;s=", "b=;c=;p=INCONNU;s=", "b=;c=;p=;s=HAUT", "b=1;c=2")
            .forEach { assertEquals(it, WorkspaceLayout.DEFAULT, WorkspaceLayout.decode(it)) }
    }

    @Test
    fun decodeCapsAndDeduplicates() {
        val decoded = WorkspaceLayout.decode("b=1,1,2,3,4,5,6,7,8;c=;p=;s=")
        assertEquals(listOf(1, 2, 3, 4, 5, 6), decoded.favoriteBrushes)
    }

    @Test
    fun favoritesAreCappedAtSix() {
        var l = WorkspaceLayout.DEFAULT
        (1..9).forEach { l = l.toggleFavoriteBrush(it) }
        assertEquals(listOf(1, 2, 3, 4, 5, 6), l.favoriteBrushes)
        assertFalse(l.canAddFavoriteBrush(7))
        assertTrue(l.canAddFavoriteBrush(3))
        (1..9).forEach { l = l.toggleFavoriteColor(it) }
        assertEquals(6, l.favoriteColors.size)
        assertFalse(l.canAddFavoriteColor(8))
    }

    @Test
    fun toggleRemovesExistingFavorite() {
        val l = WorkspaceLayout.DEFAULT.toggleFavoriteBrush(2).toggleFavoriteBrush(3).toggleFavoriteBrush(2)
        assertEquals(listOf(3), l.favoriteBrushes)
    }

    @Test
    fun restoreResetsEverything() {
        val r = sample.restored()
        assertTrue(r.favoriteBrushes.isEmpty())
        assertTrue(r.favoriteColors.isEmpty())
        assertNull(r.pinned)
        assertNull(r.side)
    }
}
