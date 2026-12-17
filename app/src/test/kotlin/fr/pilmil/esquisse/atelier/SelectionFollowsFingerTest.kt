package fr.pilmil.esquisse.atelier

import fr.pilmil.esquisse.input.ViewTransform
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test
import kotlin.math.PI
import kotlin.math.abs
import kotlin.math.atan2
import kotlin.math.hypot

private const val SCREEN_WIDTH = 800f
private const val TOLERANCE = 1e-2f
private const val HIT_RADIUS = 12.0
private const val ROTATE_OFFSET = 25.0

/**
 * Bug #6 : le cadre de la sélection doit suivre le doigt (et le contenu) quels que soient la rotation et le miroir de
 * la vue. Chaque test rejoue le chemin réel d'un geste : doigt (écran réel) → miroir éventuel → `screenToCanvas`
 * → [TransformGesture] → projection de l'overlay (`writeCanvasToScreenMatrix` avec miroir) → écran réel.
 */
class SelectionFollowsFingerTest {
    private data class Pt(val x: Float, val y: Float) {
        operator fun plus(o: Pt) = Pt(x + o.x, y + o.y)
        operator fun minus(o: Pt) = Pt(x - o.x, y - o.y)
        operator fun times(k: Float) = Pt(x * k, y * k)
    }

    private class Screen(val view: ViewTransform, val mirrored: Boolean) {
        private val toScreen = FloatArray(9).also {
            view.writeCanvasToScreenMatrix(it, if (mirrored) SCREEN_WIDTH else null)
        }

        val label: String get() = "rotation=${view.rotationRad} miroir=$mirrored"

        /** Toile → écran réel, comme `SelectionOverlay`. */
        fun project(x: Float, y: Float) = Pt(
            toScreen[0] * x + toScreen[1] * y + toScreen[2],
            toScreen[3] * x + toScreen[4] * y + toScreen[5],
        )

        /** Écran réel → repère de l'arbitre de gestes (miroir des abscisses, comme `EsquisseCanvasView.onTouchEvent`). */
        fun gesturePoint(raw: Pt) = Pt(if (mirrored) SCREEN_WIDTH - raw.x else raw.x, raw.y)

        /** Doigt posé en [raw] (écran réel) → point de toile transmis au contrôleur. */
        fun finger(raw: Pt): Pt {
            val g = gesturePoint(raw)
            val c = view.screenToCanvas(g.x, g.y)
            return Pt(c.x, c.y)
        }
    }

    private fun forEachScreen(block: (Screen) -> Unit) {
        val rotations = listOf(0.0, PI / 2, PI, 3 * PI / 2, 0.63, -1.2)
        for (rotation in rotations) {
            for (mirrored in listOf(false, true)) {
                val view = ViewTransform(panX = 180f, panY = 37f, zoom = 1.7f, rotationRad = rotation.toFloat())
                block(Screen(view, mirrored))
            }
        }
    }

    private fun fresh() = TransformGesture(0f, 0f, 120f, 80f)

    /** Geste déjà tourné, agrandi et retourné : les cas où l'ordre des coins et les repères se croisent. */
    private fun moved() = TransformGesture(0f, 0f, 120f, 80f).also {
        it.pinch(60.0, 40.0, 70.0, 45.0, 1.25, 0.5)
        it.mirrorHorizontal()
    }

    private val gestures: List<() -> TransformGesture> = listOf(::fresh, ::moved)

    private fun matrix(g: TransformGesture) = FloatArray(6).also { g.writeMatrix(it) }

    private fun frameCorners(s: Screen, g: TransformGesture): List<Pt> {
        val c = FloatArray(8).also { g.writeCorners(it) }
        return (0 until 4).map { s.project(c[2 * it], c[2 * it + 1]) }
    }

    private fun frameEdges(s: Screen, g: TransformGesture): List<Pt> {
        val c = FloatArray(8).also { g.writeCorners(it) }
        val e = FloatArray(8).also { g.writeEdges(c, it) }
        return (0 until 4).map { s.project(e[2 * it], e[2 * it + 1]) }
    }

