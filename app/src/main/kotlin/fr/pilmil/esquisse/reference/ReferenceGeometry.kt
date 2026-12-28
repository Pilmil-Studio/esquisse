package fr.pilmil.esquisse.reference

import kotlin.math.max
import kotlin.math.min
import kotlin.math.roundToInt

/** Rectangle en pixels d'écran. */
data class ScreenRect(val left: Float, val top: Float, val width: Float, val height: Float) {
    val right: Float get() = left + width
    val bottom: Float get() = top + height
    fun contains(x: Float, y: Float): Boolean = x >= left && x < right && y >= top && y < bottom
}

/** Calculs purs de la fenêtre de référence (testés en JUnit). */
object ReferenceGeometry {

    /** Largeur de la fenêtre bornée à [ReferenceState.MIN_WIDTH_FRAC, MAX_WIDTH_FRAC] de l'écran. */
    fun clampWidth(widthPx: Float, screenW: Float): Float =
        widthPx.coerceIn(ReferenceState.MIN_WIDTH_FRAC * screenW, ReferenceState.MAX_WIDTH_FRAC * screenW)

    /** Hauteur de l'image dans une fenêtre de largeur [widthPx] (proportions de l'image). */
    fun imageHeight(widthPx: Float, imgW: Int, imgH: Int): Float =
        if (imgW <= 0 || imgH <= 0) widthPx else widthPx * imgH / imgW

    /**
     * Position par défaut : coin haut opposé à la main dominante (la main qui dessine ne la cache pas), sous la barre
     * d'outils.
     */
    fun defaultState(rightHanded: Boolean, screenW: Float, screenH: Float, marginPx: Float, topPx: Float): ReferenceState {
        val w = ReferenceState.DEFAULT_WIDTH_FRAC * screenW
        val x = if (rightHanded) marginPx else screenW - marginPx - w
        return ReferenceState(
            xFrac = if (screenW > 0f) x / screenW else 0f,
            yFrac = if (screenH > 0f) topPx / screenH else 0f,
            widthFrac = ReferenceState.DEFAULT_WIDTH_FRAC,
        )
    }

    /**
     * Place la fenêtre [w] × [h] en ([x], [y]) dans l'écran : toujours entièrement visible (marge [marginPx]), et
     * aimantée au bord le plus proche s'il est à moins de [snapPx].
     */
    fun snap(
        x: Float,
        y: Float,
        w: Float,
        h: Float,
        screenW: Float,
        screenH: Float,
        marginPx: Float,
        snapPx: Float,
    ): Pair<Float, Float> {
        val minX = marginPx
        val maxX = max(minX, screenW - marginPx - w)
        val minY = marginPx
        val maxY = max(minY, screenH - marginPx - h)
        var nx = x.coerceIn(minX, maxX)
        var ny = y.coerceIn(minY, maxY)
        if (nx - minX <= snapPx) nx = minX else if (maxX - nx <= snapPx) nx = maxX
        if (ny - minY <= snapPx) ny = minY else if (maxY - ny <= snapPx) ny = maxY
        return nx to ny
    }

    /** Échelle de base : l'image entière tient dans la fenêtre (zoom 1). */
    private fun baseScale(winW: Float, winH: Float, imgW: Int, imgH: Int): Float =
        min(winW / imgW, winH / imgH)

    /** Pan borné pour que la vue reste dans l'image : |pan| <= (1 − 1/zoom) / 2. */
    fun clampPan(pan: Float, zoom: Float): Float {
        val limit = (1f - 1f / zoom.coerceAtLeast(1f)) / 2f
        return pan.coerceIn(-limit, limit)
    }

    /**
     * Pixel de l'image sous le point ([px], [py]) de la zone d'image (origine en haut à gauche de la zone), ou null
     * hors de l'image. Sert à la pipette et au dessin de l'image.
     */
    fun imagePixelAt(
        px: Float,
        py: Float,
        winW: Float,
        winH: Float,
        imgW: Int,
        imgH: Int,
        zoom: Float,
        panX: Float,
        panY: Float,
    ): Pair<Int, Int>? {
        if (imgW <= 0 || imgH <= 0 || winW <= 0f || winH <= 0f) return null
        val s = baseScale(winW, winH, imgW, imgH) * zoom
        val cx = imgW * (0.5f + panX)
        val cy = imgH * (0.5f + panY)
        val ix = cx + (px - winW / 2f) / s
        val iy = cy + (py - winH / 2f) / s
        if (ix < 0f || iy < 0f || ix >= imgW || iy >= imgH) return null
        return ix.toInt().coerceIn(0, imgW - 1) to iy.toInt().coerceIn(0, imgH - 1)
    }

    /** Rectangle (dans la zone d'image) où dessiner l'image entière, pour un zoom et un pan donnés. */
    fun imageDestRect(winW: Float, winH: Float, imgW: Int, imgH: Int, zoom: Float, panX: Float, panY: Float): ScreenRect {
        val s = baseScale(winW, winH, imgW, imgH) * zoom
        val w = imgW * s
        val h = imgH * s
        val left = winW / 2f - imgW * (0.5f + panX) * s
        val top = winH / 2f - imgH * (0.5f + panY) * s
        return ScreenRect(left, top, w, h)
    }

    /**
     * Geste à deux doigts dans l'image : zoom de [zoomChange] autour de [centroidX], [centroidY] (zone d'image) puis
     * déplacement de [panDx], [panDy] pixels d'écran. Le point de l'image sous le centroïde reste sous les doigts.
     * Renvoie (zoom, panX, panY), bornés.
     */
    fun transform(
        zoom: Float,
        panX: Float,
        panY: Float,
        centroidX: Float,
        centroidY: Float,
        panDx: Float,
        panDy: Float,
        zoomChange: Float,
        winW: Float,
        winH: Float,
        imgW: Int,
        imgH: Int,
    ): Triple<Float, Float, Float> {
        if (imgW <= 0 || imgH <= 0 || winW <= 0f || winH <= 0f) return Triple(zoom, panX, panY)
        val base = baseScale(winW, winH, imgW, imgH)
        val z1 = (zoom * zoomChange).coerceIn(1f, ReferenceState.MAX_ZOOM)
        // Point de l'image (en fractions) sous le centroïde avant le geste.
        val fx = 0.5f + panX + (centroidX - winW / 2f) / (base * zoom * imgW)
        val fy = 0.5f + panY + (centroidY - winH / 2f) / (base * zoom * imgH)
        // Après : ce point reste sous le centroïde déplacé de (panDx, panDy).
        val nx = fx - 0.5f - (centroidX + panDx - winW / 2f) / (base * z1 * imgW)
        val ny = fy - 0.5f - (centroidY + panDy - winH / 2f) / (base * z1 * imgH)
        return Triple(z1, clampPan(nx, z1), clampPan(ny, z1))
    }

    /** Paliers de résolution pour éviter un décodage à chaque redimensionnement. */
    fun previewSide(windowWidthPx: Float, zoom: Float): Int {
        val target = windowWidthPx * zoom
        return when {
            target <= 256f -> 256
            target <= 512f -> 512
            target <= 1024f -> 1024
            else -> 2048
        }
    }

    /** Taille de décodage : puissance de 2 telle que le plus grand côté ne dépasse pas [maxSide]. */
    fun sampleSizeFor(width: Int, height: Int, maxSide: Int): Int {
        var sample = 1
        while (max(width, height) / sample > maxSide) sample *= 2
        return sample
    }

    /** Arrondi d'une position en pixels (sécurité contre NaN). */
    fun px(v: Float): Int = if (v.isFinite()) v.roundToInt() else 0
}
