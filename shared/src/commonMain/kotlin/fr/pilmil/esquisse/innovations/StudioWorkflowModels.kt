package fr.pilmil.esquisse.innovations

import kotlin.math.PI
import kotlin.math.atan2
import kotlin.math.hypot

/** Piste 7 : Hit-test secteur directionnel du menu radial aveugle. */
object BlindRadialHitTest {
    fun resolveSector(dx: Float, dy: Float, sectorCount: Int = 8, deadzonePx: Float = 24f): Int {
        if (sectorCount <= 0 || hypot(dx, dy) < deadzonePx) return -1
        var deg = atan2(dy.toDouble(), dx.toDouble()) * (180.0 / PI)
        if (deg < 0.0) deg += 360.0
        val step = 360.0 / sectorCount
        return (((deg + step * 0.5) % 360.0) / step).toInt().coerceIn(0, sectorCount - 1)
    }
}

data class PanelRect(val x: Float, val y: Float, val w: Float, val h: Float)

/** Piste 11 : Générateur de cases BD / manga et calcul de zone de coupe. */
object ComicPanelLayout {
    fun grid(cols: Int, rows: Int, width: Float, height: Float, bleed: Float, gutter: Float, manga: Boolean): List<PanelRect> {
        if (cols <= 0 || rows <= 0 || width <= 0f || height <= 0f) return emptyList()
        val innerW = (width - 2f * (bleed + gutter)).coerceAtLeast(1f)
        val innerH = (height - 2f * (bleed + gutter)).coerceAtLeast(1f)
        val cellW = (innerW - (cols - 1) * gutter) / cols
        val cellH = (innerH - (rows - 1) * gutter) / rows
        val out = ArrayList<PanelRect>(cols * rows)
        for (r in 0 until rows) {
            for (c in 0 until cols) {
                val col = if (manga) (cols - 1 - c) else c
                out += PanelRect(
                    x = bleed + gutter + col * (cellW + gutter),
                    y = bleed + gutter + r * (cellH + gutter),
                    w = cellW,
                    h = cellH,
                )
            }
        }
        return out
    }
}
