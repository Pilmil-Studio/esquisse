package fr.pilmil.esquisse.atelier

import fr.pilmil.esquisse.R

/** Compte rendu de `es_doc_merge_peer`. */
data class PeerMergeReport(
    val added: Int = 0,
    val versions: Int = 0,
    val conflicts: Int = 0,
    val removedByPeer: Int = 0,
    val skipped: Int = 0,
) {
    val undoable: Boolean get() = added + versions + conflicts > 0

    /** Ce qui est à dire, dans l'ordre : libellé et nombre ; les zéros sont omis. */
    fun lines(): List<Pair<Int, Int>> = listOf(
        R.string.peer_merge_added_fmt to added,
        R.string.peer_merge_versions_fmt to versions,
        R.string.peer_merge_conflicts_fmt to conflicts,
        R.string.peer_merge_removed_fmt to removedByPeer,
        R.string.peer_merge_skipped_fmt to skipped,
    ).filter { it.second > 0 }

    companion object {
        fun of(counts: IntArray) = PeerMergeReport(counts[0], counts[1], counts[2], counts[3], counts[4])
    }
}
