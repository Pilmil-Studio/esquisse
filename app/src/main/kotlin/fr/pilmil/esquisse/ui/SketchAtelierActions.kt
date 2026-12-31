package fr.pilmil.esquisse.ui

import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.PickVisualMediaRequest
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.runtime.Composable
import androidx.compose.runtime.MutableState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import fr.pilmil.esquisse.atelier.AnimationController
import fr.pilmil.esquisse.atelier.AtelierController
import fr.pilmil.esquisse.atelier.SelectionController
import fr.pilmil.esquisse.backup.JournalArchiveFormat
import fr.pilmil.esquisse.canvas.EsquisseCanvasView
import fr.pilmil.esquisse.library.FeuilletEntry
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.launch

/** Actions de l’Atelier et sélecteurs de fichiers qu’elles ouvrent. */
@Composable
internal fun rememberSketchAtelierActions(
    controller: AtelierController,
    scope: CoroutineScope,
    carnetTitle: String,
    feuillet: FeuilletEntry,
    canvasView: EsquisseCanvasView,
    selection: SelectionController,
    animController: AnimationController,
    showToast: (String) -> Unit,
    msgViewReset: String,
    openReference: () -> Unit,
    activePopoverState: MutableState<ActivePopover>,
    fillActiveState: MutableState<Boolean>,
    historyOpenState: MutableState<Boolean>,
    textToolState: MutableState<TextToolState>,
    isEraserSelectedState: MutableState<Boolean>,
    freeSketchRemainingSecState: MutableState<Int?>,
    openInnovations: () -> Unit,
    proof: ProvenanceLaunchersState,
): AtelierActions {
    var activePopover by activePopoverState
    var fillActive by fillActiveState
    var historyOpen by historyOpenState
    var textTool by textToolState
    var isEraserSelected by isEraserSelectedState
    var freeSketchRemainingSec by freeSketchRemainingSecState
    var pendingPhotoExtract by remember { mutableStateOf(false) }
    val photoPicker = rememberLauncherForActivityResult(ActivityResultContracts.PickVisualMedia()) { uri ->
        val extract = pendingPhotoExtract
        if (uri != null) controller.importPhoto(uri, extract)
    }
    val documentPicker = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        if (uri != null) controller.importDocument(uri, scope)
    }
    val peerPicker = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        if (uri != null) controller.mergePeerCopy(uri, scope)
    }
    val svgLayerPicker = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        if (uri != null) controller.importSvgLayer(uri, scope)
    }
    val pdfSaver = rememberLauncherForActivityResult(ActivityResultContracts.CreateDocument("application/pdf")) { uri ->
        if (uri != null) controller.exportPdf(uri, carnetTitle, scope)
    }
    val pdfSheetSaver = rememberLauncherForActivityResult(ActivityResultContracts.CreateDocument("application/pdf")) { uri ->
        if (uri != null) controller.exportPdf(uri, carnetTitle, scope, onlyThisSheet = true)
    }
    val journalSaver = rememberLauncherForActivityResult(ActivityResultContracts.CreateDocument("application/octet-stream")) { uri ->
        if (uri != null) controller.archiveJournal(uri, scope)
    }
    val atelierActions = AtelierActions(
        onPickPhoto = { extract ->
            pendingPhotoExtract = extract
            activePopover = ActivePopover.NONE
            photoPicker.launch(PickVisualMediaRequest(ActivityResultContracts.PickVisualMedia.ImageOnly))
        },
        onImportDocument = {
            activePopover = ActivePopover.NONE
            documentPicker.launch(arrayOf("*/*"))
        },
        onImportSvgLayer = {
            activePopover = ActivePopover.NONE
            svgLayerPicker.launch(arrayOf("image/svg+xml", "*/*"))
        },
        onMergePeer = {
            activePopover = ActivePopover.NONE
            peerPicker.launch(arrayOf("*/*"))
        },
        onEditVector = { layerId ->
            activePopover = ActivePopover.NONE
            fillActive = false
            selection.finish()
            controller.enterVectorEdit(layerId)
        },
        onSelectLayerPixels = { layerId ->
            activePopover = ActivePopover.NONE
            fillActive = false
            historyOpen = false
            selection.selectLayerPixels(layerId)
        },
        onExportPdf = {
            activePopover = ActivePopover.NONE
            pdfSaver.launch("${carnetTitle.ifBlank { "carnet" }}.pdf")
        },
        onExportSheetPdf = {
            activePopover = ActivePopover.NONE
            pdfSheetSaver.launch("${feuillet.meta.title.ifBlank { "feuillet" }}.pdf")
        },
        onExportTimelapse = {
            activePopover = ActivePopover.NONE
            controller.exportTimelapse(scope)
        },
        onArchiveJournal = {
            activePopover = ActivePopover.NONE
            journalSaver.launch(JournalArchiveFormat.fileName(feuillet.meta.title, System.currentTimeMillis()))
        },
        proof = proof,
        onToggleHistory = {
            historyOpen = !historyOpen
            if (historyOpen) animController.close()
            activePopover = ActivePopover.NONE
        },
        onToggleAnimation = {
            if (animController.active) animController.close()
            else {
                historyOpen = false
                animController.open()
            }
            activePopover = ActivePopover.NONE
        },
        onOpenTextTool = {
            activePopover = ActivePopover.NONE
            textTool = textTool.copy(
                active = true,
                canvasX = (canvasView.canvasWidthPx.takeIf { it > 0 } ?: 1200) * 0.2f,
                canvasY = (canvasView.canvasHeightPx.takeIf { it > 0 } ?: 1920) * 0.35f,
            )
        },
        onStartFreeSketch = { minutes ->
            activePopover = ActivePopover.NONE
            selection.finish()
            isEraserSelected = false
            freeSketchRemainingSec = minutes * 60
        },
        onResetView = {
            activePopover = ActivePopover.NONE
            canvasView.resetView()
            showToast(msgViewReset)
        },
        onOpenReference = {
            activePopover = ActivePopover.NONE
            openReference()
        },
        onToggleSelection = {
            activePopover = ActivePopover.NONE
            if (selection.active) {
                selection.finish()
            } else {
                // Le doigt entoure une zone : ni remplissage ni frise d'historique en même temps.
                fillActive = false
                historyOpen = false
                selection.enter()
            }
        },
        onOpenInnovations = {
            activePopover = ActivePopover.NONE
            openInnovations()
        },
    )
    return atelierActions
}
