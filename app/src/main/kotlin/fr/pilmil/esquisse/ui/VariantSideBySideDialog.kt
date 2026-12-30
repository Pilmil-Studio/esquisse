package fr.pilmil.esquisse.ui

import android.graphics.Bitmap
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.gestures.detectHorizontalDragGestures
import androidx.compose.foundation.gestures.detectTransformGestures
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.safeDrawingPadding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.graphics.drawscope.DrawScope
import androidx.compose.ui.graphics.drawscope.clipRect
import androidx.compose.ui.hapticfeedback.HapticFeedbackType
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.layout.onSizeChanged
import androidx.compose.ui.platform.LocalHapticFeedback
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.heading
import androidx.compose.ui.semantics.selected
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.IntOffset
import androidx.compose.ui.unit.IntSize
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.em
import androidx.compose.ui.unit.sp
import androidx.compose.ui.window.Dialog
import androidx.compose.ui.window.DialogProperties
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.atelier.VariantLayerTransfer
import fr.pilmil.esquisse.engine.LinkableLayer
import fr.pilmil.esquisse.library.FeuilletEntry
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock
import kotlin.math.abs
import kotlin.math.max
import kotlin.math.min
import kotlin.math.roundToInt

/** Modes d'affichage du comparateur de variantes. */
enum class SideBySideMode { SIDE_BY_SIDE, CURTAIN }

/** Calculs purs du comparateur côte à côte / rideau. */
object VariantSideBySideModel {
    const val MAX_PREVIEW_SIDE = 1024
    const val MIN_CURTAIN = 0.05f
    const val MAX_CURTAIN = 0.95f
    const val MIN_ZOOM = 1f
    const val MAX_ZOOM = 6f
    const val CURTAIN_STEP = 0.1f

    fun previewSize(docWidth: Int, docHeight: Int, maxSide: Int = MAX_PREVIEW_SIDE): Pair<Int, Int> {
        if (docWidth <= 0 || docHeight <= 0 || maxSide <= 0) return 0 to 0
        val longest = max(docWidth, docHeight)
        if (longest <= maxSide) return docWidth to docHeight
        val scale = maxSide.toFloat() / longest.toFloat()
        return (docWidth * scale).roundToInt().coerceAtLeast(1) to
            (docHeight * scale).roundToInt().coerceAtLeast(1)
    }

    fun clampCurtain(ratio: Float): Float =
        if (ratio.isFinite()) ratio.coerceIn(MIN_CURTAIN, MAX_CURTAIN) else 0.5f

    fun clampZoom(zoom: Float): Float =
        if (zoom.isFinite()) zoom.coerceIn(MIN_ZOOM, MAX_ZOOM) else MIN_ZOOM

    fun crossedCenter(prev: Float, next: Float): Boolean =
        (prev < 0.5f && next >= 0.5f) || (prev > 0.5f && next <= 0.5f)
}

/**
 * Chargeur d'aperçus de variantes : le feuillet ouvert passe exclusivement par le moteur actif ([renderCurrent])
 * et jamais par un second moteur sans écran ; les feuillets fermés sont sérialisés sous [Mutex].
 */
internal class VariantPreviewLoader<T> {
    private val closedMutex = Mutex()

    suspend fun load(
        entryId: String,
        currentId: String,
        renderCurrent: suspend () -> T?,
        renderClosed: suspend () -> T?,
    ): T? = if (entryId == currentId) {
        renderCurrent()
    } else {
        closedMutex.withLock { renderClosed() }
    }
}

private val COMPARE_SHAPE = RoundedCornerShape(4.dp)

/**
 * Comparaison côte à côte (deux volets synchronisés) ou rideau interactif entre deux variantes d'un feuillet,
 * avec accès direct au transfert annulable d'un calque vers la variante ouverte.
 */
