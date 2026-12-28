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

    @Test
    fun flatFollowsItsSwatchAfterUndoAndReopening() {
        val red = 0xFFFF0000.toInt()
        val green = 0xFF00FF00.toInt()
        val blue = 0xFF0000FF.toInt()
        var pixel = red
        val recolor = { from: Int, to: Int -> if (pixel == from) pixel = to; 0 }
        val dir = folder.newFolder()
        var link = FlatSwatchLink(3, 5, FlatSwatch("palette", "nuance"), red)
        link = link.follow(green, recolor)
        assertEquals(green, pixel)
        pixel = red // annulation
        val store = FlatSwatchLinks(dir)
        store.write(listOf(link))
        link = store.read().single().follow(green, recolor)
        assertEquals(green, pixel)
        pixel = red
        link = link.follow(blue, recolor)
        assertEquals(blue, pixel)
        pixel = green // annulation d'une étape intermédiaire
        assertEquals(blue, link.follow(blue, recolor).applied)
        assertEquals(blue, pixel)
    }

    @Test
    fun refusedRecolorKeepsTheLinkUnchanged() {
        val link = FlatSwatchLink(3, 5, FlatSwatch("palette", "nuance"), 1)
        assertEquals(link, link.follow(2) { _, _ -> -4 })
    }
}
