package fr.pilmil.esquisse.atelier

import fr.pilmil.esquisse.engine.LinkableLayer
import fr.pilmil.esquisse.library.FeuilletEntry

/** Logique pure pour le transfert annulable d'un calque depuis une autre variante. */
object VariantLayerTransfer {
    const val MAX_LAYER_NAME_LEN = 60

    /** Exclut le feuillet ouvert : on ne transfère que depuis une autre branche/variante. */
    fun transferableSources(entries: List<FeuilletEntry>, currentSheetId: String): List<FeuilletEntry> =
        entries.filter { it.meta.id != currentSheetId }

    /** Construit un nom clair et borné sans couper une paire de substitution UTF-16. */
    fun formatTransferredLayerName(
        layer: LinkableLayer,
        sourceLabel: String,
        defaultLayerName: String = "Layer ${layer.rank}",
    ): String {
        val base = layer.name.trim().ifEmpty { defaultLayerName }
        val branch = sourceLabel.trim()
        val combined = if (branch.isEmpty()) base else "$base ($branch)"
        return truncateCodeUnitsSafely(combined, MAX_LAYER_NAME_LEN)
    }

    /** Coupe à [maxUtf16] unités UTF-16 au plus sans laisser un demi-caractère (high surrogate isolé). */
    internal fun truncateCodeUnitsSafely(text: String, maxUtf16: Int): String {
        if (maxUtf16 <= 0) return ""
        if (text.length <= maxUtf16) return text
        val end = if (Character.isHighSurrogate(text[maxUtf16 - 1])) maxUtf16 - 1 else maxUtf16
        return text.substring(0, end)
    }

    /** Vrai si le calque source est valide pour un transfert vers un autre feuillet. */
    fun isValidSourceLayer(layer: LinkableLayer): Boolean = layer.id > 0 && layer.rank > 0
}
