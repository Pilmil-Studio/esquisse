package fr.pilmil.esquisse.export

import android.content.Context
import android.net.Uri
import android.provider.DocumentsContract
import fr.pilmil.esquisse.engine.EsquisseConstants
import fr.pilmil.esquisse.engine.EsquisseEngine
import fr.pilmil.esquisse.engine.EsquisseFiles
import fr.pilmil.esquisse.library.FeuilletEntry
import fr.pilmil.esquisse.library.groupHiddenLayerIds
import java.io.File
import java.io.IOException
import java.util.Locale
import java.util.concurrent.CancellationException

enum class BatchExportFormat {
    PDF,
    PNG,
}

data class BatchExportSummary(
    val exportedCount: Int,
    val failedCount: Int,
    val cancelled: Boolean = false,
)

/**
 * Export par lot d'une sélection ordonnée de feuillets en PDF multi-pages ou en PNG séparés.
 */
object BatchExporter {

    private const val DEFAULT_SHEET_NAME = "feuillet"
    private const val MAX_BASE_LENGTH = 48

    /**
     * Génère des noms de fichiers PNG uniques (sans collision) à partir des titres de feuillets.
     */
    fun uniquePngFileNames(titles: List<String>): List<String> {
        val seen = HashMap<String, Int>()
        return titles.map { raw ->
            val base = sanitizeBaseName(raw)
            val key = base.lowercase(Locale.ROOT)
            val count = (seen[key] ?: 0) + 1
            seen[key] = count
            if (count == 1) "$base.png" else "${base}_$count.png"
        }
    }

    /**
     * Déplace un élément de [fromIndex] vers [toIndex] dans la liste d'identifiants.
     */
    fun reorderIds(ids: List<String>, fromIndex: Int, toIndex: Int): List<String> {
        if (fromIndex !in ids.indices || toIndex !in ids.indices || fromIndex == toIndex) return ids
        val mutable = ids.toMutableList()
        val item = mutable.removeAt(fromIndex)
        mutable.add(toIndex, item)
        return mutable
    }

    fun exportPdf(
        context: Context,
        uri: Uri,
        title: String,
        sheets: List<FeuilletEntry>,
        isCancelled: () -> Boolean = { false },
        onProgress: (current: Int, total: Int) -> Unit = { _, _ -> },
    ): BatchExportSummary {
        if (sheets.isEmpty()) return BatchExportSummary(exportedCount = 0, failedCount = 0)
        val inputs = sheets.map { sheet ->
            PdfSheetInput(
                title = sheet.meta.title,
                source = HeadlessSheetBands(sheet),
                physicalPaper = sheet.meta.physicalPaper,
            )
        }.filter { it.source.width > 0 && it.source.height > 0 }
        if (inputs.isEmpty()) {
            return BatchExportSummary(exportedCount = 0, failedCount = sheets.size)
        }
        return try {
            PdfNotebookExporter().exportToUri(
                context = context,
                uri = uri,
                carnetTitle = title,
                sheets = inputs,
                isCancelled = isCancelled,
                onProgress = { progress -> onProgress(progress.currentPage, progress.totalPages) },
            )
            BatchExportSummary(
                exportedCount = inputs.size,
                failedCount = (sheets.size - inputs.size).coerceAtLeast(0),
            )
        } catch (_: CancellationException) {
            BatchExportSummary(exportedCount = 0, failedCount = 0, cancelled = true)
        } catch (_: IOException) {
            BatchExportSummary(exportedCount = 0, failedCount = sheets.size)
        } catch (_: SecurityException) {
            BatchExportSummary(exportedCount = 0, failedCount = sheets.size)
        }
    }

    fun exportPngsToTree(
        context: Context,
        treeUri: Uri,
        sheets: List<FeuilletEntry>,
        isCancelled: () -> Boolean = { false },
        onProgress: (current: Int, total: Int) -> Unit = { _, _ -> },
    ): BatchExportSummary {
        if (sheets.isEmpty()) return BatchExportSummary(exportedCount = 0, failedCount = 0)
        val parentDocId = runCatching { DocumentsContract.getTreeDocumentId(treeUri) }.getOrNull()
            ?: return BatchExportSummary(exportedCount = 0, failedCount = sheets.size)
        val parentUri = DocumentsContract.buildDocumentUriUsingTree(treeUri, parentDocId)
        val fileNames = uniquePngFileNames(sheets.map { it.meta.title })

        var exported = 0
        var failed = 0
        for (index in sheets.indices) {
            if (isCancelled()) {
                return BatchExportSummary(exportedCount = exported, failedCount = failed, cancelled = true)
            }
            onProgress(index + 1, sheets.size)
            val sheet = sheets[index]
            val ok = exportSinglePng(context, parentUri, fileNames[index], sheet)
            if (ok) exported++ else failed++
        }
        return BatchExportSummary(exportedCount = exported, failedCount = failed)
    }

    private fun exportSinglePng(
        context: Context,
        parentUri: Uri,
        fileName: String,
        sheet: FeuilletEntry,
    ): Boolean {
        val size = EsquisseFiles.readDocSize(sheet.dir.absolutePath) ?: return false
        val tmp = File(context.cacheDir, "batch_${System.nanoTime()}.png")
        val engine = EsquisseEngine(HeadlessSheetBands.HEADLESS_BUDGET, size.first, size.second, 1f, headless = true)
        return try {
            if (!engine.isCreated || engine.docOpen(sheet.dir.absolutePath) != EsquisseConstants.ES_OK) {
                return false
            }
            engine.layerSetGroupHidden(sheet.meta.layerFolders.groupHiddenLayerIds())
            val paper = ExportPaper.forPng(sheet.meta, withPaper = true)
            engine.setPresentOptions(paper.paperArgb, paper.grain, false, 0, 0f, 0)
            if (engine.exportPng(tmp.absolutePath, paper.withPaper) != EsquisseConstants.ES_OK || !tmp.isFile) {
                return false
            }
            val destUri = DocumentsContract.createDocument(
                context.contentResolver,
                parentUri,
                "image/png",
                fileName.removeSuffix(".png"),
            ) ?: return false
            val out = context.contentResolver.openOutputStream(destUri) ?: return false
            out.use { stream -> tmp.inputStream().use { input -> input.copyTo(stream) } }
            true
        } catch (_: IOException) {
            false
        } catch (_: SecurityException) {
            false
        } finally {
            engine.docClose()
            engine.destroy()
            tmp.delete()
        }
    }

    private fun sanitizeBaseName(raw: String): String {
        val cleaned = raw.trim()
            .replace(Regex("[^A-Za-z0-9._-]"), "_")
            .replace(Regex("_+"), "_")
            .trim('_', '.')
            .take(MAX_BASE_LENGTH)
        return cleaned.ifEmpty { DEFAULT_SHEET_NAME }
    }
}
