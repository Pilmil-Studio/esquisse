package fr.pilmil.esquisse.atelier

import fr.pilmil.esquisse.library.SavedView
import java.io.File
import kotlinx.coroutines.runBlocking
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder

class SheetSessionStoreTest {
    @get:Rule
    val tmp = TemporaryFolder()

    private val session = SheetSession(
        brushId = 2,
        customBrushId = "perso",
        extendedBrushId = null,
        eraser = false,
        eraserVariantId = 4,
        colorArgb = 0xFF2A6F97.toInt(),
        sizePx = 18.5f,
        opacity = 0.6f,
        view = SavedView(-120f, 48f, 2.5f, 0.25f, 1200, 1920),
    )

    @Test
    fun relitChaqueFeuilletSeparement() {
        val a = tmp.newFolder("a")
        val b = tmp.newFolder("b")
        val other = session.copy(brushId = 1, customBrushId = null, eraser = true, colorArgb = -1, view = null)
        SheetSessionStore.write(a, session)
        SheetSessionStore.write(b, other)
        assertEquals(session, SheetSessionStore.read(a))
        assertEquals(other, SheetSessionStore.read(b))
        assertEquals(listOf(SheetSessionStore.FILE), a.list()?.toList())
    }

    @Test
    fun sansEtatOuFichierIllisible() {
        val dir = tmp.newFolder("a")
        assertNull(SheetSessionStore.read(dir))
        File(dir, SheetSessionStore.FILE).writeText("{\"brushId\":")
        assertNull(SheetSessionStore.read(dir))
    }

    @Test
    fun laDerniereSauvegardeGagne() = runBlocking {
        val dir = tmp.newFolder("a")
        val first = SheetSessionStore.save(dir, session)
        val last = SheetSessionStore.save(dir, session.copy(sizePx = 40f))
        assertEquals(40f, SheetSessionStore.read(dir)?.sizePx)
        first.join()
        last.join()
        assertEquals(40f, SheetSessionStore.read(dir)?.sizePx)
    }

    @Test
    fun neRecreePasUnFeuilletSupprime() {
        val dir = File(tmp.root, "parti")
        SheetSessionStore.write(dir, session)
        assertFalse(dir.exists())
    }

    @Test
    fun brossePersonnelleRetiree() {
        val kept = session.withKnownBrushes(setOf(2, 4), emptySet(), emptySet())
        assertNull(kept.customBrushId)
        assertEquals(2, kept.brushId)
        assertEquals(18.5f, kept.sizePx)
    }

    @Test
    fun prereglageInconnu() {
        val kept = session.withKnownBrushes(setOf(4), setOf("perso"), emptySet())
        assertNull(kept.brushId)
        assertNull(kept.sizePx)
        assertNull(kept.opacity)
        assertEquals(session.colorArgb, kept.colorArgb)
    }
}
