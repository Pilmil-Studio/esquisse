package fr.pilmil.esquisse.input

/** Rectangle (px de la vue) retiré au geste retour d'Android. */
internal data class EdgeRect(val left: Int, val top: Int, val right: Int, val bottom: Int)

/**
 * Bandes latérales des bords qui portent un glisser actif. Android ne retient que 200 dp de haut par bord : la
 * bande est centrée, pour que sa place soit prévisible. Le bord bas (retour à l'accueil) ne s'exclut pas.
 */
internal fun edgeExclusionRects(width: Int, height: Int, dpToPx: Float, left: Boolean, right: Boolean): List<EdgeRect> {
    if (width <= 0 || height <= 0) return emptyList()
    val band = (EdgeSwipeDetector.BAND_DP * dpToPx).toInt().coerceAtMost(width)
    val span = (SYSTEM_EXCLUSION_LIMIT_DP * dpToPx).toInt().coerceAtMost(height)
    val top = (height - span) / 2
    return listOfNotNull(
        if (left) EdgeRect(0, top, band, top + span) else null,
        if (right) EdgeRect(width - band, top, width, top + span) else null,
    )
}

private const val SYSTEM_EXCLUSION_LIMIT_DP = 200f
