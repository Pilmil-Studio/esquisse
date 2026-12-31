package fr.pilmil.esquisse.ui

import android.graphics.Bitmap
import androidx.compose.foundation.layout.BoxScope
import androidx.compose.runtime.Composable
import androidx.compose.runtime.MutableFloatState
import androidx.compose.runtime.MutableState
import androidx.compose.runtime.NonRestartableComposable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.setValue
import androidx.compose.ui.input.key.type
import androidx.compose.ui.unit.Dp
import fr.pilmil.esquisse.atelier.AtelierController
import fr.pilmil.esquisse.atelier.DisplayOptions
import fr.pilmil.esquisse.atelier.PerspectiveGuideState
import fr.pilmil.esquisse.atelier.SelectionController
import fr.pilmil.esquisse.atelier.WorkspaceMode
import fr.pilmil.esquisse.canvas.EsquisseCanvasView
import fr.pilmil.esquisse.input.ViewTransform

/** Aides sur la toile : symétrie, décalque, repères de l’Atelier et liquéfaction. */
@Composable
@NonRestartableComposable
internal fun BoxScope.SketchCanvasAids(
    display: DisplayOptions,
    currentViewTransform: ViewTransform,
    canvasView: EsquisseCanvasView,
    updateDisplay: (DisplayOptions) -> Unit,
    controller: AtelierController,
    traceBitmapState: MutableState<Bitmap?>,
    traceOpacityState: MutableFloatState,
    selection: SelectionController,
    shapeGuideState: MutableState<ShapeGuideState>,
    perspectiveStateState: MutableState<PerspectiveGuideState>,
    guidesXState: MutableState<List<Float>>,
    guidesYState: MutableState<List<Float>>,
    guidesEditingState: MutableState<Boolean>,
    setGuides: (List<Float>, List<Float>) -> Unit,
    workspaceModeState: MutableState<WorkspaceMode>,
    activePopoverState: MutableState<ActivePopover>,
    historyOpenState: MutableState<Boolean>,
    historyTickProvider: () -> Int,
    liquifyActiveState: MutableState<Boolean>,
    liquifySettingsState: MutableState<LiquifySettings>,
    phoneBarInset: Dp,
    proportionGrid: ProportionGridMode,
) {
    val traceBitmap by traceBitmapState
    val traceOpacity by traceOpacityState
    var shapeGuide by shapeGuideState
    var perspectiveState by perspectiveStateState
    var guidesX by guidesXState
    var guidesY by guidesYState
    var guidesEditing by guidesEditingState
    val workspaceMode by workspaceModeState
    val activePopover by activePopoverState
    var historyOpen by historyOpenState
    var liquifyActive by liquifyActiveState
    var liquifySettings by liquifySettingsState
    ProportionGridOverlay(
        mode = proportionGrid,
        transform = currentViewTransform,
        mirror = display.mirror,
        canvasW = canvasView.canvasWidthPx,
        canvasH = canvasView.canvasHeightPx,
    )
    SymmetryOverlay(
        display = display,
        transform = currentViewTransform,
        canvasW = canvasView.canvasWidthPx,
        canvasH = canvasView.canvasHeightPx,
        onCenterChange = { x, y ->
            updateDisplay(controller.display.copy(centerX = x, centerY = y))
        },
    )
    TraceOverlay(
        bitmap = traceBitmap,
        opacity = traceOpacity,
        transform = currentViewTransform,
        mirror = display.mirror,
        canvasW = canvasView.canvasWidthPx,
        canvasH = canvasView.canvasHeightPx,
    )
    // Le Carnet ne compose l'hôte que si une aide déjà active (sélection, règle, perspective, repères) doit rester visible.
    val atelierAidsInUse = selection.active || selection.transforming || selection.model.hasSelection ||
        shapeGuide.type != 0 || perspectiveState.vpCount > 0 || guidesX.isNotEmpty() || guidesY.isNotEmpty()
    if (workspaceMode == WorkspaceMode.ATELIER || atelierAidsInUse) {
        AtelierOverlayHost(
            controller = controller,
            selection = selection,
            popoverOpen = activePopover == ActivePopover.ATELIER,
            historyOpen = historyOpen,
            historyTickProvider = historyTickProvider,
            perspectiveState = perspectiveState,
            onPerspectiveChange = { perspectiveState = it },
            shapeGuide = shapeGuide,
            onShapeGuideChange = { shapeGuide = it },
            guidesX = guidesX,
            guidesY = guidesY,
            guidesEditing = guidesEditing,
            onGuidesChange = { xs, ys -> setGuides(xs, ys) },
            viewTransform = currentViewTransform,
            display = display,
            canvasWidthPx = canvasView.canvasWidthPx,
            canvasHeightPx = canvasView.canvasHeightPx,
            activeColorArgb = canvasView.brushColorArgb,
        )
    }
    if (perspectiveState.tracing) {
        PerspectiveTraceOverlay(
            state = perspectiveState,
            onChange = { perspectiveState = it },
            popover = activePopoverState,
            transform = currentViewTransform,
            mirror = display.mirror,
        )
    }
    if (liquifyActive) {
        LiquifyOverlay(
            controller = controller,
            settings = liquifySettings,
            onSettings = { liquifySettings = it },
            transform = currentViewTransform,
            mirror = display.mirror,
            bottomInset = phoneBarInset,
            onClose = { liquifyActive = false },
        )
    }
}
