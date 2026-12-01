package fr.pilmil.esquisse.reference

import fr.pilmil.esquisse.library.LibraryRepository
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder

class ReferenceGeometryTest {

    @get:Rule
    val tempFolder = TemporaryFolder()

    private val w = 1200f
    private val h = 1920f

    @Test
    fun widthStaysBetween20And70PercentOfTheScreen() {
        assertEquals(240f, ReferenceGeometry.clampWidth(10f, w), 1e-3f)
        assertEquals(840f, ReferenceGeometry.clampWidth(5000f, w), 1e-3f)
        assertEquals(500f, ReferenceGeometry.clampWidth(500f, w), 1e-3f)
    }

    @Test
    fun snapKeepsTheWindowOnScreenAndSticksToNearEdges() {
        // Près du bord gauche et du haut : aimantée à la marge.
        assertEquals(8f to 8f, ReferenceGeometry.snap(20f, 15f, 300f, 200f, w, h, 8f, 24f))
        // Hors écran à droite et en bas : ramenée dedans, contre le bord.
        assertEquals((w - 8f - 300f) to (h - 8f - 200f), ReferenceGeometry.snap(2000f, 5000f, 300f, 200f, w, h, 8f, 24f))
        // Au milieu : inchangée.
        assertEquals(400f to 700f, ReferenceGeometry.snap(400f, 700f, 300f, 200f, w, h, 8f, 24f))
        // Sans aimant : seulement bornée.
        assertEquals(20f to 15f, ReferenceGeometry.snap(20f, 15f, 300f, 200f, w, h, 8f, 0f))
    }

    @Test
    fun defaultPlacementIsOppositeToTheDrawingHand() {
        val right = ReferenceGeometry.defaultState(rightHanded = true, screenW = w, screenH = h, marginPx = 16f, topPx = 96f)
        val left = ReferenceGeometry.defaultState(rightHanded = false, screenW = w, screenH = h, marginPx = 16f, topPx = 96f)
        assertEquals(16f / w, right.xFrac, 1e-6f)
        assertEquals((w - 16f - 0.3f * w) / w, left.xFrac, 1e-6f)
        assertEquals(ReferenceState.DEFAULT_WIDTH_FRAC, right.widthFrac, 1e-6f)
    }

    @Test
    fun windowPointToImagePixelWithZoomAndPan() {
        // Image 400 × 200 dans une zone 200 × 100 : échelle 0,5.
        assertEquals(200 to 100, ReferenceGeometry.imagePixelAt(100f, 50f, 200f, 100f, 400, 200, 1f, 0f, 0f))
        assertEquals(0 to 0, ReferenceGeometry.imagePixelAt(0f, 0f, 200f, 100f, 400, 200, 1f, 0f, 0f))
        // Zoom ×2 centré : le coin de la zone montre le pixel (100, 50).
        assertEquals(100 to 50, ReferenceGeometry.imagePixelAt(0f, 0f, 200f, 100f, 400, 200, 2f, 0f, 0f))
        // Zoom ×2, vue décalée d'un quart vers la droite et le bas.
        assertEquals(300 to 150, ReferenceGeometry.imagePixelAt(100f, 50f, 200f, 100f, 400, 200, 2f, 0.25f, 0.25f))
        // Hors de l'image (bandes) : null.
        assertNull(ReferenceGeometry.imagePixelAt(100f, 10f, 200f, 200f, 400, 200, 1f, 0f, 0f))
    }

    @Test
    fun drawnRectMatchesPixelLookup() {
        val r = ReferenceGeometry.imageDestRect(200f, 100f, 400, 200, 2f, 0.25f, 0.25f)
        // Le pixel (300, 150) est au centre de la zone : left + 300 × 1 = 100.
        assertEquals(100f, r.left + 300f * (r.width / 400f), 1e-3f)
        assertEquals(50f, r.top + 150f * (r.height / 200f), 1e-3f)
    }

