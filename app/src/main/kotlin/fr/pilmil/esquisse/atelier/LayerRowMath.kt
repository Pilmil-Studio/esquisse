package fr.pilmil.esquisse.atelier

import fr.pilmil.esquisse.library.LayerFolder
import kotlin.math.roundToInt

/** État de l'icône œil d'une ligne de calque. */
enum class LayerEyeState { VISIBLE, HIDDEN, VISIBLE_FOLDER_HIDDEN }

/** Calculs purs des contrôles directs d'une ligne de calque. */
object LayerRowMath {
    /** Pas des actions d'accessibilité +/- sur l'opacité. */
    const val OPACITY_STEP = 0.05f

    /** Opacité après un glissement horizontal de [dragPx] sur une pilule large de [widthPx] ; arrondie au pour cent. */
    fun opacityFromDrag(startOpacity: Float, dragPx: Float, widthPx: Float): Float {
        if (widthPx <= 0f) return startOpacity.coerceIn(0f, 1f)
        return snap(startOpacity + dragPx / widthPx)
    }

    /** Intervalle minimal entre deux rafraîchissements de l'aperçu pendant un glissement. */
    const val LIVE_THROTTLE_MS = 40L

    /**
     * Vrai si l'aperçu doit être rafraîchi : intervalle écoulé, ou bord atteint (0 % / 100 %), pour que la valeur
     * extrême s'affiche toujours. [lastEmitMs] vaut 0 avant le premier rafraîchissement.
     */
    fun shouldEmitLive(lastEmitMs: Long, nowMs: Long, value: Float): Boolean =
        lastEmitMs == 0L || nowMs - lastEmitMs >= LIVE_THROTTLE_MS || value <= 0f || value >= 1f

    /**
     * Valeur à enregistrer à la fin d'un geste, ou null si elle égale l'opacité de départ : un geste complet crée
     * au plus une étape d'annulation, et aucune s'il n'y a pas de changement.
     */
    fun commitValue(startOpacity: Float, latest: Float): Float? =
        if (percent(latest) == percent(startOpacity)) null else latest

    /** Rang d'affichage où déposer une ligne d'indice [index] après un glissement vertical de [dragPx] (lignes de [rowPx]). */
    fun dropIndex(index: Int, dragPx: Float, rowPx: Float, size: Int): Int {
        if (size <= 0) return 0
        if (rowPx <= 0f) return index.coerceIn(0, size - 1)
        return (index + (dragPx / rowPx).roundToInt()).coerceIn(0, size - 1)
    }

    /** Opacité décalée de [steps] pas de [OPACITY_STEP], bornée à 0..1. */
    fun stepped(opacity: Float, steps: Int): Float = snap(opacity + steps * OPACITY_STEP)

    /** Vrai à 100 % : valeur neutre, sans couleur d'accent. */
    fun isNeutral(opacity: Float): Boolean = percent(opacity) == 100

    fun percent(opacity: Float): Int = (opacity.coerceIn(0f, 1f) * 100f).roundToInt()

    /** Vrai si le calque appartient à au moins un dossier masqué (le moteur masque l'union des dossiers masqués). */
    fun isInHiddenFolder(layerId: Int, folders: List<LayerFolder>): Boolean =
        folders.any { it.hidden && layerId in it.layerIds }

    fun eyeState(layerId: Int, visible: Boolean, folders: List<LayerFolder>): LayerEyeState = when {
        !visible -> LayerEyeState.HIDDEN
        isInHiddenFolder(layerId, folders) -> LayerEyeState.VISIBLE_FOLDER_HIDDEN
        else -> LayerEyeState.VISIBLE
    }

    private fun snap(value: Float): Float = (value.coerceIn(0f, 1f) * 100f).roundToInt() / 100f
}
