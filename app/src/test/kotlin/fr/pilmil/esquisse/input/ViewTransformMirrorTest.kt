package fr.pilmil.esquisse.input

import org.junit.Assert.assertEquals
import org.junit.Test
import kotlin.math.PI

/** Contrat du miroir de vue : la matrice de rendu symétrise les abscisses, les doigts sont symétrisés avant `screenToCanvas`. */
class ViewTransformMirrorTest {
    private val width = 800f
    private val rotations = listOf(0.0, PI / 2, PI, 3 * PI / 2, 0.63, -1.2)

    @Test
    fun mirroredMatrixIsTheUnmirroredOneFlippedAroundTheViewWidth() {
        for (rotation in rotations) {
            val view = ViewTransform(panX = 180f, panY = 37f, zoom = 1.7f, rotationRad = rotation.toFloat())
            val plain = FloatArray(9).also { view.writeCanvasToScreenMatrix(it) }
            val mirrored = FloatArray(9).also { view.writeCanvasToScreenMatrix(it, width) }
            val cx = 212.5f
            val cy = -48.25f
            val px = plain[0] * cx + plain[1] * cy + plain[2]
            val py = plain[3] * cx + plain[4] * cy + plain[5]
            assertEquals(width - px, mirrored[0] * cx + mirrored[1] * cy + mirrored[2], 1e-3f)
            assertEquals(py, mirrored[3] * cx + mirrored[4] * cy + mirrored[5], 1e-3f)
        }
    }

    @Test
    fun aFingerOnAProjectedPointFindsThatPointOnceMirroredBack() {
        for (rotation in rotations) {
            val view = ViewTransform(panX = -60f, panY = 310f, zoom = 0.8f, rotationRad = rotation.toFloat())
            val m = FloatArray(9).also { view.writeCanvasToScreenMatrix(it, width) }
            val cx = 640f
            val cy = 275f
            val rawX = m[0] * cx + m[1] * cy + m[2]
            val rawY = m[3] * cx + m[4] * cy + m[5]
            val found = view.screenToCanvas(width - rawX, rawY)
            assertEquals(cx, found.x, 1e-2f)
            assertEquals(cy, found.y, 1e-2f)
        }
    }
}
