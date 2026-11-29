package fr.pilmil.esquisse.input

/** Position de la loupe de la pipette (coin haut-gauche, en pixels d'écran). */
data class LoupePlacement(val left: Float, val top: Float, val above: Boolean)

/** Calcul pur de la position de la loupe : décalée au-dessus du doigt, toujours dans l'écran. */
object LoupeGeometry {
    fun place(
        fingerX: Float,
        fingerY: Float,
        screenW: Float,
        screenH: Float,
        sizePx: Float,
        offsetPx: Float,
        marginPx: Float = 8f,
    ): LoupePlacement {
        val maxLeft = (screenW - sizePx - marginPx).coerceAtLeast(marginPx)
        val left = (fingerX - sizePx / 2f).coerceIn(marginPx, maxLeft)
        var top = fingerY - offsetPx - sizePx
        var above = true
        if (top < marginPx) {
            // Pas de place au-dessus : sous le doigt.
            top = fingerY + offsetPx
            above = false
        }
        val maxTop = (screenH - sizePx - marginPx).coerceAtLeast(marginPx)
        return LoupePlacement(left, top.coerceIn(marginPx, maxTop), above)
    }
}
