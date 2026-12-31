package fr.pilmil.esquisse.ui

import android.graphics.Bitmap
import androidx.activity.compose.BackHandler
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.animation.AnimatedContent
import androidx.compose.animation.AnimatedVisibility
import androidx.compose.animation.core.tween
import androidx.compose.animation.fadeIn
import androidx.compose.animation.fadeOut
import androidx.compose.animation.scaleIn
import androidx.compose.animation.slideInVertically
import androidx.compose.animation.slideOutVertically
import androidx.compose.animation.togetherWith
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.focusable
import androidx.compose.foundation.gestures.awaitEachGesture
import androidx.compose.foundation.gestures.awaitFirstDown
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.gestures.detectVerticalDragGestures
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.defaultMinSize
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.navigationBarsPadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.safeDrawingPadding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.statusBars
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.windowInsetsTopHeight
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.selection.selectable
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.Close
import androidx.compose.material.icons.filled.Lock
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.Immutable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateMapOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.saveable.listSaver
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.runtime.snapshotFlow
import androidx.compose.runtime.snapshots.SnapshotStateMap
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.geometry.CornerRadius
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.PathEffect
import androidx.compose.ui.graphics.TransformOrigin
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.graphics.luminance
import androidx.compose.ui.input.key.KeyEventType
import androidx.compose.ui.input.key.isAltPressed
import androidx.compose.ui.input.key.isCtrlPressed
import androidx.compose.ui.input.key.isMetaPressed
import androidx.compose.ui.input.key.isShiftPressed
import androidx.compose.ui.input.key.key
import androidx.compose.ui.input.key.onPreviewKeyEvent
import androidx.compose.ui.input.key.type
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.layout.onSizeChanged
import androidx.compose.ui.platform.LocalAccessibilityManager
import androidx.compose.ui.platform.LocalConfiguration
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.platform.LocalView
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.CustomAccessibilityAction
import androidx.compose.ui.semantics.ProgressBarRangeInfo
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.clearAndSetSemantics
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.customActions
import androidx.compose.ui.semantics.onClick
import androidx.compose.ui.semantics.progressBarRangeInfo
import androidx.compose.ui.semantics.role
import androidx.compose.ui.semantics.selected
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.semantics.setProgress
import androidx.compose.ui.semantics.stateDescription
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.IntSize
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.lifecycle.compose.LocalLifecycleOwner
import fr.pilmil.core.designsystem.PilmilSpacing
import fr.pilmil.core.platform.haptic.HapticFeedback
import fr.pilmil.core.platform.haptic.ViewHapticFeedback
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.atelier.AnimationController
import fr.pilmil.esquisse.atelier.ArrivalMessages
import fr.pilmil.esquisse.atelier.AtelierController
import fr.pilmil.esquisse.atelier.SheetSession
import fr.pilmil.esquisse.atelier.DisplayOptions
import fr.pilmil.esquisse.atelier.FillSettings
import fr.pilmil.esquisse.atelier.PerspectiveGuideState
import fr.pilmil.esquisse.atelier.SelectionAutoAction
import fr.pilmil.esquisse.atelier.SelectionController
import fr.pilmil.esquisse.atelier.SelectionShape
import fr.pilmil.esquisse.atelier.SheetOps
import fr.pilmil.esquisse.atelier.WorkspaceFeature
import fr.pilmil.esquisse.atelier.WorkspaceMode
import fr.pilmil.esquisse.atelier.onExitAtelier
import fr.pilmil.esquisse.brush.BrushCatalog
import fr.pilmil.esquisse.brush.BrushEditSource
import fr.pilmil.esquisse.canvas.CanvasSurface
import fr.pilmil.esquisse.canvas.EsquisseCanvasView
import fr.pilmil.esquisse.color.UserPalette
import fr.pilmil.esquisse.engine.DeviceClass
import fr.pilmil.esquisse.engine.DeviceProfile
import fr.pilmil.esquisse.engine.EngineExtras
import fr.pilmil.esquisse.engine.EsquisseConstants
import fr.pilmil.esquisse.engine.TileableMode
import fr.pilmil.esquisse.input.ColorDropMath
import fr.pilmil.esquisse.input.ColorDropPhase
import fr.pilmil.esquisse.input.ColorDropUiState
import fr.pilmil.esquisse.input.GestureEvent
import fr.pilmil.esquisse.input.KeyboardShortcuts
import fr.pilmil.esquisse.input.PressureCurve
import fr.pilmil.esquisse.input.ShortcutAction
import fr.pilmil.esquisse.input.ViewTransform
import fr.pilmil.esquisse.library.FeuilletEntry
import fr.pilmil.esquisse.library.GridType
import fr.pilmil.esquisse.library.LibraryRepository
import fr.pilmil.esquisse.library.SavedView
import fr.pilmil.esquisse.library.ThumbnailService
import fr.pilmil.esquisse.library.ViewRestore
import fr.pilmil.esquisse.prefs.BrushAdjustment
import fr.pilmil.esquisse.prefs.BrushTipStore
import fr.pilmil.esquisse.prefs.CustomBrush
import fr.pilmil.esquisse.prefs.CustomBrushStore
import fr.pilmil.esquisse.prefs.FontImportResult
import fr.pilmil.esquisse.prefs.GestureProfiles
import fr.pilmil.esquisse.prefs.Handedness
import fr.pilmil.esquisse.prefs.ImportedFont
import fr.pilmil.esquisse.prefs.InputProfile
import fr.pilmil.esquisse.prefs.OnboardingState
import fr.pilmil.esquisse.prefs.QuickGesture
import fr.pilmil.esquisse.prefs.QuickMenuAction
import fr.pilmil.esquisse.prefs.SizePresets
import fr.pilmil.esquisse.prefs.UserPrefsData
import fr.pilmil.esquisse.ui.workspace.WorkspaceFormFactor
import fr.pilmil.esquisse.ui.workspace.WorkspaceTool
import fr.pilmil.esquisse.ui.workspace.workspaceFormFactor
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.CoroutineStart
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.collect
import kotlinx.coroutines.flow.drop
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.launch
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock
import kotlinx.coroutines.withContext
import java.io.File
import java.util.UUID
import kotlin.math.max
import kotlin.math.roundToInt

private val displaySaver = listSaver<DisplayOptions, Any?>(
    save = { it.toList() },
    restore = { DisplayOptions.fromList(it) },
)

internal sealed class BrushEditorTarget {
    /** Réglage d'une brosse existante ; [BrushCatalog.resolveEdit] décide de ce que l'enregistrement écrit. */
    data class Edit(val source: BrushEditSource) : BrushEditorTarget()
    data class CreateCustom(val base: BrushDescriptor, val initial: BrushAdjustment, val suggestedName: String) : BrushEditorTarget()
}