    private fun rotationHandle(s: Screen, g: TransformGesture): Pt {
        val r = FloatArray(2).also { g.writeRotationHandle(ROTATE_OFFSET, it) }
        return s.project(r[0], r[1])
    }

    private fun center(s: Screen, g: TransformGesture) = s.project(g.centerX.toFloat(), g.centerY.toFloat())

    /** Les 4 coins du dessin d'origine (cadre 120 × 80) passés par la matrice envoyée au moteur, en écran réel. */
    private fun contentCorners(s: Screen, g: TransformGesture): List<Pt> {
        val m = matrix(g)
        return listOf(0f to 0f, 120f to 0f, 120f to 80f, 0f to 80f).map { (x, y) ->
            s.project(m[0] * x + m[2] * y + m[4], m[1] * x + m[3] * y + m[5])
        }
    }

    private fun assertPt(label: String, expected: Pt, actual: Pt) {
        assertEquals("$label x", expected.x, actual.x, TOLERANCE)
        assertEquals("$label y", expected.y, actual.y, TOLERANCE)
    }

    private fun hit(g: TransformGesture, p: Pt) = g.hitTest(p.x.toDouble(), p.y.toDouble(), HIT_RADIUS, ROTATE_OFFSET)

    private fun begin(g: TransformGesture, hit: TransformGesture.Hit, p: Pt) =
        g.beginDrag(hit, p.x.toDouble(), p.y.toDouble())

    private fun drag(g: TransformGesture, p: Pt) = g.drag(p.x.toDouble(), p.y.toDouble())

    // ---- Déplacement ----

    @Test
    fun bodyDragMovesFrameAndContentWithTheFinger() {
        forEachScreen { s ->
            for (make in gestures) {
                val g = make()
                val frameBefore = frameCorners(s, g)
                val contentBefore = contentCorners(s, g)
                val centerRaw = center(s, g)
                val down = s.finger(centerRaw)
                assertEquals(s.label, TransformGesture.Hit.BODY, hit(g, down))
                begin(g, TransformGesture.Hit.BODY, down)
                val delta = Pt(42f, -23f)
                drag(g, s.finger(centerRaw + delta))

                val frameAfter = frameCorners(s, g)
                val contentAfter = contentCorners(s, g)
                for (i in 0 until 4) {
                    assertPt("${s.label} cadre $i", frameBefore[i] + delta, frameAfter[i])
                    assertPt("${s.label} contenu $i", contentBefore[i] + delta, contentAfter[i])
                }
            }
        }
    }

    // ---- Rotation ----

    @Test
    fun rotationHandleStaysOnTheRayThroughTheFinger() {
        forEachScreen { s ->
            for (make in gestures) {
                val g = make()
                val centerRaw = center(s, g)
                val down = s.finger(rotationHandle(s, g))
                assertEquals(s.label, TransformGesture.Hit.ROTATE, hit(g, down))
                begin(g, TransformGesture.Hit.ROTATE, down)
                val target = centerRaw + Pt(-120f, 90f)
                drag(g, s.finger(target))

                val handle = rotationHandle(s, g) - centerRaw
                val wanted = target - centerRaw
                val cross = handle.x * wanted.y - handle.y * wanted.x
                val dot = handle.x * wanted.x + handle.y * wanted.y
                assertEquals(s.label, 0f, cross / (hypot(handle.x, handle.y) * hypot(wanted.x, wanted.y)), 1e-4f)
                assertTrue("${s.label} poignée du côté du doigt", dot > 0f)
                assertPt("${s.label} centre immobile", centerRaw, center(s, g))
            }
        }
    }

    // ---- Redimensionnement ----

