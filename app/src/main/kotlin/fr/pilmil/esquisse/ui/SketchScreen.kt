package fr.pilmil.esquisse.ui

import androidx.compose.foundation.LocalIndication
import androidx.compose.foundation.indication
import androidx.compose.foundation.interaction.MutableInteractionSource
import androidx.compose.ui.input.key.Key
import androidx.compose.ui.input.key.onKeyEvent
import androidx.compose.ui.platform.LocalAccessibilityManager
import androidx.compose.ui.semantics.onClick
import kotlinx.coroutines.flow.drop
import android.graphics.Bitmap
import androidx.activity.compose.BackHandler
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.PickVisualMediaRequest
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
import androidx.compose.foundation.ExperimentalFoundationApi
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.combinedClickable
import androidx.compose.foundation.focusable
import androidx.compose.foundation.gestures.awaitEachGesture
import androidx.compose.foundation.gestures.awaitFirstDown
import androidx.compose.foundation.gestures.detectDragGestures
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.gestures.detectVerticalDragGestures
import androidx.compose.foundation.horizontalScroll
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
import androidx.compose.foundation.layout.statusBarsPadding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.layout.windowInsetsTopHeight
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.selection.selectable
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.filled.ArrowBack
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
import androidx.compose.ui.graphics.Brush as ComposeBrush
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
import androidx.compose.ui.layout.onGloballyPositioned
import androidx.compose.ui.layout.onSizeChanged
import androidx.compose.ui.layout.positionInRoot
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
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.LifecycleEventObserver
import androidx.lifecycle.compose.LocalLifecycleOwner
import fr.pilmil.core.designsystem.PilmilSpacing
import fr.pilmil.core.platform.haptic.HapticFeedback
import fr.pilmil.core.platform.haptic.ViewHapticFeedback
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.atelier.AnimationController
import fr.pilmil.esquisse.atelier.ArrivalMessages
import fr.pilmil.esquisse.atelier.AtelierController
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
import fr.pilmil.esquisse.backup.JournalArchiveFormat
import fr.pilmil.esquisse.brush.BrushCatalog
import fr.pilmil.esquisse.brush.BrushEditResult
import fr.pilmil.esquisse.brush.BrushEditSource
import fr.pilmil.esquisse.canvas.CanvasSurface
import fr.pilmil.esquisse.canvas.EsquisseCanvasView
import fr.pilmil.esquisse.color.GplPalette
import fr.pilmil.esquisse.color.UserPalette
import fr.pilmil.esquisse.color.UserPalettesStore
import fr.pilmil.esquisse.color.dominantColors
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
import fr.pilmil.esquisse.prefs.OnboardingStep
import fr.pilmil.esquisse.prefs.QuickGesture
import fr.pilmil.esquisse.prefs.QuickMenuAction
import fr.pilmil.esquisse.prefs.SizePresets
import fr.pilmil.esquisse.prefs.UserPrefsData
import fr.pilmil.esquisse.prefs.WorkspaceLayoutStore
import fr.pilmil.esquisse.ui.workspace.WorkspaceFormFactor
import fr.pilmil.esquisse.ui.workspace.WorkspacePrototypeHost
import fr.pilmil.esquisse.ui.workspace.WorkspaceTool
import fr.pilmil.esquisse.ui.workspace.shouldComposeWorkspaceHost
import fr.pilmil.esquisse.ui.workspace.workspaceFormFactor
import java.io.File
import java.util.Locale
import java.util.UUID
import kotlin.math.max
import kotlin.math.roundToInt
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.CoroutineStart
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.collect
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.launch
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock
import kotlinx.coroutines.withContext

private val displaySaver = listSaver<DisplayOptions, Any?>(
    save = { it.toList() },
    restore = { DisplayOptions.fromList(it) },
)

private sealed class BrushEditorTarget {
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
    val phone = workspaceFormFactor(LocalConfiguration.current.screenWidthDp) == WorkspaceFormFactor.PHONE
    // Curseurs du téléphone : repliés tant qu'on ne les demande pas.
    var slidersOpen by remember { mutableStateOf(false) }

    val docDir = feuillet.dir.absolutePath
    var canUndo by remember(docDir) { mutableStateOf(true) }
    var canRedo by remember(docDir) { mutableStateOf(false) }

    // Priorité à l'état d'instance, sinon dernier outil persisté (reprise après arrêt forcé).
    var activeBrush by rememberSaveable { mutableIntStateOf(preferences.activeBrush) }
    var activeCustomBrushId by rememberSaveable { mutableStateOf(preferences.activeCustomBrushId) }
    var activeExtendedBrushId by rememberSaveable { mutableStateOf<String?>(null) }
    var eraserVariantId by rememberSaveable { mutableIntStateOf(preferences.eraserVariantId) }
    var isEraserSelected by rememberSaveable { mutableStateOf(preferences.eraserSelected) }
    LaunchedEffect(activeBrush, isEraserSelected) { callbacks.onActiveToolChange(activeBrush, isEraserSelected) }

    val customBrushStore = remember(context) { CustomBrushStore(File(context.filesDir, "brushes.json")) }
    val brushTipStore = remember(context) { BrushTipStore(File(context.filesDir, "brush-tips")) }
    var customBrushes by remember { mutableStateOf(customBrushStore.loadAll()) }
    val localBrushAdjustments = remember { mutableStateMapOf<Int, BrushAdjustment>() }
    LaunchedEffect(preferences.brushAdjustments) {
        localBrushAdjustments.clear()
        localBrushAdjustments.putAll(preferences.brushAdjustments)
    }
    val deviceClass by DeviceProfile.resolvedClassFlow.collectAsState()
    var brushEditorTarget by remember { mutableStateOf<BrushEditorTarget?>(null) }
    var pendingExportBrush by remember { mutableStateOf<CustomBrush?>(null) }

    val msgLimitReached = stringResource(R.string.brush_limit_reached)
    val msgBrushDeleted = stringResource(R.string.brush_deleted)

    val activeCustomBrush = customBrushes.firstOrNull { it.id == activeCustomBrushId }
    val activeExtendedBrush = BrushCatalog.ATELIER_EXTENDED_BRUSHES.firstOrNull { it.id == activeExtendedBrushId }

    var freeSketchRemainingSec by rememberSaveable { mutableStateOf<Int?>(null) }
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

    var selectedColor by rememberSaveable {
        mutableIntStateOf(preferences.recentColors.firstOrNull() ?: 0xFF1E1E20.toInt())
    }
    var previousColor by rememberSaveable { mutableIntStateOf(selectedColor) }
    var activePopover by remember { mutableStateOf(ActivePopover.NONE) }
    var innovationsState by remember { mutableStateOf(AtelierInnovationsState()) }
    var innovationsOpen by remember { mutableStateOf(false) }
    var radialMenuOpen by remember { mutableStateOf(false) }
    var liveThumbBitmap by remember { mutableStateOf<android.graphics.Bitmap?>(null) }
    var liveSwatches by remember { mutableStateOf<List<Int>>(emptyList()) }
    var studyActive by remember { mutableStateOf(false) }
    var studyPaused by remember { mutableStateOf(false) }
    var studyPoseIndex by remember { mutableIntStateOf(0) }
    var studyPoseTotal by remember { mutableIntStateOf(5) }
    var studyPoseDurationSec by remember { mutableIntStateOf(60) }
    var studyRemainingSec by remember { mutableIntStateOf(60) }
    // Fondu des barres : piloté hors composition, lu seulement en phase de dessin (voir ChromeFade).
    val chromeFade = remember { ChromeFade() }
    // Trait en cours : lu seulement par [DrawingRefresh].
    val strokeDrawing = remember { mutableStateOf(false) }
    var isExiting by remember { mutableStateOf(false) }

