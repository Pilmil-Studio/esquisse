package fr.pilmil.esquisse.ui

import android.content.Context
import android.net.Uri
import android.provider.OpenableColumns
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.widthIn
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.res.pluralStringResource
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.LiveRegionMode
import androidx.compose.ui.semantics.liveRegion
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.export.PdfImportError
import fr.pilmil.esquisse.export.PdfImportResult
import fr.pilmil.esquisse.library.PdfCarnetImport

/** Tranche de PDF à importer ; [carnetId] vaut null pour créer un carnet nommé [title]. */
data class PdfImportRequest(val uri: Uri, val title: String, val carnetId: String? = null, val firstPage: Int = 0)

/** Import d'une tranche : [isCancelled] est relu entre deux pages, [onProgress] arrive d'un thread de travail. */
typealias PdfImporter = suspend (
    request: PdfImportRequest,
    isCancelled: () -> Boolean,
    onProgress: (done: Int, total: Int) -> Unit,
) -> PdfCarnetImport

/** Où en est l'import affiché par la galerie. */
internal sealed interface PdfImportState {
    data class Running(val request: PdfImportRequest, val done: Int = 0, val total: Int = 0) : PdfImportState
    data class Finished(val request: PdfImportRequest, val outcome: PdfCarnetImport) : PdfImportState {
        /** Tranche suivante d'un long document, dans le même carnet ; null quand tout est importé. */
        val next: PdfImportRequest?
            get() = outcome.nextPage?.takeIf { it > 0 }?.let { request.copy(carnetId = outcome.carnetId, firstPage = it) }
    }
}

internal fun pdfErrorMessage(error: PdfImportError): Int = when (error) {
    PdfImportError.UNREADABLE_DOCUMENT -> R.string.pdf_import_unreadable
    PdfImportError.PROTECTED_DOCUMENT -> R.string.pdf_import_protected
    PdfImportError.NO_PAGE -> R.string.pdf_import_no_page
    PdfImportError.PAGE_FAILED -> R.string.pdf_import_page_failed
    PdfImportError.OUT_OF_MEMORY -> R.string.pdf_import_memory
}

internal fun pdfTitle(context: Context, uri: Uri): String {
    val name = runCatching {
        context.contentResolver.query(uri, arrayOf(OpenableColumns.DISPLAY_NAME), null, null, null)
            ?.use { if (it.moveToFirst()) it.getString(0) else null }
    }.getOrNull()
    return name?.substringBeforeLast('.')?.trim()?.take(MAX_TITLE)?.ifEmpty { null } ?: context.getString(R.string.pdf_import_default_title)
}

private const val MAX_TITLE = 60

@Composable
internal fun PdfImportDialog(
    state: PdfImportState,
    onCancel: () -> Unit,
    onContinue: (PdfImportRequest) -> Unit,
    onClose: () -> Unit,
) {
    when (state) {
        is PdfImportState.Running -> AlertDialog(
            // Toucher à côté ne doit ni fermer ni annuler en silence : seul le bouton annule.
            onDismissRequest = {},
            containerColor = EsquisseColors.StationeryBg,
            title = { Text(stringResource(R.string.pdf_import_title), color = EsquisseColors.StationeryInk) },
            text = {
                Column(verticalArrangement = Arrangement.spacedBy(12.dp), modifier = Modifier.widthIn(max = 420.dp)) {
                    Text(state.request.title, color = EsquisseColors.StationeryInk, fontSize = 14.sp)
                    val text = if (state.total > 0) {
                        stringResource(R.string.pdf_import_progress, state.done, state.total)
                    } else {
                        stringResource(R.string.pdf_import_opening)
                    }
                    Text(
                        text,
                        color = EsquisseColors.StationeryMuted,
                        fontSize = 13.sp,
                        modifier = Modifier.semantics { liveRegion = LiveRegionMode.Polite },
                    )
                    if (state.total > 0) {
                        LinearProgressIndicator(
                            progress = { state.done.toFloat() / state.total },
                            color = EsquisseColors.StationeryAccentInk,
                            trackColor = EsquisseColors.StationeryBorder,
                            modifier = Modifier.fillMaxWidth(),
                        )
                    }
                }
            },
            confirmButton = {
                TextButton(onClick = onCancel) {
                    Text(stringResource(R.string.pdf_import_cancel), color = EsquisseColors.StationeryInk)
                }
            },
        )
        is PdfImportState.Finished -> {
            val next = state.next
            AlertDialog(
                onDismissRequest = onClose,
                containerColor = EsquisseColors.StationeryBg,
                title = { Text(stringResource(R.string.pdf_import_title), color = EsquisseColors.StationeryInk) },
                text = { Text(pdfOutcomeText(state), color = EsquisseColors.StationeryInk, fontSize = 14.sp) },
                confirmButton = {
                    if (next != null) {
                        TextButton(onClick = { onContinue(next) }) {
                            Text(
                                stringResource(R.string.pdf_import_continue, next.firstPage + 1),
                                color = EsquisseColors.StationeryAccentInk,
                            )
                        }
                    } else {
                        TextButton(onClick = onClose) { Text(stringResource(R.string.action_close), color = EsquisseColors.StationeryInk) }
                    }
                },
                dismissButton = if (next == null) {
                    null
                } else {
                    { TextButton(onClick = onClose) { Text(stringResource(R.string.pdf_import_stop_here), color = EsquisseColors.StationeryMuted) } }
                },
            )
        }
    }
}

@Composable
private fun pdfOutcomeText(state: PdfImportState.Finished): String = when (val result = state.outcome.result) {
    is PdfImportResult.Success -> {
        val added = pluralStringResource(R.plurals.pdf_import_done, result.importedPages, result.importedPages)
        if (state.next == null) added else added + " " + stringResource(R.string.pdf_import_more)
    }
    is PdfImportResult.Cancelled -> stringResource(R.string.pdf_import_cancelled)
    is PdfImportResult.Failed -> {
        val page = result.pageIndex
        val reason = stringResource(pdfErrorMessage(result.error))
        if (page == null) reason else stringResource(R.string.pdf_import_at_page, page + 1) + " " + reason
    }
}
