package fr.pilmil.esquisse.ui

import androidx.compose.animation.AnimatedVisibility
import androidx.compose.animation.core.tween
import androidx.compose.animation.fadeIn
import androidx.compose.animation.fadeOut
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxScope
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.defaultMinSize
import androidx.compose.foundation.layout.navigationBarsPadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.statusBarsPadding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material3.Icon
import androidx.compose.material3.Surface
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
import androidx.compose.ui.layout.positionInRoot
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.onClick
import androidx.compose.ui.semantics.role
import androidx.compose.ui.semantics.selected
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.semantics.stateDescription
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import fr.pilmil.core.platform.haptic.HapticFeedback
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.engine.EsquisseConstants
import fr.pilmil.esquisse.prefs.SizePresets
import fr.pilmil.esquisse.prefs.UserPrefsData

@Composable
@NonRestartableComposable
internal fun BoxScope.SketchSliderDock(
    preferences: UserPrefsData,
    haptic: HapticFeedback,
    callbacks: SketchCallbacks,
    toolbarHeight: Dp,
    chromeFade: ChromeFade,
    sliderBar: @Composable (horizontal: Boolean) -> Unit,
) {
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
                    sliderBar(true)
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
                    sliderBar(false)
                }
            }
        }
    }
}

/** Barre basse du téléphone et curseurs repliables. */
@Composable
@NonRestartableComposable
internal fun BoxScope.SketchPhoneControls(
    chromeFade: ChromeFade,
    slidersOpenState: MutableState<Boolean>,
    radiusPxState: MutableFloatState,
    opacityState: MutableFloatState,
    currentDescriptor: BrushDescriptor,
    sizeDraggingState: MutableState<Boolean>,
    opacityDraggingState: MutableState<Boolean>,
    preferences: UserPrefsData,
    callbacks: SketchCallbacks,
    haptic: HapticFeedback,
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
) {
    var slidersOpen by slidersOpenState
    var radiusPx by radiusPxState
    var opacity by opacityState
    var sizeDragging by sizeDraggingState
    var opacityDragging by opacityDraggingState
    val activeBrush by activeBrushState
    val isEraserSelected by isEraserSelectedState
    val selectedColor by selectedColorState
    var activePopover by activePopoverState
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
                    selectDrawingTool(false)
                    haptic.pulseClick()
                },
                selected = !isEraserSelected,
            ) { tint -> ToolIcon(brushId = activeBrush, tint = tint) }
            PhoneBarButton(
                stringResource(R.string.tool_eraser),
                onClick = {
                    slidersOpen = false
                    selectDrawingTool(true)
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

@Composable
@NonRestartableComposable
internal fun BoxScope.SketchSizePresets(
    sizePresetsOpenState: MutableState<Boolean>,
    radiusPxState: MutableFloatState,
    preferences: UserPrefsData,
    currentDescriptor: BrushDescriptor,
    haptic: HapticFeedback,
    callbacks: SketchCallbacks,
) {
    var sizePresetsOpen by sizePresetsOpenState
    var radiusPx by radiusPxState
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
}
