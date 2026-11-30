package fr.pilmil.esquisse.library

import fr.pilmil.esquisse.input.ViewTransform
import java.nio.file.Files
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class SavedViewTest {

    @Test
    fun jsonRoundTripKeepsAllFields() {
        val v = SavedView(panX = -123.5f, panY = 42.25f, zoom = 2.75f, rotationRad = 0.7f, viewWidth = 1200, viewHeight = 1920)
        val parsed = SimpleJson.parseObjectOrNull(SimpleJson.formatObject(v.toJsonFields()))
        assertEquals(v, SavedView.fromJson(parsed))
    }

    @Test
    fun invalidOrMissingViewIsNull() {
        assertNull(SavedView.fromJson(null))
        assertNull(SavedView.fromJson(mapOf("title" to "x")))
        assertNull(SavedView.fromJson(mapOf("viewPanX" to 1, "viewPanY" to 1, "viewZoom" to 0)))
    }

    @Test
    fun repositoryPersistsViewWithoutTouchingUpdatedAt() {
        val root = Files.createTempDirectory("esq").toFile()
        try {
            var now = 1000L
            val repo = LibraryRepository(root) { now }
            val carnet = repo.createCarnet("C")
            val f = repo.createFeuillet(carnet.meta.id, "F")!!
            now = 9000L
            val view = SavedView(10f, 20f, 1.5f, 0.3f, 800, 1280)
            repo.saveFeuilletView(f.dir, view)
            val back = repo.readFeuilletMeta(f.dir)
            assertEquals(view, back.view)
            assertEquals(f.meta.updatedAtMs, back.updatedAtMs)
            // Un renommage ultérieur conserve la vue.
            repo.renameFeuillet(carnet.meta.id, f.meta.id, "G")
            assertEquals(view, repo.readFeuilletMeta(f.dir).view)
        } finally {
            root.deleteRecursively()
        }
    }

    @Test
    fun chooseSourcePriority() {
        val inst = ViewTransform(1f, 2f, 3f, 0.1f)
        val pers = SavedView(5f, 6f, 2f, 0.2f, 100, 200)
        assertEquals(InitialView(inst, true), ViewRestore.choose(inst, pers))
        val fromDisk = ViewRestore.choose(null, pers)
        assertTrue(fromDisk.restored)
        assertEquals(pers.toTransform(), fromDisk.transform)
        assertEquals(100, fromDisk.savedViewWidth)
        assertFalse(ViewRestore.choose(null, null).restored)
    }

    @Test
    fun fitToViewKeepsValidViewUntouched() {
        val t = ViewTransform(100f, 100f, 1f, 0f)
        assertEquals(t, ViewRestore.fitToView(t, 1000, 1000, 1200, 1920))
    }

    @Test
    fun fitToViewRecentersWhenScreenSizeChanged() {
        val t = ViewTransform(100f, 100f, 1f, 0f)
        val r = ViewRestore.fitToView(t, 1000, 1000, 1400, 1000, savedViewWidth = 1200, savedViewHeight = 1000)
        assertEquals(200f, r.panX, 1e-3f)
        assertEquals(100f, r.panY, 1e-3f)
    }

    @Test
    fun fitToViewBringsOffscreenSheetBackAndClampsZoom() {
        val t = ViewTransform(panX = 50000f, panY = -9000f, zoom = 99f, rotationRad = 1f)
        val r = ViewRestore.fitToView(t, 1000, 1000, 1200, 1920)
        assertEquals(ViewTransform.MAX_ZOOM, r.zoom, 1e-4f)
        val c = r.canvasToScreen(500f, 500f)
        assertTrue(c.x in 0f..1200f)
        assertTrue(c.y in 0f..1920f)
        assertEquals(1f, r.rotationRad, 1e-6f)
        assertNotNull(r)
    }

    @Test
    fun fitToViewIgnoresUnknownSizes() {
        val t = ViewTransform(5f, 5f, 1f, 0f)
        assertEquals(t, ViewRestore.fitToView(t, 0, 0, 1200, 1920))
    }
}