@OptIn(ExperimentalLayoutApi::class)
@Composable
fun VariantSideBySideDialog(
    variants: List<FeuilletEntry>,
    currentId: String,
    onDismiss: () -> Unit,
    onRenderPreview: (suspend (FeuilletEntry) -> Bitmap?)? = null,
    onLoadLayers: (suspend (FeuilletEntry) -> List<LinkableLayer>)? = null,
    onTransferLayer: ((FeuilletEntry, LinkableLayer, String) -> Unit)? = null,
) {
    if (variants.size < 2) return
    val colors = MaterialTheme.colorScheme
    val haptic = LocalHapticFeedback.current
    var mode by rememberSaveable { mutableStateOf(SideBySideMode.SIDE_BY_SIDE) }
    var leftEntry by remember(variants, currentId) {
        mutableStateOf(variants.firstOrNull { it.meta.id == currentId } ?: variants.first())
    }
    var rightEntry by remember(variants, leftEntry) {
        mutableStateOf(variants.firstOrNull { it.meta.id != leftEntry.meta.id } ?: variants.last())
    }
    var leftBitmap by remember { mutableStateOf<Bitmap?>(null) }
    var rightBitmap by remember { mutableStateOf<Bitmap?>(null) }
    var curtainRatio by remember { mutableFloatStateOf(0.5f) }
    var zoom by remember { mutableFloatStateOf(1f) }
    var pan by remember { mutableStateOf(Offset.Zero) }
    var viewportSize by remember { mutableStateOf(IntSize.Zero) }
    var transferTarget by remember { mutableStateOf<FeuilletEntry?>(null) }

    LaunchedEffect(leftEntry.meta.id, onRenderPreview) {
        leftBitmap = onRenderPreview?.invoke(leftEntry)
    }
    LaunchedEffect(rightEntry.meta.id, onRenderPreview) {
        rightBitmap = onRenderPreview?.invoke(rightEntry)
    }
    DisposableEffect(Unit) {
        onDispose {
            leftBitmap = null
            rightBitmap = null
        }
    }

    val transferableSource = VariantLayerTransfer.transferableSources(
        listOf(rightEntry, leftEntry),
        currentSheetId = currentId,
    ).firstOrNull()

    Dialog(onDismissRequest = onDismiss, properties = DialogProperties(usePlatformDefaultWidth = false)) {
        Surface(
            color = colors.surface,
            shape = RoundedCornerShape(0.dp),
            shadowElevation = 0.dp,
            tonalElevation = 0.dp,
            modifier = Modifier.fillMaxSize().safeDrawingPadding(),
        ) {
            Column(modifier = Modifier.fillMaxSize()) {
                FlowRow(
                    horizontalArrangement = Arrangement.spacedBy(6.dp),
                    verticalArrangement = Arrangement.spacedBy(4.dp),
                    modifier = Modifier.fillMaxWidth().padding(horizontal = 12.dp, vertical = 6.dp),
                ) {
                    Text(
                        text = stringResource(R.string.variants_side_by_side),
                        color = colors.onSurface,
                        fontFamily = FontFamily.Serif,
                        fontSize = 18.sp,
                        fontWeight = FontWeight.SemiBold,
                        modifier = Modifier
                            .align(Alignment.CenterVertically)
                            .semantics { heading() }
                            .padding(end = 8.dp),
                    )
                    CompareActionChip(
                        label = stringResource(R.string.variants_mode_split),
                        selected = mode == SideBySideMode.SIDE_BY_SIDE,
                    ) { mode = SideBySideMode.SIDE_BY_SIDE }
                    CompareActionChip(
                        label = stringResource(R.string.variants_mode_curtain),
                        selected = mode == SideBySideMode.CURTAIN,
                    ) { mode = SideBySideMode.CURTAIN }
                    CompareActionChip(stringResource(R.string.variants_zoom_out)) {
                        zoom = VariantSideBySideModel.clampZoom(zoom / 1.25f)
                    }
                    Text(
                        text = "${(zoom * 100f).roundToInt()} %",
                        color = colors.onSurfaceVariant,
                        fontFamily = FontFamily.Monospace,
                        fontSize = 11.sp,
                        modifier = Modifier.align(Alignment.CenterVertically).padding(horizontal = 4.dp),
                    )
                    CompareActionChip(stringResource(R.string.variants_zoom_in)) {
                        zoom = VariantSideBySideModel.clampZoom(zoom * 1.25f)
                    }
                    CompareActionChip(stringResource(R.string.variants_compare_reset)) {
                        zoom = 1f
                        pan = Offset.Zero
                        curtainRatio = 0.5f
                    }
                    if (transferableSource != null && onLoadLayers != null && onTransferLayer != null) {
                        CompareActionChip(stringResource(R.string.variants_transfer_layer)) {
                            transferTarget = transferableSource
                        }
                    }
                    CompareActionChip(stringResource(R.string.action_close), onClick = onDismiss)
                }

                HorizontalDivider(thickness = 1.dp, color = colors.outlineVariant)

                Row(
                    horizontalArrangement = Arrangement.spacedBy(8.dp),
                    modifier = Modifier.fillMaxWidth().padding(horizontal = 12.dp, vertical = 6.dp),
                ) {
                    BranchPickerButton(
                        sideLabel = stringResource(R.string.variants_transfer_pick_left),
                        branchName = branchLabel(leftEntry),
                        onClick = {
                            val idx = variants.indexOfFirst { it.meta.id == leftEntry.meta.id }
                            leftEntry = variants[(idx + 1) % variants.size]
                        },
                        modifier = Modifier.weight(1f),
                    )
                    BranchPickerButton(
                        sideLabel = stringResource(R.string.variants_transfer_pick_right),
                        branchName = branchLabel(rightEntry),
                        onClick = {
                            val idx = variants.indexOfFirst { it.meta.id == rightEntry.meta.id }
                            rightEntry = variants[(idx + 1) % variants.size]
                        },
                        modifier = Modifier.weight(1f),
                    )
                }

                HorizontalDivider(thickness = 1.dp, color = colors.outlineVariant)

                BoxWithConstraints(
                    modifier = Modifier
                        .fillMaxWidth()
                        .weight(1f)
                        .pointerInput(Unit) {
                            detectTransformGestures { _, panDelta, zoomDelta, _ ->
                                zoom = VariantSideBySideModel.clampZoom(zoom * zoomDelta)
                                pan += panDelta
                            }
                        },
                ) {
                    val lBmp = leftBitmap
                    val rBmp = rightBitmap
                    val leftLabel = branchLabel(leftEntry)
                    val rightLabel = branchLabel(rightEntry)
                    if (mode == SideBySideMode.SIDE_BY_SIDE) {
                        if (maxWidth >= 560.dp) {
                            Row(modifier = Modifier.fillMaxSize()) {
                                Canvas(
                                    modifier = Modifier
                                        .weight(1f)
                                        .fillMaxHeight()
                                        .semantics { contentDescription = leftLabel },
                                ) {
                                    if (lBmp != null) drawFittedVariant(lBmp, zoom, pan)
                                }
                                Box(modifier = Modifier.width(1.dp).fillMaxHeight().background(colors.outlineVariant))
                                Canvas(
                                    modifier = Modifier
                                        .weight(1f)
                                        .fillMaxHeight()
                                        .semantics { contentDescription = rightLabel },
                                ) {
                                    if (rBmp != null) drawFittedVariant(rBmp, zoom, pan)
                                }
                            }
                        } else {
                            Column(modifier = Modifier.fillMaxSize()) {
                                Canvas(
                                    modifier = Modifier
                                        .fillMaxWidth()
                                        .weight(1f)
                                        .semantics { contentDescription = leftLabel },
                                ) {
                                    if (lBmp != null) drawFittedVariant(lBmp, zoom, pan)
                                }
                                HorizontalDivider(thickness = 1.dp, color = colors.outlineVariant)
                                Canvas(
                                    modifier = Modifier
                                        .fillMaxWidth()
                                        .weight(1f)
                                        .semantics { contentDescription = rightLabel },
                                ) {
                                    if (rBmp != null) drawFittedVariant(rBmp, zoom, pan)
                                }
                            }
                        }
                    } else {
                        val curtainHitHalfPx = with(LocalDensity.current) { 28.dp.toPx() }
                        val curtainDesc = "${branchLabel(leftEntry)} / ${branchLabel(rightEntry)}"
                        Canvas(
                            modifier = Modifier
                                .fillMaxSize()
                                .semantics { contentDescription = curtainDesc }
                                .onSizeChanged { viewportSize = it }
                                .pointerInput(viewportSize, curtainHitHalfPx) {
                                    var draggingCurtain = false
                                    detectHorizontalDragGestures(
                                        onDragStart = { start ->
                                            val splitX = viewportSize.width * curtainRatio
                                            draggingCurtain = viewportSize.width > 0 &&
                                                abs(start.x - splitX) <= curtainHitHalfPx
                                        },
                                        onDragEnd = { draggingCurtain = false },
                                        onDragCancel = { draggingCurtain = false },
                                        onHorizontalDrag = { change, dragAmount ->
                                            if (draggingCurtain && viewportSize.width > 0) {
                                                change.consume()
                                                val next = VariantSideBySideModel.clampCurtain(
                                                    curtainRatio + dragAmount / viewportSize.width.toFloat(),
                                                )
                                                if (VariantSideBySideModel.crossedCenter(curtainRatio, next)) {
                                                    haptic.performHapticFeedback(HapticFeedbackType.TextHandleMove)
                                                }
                                                curtainRatio = next
                                            }
                                        },
                                    )
                                },
                        ) {
                            val splitX = size.width * curtainRatio
                            if (lBmp != null) {
                                clipRect(left = 0f, top = 0f, right = splitX, bottom = size.height) {
                                    drawFittedVariant(lBmp, zoom, pan)
                                }
                            }
                            if (rBmp != null) {
                                clipRect(left = splitX, top = 0f, right = size.width, bottom = size.height) {
                                    drawFittedVariant(rBmp, zoom, pan)
                                }
                            }
                            drawLine(
                                color = colors.primary,
                                start = Offset(splitX, 0f),
                                end = Offset(splitX, size.height),
                                strokeWidth = 2.dp.toPx(),
                            )
                        }
                    }
                }

                if (mode == SideBySideMode.CURTAIN) {
                    HorizontalDivider(thickness = 1.dp, color = colors.outlineVariant)
                    Row(
                        horizontalArrangement = Arrangement.spacedBy(8.dp, Alignment.CenterHorizontally),
                        verticalAlignment = Alignment.CenterVertically,
                        modifier = Modifier.fillMaxWidth().padding(horizontal = 12.dp, vertical = 6.dp),
                    ) {
                        CompareActionChip(stringResource(R.string.variants_curtain_minus)) {
                            curtainRatio = VariantSideBySideModel.clampCurtain(
                                curtainRatio - VariantSideBySideModel.CURTAIN_STEP,
                            )
                        }
                        CompareActionChip(
                            stringResource(R.string.variants_curtain_center),
                            selected = abs(curtainRatio - 0.5f) < 0.01f,
                        ) {
                            haptic.performHapticFeedback(HapticFeedbackType.TextHandleMove)
                            curtainRatio = 0.5f
                        }
                        CompareActionChip(stringResource(R.string.variants_curtain_plus)) {
                            curtainRatio = VariantSideBySideModel.clampCurtain(
                                curtainRatio + VariantSideBySideModel.CURTAIN_STEP,
                            )
                        }
                    }
                }
            }
        }
    }

    val src = transferTarget
    if (src != null && onLoadLayers != null && onTransferLayer != null) {
        val label = branchLabel(src)
        VariantTransferLayerDialog(
            source = src,
            branchName = label,
            onLoadLayers = onLoadLayers,
            onPick = { layer ->
                transferTarget = null
                onTransferLayer(src, layer, label)
            },
            onDismiss = { transferTarget = null },
        )
    }
}

