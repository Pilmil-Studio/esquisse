package fr.pilmil.esquisse.ui

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.gestures.detectDragGestures
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxScope
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.navigationBarsPadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.MutableIntState
import androidx.compose.runtime.MutableState
import androidx.compose.runtime.NonRestartableComposable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Brush as ComposeBrush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.onClick
import androidx.compose.ui.semantics.role
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.IntSize
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.atelier.AtelierController
import fr.pilmil.esquisse.atelier.DisplayOptions
import fr.pilmil.esquisse.atelier.SelectionController
import fr.pilmil.esquisse.canvas.EsquisseCanvasView
import fr.pilmil.esquisse.engine.EsquisseConstants
import fr.pilmil.esquisse.input.ViewTransform
import fr.pilmil.esquisse.prefs.UserPrefsData

/** Dégradé : poignées, aperçu et barre de validation. */
@Composable
@NonRestartableComposable
internal fun BoxScope.SketchGradientOverlay(
    gradientTypeState: MutableState<Int?>,
    gradientUseSecondColor: Boolean,
    preferences: UserPrefsData,
    selectedColorState: MutableIntState,
    display: DisplayOptions,
    phoneBarInset: Dp,
    canvasView: EsquisseCanvasView,
    currentViewTransform: ViewTransform,
    controller: AtelierController,
) {
    var gradientType by gradientTypeState
    val selectedColor by selectedColorState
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

/** Choix d’un trait à retirer. */
@Composable
@NonRestartableComposable
internal fun BoxScope.SketchStrokePickerOverlay(
    strokePickerOpenState: MutableState<Boolean>,
    strokeTargetState: MutableState<StrokeRemovalTarget?>,
    isFreeSketch: Boolean,
    currentViewTransform: ViewTransform,
    display: DisplayOptions,
    controller: AtelierController,
    phoneBarInset: Dp,
) {
    var strokePickerOpen by strokePickerOpenState
    var strokeTarget by strokeTargetState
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
}

@Composable
@NonRestartableComposable
internal fun BoxScope.SketchVectorEdit(
    controller: AtelierController,
    currentViewTransform: ViewTransform,
    display: DisplayOptions,
    rootSizeState: MutableState<IntSize>,
    selectedColorState: MutableIntState,
    statusTop: Dp,
    isFreeSketch: Boolean,
    fullScreenModeState: MutableState<Boolean>,
    selection: SelectionController,
    textToolState: MutableState<TextToolState>,
    phoneBarInset: Dp,
    fillActiveState: MutableState<Boolean>,
) {
    val rootSize by rootSizeState
    val selectedColor by selectedColorState
    val fullScreenMode by fullScreenModeState
    val textTool by textToolState
    var fillActive by fillActiveState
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
}
