package fr.pilmil.esquisse.ui

import android.graphics.Bitmap
import androidx.activity.compose.BackHandler
import androidx.compose.animation.AnimatedVisibility
import androidx.compose.animation.core.animateFloatAsState
import androidx.compose.animation.fadeIn
import androidx.compose.animation.fadeOut
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.gestures.detectVerticalDragGestures
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.navigationBarsPadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.statusBarsPadding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.filled.ArrowBack
import androidx.compose.material.icons.automirrored.filled.Redo
import androidx.compose.material.icons.automirrored.filled.Undo
import androidx.compose.material.icons.filled.Brush
import androidx.compose.material.icons.filled.CleaningServices
import androidx.compose.material.icons.filled.Close
import androidx.compose.material.icons.filled.Create
import androidx.compose.material.icons.filled.Edit
import androidx.compose.material.icons.filled.Tune
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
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
import androidx.compose.ui.draw.alpha
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.CornerRadius
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Color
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
import fr.pilmil.esquisse.canvas.EsquisseCanvasView
import fr.pilmil.esquisse.engine.EsquisseConstants
import fr.pilmil.esquisse.input.GestureEvent
import fr.pilmil.esquisse.input.ViewTransform
import fr.pilmil.esquisse.library.FeuilletEntry
import fr.pilmil.esquisse.prefs.Handedness
import fr.pilmil.esquisse.prefs.OnboardingState
import fr.pilmil.esquisse.prefs.OnboardingStep
import fr.pilmil.esquisse.prefs.UserPrefsData
import kotlinx.coroutines.delay
import java.util.Locale