@Immutable
data class SketchCallbacks(
    val onBackToGallery: (thumbnailBitmap: Bitmap?) -> Unit,
    val onCanvasCreated: (EsquisseCanvasView?) -> Unit,
    val onGestureEvent: (GestureEvent) -> Unit,
    val onStylusAutoDetected: () -> Unit,
    val onToggleStylusOnly: (Boolean) -> Unit,
    val onPalmThresholdChange: (Float) -> Unit,
    val onChangeHandedness: (Handedness) -> Unit,
    val onCommitColor: (Int) -> Unit,
    val onFinishSandbox: () -> Unit,
    val onChooseBlankSheet: () -> Unit,
    val onChooseIcebreaker: () -> Unit,
    val onDismissIcebreaker: () -> Unit,
    val onReplayGestures: () -> Unit,
    val onOpenFeuillet: (FeuilletEntry) -> Unit,
    val onStringPullChange: (Float) -> Unit,
    val onQuickShapeChange: (Boolean) -> Unit,
    val onStabilizationChange: (Float) -> Unit,
    val onQuickPinchResetChange: (Boolean) -> Unit = {},
    val onShadingModeChange: (Boolean) -> Unit = {},
    val onShadingAngleChange: (Float) -> Unit = {},
    val onPressureCurveChange: (PressureCurve) -> Unit = {},
    val onGestureProfilesChange: (GestureProfiles) -> Unit = {},
    val onQuickMenuSlotsChange: (List<QuickMenuAction>) -> Unit = {},
    val onFeuilletStyleChanged: (paperArgb: Int, grid: GridType) -> Unit,
    val onBrushSizeChange: (brushId: Int, sizePx: Float) -> Unit = { _, _ -> },
    val onBrushOpacityChange: (brushId: Int, opacity: Float) -> Unit = { _, _ -> },
    val onActiveToolChange: (brushId: Int, eraserSelected: Boolean) -> Unit = { _, _ -> },
    val onBrushAdjustmentChange: (brushId: Int, adjustment: BrushAdjustment) -> Unit = { _, _ -> },
    val onEraserVariantChange: (eraserBrushId: Int) -> Unit = {},
    /** Bulle d'astuce vue (ne plus l'afficher). */
    val onMarkTipSeen: (String) -> Unit = {},
    val onResetTips: () -> Unit = {},
    val onQuickMenuTipChange: (Boolean) -> Unit = {},
    val onSliderDockChange: (encoded: String, handedness: Handedness?) -> Unit = { _, _ -> },
    val onQuickGestureChange: (QuickGesture, QuickMenuAction?) -> Unit = { _, _ -> },
    val onOpenArtistIdentity: () -> Unit = {},
    val onOpenVerifyArtwork: () -> Unit = {},
    val onColorDropToleranceChange: (Float) -> Unit = {},
    val onShowHoverCursorChange: (Boolean) -> Unit = {},
    val onSizePresetsChange: (List<Float>) -> Unit = {},
)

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
    sheetOps: SheetOps,
    carnetTitle: String,
    callbacks: SketchCallbacks,
    appSplashVisible: Boolean = false,
    onFirstFrameRendered: () -> Unit = {},
    onStartExitToGallery: () -> Unit = {},
) {
    EsquisseStudioTheme {
        SketchScreenContent(
            feuillet = feuillet,
            preferences = preferences,
            onboardingState = onboardingState,
            initialPromptBanner = initialPromptBanner,
            sheetOps = sheetOps,
            carnetTitle = carnetTitle,
            callbacks = callbacks,
            appSplashVisible = appSplashVisible,
            onFirstFrameRendered = onFirstFrameRendered,
            onStartExitToGallery = onStartExitToGallery,
        )
    }
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
private fun SketchScreenContent(
    feuillet: FeuilletEntry,
    preferences: UserPrefsData,
    onboardingState: OnboardingState,
    initialPromptBanner: String?,
    sheetOps: SheetOps,
    carnetTitle: String,
    callbacks: SketchCallbacks,
    appSplashVisible: Boolean,
    onFirstFrameRendered: () -> Unit,
    onStartExitToGallery: () -> Unit,
) {
    val context = LocalContext.current
    val scope = rememberCoroutineScope()
    val lifecycleOwner = LocalLifecycleOwner.current
    val view = LocalView.current
    val haptic = remember(view) { ViewHapticFeedback(view) }
    val phone = LocalConfiguration.current.run { workspaceFormFactor(screenWidthDp, screenHeightDp) } == WorkspaceFormFactor.PHONE
    // Curseurs du téléphone : repliés tant qu'on ne les demande pas.
    val slidersOpenState = remember { mutableStateOf(false) }
    var slidersOpen by slidersOpenState

    val docDir = feuillet.dir.absolutePath
    val canUndoState = remember(docDir) { mutableStateOf(true) }
    var canUndo by canUndoState
    val canRedoState = remember(docDir) { mutableStateOf(false) }
    var canRedo by canRedoState

    val customBrushStore = remember(context) { CustomBrushStore(File(context.filesDir, "brushes.json")) }
    val session = remember(docDir) {
        AtelierController.restoreSession(
            sheetDir = feuillet.dir,
            presetIds = ALL_BRUSHES_INCLUDING_ERASER.map { it.id }.toSet(),
            customIds = customBrushStore.loadAll().map { it.id }.toSet(),
            extendedIds = BrushCatalog.ATELIER_EXTENDED_BRUSHES.map { it.id }.toSet(),
        )
    }

    // Priorité à l'état d'instance, puis à celui du feuillet, sinon au dernier outil persisté.
    val activeBrushState = rememberSaveable { mutableIntStateOf(session?.brushId ?: preferences.activeBrush) }
    var activeBrush by activeBrushState
    val activeCustomBrushIdState = rememberSaveable {
        mutableStateOf(if (session != null) session.customBrushId else preferences.activeCustomBrushId)
    }
    var activeCustomBrushId by activeCustomBrushIdState
    val activeExtendedBrushIdState = rememberSaveable { mutableStateOf(session?.extendedBrushId) }
    var activeExtendedBrushId by activeExtendedBrushIdState
    var eraserVariantId by rememberSaveable {
        mutableIntStateOf(session?.eraserVariantId ?: preferences.eraserVariantId)
    }
    val isEraserSelectedState = rememberSaveable { mutableStateOf(session?.eraser ?: preferences.eraserSelected) }
    var isEraserSelected by isEraserSelectedState
    LaunchedEffect(activeBrush, isEraserSelected) { callbacks.onActiveToolChange(activeBrush, isEraserSelected) }

    val brushTipStore = remember(context) { BrushTipStore(File(context.filesDir, "brush-tips")) }
    val customBrushesState = remember { mutableStateOf(customBrushStore.loadAll()) }
    var customBrushes by customBrushesState
    val localBrushAdjustments = remember { mutableStateMapOf<Int, BrushAdjustment>() }
    LaunchedEffect(preferences.brushAdjustments) {
        localBrushAdjustments.clear()
        localBrushAdjustments.putAll(preferences.brushAdjustments)
    }
    val deviceClass by DeviceProfile.resolvedClassFlow.collectAsState()
    val brushEditorTargetState = remember { mutableStateOf<BrushEditorTarget?>(null) }
    var brushEditorTarget by brushEditorTargetState
    val pendingExportBrushState = remember { mutableStateOf<CustomBrush?>(null) }
    var pendingExportBrush by pendingExportBrushState

    val msgLimitReached = stringResource(R.string.brush_limit_reached)
    val msgBrushDeleted = stringResource(R.string.brush_deleted)

    val activeCustomBrush = customBrushes.firstOrNull { it.id == activeCustomBrushId }
    val activeExtendedBrush = BrushCatalog.ATELIER_EXTENDED_BRUSHES.firstOrNull { it.id == activeExtendedBrushId }

    val freeSketchRemainingSecState = rememberSaveable { mutableStateOf<Int?>(null) }
    var freeSketchRemainingSec by freeSketchRemainingSecState
    val isFreeSketch = freeSketchRemainingSec != null

    val currentBrushId = if (isEraserSelected && !isFreeSketch) {
        eraserVariantId
    } else {
        activeCustomBrush?.basePresetId ?: activeExtendedBrush?.basePresetId ?: activeBrush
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

    val radiusPxState = rememberSaveable {
        mutableFloatStateOf(
            (session?.sizePx ?: brushSizes[currentBrushId]
                ?: preferences.getBrushSize(currentBrushId, currentDescriptor.defaultSizePx))
                .coerceIn(currentDescriptor.minSizePx, currentDescriptor.maxSizePx)
        )
    }
    var radiusPx by radiusPxState
    val opacityState = rememberSaveable {
        mutableFloatStateOf(
            (session?.opacity ?: brushOpacities[currentBrushId]
                ?: preferences.getBrushOpacity(currentBrushId, currentDescriptor.defaultOpacity))
                .coerceIn(0.1f, 1.0f)
        )
    }
    var opacity by opacityState

    var lastBrushId by rememberSaveable { mutableIntStateOf(currentBrushId) }

    if (currentBrushId != lastBrushId) {
        // Sauvegarde de l'ancienne brosse
        brushSizes[lastBrushId] = radiusPx
        brushOpacities[lastBrushId] = opacity
        callbacks.onBrushSizeChange(lastBrushId, radiusPx)
        callbacks.onBrushOpacityChange(lastBrushId, opacity)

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
        callbacks.onBrushSizeChange(currentBrushId, radiusPx)
    }

    LaunchedEffect(currentBrushId, opacity) {
        brushOpacities[currentBrushId] = opacity
        delay(200L)
        callbacks.onBrushOpacityChange(currentBrushId, opacity)
    }

    val selectedColorState = rememberSaveable {
        mutableIntStateOf(session?.colorArgb ?: preferences.recentColors.firstOrNull() ?: 0xFF1E1E20.toInt())
    }
    var selectedColor by selectedColorState
    val previousColorState = rememberSaveable { mutableIntStateOf(selectedColor) }
    var previousColor by previousColorState
    val activePopoverState = remember { mutableStateOf(ActivePopover.NONE) }
    var activePopover by activePopoverState
    val innovations = rememberInnovationsHostState()
    // Fondu des barres : piloté hors composition, lu seulement en phase de dessin (voir ChromeFade).
    val chromeFade = remember { ChromeFade() }
    // Trait en cours : lu seulement par [DrawingRefresh].
    val strokeDrawing = remember { mutableStateOf(false) }
    val isExitingState = remember { mutableStateOf(false) }
    var isExiting by isExitingState

    val promptBannerState = rememberSaveable(docDir) { mutableStateOf(initialPromptBanner) }
    val feedback = remember { FeedbackState() }
    val msgViewReset = stringResource(R.string.toast_view_reset)
    val msgStylusDetected = stringResource(R.string.toast_stylus_detected)
    // La vue du canevas est créée une fois par feuillet : ses rappels lisent l'état courant, pas celui de leur création
    // (sinon « stylet détecté » revenait à chaque appui, la préférence capturée restant à false).
    val currentStylusAutoDetected = rememberUpdatedState(preferences.stylusAutoDetected)
    val currentCallbacks = rememberUpdatedState(callbacks)
    val stylusToastShown = remember { booleanArrayOf(false) }
    val msgFreeSketchDone = stringResource(R.string.toast_free_sketch_done)

    fun showToast(text: String) {
        feedback.show(text)
    }

    // ---- Atelier ----
    var paperArgb by rememberSaveable(docDir) { mutableIntStateOf(feuillet.meta.paperColorArgb) }
    var display by rememberSaveable(docDir, stateSaver = displaySaver) {
        mutableStateOf(DisplayOptions(gridType = feuillet.meta.gridType.engineCode))
    }
    val fillActiveState = rememberSaveable { mutableStateOf(false) }
    var fillActive by fillActiveState
    var fillTolerance by rememberSaveable { mutableFloatStateOf(preferences.colorDropTolerance) }
    var fillGap by rememberSaveable { mutableIntStateOf(0) }
    var fillRefAll by rememberSaveable { mutableStateOf(false) }
    LaunchedEffect(preferences.colorDropTolerance) { fillTolerance = preferences.colorDropTolerance }
    val fullScreenModeState = rememberSaveable { mutableStateOf(false) }
    var fullScreenMode by fullScreenModeState
    val sizePresetsOpenState = remember { mutableStateOf(false) }
    var sizePresetsOpen by sizePresetsOpenState
    var colorDropState by remember(docDir) { mutableStateOf(ColorDropUiState(tolerance = preferences.colorDropTolerance)) }
    // Posé plus bas : les rappels de la toile sont créés avant le contrôleur.
    val closeColorDropAdjust = remember { arrayOf<(() -> Unit)?>(null) }
    var colorDropAdjustDragging by remember { mutableStateOf(false) }
    val colorDropHoldJob = remember { arrayOfNulls<Job>(1) }
    val colorDropLastPreviewMs = remember { longArrayOf(0L) }
    val colorDropLiveStartTol = remember { floatArrayOf(preferences.colorDropTolerance) }
    val colorDropHoldAnchor = remember { floatArrayOf(0f, 0f) }
    val keyboardFocusRequester = remember { FocusRequester() }
    val strokePickerOpenState = remember { mutableStateOf(false) }
    var strokePickerOpen by strokePickerOpenState
    val strokeTargetState = remember { mutableStateOf<StrokeRemovalTarget?>(null) }
    var strokeTarget by strokeTargetState
    val historyOpenState = rememberSaveable { mutableStateOf(false) }
    var historyOpen by historyOpenState
    val showAboutDialogState = rememberSaveable { mutableStateOf(false) }
    var showAboutDialog by showAboutDialogState
    val showGuideDialogState = rememberSaveable { mutableStateOf(false) }
    var showGuideDialog by showGuideDialogState
    val showOnboardingTipsState = rememberSaveable { mutableStateOf(false) }
    var showOnboardingTips by showOnboardingTipsState
    val onboardingTipIndexState = rememberSaveable { mutableIntStateOf(0) }
    var onboardingTipIndex by onboardingTipIndexState
    var sheetReady by remember(docDir) { mutableStateOf(false) }
    val sizeDraggingState = remember { mutableStateOf(false) }
    var sizeDragging by sizeDraggingState
    val opacityDraggingState = remember { mutableStateOf(false) }
    var opacityDragging by opacityDraggingState
    LaunchedEffect(docDir) {
        delay(600L)
        sheetReady = true
    }
    var historyTick by remember { mutableIntStateOf(0) }
    var pickerActive by remember { mutableStateOf(false) }
    var pickerX by remember { mutableFloatStateOf(0f) }
    var pickerY by remember { mutableFloatStateOf(0f) }
    var pickerTick by remember { mutableIntStateOf(0) }
    val rootSizeState = remember { mutableStateOf(IntSize.Zero) }
    var rootSize by rootSizeState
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
            persisted = session?.view ?: libraryRepo.readFeuilletMeta(feuillet.dir).view,
        )
    }
    // Écritures sur un scope IO propre : elles doivent survivre à la sortie de l'écran.
    val ioScope = remember { CoroutineScope(SupervisorJob() + Dispatchers.IO) }
    var viewSaveTick by remember(docDir) { mutableIntStateOf(0) }
    val latestView = remember(docDir) { arrayOfNulls<SavedView>(1) }
    val canvasHolder = remember(docDir) { arrayOfNulls<EsquisseCanvasView>(1) }
    // Ne lire ici que des états délégués : l'effet de sortie garde la fonction de la première composition.
    fun saveSession() {
        val canvas = canvasHolder[0] ?: return
        AtelierController.saveSession(
            feuillet.dir,
            SheetSession(
                brushId = activeBrush,
                customBrushId = activeCustomBrushId,
                extendedBrushId = activeExtendedBrushId,
                eraser = isEraserSelected,
                eraserVariantId = eraserVariantId,
                colorArgb = selectedColorState.intValue,
                sizePx = radiusPxState.floatValue,
                opacity = opacityState.floatValue,
                // Vue jamais affichée : garder le cadrage déjà enregistré.
                view = if (canvas.width > 0) {
                    SavedView.of(canvas.currentTransform, rootSize.width, rootSize.height)
                } else {
                    session?.view
                },
            ),
        )
    }
    fun flushView() {
        saveSession()
        val v = latestView[0] ?: return
        latestView[0] = null
        val dir = feuillet.dir
        ioScope.launch { runCatching { libraryRepo.saveFeuilletView(dir, v) } }
    }

    // Profil de geste : [0] = stylet vu pour ce trait, [1] = trait en cours (lissage et courbe figés jusqu'à la fin).
    val strokeTool = remember { BooleanArray(2) }
    val applyStrokeProfile = remember { arrayOfNulls<(Boolean) -> Unit>(1) }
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
                closeColorDropAdjust[0]?.invoke()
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
                if (!drawing) strokeTool.fill(false)
                scope.launch { chromeFade.setDrawing(drawing) }
                if (drawing) {
                    closeColorDropAdjust[0]?.invoke()
                    activePopover = ActivePopover.NONE
                    slidersOpen = false
                }
            },
            onGestureEvent = { event ->
                currentCallbacks.value.onGestureEvent(event)
                if (event == GestureEvent.StylusDetected) strokeTool[0] = true
                if (event == GestureEvent.StrokeStarted) {
                    strokeTool[1] = true
                    applyStrokeProfile[0]?.invoke(strokeTool[0])
                }
                if (event == GestureEvent.StylusDetected && !currentStylusAutoDetected.value && !stylusToastShown[0]) {
                    stylusToastShown[0] = true
                    currentCallbacks.value.onStylusAutoDetected()
                    showToast(msgStylusDetected)
                }
            },
            onFirstFrameRendered = {
                sheetReady = true
                onFirstFrameRendered()
            },
        ).also { canvasHolder[0] = it }
    }

    canvasView.brushType = if (isEraserSelected && !isFreeSketch) {
        eraserVariantId
    } else {
        activeCustomBrush?.basePresetId ?: activeExtendedBrush?.basePresetId ?: activeBrush
    }
    canvasView.eraserBrushType = eraserVariantId
    val activeAdjustment = if (isEraserSelected && !isFreeSketch) {
        null
    } else {
        activeCustomBrush?.adjustment ?: activeExtendedBrush?.adjustment ?: localBrushAdjustments[activeBrush]
    }
    canvasView.brushOverrides = activeAdjustment?.toOverrides()
    canvasView.brushDynamics = activeAdjustment?.toDynamics()
    val activeTipId = activeAdjustment?.dynamics?.bitmapTipId ?: -1
    canvasView.brushTip = remember(activeTipId) { if (activeTipId >= 0) brushTipStore.load(activeTipId) else null }
    canvasView.brushRadiusPx = radiusPx
    canvasView.brushOpacity = opacity
    canvasView.brushColorArgb = selectedColor
    canvasView.stylusOnly = preferences.stylusOnlyMode
    canvasView.palmThresholdMm = preferences.palmThresholdMm
    canvasView.allowUndoRedoGestures = !isFreeSketch
    canvasView.allowQuickPinchReset = preferences.quickPinchReset
    if (!strokeTool[1]) canvasView.pressureCurve = preferences.pressureCurve
    canvasView.gestureProfiles = preferences.gestureProfiles

    // Écriture regroupée : 500 ms après la dernière transformation (et à ON_STOP / sortie).
    LaunchedEffect(viewSaveTick) {
        if (viewSaveTick == 0) return@LaunchedEffect
        delay(500L)
        flushView()
    }

    val controller = remember(canvasView) { AtelierController(canvasView, context, feuillet, sheetOps) }
    val currentPreferences = rememberUpdatedState(preferences)
    applyStrokeProfile[0] = { stylus ->
        val p = currentPreferences.value
        val e = p.effectiveFor(stylus)
        // Rien à envoyer au moteur quand le profil de l'outil ne diffère pas du réglage en place.
        if (canvasView.pressureCurve != e.pressureCurve) canvasView.pressureCurve = e.pressureCurve
        if (!controller.hasStabilization(e.stabilizationPct)) {
            controller.setInputOptions(p.stringPullDp, p.quickShape, e.stabilizationPct)
        }
    }
    controller.onMessage = { showToast(it) }
    // Tout changement d'affichage passe par le contrôleur ; l'écran en garde la copie qui survit à une rotation.
    LaunchedEffect(controller) {
        snapshotFlow { controller.display }.drop(1).collect { display = it }
    }
    fun updateDisplay(next: DisplayOptions) {
        display = next
        controller.applyDisplay(next)
    }
    val cloning = controller.studio.cloneActive && !isEraserSelected && !isFreeSketch
    canvasView.cloneSource = if (cloning) controller.studio.cloneSourceMode() else null
    if (cloning) {
        canvasView.brushType = EngineExtras.BRUSH_CLONE
        canvasView.brushOverrides = null
        canvasView.brushDynamics = null
        canvasView.brushTip = null
    }
    canvasView.onCloneSourceSet = { controller.studio.onCloneSourceResult(it) }
    val labelUndo = stringResource(R.string.action_undo)
    controller.onSuccess = { text, undoable ->
        haptic.confirm()
        feedback.show(
            text,
            FeedbackKind.SUCCESS,
            actionLabel = if (undoable) labelUndo else null,
            onAction = if (undoable) ({ canvasView.undo() }) else null,
        )
    }
    controller.onSwipeThreshold = { haptic.snap() }
    controller.onDragFeedback = { picked -> if (picked) haptic.dragStart() else haptic.drop() }
    controller.onWarning = { text ->
        haptic.reject()
        feedback.show(text, FeedbackKind.WARNING)
    }
    // Sélection et transformation : l'état vit avec la vue, donc il est vidé quand on change de feuillet.
    val selection = remember(canvasView) { SelectionController(canvasView, context, controller) }

    // ---- Variantes, verrou de calque, décalque et repères (retours d'essai de décembre 2026) ----
    val variantsOpenState = remember(docDir) { mutableStateOf(false) }
    var variantsOpen by variantsOpenState
    LaunchedEffect(docDir) { controller.loadVariants(scope) }
    LaunchedEffect(docDir) {
        delay(700L)
        ArrivalMessages.take()?.let { feedback.show(it, FeedbackKind.SUCCESS) }
    }
    LaunchedEffect(controller) {
        snapshotFlow { controller.strokeLocked || controller.activeLayerProjected }.collect { canvasView.drawBlocked = it }
    }
    canvasView.onDrawBlocked = { controller.refuseIfLocked() }
    canvasView.onStrokeRefused = { controller.reportError(EsquisseConstants.ES_ERR_UNSUPPORTED) }
    val diskMeta = remember(docDir) { libraryRepo.readFeuilletMeta(feuillet.dir) }
    val workspaceModeState = rememberSaveable(docDir) { mutableStateOf(diskMeta.workspaceMode) }
    var workspaceMode by workspaceModeState
    LaunchedEffect(docDir, workspaceMode) {
        sheetOps.saveWorkspaceMode(feuillet, workspaceMode)
    }
    val guidesXState = remember(docDir) { mutableStateOf(diskMeta.guidesX) }
    var guidesX by guidesXState
    val guidesYState = remember(docDir) { mutableStateOf(diskMeta.guidesY) }
    var guidesY by guidesYState
    val guidesEditingState = remember(docDir) { mutableStateOf(false) }
    var guidesEditing by guidesEditingState
    fun setGuides(xs: List<Float>, ys: List<Float>) {
        guidesX = xs
        guidesY = ys
        val dir = feuillet.dir
        ioScope.launch { runCatching { libraryRepo.saveFeuilletGuides(dir, xs, ys) } }
    }
    val traceSheetIdState = remember(docDir) { mutableStateOf(diskMeta.traceSheetId) }
    var traceSheetId by traceSheetIdState
    val traceOpacityState = remember(docDir) { mutableFloatStateOf(diskMeta.traceOpacity) }
    var traceOpacity by traceOpacityState
    val traceBitmapState = remember(docDir) { mutableStateOf<Bitmap?>(null) }
    var traceBitmap by traceBitmapState
    val traceTitleState = remember(docDir) { mutableStateOf("") }
    var traceTitle by traceTitleState
    fun saveTrace() {
        val dir = feuillet.dir
        val id = traceSheetId
        val op = traceOpacity
        ioScope.launch { runCatching { libraryRepo.saveFeuilletTrace(dir, id, op) } }
    }
    LaunchedEffect(traceSheetId) {
        traceBitmap = null
        val id = traceSheetId ?: return@LaunchedEffect
        val sheet = sheetOps.findSheet(feuillet.carnetId, id)
        if (sheet == null) {
            traceSheetId = null
            saveTrace()
            return@LaunchedEffect
        }
        traceTitle = sheet.meta.branchName ?: sheet.meta.title
        controller.renderSheetBitmap(sheet.dir, TRACE_MAX_SIDE, scope) { traceBitmap = it }
    }
    val msgTraceOnFmt = stringResource(R.string.fb_trace_on_fmt)
    fun startTrace(entry: FeuilletEntry) {
        traceSheetId = entry.meta.id
        saveTrace()
        feedback.show(msgTraceOnFmt.format(entry.meta.branchName ?: entry.meta.title), FeedbackKind.SUCCESS)
    }
    val variantActions = VariantActions(
        onOpen = { e -> variantsOpen = false; controller.openVariant(e, scope) },
        onNewHere = { variantsOpen = false; controller.createVariant(controller.historyCount, scope) },
        onRename = { e, name -> controller.renameBranch(e, name, scope) },
        onAdopt = { e -> controller.adoptVariant(e, scope) },
        onDelete = { e -> controller.deleteVariant(e, scope) },
        onTrace = { e -> variantsOpen = false; startTrace(e) },
    )
    val animationWrites = remember { Mutex() }
    val animController = remember(canvasView, feuillet.meta.id) {
        AnimationController(
            context, controller, canvasView,
            feuillet.meta.animationFps, feuillet.meta.animationBgLayerId, feuillet.meta.animationHolds,
        ) { mode, fps, bgId, holds ->
            ioScope.launch(Dispatchers.Main.immediate, start = CoroutineStart.UNDISPATCHED) {
                animationWrites.withLock {
                    sheetOps.saveAnimation(feuillet, mode, fps, bgId, holds)
                }
            }
        }
    }
    LaunchedEffect(feuillet.meta.id) {
        if (feuillet.meta.animationMode) {
            snapshotFlow { controller.nodes }.first { it.isNotEmpty() }
            animController.open(chooseDefaultBackground = false)
        }
    }
    LaunchedEffect(animController) {
        snapshotFlow { controller.nodes.map { it.id to it.parentId } }.collect {
            animController.onLayerStackChanged()
        }
    }
    val perspectiveStateState = remember(feuillet.meta.id) {
        mutableStateOf(
            feuillet.meta.perspective
                ?: PerspectiveGuideState.defaults(canvasView.canvasWidthPx, canvasView.canvasHeightPx),
        )
    }
    var perspectiveState by perspectiveStateState
    LaunchedEffect(perspectiveState) {
        canvasView.runOnEngine {
            it.setPerspectiveGuides(perspectiveState.vpCount, perspectiveState.toFloatArray(), perspectiveState.snap)
        }
        withContext(Dispatchers.IO) {
            LibraryRepository(context.filesDir).saveFeuilletPerspective(feuillet.dir, perspectiveState)
        }
    }
    val gradientTypeState = remember { mutableStateOf<Int?>(null) }
    var gradientType by gradientTypeState
    var gradientUseSecondColor by remember { mutableStateOf(false) }
    val liquifyActiveState = remember { mutableStateOf(false) }
    var liquifyActive by liquifyActiveState
    val liquifySettingsState = remember { mutableStateOf(LiquifySettings()) }
    val quickMenuOpenState = remember { mutableStateOf(false) }
    var quickMenuOpen by quickMenuOpenState
    var layersRequest by remember { mutableIntStateOf(0) }
    val textToolState = remember { mutableStateOf(TextToolState()) }
    var textTool by textToolState
    controller.studio.onEditText = { id, info ->
        activePopover = ActivePopover.NONE
        textTool = TextToolState.editing(id, info)
    }
    val importedFontsState = remember { mutableStateOf<List<ImportedFont>>(emptyList()) }
    var importedFonts by importedFontsState
    LaunchedEffect(controller, textTool.active) {
        if (textTool.active) controller.studio.listFonts { importedFonts = it }
    }
    val fontNoticeState = remember(textTool.active) { mutableStateOf<String?>(null) }
    var fontNotice by fontNoticeState
    val fontPicker = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        if (uri != null) {
            controller.studio.importFont(uri) { result ->
                val message = context.getString(fontImportMessage(result), FONT_LIMIT_MIB)
                when (result) {
                    is FontImportResult.Success -> {
                        fontNotice = null
                        textTool = textTool.withImportedFont(result.font.id)
                        controller.studio.listFonts { importedFonts = it }
                        feedback.show(message, FeedbackKind.SUCCESS)
                    }
                    is FontImportResult.Failure -> {
                        haptic.reject()
                        fontNotice = message
                    }
                }
            }
        }
    }
    var pickerLayerOnly by rememberSaveable { mutableStateOf(false) }
    canvasView.pickerLayerOnly = pickerLayerOnly
    val shapeGuideState = remember {
        mutableStateOf(
            ShapeGuideState(
                cx = (feuillet.meta.widthPx.takeIf { it > 0 } ?: 1200) * 0.5f,
                cy = (feuillet.meta.heightPx.takeIf { it > 0 } ?: 1920) * 0.5f,
            ),
        )
    }
    var shapeGuide by shapeGuideState
    LaunchedEffect(shapeGuide) {
        canvasView.runOnEngine {
            it.setShapeGuide(
                shapeGuide.type,
                shapeGuide.cx,
                shapeGuide.cy,
                shapeGuide.rx,
                shapeGuide.ry,
                shapeGuide.angleDeg,
                shapeGuide.snap,
            )
        }
    }
    canvasView.selectionHost = selection
    selection.onMessage = { showToast(it) }
    selection.onFreeScale = { haptic.pulseClick() }
    val msgSelCircle = stringResource(R.string.sel_constrained_circle)
    val msgSelSquare = stringResource(R.string.sel_constrained_square)
    selection.onShapeConstrained = {
        haptic.snap()
        showToast(if (selection.shape == SelectionShape.RECT) msgSelSquare else msgSelCircle)
    }
    selection.onAutoActionCommitted = { haptic.pulseClick() }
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
            callbacks.onOpenFeuillet(sheet)
        }
    }
    canvasView.fillTool = fillActive && !isFreeSketch
    val fillSettings = FillSettings(fillTolerance, fillGap, fillRefAll)
    val currentFill = rememberUpdatedState(fillSettings)
    val currentQuickShape = rememberUpdatedState(preferences.quickShape)
    val currentColor = rememberUpdatedState(selectedColor)
    val pickedFlatSwatch = remember(docDir) {
        mutableStateOf<Pair<fr.pilmil.esquisse.atelier.FlatSwatch, Int>?>(null)
    }
    LaunchedEffect(fillActive) {
        if (!fillActive && controller.guidedFlatsActive) controller.setGuidedFlats(false)
    }
    canvasView.onFillTap = { cx, cy ->
        if (controller.guidedFlatsActive) {
            val color = currentColor.value
            val swatch = pickedFlatSwatch.value?.takeIf { it.second == color }?.first
            controller.addGuidedFlatMark(cx, cy, color, swatch)
        } else controller.fillAt(cx, cy, currentColor.value, currentFill.value)
    }
    var shapePulseNonce by remember { mutableIntStateOf(0) }
    var shapePulseX by remember { mutableFloatStateOf(0f) }
    var shapePulseY by remember { mutableFloatStateOf(0f) }
    canvasView.onShapeHeld = {
        if (currentQuickShape.value) {
            haptic.snap()
            shapePulseX = canvasView.lastTouchX
            shapePulseY = canvasView.lastTouchY
            shapePulseNonce++
        }
    }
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
            callbacks.onCommitColor(argb)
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


    val (exportBrushLauncher, importBrushLauncher, exportBrushPack) = rememberSketchBrushFiles(
        context = context,
        scope = scope,
        brushTipStore = brushTipStore,
        customBrushStore = customBrushStore,
        feedback = feedback,
        pendingExportBrushState = pendingExportBrushState,
        customBrushesState = customBrushesState,
        activeCustomBrushIdState = activeCustomBrushIdState,
        activeExtendedBrushIdState = activeExtendedBrushIdState,
        activeBrushState = activeBrushState,
        isEraserSelectedState = isEraserSelectedState,
        activePopoverState = activePopoverState,
    )


    val (userPalettes, canRestorePalette, paletteActions) = rememberSketchPalettes(
        context = context,
        scope = scope,
        canvasView = canvasView,
        controller = controller,
        feedback = feedback,
        showToast = { showToast(it) },
        pickedFlatSwatch = pickedFlatSwatch,
    )

    // --- Image de référence flottante (évolution 3) : jamais un calque, ni export, ni journal, ni timelapse ---
    val referenceStateState = remember(docDir) { mutableStateOf(feuillet.meta.reference) }
    var referenceState by referenceStateState
    val referenceBitmapState = remember(docDir) { mutableStateOf<android.graphics.Bitmap?>(null) }
    var referenceBitmap by referenceBitmapState
    val referenceRevisionState = remember(docDir) { mutableIntStateOf(0) }
    var referenceRevision by referenceRevisionState
    // Référence fermée, encore récupérable quelques secondes (message annulable).
    val referenceRemovedState = remember(docDir) { mutableStateOf<fr.pilmil.esquisse.reference.ReferenceState?>(null) }
    fun persistReference(s: fr.pilmil.esquisse.reference.ReferenceState?) {
        val dir = feuillet.dir
        fr.pilmil.esquisse.reference.ReferenceFiles.persist { libraryRepo.saveFeuilletReference(dir, s) }
    }
    val pickReferences = rememberReferenceImporter(
        feuilletDir = feuillet.dir,
        state = referenceStateState,
        bitmap = referenceBitmapState,
        revision = referenceRevisionState,
        removed = referenceRemovedState,
        newState = {
            fr.pilmil.esquisse.reference.ReferenceGeometry.defaultState(
                rightHanded = preferences.handedness == Handedness.RIGHT_HANDED,
                screenW = rootSize.width.toFloat(),
                screenH = rootSize.height.toFloat(),
                marginPx = 16f * context.resources.displayMetrics.density,
                topPx = 96f * context.resources.displayMetrics.density,
            )
        },
        persist = { persistReference(it) },
        onMessage = { showToast(it) },
        onReuse = innovations::imageReplaced,
    )

    val provenanceLaunchers = rememberProvenanceExportLaunchers(controller, feuillet.meta.title) {
        activePopover = ActivePopover.NONE
    }

    val atelierActions = rememberSketchAtelierActions(
        controller = controller,
        scope = scope,
        carnetTitle = carnetTitle,
        feuillet = feuillet,
        canvasView = canvasView,
        selection = selection,
        animController = animController,
        showToast = { showToast(it) },
        msgViewReset = msgViewReset,
        openReference = pickReferences,
        activePopoverState = activePopoverState,
        fillActiveState = fillActiveState,
        historyOpenState = historyOpenState,
        textToolState = textToolState,
        isEraserSelectedState = isEraserSelectedState,
        freeSketchRemainingSecState = freeSketchRemainingSecState,
        openInnovations = { innovations.open(selectedColor, canvasView) },
        proof = provenanceLaunchers,
    )

    val isStartedState = remember { mutableStateOf(false) }
    var isStarted by isStartedState

    val referencePreviewSide = referenceState?.takeUnless { it.minimized }?.let {
        fr.pilmil.esquisse.reference.ReferenceGeometry.previewSide(rootSize.width * it.widthFrac, it.zoom)
    }
    LaunchedEffect(docDir, isStarted, referencePreviewSide, referenceRevision, referenceState?.activeFile) {
        val name = referenceState?.activeFile
        if (isStarted && referencePreviewSide != null && name != null) {
            val dir = feuillet.dir
            referenceBitmap = withContext(Dispatchers.IO) {
                fr.pilmil.esquisse.reference.ReferenceImageStore.load(dir, referencePreviewSide, name)
            }
            // Fichier disparu ou illisible : l'image sort de la planche, la fenêtre se ferme s'il n'en reste pas.
            if (referenceBitmap == null) {
                referenceState = referenceState?.let { fr.pilmil.esquisse.reference.ReferenceBoard.removeActive(it) }
            }
        } else {
            referenceBitmap = null
        }
    }
    ReferenceCleanupEffects(feuillet.dir, referenceRemovedState, REFERENCE_UNDO_MS)

    SketchSessionEffects(
        lifecycleOwner = lifecycleOwner,
        canvasView = canvasView,
        callbacks = callbacks,
        selection = selection,
        flushView = { flushView() },
        feuillet = feuillet,
        isStartedState = isStartedState,
        onboardingState = onboardingState,
        isFreeSketch = isFreeSketch,
        freeSketchRemainingSecState = freeSketchRemainingSecState,
        haptic = haptic,
        showToast = { showToast(it) },
        msgFreeSketchDone = msgFreeSketchDone,
    )

    fun exitToGallery() {
        if (isExiting) return
        isExiting = true
        onStartExitToGallery()
        activePopover = ActivePopover.NONE
        selection.commitIfTransforming()
        canvasView.checkpoint()
        canvasView.captureThumbnail(maxSide = 512) { bmp ->
            callbacks.onBackToGallery(bmp)
        }
    }

    val msgCanvasResized = stringResource(R.string.canvas_op_resized_reopen)
    controller.studio.onCanvasResized = {
        showToast(msgCanvasResized)
        exitToGallery()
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
    val toolbarHeightPxState = remember { mutableIntStateOf(0) }
    var toolbarHeightPx by toolbarHeightPxState
    val toolbarHeight = with(LocalDensity.current) { toolbarHeightPx.toDp() }.coerceAtLeast(56.dp)
    val statusTop = toolbarHeight + statusOffset(badgeVisible, !isFreeSketch && controller.hasVariantChip(feuillet))

    // Contenu de la barre de curseurs, en colonne (bords gauche et droit) ou en ligne (haut et bas).
    @Composable
    fun SliderBarContent(horizontal: Boolean) {
        val window = LocalConfiguration.current
        val extraChrome = if (isFreeSketch) 0.dp else 104.dp
        val available = if (horizontal) window.screenWidthDp.dp - 120.dp - extraChrome
            else window.screenHeightDp.dp - toolbarHeight - 130.dp - extraChrome
        val trackLength = (available / 2).coerceIn(48.dp, 120.dp)
        val sizeValueDesc = stringResource(R.string.palette_size_value_px, radiusPx.roundToInt())
        val opacityValueDesc = stringResource(R.string.palette_opacity_value_pct, (opacity * 100).roundToInt())
        val cyclePresetLabel = stringResource(R.string.ux_plaisir_presets_cycle)
        val presetsOpenCd = stringResource(R.string.ux_plaisir_presets_open_cd, radiusPx.roundToInt())
        val sizeSlider: @Composable () -> Unit = {
            VerticalTrackSlider(
                value = radiusPx,
                valueRange = currentDescriptor.minSizePx..currentDescriptor.maxSizePx,
                stepForHaptic = max(1f, (currentDescriptor.maxSizePx - currentDescriptor.minSizePx) / 16f),
                label = stringResource(R.string.slider_size),
                valueDescription = sizeValueDesc,
                haptic = haptic,
                trackLength = trackLength,
                fractionToValue = { f ->
                    BrushSizeScale.fractionToSize(f, currentDescriptor.minSizePx, currentDescriptor.maxSizePx)
                },
                valueToFraction = { v ->
                    BrushSizeScale.sizeToFraction(v, currentDescriptor.minSizePx, currentDescriptor.maxSizePx)
                },
                presets = SizePresets.presetsInRange(
                    preferences.sizePresetsPx,
                    currentDescriptor.minSizePx,
                    currentDescriptor.maxSizePx,
                ),
                cyclePresetLabel = cyclePresetLabel,
                onCyclePreset = {
                    val next = SizePresets.cycleNextPreset(
                        radiusPx,
                        preferences.sizePresetsPx,
                        currentDescriptor.minSizePx,
                        currentDescriptor.maxSizePx,
                    )
                    if (next != null) {
                        radiusPx = next
                        haptic.tick()
                    }
                },
                onValueChange = { radiusPx = it },
                onDragActiveChange = { sizeDragging = it },
            )
        }
        val opacitySlider: @Composable () -> Unit = {
            VerticalTrackSlider(
                value = opacity,
                valueRange = 0.1f..1.0f,
                stepForHaptic = 0.1f,
                label = stringResource(R.string.slider_opacity),
                valueDescription = opacityValueDesc,
                haptic = haptic,
                trackLength = trackLength,
                onValueChange = { opacity = it },
                onDragActiveChange = { opacityDragging = it },
            )
        }
        val sizeText = "${radiusPx.roundToInt()}"
        val opacityText = "${(opacity * 100).roundToInt()}%"
        val activeBrushName = activeCustomBrush?.name
            ?: stringResource(activeExtendedBrush?.nameRes ?: getBrushDescriptor(activeBrush).nameRes)
        val quickToolButton: @Composable () -> Unit = {
            if (!isFreeSketch) {
                val quickToolDesc = if (isEraserSelected) {
                    stringResource(R.string.palette_quick_tool_to_brush, activeBrushName)
                } else {
                    stringResource(R.string.palette_quick_tool_to_eraser, activeBrushName)
                }
                Box(
                    contentAlignment = Alignment.Center,
                    modifier = Modifier
                        .size(48.dp)
                        .clip(CircleShape)
                        .then(
                            if (isEraserSelected) {
                                Modifier.border(2.dp, EsquisseColors.StudioAccent, CircleShape)
                            } else {
                                Modifier
                            },
                        )
                        .clickable(role = Role.Button) {
                            isEraserSelected = FloatingPaletteDock.toggleEraser(isEraserSelected)
                            activePopover = ActivePopover.NONE
                            haptic.pulseClick()
                        }
                        .semantics {
                            contentDescription = quickToolDesc
                        },
                ) {
                    ToolIcon(
                        brushId = if (isEraserSelected) EsquisseConstants.BRUSH_ERASER else activeBrush,
                        tint = if (isEraserSelected) EsquisseColors.StudioAccent else EsquisseColors.StudioPaperDefault,
                    )
                }
            }
        }
        val layerSummary = remember(
            controller.layers,
            controller.activeLayerId,
            controller.maskEditNodeId,
            controller.activeLayerLocked,
        ) {
            PaletteLayerSummary.fromLayers(
                layers = controller.layers,
                activeLayerId = controller.activeLayerId,
                maskEditNodeId = controller.maskEditNodeId,
                isLocked = controller.activeLayerLocked,
            )
        }
        val layerStatusButton: @Composable () -> Unit = {
            if (!isFreeSketch && layerSummary.isVisible) {
                val baseLayerDesc = if (layerSummary.activeName != null) {
                    stringResource(
                        R.string.palette_layer_status,
                        layerSummary.activeIndex1Based.coerceAtLeast(1),
                        layerSummary.layerCount.coerceAtLeast(1),
                        layerSummary.activeName,
                    )
                } else {
                    stringResource(
                        R.string.palette_layer_status_unnamed,
                        layerSummary.activeIndex1Based.coerceAtLeast(1),
                        layerSummary.layerCount.coerceAtLeast(1),
                    )
                }
                val maskStateLabel = if (layerSummary.isMaskEditing) {
                    stringResource(R.string.palette_layer_mask_editing)
                } else {
                    null
                }
                val lockedStateLabel = if (layerSummary.isLocked) {
                    stringResource(R.string.palette_layer_locked)
                } else {
                    null
                }
                val layerStateDesc = listOfNotNull(maskStateLabel, lockedStateLabel).joinToString(", ")
                val badgeTint = if (layerSummary.isMaskEditing || layerSummary.isLocked) {
                    EsquisseColors.StudioAccent
                } else {
                    EsquisseColors.StudioPaperDefault
                }
                val badgeText = layerSummary.badgeTextFor(stringResource(R.string.palette_mask_badge))
                val pillShape = RoundedCornerShape(24.dp)
                Box(
                    contentAlignment = Alignment.Center,
                    modifier = Modifier
                        .defaultMinSize(minWidth = 48.dp, minHeight = 48.dp)
                        .clip(pillShape)
                        .then(
                            if (layerSummary.isMaskEditing) {
                                Modifier.border(1.5.dp, EsquisseColors.StudioAccent, pillShape)
                            } else {
                                Modifier
                            },
                        )
                        .clickable(role = Role.Button) {
                            layersRequest++
                            workspaceMode = WorkspaceMode.ATELIER
                            activePopover = ActivePopover.ATELIER
                            haptic.pulseClick()
                        }
                        .clearAndSetSemantics {
                            contentDescription = baseLayerDesc
                            if (layerStateDesc.isNotEmpty()) {
                                stateDescription = layerStateDesc
                            }
                        }
                        .padding(horizontal = 6.dp, vertical = 4.dp),
                ) {
                    Row(
                        verticalAlignment = Alignment.CenterVertically,
                        horizontalArrangement = Arrangement.spacedBy(2.dp),
                    ) {
                        Icon(
                            imageVector = if (layerSummary.isLocked) Icons.Default.Lock else Icons.Default.Layers,
                            contentDescription = null,
                            tint = badgeTint,
                            modifier = Modifier.size(16.dp),
                        )
                        if (badgeText.isNotEmpty()) {
                            Text(
                                text = badgeText,
                                color = badgeTint,
                                fontSize = 11.sp,
                                fontWeight = FontWeight.SemiBold,
                                maxLines = 1,
                                softWrap = false,
                            )
                        }
                    }
                }
            }
        }
        if (horizontal) {
            quickToolButton()
            Box(
                contentAlignment = Alignment.Center,
                modifier = Modifier
                    .defaultMinSize(minWidth = 48.dp, minHeight = 48.dp)
                    .clip(RoundedCornerShape(10.dp))
                    .clickable(role = Role.Button) { sizePresetsOpen = true }
                    .semantics { contentDescription = presetsOpenCd },
            ) {
                Text(
                    sizeText,
                    color = EsquisseColors.StudioPaperDefault,
                    fontSize = 11.sp,
                    maxLines = 1,
                    softWrap = false,
                    modifier = Modifier.padding(horizontal = 4.dp),
                )
            }
            Box(Modifier.rotateClockwise()) { sizeSlider() }
            Spacer(modifier = Modifier.width(8.dp))
            Text(
                opacityText,
                color = EsquisseColors.StudioPaperDefault,
                fontSize = 11.sp,
                maxLines = 1,
                softWrap = false,
                modifier = Modifier
                    .padding(horizontal = 4.dp)
                    .clearAndSetSemantics {},
            )
            Box(Modifier.rotateClockwise()) { opacitySlider() }
            layerStatusButton()
        } else {
            Column(horizontalAlignment = Alignment.CenterHorizontally) {
                quickToolButton()
                Box(
                    contentAlignment = Alignment.Center,
                    modifier = Modifier
                        .defaultMinSize(minWidth = 48.dp, minHeight = 48.dp)
                        .clip(RoundedCornerShape(10.dp))
                        .clickable(role = Role.Button) { sizePresetsOpen = true }
                        .semantics { contentDescription = presetsOpenCd },
                ) {
                    Text(
                        sizeText,
                        color = EsquisseColors.StudioPaperDefault,
                        fontSize = 11.sp,
                        maxLines = 1,
                        softWrap = false,
                    )
                }
                Spacer(modifier = Modifier.height(4.dp))
                sizeSlider()
                Spacer(modifier = Modifier.height(10.dp))
                Text(
                    opacityText,
                    color = EsquisseColors.StudioPaperDefault,
                    fontSize = 11.sp,
                    maxLines = 1,
                    softWrap = false,
                    modifier = Modifier.clearAndSetSemantics {},
                )
                Spacer(modifier = Modifier.height(4.dp))
                opacitySlider()
                layerStatusButton()
            }
        }
    }

    // ---- Menu Outils, actions rapides et décalque ----
    val tracePickListState = remember { mutableStateOf<List<FeuilletEntry>?>(null) }
    var tracePickList by tracePickListState
    fun openTracePicker() {
        scope.launch {
            tracePickList = sheetOps.listSheets(feuillet.carnetId).filter { it.meta.id != feuillet.meta.id }
        }
    }
    val msgSavedQuick = stringResource(R.string.fb_saved)
    fun selectDrawingTool(useEraser: Boolean) {
        val next = ToolSelection(isEraserSelected, activePopover).tap(useEraser)
        isEraserSelected = next.eraser
        activePopover = next.popover
    }
    fun runQuickAction(act: QuickMenuAction) {
        when (act) {
            QuickMenuAction.UNDO -> canvasView.undo()
            QuickMenuAction.REDO -> canvasView.redo()
            QuickMenuAction.MIRROR -> updateDisplay(controller.display.toggleMirror())
            QuickMenuAction.GRAYSCALE -> updateDisplay(controller.display.toggleGrayscale())
            QuickMenuAction.ERASER -> selectDrawingTool(useEraser = !isEraserSelected)
            QuickMenuAction.EYEDROPPER -> activePopover = ActivePopover.COLOR
            QuickMenuAction.SELECTION -> if (selection.active) selection.finish() else selection.enter()
            QuickMenuAction.NEW_LAYER -> controller.addLayer()
            QuickMenuAction.RESET_VIEW -> atelierActions.onResetView()
            QuickMenuAction.CLEAR_LAYER -> if (controller.activeLayerId >= 0) controller.clearLayer(controller.activeLayerId)
            QuickMenuAction.TOOLS_MENU -> activePopover = ActivePopover.TOOLS
            QuickMenuAction.HISTORY -> atelierActions.onToggleHistory()
            QuickMenuAction.VARIANTS -> {
                controller.loadVariants(scope)
                variantsOpen = true
            }
            QuickMenuAction.SAVE -> {
                canvasView.checkpoint()
                feedback.show(msgSavedQuick, FeedbackKind.SUCCESS)
            }
            QuickMenuAction.LOCK_LAYER -> if (controller.activeLayerId >= 0) controller.toggleLayerLock(controller.activeLayerId)
            QuickMenuAction.QUICK_MENU -> {
                activePopover = ActivePopover.NONE
                quickMenuOpen = true
            }
            QuickMenuAction.LAYERS -> {
                layersRequest++
                workspaceMode = WorkspaceMode.ATELIER
                activePopover = ActivePopover.ATELIER
            }
            QuickMenuAction.BRUSHES -> activePopover = ActivePopover.BRUSHES
            QuickMenuAction.FULLSCREEN -> {
                activePopover = ActivePopover.NONE
                fullScreenMode = !fullScreenMode
            }
            QuickMenuAction.LASSO_FILL -> {
                activePopover = ActivePopover.NONE
                fillActive = false
                historyOpen = false
                workspaceMode = WorkspaceMode.ATELIER
                selection.enterLasso(SelectionAutoAction.FILL)
            }
            QuickMenuAction.LASSO_ERASE -> {
                activePopover = ActivePopover.NONE
                fillActive = false
                historyOpen = false
                workspaceMode = WorkspaceMode.ATELIER
                selection.enterLasso(SelectionAutoAction.ERASE)
            }
        }
    }
    canvasView.quickGesturesLeftHanded = preferences.handedness == Handedness.LEFT_HANDED
    canvasView.quickGestureEnabled = { gesture ->
        !isFreeSketch && preferences.quickGestures[gesture] != null &&
            (!selection.transforming ||
                (gesture != QuickGesture.THREE_FINGER_SWIPE_LEFT && gesture != QuickGesture.THREE_FINGER_SWIPE_RIGHT))
    }
    canvasView.onQuickGesture = { g ->
        preferences.quickGestures[g]?.let { act ->
            haptic.snap()
            runQuickAction(act)
        }
    }
    /** Entre dans l'Atelier panneau ouvert ; déjà dedans, ouvre ou ferme le panneau. */
    fun openAtelierPanel() {
        val showing = workspaceMode == WorkspaceMode.ATELIER && activePopover == ActivePopover.ATELIER
        workspaceMode = WorkspaceMode.ATELIER
        activePopover = if (showing) ActivePopover.NONE else ActivePopover.ATELIER
    }
    fun closeTools(block: () -> Unit) {
        activePopover = ActivePopover.NONE
        haptic.pulseClick()
        block()
    }
    fun toolSections(): List<ToolSection> = listOf(
        ToolSection(
            R.string.tools_section_draw,
            listOf(
                ToolEntry(WorkspaceTool.SELECTION, Icons.Default.Gesture, R.string.sel_start, selection.active) {
                    closeTools { atelierActions.onToggleSelection() }
                },
                ToolEntry(
                    WorkspaceTool.LASSO_FILL,
                    Icons.Default.FormatColorFill,
                    R.string.ux_plaisir_lasso_fill,
                    selection.active && selection.shape == SelectionShape.LASSO && selection.autoAction == SelectionAutoAction.FILL,
                ) {
                    closeTools { runQuickAction(QuickMenuAction.LASSO_FILL) }
                },
                ToolEntry(
                    WorkspaceTool.LASSO_ERASE,
                    Icons.Default.AutoFixNormal,
                    R.string.ux_lasso_erase_tool,
                    selection.active && selection.shape == SelectionShape.LASSO && selection.autoAction == SelectionAutoAction.ERASE,
                ) {
                    closeTools { runQuickAction(QuickMenuAction.LASSO_ERASE) }
                },
                ToolEntry(WorkspaceTool.FILL, Icons.Default.FormatColorFill, R.string.actions_fill, fillActive) {
                    closeTools {
                        fillActive = !fillActive
                        if (fillActive) selection.finish()
                    }
                },
                ToolEntry(WorkspaceTool.GRADIENT, Icons.Default.Opacity, R.string.gradient_title, gradientType != null) {
                    closeTools {
                        gradientType = if (gradientType == null) 0 else null
                        if (gradientType != null) liquifyActive = false
                    }
                },
                ToolEntry(WorkspaceTool.STROKE_PICKER, Icons.Default.Gesture, R.string.stroke_picker_title, strokePickerOpen) {
                    closeTools {
                        strokePickerOpen = !strokePickerOpen
                        strokeTarget = null
                        if (strokePickerOpen) {
                            selection.finish()
                            fillActive = false
                            gradientType = null
                            liquifyActive = false
                            historyOpen = false
                        }
                    }
                },
                ToolEntry(WorkspaceTool.STROKE_ERASER, Icons.Default.History, R.string.stroke_eraser_title, historyOpen) {
                    closeTools {
                        if (!historyOpen) atelierActions.onToggleHistory()
                    }
                },
                ToolEntry(
                    WorkspaceTool.VECTOR_EDIT,
                    Icons.Default.Gesture,
                    R.string.ux_vector_tool_edit,
                    controller.vectorEdit.active,
                ) {
                    closeTools {
                        if (controller.vectorEdit.active) {
                            controller.exitVectorEdit()
                        } else if (controller.layers.any { it.id == controller.activeLayerId && it.isVector }) {
                            atelierActions.onEditVector(controller.activeLayerId)
                        } else {
                            controller.addVectorLayer()
                        }
                    }
                },
                ToolEntry(WorkspaceTool.TEXT, Icons.Default.TextFields, R.string.tool_text, false) {
                    closeTools { atelierActions.onOpenTextTool() }
                },
                ToolEntry(WorkspaceTool.LIQUIFY, Icons.Default.BlurOn, R.string.liquify_title, liquifyActive) {
                    closeTools {
                        liquifyActive = !liquifyActive
                        if (liquifyActive) gradientType = null
                    }
                },
            ),
        ),
        ToolSection(
            R.string.tools_section_guide,
            listOf(
                ToolEntry(WorkspaceTool.RULER, Icons.Default.Straighten, R.string.shape_guide_ruler, shapeGuide.type == 1) {
                    closeTools {
                        shapeGuide = if (shapeGuide.type == 1) shapeGuide.copy(type = 0) else shapeGuide.copy(
                            type = 1,
                            cx = canvasView.canvasWidthPx / 2f,
                            cy = canvasView.canvasHeightPx / 2f,
                        )
                    }
                },
                ToolEntry(WorkspaceTool.ELLIPSE, Icons.Default.RadioButtonUnchecked, R.string.shape_guide_ellipse, shapeGuide.type == 2) {
                    closeTools {
                        shapeGuide = if (shapeGuide.type == 2) shapeGuide.copy(type = 0) else shapeGuide.copy(
                            type = 2,
                            cx = canvasView.canvasWidthPx / 2f,
                            cy = canvasView.canvasHeightPx / 2f,
                        )
                    }
                },
                ToolEntry(WorkspaceTool.PERSPECTIVE, Icons.Default.GridOn, R.string.persp_title, perspectiveState.vpCount > 0) {
                    closeTools {
                        perspectiveState = if (perspectiveState.vpCount > 0) {
                            perspectiveState.copy(vpCount = 0)
                        } else {
                            PerspectiveGuideState.defaults(canvasView.canvasWidthPx, canvasView.canvasHeightPx).copy(vpCount = 1)
                        }
                    }
                },
                ToolEntry(WorkspaceTool.MIRROR, Icons.Default.Flip, R.string.guides_mirror_short, display.mirror) {
                    closeTools { runQuickAction(QuickMenuAction.MIRROR) }
                },
                ToolEntry(WorkspaceTool.SYMMETRY, Icons.Default.Flip, R.string.guides_symmetry, display.hasSymmetry) {
                    closeTools {
                        val shown = controller.display
                        updateDisplay(
                            shown.copy(
                                symmetryMode = if (shown.hasSymmetry) EsquisseConstants.SYM_NONE else EsquisseConstants.SYM_VERTICAL,
                            ),
                        )
                    }
                },
                ToolEntry(WorkspaceTool.GUIDES, Icons.Default.Straighten, R.string.guides_title, guidesEditing) {
                    closeTools {
                        guidesEditing = !guidesEditing
                        if (guidesEditing && guidesX.isEmpty() && guidesY.isEmpty()) {
                            setGuides(listOf(canvasView.canvasWidthPx / 2f), emptyList())
                        }
                    }
                },
                ToolEntry(WorkspaceTool.TRACE, Icons.Default.Layers, R.string.trace_title, traceSheetId != null) {
                    closeTools {
                        if (traceSheetId != null) {
                            traceSheetId = null
                            saveTrace()
                        } else {
                            openTracePicker()
                        }
                    }
                },
                ToolEntry(WorkspaceTool.REFERENCE, Icons.Default.Image, R.string.reference_short, false) {
                    closeTools { atelierActions.onOpenReference() }
                },
            ),
        ),
        ToolSection(
            R.string.tools_section_time,
            listOf(
                ToolEntry(WorkspaceTool.HISTORY, Icons.Default.History, R.string.history_short, historyOpen) {
                    closeTools { atelierActions.onToggleHistory() }
                },
                ToolEntry(WorkspaceTool.VARIANTS, Icons.Default.AccountTree, R.string.variants_title, variantsOpen) {
                    closeTools {
                        controller.loadVariants(scope)
                        variantsOpen = !variantsOpen
                    }
                },
                ToolEntry(WorkspaceTool.ANIMATION, Icons.Default.Movie, R.string.anim_short, animController.active) {
                    closeTools { atelierActions.onToggleAnimation() }
                },
                ToolEntry(WorkspaceTool.FULLSCREEN, Icons.Default.Fullscreen, R.string.ux_plaisir_fullscreen_enter, fullScreenMode) {
                    closeTools { fullScreenMode = !fullScreenMode }
                },
                ToolEntry(
                    WorkspaceTool.FREE_SKETCH, Icons.Default.Casino,
                    R.string.free_sketch_title,
                    isFreeSketch,
                    supportingText = R.string.free_sketch_desc,
                ) {
                    closeTools { atelierActions.onStartFreeSketch(3) }
                },
                ToolEntry(
                    WorkspaceTool.GUIDE,
                    androidx.compose.material.icons.Icons.AutoMirrored.Filled.HelpOutline,
                    R.string.guide_button,
                    showGuideDialog,
                ) {
                    closeTools { showGuideDialog = true }
                },
            ),
        ),
    ).availableIn(workspaceMode)

    val capabilitiesFlow = remember(sheetOps) { sheetOps.capabilitiesFlow() }

    // Une transformation lancée juste avant la sortie de l'Atelier démarre après coup : elle est validée, pas laissée sans barre.
    LaunchedEffect(workspaceMode, selection.transforming, selection.active) {
        if (workspaceMode == WorkspaceMode.CARNET && selection.transforming && !selection.active) {
            selection.commitTransform()
            selection.clear()
        }
    }

    val phoneBarVisible = phone && !isFreeSketch && !fullScreenMode && !selection.transforming && !textTool.active
    // Place laissée à la barre basse par tout ce qui s'aligne en bas de l'écran.
    val phoneBarInset = if (phoneBarVisible) 56.dp else 0.dp

    /** Retour au Carnet : brosse, cadrage et dessin restent ; la sélection est validée puis effacée. */
    fun leaveAtelier() {
        val result = onExitAtelier(
            activeBrushId = activeBrush,
            hasActiveSelection = selection.active || selection.transforming || selection.model.hasSelection,
            activeExtendedBrushId = activeExtendedBrushId,
            activeCustomBrushId = activeCustomBrushId,
        )
        if (result.shouldCommitSelection) selection.finish()
        if (result.shouldClearSelection) selection.clear()
        // Sans contrôle visible dans le Carnet, ces deux outils resteraient actifs à l'insu de l'utilisateur.
        if (controller.studio.cloneActive) controller.studio.toggleClone()
        if (controller.studio.tileablePreview) controller.studio.selectTileableMode(TileableMode.OFF)
        activeBrush = result.activeBrushId
        activeExtendedBrushId = result.activeExtendedBrushId
        activeCustomBrushId = result.activeCustomBrushId
        activePopover = ActivePopover.NONE
        workspaceMode = result.mode
    }

    /** Panneau ouvert : sous la pilule sur tablette, dans la feuille basse sur téléphone. */
    @Composable
    fun PopoverContent(popover: ActivePopover) {
        when (popover) {
            ActivePopover.BRUSHES -> {
                Column {
                    Spacer(modifier = Modifier.height(PilmilSpacing.sm))
                    ProvideBrushPreviewRenderer {
                        BrushPopover(
                        selectedBrushId = activeBrush,
                        selectedCustomBrushId = activeCustomBrushId,
                        isEraserActive = isEraserSelected,
                        previewColorArgb = selectedColor,
                        onOpenColors = { activePopover = ActivePopover.COLOR },
                        customBrushes = customBrushes,
                        brushAdjustments = localBrushAdjustments,
                        onSelectBrush = { brushId ->
                            activeCustomBrushId = null
                            activeExtendedBrushId = null
                            activeBrush = brushId
                            isEraserSelected = false
                            activePopover = ActivePopover.NONE
                            haptic.pulseClick()
                        },
                        onSelectCustomBrush = { custom ->
                            activeCustomBrushId = custom.id
                            activeExtendedBrushId = null
                            activeBrush = custom.basePresetId
                            custom.sizePx?.let { radiusPx = it }
                            custom.opacity?.let { opacity = it }
                            isEraserSelected = false
                            activePopover = ActivePopover.NONE
                            haptic.pulseClick()
                        },
                        onEditPreset = { desc ->
                            brushEditorTarget = BrushEditorTarget.Edit(BrushEditSource.Essential(desc.id))
                        },
                        onCreateCustomBrush = {
                            if (customBrushes.size >= CustomBrushStore.MAX_CUSTOM_BRUSHES) {
                                showToast(msgLimitReached)
                            } else {
                                val base = getBrushDescriptor(activeBrush)
                                val initAdj = activeCustomBrush?.adjustment
                                    ?: activeExtendedBrush?.adjustment
                                    ?: localBrushAdjustments[activeBrush]
                                    ?: BrushAdjustment()
                                brushEditorTarget = BrushEditorTarget.CreateCustom(
                                    base = base,
                                    initial = initAdj,
                                    suggestedName = context.getString(R.string.brush_default_name_fmt, customBrushes.size + 1),
                                )
                            }
                        },
                        onEditCustomBrush = { custom ->
                            brushEditorTarget = BrushEditorTarget.Edit(BrushEditSource.Custom(custom))
                        },
                        onDuplicateCustomBrush = { custom ->
                            if (customBrushes.size >= CustomBrushStore.MAX_CUSTOM_BRUSHES) {
                                showToast(msgLimitReached)
                            } else {
                                val copy = custom.copy(
                                    id = UUID.randomUUID().toString(),
                                    name = "${custom.name} (2)".take(CustomBrushStore.MAX_NAME_LENGTH),
                                )
                                customBrushStore.addOrUpdate(copy)?.let { customBrushes = it }
                            }
                        },
                        onExportCustomBrush = { custom ->
                            pendingExportBrush = custom
                            val safe = custom.name.replace(Regex("[^a-zA-Z0-9_-]"), "_").ifBlank { "brosse" }
                            exportBrushLauncher.launch("$safe.esqbrush")
                        },
                        onDeleteCustomBrush = { custom ->
                            customBrushes = customBrushStore.delete(custom.id)
                            val tipId = custom.adjustment.dynamics?.bitmapTipId ?: -1
                            if (tipId >= 0 && customBrushes.none { it.adjustment.dynamics?.bitmapTipId == tipId }) {
                                brushTipStore.delete(tipId)
                            }
                            if (activeCustomBrushId == custom.id) {
                                activeCustomBrushId = null
                            }
                            showToast(msgBrushDeleted)
                        },
                        onImportCustomBrush = {
                            importBrushLauncher.launch(arrayOf("*/*"))
                        },
                        onExportBrushPack = exportBrushPack,
                        isAtelierMode = WorkspaceFeature.EXTENDED_BRUSHES.availableIn(workspaceMode),
                        deviceClass = deviceClass ?: DeviceClass.MODEST,
                        selectedExtendedBrushId = activeExtendedBrushId,
                        onEditExtendedBrush = { preset ->
                            if (customBrushes.size >= CustomBrushStore.MAX_CUSTOM_BRUSHES) {
                                showToast(msgLimitReached)
                            } else {
                                brushEditorTarget = BrushEditorTarget.Edit(BrushEditSource.Extended(preset))
                            }
                        },
                        onSelectExtendedBrush = { preset ->
                            activeCustomBrushId = null
                            activeExtendedBrushId = preset.id
                            activeBrush = preset.basePresetId
                            radiusPx = preset.defaultSizePx
                            opacity = preset.defaultOpacity
                            isEraserSelected = false
                            activePopover = ActivePopover.NONE
                            haptic.pulseClick()
                        },
                    )
                    }
                }
            }
            ActivePopover.ERASER -> {
                Column {
                    Spacer(modifier = Modifier.height(PilmilSpacing.sm))
                    Surface(
                        color = EsquisseColors.StudioFloatingBg,
                        shape = RoundedCornerShape(16.dp),
                        tonalElevation = 6.dp,
                        modifier = Modifier.studioPanel(220.dp, RoundedCornerShape(16.dp)),
                    ) {
                        Column(
                            verticalArrangement = Arrangement.spacedBy(4.dp),
                            modifier = Modifier.padding(8.dp),
                        ) {
                            ERASER_VARIANTS.forEach { variant ->
                                val selected = eraserVariantId == variant.id
                                Row(
                                    verticalAlignment = Alignment.CenterVertically,
                                    modifier = Modifier
                                        .fillMaxWidth()
                                        .clip(RoundedCornerShape(10.dp))
                                        .heightIn(min = 48.dp)
                                        .background(if (selected) EsquisseColors.StudioSelectedBg else Color.Transparent)
                                        .selectable(selected, role = Role.RadioButton) {
                                            eraserVariantId = variant.id
                                            callbacks.onEraserVariantChange(variant.id)
                                            isEraserSelected = true
                                            activePopover = ActivePopover.NONE
                                            haptic.pulseClick()
                                        }
                                        .padding(horizontal = 12.dp, vertical = 10.dp),
                                ) {
                                    Text(
                                        text = stringResource(variant.nameRes),
                                        color = if (selected) EsquisseColors.StudioAccent else EsquisseColors.StudioPaperDefault,
                                        fontSize = 13.sp,
                                        fontWeight = if (selected) FontWeight.SemiBold else FontWeight.Normal,
                                    )
                                }
                            }
                        }
                    }
                }
            }
            ActivePopover.COLOR -> {
                SketchColorPanel(
                    selectedColor, previousColor, preferences.recentColors,
                    userPalettes, paletteActions, canRestorePalette,
                    onPreview = { argb ->
                        pickedFlatSwatch.value = null
                        selectedColor = argb
                        isEraserSelected = false
                    },
                    onCommit = { argb ->
                        pickedFlatSwatch.value = null
                        if (argb != selectedColor) previousColor = selectedColor
                        selectedColor = argb
                        isEraserSelected = false
                        callbacks.onCommitColor(argb)
                        haptic.pulseClick()
                    },
                )
            }
            ActivePopover.ATELIER -> {
                if (workspaceMode == WorkspaceMode.ATELIER) {
                    AtelierPopoverHost(
                        controller = controller,
                        layersRequest = layersRequest,
                        paperArgb = paperArgb,
                        onPaperChange = { argb ->
                            paperArgb = argb
                            controller.setPaper(argb)
                            callbacks.onFeuilletStyleChanged(argb, GridType.fromCode(display.gridType))
                        },
                        fillActive = fillActive,
                        fillSettings = fillSettings,
                        selectionActive = selection.active,
                        onFillActive = {
                            if (it && controller.guidedFlatsActive && !selection.model.hasSelection) {
                                controller.setGuidedFlats(false)
                                fillActive = false
                                activePopover = ActivePopover.NONE
                                selection.enter()
                            } else {
                                fillActive = it
                                if (it) {
                                    selection.finish()
                                    activePopover = ActivePopover.NONE
                                }
                            }
                        },
                        onFillSettings = { f ->
                            fillTolerance = f.tolerance
                            fillGap = f.gapPx
                            fillRefAll = f.referenceAll
                            callbacks.onColorDropToleranceChange(f.tolerance)
                        },
                        historyOpen = historyOpen,
                        actions = atelierActions,
                        capabilities = capabilitiesFlow,
                        onOpenSettings = { activePopover = ActivePopover.SETTINGS },
                        perspective = perspectiveState,
                        onPerspectiveChange = { perspectiveState = it },
                        onResetPerspective = {
                            val defaults = PerspectiveGuideState.defaults(canvasView.canvasWidthPx, canvasView.canvasHeightPx)
                            perspectiveState = defaults.copy(vpCount = perspectiveState.vpCount, snap = perspectiveState.snap)
                        },
                        stabilizationPct = preferences.stabilizationPct,
                        onStabilizationChange = callbacks.onStabilizationChange,
                        quickShape = preferences.quickShape,
                        onQuickShapeChange = callbacks.onQuickShapeChange,
                        shapeGuide = shapeGuide,
                        onShapeGuideChange = { shapeGuide = it },
                        pickerLayerOnly = pickerLayerOnly,
                        onPickerLayerOnlyChange = { pickerLayerOnly = it },
                        activeColorArgb = selectedColor,
                        gradientType = gradientType,
                        gradientUseSecondColor = gradientUseSecondColor,
                        onGradientSecondColorChange = { gradientUseSecondColor = it },
                        onGradientMode = {
                            gradientType = it
                            if (it != null) {
                                liquifyActive = false
                                activePopover = ActivePopover.NONE
                            }
                        },
                        liquifyActive = liquifyActive,
                        onToggleLiquify = {
                            liquifyActive = !liquifyActive
                            if (liquifyActive) {
                                gradientType = null
                                activePopover = ActivePopover.NONE
                            }
                        },
                        onExitAtelier = ::leaveAtelier,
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
                        gestureProfiles = preferences.gestureProfiles,
                        pressureAvailable = preferences.stylusAutoDetected ||
                            preferences.inputProfile == InputProfile.PRESSURE_STYLUS,
                        quickPinchReset = preferences.quickPinchReset,
                        shadingMode = preferences.shadingMode,
                        shadingAngleDeg = preferences.shadingAngleDeg,
                        showHoverCursor = preferences.showHoverCursor,
                        onToggleStylusOnly = callbacks.onToggleStylusOnly,
                        onPalmThresholdChange = callbacks.onPalmThresholdChange,
                        onChangeHandedness = callbacks.onChangeHandedness,
                        onStringPullChange = callbacks.onStringPullChange,
                        onQuickShapeChange = callbacks.onQuickShapeChange,
                        onGestureProfilesChange = callbacks.onGestureProfilesChange,
                        onQuickPinchResetChange = callbacks.onQuickPinchResetChange,
                        onShadingModeChange = callbacks.onShadingModeChange,
                        onShadingAngleChange = callbacks.onShadingAngleChange,
                        onShowHoverCursorChange = callbacks.onShowHoverCursorChange,
                        quickGestures = preferences.quickGestures,
                        onQuickGestureChange = callbacks.onQuickGestureChange,
                        onResetTips = callbacks.onResetTips,
                        quickMenuTipEnabled = preferences.quickMenuTipEnabled,
                        onQuickMenuTipChange = callbacks.onQuickMenuTipChange,
                        onReplayGestures = {
                            activePopover = ActivePopover.NONE
                            onboardingTipIndex = 0
                            showOnboardingTips = true
                            callbacks.onReplayGestures()
                        },
                        onShowGuide = {
                            activePopover = ActivePopover.NONE
                            showGuideDialog = true
                        },
                        onShowAbout = {
                            activePopover = ActivePopover.NONE
                            showAboutDialog = true
                        },
                        onShowArtistIdentity = {
                            activePopover = ActivePopover.NONE
                            callbacks.onOpenArtistIdentity()
                        },
                        onShowVerifyArtwork = {
                            activePopover = ActivePopover.NONE
                            callbacks.onOpenVerifyArtwork()
                        },
                    )
                }
            }
            ActivePopover.TOOLS -> {
                Column {
                    Spacer(modifier = Modifier.height(PilmilSpacing.sm))
                    ToolsMenu(
                        sections = toolSections(),
                        onQuickMenu = { closeTools { quickMenuOpen = true } },
                        onClose = { activePopover = ActivePopover.NONE },
                    )
                }
            }
            ActivePopover.NONE -> Unit
        }
    }

    val currentViewTransform = ViewTransform(
        panX = savedPanX,
        panY = savedPanY,
        zoom = savedZoom,
        rotationRad = savedRotation,
    )

    canvasView.hoverCursorEnabled = preferences.showHoverCursor && !isFreeSketch && !selection.transforming

    BackHandler(enabled = fullScreenMode && !isFreeSketch && activePopover == ActivePopover.NONE && !quickMenuOpen) {
        fullScreenMode = false
    }

    LaunchedEffect(textTool.active, brushEditorTarget, showGuideDialog, showAboutDialog) {
        if (!textTool.active && brushEditorTarget == null && !showGuideDialog && !showAboutDialog) {
            runCatching { keyboardFocusRequester.requestFocus() }
        }
    }

    fun closeColorDrop() {
        controller.endColorDropSession()
        colorDropState = ColorDropUiState(tolerance = fillTolerance)
    }
    closeColorDropAdjust[0] = {
        if (colorDropState.phase == ColorDropPhase.POST_DROP_ADJUST) closeColorDrop()
    }

    // Un panneau ouvert au clavier ou par un geste en plein écran serait invisible : il en fait sortir.
    LaunchedEffect(activePopover) {
        if (activePopover != ActivePopover.NONE && !isFreeSketch) fullScreenMode = false
    }

    val accessibility = LocalAccessibilityManager.current
    LaunchedEffect(colorDropState.phase, colorDropState.tolerance, colorDropAdjustDragging) {
        if (colorDropState.phase == ColorDropPhase.POST_DROP_ADJUST && !colorDropAdjustDragging) {
            delay(
                accessibility?.calculateRecommendedTimeoutMillis(
                    ColorDropUiState.POST_DROP_AUTO_HIDE_MS,
                    containsText = true,
                    containsControls = true,
                ) ?: ColorDropUiState.POST_DROP_AUTO_HIDE_MS,
            )
            closeColorDrop()
        }
    }

    LaunchedEffect(activePopover, isFreeSketch, selection.active) {
        if (colorDropState.phase == ColorDropPhase.POST_DROP_ADJUST &&
            (activePopover != ActivePopover.NONE || isFreeSketch || selection.active)
        ) {
            closeColorDrop()
        }
    }

    val currentRootColor = rememberUpdatedState(selectedColor)
    val currentDisplayMirror = rememberUpdatedState(display.mirror)
    val currentTransformRef = rememberUpdatedState(currentViewTransform)
    val currentFillRef = rememberUpdatedState(fillSettings)
    val colorDropAllowed = !isFreeSketch && !selection.transforming && !textTool.active

    fun triggerColorDropPreview(cx: Float, cy: Float, argb: Int, tol: Float, force: Boolean, firstInGesture: Boolean = false) {
        val now = android.os.SystemClock.uptimeMillis()
        if (!force && now - colorDropLastPreviewMs[0] < ColorDropUiState.LIVE_PREVIEW_THROTTLE_MS) return
        colorDropLastPreviewMs[0] = now
        val settings = currentFillRef.value.copy(tolerance = tol)
        controller.colorDropFill(cx, cy, argb, settings, firstInGesture = firstInGesture) { ok ->
            // Session fermée (annulation, autre opération) ou refus : le réticule et le bandeau disparaissent.
            if (!ok) colorDropState = ColorDropUiState(tolerance = fillTolerance)
        }
    }

    fun startColorDrop(rootX: Float, rootY: Float) {
        if (!colorDropAllowed || controller.refuseIfLocked()) return
        activePopover = ActivePopover.NONE
        val (cx, cy) = ColorDropMath.screenToCanvasMirrored(
            rootX,
            rootY,
            canvasView.width.toFloat(),
            currentDisplayMirror.value,
            currentTransformRef.value,
        )
        val inside = ColorDropMath.isInsideCanvas(cx, cy, canvasView.canvasWidthPx, canvasView.canvasHeightPx)
        val startTol = fillTolerance
        colorDropHoldAnchor[0] = rootX
        colorDropHoldAnchor[1] = rootY
        colorDropState = ColorDropUiState(
            phase = ColorDropPhase.DRAGGING,
            colorArgb = currentRootColor.value,
            fingerX = rootX,
            fingerY = rootY,
            canvasX = cx,
            canvasY = cy,
            insideCanvas = inside,
            tolerance = startTol,
        )
        colorDropHoldJob[0]?.cancel()
        if (inside) {
            colorDropHoldJob[0] = scope.launch {
                delay(ColorDropUiState.HOLD_THRESHOLD_MS)
                val st = colorDropState
                if (st.phase == ColorDropPhase.DRAGGING && st.insideCanvas) {
                    haptic.pulseClick()
                    colorDropLiveStartTol[0] = st.tolerance
                    colorDropState = st.copy(phase = ColorDropPhase.LIVE_THRESHOLD)
                    triggerColorDropPreview(st.canvasX, st.canvasY, st.colorArgb, st.tolerance, force = true, firstInGesture = true)
                }
            }
        }
    }

    fun moveColorDrop(rootX: Float, rootY: Float, densityPx: Float) {
        val st = colorDropState
        if (st.phase == ColorDropPhase.DRAGGING) {
            val (cx, cy) = ColorDropMath.screenToCanvasMirrored(
                rootX,
                rootY,
                canvasView.width.toFloat(),
                currentDisplayMirror.value,
                currentTransformRef.value,
            )
            val inside = ColorDropMath.isInsideCanvas(cx, cy, canvasView.canvasWidthPx, canvasView.canvasHeightPx)
            val stillRadiusPx = ColorDropUiState.HOLD_STILL_RADIUS_DP * densityPx
            val moved = ColorDropMath.shouldResetHoldAnchor(
                rootX,
                rootY,
                colorDropHoldAnchor[0],
                colorDropHoldAnchor[1],
                stillRadiusPx,
            )
            colorDropState = st.copy(
                fingerX = rootX,
                fingerY = rootY,
                canvasX = cx,
                canvasY = cy,
                insideCanvas = inside,
            )
            if (!inside) {
                colorDropHoldJob[0]?.cancel()
                colorDropHoldAnchor[0] = rootX
                colorDropHoldAnchor[1] = rootY
            } else if (moved || colorDropHoldJob[0]?.isActive != true) {
                colorDropHoldAnchor[0] = rootX
                colorDropHoldAnchor[1] = rootY
                colorDropHoldJob[0]?.cancel()
                colorDropHoldJob[0] = scope.launch {
                    delay(ColorDropUiState.HOLD_THRESHOLD_MS)
                    val cur = colorDropState
                    if (cur.phase == ColorDropPhase.DRAGGING && cur.insideCanvas) {
                        haptic.pulseClick()
                        colorDropLiveStartTol[0] = cur.tolerance
                        colorDropState = cur.copy(phase = ColorDropPhase.LIVE_THRESHOLD)
                        triggerColorDropPreview(cur.canvasX, cur.canvasY, cur.colorArgb, cur.tolerance, force = true, firstInGesture = true)
                    }
                }
            }
        } else if (st.phase == ColorDropPhase.LIVE_THRESHOLD) {
            val nextTol = ColorDropMath.toleranceFromHorizontalDrag(
                startTolerance = colorDropLiveStartTol[0],
                dxPx = rootX - st.fingerX,
                dragSpanPx = ColorDropUiState.THRESHOLD_DRAG_SPAN_DP * densityPx,
            )
            colorDropState = st.copy(tolerance = nextTol)
            triggerColorDropPreview(st.canvasX, st.canvasY, st.colorArgb, nextTol, force = false)
        }
    }

    fun finishColorDrop() {
        colorDropHoldJob[0]?.cancel()
        val st = colorDropState
        if (st.phase == ColorDropPhase.DRAGGING) {
            if (st.insideCanvas) {
                fillTolerance = st.tolerance
                callbacks.onColorDropToleranceChange(st.tolerance)
                haptic.snap()
                val settings = currentFillRef.value.copy(tolerance = st.tolerance)
                controller.colorDropFill(st.canvasX, st.canvasY, st.colorArgb, settings, firstInGesture = true) { ok ->
                    // Geste annulé entre-temps : ne pas rouvrir le bandeau.
                    if (colorDropState.phase == st.phase) {
                        colorDropState = if (ok) st.copy(phase = ColorDropPhase.POST_DROP_ADJUST)
                        else ColorDropUiState(tolerance = fillTolerance)
                    }
                }
            } else {
                controller.endColorDropSession()
                colorDropState = ColorDropUiState(tolerance = fillTolerance)
            }
        } else if (st.phase == ColorDropPhase.LIVE_THRESHOLD) {
            fillTolerance = st.tolerance
            callbacks.onColorDropToleranceChange(st.tolerance)
            haptic.snap()
            val settings = currentFillRef.value.copy(tolerance = st.tolerance)
            controller.colorDropFill(st.canvasX, st.canvasY, st.colorArgb, settings, firstInGesture = false) { ok ->
                if (colorDropState.phase == st.phase) {
                    colorDropState = if (ok) st.copy(phase = ColorDropPhase.POST_DROP_ADJUST)
                    else ColorDropUiState(tolerance = fillTolerance)
                }
            }
        }
    }

    fun cancelColorDrop() {
        colorDropHoldJob[0]?.cancel()
        if (colorDropState.phase == ColorDropPhase.LIVE_THRESHOLD) {
            controller.cancelColorDropPreview()
        } else {
            controller.endColorDropSession()
        }
        colorDropState = ColorDropUiState(tolerance = fillTolerance)
    }

    fun handleShortcut(action: ShortcutAction) {
        // En Croquis libre, aucun raccourci : le plein écran, sans effet visible, surprendrait à la sortie.
        if (isFreeSketch) return
        when (action) {
            ShortcutAction.UNDO -> canvasView.undo()
            ShortcutAction.REDO -> canvasView.redo()
            ShortcutAction.TOOL_BRUSH -> selectDrawingTool(useEraser = false)
            ShortcutAction.TOOL_ERASER -> selectDrawingTool(useEraser = true)
            ShortcutAction.TOOL_EYEDROPPER -> activePopover = ActivePopover.COLOR
            ShortcutAction.TOOL_FILL -> {
                // Éteindre reste possible ; allumer exige l'outil, et ne valide pas une transformation au passage.
                if (fillActive) {
                    fillActive = false
                } else if (WorkspaceTool.FILL.availableIn(workspaceMode) && !selection.transforming) {
                    fillActive = true
                    selection.finish()
                }
            }
            ShortcutAction.TOOL_LASSO -> {
                fillActive = false
                historyOpen = false
                workspaceMode = WorkspaceMode.ATELIER
                selection.enterLasso(SelectionAutoAction.SELECT)
            }
            ShortcutAction.TOOL_LASSO_FILL -> runQuickAction(QuickMenuAction.LASSO_FILL)
            ShortcutAction.TOOL_LASSO_ERASE -> runQuickAction(QuickMenuAction.LASSO_ERASE)
            ShortcutAction.TOOL_TEXT -> atelierActions.onOpenTextTool()
            ShortcutAction.BRUSH_SMALLER -> {
                radiusPx = KeyboardShortcuts.stepBrushSize(
                    radiusPx, larger = false, currentDescriptor.minSizePx, currentDescriptor.maxSizePx,
                )
            }
            ShortcutAction.BRUSH_LARGER -> {
                radiusPx = KeyboardShortcuts.stepBrushSize(
                    radiusPx, larger = true, currentDescriptor.minSizePx, currentDescriptor.maxSizePx,
                )
            }
            ShortcutAction.ZOOM_IN -> canvasView.scaleViewBy(1.25f)
            ShortcutAction.ZOOM_OUT -> canvasView.scaleViewBy(0.8f)
            ShortcutAction.RESET_VIEW -> atelierActions.onResetView()
            ShortcutAction.TOGGLE_MIRROR -> runQuickAction(QuickMenuAction.MIRROR)
            ShortcutAction.TOGGLE_GRAYSCALE -> runQuickAction(QuickMenuAction.GRAYSCALE)
            ShortcutAction.TOGGLE_FULLSCREEN -> {
                activePopover = ActivePopover.NONE
                fullScreenMode = !fullScreenMode
            }
            ShortcutAction.NEW_LAYER -> controller.addLayer()
            ShortcutAction.ESCAPE -> when {
                innovations.radialOpen -> innovations.radialOpen = false
                quickMenuOpen -> quickMenuOpen = false
                activePopover != ActivePopover.NONE -> activePopover = ActivePopover.NONE
                sizePresetsOpen -> sizePresetsOpen = false
                // Pendant le geste, Échap retire l'aperçu ; une fois relâché, le remplissage est gardé.
                colorDropState.phase == ColorDropPhase.POST_DROP_ADJUST -> closeColorDrop()
                colorDropState.active -> cancelColorDrop()
                fullScreenMode -> fullScreenMode = false
                selection.transforming -> selection.cancelTransform()
                selection.active -> selection.finish()
                fillActive -> fillActive = false
            }
        }
    }

    Box(
        modifier = Modifier
            .fillMaxSize()
            .onSizeChanged { rootSize = it }
            .focusRequester(keyboardFocusRequester)
            .focusable()
            .onPreviewKeyEvent { keyEvent ->
                if (keyEvent.type != KeyEventType.KeyDown) return@onPreviewKeyEvent false
                // Champ de saisie actif (renommage de calque…) : les touches lui reviennent.
                if (view.onCheckIsTextEditor() || textTool.active || brushEditorTarget != null ||
                    showGuideDialog || showAboutDialog
                ) {
                    return@onPreviewKeyEvent false
                }
                val action = KeyboardShortcuts.resolveShortcut(
                    keyCode = keyEvent.nativeKeyEvent.keyCode,
                    isCtrlOrMeta = keyEvent.isCtrlPressed || keyEvent.isMetaPressed,
                    isShift = keyEvent.isShiftPressed,
                    isAlt = keyEvent.isAltPressed,
                    isRepeat = keyEvent.nativeKeyEvent.repeatCount > 0,
                ) ?: return@onPreviewKeyEvent false
                handleShortcut(action)
                true
            }
            .background(EsquisseColors.StudioWorkspaceBg),
    ) {
        CanvasSurface(
            view = canvasView,
            modifier = Modifier.fillMaxSize(),
        )
        HoverCursorOverlay(
            state = canvasView.hoverCursorState,
            brushRadiusPxProvider = { radiusPx },
            zoomProvider = { currentViewTransform.zoom },
            enabled = preferences.showHoverCursor && !isFreeSketch && !selection.transforming,
        )

        // Axes de symétrie et guides de perspective en surimpression (hors document)
        if (!isFreeSketch) {
            SketchCanvasAids(
                proportionGrid = innovations.panel.proportionGrid,
                display = display,
                currentViewTransform = currentViewTransform,
                canvasView = canvasView,
                updateDisplay = { updateDisplay(it) },
                controller = controller,
                traceBitmapState = traceBitmapState,
                traceOpacityState = traceOpacityState,
                selection = selection,
                shapeGuideState = shapeGuideState,
                perspectiveStateState = perspectiveStateState,
                guidesXState = guidesXState,
                guidesYState = guidesYState,
                guidesEditingState = guidesEditingState,
                setGuides = { xs, ys -> setGuides(xs, ys) },
                workspaceModeState = workspaceModeState,
                activePopoverState = activePopoverState,
                historyOpenState = historyOpenState,
                historyTickProvider = { historyTick },
                liquifyActiveState = liquifyActiveState,
                liquifySettingsState = liquifySettingsState,
                phoneBarInset = phoneBarInset,
            )
            val comicBoard = controller.comicBoard
            if (comicBoard.enabled) {
                val dpi = fr.pilmil.esquisse.atelier.ComicBoardConfig.dpiFor(
                    controller.physicalPaper,
                    controller.canvasWidthPx,
                )
                val panels = comicBoard.panels(controller.canvasWidthPx, controller.canvasHeightPx, dpi)
                val bleedPx = comicBoard.bleedPx(dpi)
                Canvas(modifier = Modifier.fillMaxSize()) {
                    val transform = currentViewTransform
                    val mirror = currentDisplayMirror.value
                    val accent = EsquisseColors.StudioAccent

                    fun toScreen(x: Float, y: Float): Offset {
                        val point = transform.canvasToScreen(x, y)
                        return Offset(if (mirror) size.width - point.x else point.x, point.y)
                    }

                    fun drawGuide(left: Float, top: Float, right: Float, bottom: Float, alpha: Float) {
                        val corners = listOf(
                            toScreen(left, top),
                            toScreen(right, top),
                            toScreen(right, bottom),
                            toScreen(left, bottom),
                        )
                        corners.forEachIndexed { index, corner ->
                            drawLine(
                                color = accent.copy(alpha = alpha),
                                start = corner,
                                end = corners[(index + 1) % corners.size],
                                strokeWidth = 1.dp.toPx(),
                            )
                        }
                    }

                    if (bleedPx > 0f) {
                        drawGuide(
                            bleedPx,
                            bleedPx,
                            controller.canvasWidthPx - bleedPx,
                            controller.canvasHeightPx - bleedPx,
                            alpha = 0.55f,
                        )
                    }
                    panels.forEach { panel ->
                        drawGuide(panel.leftPx, panel.topPx, panel.rightPx, panel.bottomPx, alpha = 0.9f)
                    }
                }
            }
            SketchGradientOverlay(
                gradientTypeState = gradientTypeState,
                gradientUseSecondColor = gradientUseSecondColor,
                preferences = preferences,
                selectedColorState = selectedColorState,
                display = display,
                phoneBarInset = phoneBarInset,
                currentViewTransform = currentViewTransform,
                controller = controller,
            )
        }

        SketchStrokePickerOverlay(
            strokePickerOpenState = strokePickerOpenState,
            strokeTargetState = strokeTargetState,
            isFreeSketch = isFreeSketch,
            currentViewTransform = currentViewTransform,
            display = display,
            controller = controller,
            phoneBarInset = phoneBarInset,
        )

        if (textTool.active) {
            TextPlacementOverlay(
                state = textTool,
                colorArgb = selectedColor,
                transform = currentViewTransform,
                mirror = display.mirror,
                onMove = { nx, ny -> textTool = textTool.copy(canvasX = nx, canvasY = ny) },
                fonts = importedFonts,
                canvasWidth = feuillet.meta.widthPx.takeIf { it > 0 } ?: 1200,
                canvasHeight = feuillet.meta.heightPx.takeIf { it > 0 } ?: 1920,
            )
        }

        // Amorce « Briser la glace » en surimpression Compose (hors document)
        if (onboardingState.icebreakerActive) {
            IcebreakerComposeOverlay(
                canvasWidth = feuillet.meta.widthPx.takeIf { it > 0 } ?: 1200,
                canvasHeight = feuillet.meta.heightPx.takeIf { it > 0 } ?: 1920,
                viewTransform = currentViewTransform,
                onDismiss = callbacks.onDismissIcebreaker,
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

        SketchReferenceWindow(
            referenceStateState = referenceStateState,
            referenceBitmapState = referenceBitmapState,
            referenceRevisionState = referenceRevisionState,
            referenceRemovedState = referenceRemovedState,
            rootSizeState = rootSizeState,
            chromeFade = chromeFade,
            persistReference = { persistReference(it) },
            feuillet = feuillet,
            scope = scope,
            previousColorState = previousColorState,
            selectedColorState = selectedColorState,
            isEraserSelectedState = isEraserSelectedState,
            callbacks = callbacks,
            haptic = haptic,
            onAddImages = pickReferences,
        )

        // Interface normale (masquée pendant le mode Croquis libre et le plein écran)
        if (!isFreeSketch && !fullScreenMode) {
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
                        .safeDrawingPadding()
                        .padding(top = 10.dp, start = 12.dp, end = 12.dp)
                        .chromeAlpha(chromeFade),
                ) {
                    if (phone) {
                        val msgSaved = stringResource(R.string.fb_saved)
                        PhoneTopBar(
                            onBack = { exitToGallery() },
                            backEnabled = !isExiting,
                            canUndo = canUndo,
                            canRedo = canRedo,
                            onUndo = { canvasView.undo() },
                            onRedo = { canvasView.redo() },
                            inAtelier = workspaceMode == WorkspaceMode.ATELIER,
                            onAtelier = {
                                openAtelierPanel()
                                haptic.pulseClick()
                            },
                            menu = listOf(
                                PhoneMenuEntry(R.string.quick_menu_title) {
                                    activePopover = ActivePopover.NONE
                                    quickMenuOpen = true
                                },
                                PhoneMenuEntry(R.string.history_short) { atelierActions.onToggleHistory() },
                                PhoneMenuEntry(R.string.variants_title) { runQuickAction(QuickMenuAction.VARIANTS) },
                                PhoneMenuEntry(R.string.action_reset_view) { atelierActions.onResetView() },
                                PhoneMenuEntry(R.string.atelier_settings) { activePopover = ActivePopover.SETTINGS },
                            ),
                            modifier = Modifier.onSizeChanged { toolbarHeightPx = it.height },
                        ) {
                            SaveIndicator(
                                changeTick = { historyTick },
                                onSaveNow = {
                                    canvasView.checkpoint()
                                    haptic.confirm()
                                    feedback.show(msgSaved, FeedbackKind.SUCCESS)
                                },
                                contentDescription = stringResource(R.string.save_indicator_cd),
                            )
                        }
                    } else {
                        SketchToolPill(
                            exitToGallery = { exitToGallery() },
                            isExitingState = isExitingState,
                            toolbarHeightPxState = toolbarHeightPxState,
                            historyTickProvider = { historyTick },
                            canvasView = canvasView,
                            haptic = haptic,
                            feedback = feedback,
                            activeBrushState = activeBrushState,
                            isEraserSelectedState = isEraserSelectedState,
                            selectDrawingTool = { selectDrawingTool(it) },
                            selectedColorState = selectedColorState,
                            activePopoverState = activePopoverState,
                            colorDropAllowed = colorDropAllowed,
                            startColorDrop = { x, y -> startColorDrop(x, y) },
                            moveColorDrop = { x, y, d -> moveColorDrop(x, y, d) },
                            finishColorDrop = { finishColorDrop() },
                            cancelColorDrop = { cancelColorDrop() },
                            canUndoState = canUndoState,
                            canRedoState = canRedoState,
                            workspaceModeState = workspaceModeState,
                            openAtelierPanel = { openAtelierPanel() },
                            quickMenuOpenState = quickMenuOpenState,
                        )
                    }

                    SketchTopBanners(
                        badgeVisible = badgeVisible,
                        selection = selection,
                        controller = controller,
                        feuillet = feuillet,
                        isFreeSketch = isFreeSketch,
                        preferences = preferences,
                        variantsOpenState = variantsOpenState,
                        historyOpenState = historyOpenState,
                        callbacks = callbacks,
                        phone = phone,
                        onboardingState = onboardingState,
                        traceSheetIdState = traceSheetIdState,
                        traceTitleState = traceTitleState,
                        traceOpacityState = traceOpacityState,
                        saveTrace = { saveTrace() },
                        guidesEditingState = guidesEditingState,
                        guidesXState = guidesXState,
                        guidesYState = guidesYState,
                        setGuides = { xs, ys -> setGuides(xs, ys) },
                        canvasView = canvasView,
                    )

                    // Popovers ancrés sous la pilule (tablette)
                    if (!phone) AnimatedContent(
                        targetState = activePopover,
                        transitionSpec = {
                            (fadeIn(tween(140)) + scaleIn(
                                initialScale = 0.96f,
                                transformOrigin = TransformOrigin(0.5f, 0f),
                                animationSpec = tween(140),
                            )) togetherWith fadeOut(tween(100))
                        },
                        modifier = Modifier.weight(1f, fill = false).verticalScroll(rememberScrollState()),
                        label = "popover",
                    ) { popover ->
                        PopoverContent(popover)
                    }

                    ProvideBrushPreviewRenderer {
                        SketchBrushEditor(
                            brushEditorTargetState = brushEditorTargetState,
                            activeBrushState = activeBrushState,
                            activeCustomBrushIdState = activeCustomBrushIdState,
                            activeExtendedBrushIdState = activeExtendedBrushIdState,
                            isEraserSelectedState = isEraserSelectedState,
                            activePopoverState = activePopoverState,
                            radiusPxState = radiusPxState,
                            opacityState = opacityState,
                            selectedColorState = selectedColorState,
                            customBrushesState = customBrushesState,
                            localBrushAdjustments = localBrushAdjustments,
                            customBrushStore = customBrushStore,
                            msgLimitReached = msgLimitReached,
                            showToast = { showToast(it) },
                            callbacks = callbacks,
                        )
                    }

                    SketchSandboxPills(
                        onboardingState = onboardingState,
                        activePopoverState = activePopoverState,
                        callbacks = callbacks,
                        showOnboardingTipsState = showOnboardingTipsState,
                        onboardingTipIndexState = onboardingTipIndexState,
                        showGuideDialogState = showGuideDialogState,
                        preferences = preferences,
                    )
                }

                if (!phone) {
                    SketchSliderDock(
                        preferences = preferences,
                        haptic = haptic,
                        callbacks = callbacks,
                        toolbarHeight = toolbarHeight,
                        chromeFade = chromeFade,
                        sliderBar = { SliderBarContent(it) },
                    )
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

            if (phoneBarVisible) {
                SketchPhoneControls(
                    chromeFade = chromeFade,
                    slidersOpenState = slidersOpenState,
                    radiusPxState = radiusPxState,
                    opacityState = opacityState,
                    currentDescriptor = currentDescriptor,
                    sizeDraggingState = sizeDraggingState,
                    opacityDraggingState = opacityDraggingState,
                    preferences = preferences,
                    callbacks = callbacks,
                    haptic = haptic,
                    activeBrushState = activeBrushState,
                    isEraserSelectedState = isEraserSelectedState,
                    selectDrawingTool = { selectDrawingTool(it) },
                    selectedColorState = selectedColorState,
                    activePopoverState = activePopoverState,
                    colorDropAllowed = colorDropAllowed,
                    startColorDrop = { x, y -> startColorDrop(x, y) },
                    moveColorDrop = { x, y, d -> moveColorDrop(x, y, d) },
                    finishColorDrop = { finishColorDrop() },
                    cancelColorDrop = { cancelColorDrop() },
                )
            }
            SketchPromptBanner(
                promptBannerState = promptBannerState,
                onboardingState = onboardingState,
                selection = selection,
                phoneBarInset = phoneBarInset,
                chromeFade = chromeFade,
            )
        } else if (fullScreenMode && !isFreeSketch) {
            SketchFullScreenExit(
                fullScreenModeState = fullScreenModeState,
            )
        } else {
            SketchFreeSketchBadge(
                freeSketchRemainingSecState = freeSketchRemainingSecState,
            )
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

        val target = strokeTarget?.takeIf { it.step > 0 && strokePickerOpen && !isFreeSketch }
        if (target != null) {
            StrokeRemovalDialog(
                controller = controller,
                target = target,
                onClose = { strokeTarget = null },
                onConfirm = {
                    strokeTarget = null
                    controller.removeStroke(target.x, target.y, target.tolerance, target.step, target.layerId) {}
                },
            )
        }

        SketchTimePanels(
            historyOpenState = historyOpenState,
            isFreeSketch = isFreeSketch,
            controller = controller,
            scope = scope,
            phoneBarInset = phoneBarInset,
            chromeFade = chromeFade,
            preferences = preferences,
            callbacks = callbacks,
            variantsOpenState = variantsOpenState,
            feedback = feedback,
            haptic = haptic,
            feuillet = feuillet,
            variantActions = variantActions,
            animController = animController,
            historyTickProvider = { historyTick },
        )

        SketchTextToolBar(
            textToolState = textToolState,
            selectedColorState = selectedColorState,
            controller = controller,
            importedFontsState = importedFontsState,
            fontNoticeState = fontNoticeState,
            onImportFont = { fontPicker.launch(arrayOf("*/*")) },
            phoneBarInset = phoneBarInset,
        )

        SketchWorkspacePrototype(
            context = context,
            controller = controller,
            preferences = preferences,
            isFreeSketch = isFreeSketch,
            activeBrushState = activeBrushState,
            activeCustomBrushIdState = activeCustomBrushIdState,
            activeExtendedBrushIdState = activeExtendedBrushIdState,
            isEraserSelectedState = isEraserSelectedState,
            selectedColorState = selectedColorState,
            previousColorState = previousColorState,
            callbacks = callbacks,
            runQuickAction = { runQuickAction(it) },
            activePopoverState = activePopoverState,
        )

        SketchQuickMenuAndSelection(
            quickMenuOpenState = quickMenuOpenState,
            isFreeSketch = isFreeSketch,
            preferences = preferences,
            callbacks = callbacks,
            runQuickAction = { runQuickAction(it) },
            selection = selection,
            phoneBarInset = phoneBarInset,
            chromeFade = chromeFade,
        )

        if (phone && !isFreeSketch) {
            // Au-dessus des barres du bas (sélection, historique). Dernier panneau montré : la feuille garde son contenu pendant sa sortie.
            val lastPopover = remember { arrayOf(ActivePopover.NONE) }
            if (activePopover != ActivePopover.NONE) lastPopover[0] = activePopover
            AnimatedVisibility(
                visible = activePopover != ActivePopover.NONE && !selection.transforming,
                enter = slideInVertically(tween(180)) { it } + fadeIn(tween(120)),
                exit = slideOutVertically(tween(140)) { it } + fadeOut(tween(120)),
                modifier = Modifier.align(Alignment.BottomCenter),
            ) {
                val shown = lastPopover[0]
                StudioBottomSheet(
                    title = stringResource(shown.titleRes()),
                    onClose = { activePopover = ActivePopover.NONE },
                    headerAction = { if (shown == ActivePopover.ATELIER) ExitAtelierButton(::leaveAtelier) },
                ) { PopoverContent(shown) }
            }
        }

        SketchStatusPills(
            referenceRemovedState = referenceRemovedState,
            referenceStateState = referenceStateState,
            persistReference = { persistReference(it) },
            phoneBarInset = phoneBarInset,
            controller = controller,
            fillActiveState = fillActiveState,
            isFreeSketch = isFreeSketch,
            fillGap = fillGap,
            statusTop = statusTop,
            selection = selection,
            selectionVersion = selectionVersion,
            chromeFade = chromeFade,
        )

        if (!isFreeSketch) {
            InnovationsOverlays(
                state = innovations,
                display = display,
                topPadding = statusTop,
                onSelectTool = { useEraser -> selectDrawingTool(useEraser) },
                onQuickAction = { act -> runQuickAction(act) },
                onPickSwatch = { argb ->
                    if (argb != selectedColor) previousColor = selectedColor
                    selectedColor = argb
                    isEraserSelected = false
                    callbacks.onCommitColor(argb)
                },
                onPickStudyImages = pickReferences,
                live = InnovationsLive(
                    canvasView = canvasView,
                    drawing = strokeDrawing,
                    revision = { historyTick },
                    fade = { chromeFade.alpha.value },
                    feuilletDir = feuillet.dir,
                    images = referenceState?.images.orEmpty(),
                    showReference = { index ->
                        referenceState?.let {
                            val next = fr.pilmil.esquisse.reference.ReferenceBoard.select(it, index)
                            applyReference(
                                next, referenceStateState, referenceBitmapState, referenceRevisionState,
                            ) { s -> persistReference(s) }
                        }
                    },
                ),
            )
        }

        SketchDialogs(
            onboardingState = onboardingState,
            callbacks = callbacks,
            controller = controller,
            scope = scope,
            showAboutDialogState = showAboutDialogState,
            showGuideDialogState = showGuideDialogState,
            tracePickListState = tracePickListState,
            startTrace = { startTrace(it) },
        )

        SketchVectorEdit(
            controller = controller,
            currentViewTransform = currentViewTransform,
            display = display,
            rootSizeState = rootSizeState,
            selectedColorState = selectedColorState,
            statusTop = statusTop,
            isFreeSketch = isFreeSketch,
            fullScreenModeState = fullScreenModeState,
            selection = selection,
            textToolState = textToolState,
            phoneBarInset = phoneBarInset,
            fillActiveState = fillActiveState,
        )

        ColorDropOverlay(
            state = colorDropState,
            rootWidthPx = rootSize.width.toFloat(),
            rootHeightPx = rootSize.height.toFloat(),
            topOffsetDp = statusTop.value,
            onAdjustTolerance = { nextTol ->
                fillTolerance = nextTol
                colorDropState = colorDropState.copy(tolerance = nextTol)
                callbacks.onColorDropToleranceChange(nextTol)
                val st = colorDropState
                triggerColorDropPreview(st.canvasX, st.canvasY, st.colorArgb, nextTol, force = false)
            },
            onAdjustDragState = { dragging ->
                val released = colorDropAdjustDragging && !dragging
                colorDropAdjustDragging = dragging
                // La limite de fréquence a pu écarter la dernière valeur du curseur.
                val st = colorDropState
                if (released && st.phase == ColorDropPhase.POST_DROP_ADJUST) {
                    triggerColorDropPreview(st.canvasX, st.canvasY, st.colorArgb, st.tolerance, force = true)
                }
            },
            onDismissAdjust = { closeColorDrop() },
        )

        SketchSizePresets(
            sizePresetsOpenState = sizePresetsOpenState,
            radiusPxState = radiusPxState,
            preferences = preferences,
            currentDescriptor = currentDescriptor,
            haptic = haptic,
            callbacks = callbacks,
        )

        QuickShapePulse(shapePulseX, shapePulseY, shapePulseNonce, Modifier.fillMaxSize())

        // Retours d'action (toast animé, avec « Annuler » quand l'action s'annule)
        ActionFeedbackHost(
            state = feedback,
            modifier = Modifier
                .align(Alignment.BottomCenter)
                .navigationBarsPadding()
                .padding(bottom = (if (selection.active) 150.dp else 66.dp) + phoneBarInset),
        )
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
private fun VerticalTrackSlider(
    value: Float,
    valueRange: ClosedFloatingPointRange<Float>,
    stepForHaptic: Float,
    label: String,
    valueDescription: String,
    haptic: HapticFeedback,
    trackLength: Dp,
    fractionToValue: (Float) -> Float = { f ->
        val span = (valueRange.endInclusive - valueRange.start).coerceAtLeast(1e-4f)
        valueRange.start + f.coerceIn(0f, 1f) * span
    },
    valueToFraction: (Float) -> Float = { v ->
        val span = (valueRange.endInclusive - valueRange.start).coerceAtLeast(1e-4f)
        ((v - valueRange.start) / span).coerceIn(0f, 1f)
    },
    presets: List<Float> = emptyList(),
    cyclePresetLabel: String? = null,
    onCyclePreset: (() -> Unit)? = null,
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
            .height(trackLength)
            .semantics(mergeDescendants = true) {
                contentDescription = label
                stateDescription = valueDescription
                progressBarRangeInfo = ProgressBarRangeInfo(
                    current = fraction,
                    range = 0f..1f,
                    steps = SliderAccessibilityMath.DEFAULT_STEP_COUNT,
                )
                setProgress { targetFraction ->
                    val clamped = SliderAccessibilityMath.coerceFraction(targetFraction)
                    onValueChange(fractionToValue(clamped))
                    haptic.tick()
                    true
                }
                if (cyclePresetLabel != null && onCyclePreset != null && presets.isNotEmpty()) {
                    customActions = listOf(
                        CustomAccessibilityAction(cyclePresetLabel) {
                            onCyclePreset()
                            true
                        },
                    )
                }
            }
            .pointerInput(valueRange, fractionToValue) {
                detectTapGestures { offset ->
                    val f = (1f - (offset.y / size.height.toFloat())).coerceIn(0f, 1f)
                    val newVal = fractionToValue(f)
                    lastBucket = ((newVal - valueRange.start) / stepForHaptic).toInt()
                    haptic.tick()
                    onValueChange(newVal)
                }
            }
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
                        haptic.tick()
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
                color = Color(0x6BFFFFFF),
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
            presets.forEach { preset ->
                val pf = valueToFraction(preset).coerceIn(0f, 1f)
                val py = size.height * (1f - pf)
                val halfTick = 6.dp.toPx()
                drawLine(
                    color = EsquisseColors.StudioPaperDefault.copy(alpha = 0.78f),
                    start = Offset(size.width * 0.5f - halfTick, py),
                    end = Offset(size.width * 0.5f + halfTick, py),
                    strokeWidth = 2.dp.toPx(),
                )
            }
            drawCircle(
                color = EsquisseColors.StudioPaperDefault,
                radius = if (isDragging) 8.5.dp.toPx() else 7.dp.toPx(),
                center = Offset(size.width * 0.5f, size.height - fillH),
            )
        }
    }
}

private fun ActivePopover.titleRes(): Int = when (this) {
    ActivePopover.NONE, ActivePopover.BRUSHES -> R.string.tool_brushes_menu
    ActivePopover.ERASER -> R.string.tool_eraser
    ActivePopover.COLOR -> R.string.color_swatch
    ActivePopover.ATELIER -> R.string.atelier_workspace_label
    ActivePopover.SETTINGS -> R.string.settings_title
    ActivePopover.TOOLS -> R.string.tools_menu_title
}

/** Délai pendant lequel une référence fermée peut être rétablie. */
private const val REFERENCE_UNDO_MS = 4_000L

internal const val TIP_QUICK_MENU = "quick_menu_intro"
internal const val TIP_HISTORY = "history_intro"
internal const val TIP_VARIANT = "variant_arrival"
internal const val TIP_SLIDER_DOCK = "slider_dock"
private const val TRACE_MAX_SIDE = 1280

@Composable
private fun StrokeRemovalDialog(
    controller: AtelierController,
    target: StrokeRemovalTarget,
    onClose: () -> Unit,
    onConfirm: () -> Unit,
) {
    // Avant et après le trait : on voit ce que le retrait enlève. Deux tailles distinctes pour deux demandes simultanées.
    var before by remember(target) { mutableStateOf<Bitmap?>(null) }
    var after by remember(target) { mutableStateOf<Bitmap?>(null) }
    DisposableEffect(target) {
        var open = true
        controller.requestPreview(target.step - 1, PREVIEW_BEFORE_SIDE) { if (open) before = it }
        controller.requestPreview(target.step, PREVIEW_AFTER_SIDE) { if (open) after = it }
        onDispose {
            open = false
            controller.endPreview()
        }
    }
    AlertDialog(
        onDismissRequest = onClose,
        title = { Text(stringResource(R.string.stroke_picker_confirm, target.step)) },
        text = {
            Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                listOf(before to R.string.stroke_picker_before, after to R.string.stroke_picker_after).forEach { (bitmap, label) ->
                    Column(modifier = Modifier.weight(1f), horizontalAlignment = Alignment.CenterHorizontally) {
                        bitmap?.let { Image(it.asImageBitmap(), stringResource(label), modifier = Modifier.fillMaxWidth()) }
                        Text(stringResource(label))
                    }
                }
            }
        },
        confirmButton = {
            TextButton(onClick = onConfirm) { Text(stringResource(R.string.history_selective_undo)) }
        },
        dismissButton = {
            TextButton(onClick = onClose) { Text(stringResource(R.string.action_cancel)) }
        },
    )
}

private const val PREVIEW_BEFORE_SIDE = 223
private const val PREVIEW_AFTER_SIDE = 224

internal data class StrokeRemovalTarget(val x: Float, val y: Float, val tolerance: Float, val step: Int, val layerId: Int)

@OptIn(ExperimentalLayoutApi::class)
@Composable
internal fun SizePresetsDialog(
    currentSizePx: Float,
    presets: List<Float>,
    minSizePx: Float,
    maxSizePx: Float,
    onSelect: (Float) -> Unit,
    onSaveCurrent: () -> Unit,
    onRemove: (Float) -> Unit,
    onDismiss: () -> Unit,
) {
    val curPx = currentSizePx.roundToInt()
    val usable = SizePresets.presetsInRange(presets, minSizePx, maxSizePx)
    AlertDialog(
        onDismissRequest = onDismiss,
        containerColor = EsquisseColors.StudioFloatingBg,
        title = {
            Text(
                stringResource(R.string.ux_plaisir_presets_title),
                color = EsquisseColors.StudioPaperDefault,
                fontSize = 16.sp,
                fontWeight = FontWeight.SemiBold,
            )
        },
        text = {
            Column(verticalArrangement = Arrangement.spacedBy(10.dp)) {
                if (usable.isEmpty()) {
                    Text(
                        stringResource(R.string.ux_plaisir_presets_empty),
                        color = EsquisseColors.StudioMutedLight,
                        fontSize = 13.sp,
                    )
                } else {
                    FlowRow(
                        horizontalArrangement = Arrangement.spacedBy(8.dp),
                        verticalArrangement = Arrangement.spacedBy(8.dp),
                    ) {
                        usable.forEach { preset ->
                            val px = preset.roundToInt()
                            Row(
                                verticalAlignment = Alignment.CenterVertically,
                                modifier = Modifier
                                    .clip(RoundedCornerShape(12.dp))
                                    .background(EsquisseColors.StudioFloatingElevated)
                                    .border(
                                        1.dp,
                                        if (kotlin.math.abs(currentSizePx - preset) < 0.75f) {
                                            EsquisseColors.StudioAccent
                                        } else {
                                            EsquisseColors.StudioBorder
                                        },
                                        RoundedCornerShape(12.dp),
                                    ),
                            ) {
                                TextButton(
                                    onClick = { onSelect(preset) },
                                    modifier = Modifier.defaultMinSize(minWidth = 48.dp, minHeight = 48.dp),
                                ) {
                                    Text("$px px", color = EsquisseColors.StudioPaperDefault)
                                }
                                IconButton(
                                    onClick = { onRemove(preset) },
                                    modifier = Modifier.size(48.dp),
                                ) {
                                    Icon(
                                        imageVector = Icons.Default.Close,
                                        contentDescription = stringResource(R.string.ux_plaisir_presets_remove_cd, px),
                                        tint = EsquisseColors.StudioMutedLight,
                                        modifier = Modifier.size(16.dp),
                                    )
                                }
                            }
                        }
                    }
                }
                AtelierChip(
                    label = stringResource(R.string.ux_plaisir_presets_add, curPx),
                    selected = true,
                    onClick = onSaveCurrent,
                )
            }
        },
        confirmButton = {
            TextButton(onClick = onDismiss) {
                Text(stringResource(R.string.action_close), color = EsquisseColors.StudioAccent)
            }
        },
    )
}


@Composable
internal fun PendingArtworkExport(controller: AtelierController, scope: CoroutineScope) {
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
}

@Composable
private fun SketchColorPanel(
    selected: Int,
    previous: Int,
    recent: List<Int>,
    palettes: List<UserPalette>,
    actions: UserPaletteActions,
    canRestorePalette: Boolean,
    onPreview: (Int) -> Unit,
    onCommit: (Int) -> Unit,
) {
    Column {
        Spacer(modifier = Modifier.height(PilmilSpacing.sm))
        ColorPopover(
            currentColorArgb = selected,
            previousColorArgb = previous,
            recentColors = recent,
            onColorPreview = onPreview,
            onColorCommitted = onCommit,
            userPalettes = palettes,
            paletteActions = actions,
            hasDeletedPaletteToUndo = canRestorePalette,
        )
    }
}

@Composable
internal fun FillToolStatus(controller: AtelierController, gapPx: Int, stopFill: () -> Unit, modifier: Modifier) {
    val busy = controller.busyLabel
    if (busy != null) {
        StatusPill(busy, stringResource(R.string.busy_cancel), { controller.cancelBusy() }, modifier)
    } else if (controller.guidedFlatsActive) {
        GuidedFlatsPill(controller, gapPx, stopFill, modifier)
    } else {
        StatusPill(stringResource(R.string.fill_active_hint), stringResource(R.string.fill_stop), stopFill, modifier)
    }
}

@Composable
private fun GuidedFlatsPill(controller: AtelierController, gapPx: Int, stopFill: () -> Unit, modifier: Modifier) {
    StatusPillContainer(modifier, hasAction = true) {
        Text(
            stringResource(R.string.guided_flats),
            color = EsquisseColors.StudioPaperDefault,
            fontSize = 13.sp,
            modifier = Modifier.weight(1f, fill = false),
        )
        AtelierChip(stringResource(R.string.action_create), false, enabled = controller.guidedFlatMarkCount > 0) {
            controller.generateGuidedFlats(gapPx, stopFill)
        }
        AtelierChip(stringResource(R.string.action_cancel), false) {
            controller.setGuidedFlats(false)
            stopFill()
        }
    }
}

/** Même condition d'affichage que la pastille de variante de SketchTopBanners. */
private fun AtelierController.hasVariantChip(feuillet: FeuilletEntry): Boolean =
    variantTree.size > 1 && variantTree.any { it.entry.meta.id == feuillet.meta.id }

/** Place les pastilles d'état sous le badge de sélection et la pastille de variante. */
private fun statusOffset(badgeVisible: Boolean, variantVisible: Boolean): Dp =
    24.dp + (if (badgeVisible) 44.dp else 0.dp) + (if (variantVisible) 56.dp else 0.dp)
