package fr.pilmil.esquisse.input

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class LoupeGeometryTest {
    private val w = 1200f
    private val h = 1920f

    @Test
    fun sitsAboveFingerWhenThereIsRoom() {
        val p = LoupeGeometry.place(600f, 800f, w, h, 300f, 100f)
        assertTrue(p.above)
        assertEquals(400f, p.top, 0.01f)
        assertEquals(450f, p.left, 0.01f)
    }

    @Test
    fun staysInsideScreenNearEdges() {
        val p = LoupeGeometry.place(5f, 1900f, w, h, 300f, 100f)
        assertTrue(p.left >= 0f && p.left + 300f <= w)
        assertTrue(p.top >= 0f && p.top + 300f <= h)
        val q = LoupeGeometry.place(1195f, 5f, w, h, 300f, 100f)
        assertTrue(q.left + 300f <= w)
        assertTrue(q.top >= 0f && q.top + 300f <= h)
    }

    @Test
    fun flipsBelowFingerNearTop() {
        val p = LoupeGeometry.place(600f, 200f, w, h, 300f, 100f)
        assertFalse(p.above)
        assertEquals(300f, p.top, 0.01f)
    }
}
