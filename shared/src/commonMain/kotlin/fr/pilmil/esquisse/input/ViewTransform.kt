package fr.pilmil.esquisse.input

import kotlin.math.cos
import kotlin.math.min
import kotlin.math.sin

data class CanvasPoint(
    val x: Float,
    val y: Float,
)

/**
 * Transformation de vue 2D (pan, zoom, rotation libre) entre pixels de toile et pixels d'écran.
 * Toutes les matrices 3×3 sont stockées ligne par ligne (row-major).
 */
data class ViewTransform(
    val panX: Float = 0f,
    val panY: Float = 0f,
    val zoom: Float = 1f,
    val rotationRad: Float = 0f,
) {
    fun clamped(): ViewTransform = copy(zoom = zoom.coerceIn(MIN_ZOOM, MAX_ZOOM))

    /** Écrit la matrice 3×3 toile → écran (ligne par ligne) dans [out] sans allocation. */
    fun writeCanvasToScreenMatrix(out: FloatArray, mirrorWidth: Float? = null) {
        val z = zoom.coerceIn(MIN_ZOOM, MAX_ZOOM)
        val c = cos(rotationRad.toDouble()).toFloat()
        val s = sin(rotationRad.toDouble()).toFloat()
        out[0] = z * c
        out[1] = -z * s
        out[2] = panX
        if (mirrorWidth != null) {
            out[0] = -out[0]
            out[1] = -out[1]
            out[2] = mirrorWidth - out[2]
        }
        out[3] = z * s
        out[4] = z * c
        out[5] = panY
        out[6] = 0f
        out[7] = 0f
        out[8] = 1f
    }

    /** Écrit la matrice 3×3 écran → toile (ligne par ligne) dans [out] sans allocation. */
    fun writeScreenToCanvasMatrix(out: FloatArray) {
        val z = zoom.coerceIn(MIN_ZOOM, MAX_ZOOM)
        val invZ = 1f / z
        val c = cos(rotationRad.toDouble()).toFloat()
        val s = sin(rotationRad.toDouble()).toFloat()
        out[0] = c * invZ
        out[1] = s * invZ
        out[2] = -(c * panX + s * panY) * invZ
        out[3] = -s * invZ
        out[4] = c * invZ
        out[5] = -(-s * panX + c * panY) * invZ
        out[6] = 0f
        out[7] = 0f
        out[8] = 1f
    }

    fun canvasToScreenMatrix(): FloatArray = FloatArray(9).also { writeCanvasToScreenMatrix(it) }

    fun screenToCanvasMatrix(): FloatArray = FloatArray(9).also { writeScreenToCanvasMatrix(it) }

    fun canvasToScreen(cx: Float, cy: Float): CanvasPoint {
        val z = zoom.coerceIn(MIN_ZOOM, MAX_ZOOM)
        val c = cos(rotationRad.toDouble()).toFloat()
        val s = sin(rotationRad.toDouble()).toFloat()
        return CanvasPoint(
            x = z * (c * cx - s * cy) + panX,
            y = z * (s * cx + c * cy) + panY,
        )
    }

    fun screenToCanvas(sx: Float, sy: Float): CanvasPoint {
        val z = zoom.coerceIn(MIN_ZOOM, MAX_ZOOM)
        val invZ = 1f / z
        val c = cos(rotationRad.toDouble()).toFloat()
        val s = sin(rotationRad.toDouble()).toFloat()
        val dx = sx - panX
        val dy = sy - panY
        return CanvasPoint(
            x = invZ * (c * dx + s * dy),
            y = invZ * (-s * dx + c * dy),
        )
    }

    /**
     * Applique un geste à 2 doigts (déplacement, pincement, rotation) en conservant
     * le point de toile sous [prevMidX]/[prevMidY] aligné sous [midX]/[midY].
     */
    fun applyTwoFingerGesture(
        prevMidX: Float,
        prevMidY: Float,
        midX: Float,
        midY: Float,
        scaleFactor: Float,
        deltaAngleRad: Float,
    ): ViewTransform {
        val anchor = screenToCanvas(prevMidX, prevMidY)
        val newZoom = (zoom.coerceIn(MIN_ZOOM, MAX_ZOOM) * scaleFactor).coerceIn(MIN_ZOOM, MAX_ZOOM)
        val newRot = rotationRad + deltaAngleRad
        val c = cos(newRot.toDouble()).toFloat()
        val s = sin(newRot.toDouble()).toFloat()
        val newPanX = midX - newZoom * (c * anchor.x - s * anchor.y)
        val newPanY = midY - newZoom * (s * anchor.x + c * anchor.y)
        return ViewTransform(
            panX = newPanX,
            panY = newPanY,
            zoom = newZoom,
            rotationRad = newRot,
        )
    }

    companion object {
        const val MIN_ZOOM = 0.15f
        const val MAX_ZOOM = 12.0f

        fun fitToScreen(
            canvasWidth: Int,
            canvasHeight: Int,
            viewWidth: Int,
            viewHeight: Int,
            marginRatio: Float = 0.92f,
        ): ViewTransform {
            if (canvasWidth <= 0 || canvasHeight <= 0 || viewWidth <= 0 || viewHeight <= 0) {
                return ViewTransform()
            }
            val zx = viewWidth * marginRatio / canvasWidth.toFloat()
            val zy = viewHeight * marginRatio / canvasHeight.toFloat()
            val zoom = min(zx, zy).coerceIn(MIN_ZOOM, MAX_ZOOM)
            val panX = (viewWidth - canvasWidth * zoom) * 0.5f
            val panY = (viewHeight - canvasHeight * zoom) * 0.5f
            return ViewTransform(panX = panX, panY = panY, zoom = zoom, rotationRad = 0f)
        }

        /** Multiplie deux matrices 3×3 ligne par ligne (`out = a * b`) sans allocation. */
        fun multiply3x3(a: FloatArray, b: FloatArray, out: FloatArray) {
            val b00 = b[0]
            val b01 = b[1]
            val b02 = b[2]
            val b10 = b[3]
            val b11 = b[4]
            val b12 = b[5]
            val b20 = b[6]
            val b21 = b[7]
            val b22 = b[8]

            val a00 = a[0]
            val a01 = a[1]
            val a02 = a[2]
            val a10 = a[3]
            val a11 = a[4]
            val a12 = a[5]
            val a20 = a[6]
            val a21 = a[7]
            val a22 = a[8]

            out[0] = a00 * b00 + a01 * b10 + a02 * b20
            out[1] = a00 * b01 + a01 * b11 + a02 * b21
            out[2] = a00 * b02 + a01 * b12 + a02 * b22

            out[3] = a10 * b00 + a11 * b10 + a12 * b20
            out[4] = a10 * b01 + a11 * b11 + a12 * b21
            out[5] = a10 * b02 + a11 * b12 + a12 * b22

            out[6] = a20 * b00 + a21 * b10 + a22 * b20
            out[7] = a20 * b01 + a21 * b11 + a22 * b21
            out[8] = a20 * b02 + a21 * b12 + a22 * b22
        }
    }
}
