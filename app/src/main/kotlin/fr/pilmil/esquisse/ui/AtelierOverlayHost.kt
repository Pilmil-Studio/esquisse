package fr.pilmil.esquisse.ui

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.filled.ArrowBack
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.remember
import androidx.compose.runtime.snapshotFlow
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.unit.dp
import fr.pilmil.core.designsystem.PilmilSpacing
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.atelier.AtelierCapabilities
import fr.pilmil.esquisse.atelier.AtelierController
import fr.pilmil.esquisse.atelier.DisplayOptions
import fr.pilmil.esquisse.atelier.FillSettings
import fr.pilmil.esquisse.atelier.PerspectiveGuideState
import fr.pilmil.esquisse.atelier.SelectionController
import fr.pilmil.esquisse.input.ViewTransform
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.Flow
import kotlinx.coroutines.flow.collectLatest

private const val LAYER_REFRESH_DEBOUNCE_MS = 350L

/**
 * Hôte des surimpressions et du rafraîchissement de calques réservés au mode Atelier.
 * Composé en mode Atelier, ou en Carnet seulement si une aide déjà active (sélection, règle, perspective,
 * repères) doit rester visible : sans cela le Carnet ne paie aucun coût de composition ni de vignettes.
 */
@Composable
fun AtelierOverlayHost(
    controller: AtelierController,
    selection: SelectionController,
    popoverOpen: Boolean,
    historyOpen: Boolean,
    historyTickProvider: () -> Int,
    perspectiveState: PerspectiveGuideState,
    onPerspectiveChange: (PerspectiveGuideState) -> Unit,
    shapeGuide: ShapeGuideState,
    onShapeGuideChange: (ShapeGuideState) -> Unit,
    guidesX: List<Float>,
    guidesY: List<Float>,
    guidesEditing: Boolean,
    onGuidesChange: (List<Float>, List<Float>) -> Unit,
    viewTransform: ViewTransform,
    display: DisplayOptions,
    canvasWidthPx: Int,
    canvasHeightPx: Int,
    activeColorArgb: Int? = null,
) {
    // historyTickProvider est lu dans snapshotFlow : la fin d'un trait ne recompose pas l'écran.
    LaunchedEffect(popoverOpen, historyOpen) {
        snapshotFlow(historyTickProvider).collectLatest {
            if (popoverOpen || historyOpen) {
                delay(LAYER_REFRESH_DEBOUNCE_MS)
                controller.refreshLayers(withThumbs = popoverOpen)
            }
        }
    }

    if (controller.guidedFlatsActive) {
        GuidedFlatMarks(controller, viewTransform, display.mirror)
    }

    ComicPanelOverlay(controller.aids, viewTransform, display.mirror, canvasWidthPx, canvasHeightPx)
    PerspectiveOverlay(
        state = perspectiveState,
        transform = viewTransform,
        mirror = display.mirror,
        canvasW = canvasWidthPx,
        canvasH = canvasHeightPx,
        showHandles = popoverOpen,
        onPointMove = { idx, x, y -> onPerspectiveChange(perspectiveState.withPoint(idx, x, y)) },
    )
    ShapeGuideOverlay(
        state = shapeGuide,
        transform = viewTransform,
        mirror = display.mirror,
        canvasW = canvasWidthPx,
        canvasH = canvasHeightPx,
        onMoveCenter = { x, y -> onShapeGuideChange(shapeGuide.copy(cx = x, cy = y)) },
        onRotate = { onShapeGuideChange(shapeGuide.copy(angleDeg = it)) },
    )
    GuidesOverlay(
        guidesX = guidesX,
        guidesY = guidesY,
        transform = viewTransform,
        mirror = display.mirror,
        canvasW = canvasWidthPx,
        canvasH = canvasHeightPx,
        editable = guidesEditing || popoverOpen,
        onChange = onGuidesChange,
    )

    CloneSourceMarker(controller, viewTransform, display.mirror)

    if (selection.active || selection.transforming || selection.model.hasSelection) {
        SelectionOverlay(
            controller = selection,
            transform = viewTransform,
            mirror = display.mirror,
            canvasW = canvasWidthPx,
            canvasH = canvasHeightPx,
            fillPreviewColorArgb = activeColorArgb,
        )
    }
}

/**
 * Panneau Atelier et action de retour vers le Carnet, composés uniquement en mode Atelier.
 */
