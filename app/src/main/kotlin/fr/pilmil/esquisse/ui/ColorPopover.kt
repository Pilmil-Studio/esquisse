package fr.pilmil.esquisse.ui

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
import androidx.compose.material3.Icon
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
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
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.color.BuiltInPalettes
import fr.pilmil.esquisse.color.ColorMath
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

    Surface(
        color = EsquisseColors.StudioFloatingBg,
        shape = RoundedCornerShape(22.dp),
        tonalElevation = 6.dp,
        modifier = modifier
            .width(340.dp)
            .heightIn(max = 640.dp)
            .border(1.dp, EsquisseColors.StudioBorder, RoundedCornerShape(22.dp)),
    ) {
        Column(
            verticalArrangement = Arrangement.spacedBy(10.dp),
            modifier = Modifier.padding(14.dp),
        ) {
            // Aperçu ancien / nouveau + sélecteur de masque harmonique
            Row(
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.SpaceBetween,
                modifier = Modifier.fillMaxWidth(),
            ) {
                Row(
                    verticalAlignment = Alignment.CenterVertically,
                    modifier = Modifier
                        .height(34.dp)
                        .clip(RoundedCornerShape(17.dp))
                        .border(1.dp, EsquisseColors.StudioBorder, RoundedCornerShape(17.dp)),
                ) {
                    Box(
                        modifier = Modifier
                            .width(36.dp)
                            .height(34.dp)
                            .background(Color(compare.previous))
                            .clickable(role = Role.Button) {
                                val target = compare.previous
                                hsv = ColorMath.argbToHsv(target)
                                commit(target)
                            },
                    )
                    Box(
                        modifier = Modifier
                            .width(36.dp)
                            .height(34.dp)
                            .background(Color(currentColorArgb)),
                    )
                }

                Row(horizontalArrangement = Arrangement.spacedBy(4.dp)) {
                    HarmonyChip(
                        label = stringResource(R.string.harmony_none),
                        selected = harmonyMode == HarmonyMode.NONE,
                        onClick = { harmonyMode = HarmonyMode.NONE },
                    )
                    HarmonyChip(
                        label = stringResource(R.string.harmony_comp),
                        selected = harmonyMode == HarmonyMode.COMPLEMENTARY,
                        onClick = { harmonyMode = HarmonyMode.COMPLEMENTARY },
                    )
                    HarmonyChip(
                        label = stringResource(R.string.harmony_triad),
                        selected = harmonyMode == HarmonyMode.TRIAD,
                        onClick = { harmonyMode = HarmonyMode.TRIAD },
                    )
                    HarmonyChip(
                        label = stringResource(R.string.harmony_tetrad),
                        selected = harmonyMode == HarmonyMode.TETRAD,
                        onClick = { harmonyMode = HarmonyMode.TETRAD },
                    )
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
                Canvas(
                    modifier = Modifier
                        .size(220.dp)
                        .pointerInput(Unit) {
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
                                    val newHue = ColorMath.normalizeHue(angle)
                                    hsv = hsv.copy(h = newHue)
                                    commit(ColorMath.hsvToArgb(newHue, hsv.s, hsv.v))
                                } else if (offset.x in (cx - sqHalf)..(cx + sqHalf) &&
                                    offset.y in (cy - sqHalf)..(cy + sqHalf)
                                ) {
                                    val s = ((offset.x - (cx - sqHalf)) / (2f * sqHalf)).coerceIn(0f, 1f)
                                    val v = (1f - (offset.y - (cy - sqHalf)) / (2f * sqHalf)).coerceIn(0f, 1f)
                                    hsv = hsv.copy(s = s, v = v)
                                    commit(ColorMath.hsvToArgb(hsv.h, s, v))
                                }
                            }
                        }
                        .pointerInput(Unit) {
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
                                            val newHue = ColorMath.normalizeHue(angle)
                                            hsv = hsv.copy(h = newHue)
                                            preview(ColorMath.hsvToArgb(newHue, hsv.s, hsv.v))
                                        }
                                        DragTarget.SQUARE -> {
                                            val s = ((change.position.x - (cx - sqHalf)) / (2f * sqHalf)).coerceIn(0f, 1f)
                                            val v = (1f - (change.position.y - (cy - sqHalf)) / (2f * sqHalf)).coerceIn(0f, 1f)
                                            hsv = hsv.copy(s = s, v = v)
                                            preview(ColorMath.hsvToArgb(hsv.h, s, v))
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
                        fontSize = 11.sp,
                    )
                    harmonicColors.forEach { argb ->
                        Box(
                            modifier = Modifier
                                .size(26.dp)
                                .clip(CircleShape)
                                .background(Color(argb))
                                .border(1.dp, EsquisseColors.StudioPaperDefault, CircleShape)
                                .clickable {
                                    hsv = ColorMath.argbToHsv(argb)
                                    commit(argb)
                                },
                        )
                    }
                }
            }

            // Historique des 8 dernières couleurs
            Text(
                text = stringResource(R.string.recent_colors),
                color = EsquisseColors.StudioMutedLight,
                fontSize = 11.sp,
            )
            Row(
                horizontalArrangement = Arrangement.SpaceBetween,
                modifier = Modifier.fillMaxWidth(),
            ) {
                shownRecents.forEach { argb ->
                    val selected = argb == currentColorArgb
                    Box(
                        modifier = Modifier
                            .size(32.dp)
                            .clip(CircleShape)
                            .background(Color(argb))
                            .border(
                                width = if (selected) 2.5.dp else 1.dp,
                                color = if (selected) EsquisseColors.StudioAccent else EsquisseColors.StudioBorder,
                                shape = CircleShape,
                            )
                            .clickable(role = Role.Button) {
                                hsv = ColorMath.argbToHsv(argb)
                                commit(argb)
                            },
                    )
                }
            }

            // 4 palettes prêtes à l'emploi
            Row(
                horizontalArrangement = Arrangement.spacedBy(6.dp),
                modifier = Modifier.fillMaxWidth(),
            ) {
                BuiltInPalettes.ALL.forEachIndexed { idx, _ ->
                    val selected = idx == activePaletteIdx
                    Box(
                        contentAlignment = Alignment.Center,
                        modifier = Modifier
                            .weight(1f)
                            .height(28.dp)
                            .clip(RoundedCornerShape(10.dp))
                            .background(if (selected) Color(0x33FFD580) else EsquisseColors.StudioFloatingElevated)
                            .clickable(role = Role.Button) { activePaletteIdx = idx }
                            .padding(horizontal = 4.dp),
                    ) {
                        Text(
                            text = paletteNames[idx],
                            color = if (selected) EsquisseColors.StudioAccent else EsquisseColors.StudioMutedLight,
                            fontSize = 11.sp,
                            fontWeight = if (selected) FontWeight.SemiBold else FontWeight.Normal,
                            maxLines = 1,
                        )
                    }
                }
            }

            Row(
                horizontalArrangement = Arrangement.SpaceBetween,
                modifier = Modifier.fillMaxWidth(),
            ) {
                BuiltInPalettes.ALL[activePaletteIdx].colors.forEach { argb ->
                    val selected = argb == currentColorArgb
                    Box(
                        modifier = Modifier
                            .size(32.dp)
                            .clip(RoundedCornerShape(8.dp))
                            .background(Color(argb))
                            .border(
                                width = if (selected) 2.dp else 1.dp,
                                color = if (selected) EsquisseColors.StudioAccent else EsquisseColors.StudioBorder,
                                shape = RoundedCornerShape(8.dp),
                            )
                            .clickable(role = Role.Button) {
                                hsv = ColorMath.argbToHsv(argb)
                                commit(argb)
                            },
                    )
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
                    modifier = Modifier
                        .fillMaxWidth()
                        .weight(1f, fill = false),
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

    Column(
        verticalArrangement = Arrangement.spacedBy(8.dp),
        modifier = modifier.verticalScroll(rememberScrollState()),
    ) {
        Text(
            text = stringResource(R.string.my_palettes),
            color = EsquisseColors.StudioMutedLight,
            fontSize = 11.sp,
        )
        Text(
            text = stringResource(R.string.palette_settings_hint),
            color = EsquisseColors.StudioMutedLight,
            fontSize = 10.sp,
        )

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
                            .height(28.dp)
                            .clip(RoundedCornerShape(10.dp))
                            .background(
                                if (selected) Color(0x33FFD580) else EsquisseColors.StudioFloatingElevated,
                            )
                            .combinedClickable(
                                role = Role.Button,
                                onClick = { selectedPaletteId = palette.id },
                                onLongClick = { menuPaletteId = palette.id },
                            )
                            .padding(horizontal = 10.dp),
                    ) {
                        Text(
                            text = palette.name,
                            color = if (selected) EsquisseColors.StudioAccent else EsquisseColors.StudioMutedLight,
                            fontSize = 11.sp,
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
                    fontSize = 11.sp,
                )
                Text(
                    text = "·",
                    color = EsquisseColors.StudioMutedLight,
                    fontSize = 11.sp,
                )
                Text(
                    text = stringResource(R.string.action_undo),
                    color = EsquisseColors.StudioAccent,
                    fontSize = 11.sp,
                    fontWeight = FontWeight.SemiBold,
                    modifier = Modifier.clickable(role = Role.Button) {
                        paletteActions.onUndoDelete()
                    },
                )
            }
        }

        if (selectedPalette != null) {
            if (selectedPalette.colors.isEmpty()) {
                Text(
                    text = stringResource(R.string.palette_empty_hint),
                    color = EsquisseColors.StudioMutedLight,
                    fontSize = 11.sp,
                )
            }

            FlowRow(
                horizontalArrangement = Arrangement.spacedBy(8.dp),
                verticalArrangement = Arrangement.spacedBy(8.dp),
                modifier = Modifier.fillMaxWidth(),
            ) {
                selectedPalette.colors.forEachIndexed { index, argb ->
                    val selected = argb == currentColorArgb
                    Box {
                        Box(
                            modifier = Modifier
                                .size(40.dp)
                                .clip(RoundedCornerShape(8.dp))
                                .background(Color(argb))
                                .border(
                                    width = if (selected) 2.dp else 1.dp,
                                    color = if (selected) {
                                        EsquisseColors.StudioAccent
                                    } else {
                                        EsquisseColors.StudioBorder
                                    },
                                    shape = RoundedCornerShape(8.dp),
                                )
                                .combinedClickable(
                                    role = Role.Button,
                                    onClick = { onSelectColor(argb) },
                                    onLongClick = { menuColorIndex = index },
                                ),
                        )
                        DropdownMenu(
                            expanded = menuColorIndex == index,
                            onDismissRequest = { menuColorIndex = null },
                        ) {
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
                            .size(40.dp)
                            .clip(RoundedCornerShape(8.dp))
                            .background(EsquisseColors.StudioFloatingElevated)
                            .border(1.dp, EsquisseColors.StudioBorder, RoundedCornerShape(8.dp))
                            .clickable(role = Role.Button, onClickLabel = addDesc) {
                                paletteActions.onAddColor(selectedPalette.id, currentColorArgb)
                            },
                    ) {
                        Icon(
                            imageVector = Icons.Default.Add,
                            contentDescription = addDesc,
                            tint = EsquisseColors.StudioMutedLight,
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
                    Text(stringResource(R.string.action_ok))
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
private fun PaletteActionChip(
    label: String,
    onClick: () -> Unit,
) {
    Box(
        contentAlignment = Alignment.Center,
        modifier = Modifier
            .height(28.dp)
            .clip(RoundedCornerShape(10.dp))
            .background(EsquisseColors.StudioFloatingElevated)
            .border(1.dp, EsquisseColors.StudioBorder, RoundedCornerShape(10.dp))
            .clickable(role = Role.Button, onClick = onClick)
            .padding(horizontal = 10.dp),
    ) {
        Text(
            text = label,
            color = EsquisseColors.StudioMutedLight,
            fontSize = 11.sp,
            maxLines = 1,
        )
    }
}

private enum class DragTarget { RING, SQUARE }

@Composable
private fun HarmonyChip(
    label: String,
    selected: Boolean,
    onClick: () -> Unit,
) {
    Box(
        contentAlignment = Alignment.Center,
        modifier = Modifier
            .height(28.dp)
            .clip(RoundedCornerShape(10.dp))
            .background(if (selected) Color(0x33FFD580) else EsquisseColors.StudioFloatingElevated)
            .border(
                width = if (selected) 1.dp else 0.dp,
                color = if (selected) EsquisseColors.StudioAccent else Color.Transparent,
                shape = RoundedCornerShape(10.dp),
            )
            .clickable(role = Role.Button, onClick = onClick)
            .padding(horizontal = 8.dp),
    ) {
        Text(
            text = label,
            color = if (selected) EsquisseColors.StudioAccent else EsquisseColors.StudioMutedLight,
            fontSize = 11.sp,
            fontWeight = if (selected) FontWeight.SemiBold else FontWeight.Normal,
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
