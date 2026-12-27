package fr.pilmil.esquisse.atelier

import fr.pilmil.esquisse.engine.EsquisseConstants
import fr.pilmil.esquisse.engine.EsquisseEngine
import fr.pilmil.esquisse.engine.EsquisseFiles
import fr.pilmil.esquisse.export.HeadlessSheetBands
import fr.pilmil.esquisse.library.groupHiddenLayerIds
import java.io.File
import java.io.IOException
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.ensureActive
import kotlinx.coroutines.withContext

internal data class NotebookRecipeResult(val files: List<File>, val missing: List<MissingRecipeZone>)

internal object NotebookRecipeExporter {
    /** Le carnet est fermé dans l'éditeur pendant l'export depuis la galerie. */
    suspend fun export(plan: NotebookExportPlan, directory: File): NotebookRecipeResult = withContext(Dispatchers.IO) {
        if (!directory.mkdirs() && !directory.isDirectory) throw IOException("Dossier d’export indisponible")
        val created = mutableListOf<File>()
        var completed = false
        try {
            for ((sheet, outputs) in plan.outputs.groupBy { it.sheet }) {
                ensureActive()
                val path = sheet.dir.absolutePath
                val size = EsquisseFiles.readDocSize(path) ?: throw IOException("Feuillet illisible")
                val engine = EsquisseEngine(
                    HeadlessSheetBands.HEADLESS_BUDGET, size.first, size.second, 1f, headless = true,
                )
                try {
                    checkCode(engine.docOpen(path))
                    checkCode(engine.layerSetGroupHidden(sheet.meta.layerFolders.groupHiddenLayerIds()))
                    for (output in outputs) {
                        ensureActive()
                        val file = File(directory, output.filename)
                        if (!file.createNewFile()) throw IOException("Fichier d’export déjà présent")
                        created.add(file)
                        val r = output.region
                        checkCode(
                            engine.exportPngRegionScaled(
                                file.absolutePath, r.left, r.top, r.right, r.bottom, output.zone.width, output.zone.height,
                            ),
                        )
                    }
                    checkCode(engine.docClose())
                } finally {
                    engine.destroy()
                }
            }
            ensureActive()
            completed = true
            NotebookRecipeResult(created.toList(), plan.missing)
        } finally {
            if (!completed) created.forEach { it.delete() }
        }
    }

    private fun checkCode(code: Int) {
        if (code != EsquisseConstants.ES_OK) throw IOException("Export du feuillet impossible ($code)")
    }
}
