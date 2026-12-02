package fr.pilmil.esquisse.ui

import android.graphics.Bitmap
import androidx.activity.compose.BackHandler
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.PickVisualMediaRequest
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.ui.layout.onSizeChanged
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.snapshotFlow
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.SideEffect
import androidx.compose.runtime.mutableStateMapOf
import androidx.compose.runtime.saveable.listSaver
import androidx.compose.runtime.snapshots.SnapshotStateMap
import androidx.compose.ui.unit.IntSize
import kotlin.math.max
import kotlin.math.roundToInt
import fr.pilmil.esquisse.library.GridType
import fr.pilmil.esquisse.library.ThumbnailService
import fr.pilmil.esquisse.library.LibraryRepository
import fr.pilmil.esquisse.library.SavedView
import fr.pilmil.esquisse.library.ViewRestore
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import androidx.compose.animation.AnimatedContent
import androidx.compose.animation.AnimatedVisibility
import androidx.compose.animation.core.tween
import androidx.compose.animation.fadeIn
import androidx.compose.animation.fadeOut
import androidx.compose.animation.scaleIn
import androidx.compose.animation.togetherWith
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.gestures.detectVerticalDragGestures
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.navigationBarsPadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.statusBars
import androidx.compose.foundation.layout.statusBarsPadding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.layout.windowInsetsTopHeight
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.filled.ArrowBack
import androidx.compose.material.icons.automirrored.filled.Redo
import androidx.compose.material.icons.automirrored.filled.Undo
import androidx.compose.material.icons.filled.Close
import androidx.compose.material.icons.filled.Tune
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.CornerRadius
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.PathEffect
import androidx.compose.ui.graphics.TransformOrigin
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.graphics.luminance
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.LifecycleEventObserver
import androidx.lifecycle.compose.LocalLifecycleOwner
import fr.pilmil.core.designsystem.PilmilSpacing
import fr.pilmil.core.platform.haptic.AndroidHapticFeedback
import fr.pilmil.core.platform.haptic.HapticFeedback
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.canvas.CanvasSurface
import fr.pilmil.esquisse.atelier.AtelierController
import fr.pilmil.esquisse.atelier.DisplayOptions
import fr.pilmil.esquisse.atelier.FillSettings
import fr.pilmil.esquisse.atelier.SelectionController
import fr.pilmil.esquisse.atelier.SheetOps
import fr.pilmil.esquisse.canvas.EsquisseCanvasView
import fr.pilmil.esquisse.engine.EsquisseConstants
import fr.pilmil.esquisse.backup.JournalArchiveFormat
import fr.pilmil.esquisse.color.GplPalette
import fr.pilmil.esquisse.color.UserPalette
import fr.pilmil.esquisse.color.UserPalettesStore
import fr.pilmil.esquisse.color.dominantColors
import fr.pilmil.esquisse.input.GestureEvent
import fr.pilmil.esquisse.input.PressureCurve
import fr.pilmil.esquisse.input.ViewTransform
import fr.pilmil.esquisse.library.FeuilletEntry
import fr.pilmil.esquisse.prefs.Handedness
import fr.pilmil.esquisse.prefs.OnboardingState
import fr.pilmil.esquisse.prefs.OnboardingStep
import fr.pilmil.esquisse.prefs.UserPrefsData
import kotlinx.coroutines.delay
import kotlinx.coroutines.withContext
import kotlinx.coroutines.flow.collectLatest
import java.io.File
import java.util.Locale

private val displaySaver = listSaver<DisplayOptions, Any?>(
    save = { it.toList() },
    restore = { DisplayOptions.fromList(it) },
)

private enum class ActivePopover {
    NONE,
    BRUSHES,
    COLOR,
    ATELIER,
    SETTINGS,
}

/**
 * Écran Toile complet (« Studio neutre », `specs/design-system.md` B) :
 * - pilule supérieure (Galerie/Retour, 7 Brosses, Gomme, Couleur TSL, Annuler/Rétablir, Atelier) ;
 * - curseurs taille/opacité positionnés selon la main ;
 * - bac à sable / amorce d'onboarding ;
 * - mode Croquis libre (minuteur 2-5 min, interface masquée, annuler désactivé) ;
 * - toasts discrets sur les gestes invisibles.
 */