@Composable
internal fun VariantTransferLayerDialog(
    source: FeuilletEntry,
    branchName: String,
    onLoadLayers: suspend (FeuilletEntry) -> List<LinkableLayer>,
    onPick: (LinkableLayer) -> Unit,
    onDismiss: () -> Unit,
) {
    val colors = MaterialTheme.colorScheme
    var loading by remember(source.meta.id) { mutableStateOf(true) }
    var layers by remember(source.meta.id) { mutableStateOf<List<LinkableLayer>>(emptyList()) }
    LaunchedEffect(source.meta.id) {
        layers = onLoadLayers(source)
        loading = false
    }
    AlertDialog(
        onDismissRequest = onDismiss,
        shape = COMPARE_SHAPE,
        tonalElevation = 0.dp,
        containerColor = colors.surface,
        title = {
            Text(
                stringResource(R.string.variants_transfer_title),
                color = colors.onSurface,
                fontFamily = FontFamily.Serif,
                fontWeight = FontWeight.SemiBold,
            )
        },
        text = {
            Column(
                modifier = Modifier.fillMaxWidth().heightIn(max = 360.dp).verticalScroll(rememberScrollState()),
            ) {
                Text(
                    branchName.uppercase(),
                    color = colors.onSurfaceVariant,
                    fontFamily = FontFamily.Monospace,
                    fontSize = 11.sp,
                    letterSpacing = 0.08.em,
                    modifier = Modifier.padding(bottom = 8.dp),
                )
                HorizontalDivider(thickness = 1.dp, color = colors.outlineVariant)
                if (!loading && layers.isEmpty()) {
                    Text(
                        stringResource(R.string.variants_transfer_empty),
                        color = colors.onSurfaceVariant,
                        fontSize = 13.sp,
                        modifier = Modifier.padding(vertical = 12.dp),
                    )
                } else {
                    layers.asReversed().forEach { layer ->
                        Row(
                            verticalAlignment = Alignment.CenterVertically,
                            horizontalArrangement = Arrangement.spacedBy(8.dp),
                            modifier = Modifier
                                .fillMaxWidth()
                                .heightIn(min = 48.dp)
                                .clickable(role = Role.Button) { onPick(layer) }
                                .padding(horizontal = 4.dp, vertical = 8.dp),
                        ) {
                            Text(
                                "#${layer.rank}",
                                color = colors.primary,
                                fontFamily = FontFamily.Monospace,
                                fontSize = 12.sp,
                            )
                            Text(
                                layer.name.ifBlank { "#${layer.rank}" },
                                color = colors.onSurface,
                                fontSize = 14.sp,
                                modifier = Modifier.weight(1f),
                                maxLines = 1,
                                overflow = TextOverflow.Ellipsis,
                            )
                        }
                        HorizontalDivider(thickness = 1.dp, color = colors.outlineVariant)
                    }
                }
            }
        },
        confirmButton = {
            TextButton(onClick = onDismiss, shape = COMPARE_SHAPE, modifier = Modifier.heightIn(min = 48.dp)) {
                Text(stringResource(R.string.action_cancel), color = colors.onSurface)
            }
        },
    )
}

