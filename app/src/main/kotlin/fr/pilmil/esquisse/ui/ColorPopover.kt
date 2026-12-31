package fr.pilmil.esquisse.ui

import androidx.compose.foundation.layout.IntrinsicSize
import java.util.Locale
import androidx.compose.ui.semantics.selected
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.ExperimentalFoundationApi
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.combinedClickable
import androidx.compose.foundation.gestures.detectDragGestures
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.Add
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.material3.minimumInteractiveComponentSize
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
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
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.ClipOp
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.graphics.drawscope.clipPath
import androidx.compose.ui.graphics.luminance
import androidx.compose.ui.hapticfeedback.HapticFeedbackType
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.platform.LocalHapticFeedback
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.CustomAccessibilityAction
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.clearAndSetSemantics
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.customActions
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.semantics.stateDescription
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.em
import androidx.compose.ui.unit.sp
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.color.BuiltInPalettes
import fr.pilmil.esquisse.color.ColorMath
import fr.pilmil.esquisse.color.GamutMask
import fr.pilmil.esquisse.color.GamutMaskSpec
import fr.pilmil.esquisse.color.HarmonyMode
import fr.pilmil.esquisse.color.UserPalette
import kotlin.math.atan2
import kotlin.math.hypot
import kotlin.math.min

/**
 * Actions de gestion des palettes personnelles exposées par [ColorPopover].
 */
data class UserPaletteActions(
    val onCreate: () -> Unit,
    val onRename: (id: String, name: String) -> Unit,
    val onDelete: (id: String) -> Unit,
    val onAddColor: (id: String, argb: Int) -> Unit,
    val onRemoveColor: (id: String, index: Int) -> Unit,
    val onMoveColor: (id: String, from: Int, to: Int) -> Unit,
    val onFromDrawing: () -> Unit,
    val onImportGpl: () -> Unit,
    val onExportGpl: (id: String) -> Unit,
    val onUndoDelete: () -> Unit = {},
    val onArrange: (id: String, mode: fr.pilmil.esquisse.color.PaletteArrange) -> Unit = { _, _ -> },
    val onDuplicate: (id: String) -> Unit = {},
    val onPickSwatch: (paletteId: String, swatchId: String, argb: Int) -> Unit = { _, _, _ -> },
    val onReplaceSwatch: (paletteId: String, swatchId: String, argb: Int) -> Unit = { _, _, _ -> },
)

/**
 * Popover Couleur complet :
 * - anneau de teinte + carré TSL/TSV ;
 * - masques de gamme chromatique (complémentaire, triade, tétrade) superposés à l'anneau ;
 * - aperçu ancien / nouveau ;
 * - historique des 8 dernières couleurs ;
 * - 4 palettes prêtes à l'emploi ;
 * - palettes personnelles (si [paletteActions] est fourni).
 */