@Composable
fun SketchScreen(
    feuillet: FeuilletEntry,
    preferences: UserPrefsData,
    onboardingState: OnboardingState,
    initialPromptBanner: String?,
    onBackToGallery: (thumbnailBitmap: Bitmap?) -> Unit,
    onCanvasCreated: (EsquisseCanvasView?) -> Unit,
    onGestureEvent: (GestureEvent) -> Unit,
    onStylusAutoDetected: () -> Unit,
    onToggleStylusOnly: (Boolean) -> Unit,
    onPalmThresholdChange: (Float) -> Unit,
    onChangeHandedness: (Handedness) -> Unit,
    onCommitColor: (Int) -> Unit,
    onFinishSandbox: () -> Unit,
    onChooseBlankSheet: () -> Unit,
    onChooseIcebreaker: () -> Unit,
    onDismissIcebreaker: () -> Unit,
    onReplayGestures: () -> Unit,
    sheetOps: SheetOps,
    carnetTitle: String,
    onOpenFeuillet: (FeuilletEntry) -> Unit,
    onStringPullChange: (Float) -> Unit,
    onQuickShapeChange: (Boolean) -> Unit,
    onStabilizationChange: (Float) -> Unit,
    onQuickPinchResetChange: (Boolean) -> Unit = {},
    onShadingModeChange: (Boolean) -> Unit = {},
    onShadingAngleChange: (Float) -> Unit = {},
    onPressureCurveChange: (PressureCurve) -> Unit = {},
    onFeuilletStyleChanged: (paperArgb: Int, grid: GridType) -> Unit,
    onBrushSizeChange: (brushId: Int, sizePx: Float) -> Unit = { _, _ -> },
    onBrushOpacityChange: (brushId: Int, opacity: Float) -> Unit = { _, _ -> },
    onActiveToolChange: (brushId: Int, eraserSelected: Boolean) -> Unit = { _, _ -> },
    appSplashVisible: Boolean = false,
    onFirstFrameRendered: () -> Unit = {},
    onStartExitToGallery: () -> Unit = {},
) {
    val context = LocalContext.current
    val scope = rememberCoroutineScope()
    val lifecycleOwner = LocalLifecycleOwner.current
    val haptic: HapticFeedback = remember(context) { AndroidHapticFeedback(context) }

    val docDir = feuillet.dir.absolutePath
    var canUndo by remember(docDir) { mutableStateOf(true) }
    var canRedo by remember(docDir) { mutableStateOf(false) }

    // Priorité à l'état d'instance, sinon dernier outil persisté (reprise après arrêt forcé).
    var activeBrush by rememberSaveable { mutableIntStateOf(preferences.activeBrush) }
    var isEraserSelected by rememberSaveable { mutableStateOf(preferences.eraserSelected) }
    LaunchedEffect(activeBrush, isEraserSelected) { onActiveToolChange(activeBrush, isEraserSelected) }

    var freeSketchRemainingSec by rememberSaveable { mutableStateOf<Int?>(null) }
    val isFreeSketch = freeSketchRemainingSec != null

    val currentBrushId = if (isEraserSelected && !isFreeSketch) {
        EsquisseConstants.BRUSH_ERASER
    } else {
        activeBrush
    }
    val currentDescriptor = remember(currentBrushId) { getBrushDescriptor(currentBrushId) }

    val brushSizes = rememberSaveable(
        saver = listSaver<SnapshotStateMap<Int, Float>, String>(
            save = { map -> map.entries.map { "${it.key}:${it.value}" } },
            restore = { list ->
                val restored = mutableStateMapOf<Int, Float>()
                list.forEach { item ->
                    val parts = item.split(":")
                    if (parts.size == 2) {
                        val k = parts[0].toIntOrNull()
                        val v = parts[1].toFloatOrNull()
                        if (k != null && v != null) restored[k] = v
                    }
                }
                restored
            },
        ),
    ) {
        mutableStateMapOf<Int, Float>().apply {
            ALL_BRUSHES_INCLUDING_ERASER.forEach { desc ->
                this[desc.id] = preferences.getBrushSize(desc.id, desc.defaultSizePx)
            }
        }
    }

    val brushOpacities = rememberSaveable(
        saver = listSaver<SnapshotStateMap<Int, Float>, String>(
            save = { map -> map.entries.map { "${it.key}:${it.value}" } },
            restore = { list ->
                val restored = mutableStateMapOf<Int, Float>()
                list.forEach { item ->
                    val parts = item.split(":")
                    if (parts.size == 2) {
                        val k = parts[0].toIntOrNull()
                        val v = parts[1].toFloatOrNull()
                        if (k != null && v != null) restored[k] = v
                    }
                }
                restored
            },
        ),
    ) {
        mutableStateMapOf<Int, Float>().apply {
            ALL_BRUSHES_INCLUDING_ERASER.forEach { desc ->
                this[desc.id] = preferences.getBrushOpacity(desc.id, desc.defaultOpacity)
            }
        }
    }

    var radiusPx by rememberSaveable {
        mutableFloatStateOf(
            (brushSizes[currentBrushId]
                ?: preferences.getBrushSize(currentBrushId, currentDescriptor.defaultSizePx))
                .coerceIn(currentDescriptor.minSizePx, currentDescriptor.maxSizePx)
        )
    }
    var opacity by rememberSaveable {
        mutableFloatStateOf(
            (brushOpacities[currentBrushId]
                ?: preferences.getBrushOpacity(currentBrushId, currentDescriptor.defaultOpacity))
                .coerceIn(0.1f, 1.0f)
        )
    }

    var lastBrushId by rememberSaveable { mutableIntStateOf(currentBrushId) }

    if (currentBrushId != lastBrushId) {
        // Sauvegarde de l'ancienne brosse
        brushSizes[lastBrushId] = radiusPx
        brushOpacities[lastBrushId] = opacity
        onBrushSizeChange(lastBrushId, radiusPx)
        onBrushOpacityChange(lastBrushId, opacity)

        // Chargement des réglages de la nouvelle brosse
        val newDesc = getBrushDescriptor(currentBrushId)
        val newSize = (brushSizes[currentBrushId]
            ?: preferences.getBrushSize(currentBrushId, newDesc.defaultSizePx))
            .coerceIn(newDesc.minSizePx, newDesc.maxSizePx)
        val newOpacity = (brushOpacities[currentBrushId]
            ?: preferences.getBrushOpacity(currentBrushId, newDesc.defaultOpacity))
            .coerceIn(0.1f, 1.0f)

        radiusPx = newSize
        opacity = newOpacity
        lastBrushId = currentBrushId
    }

    LaunchedEffect(currentBrushId, radiusPx) {
        brushSizes[currentBrushId] = radiusPx
        delay(200L)
        onBrushSizeChange(currentBrushId, radiusPx)
    }

    LaunchedEffect(currentBrushId, opacity) {
        brushOpacities[currentBrushId] = opacity
        delay(200L)
        onBrushOpacityChange(currentBrushId, opacity)
    }

    var selectedColor by rememberSaveable {
        mutableIntStateOf(preferences.recentColors.firstOrNull() ?: 0xFF1E1E20.toInt())
    }
    var previousColor by rememberSaveable { mutableIntStateOf(selectedColor) }
    var activePopover by remember { mutableStateOf(ActivePopover.NONE) }
    // Fondu des barres : piloté hors composition, lu seulement en phase de dessin (voir ChromeFade).
    val chromeFade = remember { ChromeFade() }
    // Trait en cours : lu seulement par [DrawingRefresh].
    val strokeDrawing = remember { mutableStateOf(false) }
    var isExiting by remember { mutableStateOf(false) }

    var promptBanner by rememberSaveable(docDir) { mutableStateOf(initialPromptBanner) }
    var toastMessage by remember { mutableStateOf<String?>(null) }
    var toastNonce by remember { mutableIntStateOf(0) }
    val msgViewReset = stringResource(R.string.toast_view_reset)
    val msgStylusDetected = stringResource(R.string.toast_stylus_detected)
    val msgFreeSketchDone = stringResource(R.string.toast_free_sketch_done)

    fun showToast(text: String) {
        toastMessage = text
        toastNonce++
    }

    LaunchedEffect(toastNonce) {
        if (toastMessage != null) {
            delay(1300L)
            toastMessage = null
        }
    }

    // ---- Atelier ----
    var paperArgb by rememberSaveable(docDir) { mutableIntStateOf(feuillet.meta.paperColorArgb) }
    var display by rememberSaveable(docDir, stateSaver = displaySaver) {
        mutableStateOf(DisplayOptions(gridType = feuillet.meta.gridType.engineCode))
    }
    var fillActive by rememberSaveable { mutableStateOf(false) }
    var fillTolerance by rememberSaveable { mutableFloatStateOf(0.15f) }
    var fillGap by rememberSaveable { mutableIntStateOf(0) }
    var fillRefAll by rememberSaveable { mutableStateOf(false) }
    var historyOpen by rememberSaveable { mutableStateOf(false) }
    var showAboutDialog by rememberSaveable { mutableStateOf(false) }
    var sheetReady by remember(docDir) { mutableStateOf(false) }
    var sizeDragging by remember { mutableStateOf(false) }
    var opacityDragging by remember { mutableStateOf(false) }
    LaunchedEffect(docDir) {
        delay(600L)
        sheetReady = true
    }
    var historyTick by remember { mutableIntStateOf(0) }
    var pickerActive by remember { mutableStateOf(false) }
    var pickerX by remember { mutableFloatStateOf(0f) }
    var pickerY by remember { mutableFloatStateOf(0f) }
    var pickerTick by remember { mutableIntStateOf(0) }
    var rootSize by remember { mutableStateOf(IntSize.Zero) }
    val msgNotAvailable = stringResource(R.string.msg_not_available)

    var savedPanX by rememberSaveable(docDir) { mutableFloatStateOf(0f) }
    var savedPanY by rememberSaveable(docDir) { mutableFloatStateOf(0f) }
    var savedZoom by rememberSaveable(docDir) { mutableFloatStateOf(1f) }
    var savedRotation by rememberSaveable(docDir) { mutableFloatStateOf(0f) }
    var hasSavedTransform by rememberSaveable(docDir) { mutableStateOf(false) }

    // Vue persistée dans meta.json (lue sur disque : l'entrée de bibliothèque peut être périmée).
    val libraryRepo = remember(context) { LibraryRepository(context.filesDir) }
    val initialView = remember(docDir) {
        ViewRestore.choose(
            instance = if (hasSavedTransform) {
                ViewTransform(panX = savedPanX, panY = savedPanY, zoom = savedZoom, rotationRad = savedRotation)
            } else {
                null
            },
            persisted = libraryRepo.readFeuilletMeta(feuillet.dir).view,
        )
    }
    // Écritures sur un scope IO propre : elles doivent survivre à la sortie de l'écran.
    val ioScope = remember { CoroutineScope(SupervisorJob() + Dispatchers.IO) }
    var viewSaveTick by remember(docDir) { mutableIntStateOf(0) }
    val latestView = remember(docDir) { arrayOfNulls<SavedView>(1) }
    fun flushView() {
        val v = latestView[0] ?: return
        latestView[0] = null
        val dir = feuillet.dir
        ioScope.launch { runCatching { libraryRepo.saveFeuilletView(dir, v) } }
    }

    val canvasView = remember(docDir) {
        EsquisseCanvasView(
            context = context,
            documentDir = docDir,
            requestedCanvasWidth = feuillet.meta.widthPx,
            requestedCanvasHeight = feuillet.meta.heightPx,
            initialTransform = initialView.transform,
            hasRestoredTransform = initialView.restored,
            restoredViewWidth = initialView.savedViewWidth,
            restoredViewHeight = initialView.savedViewHeight,
            onHistoryChanged = { u, r ->
                canUndo = u
                canRedo = r
                historyTick++
            },
            onHistoryActionConfirmed = { _ ->
                // Retour haptique seul : la bulle « Annulé / Rétabli » était superflue (retour de test).
                haptic.pulseClick()
            },
            onTransformChanged = { t ->
                savedPanX = t.panX
                savedPanY = t.panY
                savedZoom = t.zoom
                savedRotation = t.rotationRad
                hasSavedTransform = true
                latestView[0] = SavedView.of(t, rootSize.width, rootSize.height)
                viewSaveTick++
            },
            onViewReset = {
                haptic.pulseClick()
                showToast(msgViewReset)
            },
            onStrokeDrawingChanged = { drawing ->
                strokeDrawing.value = drawing
                scope.launch { chromeFade.setDrawing(drawing) }
                if (drawing) {
                    activePopover = ActivePopover.NONE
                }
            },
            onGestureEvent = { event ->
                onGestureEvent(event)
                if (event == GestureEvent.StylusDetected && !preferences.stylusAutoDetected) {
                    onStylusAutoDetected()
                    showToast(msgStylusDetected)
                }
            },
            onFirstFrameRendered = {
                sheetReady = true
                onFirstFrameRendered()
            },
        )
    }

    canvasView.brushType = if (isEraserSelected && !isFreeSketch) {
        EsquisseConstants.BRUSH_ERASER
    } else {
        activeBrush
    }
    canvasView.brushRadiusPx = radiusPx
    canvasView.brushOpacity = opacity
    canvasView.brushColorArgb = selectedColor
    canvasView.stylusOnly = preferences.stylusOnlyMode
    canvasView.palmThresholdMm = preferences.palmThresholdMm
    canvasView.allowUndoRedoGestures = !isFreeSketch
    canvasView.allowQuickPinchReset = preferences.quickPinchReset
    canvasView.pressureCurve = preferences.pressureCurve

    // Écriture regroupée : 500 ms après la dernière transformation (et à ON_STOP / sortie).
    LaunchedEffect(viewSaveTick) {
        if (viewSaveTick == 0) return@LaunchedEffect
        delay(500L)
        flushView()
    }

    val controller = remember(canvasView) { AtelierController(canvasView, context, feuillet, sheetOps) }
    controller.onMessage = { showToast(it) }
    // Sélection et transformation : l'état vit avec la vue, donc il est vidé quand on change de feuillet.
    val selection = remember(canvasView) { SelectionController(canvasView, context, controller) }
    canvasView.selectionHost = selection
    selection.onMessage = { showToast(it) }
    selection.onFreeScale = { haptic.pulseClick() }
    // Lecture pour que l'écran se recompose quand la sélection change (conseil affiché tant qu'il n'y en a pas).
    val selectionVersion = selection.modelVersion
    controller.onOpenSheet = { sheet ->
        selection.commitIfTransforming()
        canvasView.checkpoint()
        canvasView.captureThumbnail(maxSide = 512) { bmp ->
            if (bmp != null) {
                scope.launch(Dispatchers.IO) {
                    ThumbnailService.saveThumbnailBitmap(feuillet.thumbFile, bmp)
                    bmp.recycle()
                }
            }
            onOpenFeuillet(sheet)
        }
    }
    canvasView.fillTool = fillActive && !isFreeSketch
    val fillSettings = FillSettings(fillTolerance, fillGap, fillRefAll)
    val currentFill = rememberUpdatedState(fillSettings)
    val currentQuickShape = rememberUpdatedState(preferences.quickShape)
    val currentColor = rememberUpdatedState(selectedColor)
    canvasView.onFillTap = { cx, cy -> controller.fillAt(cx, cy, currentColor.value, currentFill.value) }
    canvasView.onShapeHeld = { if (currentQuickShape.value) haptic.pulseClick() }
    canvasView.onPickerChanged = { active, x, y ->
        pickerActive = active
        pickerX = x
        pickerY = y
        pickerTick++
        if (active) activePopover = ActivePopover.NONE
    }
    canvasView.onColorPicked = { argb, rc ->
        if (argb != null) {
            previousColor = selectedColor
            selectedColor = argb
            isEraserSelected = false
            onCommitColor(argb)
            haptic.pulseClick()
        } else if (rc == EsquisseConstants.ES_ERR_UNSUPPORTED) {
            showToast(msgNotAvailable)
        }
    }

    LaunchedEffect(controller) {
        controller.install(display, paperArgb, preferences.stringPullDp, preferences.quickShape, preferences.stabilizationPct)
    }
    LaunchedEffect(preferences.stringPullDp, preferences.quickShape, preferences.stabilizationPct) {
        controller.setInputOptions(preferences.stringPullDp, preferences.quickShape, preferences.stabilizationPct)
    }
    LaunchedEffect(preferences.shadingMode, preferences.shadingAngleDeg) {
        controller.setShading(preferences.shadingMode, preferences.shadingAngleDeg)
    }
    // Miniatures et nombre d'étapes : rafraîchis après un trait, au calme, seulement si l'Atelier est visible.
    // historyTick est lu par snapshotFlow : la fin d'un trait ne recompose plus l'écran.
    LaunchedEffect(activePopover, historyOpen) {
        snapshotFlow { historyTick }.collectLatest {
            if (activePopover == ActivePopover.ATELIER || historyOpen) {
                delay(350L)
                controller.refreshLayers(withThumbs = activePopover == ActivePopover.ATELIER)
            }
        }
    }

    var pendingPhotoExtract by remember { mutableStateOf(false) }
    val photoPicker = rememberLauncherForActivityResult(ActivityResultContracts.PickVisualMedia()) { uri ->
        val extract = pendingPhotoExtract
        if (uri != null) controller.importPhoto(uri, extract)
    }
    val documentPicker = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        if (uri != null) controller.importDocument(uri, scope)
    }
    val pdfSaver = rememberLauncherForActivityResult(ActivityResultContracts.CreateDocument("application/pdf")) { uri ->
        if (uri != null) controller.exportPdf(uri, carnetTitle, scope)
    }
    val journalSaver = rememberLauncherForActivityResult(ActivityResultContracts.CreateDocument("application/octet-stream")) { uri ->
        if (uri != null) controller.archiveJournal(uri, scope)
    }

    // --- Palettes personnelles ---
    val userPalettesStore = remember(context) { UserPalettesStore(File(context.filesDir, "palettes.json")) }
    var userPalettes by remember { mutableStateOf<List<UserPalette>>(emptyList()) }
    var deletedPalette by remember { mutableStateOf<Pair<UserPalette, Int>?>(null) }
    var pendingExportPaletteId by remember { mutableStateOf<String?>(null) }
    val msgPaletteEmptyDrawing = stringResource(R.string.palette_empty_drawing)
    val msgPaletteUnreadable = stringResource(R.string.palette_unreadable)
    val msgPaletteDrawingName = stringResource(R.string.palette_drawing_name)

    LaunchedEffect(userPalettesStore) {
        userPalettes = withContext(Dispatchers.IO) {
            runCatching { userPalettesStore.load() }.getOrDefault(emptyList())
        }
    }
    LaunchedEffect(deletedPalette) {
        if (deletedPalette != null) {
            delay(5000L)
            deletedPalette = null
        }
    }

    fun mutatePalettes(block: () -> List<UserPalette>) {
        scope.launch {
            runCatching {
                withContext(Dispatchers.IO) { block() }
            }.onSuccess { updated ->
                userPalettes = updated
            }.onFailure { err ->
                showToast(err.localizedMessage ?: msgPaletteUnreadable)
            }
        }
    }

    val gplImporter = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        if (uri == null) return@rememberLauncherForActivityResult
        scope.launch {
            val parsed = withContext(Dispatchers.IO) {
                runCatching {
                    context.contentResolver.openInputStream(uri)?.use { stream ->
                        GplPalette.parse(stream.bufferedReader(Charsets.UTF_8).readLines())
                    }
                }.getOrNull()
            }
            if (parsed == null || parsed.entries.isEmpty()) {
                showToast(msgPaletteUnreadable)
                return@launch
            }
            mutatePalettes {
                userPalettesStore.createWithColors(parsed.name, parsed.entries.map { it.argb })
            }
        }
    }

    val gplExporter = rememberLauncherForActivityResult(ActivityResultContracts.CreateDocument("text/plain")) { uri ->
        val exportId = pendingExportPaletteId
        pendingExportPaletteId = null
        if (uri == null || exportId == null) return@rememberLauncherForActivityResult
        val palette = userPalettes.find { it.id == exportId }
            ?: return@rememberLauncherForActivityResult
        val entries = palette.colors.map { argb ->
            val r = (argb shr 16) and 0xFF
            val g = (argb shr 8) and 0xFF
            val b = argb and 0xFF
            val hex = String.format(Locale.ROOT, "#%02X%02X%02X", r, g, b)
            GplPalette.GplEntry(r = r, g = g, b = b, name = hex)
        }
        val gpl = GplPalette(name = palette.name, columns = 0, entries = entries)
        scope.launch {
            runCatching {
                withContext(Dispatchers.IO) {
                    context.contentResolver.openOutputStream(uri)?.use { out ->
                        out.write(GplPalette.format(gpl).toByteArray(Charsets.UTF_8))
                    }
                }
            }.onFailure { err ->
                showToast(err.localizedMessage ?: msgPaletteUnreadable)
            }
        }
    }

    val paletteActions = UserPaletteActions(
        onCreate = {
            val defaultName = context.getString(R.string.palette_default_name, userPalettes.size + 1)
            mutatePalettes { userPalettesStore.create(defaultName) }
        },
        onRename = { id, name ->
            mutatePalettes { userPalettesStore.rename(id, name) }
        },
        onDelete = { id ->
            val idx = userPalettes.indexOfFirst { it.id == id }
            if (idx >= 0) {
                deletedPalette = userPalettes[idx] to idx
            }
            mutatePalettes { userPalettesStore.delete(id) }
        },
        onAddColor = { id, argb ->
            mutatePalettes { userPalettesStore.addColor(id, argb) }
        },
        onRemoveColor = { id, index ->
            mutatePalettes { userPalettesStore.removeColor(id, index) }
        },
        onMoveColor = { id, from, to ->
            mutatePalettes { userPalettesStore.moveColor(id, from, to) }
        },
        onFromDrawing = {
            canvasView.captureThumbnail(256) { bmp ->
                if (bmp == null || bmp.width <= 0 || bmp.height <= 0) {
                    showToast(msgPaletteEmptyDrawing)
                    return@captureThumbnail
                }
                val w = bmp.width
                val h = bmp.height
                scope.launch {
                    val colors = withContext(Dispatchers.Default) {
                        val pixels = IntArray(w * h)
                        bmp.getPixels(pixels, 0, w, 0, 0, w, h)
                        val bytes = ByteArray(w * h * 4)
                        for (i in pixels.indices) {
                            val p = pixels[i]
                            val off = i * 4
                            bytes[off] = ((p shr 16) and 0xFF).toByte()
                            bytes[off + 1] = ((p shr 8) and 0xFF).toByte()
                            bytes[off + 2] = (p and 0xFF).toByte()
                            bytes[off + 3] = ((p ushr 24) and 0xFF).toByte()
                        }
                        dominantColors(bytes, w, h, 12)
                    }
                    if (colors.isEmpty()) {
                        showToast(msgPaletteEmptyDrawing)
                        return@launch
                    }
                    mutatePalettes {
                        userPalettesStore.createWithColors(msgPaletteDrawingName, colors)
                    }
                }
            }
        },
        onImportGpl = { gplImporter.launch(arrayOf("*/*")) },
        onExportGpl = { id ->
            val palette = userPalettes.find { it.id == id } ?: return@UserPaletteActions
            pendingExportPaletteId = id
            gplExporter.launch("${palette.name}.gpl")
        },
        onUndoDelete = {
            val pending = deletedPalette ?: return@UserPaletteActions
            deletedPalette = null
            mutatePalettes { userPalettesStore.restore(pending.first, pending.second) }
        },
    )
    // --- Image de référence flottante (évolution 3) : jamais un calque, ni export, ni journal, ni timelapse ---
    var referenceState by remember(docDir) { mutableStateOf(feuillet.meta.reference) }
    var referenceBitmap by remember(docDir) { mutableStateOf<android.graphics.Bitmap?>(null) }
    // Référence fermée, encore récupérable quelques secondes (message annulable).
    var referenceRemoved by remember(docDir) { mutableStateOf<fr.pilmil.esquisse.reference.ReferenceState?>(null) }
    val msgReferenceError = stringResource(R.string.reference_error)
    fun persistReference(s: fr.pilmil.esquisse.reference.ReferenceState?) {
        val dir = feuillet.dir
        ioScope.launch { runCatching { libraryRepo.saveFeuilletReference(dir, s) } }
    }
    val referencePicker = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        if (uri == null) return@rememberLauncherForActivityResult
        scope.launch {
            val dir = feuillet.dir
            val imported = withContext(Dispatchers.IO) {
                fr.pilmil.esquisse.reference.ReferenceImageStore.import(context, uri, dir)
            }
            if (imported == null) {
                showToast(msgReferenceError)
                return@launch
            }
            referenceRemoved = null
            referenceBitmap = withContext(Dispatchers.IO) { fr.pilmil.esquisse.reference.ReferenceImageStore.load(dir) }
            val base = referenceState ?: fr.pilmil.esquisse.reference.ReferenceGeometry.defaultState(
                rightHanded = preferences.handedness == Handedness.RIGHT_HANDED,
                screenW = rootSize.width.toFloat(),
                screenH = rootSize.height.toFloat(),
                marginPx = 16f * context.resources.displayMetrics.density,
                topPx = 96f * context.resources.displayMetrics.density,
            )
            val next = base.copy(minimized = false, zoom = 1f, panX = 0f, panY = 0f).sanitized()
            referenceState = next
            persistReference(next)
        }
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
        onExportPdf = {
            activePopover = ActivePopover.NONE
            pdfSaver.launch("${feuillet.meta.title.ifBlank { "carnet" }}.pdf")
        },
        onExportTimelapse = {
            activePopover = ActivePopover.NONE
            controller.exportTimelapse(scope)
        },
        onArchiveJournal = {
            activePopover = ActivePopover.NONE
            journalSaver.launch(JournalArchiveFormat.fileName(feuillet.meta.title, System.currentTimeMillis()))
        },
        onToggleHistory = {
            historyOpen = !historyOpen
            activePopover = ActivePopover.NONE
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
            referencePicker.launch(arrayOf("image/*"))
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
    )

    var isStarted by remember { mutableStateOf(false) }

    // Image de référence : chargée au premier plan, libérée en arrière-plan (rechargée au retour).
    LaunchedEffect(docDir, isStarted, referenceState != null) {
        if (isStarted && referenceState != null) {
            if (referenceBitmap == null) {
                val dir = feuillet.dir
                referenceBitmap = withContext(Dispatchers.IO) { fr.pilmil.esquisse.reference.ReferenceImageStore.load(dir) }
                if (referenceBitmap == null) {
                    referenceState = null   // fichier absent ou illisible : pas de fenêtre vide
                }
            }
        } else {
            referenceBitmap = null
        }
    }
    // Fermeture annulable : le fichier n'est effacé qu'après le délai du message.
    LaunchedEffect(referenceRemoved) {
        if (referenceRemoved != null) {
            delay(REFERENCE_UNDO_MS)
            val dir = feuillet.dir
            withContext(Dispatchers.IO) { fr.pilmil.esquisse.reference.ReferenceImageStore.delete(dir) }
            referenceRemoved = null
        }
    }

    DisposableEffect(lifecycleOwner, canvasView) {
        onCanvasCreated(canvasView)
        val observer = LifecycleEventObserver { _, event ->
            when (event) {
                Lifecycle.Event.ON_START -> {
                    isStarted = true
                    canvasView.onHostStart()
                }
                Lifecycle.Event.ON_STOP -> {
                    isStarted = false
                    // Mise en arrière-plan pendant une transformation : on valide (rien ne se perd).
                    selection.commitIfTransforming()
                    flushView()
                    canvasView.onHostStop(feuillet.thumbFile)
                }
                else -> Unit
            }
        }
        lifecycleOwner.lifecycle.addObserver(observer)
        onDispose {
            lifecycleOwner.lifecycle.removeObserver(observer)
            onCanvasCreated(null)
            flushView()
            selection.commitIfTransforming()
            canvasView.releaseAll(feuillet.thumbFile)
        }
    }

    LaunchedEffect(isStarted, canvasView) {
        while (isStarted) {
            delay(30_000L)
            if (isStarted) {
                canvasView.checkpoint()
            }
        }
    }

    // Passage automatique vers l'étape 3 dès que les 3 gestes du bac à sable sont cochés
    LaunchedEffect(onboardingState.step, onboardingState.allGesturesCompleted) {
        if (onboardingState.step == OnboardingStep.SANDBOX && onboardingState.allGesturesCompleted) {
            delay(900L)
            onFinishSandbox()
        }
    }

    // Minuteur du mode Croquis libre
    LaunchedEffect(isFreeSketch) {
        if (!isFreeSketch) return@LaunchedEffect
        while (true) {
            delay(1000L)
            val current = freeSketchRemainingSec ?: break
            if (current <= 1) {
                freeSketchRemainingSec = null
                haptic.pulseWarning()
                showToast(msgFreeSketchDone)
                break
            } else {
                freeSketchRemainingSec = current - 1
            }
        }
    }

    fun exitToGallery() {
        if (isExiting) return
        isExiting = true
        onStartExitToGallery()
        activePopover = ActivePopover.NONE
        selection.commitIfTransforming()
        canvasView.checkpoint()
        canvasView.captureThumbnail(maxSide = 512) { bmp ->
            onBackToGallery(bmp)
        }
    }

    BackHandler(enabled = !isFreeSketch) {
        if (activePopover != ActivePopover.NONE) {
            activePopover = ActivePopover.NONE
        } else if (selection.transforming) {
            selection.commitTransform()
        } else if (selection.active) {
            selection.finish()
        } else {
            exitToGallery()
        }
    }

    // Une transformation commence : le popover ouvert se ferme (la pilule et ses outils sont retirés).
    LaunchedEffect(selection.transforming) {
        if (selection.transforming) activePopover = ActivePopover.NONE
    }

    // Badge « Dans la sélection » : visible quand l'outil de dessin est revenu et qu'une sélection limite les traits.
    val badgeVisible = !isFreeSketch && !selection.transforming && !selection.active &&
        selectionVersion >= 0 && selection.model.hasSelection
    val statusTop = if (badgeVisible) 124.dp else 80.dp

    val currentViewTransform = ViewTransform(
        panX = savedPanX,
        panY = savedPanY,
        zoom = savedZoom,
        rotationRad = savedRotation,
    )

    Box(
        modifier = Modifier
            .fillMaxSize()
            .onSizeChanged { rootSize = it }
            .background(EsquisseColors.StudioWorkspaceBg),
    ) {
        CanvasSurface(
            view = canvasView,
            modifier = Modifier.fillMaxSize(),
        )

        // Axes de symétrie en surimpression (hors document)
        if (!isFreeSketch) {
            SymmetryOverlay(
                display = display,
                transform = currentViewTransform,
                canvasW = canvasView.canvasWidthPx,
                canvasH = canvasView.canvasHeightPx,
                onCenterChange = { x, y ->
                    val next = display.withCenter(x, y, canvasView.canvasWidthPx, canvasView.canvasHeightPx)
                    display = next
                    controller.applyDisplay(next)
                },
            )
        }

        // Sélection : fourmis, tracé du lasso, cadre et poignées de transformation (hors document)
        // Les fourmis restent affichées tant qu'une sélection existe, même quand l'outil de dessin est revenu.
        if (!isFreeSketch && (selection.active || selection.transforming || selection.model.hasSelection)) {
            SelectionOverlay(
                controller = selection,
                transform = currentViewTransform,
                mirror = display.mirror,
                canvasW = canvasView.canvasWidthPx,
                canvasH = canvasView.canvasHeightPx,
            )
        }

        // Amorce « Briser la glace » en surimpression Compose (hors document)
        if (onboardingState.icebreakerActive) {
            IcebreakerComposeOverlay(
                canvasWidth = feuillet.meta.widthPx.takeIf { it > 0 } ?: 1200,
                canvasHeight = feuillet.meta.heightPx.takeIf { it > 0 } ?: 1920,
                viewTransform = currentViewTransform,
                onDismiss = onDismissIcebreaker,
            )
        }

        if (canvasView.useDrawingRefresh) DrawingRefresh { strokeDrawing.value }

        SheetOpeningVeil(visible = !appSplashVisible && !sheetReady, paperColorArgb = paperArgb)

        // Voile sous la barre d'état : ses icônes claires restent lisibles quand le papier passe dessous.
        Box(
            modifier = Modifier
                .align(Alignment.TopCenter)
                .fillMaxWidth()
                .windowInsetsTopHeight(WindowInsets.statusBars)
                .background(EsquisseColors.StudioFloatingBg),
        )

        // Image de référence flottante : au-dessus de la toile, sous les barres et les popovers.
        val refState = referenceState
        if (refState != null) {
            ReferenceOverlay(
                bitmap = referenceBitmap,
                state = refState,
                screenW = rootSize.width.toFloat(),
                screenH = rootSize.height.toFloat(),
                drawingFade = { chromeFade.alpha.value },
                onCommit = { s ->
                    referenceState = s
                    persistReference(s)
                },
                onColorPicked = { argb ->
                    previousColor = selectedColor
                    selectedColor = argb
                    isEraserSelected = false
                    onCommitColor(argb)
                    haptic.pulseClick()
                },
                onClose = {
                    referenceRemoved = refState
                    referenceState = null
                    persistReference(null)
                },
            )
        }

        // Interface normale (masquée pendant le mode Croquis libre)
        if (!isFreeSketch) {
            // Pendant une transformation, seule la barre de transformation reste : les outils de dessin sont refusés.
            if (!selection.transforming) {
                if (activePopover != ActivePopover.NONE) {
                    Box(
                        modifier = Modifier
                            .fillMaxSize()
                            .pointerInput(activePopover) {
                                detectTapGestures { activePopover = ActivePopover.NONE }
                            },
                    )
                }
                Column(
                    horizontalAlignment = Alignment.CenterHorizontally,
                    modifier = Modifier
                        .align(Alignment.TopCenter)
                        .statusBarsPadding()
                        .padding(top = 10.dp, start = 12.dp, end = 12.dp)
                        .chromeAlpha(chromeFade),
                ) {
                    // Pilule supérieure complète (`specs/design-system.md` §2)
                    Surface(
                        color = EsquisseColors.StudioFloatingBg,
                        shape = RoundedCornerShape(24.dp),
                        modifier = Modifier.border(
                            1.dp,
                            EsquisseColors.StudioBorder,
                            RoundedCornerShape(24.dp),
                        ),
                    ) {
                        Row(
                            verticalAlignment = Alignment.CenterVertically,
                            horizontalArrangement = Arrangement.spacedBy(PilmilSpacing.xs),
                            modifier = Modifier.padding(horizontal = 8.dp, vertical = 4.dp),
                        ) {
                            IconButton(
                                onClick = { exitToGallery() },
                                enabled = !isExiting,
                                modifier = Modifier.size(48.dp),
                            ) {
                                Icon(
                                    imageVector = Icons.AutoMirrored.Filled.ArrowBack,
                                    contentDescription = stringResource(R.string.action_back_gallery),
                                    tint = EsquisseColors.StudioPaperDefault,
                                )
                            }

                            // Brosses (ouvre le popover avec les 7 brosses)
                            ToolButton(
                                selected = !isEraserSelected || activePopover == ActivePopover.BRUSHES,
                                contentDescription = stringResource(R.string.tool_brushes_menu),
                                onClick = {
                                    if (isEraserSelected) {
                                        isEraserSelected = false
                                    }
                                    activePopover = if (activePopover == ActivePopover.BRUSHES) {
                                        ActivePopover.NONE
                                    } else {
                                        ActivePopover.BRUSHES
                                    }
                                    haptic.pulseClick()
                                },
                            ) { tint ->
                                ToolIcon(brushId = activeBrush, tint = tint)
                            }

                            // Gomme
                            ToolButton(
                                selected = isEraserSelected,
                                contentDescription = stringResource(R.string.tool_eraser),
                                onClick = {
                                    isEraserSelected = true
                                    activePopover = ActivePopover.NONE
                                    haptic.pulseClick()
                                },
                            ) { tint ->
                                ToolIcon(brushId = EsquisseConstants.BRUSH_ERASER, tint = tint)
                            }

                            // Couleur active
                            val colorDesc = stringResource(R.string.color_swatch)
                            Box(
                                contentAlignment = Alignment.Center,
                                modifier = Modifier
                                    .size(48.dp)
                                    .clip(CircleShape)
                                    .clickable(role = Role.Button) {
                                        activePopover = if (activePopover == ActivePopover.COLOR) {
                                            ActivePopover.NONE
                                        } else {
                                            ActivePopover.COLOR
                                        }
                                        haptic.pulseClick()
                                    }
                                    .semantics { contentDescription = colorDesc },
                            ) {
                                Box(
                                    modifier = Modifier
                                        .size(28.dp)
                                        .clip(CircleShape)
                                        .background(Color(selectedColor))
                                        .border(
                                            width = if (activePopover == ActivePopover.COLOR) 2.5.dp else 1.5.dp,
                                            color = if (activePopover == ActivePopover.COLOR) {
                                                EsquisseColors.StudioAccent
                                            } else {
                                                EsquisseColors.StudioPaperDefault
                                            },
                                            shape = CircleShape,
                                        ),
                                )
                            }

                            // Annuler / Rétablir
                            IconButton(
                                onClick = { canvasView.undo() },
                                enabled = canUndo,
                                modifier = Modifier.size(48.dp),
                            ) {
                                Icon(
                                    imageVector = Icons.AutoMirrored.Filled.Undo,
                                    contentDescription = stringResource(R.string.action_undo),
                                    tint = if (canUndo) EsquisseColors.StudioPaperDefault else Color.Gray,
                                )
                            }
                            IconButton(
                                onClick = { canvasView.redo() },
                                enabled = canRedo,
                                modifier = Modifier.size(48.dp),
                            ) {
                                Icon(
                                    imageVector = Icons.AutoMirrored.Filled.Redo,
                                    contentDescription = stringResource(R.string.action_redo),
                                    tint = if (canRedo) EsquisseColors.StudioPaperDefault else Color.Gray,
                                )
                            }

                            // Atelier
                            ToolButton(
                                selected = activePopover == ActivePopover.ATELIER,
                                contentDescription = stringResource(R.string.atelier_button_cd),
                                onClick = {
                                    activePopover = if (activePopover == ActivePopover.ATELIER) {
                                        ActivePopover.NONE
                                    } else {
                                        ActivePopover.ATELIER
                                    }
                                    haptic.pulseClick()
                                },
                            ) { tint ->
                                Icon(
                                    imageVector = Icons.Default.Tune,
                                    contentDescription = null,
                                    tint = tint,
                                )
                            }
                        }
                    }

                    if (badgeVisible) {
                        Spacer(modifier = Modifier.height(PilmilSpacing.sm))
                        SelectionBadge(onClear = { selection.deselect() })
                    }

                    // Popovers ancrés sous la pilule
                    AnimatedContent(
                        targetState = activePopover,
                        transitionSpec = {
                            (fadeIn(tween(140)) + scaleIn(
                                initialScale = 0.96f,
                                transformOrigin = TransformOrigin(0.5f, 0f),
                                animationSpec = tween(140),
                            )) togetherWith fadeOut(tween(100))
                        },
                        label = "popover",
                    ) { popover ->
                        when (popover) {
                            ActivePopover.BRUSHES -> {
                                Column {
                                    Spacer(modifier = Modifier.height(PilmilSpacing.sm))
                                    BrushPopover(
                                        selectedBrushId = activeBrush,
                                        isEraserActive = isEraserSelected,
                                        previewColorArgb = selectedColor,
                                        onSelectBrush = { brushId ->
                                            activeBrush = brushId
                                            isEraserSelected = false
                                            activePopover = ActivePopover.NONE
                                            haptic.pulseClick()
                                        },
                                    )
                                }
                            }
                            ActivePopover.COLOR -> {
                                Column {
                                    Spacer(modifier = Modifier.height(PilmilSpacing.sm))
                                    ColorPopover(
                                        currentColorArgb = selectedColor,
                                        previousColorArgb = previousColor,
                                        recentColors = preferences.recentColors,
                                        onColorPreview = { argb ->
                                            selectedColor = argb
                                            isEraserSelected = false
                                        },
                                        onColorCommitted = { argb ->
                                            if (argb != selectedColor) {
                                                previousColor = selectedColor
                                            }
                                            selectedColor = argb
                                            isEraserSelected = false
                                            onCommitColor(argb)
                                            haptic.pulseClick()
                                        },
                                        userPalettes = userPalettes,
                                        paletteActions = paletteActions,
                                        hasDeletedPaletteToUndo = deletedPalette != null,
                                    )
                                }
                            }
                            ActivePopover.ATELIER -> {
                                Column {
                                    Spacer(modifier = Modifier.height(PilmilSpacing.sm))
                                    AtelierPopover(
                                        controller = controller,
                                        paperArgb = paperArgb,
                                        onPaperChange = { argb ->
                                            paperArgb = argb
                                            controller.setPaper(argb)
                                            onFeuilletStyleChanged(argb, GridType.fromCode(display.gridType))
                                        },
                                        fillActive = fillActive,
                                        fillSettings = fillSettings,
                                        selectionActive = selection.active,
                                        onFillActive = {
                                            fillActive = it
                                            if (it) {
                                                selection.finish()
                                                activePopover = ActivePopover.NONE
                                            }
                                        },
                                        onFillSettings = { f ->
                                            fillTolerance = f.tolerance
                                            fillGap = f.gapPx
                                            fillRefAll = f.referenceAll
                                        },
                                        historyOpen = historyOpen,
                                        actions = atelierActions,
                                        onOpenSettings = { activePopover = ActivePopover.SETTINGS },
                                    )
                                }
                            }
                            ActivePopover.SETTINGS -> {
                                Column {
                                    Spacer(modifier = Modifier.height(PilmilSpacing.sm))
                                    SettingsPopover(
                                        stylusOnlyMode = preferences.stylusOnlyMode,
                                        palmThresholdMm = preferences.palmThresholdMm,
                                        handedness = preferences.handedness,
                                        stringPullDp = preferences.stringPullDp,
                                        quickShape = preferences.quickShape,
                                        stabilizationPct = preferences.stabilizationPct,
                                        quickPinchReset = preferences.quickPinchReset,
                                        shadingMode = preferences.shadingMode,
                                        shadingAngleDeg = preferences.shadingAngleDeg,
                                        pressureCurve = preferences.pressureCurve,
                                        onToggleStylusOnly = onToggleStylusOnly,
                                        onPalmThresholdChange = onPalmThresholdChange,
                                        onChangeHandedness = onChangeHandedness,
                                        onStringPullChange = onStringPullChange,
                                        onQuickShapeChange = onQuickShapeChange,
                                        onStabilizationChange = onStabilizationChange,
                                        onQuickPinchResetChange = onQuickPinchResetChange,
                                        onShadingModeChange = onShadingModeChange,
                                        onShadingAngleChange = onShadingAngleChange,
                                        onPressureCurveChange = onPressureCurveChange,
                                        onReplayGestures = {
                                            activePopover = ActivePopover.NONE
                                            onReplayGestures()
                                        },
                                        onShowAbout = {
                                            activePopover = ActivePopover.NONE
                                            showAboutDialog = true
                                        },
                                    )
                                }
                            }
                            ActivePopover.NONE -> Unit
                        }
                    }

                    // Pastilles du bac à sable (étape 2 de l'onboarding ou Aide → Gestes)
                    if (onboardingState.step == OnboardingStep.SANDBOX && activePopover == ActivePopover.NONE) {
                        Spacer(modifier = Modifier.height(PilmilSpacing.sm))
                        SandboxPillsOverlay(
                            state = onboardingState,
                            onFinish = onFinishSandbox,
                        )
                    }
                }

                // Curseurs latéraux (gauche pour droitier, droite pour gaucher)
                val sliderAlignment = if (preferences.handedness == Handedness.RIGHT_HANDED) {
                    Alignment.CenterStart
                } else {
                    Alignment.CenterEnd
                }
                Surface(
                    color = EsquisseColors.StudioFloatingBg,
                    shape = RoundedCornerShape(18.dp),
                    modifier = Modifier
                        .align(sliderAlignment)
                        .padding(horizontal = 10.dp)
                        .chromeAlpha(chromeFade)
                        .border(1.dp, EsquisseColors.StudioBorder, RoundedCornerShape(18.dp)),
                ) {
                    Column(
                        horizontalAlignment = Alignment.CenterHorizontally,
                        modifier = Modifier.padding(vertical = 12.dp, horizontal = 4.dp),
                    ) {
                        Text(
                            text = "${radiusPx.roundToInt()}",
                            color = EsquisseColors.StudioPaperDefault,
                            fontSize = 11.sp,
                        )
                        Spacer(modifier = Modifier.height(4.dp))
                        VerticalTrackSlider(
                            value = radiusPx,
                            valueRange = currentDescriptor.minSizePx..currentDescriptor.maxSizePx,
                            stepForHaptic = max(1f, (currentDescriptor.maxSizePx - currentDescriptor.minSizePx) / 16f),
                            label = stringResource(R.string.slider_size),
                            haptic = haptic,
                            fractionToValue = { f ->
                                BrushSizeScale.fractionToSize(
                                    f,
                                    currentDescriptor.minSizePx,
                                    currentDescriptor.maxSizePx,
                                )
                            },
                            valueToFraction = { v ->
                                BrushSizeScale.sizeToFraction(
                                    v,
                                    currentDescriptor.minSizePx,
                                    currentDescriptor.maxSizePx,
                                )
                            },
                            onValueChange = { radiusPx = it },
                            onDragActiveChange = { sizeDragging = it },
                        )
                        Spacer(modifier = Modifier.height(14.dp))
                        Text(
                            text = "${(opacity * 100).toInt()}%",
                            color = EsquisseColors.StudioPaperDefault,
                            fontSize = 11.sp,
                        )
                        Spacer(modifier = Modifier.height(4.dp))
                        VerticalTrackSlider(
                            value = opacity,
                            valueRange = 0.1f..1.0f,
                            stepForHaptic = 0.1f,
                            label = stringResource(R.string.slider_opacity),
                            haptic = haptic,
                            onValueChange = { opacity = it },
                            onDragActiveChange = { opacityDragging = it },
                        )
                    }
                }

                // Bulle d'aperçu en direct (taille au zoom courant + opacité) pendant le glissement d'un curseur
                AnimatedVisibility(
                    visible = sizeDragging || opacityDragging,
                    enter = fadeIn(tween(90)) + scaleIn(initialScale = 0.94f, animationSpec = tween(90)),
                    exit = fadeOut(tween(180)),
                    modifier = Modifier.align(Alignment.Center),
                ) {
                    BrushPreviewBubble(
                        radiusPx = radiusPx,
                        zoom = currentViewTransform.zoom,
                        opacity = opacity,
                        colorArgb = selectedColor,
                        paperArgb = paperArgb,
                        isEraser = isEraserSelected,
                    )
                }
            }

            // Consigne d'amorce issue du dé (si ouverte avec une amorce)
            promptBanner?.let { bannerText ->
                if (!onboardingState.icebreakerActive && !selection.active) {
                    Surface(
                        color = EsquisseColors.StudioFloatingBg,
                        shape = RoundedCornerShape(18.dp),
                        modifier = Modifier
                            .align(Alignment.BottomCenter)
                            .navigationBarsPadding()
                            .padding(bottom = 14.dp, start = 20.dp, end = 20.dp)
                            .widthIn(max = 540.dp)
                            .chromeAlpha(chromeFade)
                            .border(1.dp, EsquisseColors.StudioBorder, RoundedCornerShape(18.dp)),
                    ) {
                        Row(
                            verticalAlignment = Alignment.CenterVertically,
                            horizontalArrangement = Arrangement.spacedBy(8.dp),
                            modifier = Modifier.padding(start = 14.dp, end = 6.dp, top = 6.dp, bottom = 6.dp),
                        ) {
                            Text(
                                text = bannerText,
                                color = EsquisseColors.StudioPaperDefault,
                                fontSize = 12.sp,
                                modifier = Modifier.weight(1f, fill = false),
                            )
                            IconButton(
                                onClick = { promptBanner = null },
                                modifier = Modifier.size(36.dp),
                            ) {
                                Icon(
                                    imageVector = Icons.Default.Close,
                                    contentDescription = stringResource(R.string.action_close),
                                    tint = EsquisseColors.StudioMutedLight,
                                    modifier = Modifier.size(16.dp),
                                )
                            }
                        }
                    }
                }
            }
        } else {
            // Badge discret du minuteur en mode Croquis libre
            val remaining = freeSketchRemainingSec ?: 0
            val mm = remaining / 60
            val ss = remaining % 60
            val timeFormatted = String.format(Locale.ROOT, "%02d:%02d", mm, ss)
            Surface(
                color = EsquisseColors.StudioFloatingBg,
                shape = RoundedCornerShape(20.dp),
                modifier = Modifier
                    .align(Alignment.TopEnd)
                    .statusBarsPadding()
                    .padding(top = 12.dp, end = 14.dp)
                    .border(1.dp, EsquisseColors.StudioBorder, RoundedCornerShape(20.dp)),
            ) {
                Row(
                    verticalAlignment = Alignment.CenterVertically,
                    horizontalArrangement = Arrangement.spacedBy(6.dp),
                    modifier = Modifier.padding(start = 14.dp, end = 6.dp, top = 6.dp, bottom = 6.dp),
                ) {
                    Text(
                        text = timeFormatted,
                        color = EsquisseColors.StudioAccent,
                        fontSize = 14.sp,
                        fontWeight = FontWeight.SemiBold,
                    )
                    IconButton(
                        onClick = { freeSketchRemainingSec = null },
                        modifier = Modifier.size(32.dp),
                    ) {
                        Icon(
                            imageVector = Icons.Default.Close,
                            contentDescription = stringResource(R.string.free_sketch_stop),
                            tint = EsquisseColors.StudioMutedLight,
                            modifier = Modifier.size(16.dp),
                        )
                    }
                }
            }
        }

        // Loupe de la pipette
        if (pickerActive) {
            PickerLoupe(
                view = canvasView,
                tick = pickerTick,
                fingerX = pickerX,
                fingerY = pickerY,
                screenW = rootSize.width.toFloat(),
                screenH = rootSize.height.toFloat(),
                currentColor = selectedColor,
            )
        }

        // Frise d'historique escamotable
        if (historyOpen && !isFreeSketch) {
            HistoryStrip(
                controller = controller,
                onFork = { step -> historyOpen = false; controller.createVariant(step, scope) },
                onClose = { historyOpen = false },
                modifier = Modifier
                    .align(Alignment.BottomCenter)
                    .navigationBarsPadding()
                    .padding(bottom = 12.dp, start = 12.dp, end = 12.dp)
                    .chromeAlpha(chromeFade),
            )
        }

        // Barres d'actions de la sélection (en bas) : sélection ou transformation
        if (!isFreeSketch && selection.active) {
            val barModifier = Modifier
                .align(Alignment.BottomCenter)
                .navigationBarsPadding()
                .padding(bottom = 12.dp, start = 12.dp, end = 12.dp)
                .chromeAlpha(chromeFade)
            if (selection.transforming) {
                TransformBar(selection, barModifier)
            } else {
                SelectionBar(selection, barModifier)
            }
        }

        // Référence fermée : message annulable quelques secondes.
        val removedRef = referenceRemoved
        if (removedRef != null) {
            StatusPill(
                text = stringResource(R.string.reference_removed),
                actionLabel = stringResource(R.string.reference_undo),
                onAction = {
                    referenceRemoved = null
                    referenceState = removedRef
                    persistReference(removedRef)
                },
                modifier = Modifier.align(Alignment.BottomCenter).navigationBarsPadding().padding(bottom = 24.dp),
            )
        }

        // Travail en cours (importation, exports) ou outil de remplissage actif
        val busy = controller.busyLabel
        if (busy != null) {
            StatusPill(
                text = busy,
                actionLabel = stringResource(R.string.busy_cancel),
                onAction = { controller.cancelBusy() },
                modifier = Modifier.align(Alignment.TopCenter).statusBarsPadding().padding(top = statusTop),
            )
        } else if (fillActive && !isFreeSketch) {
            StatusPill(
                text = stringResource(R.string.fill_active_hint),
                actionLabel = stringResource(R.string.fill_stop),
                onAction = { fillActive = false },
                modifier = Modifier.align(Alignment.TopCenter).statusBarsPadding().padding(top = statusTop).chromeAlpha(chromeFade),
            )
        } else if (selection.active && !selection.transforming && !isFreeSketch &&
            selectionVersion >= 0 && !selection.model.hasSelection
        ) {
            StatusPill(
                text = stringResource(R.string.sel_hint),
                actionLabel = null,
                onAction = {},
                modifier = Modifier.align(Alignment.TopCenter).statusBarsPadding().padding(top = statusTop).chromeAlpha(chromeFade),
            )
        }

        // Étape 3 d'onboarding : choix Feuille vierge vs Briser la glace
        if (onboardingState.step == OnboardingStep.ICEBREAKER_CHOICE) {
            IcebreakerChoiceOverlay(
                onChooseBlank = onChooseBlankSheet,
                onChooseIcebreaker = onChooseIcebreaker,
            )
        }

        controller.pendingExport?.let { pending ->
            AlertDialog(
                onDismissRequest = { controller.discardExport() },
                title = { Text(stringResource(R.string.export_ready_title)) },
                text = { Text(stringResource(if (pending.mime.startsWith("video/")) R.string.export_ready_video else R.string.export_ready_image)) },
                confirmButton = {
                    TextButton(onClick = { controller.saveExport(scope) }) {
                        Text(stringResource(if (pending.mime.startsWith("video/")) R.string.export_save_videos else R.string.export_save_pictures))
                    }
                },
                dismissButton = {
                    Row {
                        TextButton(onClick = { controller.shareExport() }) { Text(stringResource(R.string.export_share)) }
                        TextButton(onClick = { controller.discardExport() }) { Text(stringResource(R.string.action_cancel)) }
                    }
                },
            )
        }

        if (showAboutDialog) {
            AboutDialog(onDismiss = { showAboutDialog = false })
        }

        // Toast discret lors des gestes invisibles
        AnimatedVisibility(
            visible = toastMessage != null,
            enter = fadeIn(),
            exit = fadeOut(),
            modifier = Modifier
                .align(Alignment.BottomCenter)
                .navigationBarsPadding()
                .padding(bottom = if (selection.active) 150.dp else 66.dp),
        ) {
            toastMessage?.let { text ->
                Surface(
                    color = EsquisseColors.StudioFloatingBg,
                    shape = RoundedCornerShape(18.dp),
                    modifier = Modifier.border(
                        1.dp,
                        EsquisseColors.StudioBorder,
                        RoundedCornerShape(18.dp),
                    ),
                ) {
                    Text(
                        text = text,
                        color = EsquisseColors.StudioPaperDefault,
                        fontSize = 13.sp,
                        modifier = Modifier.padding(horizontal = 16.dp, vertical = 9.dp),
                    )
                }
            }
        }
    }
}

