package fr.pilmil.esquisse.atelier

import fr.pilmil.esquisse.input.ViewTransform
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test
import kotlin.math.PI
import kotlin.math.cos
import kotlin.math.sin

class TransformGestureTest {
    private fun matrix(g: TransformGesture): FloatArray = FloatArray(6).also { g.writeMatrix(it) }

    private fun assertMatrix(expected: FloatArray, actual: FloatArray, eps: Float = 1e-5f) {
        for (i in 0 until 6) assertEquals("m[$i]", expected[i], actual[i], eps)
    }

    /** Formule du moteur : rotation d'un angle t autour de (cx, cy). */
    private fun rotationAround(t: Double, cx: Double, cy: Double) = floatArrayOf(
        cos(t).toFloat(), sin(t).toFloat(), (-sin(t)).toFloat(), cos(t).toFloat(),
        (cx - cx * cos(t) + cy * sin(t)).toFloat(), (cy - cx * sin(t) - cy * cos(t)).toFloat(),
    )

    @Test
    fun identityAtStart() {
        val g = TransformGesture(10f, 20f, 100f, 60f)
        assertTrue(g.isIdentity)
        assertMatrix(floatArrayOf(1f, 0f, 0f, 1f, 0f, 0f), matrix(g))
    }

    @Test
    fun pureTranslation() {
        val g = TransformGesture(10f, 20f, 100f, 60f)
        g.translate(30.0, -12.0)
        assertMatrix(floatArrayOf(1f, 0f, 0f, 1f, 30f, -12f), matrix(g))
    }

    @Test
    fun oneFingerDragIsAbsoluteFromTheTouchDown() {
        val g = TransformGesture(0f, 0f, 100f, 100f)
        assertEquals(TransformGesture.Hit.BODY, g.hitTest(50.0, 50.0, 10.0, 40.0))
        g.beginDrag(TransformGesture.Hit.BODY, 50.0, 50.0)
        g.drag(80.0, 70.0)
        assertMatrix(floatArrayOf(1f, 0f, 0f, 1f, 30f, 20f), matrix(g))
        g.drag(50.0, 50.0)
        assertMatrix(floatArrayOf(1f, 0f, 0f, 1f, 0f, 0f), matrix(g))
    }

    @Test
    fun rotationOf90DegreesAroundTheFrameCenter() {
        val g = TransformGesture(10f, 20f, 100f, 60f)
        // Doigts autour du centre (60, 50) : rotation pure de 90°.
        g.pinch(60.0, 50.0, 60.0, 50.0, 1.0, PI / 2)
        assertMatrix(rotationAround(PI / 2, 60.0, 50.0), matrix(g))
        // Le coin haut-gauche (10, 20) arrive en (90, 0) : x' = 0*10 - 1*20 + 110 ; y' = 1*10 + 0 - 10.
        val m = matrix(g)
        assertEquals(90f, m[0] * 10f + m[2] * 20f + m[4], 1e-4f)
        assertEquals(0f, m[1] * 10f + m[3] * 20f + m[5], 1e-4f)
    }

    @Test
    fun centeredPinchByTwo() {
        val g = TransformGesture(10f, 20f, 100f, 60f)
        g.pinch(60.0, 50.0, 60.0, 50.0, 2.0, 0.0)
        assertMatrix(floatArrayOf(2f, 0f, 0f, 2f, -60f, -50f), matrix(g))
    }

    @Test
    fun pinchAroundAnotherPointKeepsThatPointFixed() {
        val g = TransformGesture(0f, 0f, 100f, 100f)
        g.pinch(0.0, 0.0, 0.0, 0.0, 2.0, 0.0)
        val m = matrix(g)
        assertEquals(0f, m[0] * 0f + m[2] * 0f + m[4], 1e-4f)
        assertEquals(200f, m[0] * 100f + m[2] * 100f + m[4], 1e-4f)
    }

    @Test
    fun cornerHandleKeepsProportionsAndTheOppositeCorner() {
        val g = TransformGesture(0f, 0f, 100f, 100f)
        // Poignée bas-droite touchée un peu à côté : pas de saut à la pose.
        assertEquals(TransformGesture.Hit.CORNER, g.hitTest(104.0, 103.0, 12.0, 40.0))
        assertEquals(2, g.hitCorner)
        g.beginDrag(TransformGesture.Hit.CORNER, 104.0, 103.0)
        g.drag(204.0, 203.0)
        assertMatrix(floatArrayOf(2f, 0f, 0f, 2f, 0f, 0f), matrix(g))
        // La poignée suit la diagonale même si le doigt s'en écarte.
        g.drag(204.0, 103.0)
        val m = matrix(g)
        assertEquals(m[0], m[3], 1e-6f)
        assertEquals(0f, m[4], 1e-4f)
        assertEquals(0f, m[5], 1e-4f)
    }

