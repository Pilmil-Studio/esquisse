package fr.pilmil.esquisse.ui

import android.graphics.Bitmap
import androidx.annotation.StringRes
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.wrapContentHeight
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.itemsIndexed
import androidx.compose.foundation.selection.toggleable
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Checkbox
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.engine.BrushTipBitmap
import fr.pilmil.esquisse.prefs.BrushCandidate
import fr.pilmil.esquisse.prefs.CustomBrushStore

/** Brosses à cocher avant un import ou un export ; [room] est le nombre que la destination peut encore prendre. */
internal class BrushChoice(
    @StringRes val title: Int,
    @StringRes val confirm: Int,
    val candidates: List<BrushCandidate>,
    val room: Int,
    val onConfirm: (List<BrushCandidate>) -> Unit,
) {
    /** Cochées à l'ouverture : les premières qui tiennent dans la place restante. */
    fun initialSelection(): Set<Int> = candidates.indices.take(room.coerceAtLeast(0)).toSet()
}

@Composable
internal fun BrushChoiceDialog(choice: BrushChoice, onDismiss: () -> Unit) {
    var selected by remember(choice) { mutableStateOf(choice.initialSelection()) }
    val room = choice.room.coerceAtLeast(0)
    AlertDialog(
        onDismissRequest = onDismiss,
        shape = RoundedCornerShape(4.dp),
        tonalElevation = 0.dp,
        title = { Text(stringResource(choice.title)) },
        text = {
            Column {
                Text(
                    text = stringResource(R.string.brush_choose_count, selected.size, room),
                    fontFamily = FontFamily.Monospace,
                    fontSize = 11.sp,
                )
                if (room == 0) Text(stringResource(R.string.brush_import_full, CustomBrushStore.MAX_CUSTOM_BRUSHES))
                Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    TextButton(onClick = { selected = choice.initialSelection() }) {
                        Text(stringResource(R.string.brush_choose_all))
                    }
                    TextButton(onClick = { selected = emptySet() }) { Text(stringResource(R.string.brush_choose_none)) }
                }
                HorizontalDivider()
                LazyColumn(modifier = Modifier.heightIn(max = 360.dp)) {
                    itemsIndexed(choice.candidates) { index, candidate ->
                        val checked = index in selected
                        BrushChoiceRow(candidate, checked, enabled = checked || selected.size < room) { on ->
                            selected = if (on) selected + index else selected - index
                        }
                        HorizontalDivider()
                    }
                }
            }
        },
        confirmButton = {
            TextButton(
                enabled = selected.isNotEmpty(),
                onClick = {
                    onDismiss()
                    choice.onConfirm(choice.candidates.filterIndexed { index, _ -> index in selected })
                },
            ) { Text(stringResource(choice.confirm)) }
        },
        dismissButton = { TextButton(onClick = onDismiss) { Text(stringResource(R.string.action_cancel)) } },
    )
}

@Composable
private fun BrushChoiceRow(candidate: BrushCandidate, checked: Boolean, enabled: Boolean, onToggle: (Boolean) -> Unit) {
    Row(
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(12.dp),
        modifier = Modifier
            .fillMaxWidth()
            .heightIn(min = 56.dp)
            .toggleable(value = checked, enabled = enabled, role = Role.Checkbox, onValueChange = onToggle)
            .padding(vertical = 4.dp),
    ) {
        Checkbox(checked = checked, onCheckedChange = null, enabled = enabled)
        Box(Modifier.size(48.dp).background(EsquisseColors.StudioPaperDefault), contentAlignment = Alignment.Center) {
            val preview = remember(candidate) { candidate.tip?.let(::tipPreview) }
            if (preview != null) Image(preview, contentDescription = null, modifier = Modifier.size(44.dp))
        }
        Text(candidate.brush.name)
    }
}

/** La pointe en encre : l'alpha du masque sur fond transparent. */
private fun tipPreview(tip: BrushTipBitmap) = Bitmap.createBitmap(
    IntArray(tip.width * tip.height) { (tip.alpha[it].toInt() and 0xFF) shl 24 or INK },
    tip.width,
    tip.height,
    Bitmap.Config.ARGB_8888,
).asImageBitmap()

private const val INK = 0x141413

/** Bouton « Exporter un pack » du panneau des brosses. */
@Composable
internal fun BrushPackExportButton(onClick: () -> Unit) {
    Text(
        text = stringResource(R.string.brush_pack_export),
        color = EsquisseColors.StudioPaperDefault,
        fontSize = 12.sp,
        modifier = Modifier
            .heightIn(min = 48.dp)
            .background(EsquisseColors.StudioSelectedBg, RoundedCornerShape(4.dp))
            .clickable(role = Role.Button, onClick = onClick)
            .wrapContentHeight(Alignment.CenterVertically)
            .padding(horizontal = 10.dp, vertical = 8.dp),
    )
}
