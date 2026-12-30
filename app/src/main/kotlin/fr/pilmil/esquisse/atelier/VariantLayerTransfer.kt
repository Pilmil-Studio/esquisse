package fr.pilmil.esquisse.atelier

import fr.pilmil.esquisse.engine.LinkableLayer
import fr.pilmil.esquisse.library.FeuilletEntry

/** Logique pure pour le transfert annulable d'un calque depuis une autre variante. */
object VariantLayerTransfer {
    const val MAX_LAYER_NAME_LEN = 60

    /** Exclut le feuillet ouvert : on ne transfère que depuis une autre branche/variante. */
    fun transferableSources(entries: List<FeuilletEntry>, currentSheetId: String): List<FeuilletEntry> =
        entries.filter { it.meta.id != currentSheetId }

    /** Construit un nom clair et borné pour le calque transféré. */
    fun formatTransferredLayerName(layer: LinkableLayer, sourceLabel: String): String {
        val base = layer.name.trim().ifEmpty { "Calque ${layer.rank}" }
        val branch = sourceLabel.trim()
        val combined = if (branch.isEmpty()) base else "$base ($branch)"
        return combined.take(MAX_LAYER_NAME_LEN)
    }

    /** Vrai si le calque source est valide pour un transfert vers un autre feuillet. */
    fun isValidSourceLayer(layer: LinkableLayer): Boolean = layer.id > 0 && layer.rank > 0
}
