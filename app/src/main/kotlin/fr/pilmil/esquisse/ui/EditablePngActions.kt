package fr.pilmil.esquisse.ui

import android.net.Uri
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.unit.dp
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.library.FeuilletEntry
import kotlinx.coroutines.launch

internal class EditablePngActions(val open: () -> Unit, val export: (FeuilletEntry) -> Unit)

@Composable
internal fun editablePngActions(
    activeCarnetId: String,
    onImportEditablePng: suspend (String, Uri) -> Boolean,
    onExportEditablePng: suspend (FeuilletEntry, Uri) -> Boolean,
    onProgress: (String?) -> Unit,
    onResult: (Pair<String, String>) -> Unit,
): EditablePngActions {
    val context = LocalContext.current
    val scope = rememberCoroutineScope()
    var editableExport by remember { mutableStateOf<FeuilletEntry?>(null) }
    var editableConfirm by remember { mutableStateOf(false) }
    val saveEditable = rememberLauncherForActivityResult(ActivityResultContracts.CreateDocument("image/png")) { uri ->
        val sheet = editableExport
        editableExport = null
        if (uri != null && sheet != null) scope.launch {
            onProgress(context.getString(R.string.editable_png))
            val ok = onExportEditablePng(sheet, uri)
            onProgress(null)
            onResult(context.getString(R.string.editable_png) to
                context.getString(if (ok) R.string.editable_png_exported else R.string.editable_png_export_error))
        }
    }
    val openEditable = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        if (uri != null) scope.launch {
            onProgress(context.getString(R.string.editable_png))
            val ok = onImportEditablePng(activeCarnetId, uri)
            onProgress(null)
            onResult(context.getString(R.string.editable_png) to
                context.getString(if (ok) R.string.editable_png_imported else R.string.editable_png_import_error))
        }
    }
    if (editableConfirm) {
        AlertDialog(
            onDismissRequest = { editableConfirm = false },
            title = { Text(stringResource(R.string.editable_png)) },
            text = { Text(stringResource(R.string.editable_png_notice)) },
            confirmButton = {
                TextButton(onClick = {
                    editableConfirm = false
                    saveEditable.launch("${editableExport?.meta?.title ?: "Esquisse"}.png")
                }) { Text(stringResource(R.string.editable_png_save)) }
            },
            dismissButton = {
                TextButton(onClick = { editableConfirm = false }) { Text(stringResource(R.string.action_cancel)) }
            },
            shape = RoundedCornerShape(4.dp),
            tonalElevation = 0.dp,
        )
    }

    return EditablePngActions(
        open = { openEditable.launch(arrayOf("image/png")) },
        export = { sheet ->
            editableExport = sheet
            editableConfirm = true
        },
    )
}
