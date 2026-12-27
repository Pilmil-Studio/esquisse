package fr.pilmil.esquisse.ui

import androidx.compose.foundation.layout.ColumnScope
import androidx.compose.runtime.Composable
import androidx.compose.runtime.MutableFloatState
import androidx.compose.runtime.MutableIntState
import androidx.compose.runtime.MutableState
import androidx.compose.runtime.NonRestartableComposable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.setValue
import androidx.compose.runtime.snapshots.SnapshotStateMap
import androidx.compose.ui.res.stringResource
import fr.pilmil.esquisse.brush.BrushCatalog
import fr.pilmil.esquisse.brush.BrushEditResult
import fr.pilmil.esquisse.brush.BrushEditSource
import fr.pilmil.esquisse.prefs.BrushAdjustment
import fr.pilmil.esquisse.prefs.CustomBrush
import fr.pilmil.esquisse.prefs.CustomBrushStore
import java.util.UUID

/** Éditeur de brosse et enregistrement du résultat. */
@Composable
@NonRestartableComposable
internal fun ColumnScope.SketchBrushEditor(
    brushEditorTargetState: MutableState<BrushEditorTarget?>,
    activeBrushState: MutableIntState,
    activeCustomBrushIdState: MutableState<String?>,
    activeExtendedBrushIdState: MutableState<String?>,
    isEraserSelectedState: MutableState<Boolean>,
    activePopoverState: MutableState<ActivePopover>,
    radiusPxState: MutableFloatState,
    opacityState: MutableFloatState,
    selectedColorState: MutableIntState,
    customBrushesState: MutableState<List<CustomBrush>>,
    localBrushAdjustments: SnapshotStateMap<Int, BrushAdjustment>,
    customBrushStore: CustomBrushStore,
    msgLimitReached: String,
    showToast: (String) -> Unit,
    callbacks: SketchCallbacks,
) {
    var brushEditorTarget by brushEditorTargetState
    var activeBrush by activeBrushState
    var activeCustomBrushId by activeCustomBrushIdState
    var activeExtendedBrushId by activeExtendedBrushIdState
    var isEraserSelected by isEraserSelectedState
    var activePopover by activePopoverState
    var radiusPx by radiusPxState
    var opacity by opacityState
    val selectedColor by selectedColorState
    var customBrushes by customBrushesState
    val editorTarget = brushEditorTarget
    if (editorTarget != null) {
        val source = (editorTarget as? BrushEditorTarget.Edit)?.source
        val create = editorTarget as? BrushEditorTarget.CreateCustom
        val baseId = when (source) {
            is BrushEditSource.Essential -> source.presetId
            is BrushEditSource.Extended -> source.preset.basePresetId
            is BrushEditSource.Custom -> source.brush.basePresetId
            null -> create?.base?.id ?: activeBrush
        }
        val initAdj = when (source) {
            is BrushEditSource.Essential -> localBrushAdjustments[source.presetId] ?: BrushAdjustment()
            is BrushEditSource.Extended -> source.preset.adjustment
            is BrushEditSource.Custom -> source.brush.adjustment
            null -> create?.initial ?: BrushAdjustment()
        }
        val extendedName = (source as? BrushEditSource.Extended)?.let { stringResource(it.preset.nameRes) }
        val saveCustom: (CustomBrush, Boolean) -> Unit = { brush, select ->
            val updated = customBrushStore.addOrUpdate(brush)
            if (updated == null) {
                showToast(msgLimitReached)
            } else {
                customBrushes = updated
                if (select) {
                    activeCustomBrushId = brush.id
                    activeExtendedBrushId = null
                    activeBrush = brush.basePresetId
                    brush.sizePx?.let { radiusPx = it }
                    brush.opacity?.let { opacity = it }
                    isEraserSelected = false
                    activePopover = ActivePopover.NONE
                }
            }
        }
        BrushEditorDialog(
            base = getBrushDescriptor(baseId),
            initialAdjustment = initAdj,
            isCreateOrRename = source !is BrushEditSource.Essential,
            initialName = when (source) {
                is BrushEditSource.Custom -> source.brush.name
                is BrushEditSource.Extended -> extendedName.orEmpty()
                else -> create?.suggestedName.orEmpty()
            },
            previewColorArgb = selectedColor,
            onDismiss = { brushEditorTarget = null },
            copyOf = extendedName,
            onConfirm = { newName, adj ->
                if (source == null) {
                    saveCustom(
                        CustomBrush(
                            id = UUID.randomUUID().toString(),
                            name = newName,
                            basePresetId = baseId,
                            adjustment = adj,
                            sizePx = radiusPx,
                            opacity = opacity,
                        ),
                        true,
                    )
                } else {
                    // Une brosse livrée n'est jamais remplacée : l'Atelier donne une brosse personnelle.
                    when (val result = BrushCatalog.resolveEdit(source, adj, newName)) {
                        is BrushEditResult.AdjustEssential -> {
                            if (result.adjustment.isDefault) {
                                localBrushAdjustments.remove(result.presetId)
                            } else {
                                localBrushAdjustments[result.presetId] = result.adjustment
                            }
                            callbacks.onBrushAdjustmentChange(result.presetId, result.adjustment)
                        }
                        is BrushEditResult.SaveCustom ->
                            saveCustom(result.brush, source is BrushEditSource.Extended)
                    }
                }
                brushEditorTarget = null
            },
        )
    }
}
