package fr.pilmil.esquisse.atelier

/**
 * Message à montrer en arrivant sur le feuillet suivant (ex. « Variante créée ») : l'écran qui le demande se ferme au
 * même moment, son propre bandeau disparaîtrait avec lui. Le prochain écran le lit une fois ([take]).
 */
object ArrivalMessages {
    @Volatile
    private var pending: String? = null

    fun post(text: String) {
        pending = text
    }

    fun take(): String? {
        val t = pending
        pending = null
        return t
    }
}
