package fr.pilmil.esquisse.ui

import android.graphics.Bitmap
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.gestures.detectDragGestures
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.selection.selectable
import androidx.compose.foundation.selection.selectableGroup
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.Close
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Button
import androidx.compose.material3.FilterChip
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Surface
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.material3.minimumInteractiveComponentSize
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.ColorFilter
import androidx.compose.ui.graphics.ColorMatrix
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.CustomAccessibilityAction
import androidx.compose.ui.semantics.LiveRegionMode
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.customActions
import androidx.compose.ui.semantics.heading
import androidx.compose.ui.semantics.liveRegion
import androidx.compose.ui.semantics.role
import androidx.compose.ui.semantics.selected
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import fr.pilmil.esquisse.R
import kotlin.math.atan2
import kotlin.math.cos
import kotlin.math.hypot
import kotlin.math.roundToInt
import kotlin.math.sin

enum class ProportionGridMode { NONE, THIRDS, GOLDEN }

enum class HarmonyChoice { ZORN, TRIAD, COMPLEMENTARY, ANALOGOUS }

data class AtelierInnovationsState(
    val spectralMix: Boolean = false,
    val activePaperKneaded: Boolean = false,
    val dryAccumulation: Boolean = false,
    val impastoRelief: Boolean = false,
    val organicSymmetry: Boolean = false,
    val gestureGuides: Boolean = false,
    val gapTolerantFill: Boolean = false,
    val studioMirrorBw: Boolean = false,
    val studioMirrorNeg: Boolean = false,
    val proportionGrid: ProportionGridMode = ProportionGridMode.NONE,
    val liveThumbnailEnabled: Boolean = false,
    val liveThumbnailBw: Boolean = false,
    val comicGridEnabled: Boolean = false,
    val comicMangaOrder: Boolean = false,
    val comicShowBleed: Boolean = false,
    val comicSoftProof: Boolean = false,
    val wrapAroundMode: Boolean = false,
    val parallelRuler: Boolean = false,
    val liftOffTaper: Boolean = true,
    val selectedHarmony: HarmonyChoice = HarmonyChoice.ZORN,
)