@Composable
private fun BrushPreviewBubble(
    radiusPx: Float,
    zoom: Float,
    opacity: Float,
    colorArgb: Int,
    paperArgb: Int,
    isEraser: Boolean,
) {
    Surface(
        color = EsquisseColors.StudioFloatingBg,
        shape = RoundedCornerShape(22.dp),
        tonalElevation = 6.dp,
        modifier = Modifier.border(1.dp, EsquisseColors.StudioBorder, RoundedCornerShape(22.dp)),
    ) {
        Column(
            horizontalAlignment = Alignment.CenterHorizontally,
            verticalArrangement = Arrangement.spacedBy(8.dp),
            modifier = Modifier.padding(14.dp),
        ) {
            Canvas(modifier = Modifier.size(136.dp)) {
                val maxDrawRadius = size.minDimension * 0.5f - 4.dp.toPx()
                val paperColor = Color(paperArgb)
                drawCircle(
                    color = paperColor,
                    radius = size.minDimension * 0.48f,
                )
                val screenRadius = (radiusPx * zoom).coerceAtLeast(1.dp.toPx())
                val clampedRadius = screenRadius.coerceAtMost(maxDrawRadius)
                val contrastStroke = if (paperColor.luminance() < 0.45f) {
                    EsquisseColors.StudioPaperDefault
                } else {
                    Color(0x551E1E20)
                }
                if (isEraser) {
                    drawCircle(
                        color = contrastStroke,
                        radius = clampedRadius,
                        style = Stroke(
                            width = 1.6.dp.toPx(),
                            pathEffect = PathEffect.dashPathEffect(floatArrayOf(10f, 7f)),
                        ),
                    )
                } else {
                    drawCircle(
                        color = Color(colorArgb).copy(alpha = opacity.coerceIn(0.05f, 1f)),
                        radius = clampedRadius,
                    )
                    drawCircle(
                        color = contrastStroke,
                        radius = clampedRadius,
                        style = Stroke(width = 1.dp.toPx()),
                    )
                }
                if (screenRadius > maxDrawRadius) {
                    drawCircle(
                        color = EsquisseColors.StudioAccent,
                        radius = maxDrawRadius + 2.5.dp.toPx(),
                        style = Stroke(width = 1.2.dp.toPx()),
                    )
                }
            }
            Text(
                text = "${radiusPx.roundToInt()} px · ${(opacity * 100).roundToInt()} %",
                color = EsquisseColors.StudioPaperDefault,
                fontSize = 12.sp,
                fontWeight = FontWeight.Medium,
            )
        }
    }
}