    @Test
    fun cornerHandleWithFreeScaleStretchesEachAxis() {
        val g = TransformGesture(0f, 0f, 100f, 100f)
        g.hitTest(100.0, 100.0, 12.0, 40.0)
        g.beginDrag(TransformGesture.Hit.CORNER, 100.0, 100.0)
        g.freeScale = true
        g.drag(200.0, 100.0)
        assertMatrix(floatArrayOf(2f, 0f, 0f, 1f, 0f, 0f), matrix(g))
    }

    @Test
    fun edgeHandleChangesOnlyOneAxisAndAnchorsTheOppositeEdge() {
        val g = TransformGesture(0f, 0f, 100f, 60f)
        assertEquals(TransformGesture.Hit.EDGE, g.hitTest(102.0, 29.0, 24.0, 40.0))
        g.beginDrag(TransformGesture.Hit.EDGE, 102.0, 29.0)
        g.drag(152.0, 70.0)
        assertMatrix(floatArrayOf(1.5f, 0f, 0f, 1f, 0f, 0f), matrix(g))
    }

    @Test
    fun smallFrameKeepsAllTouchTargetsAndCanStillBeMoved() {
        val g = TransformGesture(0f, 0f, 8f, 8f)
        assertEquals(TransformGesture.Hit.BODY, g.hitTest(4.0, 4.0, 24.0, 40.0))
        assertEquals(TransformGesture.Hit.EDGE, g.hitTest(4.0, 0.0, 24.0, 40.0))
        assertEquals(TransformGesture.Hit.CORNER, g.hitTest(0.0, 0.0, 24.0, 40.0))
    }

    @Test
    fun topLeftCornerKeepsTheBottomRightFixed() {
        val g = TransformGesture(0f, 0f, 100f, 100f)
        assertEquals(TransformGesture.Hit.CORNER, g.hitTest(0.0, 0.0, 12.0, 40.0))
        g.beginDrag(TransformGesture.Hit.CORNER, 0.0, 0.0)
        g.drag(50.0, 50.0)
        val m = matrix(g)
        assertEquals(0.5f, m[0], 1e-5f)
        assertEquals(100f, m[0] * 100f + m[2] * 100f + m[4], 1e-4f)
        assertEquals(100f, m[1] * 100f + m[3] * 100f + m[5], 1e-4f)
    }

    @Test
    fun rotationHandleSetsAnAbsoluteAngle() {
        val g = TransformGesture(0f, 0f, 100f, 100f)
        // Poignée à 40 px au-dessus du bord haut : (50, -40).
        assertEquals(TransformGesture.Hit.ROTATE, g.hitTest(50.0, -40.0, 12.0, 40.0))
        g.beginDrag(TransformGesture.Hit.ROTATE, 50.0, -40.0)
        // Le doigt passe à droite du centre : un quart de tour dans le sens horaire de l'écran.
        g.drag(150.0, 50.0)
        assertMatrix(rotationAround(PI / 2, 50.0, 50.0), matrix(g))
        g.drag(50.0, -40.0)
        assertMatrix(floatArrayOf(1f, 0f, 0f, 1f, 0f, 0f), matrix(g))
    }

    @Test
    fun hitTestOutsideTheFrameFindsNothing() {
        val g = TransformGesture(0f, 0f, 100f, 100f)
        assertEquals(TransformGesture.Hit.NONE, g.hitTest(300.0, 300.0, 12.0, 40.0))
        assertEquals(TransformGesture.Hit.BODY, g.hitTest(30.0, 70.0, 12.0, 40.0))
    }

    @Test
    fun mirrorHorizontalFlipsAroundTheCenter() {
        val g = TransformGesture(0f, 0f, 100f, 60f)
        g.mirrorHorizontal()
        assertMatrix(floatArrayOf(-1f, 0f, 0f, 1f, 100f, 0f), matrix(g))
    }

    @Test
    fun mirrorHorizontalThenVerticalIsARotationOf180Degrees() {
        val g = TransformGesture(0f, 0f, 100f, 60f)
        g.mirrorHorizontal()
        g.mirrorVertical()
        assertMatrix(rotationAround(PI, 50.0, 30.0), matrix(g))
        assertTrue(!g.isMirrored)
    }

