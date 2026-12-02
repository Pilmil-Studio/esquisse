package fr.pilmil.esquisse.library

import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test
import java.io.File

class GallerySearchTest {

    private fun fakeFeuillet(carnetId: String, id: String, title: String, updatedAt: Long): FeuilletEntry =
        FeuilletEntry(
            carnetId = carnetId,
            dir = File("/tmp/$carnetId/$id"),
            thumbFile = File("/tmp/$carnetId/$id/thumb.png"),
            meta = FeuilletMeta(
                id = id,
                title = title,
                createdAtMs = updatedAt,
                updatedAtMs = updatedAt,
                paperColorArgb = 0xFFF7F4EE.toInt(),
                gridType = GridType.NONE,
                widthPx = 1024,
                heightPx = 1024,
            ),
        )

    private fun fakeCarnet(id: String, title: String, feuillets: List<FeuilletEntry>): CarnetEntry =
        CarnetEntry(
            dir = File("/tmp/$id"),
            meta = CarnetMeta(id = id, title = title, coverColorArgb = 0xFF000000.toInt(), createdAtMs = 1L, updatedAtMs = 1L),
            feuillets = feuillets,
        )

    @Test
    fun `search across carnets ignores case and accents and ranks prefixes first`() {
        val c1 = fakeCarnet(
            "c1",
            "Croquis",
            listOf(
                fakeFeuillet("c1", "f1", "Mon Été à Paris", 100L),
                fakeFeuillet("c1", "f2", "Été 2026", 50L),
            ),
        )
        val c2 = fakeCarnet(
            "c2",
            "Voyages",
            listOf(
                fakeFeuillet("c2", "f3", "Etude portrait", 200L),
                fakeFeuillet("c2", "f4", "Hiver", 300L),
            ),
        )

        val res = searchFeuillets(listOf(c1, c2), "ete")
        assertEquals(2, res.size)
        // "Été 2026" commence par "ete" -> premier malgré updatedAtMs plus ancien
        assertEquals("f2", res[0].feuillet.meta.id)
        assertEquals("Croquis", res[0].carnetTitle)
        assertEquals("f1", res[1].feuillet.meta.id)
    }

    @Test
    fun `blank query returns empty`() {
        val c1 = fakeCarnet("c1", "Croquis", listOf(fakeFeuillet("c1", "f1", "Test", 10L)))
        assertTrue(searchFeuillets(listOf(c1), "   ").isEmpty())
    }
}