private enum class ActivePopover {
    NONE,
    BRUSHES,
    COLOR,
    ATELIER,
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
) {
    val context = LocalContext.current
    val lifecycleOwner = LocalLifecycleOwner.current
    val haptic: HapticFeedback = remember(context) { AndroidHapticFeedback(context) }

    val docDir = feuillet.dir.absolutePath
    var canUndo by remember(docDir) { mutableStateOf(true) }
    var canRedo by remember(docDir) { mutableStateOf(false) }

    var activeBrush by rememberSaveable { mutableIntStateOf(EsquisseConstants.BRUSH_PENCIL) }
    var isEraserSelected by rememberSaveable { mutableStateOf(false) }
    var radiusPx by rememberSaveable { mutableFloatStateOf(16f) }
    var opacity by rememberSaveable { mutableFloatStateOf(0.95f) }
    var selectedColor by rememberSaveable {
        mutableIntStateOf(preferences.recentColors.firstOrNull() ?: 0xFF1E1E20.toInt())
    }
    var previousColor by rememberSaveable { mutableIntStateOf(selectedColor) }
    var activePopover by remember { mutableStateOf(ActivePopover.NONE) }
    var isActivelyDrawing by remember { mutableStateOf(false) }
    var isExiting by remember { mutableStateOf(false) }

    var freeSketchRemainingSec by rememberSaveable { mutableStateOf<Int?>(null) }
    val isFreeSketch = freeSketchRemainingSec != null

    var promptBanner by rememberSaveable(docDir) { mutableStateOf(initialPromptBanner) }
    var toastMessage by remember { mutableStateOf<String?>(null) }
    var toastNonce by remember { mutableIntStateOf(0) }

    val msgUndone = stringResource(R.string.toast_undone)
    val msgRedone = stringResource(R.string.toast_redone)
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

    var savedPanX by rememberSaveable(docDir) { mutableFloatStateOf(0f) }
    var savedPanY by rememberSaveable(docDir) { mutableFloatStateOf(0f) }
    var savedZoom by rememberSaveable(docDir) { mutableFloatStateOf(1f) }
    var savedRotation by rememberSaveable(docDir) { mutableFloatStateOf(0f) }
    var hasSavedTransform by rememberSaveable(docDir) { mutableStateOf(false) }

    val canvasView = remember(docDir) {
        EsquisseCanvasView(
            context = context,
            documentDir = docDir,
            requestedCanvasWidth = feuillet.meta.widthPx,
            requestedCanvasHeight = feuillet.meta.heightPx,
            initialTransform = ViewTransform(
                panX = savedPanX,
                panY = savedPanY,
                zoom = savedZoom,
                rotationRad = savedRotation,
            ),
            hasRestoredTransform = hasSavedTransform,
            onHistoryChanged = { u, r ->
                canUndo = u
                canRedo = r
            },
            onHistoryActionConfirmed = { isUndo ->
                haptic.pulseClick()
                showToast(if (isUndo) msgUndone else msgRedone)
            },
            onTransformChanged = { t ->
                savedPanX = t.panX
                savedPanY = t.panY
                savedZoom = t.zoom
                savedRotation = t.rotationRad
                hasSavedTransform = true
            },
            onViewReset = {
                haptic.pulseClick()
                showToast(msgViewReset)
            },
            onStrokeDrawingChanged = { drawing ->
                isActivelyDrawing = drawing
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

    var isStarted by remember { mutableStateOf(false) }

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
                    canvasView.onHostStop()
                }
                else -> Unit
            }
        }
        lifecycleOwner.lifecycle.addObserver(observer)
        onDispose {
            lifecycleOwner.lifecycle.removeObserver(observer)
            onCanvasCreated(null)
            canvasView.releaseAll()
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
        activePopover = ActivePopover.NONE
        canvasView.checkpoint()
        canvasView.captureThumbnail(maxSide = 512) { bmp ->
            onBackToGallery(bmp)
        }
    }

    BackHandler(enabled = !isFreeSketch) {
        if (activePopover != ActivePopover.NONE) {
            activePopover = ActivePopover.NONE
        } else {
            exitToGallery()
        }
    }

    val chromeAlpha by animateFloatAsState(
        targetValue = if (isActivelyDrawing) 0f else 1f,
        label = "chromeAlpha",
    )

    val currentViewTransform = ViewTransform(
        panX = savedPanX,
        panY = savedPanY,
        zoom = savedZoom,
        rotationRad = savedRotation,
    )

    Box(
        modifier = Modifier
            .fillMaxSize()
            .background(EsquisseColors.StudioWorkspaceBg),
    ) {
        CanvasSurface(
            view = canvasView,
            modifier = Modifier.fillMaxSize(),
        )

        // Amorce « Briser la glace » en surimpression Compose (hors document)
        if (onboardingState.icebreakerActive) {
            IcebreakerComposeOverlay(
                canvasWidth = feuillet.meta.widthPx.takeIf { it > 0 } ?: 1200,
                canvasHeight = feuillet.meta.heightPx.takeIf { it > 0 } ?: 1920,
                viewTransform = currentViewTransform,
                onDismiss = onDismissIcebreaker,
            )
        }

        // Interface normale (masquée pendant le mode Croquis libre)
        if (!isFreeSketch) {
            Column(
                horizontalAlignment = Alignment.CenterHorizontally,
                modifier = Modifier
                    .align(Alignment.TopCenter)
                    .statusBarsPadding()
                    .padding(top = 10.dp, start = 12.dp, end = 12.dp)
                    .alpha(chromeAlpha),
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
                            Icon(
                                imageVector = brushIconFor(activeBrush),
                                contentDescription = null,
                                tint = tint,
                            )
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
                            Icon(
                                imageVector = Icons.Default.CleaningServices,
                                contentDescription = null,
                                tint = tint,
                            )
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

                // Popovers ancrés sous la pilule
                when (activePopover) {
                    ActivePopover.BRUSHES -> {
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
                    ActivePopover.COLOR -> {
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
                        )
                    }
                    ActivePopover.ATELIER -> {
                        Spacer(modifier = Modifier.height(PilmilSpacing.sm))
                        AtelierPopover(
                            stylusOnlyMode = preferences.stylusOnlyMode,
                            palmThresholdMm = preferences.palmThresholdMm,
                            handedness = preferences.handedness,
                            onToggleStylusOnly = onToggleStylusOnly,
                            onPalmThresholdChange = onPalmThresholdChange,
                            onChangeHandedness = onChangeHandedness,
                            onStartFreeSketch = { minutes ->
                                activePopover = ActivePopover.NONE
                                isEraserSelected = false
                                freeSketchRemainingSec = minutes * 60
                            },
                            onResetView = {
                                activePopover = ActivePopover.NONE
                                canvasView.resetView()
                                showToast(msgViewReset)
                            },
                            onReplayGestures = {
                                activePopover = ActivePopover.NONE
                                onReplayGestures()
                            },
                        )
                    }
                    ActivePopover.NONE -> Unit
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
                    .alpha(chromeAlpha)
                    .border(1.dp, EsquisseColors.StudioBorder, RoundedCornerShape(18.dp)),
            ) {
                Column(
                    horizontalAlignment = Alignment.CenterHorizontally,
                    modifier = Modifier.padding(vertical = 12.dp, horizontal = 4.dp),
                ) {
                    Text(
                        text = "${radiusPx.toInt()}",
                        color = EsquisseColors.StudioPaperDefault,
                        fontSize = 11.sp,
                    )
                    Spacer(modifier = Modifier.height(4.dp))
                    VerticalTrackSlider(
                        value = radiusPx,
                        valueRange = 2f..64f,
                        stepForHaptic = 4f,
                        label = stringResource(R.string.slider_size),
                        haptic = haptic,
                        onValueChange = { radiusPx = it },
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
                    )
                }
            }

            // Consigne d'amorce issue du dé (si ouverte avec une amorce)
            promptBanner?.let { bannerText ->
                if (!onboardingState.icebreakerActive) {
                    Surface(
                        color = EsquisseColors.StudioFloatingBg,
                        shape = RoundedCornerShape(18.dp),
                        modifier = Modifier
                            .align(Alignment.BottomCenter)
                            .navigationBarsPadding()
                            .padding(bottom = 14.dp, start = 20.dp, end = 20.dp)
                            .widthIn(max = 540.dp)
                            .alpha(chromeAlpha)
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

        // Étape 3 d'onboarding : choix Feuille vierge vs Briser la glace
        if (onboardingState.step == OnboardingStep.ICEBREAKER_CHOICE) {
            IcebreakerChoiceOverlay(
                onChooseBlank = onChooseBlankSheet,
                onChooseIcebreaker = onChooseIcebreaker,
            )
        }

        // Toast discret lors des gestes invisibles
        AnimatedVisibility(
            visible = toastMessage != null,
            enter = fadeIn(),
            exit = fadeOut(),
            modifier = Modifier
                .align(Alignment.BottomCenter)
                .navigationBarsPadding()
                .padding(bottom = 66.dp),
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

private fun brushIconFor(brushId: Int) = when (brushId) {
    EsquisseConstants.BRUSH_PENCIL -> Icons.Default.Edit
    EsquisseConstants.BRUSH_PEN, EsquisseConstants.BRUSH_MARKER -> Icons.Default.Create
    else -> Icons.Default.Brush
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
    onValueChange: (Float) -> Unit,
) {
    val span = (valueRange.endInclusive - valueRange.start).coerceAtLeast(1e-4f)
    val fraction = ((value - valueRange.start) / span).coerceIn(0f, 1f)
    var lastBucket by remember {
        mutableIntStateOf(((value - valueRange.start) / stepForHaptic).toInt())
    }

    Box(
        modifier = Modifier
            .width(48.dp)
            .height(132.dp)
            .semantics { contentDescription = label }
            .pointerInput(valueRange) {
                detectVerticalDragGestures { change, _ ->
                    change.consume()
                    val f = (1f - (change.position.y / size.height.toFloat())).coerceIn(0f, 1f)
                    val newVal = valueRange.start + f * span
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
                radius = 7.dp.toPx(),
                center = Offset(size.width * 0.5f, size.height - fillH),
            )
        }
    }
}