@OptIn(ExperimentalLayoutApi::class)
@Composable
fun ColorPopover(
    currentColorArgb: Int,
    previousColorArgb: Int,
    recentColors: List<Int>,
    onColorPreview: (Int) -> Unit,
    onColorCommitted: (Int) -> Unit,
    modifier: Modifier = Modifier,
    userPalettes: List<UserPalette> = emptyList(),
    paletteActions: UserPaletteActions? = null,
    hasDeletedPaletteToUndo: Boolean = false,
    initialGamutMask: GamutMaskSpec = GamutMaskSpec(),
) {
    var hsv by remember(currentColorArgb) { mutableStateOf(ColorMath.argbToHsv(currentColorArgb)) }
    var compare by remember { mutableStateOf(ColorCompare(previousColorArgb, currentColorArgb)) }
    var lastInternalColor by remember { mutableIntStateOf(currentColorArgb) }
    LaunchedEffect(currentColorArgb) {
        if (currentColorArgb != lastInternalColor) {
            lastInternalColor = currentColorArgb
            compare = compare.onExternal(currentColorArgb)
        }
    }
    val preview: (Int) -> Unit = { argb ->
        lastInternalColor = argb
        compare = compare.onPreview(argb)
        onColorPreview(argb)
    }
    val commit: (Int) -> Unit = { argb ->
        lastInternalColor = argb
        compare = compare.onCommit(argb)
        onColorCommitted(argb)
    }
    val shownRecents = remember(recentColors) { RecentSwatches.display(recentColors) }
    var harmonyMode by remember { mutableStateOf(HarmonyMode.NONE) }
    var activePaletteIdx by remember { mutableIntStateOf(0) }
    var gamutMask by remember { mutableStateOf(initialGamutMask) }
    var mixerWells by remember {
        mutableStateOf(
            listOf(
                0xFF1B4F9C.toInt(),
                0xFFF2D024.toInt(),
                0xFFB52B27.toInt(),
                0xFF6E472B.toInt(),
            ),
        )
    }
    var mixerLeftIdx by remember { mutableIntStateOf(0) }
    var mixerRightIdx by remember { mutableIntStateOf(1) }
    var mixerRatio by remember { mutableStateOf(0.5f) }
    val clampIfLocked: (Float, Float) -> Pair<Float, Float> = { h, s ->
        if (gamutMask.isActive && gamutMask.locked) GamutMask.clampToGamut(gamutMask, h, s) else h to s
    }

    val hueWheelColors = remember {
        listOf(
            Color(0xFFFF0000),
            Color(0xFFFFFF00),
            Color(0xFF00FF00),
            Color(0xFF00FFFF),
            Color(0xFF0000FF),
            Color(0xFFFF00FF),
            Color(0xFFFF0000),
        )
    }

    val paletteNames = listOf(
        stringResource(R.string.palette_ink),
        stringResource(R.string.palette_pastel),
        stringResource(R.string.palette_botanical),
        stringResource(R.string.palette_vivid),
    )

    val colors = MaterialTheme.colorScheme
    val haptic = LocalHapticFeedback.current
    val panelShape = RoundedCornerShape(4.dp)

    Surface(
        color = colors.surface,
        shape = panelShape,
        shadowElevation = 0.dp,
        tonalElevation = 0.dp,
        modifier = modifier
            .studioPanel(340.dp, panelShape)
            .studioPanelHeight(640.dp),
    ) {
        Column(
            verticalArrangement = Arrangement.spacedBy(10.dp),
            modifier = Modifier.verticalScroll(rememberScrollState()).padding(14.dp),
        ) {
            CompareSwatches(compare.previous, currentColorArgb) {
                haptic.performHapticFeedback(HapticFeedbackType.TextHandleMove)
                val target = compare.previous
                hsv = ColorMath.argbToHsv(target)
                commit(target)
            }

            // Bande rapide : mémoire des 8 dernières nuances avec compteur en monospace.
            if (shownRecents.isNotEmpty()) {
                val recentLabel = stringResource(R.string.recent_colors)
                HorizontalDivider(thickness = 1.dp, color = colors.outlineVariant)
                Row(
                    horizontalArrangement = Arrangement.SpaceBetween,
                    verticalAlignment = Alignment.CenterVertically,
                    modifier = Modifier.fillMaxWidth(),
                ) {
                    Text(
                        stringResource(R.string.color_recent_header),
                        color = colors.onSurfaceVariant,
                        fontFamily = FontFamily.Monospace,
                        fontSize = 11.sp,
                        letterSpacing = 0.08.em,
                        fontWeight = FontWeight.SemiBold,
                    )
                    Text(
                        stringResource(R.string.color_recent_count_fmt, shownRecents.size, RecentSwatches.MAX),
                        color = colors.onSurfaceVariant,
                        fontFamily = FontFamily.Monospace,
                        fontSize = 11.sp,
                    )
                }
                Row(
                    modifier = Modifier
                        .fillMaxWidth()
                        .horizontalScroll(rememberScrollState())
                        .semantics { contentDescription = recentLabel },
                ) {
                    shownRecents.forEach { argb ->
                        SwatchButton(argb, argb == currentColorArgb, square = true) {
                            haptic.performHapticFeedback(HapticFeedbackType.TextHandleMove)
                            hsv = ColorMath.argbToHsv(argb)
                            commit(argb)
                        }
                    }
                }
                HorizontalDivider(thickness = 1.dp, color = colors.outlineVariant)
            }

            FlowRow(horizontalArrangement = Arrangement.spacedBy(6.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
                listOf(
                    HarmonyMode.NONE to R.string.harmony_none,
                    HarmonyMode.COMPLEMENTARY to R.string.harmony_comp,
                    HarmonyMode.TRIAD to R.string.harmony_triad,
                    HarmonyMode.TETRAD to R.string.harmony_tetrad,
                ).forEach { (mode, label) ->
                    AtelierChoiceChip(stringResource(label), harmonyMode == mode) { harmonyMode = mode }
                }
            }

            // Roue de teinte + carré Saturation/Luminosité + masque de gamme
            Box(
                contentAlignment = Alignment.Center,
                modifier = Modifier
                    .fillMaxWidth()
                    .height(220.dp),
            ) {
                var dragTarget by remember { mutableStateOf<DragTarget?>(null) }
                val wheelLabel = stringResource(R.string.color_wheel)
                val hexText = stringResource(R.string.color_hex, colorHex(currentColorArgb))
                val adjustments = listOf(
                    ColorStep(R.string.color_hue_plus, hue = 15f),
                    ColorStep(R.string.color_hue_minus, hue = -15f),
                    ColorStep(R.string.color_saturation_plus, saturation = 0.1f),
                    ColorStep(R.string.color_saturation_minus, saturation = -0.1f),
                    ColorStep(R.string.color_lightness_plus, value = 0.1f),
                    ColorStep(R.string.color_lightness_minus, value = -0.1f),
                ).map { step ->
                    CustomAccessibilityAction(stringResource(step.label)) {
                        val next = step.applyTo(hsv.h, hsv.s, hsv.v)
                        val (clampedH, clampedS) = clampIfLocked(next.first, next.second)
                        hsv = hsv.copy(h = clampedH, s = clampedS, v = next.third)
                        commit(ColorMath.hsvToArgb(clampedH, clampedS, next.third))
                        true
                    }
                }
                val maskAccentColor = MaterialTheme.colorScheme.primary
                Canvas(
                    modifier = Modifier
                        .size(220.dp)
                        .semantics {
                            contentDescription = wheelLabel
                            stateDescription = hexText
                            customActions = adjustments
                        }
                        .pointerInput(gamutMask) {
                            detectTapGestures { offset ->
                                val w = size.width.toFloat()
                                val h = size.height.toFloat()
                                val cx = w * 0.5f
                                val cy = h * 0.5f
                                val outerR = min(w, h) * 0.48f
                                val ringWidth = outerR * 0.19f
                                val innerR = outerR - ringWidth
                                val sqHalf = innerR * 0.64f
                                val dist = hypot(offset.x - cx, offset.y - cy)

                                if (dist >= innerR - 6f && dist <= outerR + 8f) {
                                    val angle = Math.toDegrees(atan2((offset.y - cy).toDouble(), (offset.x - cx).toDouble())).toFloat()
                                    val (clampedH, clampedS) = clampIfLocked(ColorMath.normalizeHue(angle), hsv.s)
                                    hsv = hsv.copy(h = clampedH, s = clampedS)
                                    commit(ColorMath.hsvToArgb(clampedH, clampedS, hsv.v))
                                } else if (offset.x in (cx - sqHalf)..(cx + sqHalf) &&
                                    offset.y in (cy - sqHalf)..(cy + sqHalf)
                                ) {
                                    val s = ((offset.x - (cx - sqHalf)) / (2f * sqHalf)).coerceIn(0f, 1f)
                                    val v = (1f - (offset.y - (cy - sqHalf)) / (2f * sqHalf)).coerceIn(0f, 1f)
                                    val (clampedH, clampedS) = clampIfLocked(hsv.h, s)
                                    hsv = hsv.copy(h = clampedH, s = clampedS, v = v)
                                    commit(ColorMath.hsvToArgb(clampedH, clampedS, v))
                                }
                            }
                        }
                        .pointerInput(gamutMask) {
                            detectDragGestures(
                                onDragStart = { offset ->
                                    val w = size.width.toFloat()
                                    val h = size.height.toFloat()
                                    val cx = w * 0.5f
                                    val cy = h * 0.5f
                                    val outerR = min(w, h) * 0.48f
                                    val innerR = outerR * 0.81f
                                    val dist = hypot(offset.x - cx, offset.y - cy)
                                    dragTarget = if (dist >= innerR - 4f) DragTarget.RING else DragTarget.SQUARE
                                },
                                onDragEnd = {
                                    commit(ColorMath.hsvToArgb(hsv.h, hsv.s, hsv.v))
                                    dragTarget = null
                                },
                                onDragCancel = { dragTarget = null },
                                onDrag = { change, _ ->
                                    change.consume()
                                    val w = size.width.toFloat()
                                    val h = size.height.toFloat()
                                    val cx = w * 0.5f
                                    val cy = h * 0.5f
                                    val outerR = min(w, h) * 0.48f
                                    val innerR = outerR * 0.81f
                                    val sqHalf = innerR * 0.64f
                                    when (dragTarget) {
                                        DragTarget.RING -> {
                                            val angle = Math.toDegrees(
                                                atan2((change.position.y - cy).toDouble(), (change.position.x - cx).toDouble()),
                                            ).toFloat()
                                            val (clampedH, clampedS) = clampIfLocked(ColorMath.normalizeHue(angle), hsv.s)
                                            hsv = hsv.copy(h = clampedH, s = clampedS)
                                            preview(ColorMath.hsvToArgb(clampedH, clampedS, hsv.v))
                                        }
                                        DragTarget.SQUARE -> {
                                            val s = ((change.position.x - (cx - sqHalf)) / (2f * sqHalf)).coerceIn(0f, 1f)
                                            val v = (1f - (change.position.y - (cy - sqHalf)) / (2f * sqHalf)).coerceIn(0f, 1f)
                                            val (clampedH, clampedS) = clampIfLocked(hsv.h, s)
                                            hsv = hsv.copy(h = clampedH, s = clampedS, v = v)
                                            preview(ColorMath.hsvToArgb(clampedH, clampedS, v))
                                        }
                                        null -> Unit
                                    }
                                },
                            )
                        },
                ) {
                    val cx = size.width * 0.5f
                    val cy = size.height * 0.5f
                    val outerR = min(size.width, size.height) * 0.48f
                    val ringWidth = outerR * 0.19f
                    val midR = outerR - ringWidth * 0.5f
                    val innerR = outerR - ringWidth
                    val sqHalf = innerR * 0.64f

                    // Anneau de teinte
                    drawCircle(
                        brush = Brush.sweepGradient(hueWheelColors, center = Offset(cx, cy)),
                        radius = midR,
                        center = Offset(cx, cy),
                        style = Stroke(width = ringWidth),
                    )

                    // Carré Saturation / Valeur
                    val sqTopLeft = Offset(cx - sqHalf, cy - sqHalf)
                    val sqSize = Size(sqHalf * 2f, sqHalf * 2f)
                    val pureHueColor = Color(ColorMath.hsvToArgb(hsv.h, 1f, 1f))
                    drawRect(
                        brush = Brush.horizontalGradient(
                            colors = listOf(Color.White, pureHueColor),
                            startX = sqTopLeft.x,
                            endX = sqTopLeft.x + sqSize.width,
                        ),
                        topLeft = sqTopLeft,
                        size = sqSize,
                    )
                    drawRect(
                        brush = Brush.verticalGradient(
                            colors = listOf(Color.Transparent, Color.Black),
                            startY = sqTopLeft.y,
                            endY = sqTopLeft.y + sqSize.height,
                        ),
                        topLeft = sqTopLeft,
                        size = sqSize,
                    )

                    // Masque de gamme chromatique (polygone verrouillable / Krita & James Gurney)
                    if (gamutMask.isActive) {
                        val gamutPts = GamutMask.polygonPoints(gamutMask)
                            .map { GamutMask.toCanvas(it, cx, cy, midR) }
                        if (gamutPts.size >= 3) {
                            val maskPath = Path().apply {
                                moveTo(gamutPts[0].x, gamutPts[0].y)
                                for (i in 1 until gamutPts.size) lineTo(gamutPts[i].x, gamutPts[i].y)
                                close()
                            }
                            clipPath(maskPath, clipOp = ClipOp.Difference) {
                                drawCircle(
                                    color = Color(0x99111110),
                                    radius = outerR,
                                    center = Offset(cx, cy),
                                )
                            }
                            drawPath(
                                path = maskPath,
                                color = maskAccentColor,
                                style = Stroke(width = 2.dp.toPx()),
                            )
                        }
                    }

                    // Masque de gamme chromatique superposé sur l'anneau
                    val pts = ColorMath.harmonyPoints(cx, cy, midR, hsv.h, harmonyMode)
                    if (pts.size >= 2) {
                        for (i in pts.indices) {
                            val a = pts[i]
                            val b = pts[(i + 1) % pts.size]
                            drawLine(
                                color = Color(0xCCFFFFFF),
                                start = Offset(a.x, a.y),
                                end = Offset(b.x, b.y),
                                strokeWidth = 1.6.dp.toPx(),
                            )
                        }
                    }
                    pts.forEachIndexed { idx, pt ->
                        val markerR = if (idx == 0) 7.dp.toPx() else 5.5.dp.toPx()
                        drawCircle(
                            color = Color(ColorMath.hsvToArgb(pt.hueDeg, 1f, 1f)),
                            radius = markerR,
                            center = Offset(pt.x, pt.y),
                        )
                        drawCircle(
                            color = if (idx == 0) Color.White else Color(0xFF1E1E20),
                            radius = markerR,
                            center = Offset(pt.x, pt.y),
                            style = Stroke(width = 2.dp.toPx()),
                        )
                    }

                    // Curseur dans le carré
                    val dotX = sqTopLeft.x + hsv.s * sqSize.width
                    val dotY = sqTopLeft.y + (1f - hsv.v) * sqSize.height
                    drawCircle(
                        color = Color.White,
                        radius = 7.dp.toPx(),
                        center = Offset(dotX, dotY),
                        style = Stroke(width = 2.2.dp.toPx()),
                    )
                    drawCircle(
                        color = Color(0xFF1E1E20),
                        radius = 5.dp.toPx(),
                        center = Offset(dotX, dotY),
                        style = Stroke(width = 1.2.dp.toPx()),
                    )
                }
            }

            // Couleurs harmoniques cliquables si un masque est actif
            if (harmonyMode != HarmonyMode.NONE) {
                val harmonicColors = ColorMath.harmonyAngles(hsv.h, harmonyMode).map { angle ->
                    ColorMath.hsvToArgb(angle, hsv.s.coerceAtLeast(0.35f), hsv.v.coerceAtLeast(0.35f))
                }
                Row(
                    horizontalArrangement = Arrangement.spacedBy(8.dp),
                    verticalAlignment = Alignment.CenterVertically,
                    modifier = Modifier.fillMaxWidth(),
                ) {
                    Text(
                        text = stringResource(R.string.harmony_swatches),
                        color = EsquisseColors.StudioMutedLight,
                        fontSize = 12.sp,
                    )
                    harmonicColors.forEach { argb ->
                        SwatchButton(argb, argb == currentColorArgb) {
                            hsv = ColorMath.argbToHsv(argb)
                            commit(argb)
                        }
                    }
                }
            }

            GamutMaskSection(
                spec = gamutMask,
                onSpecChange = { next ->
                    gamutMask = next
                    if (next.isActive && next.locked) {
                        val (ch, cs) = GamutMask.clampToGamut(next, hsv.h, hsv.s)
                        hsv = hsv.copy(h = ch, s = cs)
                        commit(ColorMath.hsvToArgb(ch, cs, hsv.v))
                    }
                },
            )

            SpectralMixerSection(
                activeColorArgb = currentColorArgb,
                wells = mixerWells,
                leftWellIdx = mixerLeftIdx,
                rightWellIdx = mixerRightIdx,
                ratio = mixerRatio,
                onSelectWell = { idx, loadActive ->
                    if (loadActive) {
                        mixerWells = mixerWells.toMutableList().also { it[mixerLeftIdx] = currentColorArgb }
                    } else if (idx != mixerLeftIdx && idx != mixerRightIdx) {
                        mixerRightIdx = mixerLeftIdx
                        mixerLeftIdx = idx
                    } else {
                        val tmp = mixerLeftIdx
                        mixerLeftIdx = mixerRightIdx
                        mixerRightIdx = tmp
                    }
                },
                onRatioChange = { mixerRatio = it },
                onPickMixed = { argb ->
                    hsv = ColorMath.argbToHsv(argb)
                    commit(argb)
                },
            )

            // 4 palettes prêtes à l'emploi
            FlowRow(horizontalArrangement = Arrangement.spacedBy(6.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
                BuiltInPalettes.ALL.forEachIndexed { idx, _ ->
                    AtelierChoiceChip(paletteNames[idx], idx == activePaletteIdx) { activePaletteIdx = idx }
                }
            }
            FlowRow(modifier = Modifier.fillMaxWidth()) {
                BuiltInPalettes.ALL[activePaletteIdx].colors.forEach { argb ->
                    SwatchButton(argb, argb == currentColorArgb, square = true) {
                        hsv = ColorMath.argbToHsv(argb)
                        commit(argb)
                    }
                }
            }

            if (paletteActions != null) {
                UserPalettesSection(
                    userPalettes = userPalettes,
                    currentColorArgb = currentColorArgb,
                    paletteActions = paletteActions,
                    hasDeletedPaletteToUndo = hasDeletedPaletteToUndo,
                    onSelectColor = { argb ->
                        hsv = ColorMath.argbToHsv(argb)
                        commit(argb)
                    },
                    modifier = Modifier.fillMaxWidth(),
                )
            }
        }
    }
}

@OptIn(ExperimentalFoundationApi::class, ExperimentalLayoutApi::class)
@Composable
private fun UserPalettesSection(
    userPalettes: List<UserPalette>,
    currentColorArgb: Int,
    paletteActions: UserPaletteActions,
    hasDeletedPaletteToUndo: Boolean,
    onSelectColor: (Int) -> Unit,
    modifier: Modifier = Modifier,
) {
    var selectedPaletteId by remember { mutableStateOf(userPalettes.firstOrNull()?.id) }
    var knownPaletteIds by remember { mutableStateOf(userPalettes.map { it.id }.toSet()) }
    var menuPaletteId by remember { mutableStateOf<String?>(null) }
    var menuColorIndex by remember { mutableStateOf<Int?>(null) }
    var renamingPalette by remember { mutableStateOf<UserPalette?>(null) }
    var editingColors by remember { mutableStateOf(false) }

    LaunchedEffect(userPalettes) {
        val currentIds = userPalettes.map { it.id }.toSet()
        if (knownPaletteIds.isNotEmpty()) {
            val added = userPalettes.lastOrNull { it.id !in knownPaletteIds }
            if (added != null) {
                selectedPaletteId = added.id
            }
        }
        if (selectedPaletteId == null || selectedPaletteId !in currentIds) {
            selectedPaletteId = userPalettes.firstOrNull()?.id
        }
        knownPaletteIds = currentIds
    }

    val selectedPalette = userPalettes.find { it.id == selectedPaletteId } ?: userPalettes.firstOrNull()

    val colors = MaterialTheme.colorScheme
    Column(
        verticalArrangement = Arrangement.spacedBy(8.dp),
        modifier = modifier,
    ) {
        SectionTitle(stringResource(R.string.my_palettes))

        Row(
            horizontalArrangement = Arrangement.spacedBy(6.dp),
            modifier = Modifier
                .fillMaxWidth()
                .horizontalScroll(rememberScrollState()),
        ) {
            userPalettes.forEach { palette ->
                val selected = palette.id == selectedPalette?.id
                Box {
                    Box(
                        contentAlignment = Alignment.Center,
                        modifier = Modifier
                            .heightIn(min = 48.dp)
                            .clip(RoundedCornerShape(4.dp))
                            .background(
                                if (selected) colors.primaryContainer else colors.surfaceVariant,
                            )
                            .border(
                                width = if (selected) 1.dp else 0.dp,
                                color = if (selected) colors.primary else Color.Transparent,
                                shape = RoundedCornerShape(4.dp),
                            )
                            .semantics { this.selected = selected }
                            .combinedClickable(
                                role = Role.Button,
                                onClick = { selectedPaletteId = palette.id },
                                onLongClick = { menuPaletteId = palette.id },
                            )
                            .padding(horizontal = 10.dp),
                    ) {
                        Text(
                            text = palette.name,
                            color = if (selected) colors.onPrimaryContainer else colors.onSurfaceVariant,
                            fontSize = 12.sp,
                            fontWeight = if (selected) FontWeight.SemiBold else FontWeight.Normal,
                            maxLines = 1,
                        )
                    }
                    DropdownMenu(
                        expanded = menuPaletteId == palette.id,
                        onDismissRequest = { menuPaletteId = null },
                    ) {
                        DropdownMenuItem(
                            text = { Text(stringResource(R.string.palette_rename)) },
                            onClick = {
                                menuPaletteId = null
                                renamingPalette = palette
                            },
                        )
                        listOf(
                            fr.pilmil.esquisse.color.PaletteArrange.BY_HUE to R.string.palette_sort_hue,
                            fr.pilmil.esquisse.color.PaletteArrange.BY_LIGHTNESS to R.string.palette_sort_lightness,
                            fr.pilmil.esquisse.color.PaletteArrange.REMOVE_DUPLICATES to R.string.palette_dedupe,
                            fr.pilmil.esquisse.color.PaletteArrange.REVERSE to R.string.palette_reverse,
                        ).forEach { (mode, res) ->
                            DropdownMenuItem(
                                text = { Text(stringResource(res)) },
                                onClick = {
                                    menuPaletteId = null
                                    paletteActions.onArrange(palette.id, mode)
                                },
                            )
                        }
                        DropdownMenuItem(
                            text = { Text(stringResource(R.string.palette_duplicate)) },
                            onClick = {
                                menuPaletteId = null
                                paletteActions.onDuplicate(palette.id)
                            },
                        )
                        DropdownMenuItem(
                            text = { Text(stringResource(R.string.palette_export)) },
                            onClick = {
                                menuPaletteId = null
                                paletteActions.onExportGpl(palette.id)
                            },
                        )
                        DropdownMenuItem(
                            text = { Text(stringResource(R.string.palette_delete)) },
                            onClick = {
                                menuPaletteId = null
                                paletteActions.onDelete(palette.id)
                            },
                        )
                    }
                }
            }

            PaletteActionChip(
                label = stringResource(R.string.palette_new),
                onClick = paletteActions.onCreate,
            )
            PaletteActionChip(
                label = stringResource(R.string.palette_from_drawing),
                onClick = paletteActions.onFromDrawing,
            )
            PaletteActionChip(
                label = stringResource(R.string.palette_import),
                onClick = paletteActions.onImportGpl,
            )
        }

        if (hasDeletedPaletteToUndo) {
            Row(
                horizontalArrangement = Arrangement.spacedBy(6.dp),
                verticalAlignment = Alignment.CenterVertically,
                modifier = Modifier.fillMaxWidth(),
            ) {
                Text(
                    text = stringResource(R.string.palette_deleted),
                    color = EsquisseColors.StudioMutedLight,
                    fontSize = 12.sp,
                )
                Text(
                    text = "·",
                    color = EsquisseColors.StudioMutedLight,
                    fontSize = 12.sp,
                )
                Text(
                    text = stringResource(R.string.action_undo),
                    color = EsquisseColors.StudioAccent,
                    fontSize = 12.sp,
                    fontWeight = FontWeight.SemiBold,
                    modifier = Modifier
                        .minimumInteractiveComponentSize()
                        .clickable(role = Role.Button) { paletteActions.onUndoDelete() },
                )
            }
        }

        if (selectedPalette != null) {
            // Équivalents à l'appui simple des appuis longs sur une palette ou sur une couleur.
            FlowRow(horizontalArrangement = Arrangement.spacedBy(6.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
                PaletteActionChip(
                    label = stringResource(R.string.palette_options, selectedPalette.name),
                    onClick = { menuPaletteId = selectedPalette.id },
                )
                if (selectedPalette.colors.isNotEmpty()) {
                    AtelierChoiceChip(stringResource(R.string.palette_edit_colors), editingColors) { editingColors = !editingColors }
                }
            }
            if (selectedPalette.colors.isEmpty()) {
                Text(
                    text = stringResource(R.string.palette_empty_hint),
                    color = EsquisseColors.StudioMutedLight,
                    fontSize = 12.sp,
                )
            }

            FlowRow(
                horizontalArrangement = Arrangement.spacedBy(8.dp),
                verticalArrangement = Arrangement.spacedBy(8.dp),
                modifier = Modifier.fillMaxWidth(),
            ) {
                selectedPalette.colors.forEachIndexed { index, argb ->
                    val selected = argb == currentColorArgb
                    val colorLabel = stringResource(R.string.color_hex, colorHex(argb))
                    Box {
                        Box(
                            modifier = Modifier
                                .size(48.dp)
                                .clip(RoundedCornerShape(4.dp))
                                .background(Color(argb))
                                .semantics {
                                    contentDescription = colorLabel
                                    this.selected = selected
                                }
                                .border(
                                    width = if (selected) 2.dp else 1.dp,
                                    color = if (selected) {
                                        colors.primary
                                    } else {
                                        colors.outline
                                    },
                                    shape = RoundedCornerShape(4.dp),
                                )
                                .combinedClickable(
                                    role = Role.Button,
                                    onClick = {
                                        if (editingColors) {
                                            menuColorIndex = index
                                        } else {
                                            onSelectColor(argb)
                                            paletteActions.onPickSwatch(selectedPalette.id, selectedPalette.swatchIds[index], argb)
                                        }
                                    },
                                    onLongClick = { menuColorIndex = index },
                                ),
                        )
                        DropdownMenu(
                            expanded = menuColorIndex == index,
                            onDismissRequest = { menuColorIndex = null },
                        ) {
                            DropdownMenuItem(
                                text = { Text(stringResource(R.string.palette_replace_swatch)) },
                                enabled = currentColorArgb !in selectedPalette.colors,
                                onClick = {
                                    menuColorIndex = null
                                    paletteActions.onReplaceSwatch(
                                        selectedPalette.id, selectedPalette.swatchIds[index], currentColorArgb,
                                    )
                                },
                            )
                            DropdownMenuItem(
                                text = { Text(stringResource(R.string.palette_remove_color)) },
                                onClick = {
                                    menuColorIndex = null
                                    paletteActions.onRemoveColor(selectedPalette.id, index)
                                },
                            )
                            if (index > 0) {
                                DropdownMenuItem(
                                    text = { Text(stringResource(R.string.palette_move_left)) },
                                    onClick = {
                                        menuColorIndex = null
                                        paletteActions.onMoveColor(selectedPalette.id, index, index - 1)
                                    },
                                )
                            }
                            if (index < selectedPalette.colors.lastIndex) {
                                DropdownMenuItem(
                                    text = { Text(stringResource(R.string.palette_move_right)) },
                                    onClick = {
                                        menuColorIndex = null
                                        paletteActions.onMoveColor(selectedPalette.id, index, index + 1)
                                    },
                                )
                            }
                        }
                    }
                }

                if (selectedPalette.colors.size < 30) {
                    val addDesc = stringResource(R.string.palette_add_color)
                    Box(
                        contentAlignment = Alignment.Center,
                        modifier = Modifier
                            .size(48.dp)
                            .clip(RoundedCornerShape(4.dp))
                            .background(colors.surfaceVariant)
                            .border(1.dp, colors.outlineVariant, RoundedCornerShape(4.dp))
                            .clickable(role = Role.Button, onClickLabel = addDesc) {
                                paletteActions.onAddColor(selectedPalette.id, currentColorArgb)
                            },
                    ) {
                        Icon(
                            imageVector = Icons.Default.Add,
                            contentDescription = addDesc,
                            tint = colors.onSurfaceVariant,
                            modifier = Modifier.size(18.dp),
                        )
                    }
                }
            }
        }
    }

    val targetRename = renamingPalette
    if (targetRename != null) {
        var draftName by remember(targetRename.id) { mutableStateOf(targetRename.name) }
        AlertDialog(
            onDismissRequest = { renamingPalette = null },
            title = { Text(stringResource(R.string.palette_rename)) },
            text = {
                OutlinedTextField(
                    value = draftName,
                    onValueChange = { draftName = it },
                    singleLine = true,
                )
            },
            confirmButton = {
                TextButton(
                    onClick = {
                        paletteActions.onRename(targetRename.id, draftName)
                        renamingPalette = null
                    },
                ) {
                    Text(stringResource(R.string.action_save))
                }
            },
            dismissButton = {
                TextButton(onClick = { renamingPalette = null }) {
                    Text(stringResource(R.string.action_cancel))
                }
            },
        )
    }
}

@Composable
private fun PaletteActionChip(label: String, onClick: () -> Unit) = AtelierChip(label, false, onClick = onClick)

private enum class DragTarget { RING, SQUARE }

/** Pas des actions de lecteur d'écran sur la roue. */
internal class ColorStep(val label: Int, val hue: Float = 0f, val saturation: Float = 0f, val value: Float = 0f) {
    fun applyTo(h: Float, s: Float, v: Float): Triple<Float, Float, Float> =
        Triple(((h + hue) % 360f + 360f) % 360f, (s + saturation).coerceIn(0f, 1f), (v + value).coerceIn(0f, 1f))
}

internal fun colorHex(argb: Int): String = String.format(Locale.ROOT, "#%06X", argb and 0xFFFFFF)

/** Noir ou blanc, selon ce qui se lit le mieux sur [argb] : au moins 4,5:1 dans tous les cas. */
internal fun inkOn(argb: Int): Color = if (Color(argb or 0xFF000000.toInt()).luminance() > 0.179f) Color.Black else Color.White

/** Couleur précédente et couleur active côte à côte ; toucher la précédente la rétablit. */
@Composable
private fun CompareSwatches(previousArgb: Int, currentArgb: Int, onRestore: () -> Unit) {
    val colors = MaterialTheme.colorScheme
    val shape = RoundedCornerShape(4.dp)
    val previousText = stringResource(R.string.color_previous)
    val currentText = stringResource(R.string.color_current)
    val previousHex = colorHex(previousArgb)
    val currentHex = colorHex(currentArgb)
    val restore = stringResource(R.string.color_restore_previous)
    Row(
        modifier = Modifier
            .fillMaxWidth()
            .height(IntrinsicSize.Min)
            .clip(shape)
            .border(1.dp, colors.outline, shape),
    ) {
        Box(
            contentAlignment = Alignment.Center,
            modifier = Modifier
                .weight(1f)
                .fillMaxHeight()
                .heightIn(min = 48.dp)
                .background(Color(previousArgb))
                .clickable(role = Role.Button, onClickLabel = restore, onClick = onRestore)
                .clearAndSetSemantics { contentDescription = "$previousText, $previousHex" }
                .padding(horizontal = 6.dp, vertical = 6.dp),
        ) {
            Column(horizontalAlignment = Alignment.CenterHorizontally) {
                Text(
                    previousText.uppercase(),
                    color = inkOn(previousArgb),
                    fontFamily = FontFamily.Monospace,
                    fontSize = 11.sp,
                    letterSpacing = 0.08.em,
                    textAlign = TextAlign.Center,
                )
                Text(
                    previousHex,
                    color = inkOn(previousArgb),
                    fontFamily = FontFamily.Monospace,
                    fontSize = 11.sp,
                    textAlign = TextAlign.Center,
                )
            }
        }
        Box(
            contentAlignment = Alignment.Center,
            modifier = Modifier
                .weight(1f)
                .fillMaxHeight()
                .heightIn(min = 48.dp)
                .background(Color(currentArgb))
                .clearAndSetSemantics { contentDescription = "$currentText, $currentHex" }
                .padding(horizontal = 6.dp, vertical = 6.dp),
        ) {
            Column(horizontalAlignment = Alignment.CenterHorizontally) {
                Text(
                    currentText.uppercase(),
                    color = inkOn(currentArgb),
                    fontFamily = FontFamily.Monospace,
                    fontSize = 11.sp,
                    letterSpacing = 0.08.em,
                    textAlign = TextAlign.Center,
                )
                Text(
                    currentHex,
                    color = inkOn(currentArgb),
                    fontFamily = FontFamily.Monospace,
                    fontSize = 11.sp,
                    fontWeight = FontWeight.SemiBold,
                    textAlign = TextAlign.Center,
                )
            }
        }
    }
}

/** Pastille de couleur : 48 dp au toucher, 34 dp à l'œil. */
@Composable
private fun SwatchButton(argb: Int, selected: Boolean, square: Boolean = false, onClick: () -> Unit) {
    val colors = MaterialTheme.colorScheme
    val label = stringResource(R.string.color_hex, colorHex(argb))
    val shape = if (square) RoundedCornerShape(4.dp) else CircleShape
    Box(
        contentAlignment = Alignment.Center,
        modifier = Modifier
            .size(48.dp)
            .clip(shape)
            .clickable(role = Role.Button, onClick = onClick)
            .semantics {
                contentDescription = label
                this.selected = selected
            },
    ) {
        Box(
            modifier = Modifier
                .size(34.dp)
                .clip(shape)
                .background(Color(argb))
                .border(
                    width = if (selected) 2.5.dp else 1.dp,
                    color = if (selected) colors.primary else colors.outline,
                    shape = shape,
                ),
        )
    }
}

/**
 * Comparaison « précédente / active » du popover. [previous] est la couleur d'avant la dernière modification :
 * un glissé (aperçus successifs puis validation) compte pour une seule modification. Toucher la précédente
 * la valide, et l'ancienne active devient la précédente (bascule entre les deux).
 */
data class ColorCompare(val previous: Int, val current: Int, val editing: Boolean = false) {
    fun onPreview(argb: Int): ColorCompare = when {
        argb == current -> this
        editing -> copy(current = argb)
        else -> ColorCompare(previous = current, current = argb, editing = true)
    }

    fun onCommit(argb: Int): ColorCompare = when {
        editing -> ColorCompare(previous, argb, editing = false)
        argb == current -> this
        else -> ColorCompare(previous = current, current = argb)
    }

    /** Changement venu de l'extérieur (pipette, palette) : une modification validée. */
    fun onExternal(argb: Int): ColorCompare = if (argb == current) this else onCommit(argb)
}

/** Dernières nuances affichées : opaques, sans doublon, ordre conservé (la plus récente d'abord), 8 au plus. */
object RecentSwatches {
    const val MAX = 8

    fun display(colors: List<Int>): List<Int> =
        colors.map { it or 0xFF000000.toInt() }.distinct().take(MAX)
}