    @Test
    fun proportionalCornerDragKeepsTheCornerUnderTheFinger() {
        forEachScreen { s ->
            for (make in gestures) {
                for (i in 0 until 4) {
                    val g = make()
                    val raw = frameCorners(s, g)
                    val opposite = raw[(i + 2) % 4]
                    val down = s.finger(raw[i])
                    assertEquals(s.label, TransformGesture.Hit.CORNER, hit(g, down))
                    assertEquals(s.label, i, g.hitCorner)
                    begin(g, TransformGesture.Hit.CORNER, down)
                    val target = raw[i] + (raw[i] - opposite) * 0.3f
                    drag(g, s.finger(target))

                    val after = frameCorners(s, g)
                    assertPt("${s.label} coin $i sous le doigt", target, after[i])
                    assertPt("${s.label} coin opposé fixe", opposite, after[(i + 2) % 4])
                }
            }
        }
    }

    @Test
    fun freeCornerDragKeepsTheCornerUnderTheFinger() {
        forEachScreen { s ->
            for (make in gestures) {
                for (i in 0 until 4) {
                    val g = make()
                    val raw = frameCorners(s, g)
                    val opposite = raw[(i + 2) % 4]
                    val down = s.finger(raw[i])
                    assertEquals(s.label, TransformGesture.Hit.CORNER, hit(g, down))
                    begin(g, TransformGesture.Hit.CORNER, down)
                    g.freeScale = true
                    val diagonal = raw[i] - opposite
                    val target = raw[i] + diagonal * 0.2f + Pt(-diagonal.y, diagonal.x) * 0.1f
                    drag(g, s.finger(target))

                    val after = frameCorners(s, g)
                    assertPt("${s.label} coin $i sous le doigt", target, after[i])
                    assertPt("${s.label} coin opposé fixe", opposite, after[(i + 2) % 4])
                }
            }
        }
    }

    @Test
    fun edgeDragKeepsTheEdgeUnderTheFinger() {
        forEachScreen { s ->
            for (make in gestures) {
                for (i in 0 until 4) {
                    val g = make()
                    val edges = frameEdges(s, g)
                    val opposite = edges[(i + 2) % 4]
                    val down = s.finger(edges[i])
                    assertEquals(s.label, TransformGesture.Hit.EDGE, hit(g, down))
                    begin(g, TransformGesture.Hit.EDGE, down)
                    val target = edges[i] + (edges[i] - opposite) * 0.3f
                    drag(g, s.finger(target))

                    val after = frameEdges(s, g)
                    assertPt("${s.label} bord $i sous le doigt", target, after[i])
                    assertPt("${s.label} bord opposé fixe", opposite, after[(i + 2) % 4])
                }
            }
        }
    }

    // ---- Deux doigts ----

    @Test
    fun pinchCarriesTheContentLikeTheTwoFingers() {
        forEachScreen { s ->
            for (make in gestures) {
                val g = make()
                val frameBefore = frameCorners(s, g)
                val contentBefore = contentCorners(s, g)
                val a0 = Pt(300f, 420f)
                val b0 = Pt(520f, 380f)
                val a1 = Pt(270f, 460f)
                val b1 = Pt(600f, 330f)

                // Comme l'arbitre : positions dans le repère de gestes, angle et écartement mesurés dans ce repère.
                val ua0 = s.gesturePoint(a0)
                val ub0 = s.gesturePoint(b0)
                val ua1 = s.gesturePoint(a1)
                val ub1 = s.gesturePoint(b1)
                val span0 = hypot(ub0.x - ua0.x, ub0.y - ua0.y)
                val span1 = hypot(ub1.x - ua1.x, ub1.y - ua1.y)
                val dAngle = atan2(ub1.y - ua1.y, ub1.x - ua1.x) - atan2(ub0.y - ua0.y, ub0.x - ua0.x)
                val prev = s.finger((a0 + b0) * 0.5f)
                val now = s.finger((a1 + b1) * 0.5f)
                g.pinch(
                    prev.x.toDouble(), prev.y.toDouble(), now.x.toDouble(), now.y.toDouble(),
                    (span1 / span0).toDouble(), dAngle.toDouble(),
                )

                // Similitude de l'écran réel qui envoie a0 sur a1 et b0 sur b1 (nombres complexes : k = v1 / v0).
                val v0 = b0 - a0
                val v1 = b1 - a1
                val den = v0.x * v0.x + v0.y * v0.y
                val kr = (v1.x * v0.x + v1.y * v0.y) / den
                val ki = (v1.y * v0.x - v1.x * v0.y) / den
                fun carried(p: Pt): Pt {
                    val z = p - a0
                    return a1 + Pt(kr * z.x - ki * z.y, kr * z.y + ki * z.x)
                }
                val frameAfter = frameCorners(s, g)
                val contentAfter = contentCorners(s, g)
                for (i in 0 until 4) {
                    assertPt("${s.label} cadre $i", carried(frameBefore[i]), frameAfter[i])
                    assertPt("${s.label} contenu $i", carried(contentBefore[i]), contentAfter[i])
                }
            }
        }
    }