@Composable
private fun CompareActionChip(
    label: String,
    selected: Boolean? = null,
    onClick: () -> Unit,
) {
    val isSelected = selected == true
    val colors = MaterialTheme.colorScheme
    Surface(
        color = if (isSelected) colors.primaryContainer else colors.surfaceVariant,
        shape = COMPARE_SHAPE,
        shadowElevation = 0.dp,
        tonalElevation = 0.dp,
        modifier = Modifier
            .heightIn(min = 48.dp)
            .border(
                width = 1.dp,
                color = if (isSelected) colors.primary else colors.outlineVariant,
                shape = COMPARE_SHAPE,
            )
            .then(if (selected != null) Modifier.semantics { this.selected = isSelected } else Modifier)
            .clickable(role = Role.Button, onClick = onClick),
    ) {
        Box(contentAlignment = Alignment.Center, modifier = Modifier.padding(horizontal = 10.dp)) {
            Text(
                text = label,
                color = if (isSelected) colors.onPrimaryContainer else colors.onSurface,
                fontSize = 12.sp,
                fontWeight = if (isSelected) FontWeight.SemiBold else FontWeight.Normal,
                maxLines = 1,
            )
        }
    }
}

@Composable
private fun BranchPickerButton(
    sideLabel: String,
    branchName: String,
    onClick: () -> Unit,
    modifier: Modifier = Modifier,
) {
    val colors = MaterialTheme.colorScheme
    Column(
        modifier = modifier
            .heightIn(min = 48.dp)
            .border(1.dp, colors.outlineVariant, COMPARE_SHAPE)
            .clickable(role = Role.Button, onClick = onClick)
            .padding(horizontal = 10.dp, vertical = 6.dp),
    ) {
        Text(
            sideLabel.uppercase(),
            color = colors.onSurfaceVariant,
            fontFamily = FontFamily.Monospace,
            fontSize = 11.sp,
            letterSpacing = 0.08.em,
        )
        Text(
            branchName,
            color = colors.onSurface,
            fontSize = 13.sp,
            maxLines = 1,
            overflow = TextOverflow.Ellipsis,
        )
    }
}

private fun DrawScope.drawFittedVariant(bmp: Bitmap, zoom: Float, pan: Offset) {
    val baseScale = min(size.width / bmp.width.toFloat(), size.height / bmp.height.toFloat())
    val drawW = (bmp.width * baseScale * zoom).roundToInt().coerceAtLeast(1)
    val drawH = (bmp.height * baseScale * zoom).roundToInt().coerceAtLeast(1)
    val dstX = ((size.width - drawW) * 0.5f + pan.x).roundToInt()
    val dstY = ((size.height - drawH) * 0.5f + pan.y).roundToInt()
    drawImage(
        image = bmp.asImageBitmap(),
        dstOffset = IntOffset(dstX, dstY),
        dstSize = IntSize(drawW, drawH),
    )
}
