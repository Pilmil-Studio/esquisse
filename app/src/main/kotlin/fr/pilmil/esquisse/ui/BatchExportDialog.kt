package fr.pilmil.esquisse.ui

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.itemsIndexed
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.KeyboardArrowDown
import androidx.compose.material.icons.filled.KeyboardArrowUp
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.Checkbox
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.material3.minimumInteractiveComponentSize
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.export.BatchExportFormat
import fr.pilmil.esquisse.export.BatchExporter
import fr.pilmil.esquisse.library.FeuilletEntry

private val BATCH_SHAPE = RoundedCornerShape(4.dp)

@Composable
fun BatchExportDialog(
    sheets: List<FeuilletEntry>,
    busy: Boolean,
    progressText: String?,
    onExport: (orderedSheets: List<FeuilletEntry>, format: BatchExportFormat) -> Unit,
    onCancelExport: () -> Unit,
    onDismiss: () -> Unit,
) {
    val colors = MaterialTheme.colorScheme
    var orderedIds by remember(sheets) { mutableStateOf(sheets.map { it.meta.id }) }
    var selectedIds by remember(sheets) { mutableStateOf(sheets.map { it.meta.id }.toSet()) }
    val byId = remember(sheets) { sheets.associateBy { it.meta.id } }
    val orderedSheets = orderedIds.mapNotNull { byId[it] }
    val selectedOrdered = orderedSheets.filter { it.meta.id in selectedIds }

    AlertDialog(
        onDismissRequest = { if (!busy) onDismiss() },
        shape = BATCH_SHAPE,
        tonalElevation = 0.dp,
        containerColor = colors.surface,
        title = {
            Text(
                text = stringResource(R.string.ux_export_lot_title),
                color = colors.onSurface,
                fontFamily = FontFamily.Serif,
                fontSize = 18.sp,
                fontWeight = FontWeight.SemiBold,
            )
        },
        text = {
            Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
                if (progressText != null) {
                    Text(
                        text = progressText,
                        color = colors.onSurfaceVariant,
                        fontFamily = FontFamily.Monospace,
                        fontSize = 12.sp,
                    )
                }
                Row(
                    horizontalArrangement = Arrangement.spacedBy(8.dp),
                    modifier = Modifier.fillMaxWidth(),
                ) {
                    TextButton(
                        enabled = !busy,
                        onClick = { selectedIds = orderedIds.toSet() },
                    ) {
                        Text(stringResource(R.string.ux_export_lot_select_all))
                    }
                    TextButton(
                        enabled = !busy,
                        onClick = { selectedIds = emptySet() },
                    ) {
                        Text(stringResource(R.string.ux_export_lot_clear_all))
                    }
                }
                HorizontalDivider(thickness = 1.dp, color = colors.outlineVariant)
                if (selectedOrdered.isEmpty()) {
                    Text(
                        text = stringResource(R.string.ux_export_lot_empty),
                        color = colors.onSurfaceVariant,
                        fontSize = 13.sp,
                    )
                }
                LazyColumn(
                    modifier = Modifier.fillMaxWidth().heightIn(max = 320.dp),
                ) {
                    itemsIndexed(orderedSheets, key = { _, item -> item.meta.id }) { index, sheet ->
                        val checked = sheet.meta.id in selectedIds
                        Row(
                            verticalAlignment = Alignment.CenterVertically,
                            modifier = Modifier.fillMaxWidth().heightIn(min = 48.dp).padding(vertical = 2.dp),
                        ) {
                            Checkbox(
                                checked = checked,
                                enabled = !busy,
                                onCheckedChange = { on ->
                                    selectedIds = if (on) selectedIds + sheet.meta.id else selectedIds - sheet.meta.id
                                },
                            )
                            Text(
                                text = sheet.meta.title,
                                color = colors.onSurface,
                                fontSize = 14.sp,
                                maxLines = 1,
                                overflow = TextOverflow.Ellipsis,
                                modifier = Modifier.weight(1f).padding(horizontal = 4.dp),
                            )
                            IconButton(
                                enabled = !busy && index > 0,
                                onClick = { orderedIds = BatchExporter.reorderIds(orderedIds, index, index - 1) },
                                modifier = Modifier.minimumInteractiveComponentSize(),
                            ) {
                                Icon(
                                    Icons.Default.KeyboardArrowUp,
                                    contentDescription = stringResource(R.string.ux_export_lot_move_up),
                                )
                            }
                            IconButton(
                                enabled = !busy && index < orderedSheets.lastIndex,
                                onClick = { orderedIds = BatchExporter.reorderIds(orderedIds, index, index + 1) },
                                modifier = Modifier.minimumInteractiveComponentSize(),
                            ) {
                                Icon(
                                    Icons.Default.KeyboardArrowDown,
                                    contentDescription = stringResource(R.string.ux_export_lot_move_down),
                                )
                            }
                        }
                        HorizontalDivider(thickness = 1.dp, color = colors.outlineVariant)
                    }
                }
            }
        },
        confirmButton = {
            if (busy) {
                TextButton(onClick = onCancelExport) {
                    Text(stringResource(R.string.action_cancel))
                }
            } else {
                Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    Button(
                        enabled = selectedOrdered.isNotEmpty(),
                        onClick = { onExport(selectedOrdered, BatchExportFormat.PNG) },
                        shape = BATCH_SHAPE,
                        elevation = ButtonDefaults.buttonElevation(0.dp, 0.dp, 0.dp, 0.dp, 0.dp),
                    ) {
                        Text(stringResource(R.string.ux_export_lot_format_png))
                    }
                    Button(
                        enabled = selectedOrdered.isNotEmpty(),
                        onClick = { onExport(selectedOrdered, BatchExportFormat.PDF) },
                        shape = BATCH_SHAPE,
                        elevation = ButtonDefaults.buttonElevation(0.dp, 0.dp, 0.dp, 0.dp, 0.dp),
                    ) {
                        Text(stringResource(R.string.ux_export_lot_format_pdf))
                    }
                }
            }
        },
        dismissButton = {
            if (!busy) {
                TextButton(onClick = onDismiss) {
                    Text(stringResource(R.string.action_close))
                }
            }
        },
    )
}