    // ---- Miroir à l'écran ----

    @Test
    fun screenMirrorKeepsItsAxisWhateverTheViewRotation() {
        forEachScreen { s ->
            for (make in gestures) {
                for (vertical in listOf(false, true)) {
                    val g = make()
                    val before = contentCorners(s, g)
                    val centerRaw = center(s, g)
                    g.mirrorOnScreen(vertical, s.view.rotationRad)

                    val after = contentCorners(s, g)
                    for (i in 0 until 4) {
                        val expected = if (vertical) {
                            Pt(before[i].x, 2f * centerRaw.y - before[i].y)
                        } else {
                            Pt(2f * centerRaw.x - before[i].x, before[i].y)
                        }
                        assertPt("${s.label} vertical=$vertical coin $i", expected, after[i])
                    }
                    assertPt("${s.label} centre immobile", centerRaw, center(s, g))

                    // Le cadre dessiné reste sur le contenu (mêmes quatre coins, dans un ordre quelconque).
                    val frame = frameCorners(s, g)
                    for (corner in after) {
                        assertTrue(
                            "${s.label} cadre sur le contenu",
                            frame.any { hypot(it.x - corner.x, it.y - corner.y) < TOLERANCE * 4f },
                        )
                    }
                }
            }
        }
    }

    @Test
    fun screenMirrorOfAViewRotatedBy90DegreesFlipsAlongTheScreenAxis() {
        val view = ViewTransform(panX = 180f, panY = 37f, zoom = 1.7f, rotationRad = (PI / 2).toFloat())
        val s = Screen(view, mirrored = false)
        val g = fresh()
        val before = contentCorners(s, g)
        g.mirrorOnScreen(vertical = false, viewRotationRad = view.rotationRad)
        val after = contentCorners(s, g)
        // Miroir gauche-droite à l'écran : les ordonnées d'écran ne bougent pas.
        for (i in 0 until 4) assertEquals(before[i].y, after[i].y, TOLERANCE)
        // Le miroir de la toile seul (sans la vue) les aurait retournées.
        val naive = fresh().also { it.mirrorHorizontal() }
        val naiveAfter = contentCorners(s, naive)
        assertTrue((0 until 4).any { abs(before[it].y - naiveAfter[it].y) > 1f })
    }

    @Test
    fun screenMirrorWithAnUpwardViewIsThePlainCanvasMirror() {
        val a = moved()
        val b = moved()
        a.mirrorOnScreen(vertical = false, viewRotationRad = 0f)
        b.mirrorHorizontal()
        val ma = matrix(a)
        val mb = matrix(b)
        for (i in 0 until 6) assertEquals("m[$i]", mb[i], ma[i], 1e-6f)
    }

    @Test
    fun screenMirrorTwiceComesBack() {
        forEachScreen { s ->
            for (vertical in listOf(false, true)) {
                val g = moved()
                val before = matrix(g)
                g.mirrorOnScreen(vertical, s.view.rotationRad)
                g.mirrorOnScreen(vertical, s.view.rotationRad)
                val after = matrix(g)
                for (i in 0 until 6) assertEquals("${s.label} m[$i]", before[i], after[i], 1e-4f)
            }
        }
    }
}