@Composable
fun AtelierPopoverHost(
    controller: AtelierController,
    layersRequest: Int,
    paperArgb: Int,
    onPaperChange: (Int) -> Unit,
    fillActive: Boolean,
    fillSettings: FillSettings,
    selectionActive: Boolean,
    onFillActive: (Boolean) -> Unit,
    onFillSettings: (FillSettings) -> Unit,
    historyOpen: Boolean,
    actions: AtelierActions,
    onOpenSettings: () -> Unit,
    perspective: PerspectiveGuideState,
    onPerspectiveChange: (PerspectiveGuideState) -> Unit,
    onResetPerspective: () -> Unit,
    stabilizationPct: Float,
    onStabilizationChange: (Float) -> Unit,
    quickShape: Boolean,
    onQuickShapeChange: (Boolean) -> Unit,
    shapeGuide: ShapeGuideState,
    onShapeGuideChange: (ShapeGuideState) -> Unit,
    pickerLayerOnly: Boolean,
    onPickerLayerOnlyChange: (Boolean) -> Unit,
    activeColorArgb: Int,
    gradientType: Int?,
    gradientUseSecondColor: Boolean,
    onGradientSecondColorChange: (Boolean) -> Unit,
    onGradientMode: (Int?) -> Unit,
    liquifyActive: Boolean,
    onToggleLiquify: () -> Unit,
    capabilities: Flow<AtelierCapabilities>,
    onExitAtelier: () -> Unit,
) {
    // Suivi seulement panneau ouvert : le Carnet ne paie rien.
    val atelierCapabilities by capabilities.collectAsState(initial = null)

    Column(horizontalAlignment = Alignment.End) {
        Spacer(modifier = Modifier.height(PilmilSpacing.sm))
        // Dans la feuille basse, le retour au Carnet est dans l'en-tête.
        if (!LocalPanelInSheet.current) {
            Surface(
                color = MaterialTheme.colorScheme.surface,
                shape = RoundedCornerShape(4.dp),
                shadowElevation = 0.dp,
                tonalElevation = 0.dp,
                modifier = Modifier.width(340.dp).padding(bottom = PilmilSpacing.xs),
            ) {
                Column(modifier = Modifier.fillMaxWidth()) {
                    Row(
                        modifier = Modifier.fillMaxWidth().padding(horizontal = PilmilSpacing.sm),
                        horizontalArrangement = Arrangement.End,
                        verticalAlignment = Alignment.CenterVertically,
                    ) { ExitAtelierButton(onExitAtelier) }
                    HorizontalDivider(thickness = 1.dp, color = MaterialTheme.colorScheme.outlineVariant)
                }
            }
        }
        AtelierPopover(
            controller = controller,
            layersRequest = layersRequest,
            paperArgb = paperArgb,
            onPaperChange = onPaperChange,
            fillActive = fillActive,
            fillSettings = fillSettings,
            selectionActive = selectionActive,
            onFillActive = onFillActive,
            onFillSettings = onFillSettings,
            historyOpen = historyOpen,
            actions = actions,
            onOpenSettings = onOpenSettings,
            perspective = perspective,
            onPerspectiveChange = onPerspectiveChange,
            onResetPerspective = onResetPerspective,
            stabilizationPct = stabilizationPct,
            onStabilizationChange = onStabilizationChange,
            quickShape = quickShape,
            onQuickShapeChange = onQuickShapeChange,
            shapeGuide = shapeGuide,
            onShapeGuideChange = onShapeGuideChange,
            pickerLayerOnly = pickerLayerOnly,
            onPickerLayerOnlyChange = onPickerLayerOnlyChange,
            activeColorArgb = activeColorArgb,
            gradientType = gradientType,
            gradientUseSecondColor = gradientUseSecondColor,
            onGradientSecondColorChange = onGradientSecondColorChange,
            onGradientMode = onGradientMode,
            liquifyActive = liquifyActive,
            onToggleLiquify = onToggleLiquify,
            capabilities = atelierCapabilities,
        )
    }
}

@Composable
internal fun ExitAtelierButton(onClick: () -> Unit) {
    TextButton(onClick = onClick, modifier = Modifier.heightIn(min = 48.dp)) {
        Icon(
            imageVector = Icons.AutoMirrored.Filled.ArrowBack,
            contentDescription = null,
            tint = EsquisseColors.StudioPaperDefault,
        )
        Spacer(modifier = Modifier.width(PilmilSpacing.xs))
        Text(text = stringResource(R.string.atelier_exit_to_carnet), color = EsquisseColors.StudioPaperDefault)
    }
}


@Composable
private fun GuidedFlatMarks(controller: AtelierController, transform: ViewTransform, mirror: Boolean) {
    val matrix = remember { FloatArray(9) }
    Canvas(Modifier.fillMaxSize()) {
        transform.writeCanvasToScreenMatrix(matrix, if (mirror) size.width else null)
        controller.guidedFlatMarks.forEach { mark ->
            val x = mark.x + 0.5f
            val y = mark.y + 0.5f
            val center = Offset(
                matrix[0] * x + matrix[1] * y + matrix[2],
                matrix[3] * x + matrix[4] * y + matrix[5],
            )
            drawCircle(Color.Black, radius = 7.dp.toPx(), center = center)
            drawCircle(Color.White, radius = 6.dp.toPx(), center = center)
            drawCircle(Color(mark.argb), radius = 4.dp.toPx(), center = center)
        }
    }
}
