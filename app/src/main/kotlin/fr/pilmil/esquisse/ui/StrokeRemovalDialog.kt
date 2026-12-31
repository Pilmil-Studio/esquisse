package fr.pilmil.esquisse.ui

import android.graphics.Bitmap
import androidx.compose.foundation.Image
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.atelier.AtelierController
import fr.pilmil.esquisse.engine.EsquisseConstants
import java.util.Locale

data class StrokeRemovalTarget(val x: Float, val y: Float, val tolerance: Float, val step: Int, val layerId: Int)

/** Part d'opacité conservée ; 0 = retrait. */
private val KEEP_CHOICES = listOf(0f, 0.25f, 0.5f, 0.75f)
private const val PREVIEW_CURRENT_SIDE = 223
private const val PREVIEW_RESULT_SIDE = 224

/** Retrait ou atténuation d'un trait : le document actuel et le résultat côte à côte, avant toute écriture. */
@OptIn(ExperimentalLayoutApi::class)
@Composable
internal fun StrokeRemovalDialog(
    controller: AtelierController,
    target: StrokeRemovalTarget,
    onClose: () -> Unit,
    onConfirm: (keep: Float) -> Unit,
) {
    var keep by remember(target) { mutableFloatStateOf(0f) }
    var current by remember(target) { mutableStateOf<Bitmap?>(null) }
    var result by remember(target) { mutableStateOf<Bitmap?>(null) }
    var status by remember(target) { mutableIntStateOf(EsquisseConstants.ES_OK) }
    DisposableEffect(target) {
        var open = true
        controller.requestCurrentPreview(PREVIEW_CURRENT_SIDE) { if (open) current = it }
        onDispose {
            open = false
            controller.endPreview()
        }
    }
    DisposableEffect(target, keep) {
        var open = true
        result = null
        controller.previewStrokeRemoval(target.step, keep, PREVIEW_RESULT_SIDE) { rc, bitmap ->
            if (open) {
                status = rc
                result = bitmap
            }
        }
        onDispose {
            open = false
            controller.cancelStrokeRemovalPreview()
        }
    }
    AlertDialog(
        onDismissRequest = onClose,
        title = { Text(stringResource(R.string.stroke_picker_confirm, target.step)) },
        text = {
            Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
                Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    listOf(current to R.string.stroke_picker_before, result to R.string.stroke_picker_after)
                        .forEach { (bitmap, label) ->
                            Column(modifier = Modifier.weight(1f), horizontalAlignment = Alignment.CenterHorizontally) {
                                bitmap?.let {
                                    Image(it.asImageBitmap(), stringResource(label), modifier = Modifier.fillMaxWidth())
                                }
                                Text(stringResource(label))
                            }
                        }
                }
                if (status == EsquisseConstants.ES_ERR_UNSUPPORTED) {
                    Text(stringResource(R.string.stroke_alpha_locked))
                } else if (status != EsquisseConstants.ES_OK) {
                    Text(stringResource(R.string.msg_action_failed))
                }
                Text(
                    stringResource(R.string.stroke_keep_label).uppercase(Locale.getDefault()),
                    fontFamily = FontFamily.Monospace,
                    fontSize = 11.sp,
                    letterSpacing = 0.08.sp * 11,
                )
                FlowRow(
                    horizontalArrangement = Arrangement.spacedBy(6.dp),
                    verticalArrangement = Arrangement.spacedBy(6.dp),
                ) {
                    KEEP_CHOICES.forEach { choice ->
                        val label = if (choice == 0f) {
                            stringResource(R.string.stroke_keep_none)
                        } else {
                            String.format(Locale.getDefault(), "%d %%", (choice * 100).toInt())
                        }
                        AtelierChoiceChip(label, keep == choice, onClick = { keep = choice })
                    }
                }
            }
        },
        confirmButton = {
            TextButton(onClick = { onConfirm(keep) }, enabled = result != null) {
                Text(stringResource(if (keep == 0f) R.string.stroke_remove else R.string.stroke_fade))
            }
        },
        dismissButton = {
            TextButton(onClick = onClose) { Text(stringResource(R.string.action_cancel)) }
        },
    )
}
