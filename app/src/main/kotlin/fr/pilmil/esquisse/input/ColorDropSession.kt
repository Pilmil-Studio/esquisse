package fr.pilmil.esquisse.input

/** Ce dont la session ColorDrop a besoin du moteur ; appelé sur le thread moteur seulement. */
interface ColorDropEngine {
    /** Identifiant de l'étape au sommet de l'historique, 0 si rien à annuler. */
    fun topStep(): Long

    /** Code retour du moteur, [OK] si accepté. Un remplissage accepté n'ajoute pas forcément d'étape. */
    fun fill(): Int

    /** Vrai si une étape a été annulée. */
    fun undo(): Boolean

    companion object {
        const val OK = 0
    }
}

/**
 * Un dépôt et ses réglages de seuil : au plus une étape d'historique, et jamais d'annulation d'une étape
 * qui n'est pas la sienne. Utilisée sur le thread moteur seulement.
 */
class ColorDropSession {
    private var key: Any? = null
    private var topStep = 0L
    private var stepAdded = false

    /**
     * Remplit, en remplaçant l'aperçu précédent si ce n'est pas le [first] du geste.
     * [key] identifie le document et le calque visés. Renvoie null si la session est fermée : rien n'est fait.
     */
    fun fill(engine: ColorDropEngine, key: Any, first: Boolean): Int? {
        if (first) {
            this.key = key
            stepAdded = false
        } else if (!isCurrent(engine, key) || !removeStep(engine)) {
            close()
            return null
        }
        val before = engine.topStep()
        val rc = engine.fill()
        // Le moteur répond OK sans forcément ajouter d'étape (interstice, hors sélection) : le sommet le dit.
        topStep = engine.topStep()
        stepAdded = topStep != before
        return rc
    }

    /** Retire l'aperçu s'il est toujours au sommet de l'historique, puis ferme. */
    fun cancel(engine: ColorDropEngine, key: Any) {
        if (isCurrent(engine, key)) removeStep(engine)
        close()
    }

    fun close() {
        key = null
        stepAdded = false
    }

    private fun isCurrent(engine: ColorDropEngine, key: Any): Boolean =
        this.key == key && engine.topStep() == topStep

    private fun removeStep(engine: ColorDropEngine): Boolean {
        if (!stepAdded) return true
        stepAdded = false
        return engine.undo()
    }
}

/**
 * Au plus une demande en cours d'exécution ; pendant ce temps seule la dernière est gardée, pour que les aperçus
 * ne s'empilent pas. Utilisée sur le thread UI seulement.
 */
class LatestOnly<T>(private val run: (item: T, done: () -> Unit) -> Unit) {
    private var generation = 0
    private var busy = false
    private var pending: T? = null

    /** [immediate] : passe devant et abandonne la demande en attente (début d'un geste). */
    fun submit(item: T, immediate: Boolean = false) {
        if (busy && !immediate) {
            pending = item
            return
        }
        pending = null
        start(item)
    }

    /** Lance sans attendre la demande en attente, avant une fermeture. */
    fun flush() {
        pending?.let {
            pending = null
            start(it)
        }
    }

    fun clear() {
        pending = null
    }

    private fun start(item: T) {
        busy = true
        val mine = ++generation
        run(item) {
            if (mine == generation) {
                busy = false
                flush()
            }
        }
    }
}
