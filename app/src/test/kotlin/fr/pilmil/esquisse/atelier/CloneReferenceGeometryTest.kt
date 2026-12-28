package fr.pilmil.esquisse.atelier

import org.junit.Assert.assertEquals
import org.junit.Test

class CloneReferenceGeometryTest {
    @Test
    fun referenceIsFittedAndCentred() {
        assertEquals(CloneReferenceRect(0, 250, 1000, 500), CloneReferenceRect.fit(400, 200, 1000, 1000))
        assertEquals(CloneReferenceRect(250, 0, 500, 1000), CloneReferenceRect.fit(200, 400, 1000, 1000))
    }

    @Test
    fun imageFractionsAndCanvasPointsRoundTrip() {
        val rect = CloneReferenceRect(100, 200, 800, 400)
        val (x, y) = rect.toCanvas(0.25f, 0.75f)
        assertEquals(300f, x, 1e-3f)
        assertEquals(500f, y, 1e-3f)
        val (fx, fy) = rect.toFraction(x, y)
        assertEquals(0.25f, fx, 1e-3f)
        assertEquals(0.75f, fy, 1e-3f)
    }

    @Test
    fun pointsOutsideTheImageStayOnItsEdge() {
        val rect = CloneReferenceRect(100, 200, 800, 400)
        assertEquals(0f to 1f, rect.toFraction(0f, 9000f))
        assertEquals(900f to 200f, rect.toCanvas(2f, -1f))
    }
}
