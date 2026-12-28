package fr.pilmil.esquisse.ui

import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Checkbox
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.key
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.unit.dp
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.export.VariantBoardPdf
import fr.pilmil.esquisse.library.FeuilletEntry
import fr.pilmil.esquisse.library.ThumbnailService
import fr.pilmil.esquisse.library.VariantBoard
import fr.pilmil.esquisse.library.VariantBoardItem
import java.io.File
import java.util.UUID
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

@Composable
internal fun VariantBoardDialog(
    root: FeuilletEntry,
    sheets: List<FeuilletEntry>,
    onExport: (File) -> Unit,
    onClose: () -> Unit,
) {
    val context = LocalContext.current
    val scope = rememberCoroutineScope()
    val board = remember(root.dir) { VariantBoard(root) }
    val byId = remember(sheets) { sheets.associateBy { it.meta.id } }
    var items by remember(board) { mutableStateOf<List<VariantBoardItem>>(emptyList()) }
    var ready by remember(board) { mutableStateOf(false) }
    var busy by remember(board) { mutableStateOf(false) }
    var failed by remember(board) { mutableStateOf(false) }
    LaunchedEffect(board) {
        try {
            items = withContext(Dispatchers.IO) { board.read() }.filter { it.id in byId }
            ready = true
        } catch (_: java.io.IOException) {
            failed = true
        } catch (_: org.json.JSONException) {
            failed = true
        }
    }
    fun finish(export: Boolean) {
        busy = true
        failed = false
        val snapshot = items
        scope.launch {
            try {
                val pdf = withContext(Dispatchers.IO) {
                    board.save(snapshot)
                    if (!export) return@withContext null
                    val rows = snapshot.map { byId.getValue(it.id) to it }
                    rows.forEach { (sheet, _) ->
                        check(sheet.hasThumb || ThumbnailService.generateThumbnailHeadless(sheet))
                    }
                    val dir = File(context.cacheDir, "exports/${UUID.randomUUID()}").apply { mkdirs() }
                    File(dir, "variantes.pdf").also { VariantBoardPdf.write(it, rows) }
                }
                pdf?.let(onExport)
                onClose()
            } catch (cancelled: CancellationException) {
                throw cancelled
            } catch (_: Exception) {
                failed = true
            } finally {
                busy = false
            }
        }
    }

    AlertDialog(
        onDismissRequest = { if (!busy) onClose() },
        title = { Text(stringResource(R.string.variant_board)) },
        shape = RoundedCornerShape(4.dp),
        tonalElevation = 0.dp,
        text = {
            Column(Modifier.verticalScroll(rememberScrollState())) {
                if (failed) Text(stringResource(R.string.msg_save_failed))
                if (busy) Text(stringResource(R.string.busy_export))
                val selected = items.map { it.id }
                val ordered = selected.mapNotNull(byId::get) + sheets.filter { it.meta.id !in selected }
                ordered.forEach { sheet ->
                    val id = sheet.meta.id
                    val label = sheet.meta.branchName ?: sheet.meta.title
                    val index = selected.indexOf(id)
                    key(id) {
                        HorizontalDivider(thickness = 1.dp)
                        Row(verticalAlignment = Alignment.CenterVertically) {
                            Checkbox(index >= 0, enabled = ready && !busy, onCheckedChange = { checked ->
                                items = if (checked) items + VariantBoardItem(id) else items.filterNot { it.id == id }
                            })
                            Text(label)
                        }
                        if (index >= 0) {
                            OutlinedTextField(
                                value = items[index].note,
                                onValueChange = { note ->
                                    items = items.map { if (it.id == id) it.copy(note = note.take(280)) else it }
                                },
                                label = { Text(stringResource(R.string.variant_board_note)) },
                                enabled = !busy,
                                shape = RoundedCornerShape(4.dp),
                                modifier = Modifier.fillMaxWidth(),
                            )
                            Row {
                                TextButton(enabled = !busy && index > 0, onClick = {
                                    items = items.toMutableList().apply { add(index - 1, removeAt(index)) }
                                }) { Text(stringResource(R.string.sheet_move_up, label)) }
                                TextButton(enabled = !busy && index < items.lastIndex, onClick = {
                                    items = items.toMutableList().apply { add(index + 1, removeAt(index)) }
                                }) { Text(stringResource(R.string.sheet_move_down, label)) }
                            }
                        }
                    }
                }
            }
        },
        confirmButton = {
            TextButton(enabled = ready && !busy && items.isNotEmpty(), onClick = { finish(true) }) {
                Text(stringResource(R.string.files_export))
            }
        },
        dismissButton = {
            Row {
                TextButton(enabled = !busy, onClick = onClose) { Text(stringResource(R.string.action_cancel)) }
                TextButton(enabled = ready && !busy, onClick = { finish(false) }) {
                    Text(stringResource(R.string.action_save))
                }
            }
        },
    )
}
