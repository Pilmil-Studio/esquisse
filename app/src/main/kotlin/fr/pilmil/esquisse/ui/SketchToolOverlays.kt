package fr.pilmil.esquisse.ui

import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.gestures.detectTapGestures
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
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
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
    currentViewTransform: ViewTransform,
    controller: AtelierController,
) {
    var gradientType by gradientTypeState
    val selectedColor by selectedColorState
    gradientType?.let { gType ->
        GradientToolOverlay(
            type = gType,
            startColor = selectedColor,
            endColor = if (gradientUseSecondColor) preferences.recentColors.getOrElse(1) { 0xFFFFFFFF.toInt() } else 0x00000000,
            transform = currentViewTransform,
            mirror = display.mirror,
            bottomInset = phoneBarInset,
            onCancel = { gradientType = null },
            onApply = { x0, y0, x1, y1, endColor ->
                controller.fillGradient(x0, y0, x1, y1, selectedColor, endColor, gType)
                gradientType = null
            },
        )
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
