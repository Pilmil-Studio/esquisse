package fr.pilmil.esquisse.ui

import android.content.Context
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.ActivityResultLauncher
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.runtime.Composable
import androidx.compose.runtime.MutableIntState
import androidx.compose.runtime.MutableState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.setValue
import fr.pilmil.esquisse.prefs.BrushTipStore
import fr.pilmil.esquisse.prefs.CustomBrush
import fr.pilmil.esquisse.prefs.CustomBrushStore
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

/** Export et import de brosses par fichier. */
@Composable
internal fun rememberSketchBrushFiles(
    context: Context,
    scope: CoroutineScope,
    brushTipStore: BrushTipStore,
    customBrushStore: CustomBrushStore,
    feedback: FeedbackState,
    pendingExportBrushState: MutableState<CustomBrush?>,
    customBrushesState: MutableState<List<CustomBrush>>,
    activeCustomBrushIdState: MutableState<String?>,
    activeExtendedBrushIdState: MutableState<String?>,
    activeBrushState: MutableIntState,
    isEraserSelectedState: MutableState<Boolean>,
    activePopoverState: MutableState<ActivePopover>,
): Pair<ActivityResultLauncher<String>, ActivityResultLauncher<Array<String>>> {
    var pendingExportBrush by pendingExportBrushState
    var customBrushes by customBrushesState
    var activeCustomBrushId by activeCustomBrushIdState
    var activeExtendedBrushId by activeExtendedBrushIdState
    var activeBrush by activeBrushState
    var isEraserSelected by isEraserSelectedState
    var activePopover by activePopoverState
    val exportBrushLauncher = rememberLauncherForActivityResult(
        ActivityResultContracts.CreateDocument("application/json"),
    ) { uri ->
        val target = pendingExportBrush
        pendingExportBrush = null
        if (uri != null && target != null) {
            scope.launch(Dispatchers.IO) {
                runCatching {
                    context.contentResolver.openOutputStream(uri)?.use { out ->
                        out.write(CustomBrushStore.encodeEsqBrush(target).toByteArray(Charsets.UTF_8))
                    }
                }
            }
        }
    }
    val importBrushLauncher = rememberLauncherForActivityResult(ActivityResultContracts.OpenMultipleDocuments()) { uris ->
        if (uris.isNotEmpty()) {
            scope.launch {
                val result = withContext(Dispatchers.IO) {
                    BrushBatchImport.run(BrushBatchImport.read(context, uris), brushTipStore, customBrushStore)
                }
                customBrushes = result.brushes
                result.added.singleOrNull()?.let { only ->
                    activeCustomBrushId = only.id
                    activeExtendedBrushId = null
                    activeBrush = only.basePresetId
                    isEraserSelected = false
                    activePopover = ActivePopover.NONE
                }
                val complete = result.rejected.isEmpty() && !result.libraryFull
                feedback.show(
                    BrushBatchImport.message(context, result),
                    if (complete) FeedbackKind.SUCCESS else FeedbackKind.WARNING,
                )
            }
        }
    }
    return exportBrushLauncher to importBrushLauncher
}