    @Test
    fun mirrorTwiceComesBack() {
        val g = TransformGesture(5f, 5f, 80f, 40f)
        g.pinch(45.0, 25.0, 45.0, 25.0, 1.5, 0.4)
        val before = matrix(g)
        g.mirrorHorizontal()
        g.mirrorHorizontal()
        assertMatrix(before, matrix(g), 1e-5f)
        g.mirrorVertical()
        g.mirrorVertical()
        assertMatrix(before, matrix(g), 1e-5f)
    }

    @Test
    fun aThousandSmallGesturesDoNotDrift() {
        val g = TransformGesture(100f, 200f, 300f, 120f)
        var angle = 0.0
        var scale = 1.0
        var tx = 0.0
        var ty = 0.0
        for (i in 0 until 1000) {
            val f = 1.0 + 0.0007 * sin(i * 0.37)
            val da = 0.0011 * cos(i * 0.21)
            val dx = 0.31 * sin(i * 0.13)
            val dy = -0.27 * cos(i * 0.17)
            // Pincement autour du centre courant, puis petit déplacement.
            g.pinch(g.centerX, g.centerY, g.centerX, g.centerY, f, da)
            g.translate(dx, dy)
            angle += da
            scale *= f
            tx += dx
            ty += dy
        }
        // Recomposition directe : M = T(c + t) R(angle) S T(-c), c = centre du cadre initial.
        val cx = 250.0
        val cy = 260.0
        val a = cos(angle) * scale
        val b = sin(angle) * scale
        val c = -sin(angle) * scale
        val d = cos(angle) * scale
        val expected = floatArrayOf(
            a.toFloat(), b.toFloat(), c.toFloat(), d.toFloat(),
            (cx + tx - (a * cx + c * cy)).toFloat(), (cy + ty - (b * cx + d * cy)).toFloat(),
        )
        assertMatrix(expected, matrix(g), 1e-4f)
    }

    @Test
    fun scaleStaysInsideTheEngineRange() {
        val g = TransformGesture(0f, 0f, 100f, 100f)
        repeat(50) { g.pinch(50.0, 50.0, 50.0, 50.0, 0.1, 0.0) }
        assertTrue(matrix(g)[0] >= 1f / 256f)
        repeat(50) { g.pinch(50.0, 50.0, 50.0, 50.0, 10.0, 0.0) }
        assertTrue(matrix(g)[0] <= 256f)
    }

    @Test
    fun cornersFollowTheTransformation() {
        val g = TransformGesture(0f, 0f, 100f, 100f)
        g.translate(10.0, 20.0)
        val out = FloatArray(8)
        g.writeCorners(out)
        assertEquals(10f, out[0], 1e-4f)
        assertEquals(20f, out[1], 1e-4f)
        assertEquals(110f, out[4], 1e-4f)
        assertEquals(120f, out[5], 1e-4f)
    }

    @Test
    fun frameAndContentFollowTheSameScreenTranslation() {
        for (rotation in listOf(0f, 0.63f)) {
            for (mirroredView in listOf(false, true)) {
                val view = ViewTransform(panX = 180f, panY = 37f, zoom = 1.7f, rotationRad = rotation)
                val width = 800f
                val projection = FloatArray(9)
                view.writeCanvasToScreenMatrix(projection, if (mirroredView) width else null)
                fun project(x: Float, y: Float) = Pair(
                    projection[0] * x + projection[1] * y + projection[2],
                    projection[3] * x + projection[4] * y + projection[5],
                )
                val gesture = TransformGesture(0f, 0f, 120f, 80f)
                val (screenX, screenY) = project(60f, 40f)
                val dx = 42f
                val dy = -23f
                val moved = view.screenToCanvas(
                    if (mirroredView) width - (screenX + dx) else screenX + dx,
                    screenY + dy,
                )
                gesture.beginDrag(TransformGesture.Hit.BODY, 60.0, 40.0)
                gesture.drag(moved.x.toDouble(), moved.y.toDouble())

                val (startX, startY) = project(0f, 0f)
                val corners = FloatArray(8).also(gesture::writeCorners)
                val frame = project(corners[0], corners[1])
                val content = matrix(gesture).let { project(it[4], it[5]) }
                assertEquals(content.first, frame.first, 1e-4f)
                assertEquals(content.second, frame.second, 1e-4f)
                assertEquals(startX + dx, frame.first, 1e-4f)
                assertEquals(startY + dy, frame.second, 1e-4f)
            }
        }
    }

    @Test
    fun fromBoundsRejectsAnEmptyFrame() {
        assertEquals(null, TransformGesture.fromBounds(floatArrayOf(0f, 0f, 0f, 10f)))
    }
}
