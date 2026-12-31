package fr.pilmil.esquisse.atelier

import fr.pilmil.esquisse.engine.EsquisseConstants
import fr.pilmil.esquisse.engine.GridSnap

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
    /** Les traits s'alignent sur la grille affichée ; sans effet tant qu'aucune grille n'est choisie. */
    val gridSnap: Boolean = false,
    /** Symétrie organique (0 = copies exactes). */
    val organic: Float = 0f,
    /** Feuille affichée en négatif : document et exports inchangés. */
    val negative: Boolean = false,
) {
    fun resolvedCenter(canvasW: Int, canvasH: Int): Pair<Float, Float> =
        (centerX ?: (canvasW / 2f)) to (centerY ?: (canvasH / 2f))

    fun withRadialCount(n: Int): DisplayOptions = copy(radialCount = n.coerceIn(MIN_RADIAL, MAX_RADIAL))

    fun withGridSpacing(px: Float): DisplayOptions = copy(gridSpacing = px.coerceIn(MIN_GRID_SPACING, MAX_GRID_SPACING))

    fun withCenter(x: Float, y: Float, canvasW: Int, canvasH: Int): DisplayOptions =
        copy(centerX = x.coerceIn(0f, canvasW.toFloat()), centerY = y.coerceIn(0f, canvasH.toFloat()))

    fun toggleMirror(): DisplayOptions = copy(mirror = !mirror)
    fun toggleGrayscale(): DisplayOptions = copy(grayscale = !grayscale)
    fun toggleNegative(): DisplayOptions = copy(negative = !negative)
    fun toggleGridSnap(): DisplayOptions = copy(gridSnap = !gridSnap)

    fun toGridSnap(): GridSnap = GridSnap(gridSnap, gridType, gridSpacing)

    val hasSymmetry: Boolean get() = symmetryMode != EsquisseConstants.SYM_NONE

    /** Sérialisation pour rememberSaveable : un nouveau champ s'ajoute à la fin et reste facultatif dans [fromList]. */
    fun toList(): List<Any?> =
        listOf(symmetryMode, radialCount, centerX, centerY, gridType, gridSpacing, grayscale, mirror, gridSnap, organic, negative)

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
            gridSnap = l.getOrNull(8) as? Boolean ?: false,
            organic = l.getOrNull(9) as? Float ?: 0f,
            negative = l.getOrNull(10) as? Boolean ?: false,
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

/** État des guides de perspective (1, 2 ou 3 points de fuite en coordonnées de toile). */
data class PerspectiveGuideState(
    val vpCount: Int = 0,
    val snap: Boolean = true,
    val vp1X: Float = 0f,
    val vp1Y: Float = 0f,
    val vp2X: Float = 0f,
    val vp2Y: Float = 0f,
    val vp3X: Float = 0f,
    val vp3Y: Float = 0f,
    /** Mode « deux fuyantes » ouvert ; transitoire, jamais enregistré. */
    val tracing: Boolean = false,
) {
    fun toFloatArray(): FloatArray = floatArrayOf(vp1X, vp1Y, vp2X, vp2Y, vp3X, vp3Y)

    fun pointAt(idx: Int): Pair<Float, Float> = when (idx) {
        0 -> vp1X to vp1Y
        1 -> vp2X to vp2Y
        else -> vp3X to vp3Y
    }

    fun withPoint(idx: Int, x: Float, y: Float): PerspectiveGuideState = when (idx) {
        0 -> copy(vp1X = x, vp1Y = y)
        1 -> copy(vp2X = x, vp2Y = y)
        else -> copy(vp3X = x, vp3Y = y)
    }

    fun toJsonFields(): Map<String, Any?> = mapOf(
        "perspVpCount" to vpCount,
        "perspSnap" to snap,
        "perspVp1X" to vp1X.toDouble(),
        "perspVp1Y" to vp1Y.toDouble(),
        "perspVp2X" to vp2X.toDouble(),
        "perspVp2Y" to vp2Y.toDouble(),
        "perspVp3X" to vp3X.toDouble(),
        "perspVp3Y" to vp3Y.toDouble(),
    )

    companion object {
        fun fromJson(map: Map<String, Any?>?): PerspectiveGuideState? {
            if (map == null || !map.containsKey("perspVpCount")) return null
            val vpCount = ((map["perspVpCount"] as? Number)?.toInt() ?: 0).coerceIn(0, 3)
            val snap = map["perspSnap"] as? Boolean ?: true
            fun f(key: String): Float = (map[key] as? Number)?.toFloat() ?: 0f
            return PerspectiveGuideState(
                vpCount = vpCount,
                snap = snap,
                vp1X = f("perspVp1X"),
                vp1Y = f("perspVp1Y"),
                vp2X = f("perspVp2X"),
                vp2Y = f("perspVp2Y"),
                vp3X = f("perspVp3X"),
                vp3Y = f("perspVp3Y"),
            )
        }

        fun defaults(canvasW: Int, canvasH: Int): PerspectiveGuideState {
            val w = canvasW.coerceAtLeast(256).toFloat()
            val h = canvasH.coerceAtLeast(256).toFloat()
            return PerspectiveGuideState(
                vpCount = 0,
                snap = true,
                vp1X = w * 0.25f,
                vp1Y = h * 0.40f,
                vp2X = w * 0.85f,
                vp2Y = h * 0.40f,
                vp3X = w * 0.50f,
                vp3Y = h * 1.15f,
            )
        }
    }
}
