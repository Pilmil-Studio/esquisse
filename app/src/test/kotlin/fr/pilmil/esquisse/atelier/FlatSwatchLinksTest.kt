package fr.pilmil.esquisse.atelier

import org.junit.Assert.assertEquals
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder

class FlatSwatchLinksTest {
    @get:Rule val folder = TemporaryFolder()

    @Test
    fun restoresStableReferencesAndAppliedColors() {
        val dir = folder.newFolder()
        val store = FlatSwatchLinks(dir)
        assertEquals(emptyList<FlatSwatchLink>(), store.read())
        val original = FlatSwatchLink(3, 5, FlatSwatch("palette", "nuance"), 0xFFAABBCC.toInt())
        store.write(listOf(original))
        assertEquals(listOf(original), FlatSwatchLinks(dir).read())
        val updated = original.copy(applied = 0xFF112233.toInt())
        store.write(listOf(updated))
        assertEquals(listOf(updated), FlatSwatchLinks(dir).read())
    }
}
