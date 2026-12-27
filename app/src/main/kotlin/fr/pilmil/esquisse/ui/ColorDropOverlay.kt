package fr.pilmil.esquisse.ui

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.offset
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.statusBarsPadding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.Slider
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.semantics.stateDescription
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.IntOffset
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.input.ColorDropMath
import fr.pilmil.esquisse.input.ColorDropPhase
import fr.pilmil.esquisse.input.ColorDropUiState
import kotlin.math.roundToInt

/**
 * Réticule flottant du dépôt de couleur (phases glisser / seuil en direct) et bandeau de réglage
 * post-dépôt avec curseur accessible. Aucun coût ni recomposition en état `IDLE`.
 */
@Composable
fun ColorDropOverlay(
    state: ColorDropUiState,
    rootWidthPx: Float,
    rootHeightPx: Float,
    topOffsetDp: Float,
    onAdjustTolerance: (Float) -> Unit,
    onAdjustDragState: (Boolean) -> Unit,
    onDismissAdjust: () -> Unit,
    modifier: Modifier = Modifier,
) {
    if (!state.active) return
    val density = LocalDensity.current
    val pct = (state.tolerance * 100f).roundToInt()

    Box(modifier = modifier.fillMaxSize()) {
        if (state.phase == ColorDropPhase.DRAGGING || state.phase == ColorDropPhase.LIVE_THRESHOLD) {
            val offsetPx = with(density) { ColorDropUiState.RETICLE_OFFSET_DP.dp.toPx() }
            val (rx, ry) = ColorDropMath.reticleOffset(
                fingerX = state.fingerX,
                fingerY = state.fingerY,
                offsetPx = offsetPx,
                rootW = rootWidthPx,
                rootH = rootHeightPx,
            )
            Canvas(modifier = Modifier.fillMaxSize()) {
                val center = Offset(rx, ry)
                val ringRadius = 22.dp.toPx()
                val ringAlpha = if (state.insideCanvas) 1f else 0.45f
                drawCircle(
                    color = Color(0xB3000000).copy(alpha = 0.7f * ringAlpha),
                    radius = ringRadius + 2.dp.toPx(),
                    center = center,
                    style = Stroke(width = 3.dp.toPx()),
                )
                drawCircle(
                    color = Color(state.colorArgb).copy(alpha = ringAlpha),
                    radius = ringRadius - 2.dp.toPx(),
                    center = center,
                )
                drawCircle(
                    color = EsquisseColors.StudioPaperDefault.copy(alpha = ringAlpha),
                    radius = ringRadius,
                    center = center,
                    style = Stroke(width = 2.dp.toPx()),
                )
                // Repère précis au point cible exact sous le réticule.
                drawCircle(
                    color = Color(0xCC000000),
                    radius = 3.5.dp.toPx(),
                    center = Offset(state.fingerX, state.fingerY),
                )
                drawCircle(
                    color = Color.White,
                    radius = 2.dp.toPx(),
                    center = Offset(state.fingerX, state.fingerY),
                )
            }
            val labelText = when {
                state.phase == ColorDropPhase.LIVE_THRESHOLD ->
                    stringResource(R.string.ux_plaisir_colordrop_threshold_fmt, pct)
                state.insideCanvas -> stringResource(R.string.ux_plaisir_colordrop_hint)
                else -> stringResource(R.string.ux_plaisir_colordrop_outside)
            }
            val chipY = with(density) {
                (ry - 48.dp.toPx()).coerceAtLeast(16.dp.toPx()).roundToInt()
            }
            val chipX = with(density) {
                (rx - 90.dp.toPx()).coerceIn(12.dp.toPx(), (rootWidthPx - 192.dp.toPx()).coerceAtLeast(12.dp.toPx()))
                    .roundToInt()
            }
            Surface(
                color = EsquisseColors.StudioFloatingBg,
                shape = RoundedCornerShape(14.dp),
                modifier = Modifier
                    .offset { IntOffset(chipX, chipY) }
                    .widthIn(max = 260.dp)
                    .border(1.dp, EsquisseColors.StudioBorder, RoundedCornerShape(14.dp)),
            ) {
                Column(
                    verticalArrangement = Arrangement.spacedBy(4.dp),
                    modifier = Modifier.padding(horizontal = 12.dp, vertical = 6.dp),
                ) {
                    Text(
                        text = labelText,
                        color = EsquisseColors.StudioPaperDefault,
                        fontSize = 12.sp,
                        fontWeight = FontWeight.Medium,
                    )
                    if (state.phase == ColorDropPhase.LIVE_THRESHOLD) {
                        val norm = ((state.tolerance - ColorDropUiState.MIN_TOLERANCE) /
                            (ColorDropUiState.MAX_TOLERANCE - ColorDropUiState.MIN_TOLERANCE)).coerceIn(0f, 1f)
                        LinearProgressIndicator(
                            progress = { norm },
                            color = EsquisseColors.StudioAccent,
                            trackColor = EsquisseColors.StudioBorder,
                            modifier = Modifier.width(156.dp),
                        )
                    }
                }
            }
        } else if (state.phase == ColorDropPhase.POST_DROP_ADJUST) {
            val thresholdLabel = stringResource(R.string.ux_plaisir_colordrop_threshold_fmt, pct)
            Surface(
                color = EsquisseColors.StudioFloatingBg,
                shape = RoundedCornerShape(18.dp),
                modifier = Modifier
                    .align(Alignment.TopCenter)
                    .statusBarsPadding()
                    .padding(top = topOffsetDp.dp, start = 16.dp, end = 16.dp)
                    .widthIn(max = 380.dp)
                    .fillMaxWidth()
                    .border(1.dp, EsquisseColors.StudioBorder, RoundedCornerShape(18.dp)),
            ) {
                Row(
                    verticalAlignment = Alignment.CenterVertically,
                    horizontalArrangement = Arrangement.spacedBy(8.dp),
                    modifier = Modifier.padding(start = 14.dp, end = 4.dp, top = 4.dp, bottom = 4.dp),
                ) {
                    Box(
                        modifier = Modifier
                            .size(18.dp)
                            .background(Color(state.colorArgb), RoundedCornerShape(6.dp))
                            .border(1.dp, EsquisseColors.StudioPaperDefault, RoundedCornerShape(6.dp)),
                    )
                    Column(modifier = Modifier.weight(1f)) {
                        Text(
                            text = thresholdLabel,
                            color = EsquisseColors.StudioPaperDefault,
                            fontSize = 12.sp,
                            fontWeight = FontWeight.Medium,
                        )
                        Slider(
                            value = state.tolerance,
                            onValueChange = {
                                onAdjustDragState(true)
                                onAdjustTolerance(it)
                            },
                            onValueChangeFinished = { onAdjustDragState(false) },
                            valueRange = ColorDropUiState.MIN_TOLERANCE..ColorDropUiState.MAX_TOLERANCE,
                            colors = studioSliderColors(),
                            modifier = Modifier
                                .heightIn(min = 48.dp)
                                .semantics {
                                    contentDescription = thresholdLabel
                                    stateDescription = "$pct%"
                                },
                        )
                    }
                    TextButton(
                        onClick = onDismissAdjust,
                        modifier = Modifier.heightIn(min = 48.dp),
                    ) {
                        Text(
                            stringResource(R.string.ux_plaisir_colordrop_done),
                            color = EsquisseColors.StudioAccent,
                        )
                    }
                }
            }
        }
    }
}
