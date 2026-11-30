package fr.pilmil.esquisse.export

import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test
import java.util.Calendar
import java.util.Date

class MediaStoreSaverTest {

    private fun date(): Date = Calendar.getInstance().apply { clear(); set(2026, Calendar.NOVEMBER, 30, 14, 5) }.time

    @Test
    fun sanitizeReplacesForbiddenCharacters() {
        assertEquals("Mon_dessin_1", MediaStoreSaver.sanitizeTitle("Mon dessin/1"))
        assertEquals("Étude_de_main", MediaStoreSaver.sanitizeTitle("Étude de main"))
    }

    @Test
    fun sanitizeTruncatesAndHandlesEmpty() {
        assertEquals(40, MediaStoreSaver.sanitizeTitle("a".repeat(100)).length)
        assertEquals("", MediaStoreSaver.sanitizeTitle("   "))
        assertEquals("", MediaStoreSaver.sanitizeTitle("../.."))
        assertTrue(!MediaStoreSaver.sanitizeTitle("a/../b\\c").contains('/'))
    }

    @Test
    fun displayNameFormat() {
        assertEquals("Esquisse_Mon_dessin_20261130-1405.mp4", MediaStoreSaver.displayName("Mon dessin", "mp4", date()))
        assertEquals("Esquisse_20261130-1405.png", MediaStoreSaver.displayName("", "png", date()))
    }
}
