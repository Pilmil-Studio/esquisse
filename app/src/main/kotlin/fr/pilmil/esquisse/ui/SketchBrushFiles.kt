package fr.pilmil.esquisse.ui

import android.content.Context
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.ActivityResultLauncher
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.runtime.Composable
import androidx.compose.runtime.MutableIntState
import androidx.compose.runtime.MutableState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.prefs.BrushCandidate
import fr.pilmil.esquisse.prefs.BrushPack
import fr.pilmil.esquisse.prefs.BrushTipStore
import fr.pilmil.esquisse.prefs.CustomBrush
import fr.pilmil.esquisse.prefs.CustomBrushStore
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

internal data class SketchBrushFiles(
    val exportBrush: ActivityResultLauncher<String>,
    val importBrushes: ActivityResultLauncher<Array<String>>,
    val exportPack: () -> Unit,
)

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
): SketchBrushFiles {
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
    var choice by remember { mutableStateOf<BrushChoice?>(null) }
    var pendingPack by remember { mutableStateOf<List<CustomBrush>>(emptyList()) }

    fun report(result: BrushBatchResult) {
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

    val importBrushLauncher = rememberLauncherForActivityResult(ActivityResultContracts.OpenMultipleDocuments()) { uris ->
        if (uris.isNotEmpty()) {
            scope.launch {
                val plan = withContext(Dispatchers.IO) {
                    BrushImportPlan.of(BrushBatchImport.read(context, uris), brushTipStore, customBrushStore)
                }
                if (plan.candidates.isEmpty()) {
                    report(plan.direct)
                } else {
                    customBrushes = plan.direct.brushes
                    choice = BrushChoice(
                        title = R.string.brush_import_batch,
                        confirm = R.string.brush_choose_import,
                        candidates = plan.candidates,
                        room = CustomBrushStore.MAX_CUSTOM_BRUSHES - plan.direct.brushes.size,
                    ) { chosen ->
                        scope.launch {
                            report(withContext(Dispatchers.IO) { plan.confirm(chosen, brushTipStore, customBrushStore) })
                        }
                    }
                }
            }
        }
    }
    val exportPackLauncher = rememberLauncherForActivityResult(
        ActivityResultContracts.CreateDocument("application/octet-stream"),
    ) { uri ->
        val brushes = pendingPack
        pendingPack = emptyList()
        if (uri != null && brushes.isNotEmpty()) {
            scope.launch {
                val written = withContext(Dispatchers.IO) {
                    runCatching {
                        checkNotNull(context.contentResolver.openOutputStream(uri)).use {
                            it.write(BrushPack.encode(brushes, brushTipStore))
                        }
                    }.isSuccess
                }
                feedback.show(
                    context.getString(if (written) R.string.brush_pack_exported else R.string.brush_pack_failed),
                    if (written) FeedbackKind.SUCCESS else FeedbackKind.WARNING,
                )
            }
        }
    }
    val exportPack: () -> Unit = {
        scope.launch {
            val candidates = withContext(Dispatchers.IO) {
                customBrushStore.loadAll().map { brush ->
                    BrushCandidate(brush, brush.adjustment.dynamics?.bitmapTipId?.let(brushTipStore::load))
                }
            }
            choice = BrushChoice(
                title = R.string.brush_pack_export,
                confirm = R.string.brush_choose_export,
                candidates = candidates,
                room = candidates.size,
            ) { chosen ->
                // Une brosse qui a perdu sa pointe reviendrait différente : le pack n'est pas écrit.
                val incomplete = chosen.filter { it.tip == null && (it.brush.adjustment.dynamics?.bitmapTipId ?: -1) >= 0 }
                if (incomplete.isEmpty()) {
                    pendingPack = chosen.map { it.brush }
                    exportPackLauncher.launch("brosses${BrushPack.EXTENSION}")
                } else {
                    val names = incomplete.joinToString(", ") { it.brush.name }
                    feedback.show(context.getString(R.string.brush_pack_missing_tip, names), FeedbackKind.WARNING)
                }
            }
        }
    }
    choice?.let { BrushChoiceDialog(it, onDismiss = { choice = null }) }
    return SketchBrushFiles(exportBrushLauncher, importBrushLauncher, exportPack)
}