    var promptBanner by rememberSaveable(docDir) { mutableStateOf(initialPromptBanner) }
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
    var fillActive by rememberSaveable { mutableStateOf(false) }
    var fillTolerance by rememberSaveable { mutableFloatStateOf(preferences.colorDropTolerance) }
    var fillGap by rememberSaveable { mutableIntStateOf(0) }
    var fillRefAll by rememberSaveable { mutableStateOf(false) }
    LaunchedEffect(preferences.colorDropTolerance) { fillTolerance = preferences.colorDropTolerance }
    var fullScreenMode by rememberSaveable { mutableStateOf(false) }
    var sizePresetsOpen by remember { mutableStateOf(false) }
    var colorDropState by remember(docDir) { mutableStateOf(ColorDropUiState(tolerance = preferences.colorDropTolerance)) }
    // Posé plus bas : les rappels de la toile sont créés avant le contrôleur.
    val closeColorDropAdjust = remember { arrayOf<(() -> Unit)?>(null) }
    var colorDropAdjustDragging by remember { mutableStateOf(false) }
    val colorDropHoldJob = remember { arrayOfNulls<Job>(1) }
    val colorDropLastPreviewMs = remember { longArrayOf(0L) }
    val colorDropLiveStartTol = remember { floatArrayOf(preferences.colorDropTolerance) }
    val colorDropHoldAnchor = remember { floatArrayOf(0f, 0f) }
    val keyboardFocusRequester = remember { FocusRequester() }
    var strokePickerOpen by remember { mutableStateOf(false) }
    var strokeTarget by remember { mutableStateOf<StrokeRemovalTarget?>(null) }
    var historyOpen by rememberSaveable { mutableStateOf(false) }
    var showAboutDialog by rememberSaveable { mutableStateOf(false) }
    var showGuideDialog by rememberSaveable { mutableStateOf(false) }
    var showOnboardingTips by rememberSaveable { mutableStateOf(false) }
    var onboardingTipIndex by rememberSaveable { mutableIntStateOf(0) }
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
        )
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
    var variantsOpen by remember(docDir) { mutableStateOf(false) }
    LaunchedEffect(docDir) { controller.loadVariants(scope) }
    LaunchedEffect(docDir) {
        delay(700L)
        ArrivalMessages.take()?.let { feedback.show(it, FeedbackKind.SUCCESS) }
    }
    LaunchedEffect(controller) {
        snapshotFlow { controller.activeLayerLocked }.collect { canvasView.drawBlocked = it }
    }
    canvasView.onDrawBlocked = { controller.refuseIfLocked() }
    canvasView.onStrokeRefused = { controller.reportError(EsquisseConstants.ES_ERR_UNSUPPORTED) }
    val diskMeta = remember(docDir) { libraryRepo.readFeuilletMeta(feuillet.dir) }
    var workspaceMode by rememberSaveable(docDir) { mutableStateOf(diskMeta.workspaceMode) }
    LaunchedEffect(docDir, workspaceMode) {
        sheetOps.saveWorkspaceMode(feuillet, workspaceMode)
    }
    var guidesX by remember(docDir) { mutableStateOf(diskMeta.guidesX) }
    var guidesY by remember(docDir) { mutableStateOf(diskMeta.guidesY) }
    var guidesEditing by remember(docDir) { mutableStateOf(false) }
    fun setGuides(xs: List<Float>, ys: List<Float>) {
        guidesX = xs
        guidesY = ys
        val dir = feuillet.dir
        ioScope.launch { runCatching { libraryRepo.saveFeuilletGuides(dir, xs, ys) } }
    }
    var traceSheetId by remember(docDir) { mutableStateOf(diskMeta.traceSheetId) }
    var traceOpacity by remember(docDir) { mutableFloatStateOf(diskMeta.traceOpacity) }
    var traceBitmap by remember(docDir) { mutableStateOf<Bitmap?>(null) }
    var traceTitle by remember(docDir) { mutableStateOf("") }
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
    var perspectiveState by remember(feuillet.meta.id) {
        mutableStateOf(
            feuillet.meta.perspective
                ?: PerspectiveGuideState.defaults(canvasView.canvasWidthPx, canvasView.canvasHeightPx),
        )
    }
    LaunchedEffect(perspectiveState) {
        canvasView.runOnEngine {
            it.setPerspectiveGuides(perspectiveState.vpCount, perspectiveState.toFloatArray(), perspectiveState.snap)
        }
        withContext(Dispatchers.IO) {
            LibraryRepository(context.filesDir).saveFeuilletPerspective(feuillet.dir, perspectiveState)
        }
    }
    var gradientType by remember { mutableStateOf<Int?>(null) }
    var gradientUseSecondColor by remember { mutableStateOf(false) }
    var liquifyActive by remember { mutableStateOf(false) }
    var liquifySettings by remember { mutableStateOf(LiquifySettings()) }
    var quickMenuOpen by remember { mutableStateOf(false) }
    var layersRequest by remember { mutableIntStateOf(0) }
    var textTool by remember { mutableStateOf(TextToolState()) }
    controller.studio.onEditText = { id, info ->
        activePopover = ActivePopover.NONE
        textTool = TextToolState.editing(id, info)
    }
    var importedFonts by remember { mutableStateOf<List<ImportedFont>>(emptyList()) }
    LaunchedEffect(controller, textTool.active) {
        if (textTool.active) controller.studio.listFonts { importedFonts = it }
    }
    var fontNotice by remember(textTool.active) { mutableStateOf<String?>(null) }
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
    var shapeGuide by remember {
        mutableStateOf(
            ShapeGuideState(
                cx = (feuillet.meta.widthPx.takeIf { it > 0 } ?: 1200) * 0.5f,
                cy = (feuillet.meta.heightPx.takeIf { it > 0 } ?: 1920) * 0.5f,
            ),
        )
    }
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
    canvasView.onFillTap = { cx, cy -> controller.fillAt(cx, cy, currentColor.value, currentFill.value) }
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

    var pendingPhotoExtract by remember { mutableStateOf(false) }
    val photoPicker = rememberLauncherForActivityResult(ActivityResultContracts.PickVisualMedia()) { uri ->
        val extract = pendingPhotoExtract
        if (uri != null) controller.importPhoto(uri, extract)
    }
    val documentPicker = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        if (uri != null) controller.importDocument(uri, scope)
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

    val msgPaletteArranged = stringResource(R.string.fb_palette_arranged)
    val msgPaletteDuplicated = stringResource(R.string.fb_palette_duplicated)
    val msgCopySuffix = stringResource(R.string.copy_suffix)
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
        onArrange = { id, mode ->
            mutatePalettes { userPalettesStore.arrange(id, mode) }
            feedback.show(msgPaletteArranged, FeedbackKind.SUCCESS)
        },
        onDuplicate = { id ->
            mutatePalettes { userPalettesStore.duplicate(id, msgCopySuffix) }
            feedback.show(msgPaletteDuplicated, FeedbackKind.SUCCESS)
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
        onImportSvgLayer = {
            activePopover = ActivePopover.NONE
            svgLayerPicker.launch(arrayOf("image/svg+xml", "*/*"))
        },
        onEditVector = { layerId ->
            activePopover = ActivePopover.NONE
            fillActive = false
            selection.finish()
            controller.enterVectorEdit(layerId)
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
        onOpenInnovations = {
            activePopover = ActivePopover.NONE
            canvasView.captureThumbnail(maxSide = 128) { bmp ->
                liveThumbBitmap = bmp
                val extracted = fr.pilmil.esquisse.atelier.InnovationsController.extractSwatchesFromBitmap(bmp, 6)
                liveSwatches = if (extracted.isNotEmpty()) {
                    extracted
                } else {
                    fr.pilmil.esquisse.atelier.InnovationsController.harmonySwatches(selectedColor, innovationsState.selectedHarmony)
                }
            }
            innovationsOpen = true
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
        callbacks.onCanvasCreated(canvasView)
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
            callbacks.onCanvasCreated(null)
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
            callbacks.onFinishSandbox()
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
    var toolbarHeightPx by remember { mutableIntStateOf(0) }
    val toolbarHeight = with(LocalDensity.current) { toolbarHeightPx.toDp() }.coerceAtLeast(56.dp)
    val statusTop = toolbarHeight + if (badgeVisible) 68.dp else 24.dp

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
    var tracePickList by remember { mutableStateOf<List<FeuilletEntry>?>(null) }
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
                            callbacks.onCommitColor(argb)
                            haptic.pulseClick()
                        },
                        userPalettes = userPalettes,
                        paletteActions = paletteActions,
                        hasDeletedPaletteToUndo = deletedPalette != null,
                    )
                }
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
        StudioProportionAndComicOverlay(
            proportionGrid = innovationsState.proportionGrid,
            comicGridEnabled = innovationsState.comicGridEnabled,
            comicMangaOrder = innovationsState.comicMangaOrder,
            comicShowBleed = innovationsState.comicShowBleed,
        )
        HoverCursorOverlay(
            state = canvasView.hoverCursorState,
            brushRadiusPxProvider = { radiusPx },
            zoomProvider = { currentViewTransform.zoom },
            enabled = preferences.showHoverCursor && !isFreeSketch && !selection.transforming,
        )

        // Axes de symétrie et guides de perspective en surimpression (hors document)
        if (!isFreeSketch) {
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
                    historyTickProvider = { historyTick },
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
            val gType = gradientType
            if (gType != null) {
                val gEndColor = if (gradientUseSecondColor) {
                    preferences.recentColors.getOrElse(1) { 0xFFFFFFFF.toInt() }
                } else {
                    0x00000000
                }
                var dragStart by remember(gType) { mutableStateOf<Offset?>(null) }
                var dragEnd by remember(gType) { mutableStateOf<Offset?>(null) }
                var activeHandle by remember { mutableStateOf(-1) }
                Box(
                    modifier = Modifier
                        .fillMaxSize()
                        .pointerInput(gType, selectedColor, gEndColor, display.mirror) {
                            detectDragGestures(
                                onDragStart = { pos ->
                                    val s = dragStart
                                    val e = dragEnd
                                    if (s != null && e != null) {
                                        val hitR = 40.dp.toPx()
                                        activeHandle = when {
                                            (pos - s).getDistance() <= hitR -> 0
                                            (pos - e).getDistance() <= hitR -> 1
                                            else -> 2
                                        }
                                    } else {
                                        activeHandle = 2
                                    }
                                    if (activeHandle == 2) {
                                        dragStart = pos
                                        dragEnd = pos
                                    }
                                },
                                onDrag = { change, _ ->
                                    change.consume()
                                    when (activeHandle) {
                                        0 -> dragStart = change.position
                                        else -> dragEnd = change.position
                                    }
                                },
                                onDragEnd = { activeHandle = -1 },
                                onDragCancel = { activeHandle = -1 },
                            )
                        },
                ) {
                    val s = dragStart
                    val e = dragEnd
                    if (s != null && e != null) {
                        androidx.compose.foundation.Canvas(Modifier.fillMaxSize()) {
                            val previewColors = listOf(
                                Color(selectedColor).copy(alpha = 0.45f),
                                Color(gEndColor).copy(alpha = if (gradientUseSecondColor) 0.45f else 0f),
                            )
                            val dist = (e - s).getDistance().coerceAtLeast(1f)
                            val brush = if (gType == 0) {
                                ComposeBrush.linearGradient(previewColors, start = s, end = e)
                            } else {
                                ComposeBrush.radialGradient(previewColors, center = s, radius = dist)
                            }
                            drawRect(brush = brush)
                            drawLine(Color(0xCCFFD580), s, e, strokeWidth = 2.dp.toPx())
                            drawCircle(Color(selectedColor), radius = 10.dp.toPx(), center = s)
                            drawCircle(Color.White, radius = 10.dp.toPx(), center = s, style = androidx.compose.ui.graphics.drawscope.Stroke(2.dp.toPx()))
                            drawCircle(Color(gEndColor), radius = 10.dp.toPx(), center = e)
                            drawCircle(Color(0xCCFFD580), radius = 10.dp.toPx(), center = e, style = androidx.compose.ui.graphics.drawscope.Stroke(2.dp.toPx()))
                        }
                    }
                    Surface(
                        color = EsquisseColors.StudioFloatingBg,
                        shape = RoundedCornerShape(16.dp),
                        modifier = Modifier
                            .align(Alignment.BottomCenter)
                            .navigationBarsPadding()
                            .padding(start = 12.dp, end = 12.dp, bottom = 16.dp + phoneBarInset)
                            .border(1.dp, EsquisseColors.StudioBorder, RoundedCornerShape(16.dp)),
                    ) {
                        Row(
                            verticalAlignment = Alignment.CenterVertically,
                            horizontalArrangement = Arrangement.spacedBy(8.dp),
                            modifier = Modifier.padding(horizontal = 12.dp, vertical = 6.dp),
                        ) {
                            Text(
                                stringResource(R.string.gradient_hint),
                                color = EsquisseColors.StudioMutedLight,
                                fontSize = 12.sp,
                            )
                            TextButton(onClick = { gradientType = null }) {
                                Text(stringResource(R.string.action_cancel), color = EsquisseColors.StudioMutedLight)
                            }
                            TextButton(
                                enabled = s != null && e != null && (e - s).getDistance() > 2f,
                                onClick = {
                                    if (s != null && e != null) {
                                        val sx0 = if (display.mirror) canvasView.width - s.x else s.x
                                        val sx1 = if (display.mirror) canvasView.width - e.x else e.x
                                        val c0 = currentViewTransform.screenToCanvas(sx0, s.y)
                                        val c1 = currentViewTransform.screenToCanvas(sx1, e.y)
                                        controller.fillGradient(c0.x, c0.y, c1.x, c1.y, selectedColor, gEndColor, gType)
                                    }
                                    gradientType = null
                                },
                            ) {
                                Text(stringResource(R.string.xf_apply), color = EsquisseColors.StudioAccent)
                            }
                        }
                    }
                }
            }
        }

        if (strokePickerOpen && !isFreeSketch) {
            val tolerance = with(LocalDensity.current) { 5.dp.toPx() } / currentViewTransform.zoom
            Box(
                modifier = Modifier.fillMaxSize().pointerInput(currentViewTransform, display.mirror, tolerance, controller.activeLayerId) {
                    detectTapGestures { point ->
                        val sx = if (display.mirror) size.width - point.x else point.x
                        val hit = currentViewTransform.screenToCanvas(sx, point.y)
                        val layerId = controller.activeLayerId
                        controller.findStroke(hit.x, hit.y, tolerance) { step ->
                            if (strokePickerOpen && controller.activeLayerId == layerId) {
                                strokeTarget = StrokeRemovalTarget(hit.x, hit.y, tolerance, step, layerId)
                            }
                        }
                    }
                },
            )
            Surface(
                modifier = Modifier.align(Alignment.BottomCenter).navigationBarsPadding().padding(12.dp).padding(bottom = phoneBarInset),
                color = EsquisseColors.StudioFloatingBg,
                shape = RoundedCornerShape(14.dp),
            ) {
                Row(verticalAlignment = Alignment.CenterVertically, modifier = Modifier.padding(start = 12.dp)) {
                    Text(
                        stringResource(
                            when (val step = strokeTarget?.step) {
                                null -> R.string.stroke_picker_hint
                                EsquisseConstants.ES_ERR_UNSUPPORTED -> R.string.stroke_picker_blocked
                                else -> if (step <= 0) R.string.stroke_picker_no_match else R.string.stroke_picker_hint
                            },
                        ),
                        color = EsquisseColors.StudioPaperDefault,
                        modifier = Modifier.weight(1f, fill = false),
                    )
                    TextButton(onClick = {
                        strokePickerOpen = false
                        strokeTarget = null
                    }) { Text(stringResource(R.string.sel_done)) }
                }
            }
        }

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
                    callbacks.onCommitColor(argb)
                    haptic.pulseClick()
                },
                onClose = {
                    referenceRemoved = refState
                    referenceState = null
                    persistReference(null)
                },
            )
        }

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
                        // Pilule supérieure complète (`specs/design-system.md` §2)
                        Surface(
                            color = EsquisseColors.StudioFloatingBg,
                            shape = RoundedCornerShape(24.dp),
                            modifier = Modifier.onSizeChanged { toolbarHeightPx = it.height }.border(
                                1.dp,
                                EsquisseColors.StudioBorder,
                                RoundedCornerShape(24.dp),
                            ),
                        ) {
                            FlowRow(
                                horizontalArrangement = Arrangement.spacedBy(PilmilSpacing.xs, Alignment.CenterHorizontally),
                                verticalArrangement = Arrangement.spacedBy(2.dp),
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

                                // Enregistrement automatique : visible, et forçable d'un appui
                                val msgSaved = stringResource(R.string.fb_saved)
                                SaveIndicator(
                                    changeTick = { historyTick },
                                    onSaveNow = {
                                        canvasView.checkpoint()
                                        haptic.confirm()
                                        feedback.show(msgSaved, FeedbackKind.SUCCESS)
                                    },
                                    contentDescription = stringResource(R.string.save_indicator_cd),
                                )

                                // Changer d’outil laisse la toile libre. Retoucher l’outil actif ouvre ses options.
                                ToolButton(
                                    selected = !isEraserSelected,
                                    contentDescription = stringResource(R.string.tool_brushes_menu),
                                    drawingTool = true,
                                    onClick = {
                                        selectDrawingTool(useEraser = false)
                                        haptic.pulseClick()
                                    },
                                ) { tint ->
                                    ToolIcon(brushId = activeBrush, tint = tint)
                                }

                                ToolButton(
                                    selected = isEraserSelected,
                                    contentDescription = stringResource(R.string.tool_eraser),
                                    drawingTool = true,
                                    onClick = {
                                        selectDrawingTool(useEraser = true)
                                        haptic.pulseClick()
                                    },
                                ) { tint ->
                                    ToolIcon(brushId = EsquisseConstants.BRUSH_ERASER, tint = tint)
                                }

                                // Couleur active (tap = panneau, glisser = dépôt de couleur)
                                val colorDesc = stringResource(R.string.color_swatch)
                                val swatchOriginTablet = remember { arrayOf(Offset.Zero) }
                                Box(
                                    contentAlignment = Alignment.Center,
                                    modifier = Modifier
                                        .size(48.dp)
                                        .clip(CircleShape)
                                        .onGloballyPositioned { swatchOriginTablet[0] = it.positionInRoot() }
                                        .colorDropSwatchGesture(
                                            originProvider = { swatchOriginTablet[0] },
                                            enabledProvider = { colorDropAllowed },
                                            onTap = {
                                                activePopover = if (activePopover == ActivePopover.COLOR) {
                                                    ActivePopover.NONE
                                                } else {
                                                    ActivePopover.COLOR
                                                }
                                                haptic.pulseClick()
                                            },
                                            onDragStart = { rx, ry -> startColorDrop(rx, ry) },
                                            onDragMove = { rx, ry, dens ->
                                                moveColorDrop(rx, ry, dens)
                                            },
                                            onDragEnd = { finishColorDrop() },
                                            onDragCancel = { cancelColorDrop() },
                                        )
                                        .semantics {
                                            role = Role.Button
                                            contentDescription = colorDesc
                                        },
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
                                        tint = if (canUndo) EsquisseColors.StudioPaperDefault else EsquisseColors.StudioDimmed,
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
                                        tint = if (canRedo) EsquisseColors.StudioPaperDefault else EsquisseColors.StudioDimmed,
                                    )
                                }

                                // Outils : tous les outils au même endroit (retour d'essai : « avoir un menu outil »)
                                ToolButton(
                                    selected = activePopover == ActivePopover.TOOLS,
                                    contentDescription = stringResource(R.string.tools_menu_title),
                                    onClick = {
                                        activePopover = if (activePopover == ActivePopover.TOOLS) ActivePopover.NONE else ActivePopover.TOOLS
                                        haptic.pulseClick()
                                    },
                                ) { tint ->
                                    Icon(imageVector = Icons.Default.Apps, contentDescription = null, tint = tint)
                                }

                                // Atelier (appui long = QuickMenu)
                                ToolButton(
                                    selected = workspaceMode == WorkspaceMode.ATELIER && activePopover == ActivePopover.ATELIER,
                                    contentDescription = stringResource(R.string.atelier_button_cd),
                                    label = stringResource(R.string.atelier_workspace_label),
                                    onClick = {
                                        openAtelierPanel()
                                        haptic.pulseClick()
                                    },
                                    onLongClick = {
                                        activePopover = ActivePopover.NONE
                                        quickMenuOpen = true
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
                    }

                    if (badgeVisible) {
                        Spacer(modifier = Modifier.height(PilmilSpacing.sm))
                        SelectionBadge(onClear = { selection.deselect() })
                    }
                    val tree = controller.variantTree
                    val currentNode = tree.firstOrNull { it.entry.meta.id == feuillet.meta.id }
                    val showVariantBranch = !isFreeSketch && tree.size > 1 && currentNode != null
                    val variantTipVisible = showVariantBranch &&
                        currentNode!!.entry.meta.isVariant &&
                        TIP_VARIANT !in preferences.seenTips
                    if (showVariantBranch) {
                        Spacer(modifier = Modifier.height(PilmilSpacing.sm))
                        VariantChip(
                            label = branchLabel(currentNode!!.entry),
                            count = tree.size - 1,
                            onClick = { variantsOpen = !variantsOpen; historyOpen = false },
                        )
                        if (variantTipVisible) {
                            Spacer(modifier = Modifier.height(PilmilSpacing.xs))
                            TipBubble(
                                text = stringResource(R.string.tip_variant_arrival),
                                onDismiss = { callbacks.onMarkTipSeen(TIP_VARIANT) },
                                modifier = Modifier.widthIn(max = 460.dp),
                            )
                        }
                    }
                    val canShowSliderTip = !phone && onboardingState.step == OnboardingStep.COMPLETED &&
                        !variantTipVisible &&
                        !badgeVisible &&
                        traceSheetId == null &&
                        !guidesEditing &&
                        TIP_SLIDER_DOCK !in preferences.seenTips &&
                        preferences.sliderDock == null
                    if (canShowSliderTip) {
                        Spacer(modifier = Modifier.height(PilmilSpacing.sm))
                        TipBubble(
                            text = stringResource(R.string.tip_slider_dock),
                            onDismiss = { callbacks.onMarkTipSeen(TIP_SLIDER_DOCK) },
                            modifier = Modifier.widthIn(max = 460.dp),
                        )
                    }
                    if (!isFreeSketch && traceSheetId != null) {
                        Spacer(modifier = Modifier.height(PilmilSpacing.sm))
                        TracePill(
                            title = traceTitle,
                            opacity = traceOpacity,
                            onOpacity = { traceOpacity = it },
                            onOpacityDone = { saveTrace() },
                            onClose = {
                                traceSheetId = null
                                saveTrace()
                            },
                        )
                    }
                    if (!isFreeSketch && guidesEditing) {
                        Spacer(modifier = Modifier.height(PilmilSpacing.sm))
                        GuidesPill(
                            onAddVertical = { setGuides(guidesX + canvasView.canvasWidthPx / 2f, guidesY) },
                            onAddHorizontal = { setGuides(guidesX, guidesY + canvasView.canvasHeightPx / 2f) },
                            onClear = { setGuides(emptyList(), emptyList()) },
                            onDone = { guidesEditing = false },
                        )
                    }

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

                    // Pastilles du bac à sable (étape 2 de l'onboarding ou Aide → Gestes)
                    if (onboardingState.step == OnboardingStep.SANDBOX && activePopover == ActivePopover.NONE) {
                        Spacer(modifier = Modifier.height(PilmilSpacing.sm))
                        SandboxPillsOverlay(
                            state = onboardingState,
                            onFinish = callbacks.onFinishSandbox,
                            onToggleHelp = { showOnboardingTips = !showOnboardingTips },
                        )
                        if (showOnboardingTips) {
                            val tipSliderEdge = PanelDock.decode(preferences.sliderDock)?.edge ?: if (
                                preferences.handedness == Handedness.RIGHT_HANDED
                            ) {
                                DockEdge.LEFT
                            } else {
                                DockEdge.RIGHT
                            }
                            Spacer(modifier = Modifier.height(PilmilSpacing.xs))
                            OnboardingTooltipsCard(
                                tipIndex = onboardingTipIndex,
                                onNext = { onboardingTipIndex = (onboardingTipIndex + 1).coerceAtMost(3) },
                                onDismiss = { showOnboardingTips = false },
                                onOpenGuide = { showGuideDialog = true },
                                modifier = Modifier.padding(
                                    start = if (tipSliderEdge == DockEdge.LEFT) 64.dp else 12.dp,
                                    end = if (tipSliderEdge == DockEdge.RIGHT) 64.dp else 12.dp,
                                ),
                            )
                        }
                    }
                }

                if (!phone) {
                    // Palette flottante ambidextre : bascule rapide gauche/droite, outil/gomme, taille, opacité et calque actif.
                    val sliderDock = FloatingPaletteDock.resolve(preferences.sliderDock, preferences.handedness)
                    val gripLabel = stringResource(R.string.slider_bar_move)
                    val flipActionLabel = stringResource(R.string.palette_flip_side)
                    val dockStateDesc = when (sliderDock.edge) {
                        DockEdge.LEFT -> stringResource(R.string.palette_side_left)
                        DockEdge.RIGHT -> stringResource(R.string.palette_side_right)
                        DockEdge.TOP -> stringResource(R.string.palette_side_top)
                        DockEdge.BOTTOM -> stringResource(R.string.palette_side_bottom)
                    }
                    val quickFlipSide: () -> Unit = {
                        val flipped = FloatingPaletteDock.flipSide(sliderDock, preferences.handedness)
                        haptic.snap()
                        callbacks.onSliderDockChange(flipped.dock.encode(), flipped.handedness)
                    }
                    DockablePanel(
                        dock = sliderDock,
                        onDockChange = { d ->
                            callbacks.onSliderDockChange(d.encode(), FloatingPaletteDock.handednessFor(d.edge))
                        },
                        onSnap = { haptic.snap() },
                        topInset = toolbarHeight + 20.dp,
                        modifier = Modifier
                            .statusBarsPadding()
                            .navigationBarsPadding()
                            .chromeAlpha(chromeFade),
                    ) { horizontal, grip ->
                        Surface(
                            color = EsquisseColors.StudioFloatingBg,
                            shape = RoundedCornerShape(18.dp),
                            modifier = Modifier.border(1.dp, EsquisseColors.StudioBorder, RoundedCornerShape(18.dp)),
                        ) {
                            if (horizontal) {
                                Row(
                                    verticalAlignment = Alignment.CenterVertically,
                                    modifier = Modifier
                                        .horizontalScroll(rememberScrollState())
                                        .padding(horizontal = 4.dp, vertical = 4.dp),
                                ) {
                                    DockGrip(
                                        horizontal = true,
                                        grip = grip,
                                        description = gripLabel,
                                        onQuickFlip = quickFlipSide,
                                        flipActionLabel = flipActionLabel,
                                        stateDescriptionText = dockStateDesc,
                                    )
                                    SliderBarContent(horizontal = true)
                                }
                            } else {
                                Column(
                                    horizontalAlignment = Alignment.CenterHorizontally,
                                    modifier = Modifier
                                        .verticalScroll(rememberScrollState())
                                        .padding(vertical = 4.dp, horizontal = 4.dp),
                                ) {
                                    DockGrip(
                                        horizontal = false,
                                        grip = grip,
                                        description = gripLabel,
                                        onQuickFlip = quickFlipSide,
                                        flipActionLabel = flipActionLabel,
                                        stateDescriptionText = dockStateDesc,
                                    )
                                    SliderBarContent(horizontal = false)
                                }
                            }
                        }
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

            if (phoneBarVisible) {
                Column(
                    horizontalAlignment = Alignment.CenterHorizontally,
                    verticalArrangement = Arrangement.spacedBy(6.dp),
                    modifier = Modifier
                        .align(Alignment.BottomCenter)
                        .navigationBarsPadding()
                        .padding(start = 8.dp, end = 8.dp, bottom = 4.dp)
                        .chromeAlpha(chromeFade),
                ) {
                    AnimatedVisibility(visible = slidersOpen, enter = fadeIn(tween(120)), exit = fadeOut(tween(120))) {
                        PhoneSliderPanel(
                            sizePx = radiusPx,
                            opacity = opacity,
                            minSizePx = currentDescriptor.minSizePx,
                            maxSizePx = currentDescriptor.maxSizePx,
                            onSizeChange = { radiusPx = it },
                            onOpacityChange = { opacity = it },
                            onSizeDragActive = { sizeDragging = it },
                            onOpacityDragActive = { opacityDragging = it },
                            sizePresets = preferences.sizePresetsPx,
                            onSavePreset = {
                                callbacks.onSizePresetsChange(
                                    SizePresets.addPreset(preferences.sizePresetsPx, radiusPx),
                                )
                                haptic.tick()
                            },
                            onRemovePreset = { px ->
                                callbacks.onSizePresetsChange(
                                    SizePresets.removePreset(preferences.sizePresetsPx, px),
                                )
                                haptic.tick()
                            },
                        )
                    }
                    PhoneBottomBar {
                        PhoneBarButton(
                            stringResource(R.string.tool_brushes_menu),
                            onClick = {
                                slidersOpen = false
                                selectDrawingTool(useEraser = false)
                                haptic.pulseClick()
                            },
                            selected = !isEraserSelected,
                        ) { tint -> ToolIcon(brushId = activeBrush, tint = tint) }
                        PhoneBarButton(
                            stringResource(R.string.tool_eraser),
                            onClick = {
                                slidersOpen = false
                                selectDrawingTool(useEraser = true)
                                haptic.pulseClick()
                            },
                            selected = isEraserSelected,
                        ) { tint -> ToolIcon(brushId = EsquisseConstants.BRUSH_ERASER, tint = tint) }
                        val phoneSwatchDesc = stringResource(R.string.color_swatch)
                        val phoneSwatchState = stringResource(R.string.color_hex, colorHex(selectedColor))
                        val swatchOriginPhone = remember { arrayOf(Offset.Zero) }
                        Box(
                            contentAlignment = Alignment.Center,
                            modifier = Modifier
                                .defaultMinSize(minWidth = 48.dp, minHeight = 48.dp)
                                .clip(CircleShape)
                                .onGloballyPositioned { swatchOriginPhone[0] = it.positionInRoot() }
                                .colorDropSwatchGesture(
                                    originProvider = { swatchOriginPhone[0] },
                                    enabledProvider = { colorDropAllowed },
                                    onTap = {
                                        slidersOpen = false
                                        activePopover = if (activePopover == ActivePopover.COLOR) ActivePopover.NONE else ActivePopover.COLOR
                                        haptic.pulseClick()
                                    },
                                    onDragStart = { rx, ry ->
                                        slidersOpen = false
                                        startColorDrop(rx, ry)
                                    },
                                    onDragMove = { rx, ry, dens ->
                                        moveColorDrop(rx, ry, dens)
                                    },
                                    onDragEnd = { finishColorDrop() },
                                    onDragCancel = { cancelColorDrop() },
                                )
                                .semantics {
                                    role = Role.Button
                                    contentDescription = phoneSwatchDesc
                                    stateDescription = phoneSwatchState
                                },
                        ) {
                            Box(
                                modifier = Modifier
                                    .size(24.dp)
                                    .clip(CircleShape)
                                    .background(Color(selectedColor))
                                    .border(1.5.dp, EsquisseColors.StudioPaperDefault, CircleShape),
                            )
                        }
                        PhoneSizeChip(
                            sizePx = radiusPx,
                            opacity = opacity,
                            minSizePx = currentDescriptor.minSizePx,
                            maxSizePx = currentDescriptor.maxSizePx,
                            open = slidersOpen,
                            onToggle = {
                                activePopover = ActivePopover.NONE
                                slidersOpen = !slidersOpen
                                haptic.pulseClick()
                            },
                            onSizeChange = { radiusPx = it },
                            onOpacityChange = { opacity = it },
                            onDragActive = { active ->
                                sizeDragging = active
                                slidersOpen = active
                            },
                        )
                        PhoneBarButton(
                            stringResource(R.string.tools_menu_title),
                            onClick = {
                                slidersOpen = false
                                activePopover = if (activePopover == ActivePopover.TOOLS) ActivePopover.NONE else ActivePopover.TOOLS
                                haptic.pulseClick()
                            },
                            selected = activePopover == ActivePopover.TOOLS,
                        ) { tint -> Icon(Icons.Default.Apps, null, tint = tint, modifier = Modifier.size(20.dp)) }
                    }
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
                            .padding(bottom = 14.dp + phoneBarInset, start = 20.dp, end = 20.dp)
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
                                modifier = Modifier.size(48.dp),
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
        } else if (fullScreenMode && !isFreeSketch) {
            Surface(
                color = EsquisseColors.StudioFloatingBg.copy(alpha = 0.85f),
                shape = CircleShape,
                modifier = Modifier
                    .align(Alignment.TopEnd)
                    .safeDrawingPadding()
                    .padding(top = 10.dp, end = 12.dp)
                    .border(1.dp, EsquisseColors.StudioBorder, CircleShape),
            ) {
                IconButton(
                    onClick = { fullScreenMode = false },
                    modifier = Modifier.size(48.dp),
                ) {
                    Icon(
                        imageVector = Icons.Default.FullscreenExit,
                        contentDescription = stringResource(R.string.ux_plaisir_fullscreen_exit),
                        tint = EsquisseColors.StudioPaperDefault,
                    )
                }
            }
        } else {
            // Badge discret du minuteur en mode Croquis libre
            val remaining = freeSketchRemainingSec ?: 0
            val mm = remaining / 60
            val ss = remaining % 60
            val timeFormatted = String.format(Locale.ROOT, "%02d:%02d", mm, ss)
            Surface(
                color = EsquisseColors.StationeryCard,
                shape = RoundedCornerShape(20.dp),
                modifier = Modifier
                    .align(Alignment.TopEnd)
                    .safeDrawingPadding()
                    .padding(top = 12.dp, end = 14.dp)
                    .border(1.dp, EsquisseColors.StationeryBorder, RoundedCornerShape(20.dp)),
            ) {
                Row(
                    verticalAlignment = Alignment.CenterVertically,
                    horizontalArrangement = Arrangement.spacedBy(6.dp),
                    modifier = Modifier.padding(start = 14.dp, end = 6.dp, top = 6.dp, bottom = 6.dp),
                ) {
                    Column {
                        Text(
                            text = stringResource(R.string.free_sketch_title),
                            color = EsquisseColors.StationeryInk,
                            fontSize = 13.sp,
                            fontWeight = FontWeight.SemiBold,
                        )
                        Text(timeFormatted, color = EsquisseColors.StationeryMuted, fontSize = 12.sp)
                    }
                    IconButton(
                        onClick = { freeSketchRemainingSec = null },
                        modifier = Modifier.size(48.dp),
                    ) {
                        Icon(
                            imageVector = Icons.Default.Close,
                            contentDescription = stringResource(R.string.free_sketch_stop),
                            tint = EsquisseColors.StationeryInk,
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

        // Frise d'historique escamotable
        if (historyOpen && !isFreeSketch) {
            HistoryStrip(
                controller = controller,
                onFork = { step -> historyOpen = false; controller.createVariant(step, scope) },
                onExportRange = { startStep, endStep ->
                    historyOpen = false
                    controller.exportTimelapse(scope, startStep, endStep)
                },
                onClose = { historyOpen = false },
                modifier = Modifier
                    .align(Alignment.BottomCenter)
                    .navigationBarsPadding()
                    .padding(bottom = 12.dp + phoneBarInset, start = 12.dp, end = 12.dp)
                    .chromeAlpha(chromeFade),
                showIntroTip = TIP_HISTORY !in preferences.seenTips,
                onIntroTipSeen = { callbacks.onMarkTipSeen(TIP_HISTORY) },
                onOpenVariants = {
                    historyOpen = false
                    controller.loadVariants(scope)
                    variantsOpen = true
                },
                onMessage = { feedback.show(it) },
                onStepTick = { haptic.tick() },
            )
        }

        // Panneau des variantes (branches)
        if (variantsOpen && !isFreeSketch) {
            VariantsPanel(
                tree = controller.variantTree,
                currentId = feuillet.meta.id,
                actions = variantActions,
                onClose = { variantsOpen = false },
                modifier = Modifier
                    .align(Alignment.BottomCenter)
                    .navigationBarsPadding()
                    .padding(bottom = 12.dp + phoneBarInset, start = 12.dp, end = 12.dp),
            )
        }

        // Timeline d'animation image par image
        if (animController.active && !isFreeSketch) {
            AnimationStrip(
                anim = animController,
                onExportGif = {
                    animController.exportGif(scope) { file, rc ->
                        if (file != null) controller.offerExport(file, "image/gif")
                        else controller.reportError(rc)
                    }
                },
                onExportMp4 = {
                    animController.exportMp4(scope) { file, rc ->
                        if (file != null) controller.offerExport(file, "video/mp4")
                        else controller.reportError(rc)
                    }
                },
                onClose = { animController.close() },
                modifier = Modifier
                    .align(Alignment.BottomCenter)
                    .navigationBarsPadding()
                    .padding(bottom = 12.dp + phoneBarInset, start = 12.dp, end = 12.dp)
                    .chromeAlpha(chromeFade),
            )
        }

        if (textTool.active) {
            TextToolBar(
                state = textTool,
                onChange = { textTool = it },
                onCancel = { textTool = textTool.copy(active = false, editingLayerId = -1, argb = null) },
                onApply = {
                    val tool = textTool
                    when {
                        tool.editingLayerId >= 0 ->
                            controller.studio.updateTextLayer(tool.editingLayerId, tool.toLayerInfo(selectedColor))
                        tool.editable -> controller.studio.addTextLayer(tool.toLayerInfo(selectedColor))
                        else -> controller.renderText(
                            fontAssetName = tool.fontId,
                            text = tool.text,
                            x = tool.canvasX,
                            y = tool.canvasY,
                            fontPx = tool.fontSizePx,
                            argb = selectedColor,
                            align = tool.align,
                            angleDeg = tool.angleDeg,
                            newLayer = tool.newLayer,
                        )
                    }
                    textTool = textTool.copy(active = false, text = "", editingLayerId = -1, argb = null)
                },
                fonts = importedFonts,
                fontNotice = fontNotice,
                onImportFont = { fontPicker.launch(arrayOf("*/*")) },
                onDeleteFont = { font ->
                    controller.studio.deleteFont(font.id) {
                        textTool = textTool.afterFontRemoved(font.id)
                        controller.studio.listFonts { importedFonts = it }
                    }
                },
                modifier = Modifier
                    .align(Alignment.BottomCenter)
                    .navigationBarsPadding()
                    .padding(bottom = 12.dp + phoneBarInset, start = 12.dp, end = 12.dp),
            )
        }

        // Prototype du lot G : interrupteur lu ici (rarement modifié), hôte non composé quand il est éteint.
        val workspaceStore = remember { WorkspaceLayoutStore(context) }
        val workspaceProtoOn by workspaceStore.enabled.collectAsState(initial = false)
        if (shouldComposeWorkspaceHost(workspaceProtoOn, isFreeSketch)) {
            WorkspacePrototypeHost(
                store = workspaceStore,
                controller = controller,
                handedness = preferences.handedness,
                quickSlots = preferences.quickMenuSlots,
                activeBrushProvider = { activeBrush },
                colorProvider = { selectedColor },
                previousColorProvider = { previousColor },
                recentColors = preferences.recentColors,
                onSelectBrush = { id ->
                    activeCustomBrushId = null
                    activeExtendedBrushId = null
                    activeBrush = id
                    isEraserSelected = false
                },
                onColorPreview = { argb ->
                    selectedColor = argb
                    isEraserSelected = false
                },
                onColorCommit = { argb ->
                    if (argb != selectedColor) previousColor = selectedColor
                    selectedColor = argb
                    isEraserSelected = false
                    callbacks.onCommitColor(argb)
                },
                onQuickAction = { act -> runQuickAction(act) },
                hidePinned = activePopover != ActivePopover.NONE,
            )
        }

        if (quickMenuOpen && !isFreeSketch) {
            QuickMenuOverlay(
                slots = preferences.quickMenuSlots,
                showIntroTip = preferences.quickMenuTipEnabled && TIP_QUICK_MENU !in preferences.seenTips,
                onIntroTipSeen = { callbacks.onMarkTipSeen(TIP_QUICK_MENU) },
                onAction = { act -> runQuickAction(act) },
                onSlotsChange = callbacks.onQuickMenuSlotsChange,
                onDismiss = { quickMenuOpen = false },
            )
        }

        // Barres d'actions de la sélection (en bas) : sélection ou transformation
        if (!isFreeSketch && selection.active) {
            val barModifier = Modifier
                .align(Alignment.BottomCenter)
                .navigationBarsPadding()
                .padding(bottom = 12.dp + phoneBarInset, start = 12.dp, end = 12.dp)
                .chromeAlpha(chromeFade)
            if (selection.transforming) {
                TransformBar(selection, barModifier)
            } else {
                SelectionBar(selection, barModifier)
            }
        }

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
                modifier = Modifier.align(Alignment.BottomCenter).navigationBarsPadding().padding(bottom = 24.dp + phoneBarInset),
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
                text = stringResource(
                    when (selection.shape) {
                        SelectionShape.LASSO -> R.string.sel_hint
                        SelectionShape.RECT -> R.string.sel_hint_rect
                        SelectionShape.ELLIPSE -> R.string.sel_hint_ellipse
                        SelectionShape.WAND -> R.string.sel_hint_wand
                    },
                ),
                actionLabel = null,
                onAction = {},
                modifier = Modifier.align(Alignment.TopCenter).statusBarsPadding().padding(top = statusTop).chromeAlpha(chromeFade),
            )
        }

        if (innovationsState.liveThumbnailEnabled && liveThumbBitmap != null && !isFreeSketch) {
            LiveThumbnailPip(
                bitmap = liveThumbBitmap,
                grayscale = innovationsState.liveThumbnailBw,
                modifier = Modifier
                    .align(Alignment.TopEnd)
                    .statusBarsPadding()
                    .padding(top = 60.dp, end = 12.dp),
            )
        }
        if (studyActive) {
            LaunchedEffect(studyActive, studyPaused, studyPoseIndex) {
                while (studyActive && !studyPaused) {
                    delay(1000L)
                    if (studyRemainingSec > 1) {
                        studyRemainingSec -= 1
                    } else if (studyPoseIndex + 1 < studyPoseTotal) {
                        studyPoseIndex += 1
                        studyRemainingSec = studyPoseDurationSec
                    } else {
                        studyActive = false
                    }
                }
            }
            TimedStudyBanner(
                poseIndex = studyPoseIndex,
                totalPoses = studyPoseTotal,
                remainingSec = studyRemainingSec,
                paused = studyPaused,
                onTogglePause = { studyPaused = !studyPaused },
                onNextPose = {
                    if (studyPoseIndex + 1 < studyPoseTotal) {
                        studyPoseIndex += 1
                        studyRemainingSec = studyPoseDurationSec
                    } else {
                        studyActive = false
                    }
                },
                onStop = { studyActive = false },
                modifier = Modifier
                    .align(Alignment.TopCenter)
                    .statusBarsPadding()
                    .padding(top = statusTop),
            )
        }
        if (radialMenuOpen) {
            val radialLabels = listOf(
                stringResource(R.string.tool_brush),
                stringResource(R.string.tool_eraser),
                stringResource(quickMenuLabelRes(QuickMenuAction.EYEDROPPER)),
                stringResource(quickMenuLabelRes(QuickMenuAction.UNDO)),
                stringResource(quickMenuLabelRes(QuickMenuAction.REDO)),
                stringResource(R.string.innov_mirror_flip),
                stringResource(R.string.innov_mirror_bw),
                stringResource(quickMenuLabelRes(QuickMenuAction.LAYERS)),
            )
            BlindRadialOverlay(
                sectorLabels = radialLabels,
                onSelectSector = { idx ->
                    when (idx) {
                        0 -> selectDrawingTool(useEraser = false)
                        1 -> selectDrawingTool(useEraser = true)
                        2 -> runQuickAction(QuickMenuAction.EYEDROPPER)
                        3 -> runQuickAction(QuickMenuAction.UNDO)
                        4 -> runQuickAction(QuickMenuAction.REDO)
                        5 -> updateDisplay(controller.display.toggleMirror())
                        6 -> updateDisplay(controller.display.toggleGrayscale())
                        7 -> runQuickAction(QuickMenuAction.LAYERS)
                    }
                },
                onDismiss = { radialMenuOpen = false },
            )
        }
        if (innovationsOpen) {
            InnovationsPanelDialog(
                state = innovationsState,
                swatches = liveSwatches,
                onStateChange = { next ->
                    if (next.studioMirrorBw != innovationsState.studioMirrorBw) {
                        updateDisplay(controller.display.copy(grayscale = next.studioMirrorBw))
                    }
                    if (next.selectedHarmony != innovationsState.selectedHarmony) {
                        val extracted = fr.pilmil.esquisse.atelier.InnovationsController.extractSwatchesFromBitmap(liveThumbBitmap, 6)
                        liveSwatches = (extracted + fr.pilmil.esquisse.atelier.InnovationsController.harmonySwatches(selectedColor, next.selectedHarmony)).distinct().take(8)
                    }
                    if (next.liveThumbnailEnabled && liveThumbBitmap == null) {
                        canvasView.captureThumbnail(maxSide = 128) { bmp -> liveThumbBitmap = bmp }
                    }
                    innovationsState = next
                },
                onPickSwatch = { argb ->
                    previousColor = selectedColor
                    selectedColor = argb
                    isEraserSelected = false
                },
                onQuickFlip = { updateDisplay(controller.display.toggleMirror()) },
                onOpenRadialMenu = { radialMenuOpen = true },
                onPickStudyImages = {
                    referencePicker.launch(arrayOf("image/*"))
                },
                onStartStudy = { sec ->
                    studyPoseDurationSec = sec
                    studyRemainingSec = sec
                    studyPoseIndex = 0
                    studyPaused = false
                    studyActive = true
                },
                onExportTandemPatch = {
                    activePopover = ActivePopover.NONE
                    journalSaver.launch("${feuillet.meta.title.ifBlank { "atelier" }}.esqpatch")
                },
                onImportTandemPatch = {
                    documentPicker.launch(arrayOf("*/*"))
                },
                onExportWorkshopTimelapse = {
                    controller.exportTimelapse(scope)
                },
                onDismiss = { innovationsOpen = false },
            )
        }

        // Étape 3 d'onboarding : choix Feuille vierge vs Briser la glace
        if (onboardingState.step == OnboardingStep.ICEBREAKER_CHOICE) {
            EsquisseStationeryTheme {
                IcebreakerChoiceOverlay(
                    onChooseBlank = callbacks.onChooseBlankSheet,
                    onChooseIcebreaker = callbacks.onChooseIcebreaker,
                )
            }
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
            EsquisseStationeryTheme { AboutDialog(onDismiss = { showAboutDialog = false }) }
        }
        if (showGuideDialog) {
            UserGuideDialog(onDismiss = { showGuideDialog = false })
        }
        tracePickList?.let { list ->
            TracePickerDialog(
                sheets = list,
                onPick = { e -> tracePickList = null; startTrace(e) },
                onDismiss = { tracePickList = null },
            )
        }

        if (controller.vectorEdit.active) {
            VectorEditOverlay(
                controller = controller,
                viewTransform = currentViewTransform,
                mirror = display.mirror,
                viewWidthPx = rootSize.width.toFloat(),
                activeColorArgb = selectedColor,
                topPaddingDp = statusTop,
                onDone = { controller.exitVectorEdit() },
            )
        } else if (!isFreeSketch && !fullScreenMode && !selection.transforming && !textTool.active &&
            controller.layers.any { it.id == controller.activeLayerId && it.isVector }
        ) {
            Surface(
                color = EsquisseColors.StudioFloatingBg,
                shape = RoundedCornerShape(18.dp),
                modifier = Modifier
                    .align(Alignment.BottomCenter)
                    .padding(bottom = phoneBarInset + 16.dp)
                    .heightIn(min = 48.dp)
                    .border(1.dp, EsquisseColors.StudioAccent, RoundedCornerShape(18.dp))
                    .clip(RoundedCornerShape(18.dp))
                    .clickable(role = Role.Button) {
                        fillActive = false
                        selection.finish()
                        controller.enterVectorEdit(controller.activeLayerId)
                    },
            ) {
                Box(
                    contentAlignment = Alignment.Center,
                    modifier = Modifier.heightIn(min = 48.dp).padding(horizontal = 16.dp),
                ) {
                    Text(
                        text = stringResource(R.string.ux_vector_edit_short),
                        color = EsquisseColors.StudioAccent,
                        fontSize = 12.sp,
                        fontWeight = FontWeight.SemiBold,
                    )
                }
            }
        }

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

        if (sizePresetsOpen) {
            SizePresetsDialog(
                currentSizePx = radiusPx,
                presets = preferences.sizePresetsPx,
                minSizePx = currentDescriptor.minSizePx,
                maxSizePx = currentDescriptor.maxSizePx,
                onSelect = { preset ->
                    radiusPx = preset
                    sizePresetsOpen = false
                    haptic.tick()
                },
                onSaveCurrent = {
                    callbacks.onSizePresetsChange(SizePresets.addPreset(preferences.sizePresetsPx, radiusPx))
                    haptic.tick()
                },
                onRemove = { px ->
                    callbacks.onSizePresetsChange(SizePresets.removePreset(preferences.sizePresetsPx, px))
                    haptic.tick()
                },
                onDismiss = { sizePresetsOpen = false },
            )
        }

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

@OptIn(ExperimentalFoundationApi::class)
@Composable
private fun ToolButton(
    selected: Boolean,
    contentDescription: String,
    onClick: () -> Unit,
    onLongClick: (() -> Unit)? = null,
    label: String? = null,
    drawingTool: Boolean = false,
    icon: @Composable (tint: Color) -> Unit,
) {
    Box(
        contentAlignment = Alignment.Center,
        modifier = Modifier
            .heightIn(min = 48.dp)
            .widthIn(min = 48.dp)
            .clip(CircleShape)
            .background(if (label != null) EsquisseColors.StudioFloatingElevated else Color.Transparent)
            .combinedClickable(
                onClick = onClick,
                onLongClick = onLongClick,
                role = Role.Button,
            )
            .then(if (drawingTool && selected) Modifier.border(2.dp, EsquisseColors.StudioAccent, CircleShape) else Modifier)
            .semantics {
                if (label == null) this.contentDescription = contentDescription
                if (drawingTool) this.selected = selected
            },
    ) {
        val tint = if (selected) EsquisseColors.StudioAccent else EsquisseColors.StudioPaperDefault
        if (label == null) {
            icon(tint)
        } else {
            Row(
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.spacedBy(4.dp),
                modifier = Modifier.padding(horizontal = 10.dp, vertical = 4.dp),
            ) {
                icon(tint)
                Text(label, color = tint, fontSize = 12.sp, fontWeight = FontWeight.SemiBold)
            }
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

private const val TIP_QUICK_MENU = "quick_menu_intro"
private const val TIP_HISTORY = "history_intro"
private const val TIP_VARIANT = "variant_arrival"
private const val TIP_SLIDER_DOCK = "slider_dock"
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

private data class StrokeRemovalTarget(val x: Float, val y: Float, val tolerance: Float, val step: Int, val layerId: Int)

/**
 * Geste unifié sur la pastille couleur : tap court ouvre le panneau Couleur, glissement au-delà du
 * seuil lance ColorDrop sans conflit avec le tap.
 */
@Composable
private fun Modifier.colorDropSwatchGesture(
    originProvider: () -> Offset,
    enabledProvider: () -> Boolean,
    onTap: () -> Unit,
    onDragStart: (rootX: Float, rootY: Float) -> Unit,
    onDragMove: (rootX: Float, rootY: Float, densityPx: Float) -> Unit,
    onDragEnd: () -> Unit,
    onDragCancel: () -> Unit,
): Modifier {
    val curOrigin = rememberUpdatedState(originProvider)
    val curEnabled = rememberUpdatedState(enabledProvider)
    val curOnTap = rememberUpdatedState(onTap)
    val curOnStart = rememberUpdatedState(onDragStart)
    val curOnMove = rememberUpdatedState(onDragMove)
    val curOnEnd = rememberUpdatedState(onDragEnd)
    val curOnCancel = rememberUpdatedState(onDragCancel)
    val interaction = remember { MutableInteractionSource() }
    return this
        .indication(interaction, LocalIndication.current)
        .onKeyEvent { event ->
            val activates = event.key == Key.Enter || event.key == Key.NumPadEnter ||
                event.key == Key.DirectionCenter || event.key == Key.Spacebar
            if (activates && event.type == KeyEventType.KeyUp) curOnTap.value()
            activates
        }
        .focusable(interactionSource = interaction)
        .semantics {
            onClick {
                curOnTap.value()
                true
            }
        }
        .pointerInput(Unit) {
            awaitEachGesture {
                val down = awaitFirstDown(requireUnconsumed = false)
                val slop = viewConfiguration.touchSlop
                val downOrigin = curOrigin.value()
                val startRootX = downOrigin.x + down.position.x
                val startRootY = downOrigin.y + down.position.y
                var dragging = false
                var cancelled = false
                var finished = false
                var ended = false
                try {
                    while (!finished) {
                        val event = awaitPointerEvent()
                        val change = event.changes.firstOrNull { it.id == down.id }
                        if (change == null) {
                            cancelled = true
                            finished = true
                            break
                        }
                        if (!change.pressed) {
                            finished = true
                            break
                        }
                        val origin = curOrigin.value()
                        val rx = origin.x + change.position.x
                        val ry = origin.y + change.position.y
                        if (!dragging && curEnabled.value() &&
                            ColorDropMath.isDragExceededSlop(rx - startRootX, ry - startRootY, slop)
                        ) {
                            dragging = true
                            change.consume()
                            curOnStart.value(rx, ry)
                        } else if (dragging) {
                            change.consume()
                            curOnMove.value(rx, ry, density)
                        }
                    }
                    if (dragging) {
                        ended = true
                        if (cancelled) curOnCancel.value() else curOnEnd.value()
                    } else if (!cancelled) {
                        curOnTap.value()
                    }
                } finally {
                    // Pastille retirée en plein glissement (plein écran…) : le réticule ne doit pas rester.
                    if (dragging && !ended) curOnCancel.value()
                }
            }
        }
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
private fun SizePresetsDialog(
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
