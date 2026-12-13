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

    /** Identifiant que le moteur conserve ou choisit après une suppression réussie. */
    fun activeAfterRemove(layerIds: List<Int>, activeId: Int, removedId: Int): Int {
        if (activeId != removedId) return activeId
        val removedIndex = layerIds.indexOf(removedId)
        if (removedIndex < 0 || layerIds.size <= 1) return activeId
        // Le moteur choisit le même indice après retrait, ou le dernier si le retrait était en haut.
        val neighborIndex = if (removedIndex == layerIds.lastIndex) removedIndex - 1 else removedIndex + 1
        return layerIds[neighborIndex]
    }
}
