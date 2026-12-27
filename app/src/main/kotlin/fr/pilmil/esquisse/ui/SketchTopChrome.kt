package fr.pilmil.esquisse.ui

import androidx.compose.foundation.ExperimentalFoundationApi
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.combinedClickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.ColumnScope
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.filled.ArrowBack
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.MutableFloatState
import androidx.compose.runtime.MutableIntState
import androidx.compose.runtime.MutableState
import androidx.compose.runtime.NonRestartableComposable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.layout.onGloballyPositioned
import androidx.compose.ui.layout.onSizeChanged
import androidx.compose.ui.layout.positionInRoot
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.onClick
import androidx.compose.ui.semantics.role
import androidx.compose.ui.semantics.selected
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import fr.pilmil.core.designsystem.PilmilSpacing
import fr.pilmil.core.platform.haptic.HapticFeedback
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.atelier.AtelierController
import fr.pilmil.esquisse.atelier.SelectionController
import fr.pilmil.esquisse.atelier.WorkspaceMode
import fr.pilmil.esquisse.canvas.EsquisseCanvasView
import fr.pilmil.esquisse.engine.EsquisseConstants
import fr.pilmil.esquisse.library.FeuilletEntry
import fr.pilmil.esquisse.prefs.Handedness
import fr.pilmil.esquisse.prefs.OnboardingState
import fr.pilmil.esquisse.prefs.OnboardingStep
import fr.pilmil.esquisse.prefs.UserPrefsData
import kotlin.math.max

@OptIn(ExperimentalLayoutApi::class)
@Composable
@NonRestartableComposable
internal fun ColumnScope.SketchToolPill(
    exitToGallery: () -> Unit,
    isExitingState: MutableState<Boolean>,
    toolbarHeightPxState: MutableIntState,
    historyTickProvider: () -> Int,
    canvasView: EsquisseCanvasView,
    haptic: HapticFeedback,
    feedback: FeedbackState,
    activeBrushState: MutableIntState,
    isEraserSelectedState: MutableState<Boolean>,
    selectDrawingTool: (Boolean) -> Unit,
    selectedColorState: MutableIntState,
    activePopoverState: MutableState<ActivePopover>,
    colorDropAllowed: Boolean,
    startColorDrop: (Float, Float) -> Unit,
    moveColorDrop: (Float, Float, Float) -> Unit,
    finishColorDrop: () -> Unit,
    cancelColorDrop: () -> Unit,
    canUndoState: MutableState<Boolean>,
    canRedoState: MutableState<Boolean>,
    workspaceModeState: MutableState<WorkspaceMode>,
    openAtelierPanel: () -> Unit,
    quickMenuOpenState: MutableState<Boolean>,
) {
    val isExiting by isExitingState
    var toolbarHeightPx by toolbarHeightPxState
    val activeBrush by activeBrushState
    val isEraserSelected by isEraserSelectedState
    val selectedColor by selectedColorState
    var activePopover by activePopoverState
    val canUndo by canUndoState
    val canRedo by canRedoState
    val workspaceMode by workspaceModeState
    var quickMenuOpen by quickMenuOpenState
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
                changeTick = historyTickProvider,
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
                    selectDrawingTool(false)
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
                    selectDrawingTool(true)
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

/** Pastilles et bulles sous la pilule : sélection, variante, astuces, décalque, repères. */
@Composable
@NonRestartableComposable
internal fun ColumnScope.SketchTopBanners(
    badgeVisible: Boolean,
    selection: SelectionController,
    controller: AtelierController,
    feuillet: FeuilletEntry,
    isFreeSketch: Boolean,
    preferences: UserPrefsData,
    variantsOpenState: MutableState<Boolean>,
    historyOpenState: MutableState<Boolean>,
    callbacks: SketchCallbacks,
    phone: Boolean,
    onboardingState: OnboardingState,
    traceSheetIdState: MutableState<String?>,
    traceTitleState: MutableState<String>,
    traceOpacityState: MutableFloatState,
    saveTrace: () -> Unit,
    guidesEditingState: MutableState<Boolean>,
    guidesXState: MutableState<List<Float>>,
    guidesYState: MutableState<List<Float>>,
    setGuides: (List<Float>, List<Float>) -> Unit,
    canvasView: EsquisseCanvasView,
) {
    var variantsOpen by variantsOpenState
    var historyOpen by historyOpenState
    var traceSheetId by traceSheetIdState
    val traceTitle by traceTitleState
    var traceOpacity by traceOpacityState
    var guidesEditing by guidesEditingState
    val guidesX by guidesXState
    val guidesY by guidesYState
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
}

@Composable
@NonRestartableComposable
internal fun ColumnScope.SketchSandboxPills(
    onboardingState: OnboardingState,
    activePopoverState: MutableState<ActivePopover>,
    callbacks: SketchCallbacks,
    showOnboardingTipsState: MutableState<Boolean>,
    onboardingTipIndexState: MutableIntState,
    showGuideDialogState: MutableState<Boolean>,
    preferences: UserPrefsData,
) {
    val activePopover by activePopoverState
    var showOnboardingTips by showOnboardingTipsState
    var onboardingTipIndex by onboardingTipIndexState
    var showGuideDialog by showGuideDialogState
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