@Composable
fun GlobalInnovationsDialog(
    state: AtelierInnovationsState,
    onStateChange: (AtelierInnovationsState) -> Unit,
    onDismiss: () -> Unit,
) {
    AlertDialog(
        onDismissRequest = onDismiss,
        title = {
            Text(
                text = stringResource(R.string.innov_panel_title),
                modifier = Modifier.semantics { heading() },
            )
        },
        text = {
            Column(
                modifier = Modifier
                    .widthIn(max = 460.dp)
                    .verticalScroll(rememberScrollState()),
                verticalArrangement = Arrangement.spacedBy(8.dp),
            ) {
                ToggleRow(stringResource(R.string.innov_spectral_mix), state.spectralMix) {
                    onStateChange(state.copy(spectralMix = it))
                }
                ToggleRow(stringResource(R.string.innov_active_paper), state.activePaperKneaded) {
                    onStateChange(state.copy(activePaperKneaded = it))
                }
                ToggleRow(stringResource(R.string.innov_dry_accum), state.dryAccumulation) {
                    onStateChange(state.copy(dryAccumulation = it))
                }
                ToggleRow(stringResource(R.string.innov_impasto), state.impastoRelief) {
                    onStateChange(state.copy(impastoRelief = it))
                }
                ToggleRow(stringResource(R.string.innov_organic_symmetry), state.organicSymmetry) {
                    onStateChange(state.copy(organicSymmetry = it))
                }
                ToggleRow(stringResource(R.string.innov_gesture_guides), state.gestureGuides) {
                    onStateChange(state.copy(gestureGuides = it))
                }
                ToggleRow(stringResource(R.string.innov_thumb_title), state.liveThumbnailEnabled) {
                    onStateChange(state.copy(liveThumbnailEnabled = it))
                }
            }
        },
        confirmButton = {
            TextButton(
                onClick = onDismiss,
                modifier = Modifier.minimumInteractiveComponentSize(),
            ) {
                Text(stringResource(android.R.string.ok))
            }
        },
    )
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
fun InnovationsPanelDialog(
    state: AtelierInnovationsState,
    swatches: List<Int>,
    onStateChange: (AtelierInnovationsState) -> Unit,
    onPickSwatch: (Int) -> Unit,
    onQuickFlip: () -> Unit,
    onOpenRadialMenu: () -> Unit,
    onPickStudyImages: () -> Unit,
    onStartStudy: (secondsPerPose: Int) -> Unit,
    onExportTandemPatch: () -> Unit,
    onImportTandemPatch: () -> Unit,
    onExportWorkshopTimelapse: () -> Unit,
    onDismiss: () -> Unit,
) {
    var poseSeconds by remember { mutableIntStateOf(60) }
    AlertDialog(
        onDismissRequest = onDismiss,
        title = {
            Text(
                text = stringResource(R.string.innov_panel_title),
                modifier = Modifier.semantics { heading() },
            )
        },
        text = {
            Column(
                modifier = Modifier
                    .widthIn(max = 460.dp)
                    .verticalScroll(rememberScrollState()),
                verticalArrangement = Arrangement.spacedBy(10.dp),
            ) {
                SectionHeader(stringResource(R.string.innov_mirror_title))
                ToggleRow(
                    label = stringResource(R.string.innov_mirror_bw),
                    checked = state.studioMirrorBw,
                    onCheckedChange = { onStateChange(state.copy(studioMirrorBw = it)) },
                )
                ToggleRow(
                    label = stringResource(R.string.innov_mirror_neg),
                    checked = state.studioMirrorNeg,
                    onCheckedChange = { onStateChange(state.copy(studioMirrorNeg = it)) },
                )
                OutlinedButton(
                    onClick = onQuickFlip,
                    modifier = Modifier.minimumInteractiveComponentSize(),
                ) {
                    Text(stringResource(R.string.innov_mirror_flip))
                }
                FlowRow(
                    modifier = Modifier.selectableGroup(),
                    horizontalArrangement = Arrangement.spacedBy(8.dp),
                    verticalArrangement = Arrangement.spacedBy(6.dp),
                ) {
                    listOf(
                        ProportionGridMode.NONE to R.string.innov_mirror_grid_none,
                        ProportionGridMode.THIRDS to R.string.innov_mirror_grid_thirds,
                        ProportionGridMode.GOLDEN to R.string.innov_mirror_grid_golden,
                    ).forEach { (mode, labelId) ->
                        FilterChip(
                            selected = state.proportionGrid == mode,
                            onClick = { onStateChange(state.copy(proportionGrid = mode)) },
                            label = { Text(stringResource(labelId)) },
                            modifier = Modifier.minimumInteractiveComponentSize(),
                        )
                    }
                }

                HorizontalDivider()
                SectionHeader(stringResource(R.string.innov_radial_title))
                OutlinedButton(
                    onClick = {
                        onDismiss()
                        onOpenRadialMenu()
                    },
                    modifier = Modifier.minimumInteractiveComponentSize(),
                ) {
                    Text(stringResource(R.string.innov_radial_title))
                }

                HorizontalDivider()
                SectionHeader(stringResource(R.string.innov_thumb_title))
                ToggleRow(
                    label = stringResource(R.string.innov_thumb_title),
                    checked = state.liveThumbnailEnabled,
                    onCheckedChange = { onStateChange(state.copy(liveThumbnailEnabled = it)) },
                )
                if (state.liveThumbnailEnabled) {
                    ToggleRow(
                        label = stringResource(R.string.innov_thumb_bw),
                        checked = state.liveThumbnailBw,
                        onCheckedChange = { onStateChange(state.copy(liveThumbnailBw = it)) },
                    )
                }

                HorizontalDivider()
                SectionHeader(stringResource(R.string.innov_study_title))
                FlowRow(
                    horizontalArrangement = Arrangement.spacedBy(8.dp),
                    verticalArrangement = Arrangement.spacedBy(6.dp),
                ) {
                    listOf(30, 60, 300).forEach { sec ->
                        FilterChip(
                            selected = poseSeconds == sec,
                            onClick = { poseSeconds = sec },
                            label = { Text("${sec}s") },
                            modifier = Modifier.minimumInteractiveComponentSize(),
                        )
                    }
                }
                FlowRow(
                    horizontalArrangement = Arrangement.spacedBy(8.dp),
                    verticalArrangement = Arrangement.spacedBy(6.dp),
                ) {
                    OutlinedButton(
                        onClick = onPickStudyImages,
                        modifier = Modifier.minimumInteractiveComponentSize(),
                    ) {
                        Text(stringResource(R.string.innov_study_pick_images))
                    }
                    Button(
                        onClick = {
                            onDismiss()
                            onStartStudy(poseSeconds)
                        },
                        modifier = Modifier.minimumInteractiveComponentSize(),
                    ) {
                        Text(stringResource(R.string.innov_study_start))
                    }
                }

                HorizontalDivider()
                SectionHeader(stringResource(R.string.innov_comic_title))
                ToggleRow(
                    label = stringResource(R.string.innov_comic_ltr),
                    checked = state.comicGridEnabled,
                    onCheckedChange = { onStateChange(state.copy(comicGridEnabled = it)) },
                )
                if (state.comicGridEnabled) {
                    ToggleRow(
                        label = stringResource(R.string.innov_comic_manga),
                        checked = state.comicMangaOrder,
                        onCheckedChange = { onStateChange(state.copy(comicMangaOrder = it)) },
                    )
                    ToggleRow(
                        label = stringResource(R.string.innov_comic_bleed),
                        checked = state.comicShowBleed,
                        onCheckedChange = { onStateChange(state.copy(comicShowBleed = it)) },
                    )
                }
                ToggleRow(
                    label = stringResource(R.string.innov_comic_softproof),
                    checked = state.comicSoftProof,
                    onCheckedChange = { onStateChange(state.copy(comicSoftProof = it)) },
                )

                HorizontalDivider()
                SectionHeader(stringResource(R.string.innov_palette_live))
                FlowRow(
                    modifier = Modifier.selectableGroup(),
                    horizontalArrangement = Arrangement.spacedBy(8.dp),
                    verticalArrangement = Arrangement.spacedBy(6.dp),
                ) {
                    listOf(
                        HarmonyChoice.ZORN to R.string.innov_harmony_zorn,
                        HarmonyChoice.TRIAD to R.string.innov_harmony_triad,
                        HarmonyChoice.COMPLEMENTARY to R.string.innov_harmony_comp,
                        HarmonyChoice.ANALOGOUS to R.string.innov_harmony_analog,
                    ).forEach { (choice, labelId) ->
                        FilterChip(
                            selected = state.selectedHarmony == choice,
                            onClick = { onStateChange(state.copy(selectedHarmony = choice)) },
                            label = { Text(stringResource(labelId)) },
                            modifier = Modifier.minimumInteractiveComponentSize(),
                        )
                    }
                }
                if (swatches.isNotEmpty()) {
                    FlowRow(
                        horizontalArrangement = Arrangement.spacedBy(8.dp),
                        verticalArrangement = Arrangement.spacedBy(8.dp),
                    ) {
                        swatches.forEach { argb ->
                            Box(
                                modifier = Modifier
                                    .size(48.dp)
                                    .clip(CircleShape)
                                    .background(Color(argb))
                                    .border(1.dp, MaterialTheme.colorScheme.outline, CircleShape)
                                    .clickable(onClick = { onPickSwatch(argb) })
                                    .semantics {
                                        role = Role.Button
                                        contentDescription = "#${(argb and 0xFFFFFF).toString(16).padStart(6, '0')}"
                                    },
                            )
                        }
                    }
                }

                HorizontalDivider()
                ToggleRow(stringResource(R.string.innov_gap_fill), state.gapTolerantFill) {
                    onStateChange(state.copy(gapTolerantFill = it))
                }

                HorizontalDivider()
                SectionHeader(stringResource(R.string.innov_tandem_title))
                FlowRow(
                    horizontalArrangement = Arrangement.spacedBy(8.dp),
                    verticalArrangement = Arrangement.spacedBy(6.dp),
                ) {
                    OutlinedButton(
                        onClick = onExportTandemPatch,
                        modifier = Modifier.minimumInteractiveComponentSize(),
                    ) {
                        Text(stringResource(R.string.innov_tandem_export))
                    }
                    OutlinedButton(
                        onClick = onImportTandemPatch,
                        modifier = Modifier.minimumInteractiveComponentSize(),
                    ) {
                        Text(stringResource(R.string.innov_tandem_import))
                    }
                    OutlinedButton(
                        onClick = onExportWorkshopTimelapse,
                        modifier = Modifier.minimumInteractiveComponentSize(),
                    ) {
                        Text(stringResource(R.string.innov_camera_title))
                    }
                }
            }
        },
        confirmButton = {
            TextButton(
                onClick = onDismiss,
                modifier = Modifier.minimumInteractiveComponentSize(),
            ) {
                Text(stringResource(android.R.string.ok))
            }
        },
    )
}

@Composable
private fun SectionHeader(title: String) {
    Text(
        text = title,
        style = MaterialTheme.typography.titleSmall.copy(fontWeight = FontWeight.SemiBold),
        modifier = Modifier.semantics { heading() },
    )
}

@Composable
private fun ToggleRow(
    label: String,
    checked: Boolean,
    onCheckedChange: (Boolean) -> Unit,
) {
    Row(
        modifier = Modifier
            .fillMaxWidth()
            .minimumInteractiveComponentSize()
            .selectable(
                selected = checked,
                role = Role.Switch,
                onClick = { onCheckedChange(!checked) },
            )
            .padding(vertical = 4.dp),
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.SpaceBetween,
    ) {
        Text(
            text = label,
            style = MaterialTheme.typography.bodyMedium,
            modifier = Modifier.weight(1f).padding(end = 8.dp),
        )
        Switch(checked = checked, onCheckedChange = null)
    }
}

@Composable
fun StudioProportionAndComicOverlay(
    proportionGrid: ProportionGridMode,
    comicGridEnabled: Boolean,
    comicMangaOrder: Boolean,
    comicShowBleed: Boolean,
    modifier: Modifier = Modifier,
) {
    if (proportionGrid == ProportionGridMode.NONE && !comicGridEnabled) return
    Canvas(modifier = modifier.fillMaxSize()) {
        val w = size.width
        val h = size.height
        val lineColor = Color(0x66FFFFFF)
        val shadowColor = Color(0x55000000)

        fun drawGuideLine(start: Offset, end: Offset) {
            drawLine(shadowColor, start, end, strokeWidth = 3f)
            drawLine(lineColor, start, end, strokeWidth = 1.5f)
        }

        when (proportionGrid) {
            ProportionGridMode.NONE -> Unit
            ProportionGridMode.THIRDS -> {
                drawGuideLine(Offset(w / 3f, 0f), Offset(w / 3f, h))
                drawGuideLine(Offset(2f * w / 3f, 0f), Offset(2f * w / 3f, h))
                drawGuideLine(Offset(0f, h / 3f), Offset(w, h / 3f))
                drawGuideLine(Offset(0f, 2f * h / 3f), Offset(w, 2f * h / 3f))
            }
            ProportionGridMode.GOLDEN -> {
                val g1 = 0.382f
                val g2 = 0.618f
                drawGuideLine(Offset(w * g1, 0f), Offset(w * g1, h))
                drawGuideLine(Offset(w * g2, 0f), Offset(w * g2, h))
                drawGuideLine(Offset(0f, h * g1), Offset(w, h * g1))
                drawGuideLine(Offset(0f, h * g2), Offset(w, h * g2))
            }
        }

        if (comicGridEnabled) {
            val bleed = if (comicShowBleed) minOf(w, h) * 0.03f else 0f
            val gutter = minOf(w, h) * 0.02f
            if (comicShowBleed) {
                drawRect(
                    color = Color(0x88E53935),
                    topLeft = Offset(bleed, bleed),
                    size = Size(w - 2f * bleed, h - 2f * bleed),
                    style = Stroke(width = 2f),
                )
            }
            val innerLeft = bleed + gutter
            val innerTop = bleed + gutter
            val innerW = (w - 2f * (bleed + gutter)).coerceAtLeast(1f)
            val innerH = (h - 2f * (bleed + gutter)).coerceAtLeast(1f)
            val colW = (innerW - gutter) / 2f
            val rowH = (innerH - gutter) / 2f
            for (r in 0..1) {
                for (c in 0..1) {
                    val col = if (comicMangaOrder) 1 - c else c
                    val x = innerLeft + col * (colW + gutter)
                    val y = innerTop + r * (rowH + gutter)
                    drawRect(
                        color = Color(0xAA1E1E1E),
                        topLeft = Offset(x, y),
                        size = Size(colW, rowH),
                        style = Stroke(width = 3f),
                    )
                }
            }
        }
    }
}

@Composable
fun LiveThumbnailPip(
    bitmap: Bitmap?,
    grayscale: Boolean,
    modifier: Modifier = Modifier,
) {
    if (bitmap == null) return
    val matrix = remember(grayscale) {
        if (grayscale) {
            ColorFilter.colorMatrix(ColorMatrix().apply { setToSaturation(0f) })
        } else {
            null
        }
    }
    Surface(
        modifier = modifier
            .size(84.dp)
            .border(1.dp, MaterialTheme.colorScheme.outline, RoundedCornerShape(8.dp)),
        shape = RoundedCornerShape(8.dp),
        tonalElevation = 4.dp,
    ) {
        Image(
            bitmap = bitmap.asImageBitmap(),
            contentDescription = stringResource(R.string.innov_thumb_desc),
            contentScale = ContentScale.Fit,
            colorFilter = matrix,
            modifier = Modifier.fillMaxSize().padding(2.dp),
        )
    }
}

@Composable
fun BlindRadialOverlay(
    sectorLabels: List<String>,
    onSelectSector: (Int) -> Unit,
    onDismiss: () -> Unit,
    modifier: Modifier = Modifier,
) {
    var highlightedSector by remember { mutableIntStateOf(-1) }
    val count = sectorLabels.size.coerceAtLeast(1)
    Box(
        modifier = modifier
            .fillMaxSize()
            .background(Color(0x66000000))
            .pointerInput(count) {
                detectDragGestures(
                    onDragEnd = {
                        if (highlightedSector in 0 until count) {
                            onSelectSector(highlightedSector)
                        }
                        onDismiss()
                    },
                    onDragCancel = { onDismiss() },
                ) { change, _ ->
                    val cx = size.width / 2f
                    val cy = size.height / 2f
                    val dx = change.position.x - cx
                    val dy = change.position.y - cy
                    if (hypot(dx, dy) > 40f) {
                        var angle = Math.toDegrees(atan2(dy.toDouble(), dx.toDouble()))
                        if (angle < 0) angle += 360.0
                        highlightedSector = (((angle + 180.0 / count) % 360.0) / (360.0 / count)).toInt()
                            .coerceIn(0, count - 1)
                    } else {
                        highlightedSector = -1
                    }
                }
            },
        contentAlignment = Alignment.Center,
    ) {
        Surface(
            shape = RoundedCornerShape(20.dp),
            tonalElevation = 8.dp,
            modifier = Modifier.padding(24.dp),
        ) {
            Column(
                modifier = Modifier.padding(16.dp),
                horizontalAlignment = Alignment.CenterHorizontally,
                verticalArrangement = Arrangement.spacedBy(10.dp),
            ) {
                Text(
                    text = stringResource(R.string.innov_radial_title),
                    style = MaterialTheme.typography.titleMedium,
                    modifier = Modifier.semantics { heading() },
                )
                Text(
                    text = stringResource(R.string.innov_radial_hint),
                    style = MaterialTheme.typography.bodySmall,
                )
                sectorLabels.chunked(2).forEachIndexed { rowIdx, pair ->
                    Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                        pair.forEachIndexed { colIdx, label ->
                            val idx = rowIdx * 2 + colIdx
                            FilterChip(
                                selected = highlightedSector == idx,
                                onClick = {
                                    onSelectSector(idx)
                                    onDismiss()
                                },
                                label = { Text(label) },
                                modifier = Modifier.minimumInteractiveComponentSize(),
                            )
                        }
                    }
                }
                IconButton(
                    onClick = onDismiss,
                    modifier = Modifier.minimumInteractiveComponentSize(),
                ) {
                    Icon(
                        imageVector = Icons.Default.Close,
                        contentDescription = stringResource(R.string.innov_radial_close),
                    )
                }
            }
        }
    }
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
fun TimedStudyBanner(
    poseIndex: Int,
    totalPoses: Int,
    remainingSec: Int,
    paused: Boolean,
    onTogglePause: () -> Unit,
    onNextPose: () -> Unit,
    onStop: () -> Unit,
    modifier: Modifier = Modifier,
) {
    Surface(
        modifier = modifier,
        shape = RoundedCornerShape(14.dp),
        tonalElevation = 4.dp,
    ) {
        FlowRow(
            modifier = Modifier.padding(horizontal = 12.dp, vertical = 6.dp),
            verticalArrangement = Arrangement.Center,
            horizontalArrangement = Arrangement.spacedBy(8.dp),
        ) {
            Text(
                text = stringResource(R.string.innov_study_pose_progress, poseIndex + 1, totalPoses.coerceAtLeast(1), remainingSec),
                style = MaterialTheme.typography.labelLarge,
                modifier = Modifier.semantics { liveRegion = LiveRegionMode.Polite },
            )
            TextButton(
                onClick = onTogglePause,
                modifier = Modifier.minimumInteractiveComponentSize(),
            ) {
                Text(stringResource(if (paused) R.string.innov_study_resume else R.string.innov_study_pause))
            }
            TextButton(
                onClick = onNextPose,
                modifier = Modifier.minimumInteractiveComponentSize(),
            ) {
                Text(stringResource(R.string.innov_study_next))
            }
            TextButton(
                onClick = onStop,
                modifier = Modifier.minimumInteractiveComponentSize(),
            ) {
                Text(stringResource(R.string.innov_study_stop))
            }
        }
    }
}
