package fr.pilmil.esquisse.atelier

import kotlin.math.PI
import kotlin.math.atan2
import kotlin.math.cos
import kotlin.math.hypot
import kotlin.math.max
import kotlin.math.min
import kotlin.math.sin

/**
 * Transformation interactive du contenu sélectionné, en coordonnées de toile. Classe pure.
 *
 * L'état est un petit jeu de paramètres (translation du centre, échelles x / y, angle, miroir) autour d'un pivot fixe,
 * le centre du cadre initial (boîte de `es_selection_bounds`). La matrice envoyée au moteur est **recomposée à partir
 * de ces paramètres** à chaque appel : jamais de produit d'incréments de matrices, donc aucune dérive numérique.
 * Les glisser et les poignées sont calculés en absolu depuis l'état pris à la pose du doigt.
 *
 *     M = T(centre + t) · R(angle) · diag(±sx, sy) · T(−centre)        (le signe − = miroir)
 *
 * Convention du moteur : x' = a·x + c·y + tx ; y' = b·x + d·y + ty, pixels d'origine vers arrivée, relative à `begin`.
 */
class TransformGesture(
    private val frameX: Float,
    private val frameY: Float,
    private val frameW: Float,
    private val frameH: Float,
) {
    enum class Hit { NONE, BODY, ROTATE, CORNER, EDGE }

    private val pivotX = frameX + frameW * 0.5
    private val pivotY = frameY + frameH * 0.5

    // Paramètres (double : l'accumulation de 1 000 petits gestes ne doit pas dériver).
    private var tx = 0.0
    private var ty = 0.0
    private var sx = 1.0
    private var sy = 1.0
    private var angle = 0.0
    private var mirrored = false

    /** Mise à l'échelle libre des poignées d'angle (appui long) ; sinon proportions gardées. */
    var freeScale: Boolean = false

    var hitCorner: Int = -1
        private set

    private var hitEdge = -1

    // État pris à la pose du doigt (glisser en absolu).
    private var dragHit = Hit.NONE
    private var downX = 0.0
    private var downY = 0.0
    private var startTx = 0.0
    private var startTy = 0.0
    private var startSx = 1.0
    private var startSy = 1.0
    private var startAngle = 0.0
    private var startHandleX = 0.0
    private var startHandleY = 0.0
    private var startOppX = 0.0
    private var startOppY = 0.0
    private var cornerSignX = 1
    private var cornerSignY = 1

    val centerX: Double get() = pivotX + tx
    val centerY: Double get() = pivotY + ty
    val rotationRad: Double get() = angle
    val scaleX: Double get() = sx
    val scaleY: Double get() = sy
    val isMirrored: Boolean get() = mirrored

    val isIdentity: Boolean
        get() = tx == 0.0 && ty == 0.0 && sx == 1.0 && sy == 1.0 && angle == 0.0 && !mirrored

    fun reset() {
        tx = 0.0; ty = 0.0; sx = 1.0; sy = 1.0; angle = 0.0; mirrored = false
        freeScale = false
        dragHit = Hit.NONE
    }

    /** Écrit {a, b, c, d, tx, ty} (moteur) dans [out], recomposée à partir des paramètres. */
    fun writeMatrix(out: FloatArray) {
        val co = cos(angle)
        val si = sin(angle)
        val lx = if (mirrored) -sx else sx
        val a = co * lx
        val b = si * lx
        val c = -si * sy
        val d = co * sy
        out[0] = a.toFloat()
        out[1] = b.toFloat()
        out[2] = c.toFloat()
        out[3] = d.toFloat()
        out[4] = (centerX - (a * pivotX + c * pivotY)).toFloat()
        out[5] = (centerY - (b * pivotX + d * pivotY)).toFloat()
    }

    // ---- Gestes sans état de pose ----

    /** Translation relative (utile aux tests et aux flèches) : s'ajoute aux paramètres. */
    fun translate(dx: Double, dy: Double) {
        tx += dx
        ty += dy
    }

    /**
     * Deux doigts : similitude (déplacement du milieu, facteur d'échelle, rotation) appliquée au contenu autour du
     * milieu précédent ; tout est en coordonnées de toile.
     */
    fun pinch(
        prevMidX: Double,
        prevMidY: Double,
        midX: Double,
        midY: Double,
        scaleFactor: Double,
        deltaAngleRad: Double,
    ) {
        val f = scaleFactor.coerceIn(0.01, 100.0)
        val co = cos(deltaAngleRad)
        val si = sin(deltaAngleRad)
        val rx = centerX - prevMidX
        val ry = centerY - prevMidY
        val newCx = midX + f * (co * rx - si * ry)
        val newCy = midY + f * (si * rx + co * ry)
        tx = newCx - pivotX
        ty = newCy - pivotY
        angle += deltaAngleRad
        sx = (sx * f).coerceIn(MIN_SCALE, MAX_SCALE)
        sy = (sy * f).coerceIn(MIN_SCALE, MAX_SCALE)
    }

    /** Miroir horizontal à l'écran, autour du centre courant du cadre. */
    fun mirrorHorizontal() {
        angle = -angle
        mirrored = !mirrored
    }

    /** Miroir vertical à l'écran, autour du centre courant du cadre. */
    fun mirrorVertical() {
        angle = PI - angle
        mirrored = !mirrored
    }

    // ---- Géométrie du cadre ----

    private fun halfW(): Double = frameW * 0.5 * sx
    private fun halfH(): Double = frameH * 0.5 * sy

    /** Coins du cadre (haut-gauche, haut-droit, bas-droit, bas-gauche) dans [out] (8 flottants). */
    fun writeCorners(out: FloatArray) {
        val m = FloatArray(6)
        writeMatrix(m)
        for (i in 0 until 4) {
            // Le miroir du contenu échange les coins gauche/droite. Garder l'ordre visuel des poignées.
            val left = (i == 0 || i == 3) != mirrored
            val x = if (left) frameX else frameX + frameW
            val y = if (i < 2) frameY else frameY + frameH
            out[2 * i] = m[0] * x + m[2] * y + m[4]
            out[2 * i + 1] = m[1] * x + m[3] * y + m[5]
        }
    }

    /** Grille 3×3 transformée par l'état affine courant (18 flottants : ligne par ligne). */
    fun writeMesh3x3(out18: FloatArray) {
        val m = FloatArray(6)
        writeMatrix(m)
        for (r in 0 until 3) {
            val y = frameY + frameH * (r * 0.5f)
            for (c in 0 until 3) {
                val x = frameX + frameW * (c * 0.5f)
                val idx = (r * 3 + c) * 2
                out18[idx] = m[0] * x + m[2] * y + m[4]
                out18[idx + 1] = m[1] * x + m[3] * y + m[5]
            }
        }
    }

    /** Poignée de rotation : au-dessus du milieu du bord haut, à [offset] (pixels de toile) du cadre. */
    fun writeRotationHandle(offset: Double, out: FloatArray) {
        val ex = cos(angle)
        val ey = sin(angle)
        val ly = -(halfH() + offset)
        out[0] = (centerX - ey * ly).toFloat()
        out[1] = (centerY + ex * ly).toFloat()
    }

    /** Milieux des bords, dans le même ordre que les segments du cadre. */
    fun writeEdges(corners: FloatArray, out: FloatArray) {
        for (i in 0 until 4) {
            val next = (i + 1) % 4
            out[2 * i] = (corners[2 * i] + corners[2 * next]) * 0.5f
            out[2 * i + 1] = (corners[2 * i + 1] + corners[2 * next + 1]) * 0.5f
        }
    }

    /** Le point le plus proche départage les cibles lorsque le cadre est petit. */
    fun hitTest(px: Double, py: Double, handleRadius: Double, rotateOffset: Double): Hit {
        hitCorner = -1
        hitEdge = -1
        val ex = cos(angle)
        val ey = sin(angle)
        val dx = px - centerX
        val dy = py - centerY
        val lx = kotlin.math.abs(ex * dx + ey * dy)
        val ly = kotlin.math.abs(-ey * dx + ex * dy)
        if (lx < halfW() * 0.5 && ly < halfH() * 0.5) return Hit.BODY

        val rotation = FloatArray(2)
        writeRotationHandle(rotateOffset, rotation)
        val corners = FloatArray(8)
        writeCorners(corners)
        val edges = FloatArray(8)
        writeEdges(corners, edges)
        var best = Hit.NONE
        var distance = handleRadius
        val rotateDistance = hypot(px - rotation[0], py - rotation[1])
        if (rotateDistance <= distance) {
            best = Hit.ROTATE
            distance = rotateDistance
        }
        for (i in 0 until 4) {
            val cornerDistance = hypot(px - corners[2 * i], py - corners[2 * i + 1])
            if (cornerDistance <= distance) {
                best = Hit.CORNER
                distance = cornerDistance
                hitCorner = i
            }
            val edgeDistance = hypot(px - edges[2 * i], py - edges[2 * i + 1])
            if (edgeDistance <= distance) {
                best = Hit.EDGE
                distance = edgeDistance
                hitEdge = i
            }
        }
        if (best != Hit.CORNER) hitCorner = -1
        if (best != Hit.EDGE) hitEdge = -1
        if (best != Hit.NONE) return best
        return if (lx <= halfW() && ly <= halfH()) Hit.BODY else Hit.NONE
    }

    // ---- Glisser d'un doigt (absolu depuis la pose) ----

    /** Pose du doigt en (px, py) sur [hit] (résultat de [hitTest]) ; [hitCorner] désigne la poignée d'angle. */
    fun beginDrag(hit: Hit, px: Double, py: Double) {
        dragHit = hit
        downX = px
        downY = py
        startTx = tx
        startTy = ty
        startSx = sx
        startSy = sy
        startAngle = angle
        if (hit == Hit.CORNER || hit == Hit.EDGE) {
            if (hit == Hit.CORNER) {
                cornerSignX = if (hitCorner == 0 || hitCorner == 3) -1 else 1
                cornerSignY = if (hitCorner < 2) -1 else 1
            } else {
                cornerSignX = when (hitEdge) {
                    1 -> 1
                    3 -> -1
                    else -> 0
                }
                cornerSignY = when (hitEdge) {
                    0 -> -1
                    2 -> 1
                    else -> 0
                }
            }
            val ex = cos(angle)
            val ey = sin(angle)
            val lx = cornerSignX * halfW()
            val ly = cornerSignY * halfH()
            startHandleX = centerX + ex * lx - ey * ly
            startHandleY = centerY + ey * lx + ex * ly
            startOppX = 2 * centerX - startHandleX
            startOppY = 2 * centerY - startHandleY
        }
    }

    fun drag(px: Double, py: Double) {
        when (dragHit) {
            Hit.BODY -> {
                tx = startTx + (px - downX)
                ty = startTy + (py - downY)
            }
            Hit.ROTATE -> {
                val c0x = pivotX + startTx
                val c0y = pivotY + startTy
                val a0 = atan2(downY - c0y, downX - c0x)
                val a1 = atan2(py - c0y, px - c0x)
                angle = startAngle + wrap(a1 - a0)
            }
            Hit.CORNER, Hit.EDGE -> dragHandle(px, py)
            Hit.NONE -> Unit
        }
    }

    fun endDrag() {
        dragHit = Hit.NONE
        freeScale = false
    }

    private fun dragHandle(rawX: Double, rawY: Double) {
        // Le doigt garde son décalage initial par rapport à la poignée : pas de saut à la pose.
        val px = rawX + (startHandleX - downX)
        val py = rawY + (startHandleY - downY)
        val c0x = pivotX + startTx
        val c0y = pivotY + startTy
        if (dragHit == Hit.CORNER && !freeScale) {
            val hx = startHandleX - startOppX
            val hy = startHandleY - startOppY
            val len2 = hx * hx + hy * hy
            if (len2 < 1e-9) return
            val f = ((px - startOppX) * hx + (py - startOppY) * hy) / len2
            val lo = max(MIN_SCALE / startSx, MIN_SCALE / startSy)
            val hi = min(MAX_SCALE / startSx, MAX_SCALE / startSy)
            val k = f.coerceIn(lo, hi)
            sx = startSx * k
            sy = startSy * k
            tx = startOppX + k * (c0x - startOppX) - pivotX
            ty = startOppY + k * (c0y - startOppY) - pivotY
            return
        }
        val ex = cos(startAngle)
        val ey = sin(startAngle)
        val dx = px - startOppX
        val dy = py - startOppY
        val lw = (ex * dx + ey * dy) * cornerSignX
        val lh = (-ey * dx + ex * dy) * cornerSignY
        val nsx = if (cornerSignX == 0) startSx else (lw / frameW).coerceIn(MIN_SCALE, MAX_SCALE)
        val nsy = if (cornerSignY == 0) startSy else (lh / frameH).coerceIn(MIN_SCALE, MAX_SCALE)
        val w = frameW * nsx
        val h = frameH * nsy
        sx = nsx
        sy = nsy
        val ox = cornerSignX * w * 0.5
        val oy = cornerSignY * h * 0.5
        tx = startOppX + ex * ox - ey * oy - pivotX
        ty = startOppY + ey * ox + ex * oy - pivotY
    }

    private fun wrap(a: Double): Double {
        var r = a
        while (r > PI) r -= 2 * PI
        while (r < -PI) r += 2 * PI
        return r
    }

    companion object {
        /** Bornes d'échelle de l'appli, à l'intérieur de celles du moteur (1/256 à 256). */
        const val MIN_SCALE = 0.02
        const val MAX_SCALE = 64.0

        /** Un cadre sans surface ne peut pas être transformé. */
        fun fromBounds(xywh: FloatArray): TransformGesture? =
            if (xywh[2] > 0f && xywh[3] > 0f) TransformGesture(xywh[0], xywh[1], xywh[2], xywh[3]) else null
    }
}
