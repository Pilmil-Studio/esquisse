package fr.pilmil.esquisse.atelier

/**
 * Modèle pur de la liste de calques. Le moteur numérote du bas (index 0) vers le haut ;
 * l'interface affiche le calque du haut en premier.
 */
object LayerListModel {
    /** Indice d'affichage (0 = haut de la liste) -> indice moteur. */
    fun engineIndex(size: Int, displayIndex: Int): Int = size - 1 - displayIndex

    /** Indice moteur à passer à `es_layer_move` quand l'élément affiché en [from] est déposé en [to]. */
    @Suppress("UnusedParameter")
    fun moveTarget(size: Int, from: Int, to: Int): Int =
        engineIndex(size, to.coerceIn(0, size - 1))

    /** Liste d'affichage après le déplacement (mise à jour optimiste avant la réponse du moteur). */
    fun <T> reordered(display: List<T>, from: Int, to: Int): List<T> {
        if (from !in display.indices) return display
        val target = to.coerceIn(0, display.size - 1)
        val out = display.toMutableList()
        out.add(target, out.removeAt(from))
        return out
    }

    /** Position d'insertion (moteur) d'un nouveau calque juste au-dessus du calque d'indice moteur [activeEngineIndex]. */
    fun insertAbove(activeEngineIndex: Int, size: Int): Int = (activeEngineIndex + 1).coerceIn(0, size)

    /** Calque actif à retenir après suppression de l'indice moteur [removedEngineIndex] (liste d'origine de taille [size]). */
    fun neighborAfterRemove(removedEngineIndex: Int, size: Int): Int =
        (removedEngineIndex - 1).coerceAtLeast(0).coerceAtMost(size - 2).coerceAtLeast(0)
}
