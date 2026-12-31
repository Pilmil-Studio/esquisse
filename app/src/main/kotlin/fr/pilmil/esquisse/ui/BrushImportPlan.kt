package fr.pilmil.esquisse.ui

import fr.pilmil.esquisse.prefs.AbrBrushImporter
import fr.pilmil.esquisse.prefs.BrushCandidate
import fr.pilmil.esquisse.prefs.BrushInstaller
import fr.pilmil.esquisse.prefs.BrushPack
import fr.pilmil.esquisse.prefs.BrushTipStore
import fr.pilmil.esquisse.prefs.CustomBrush
import fr.pilmil.esquisse.prefs.CustomBrushStore

/**
 * Tri d'un import : les fichiers d'une seule brosse sont ajoutés tout de suite ([direct]), les paquets `.abr` et
 * `.esqpack` attendent que l'on choisisse parmi [candidates].
 */
internal class BrushImportPlan(val direct: BrushBatchResult, val candidates: List<BrushCandidate>) {

    /** Ajoute les brosses choisies et complète le bilan. */
    fun confirm(chosen: List<BrushCandidate>, tips: BrushTipStore, store: CustomBrushStore): BrushBatchResult {
        val install = BrushInstaller.install(chosen, tips, store)
        return BrushBatchResult(
            added = direct.added + install.added,
            brushes = install.brushes,
            // Écriture impossible : les brosses choisies sont nommées plutôt que passées sous silence.
            rejected = direct.rejected + if (install.saveFailed) chosen.map { it.brush.name } else emptyList(),
            libraryFull = direct.libraryFull || install.libraryFull,
        )
    }

    companion object {
        /** Au-delà, les aperçus pèseraient sur une petite tablette et la bibliothèque n'en garderait aucune de plus. */
        const val MAX_CANDIDATES = 96

        fun of(files: Sequence<BrushFile>, tips: BrushTipStore, store: CustomBrushStore): BrushImportPlan {
            val candidates = ArrayList<BrushCandidate>()
            val added = ArrayList<CustomBrush>()
            val rejected = ArrayList<String>()
            var full = false
            files.forEach { file ->
                val bytes = file.bytes
                val found = when {
                    bytes == null -> null
                    AbrBrushImporter.looksLikeAbr(bytes) ->
                        AbrBrushImporter.candidates(AbrBrushImporter.parse(bytes, file.name.substringBeforeLast('.')))
                    BrushPack.looksLikePack(bytes) -> BrushPack.decode(bytes).orEmpty()
                    else -> null
                }
                if (found == null) {
                    val one = BrushBatchImport.run(sequenceOf(file), tips, store)
                    added += one.added
                    rejected += one.rejected
                    full = full || one.libraryFull
                } else if (found.isEmpty()) {
                    rejected += file.name
                } else {
                    candidates += found.take(MAX_CANDIDATES - candidates.size)
                }
            }
            return BrushImportPlan(BrushBatchResult(added, store.loadAll(), rejected, full), candidates)
        }
    }
}
