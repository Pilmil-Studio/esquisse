package fr.pilmil.esquisse.atelier

import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Test

class RasterTransformTest {
    @Test
    fun rotationAndScaleKeepTheCanvasCenterFixed() {
        val m = RasterTransform(x = 0f, y = 0f, degrees = 90f, percent = 50f).toMatrix(400, 200)
        assertEquals(200f, m[0] * 200f + m[2] * 100f + m[4], 1e-3f)
        assertEquals(100f, m[1] * 200f + m[3] * 100f + m[5], 1e-3f)
    }

    @Test
    fun matrixToParametersToMatrixRoundTrips() {
        val original = RasterTransform(x = 12f, y = -7.5f, degrees = 33f, percent = 140f).toMatrix(1200, 1920)
        val read = RasterTransform.fromMatrix(original, 1200, 1920)
        assertEquals(12f, read.x, 1e-2f)
        assertEquals(-7.5f, read.y, 1e-2f)
        assertEquals(33f, read.degrees, 1e-3f)
        assertEquals(140f, read.percent, 1e-3f)
        assertArrayEquals(original, read.toMatrix(1200, 1920), 1e-3f)
    }

    @Test
    fun neutralParametersGiveTheExactIdentity() {
        assertArrayEquals(floatArrayOf(1f, 0f, 0f, 1f, 0f, 0f), RasterTransform(0f, 0f, 0f, 100f).toMatrix(333, 777), 0f)
    }
}
