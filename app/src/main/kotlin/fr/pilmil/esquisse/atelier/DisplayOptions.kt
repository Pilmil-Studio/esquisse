package fr.pilmil.esquisse.atelier

import fr.pilmil.esquisse.engine.EsquisseConstants

/** Options d'affichage et de guides de la toile ; rien ici ne modifie le document. */
data class DisplayOptions(
    val symmetryMode: Int = EsquisseConstants.SYM_NONE,
    val radialCount: Int = 6,
    /** Centre de symétrie en pixels de toile ; null = centre de la toile. */
    val centerX: Float? = null,
    val centerY: Float? = null,
    val gridType: Int = EsquisseConstants.GRID_NONE,
    val gridSpacing: Float = DEFAULT_GRID_SPACING,
    val grayscale: Boolean = false,
    /** Miroir horizontal de la vue (transformation de vue seulement). */
    val mirror: Boolean = false,
) {
    fun resolvedCenter(canvasW: Int, canvasH: Int): Pair<Float, Float> =
        (centerX ?: (canvasW / 2f)) to (centerY ?: (canvasH / 2f))

    fun withRadialCount(n: Int): DisplayOptions = copy(radialCount = n.coerceIn(MIN_RADIAL, MAX_RADIAL))

    fun withGridSpacing(px: Float): DisplayOptions = copy(gridSpacing = px.coerceIn(MIN_GRID_SPACING, MAX_GRID_SPACING))

    fun withCenter(x: Float, y: Float, canvasW: Int, canvasH: Int): DisplayOptions =
        copy(centerX = x.coerceIn(0f, canvasW.toFloat()), centerY = y.coerceIn(0f, canvasH.toFloat()))

    fun toggleMirror(): DisplayOptions = copy(mirror = !mirror)
    fun toggleGrayscale(): DisplayOptions = copy(grayscale = !grayscale)

    val hasSymmetry: Boolean get() = symmetryMode != EsquisseConstants.SYM_NONE

    /** Sérialisation pour rememberSaveable. */
    fun toList(): List<Any?> = listOf(symmetryMode, radialCount, centerX, centerY, gridType, gridSpacing, grayscale, mirror)

    companion object {
        const val DEFAULT_GRID_SPACING = 64f
        const val MIN_GRID_SPACING = 16f
        const val MAX_GRID_SPACING = 256f
        const val MIN_RADIAL = 2
        const val MAX_RADIAL = 16
        const val GRID_COLOR_ARGB: Int = 0x33000000
        const val PAPER_GRAIN = 0.03f

        fun fromList(l: List<Any?>): DisplayOptions = DisplayOptions(
            symmetryMode = l[0] as Int,
            radialCount = l[1] as Int,
            centerX = l[2] as Float?,
            centerY = l[3] as Float?,
            gridType = l[4] as Int,
            gridSpacing = l[5] as Float,
            grayscale = l[6] as Boolean,
            mirror = l[7] as Boolean,
        )
    }
}

/** Échantillonnage des étapes de la frise d'historique. */
object HistoryTimeline {
    /** [n] étapes réparties de 1 à [count] (extrémités comprises), sans doublon. */
    fun sampleSteps(count: Int, n: Int): List<Int> {
        if (count <= 0 || n <= 0) return emptyList()
        if (count <= n) return (1..count).toList()
        return (0 until n).map { 1 + Math.round(it * (count - 1).toFloat() / (n - 1)) }.distinct()
    }
}
