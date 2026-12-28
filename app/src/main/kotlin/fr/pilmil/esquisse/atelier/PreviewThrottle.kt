package fr.pilmil.esquisse.atelier

/**
 * Débit d'un aperçu : au plus un calcul en file sur le moteur, et pas plus d'un départ toutes les [minIntervalMs].
 * Les demandes arrivées entre-temps se fondent en une seule. Tout est appelé sur le même thread.
 */
internal class PreviewThrottle(
    private val minIntervalMs: Long,
    private val now: () -> Long,
    private val schedule: (delayMs: Long, action: () -> Unit) -> Unit,
    private val run: (done: () -> Unit) -> Unit,
) {
    private var lastStart = Long.MIN_VALUE / 2
    private var pending = false
    private var waiting = false
    private var busy = false
    private var generation = 0
    private var closed = false

    fun request() {
        if (closed) return
        pending = true
        pump()
    }

    /** Fin ou abandon du geste : les retours encore attendus ne comptent plus. */
    fun reset() {
        generation++
        pending = false
        waiting = false
        busy = false
    }

    /** L'outil se ferme : plus aucun départ, même demandé par un glissement encore en cours. */
    fun close() {
        closed = true
        reset()
    }

    private fun pump() {
        if (!pending || busy || waiting) return
        val wait = lastStart + minIntervalMs - now()
        val mine = generation
        if (wait > 0) {
            waiting = true
            schedule(wait) {
                if (mine == generation) {
                    waiting = false
                    pump()
                }
            }
            return
        }
        pending = false
        busy = true
        lastStart = now()
        run {
            if (mine == generation) {
                busy = false
                pump()
            }
        }
    }
}