    @Test
    fun pinchKeepsThePointUnderTheFingersAndStaysInBounds() {
        val (z, px, py) = ReferenceGeometry.transform(
            zoom = 1f, panX = 0f, panY = 0f, centroidX = 150f, centroidY = 75f, panDx = 0f, panDy = 0f,
            zoomChange = 2f, winW = 200f, winH = 100f, imgW = 400, imgH = 200,
        )
        assertEquals(2f, z, 1e-6f)
        // Le pixel sous le centroïde avant (300, 150) l'est encore après.
        assertEquals(300 to 150, ReferenceGeometry.imagePixelAt(150f, 75f, 200f, 100f, 400, 200, z, px, py))
        // Dézoom sous 1 : borné à 1, vue recentrée.
        val (z2, px2, py2) = ReferenceGeometry.transform(z, px, py, 100f, 50f, 0f, 0f, 0.1f, 200f, 100f, 400, 200)
        assertEquals(1f, z2, 1e-6f)
        assertEquals(0f, px2, 1e-6f)
        assertEquals(0f, py2, 1e-6f)
        // Zoom borné à 8.
        val (z3, _, _) = ReferenceGeometry.transform(6f, 0f, 0f, 100f, 50f, 0f, 0f, 4f, 200f, 100f, 400, 200)
        assertEquals(ReferenceState.MAX_ZOOM, z3, 1e-6f)
    }

    @Test
    fun decodeSampleSizeNeverKeepsMoreThanMaxSide() {
        assertEquals(1, ReferenceGeometry.sampleSizeFor(2048, 1000, 2048))
        assertEquals(2, ReferenceGeometry.sampleSizeFor(4000, 3000, 2048))
        assertEquals(4, ReferenceGeometry.sampleSizeFor(6000, 8192, 2048))
    }

    @Test
    fun stateRoundTripsThroughMetaAndOldFilesHaveNoReference() {
        val s = ReferenceState(0.1f, 0.2f, 0.4f, minimized = true, zoom = 3f, panX = 0.1f, panY = -0.2f, opacity = 0.6f)
        assertEquals(s, ReferenceState.fromJson(s.toJsonFields()))
        assertNull(ReferenceState.fromJson(mapOf("viewZoom" to 1.0)))
        assertNull(ReferenceState.fromJson(null))
        // Valeurs hors bornes : ramenées dans l'intervalle.
        val wild = ReferenceState.fromJson(mapOf("refX" to 2.0, "refY" to -1.0, "refWidth" to 0.95, "refZoom" to 40.0, "refOpacity" to 0.0))
        assertNotNull(wild)
        assertEquals(1f, wild!!.xFrac, 1e-6f)
        assertEquals(ReferenceState.MAX_WIDTH_FRAC, wild.widthFrac, 1e-6f)
        assertEquals(ReferenceState.MAX_ZOOM, wild.zoom, 1e-6f)
        assertEquals(ReferenceState.MIN_OPACITY, wild.opacity, 1e-6f)
    }

    @Test
    fun repositoryKeepsReferenceAcrossViewSavesAndRemovesIt() {
        val repo = LibraryRepository(tempFolder.newFolder("files"))
        val carnet = repo.createCarnet("Carnet")
        val feuillet = repo.createFeuillet(carnet.meta.id, "Feuillet")!!
        assertNull(repo.readFeuilletMeta(feuillet.dir).reference)

        val s = ReferenceState(0.05f, 0.1f, 0.3f, zoom = 2f, opacity = 0.8f)
        repo.saveFeuilletReference(feuillet.dir, s)
        assertEquals(s, repo.readFeuilletMeta(feuillet.dir).reference)

        // Sauver la vue ne perd pas la référence.
        repo.saveFeuilletView(feuillet.dir, fr.pilmil.esquisse.library.SavedView(1f, 2f, 1.5f, 0f, 1200, 1920))
        assertEquals(s, repo.readFeuilletMeta(feuillet.dir).reference)

        repo.saveFeuilletReference(feuillet.dir, null)
        assertNull(repo.readFeuilletMeta(feuillet.dir).reference)
        assertTrue(repo.readFeuilletMeta(feuillet.dir).view != null)
    }
}