@Composable
private fun ToolButton(
    selected: Boolean,
    contentDescription: String,
    onClick: () -> Unit,
    icon: @Composable (tint: Color) -> Unit,
) {
    IconButton(
        onClick = onClick,
        modifier = Modifier
            .size(48.dp)
            .semantics { this.contentDescription = contentDescription },
    ) {
        icon(if (selected) EsquisseColors.StudioAccent else EsquisseColors.StudioPaperDefault)
    }
}

@Composable
private fun VerticalTrackSlider(
    value: Float,
    valueRange: ClosedFloatingPointRange<Float>,
    stepForHaptic: Float,
    label: String,
    haptic: HapticFeedback,
    fractionToValue: (Float) -> Float = { f ->
        val span = (valueRange.endInclusive - valueRange.start).coerceAtLeast(1e-4f)
        valueRange.start + f.coerceIn(0f, 1f) * span
    },
    valueToFraction: (Float) -> Float = { v ->
        val span = (valueRange.endInclusive - valueRange.start).coerceAtLeast(1e-4f)
        ((v - valueRange.start) / span).coerceIn(0f, 1f)
    },
    onValueChange: (Float) -> Unit,
    onDragActiveChange: (Boolean) -> Unit = {},
) {
    val fraction = valueToFraction(value).coerceIn(0f, 1f)
    var isDragging by remember { mutableStateOf(false) }
    var lastBucket by remember(valueRange) {
        mutableIntStateOf(((value - valueRange.start) / stepForHaptic).toInt())
    }

    Box(
        modifier = Modifier
            .width(48.dp)
            .height(132.dp)
            .semantics { contentDescription = label }
            .pointerInput(valueRange, fractionToValue) {
                detectVerticalDragGestures(
                    onDragStart = {
                        isDragging = true
                        onDragActiveChange(true)
                    },
                    onDragEnd = {
                        isDragging = false
                        onDragActiveChange(false)
                    },
                    onDragCancel = {
                        isDragging = false
                        onDragActiveChange(false)
                    },
                ) { change, _ ->
                    change.consume()
                    val f = (1f - (change.position.y / size.height.toFloat())).coerceIn(0f, 1f)
                    val newVal = fractionToValue(f)
                    val bucket = ((newVal - valueRange.start) / stepForHaptic).toInt()
                    if (bucket != lastBucket) {
                        lastBucket = bucket
                        haptic.pulseClick()
                    }
                    onValueChange(newVal)
                }
            },
        contentAlignment = Alignment.Center,
    ) {
        Canvas(modifier = Modifier.fillMaxSize()) {
            val trackW = 6.dp.toPx()
            val trackX = (size.width - trackW) * 0.5f
            val fillH = size.height * fraction
            drawRoundRect(
                color = Color(0x55FFFFFF),
                topLeft = Offset(trackX, 0f),
                size = Size(trackW, size.height),
                cornerRadius = CornerRadius(trackW * 0.5f, trackW * 0.5f),
            )
            drawRoundRect(
                color = EsquisseColors.StudioAccent,
                topLeft = Offset(trackX, size.height - fillH),
                size = Size(trackW, fillH),
                cornerRadius = CornerRadius(trackW * 0.5f, trackW * 0.5f),
            )
            drawCircle(
                color = EsquisseColors.StudioPaperDefault,
                radius = if (isDragging) 8.5.dp.toPx() else 7.dp.toPx(),
                center = Offset(size.width * 0.5f, size.height - fillH),
            )
        }
    }
}

/** Délai pendant lequel une référence fermée peut être rétablie. */
private const val REFERENCE_UNDO_MS = 4_000L
