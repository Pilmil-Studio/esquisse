package fr.pilmil.esquisse.ui

import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.selection.selectable
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.atelier.AtelierController
import fr.pilmil.esquisse.atelier.CanvasOpsModel
import fr.pilmil.esquisse.atelier.StudioOps
import fr.pilmil.esquisse.engine.CloneSourceMode
import fr.pilmil.esquisse.engine.EngineExtras
import fr.pilmil.esquisse.engine.TileableMode
import kotlin.math.roundToInt

/** Onglet Outils : tampon de clonage (l'appui long sur la toile choisit la source). */
@OptIn(ExperimentalLayoutApi::class)
@Composable
internal fun CloneToolSection(controller: AtelierController) {
    val studio = controller.studio
    HorizontalDivider(color = EsquisseColors.StudioBorder)
    SectionTitle(stringResource(R.string.clone_title))
    AtelierChoiceChip(
        stringResource(R.string.clone_tool),
        studio.cloneActive,
        modifier = Modifier.fillMaxWidth(),
    ) { studio.toggleClone() }
    if (studio.cloneActive) {
        SwitchRow(stringResource(R.string.clone_aligned), studio.cloneAligned) { studio.updateCloneAligned(it) }
        val layers = controller.layers
        val picked = layers.firstOrNull { it.id == studio.cloneLayerId }
        var choosing by remember { mutableStateOf(false) }
        val unnamed = stringResource(R.string.ux_groupes_no_name)
        Text(stringResource(R.string.clone_layer_title), color = EsquisseColors.StudioPaperDefault, fontSize = 12.sp)
        FlowRow(horizontalArrangement = Arrangement.spacedBy(6.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
            AtelierChoiceChip(
                stringResource(R.string.clone_layer_active),
                studio.cloneLayerId == CloneSourceMode.ACTIVE_LAYER,
            ) { studio.selectCloneLayer(CloneSourceMode.ACTIVE_LAYER) }
            AtelierChoiceChip(
                stringResource(R.string.clone_layer_all),
                studio.cloneLayerId == CloneSourceMode.VISIBLE_COMPOSITE,
            ) { studio.selectCloneLayer(CloneSourceMode.VISIBLE_COMPOSITE) }
            AtelierChoiceChip(
                stringResource(R.string.clone_layer_reference),
                studio.cloneFromReference,
            ) { studio.selectCloneReference() }
            Box {
                AtelierChoiceChip(
                    if (picked == null) {
                        stringResource(R.string.clone_layer_pick)
                    } else {
                        stringResource(R.string.clone_layer_named, picked.name.ifBlank { unnamed })
                    },
                    picked != null && !studio.cloneFromReference,
                ) { choosing = true }
                DropdownMenu(expanded = choosing, onDismissRequest = { choosing = false }) {
                    layers.asReversed().forEach { layer ->
                        DropdownMenuItem(
                            text = { Text(layer.name.ifBlank { unnamed }) },
                            onClick = {
                                choosing = false
                                studio.selectCloneLayer(layer.id)
                            },
                        )
                    }
                }
            }
        }
        Text(
            stringResource(
                when {
                    studio.cloneSourceSet -> R.string.clone_hint_ready
                    studio.cloneFromReference -> R.string.clone_hint_reference
                    else -> R.string.clone_hint_pick
                },
            ),
            color = EsquisseColors.StudioMutedLight,
            fontSize = 12.sp,
        )
        if (studio.cloneSourceSet) {
            AtelierChip(stringResource(R.string.clone_clear_source), false) { studio.clearCloneSource() }
        }
    }
}

/** Onglet Toile : aperçu motif raccordable, rognage, redimensionnement, miroirs et rotations. */
@OptIn(ExperimentalLayoutApi::class)
@Composable
internal fun CanvasStudioSection(studio: StudioOps) {
    var dialog by remember { mutableIntStateOf(DIALOG_NONE) }
    HorizontalDivider(color = EsquisseColors.StudioBorder)
    SectionTitle(stringResource(R.string.tileable_preview))
    FlowRow(horizontalArrangement = Arrangement.spacedBy(6.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
        TileableMode.entries.forEach { mode ->
            AtelierChoiceChip(stringResource(tileableLabel(mode)), studio.tileableMode == mode) { studio.selectTileableMode(mode) }
        }
    }
    Text(stringResource(R.string.tileable_preview_desc), color = EsquisseColors.StudioMutedLight, fontSize = 12.sp)
    HorizontalDivider(color = EsquisseColors.StudioBorder)
    SectionTitle(stringResource(R.string.canvas_ops_title))
    FlowRow(horizontalArrangement = Arrangement.spacedBy(6.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
        AtelierChip(stringResource(R.string.canvas_crop), false) { dialog = DIALOG_CROP }
        AtelierChip(stringResource(R.string.canvas_resize), false) { dialog = DIALOG_RESIZE }
    }
    FlowRow(horizontalArrangement = Arrangement.spacedBy(6.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
        AtelierChip(stringResource(R.string.canvas_flip_h), false) { studio.flipCanvas(horizontal = true) }
        AtelierChip(stringResource(R.string.canvas_flip_v), false) { studio.flipCanvas(horizontal = false) }
    }
    FlowRow(horizontalArrangement = Arrangement.spacedBy(6.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
        AtelierChip(stringResource(R.string.canvas_rotate_ccw), false) { studio.rotateCanvas(clockwise = false) }
        AtelierChip(stringResource(R.string.canvas_rotate_cw), false) { studio.rotateCanvas(clockwise = true) }
    }
    when (dialog) {
        DIALOG_CROP -> CropDialog(studio) { dialog = DIALOG_NONE }
        DIALOG_RESIZE -> ResizeDialog(studio) { dialog = DIALOG_NONE }
    }
}

private fun tileableLabel(mode: TileableMode): Int = when (mode) {
    TileableMode.OFF -> R.string.tileable_off
    TileableMode.BOTH -> R.string.tileable_both
    TileableMode.HORIZONTAL -> R.string.tileable_horizontal
    TileableMode.VERTICAL -> R.string.tileable_vertical
}

private const val DIALOG_NONE = 0
private const val DIALOG_CROP = 1
private const val DIALOG_RESIZE = 2

@Composable
private fun NumberField(label: String, value: String, modifier: Modifier = Modifier, onChange: (String) -> Unit) {
    OutlinedTextField(
        value = value,
        onValueChange = { onChange(it.filter(Char::isDigit).take(MAX_DIGITS)) },
        label = { Text(label) },
        singleLine = true,
        keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Number),
        modifier = modifier,
    )
}

private const val MAX_DIGITS = 5

@Composable
private fun CropDialog(studio: StudioOps, onDismiss: () -> Unit) {
    val cw = studio.canvasWidth
    val ch = studio.canvasHeight
    var x by remember { mutableStateOf("0") }
    var y by remember { mutableStateOf("0") }
    var w by remember { mutableStateOf(cw.toString()) }
    var h by remember { mutableStateOf(ch.toString()) }
    val nx = CanvasOpsModel.parseOffset(x)
    val ny = CanvasOpsModel.parseOffset(y)
    val nw = CanvasOpsModel.parseSide(w)
    val nh = CanvasOpsModel.parseSide(h)
    val crop = if (nx != null && ny != null && nw != null && nh != null &&
        CanvasOpsModel.validCrop(nx, ny, nw, nh, cw, ch)
    ) {
        intArrayOf(nx, ny, nw, nh)
    } else {
        null
    }
    AlertDialog(
        onDismissRequest = onDismiss,
        title = { Text(stringResource(R.string.canvas_crop)) },
        text = {
            Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
                Text(stringResource(R.string.canvas_size_fmt, cw, ch), fontSize = 12.sp)
                Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    NumberField(stringResource(R.string.canvas_field_x), x, Modifier.weight(1f)) { x = it }
                    NumberField(stringResource(R.string.canvas_field_y), y, Modifier.weight(1f)) { y = it }
                }
                Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    NumberField(stringResource(R.string.canvas_field_width), w, Modifier.weight(1f)) { w = it }
                    NumberField(stringResource(R.string.canvas_field_height), h, Modifier.weight(1f)) { h = it }
                }
                AtelierChip(stringResource(R.string.canvas_crop_to_selection), false) {
                    studio.selectionBounds { b ->
                        if (b != null) {
                            x = b[0].roundToInt().coerceAtLeast(0).toString()
                            y = b[1].roundToInt().coerceAtLeast(0).toString()
                            w = b[2].roundToInt().coerceAtLeast(1).toString()
                            h = b[3].roundToInt().coerceAtLeast(1).toString()
                        }
                    }
                }
                Text(stringResource(R.string.canvas_op_reopen_note), fontSize = 11.sp)
            }
        },
        confirmButton = {
            TextButton(
                enabled = crop != null,
                onClick = {
                    crop?.let { studio.cropCanvas(it[0], it[1], it[2], it[3]) }
                    onDismiss()
                },
            ) { Text(stringResource(R.string.canvas_crop)) }
        },
        dismissButton = { TextButton(onClick = onDismiss) { Text(stringResource(R.string.action_cancel)) } },
    )
}

@Composable
private fun ResizeDialog(studio: StudioOps, onDismiss: () -> Unit) {
    val cw = studio.canvasWidth
    val ch = studio.canvasHeight
    var w by remember { mutableStateOf(cw.toString()) }
    var h by remember { mutableStateOf(ch.toString()) }
    var keepRatio by remember { mutableStateOf(true) }
    var resample by remember { mutableStateOf(true) }
    var anchor by remember { mutableIntStateOf(EngineExtras.ANCHOR_CENTER) }
    val nw = CanvasOpsModel.parseSide(w)
    val nh = CanvasOpsModel.parseSide(h)
    AlertDialog(
        onDismissRequest = onDismiss,
        title = { Text(stringResource(R.string.canvas_resize)) },
        text = {
            Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
                Text(stringResource(R.string.canvas_size_fmt, cw, ch), fontSize = 12.sp)
                Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    NumberField(stringResource(R.string.canvas_field_width), w, Modifier.weight(1f)) { text ->
                        w = text
                        val n = CanvasOpsModel.parseSide(text)
                        if (keepRatio && n != null) h = CanvasOpsModel.heightForWidth(n, cw, ch).toString()
                    }
                    NumberField(stringResource(R.string.canvas_field_height), h, Modifier.weight(1f)) { text ->
                        h = text
                        val n = CanvasOpsModel.parseSide(text)
                        if (keepRatio && n != null) w = CanvasOpsModel.widthForHeight(n, cw, ch).toString()
                    }
                }
                SwitchRow(stringResource(R.string.canvas_keep_ratio), keepRatio) { keepRatio = it }
                SwitchRow(stringResource(R.string.canvas_resample), resample) { resample = it }
                if (!resample) AnchorGrid(anchor) { anchor = it }
                Text(stringResource(R.string.canvas_op_reopen_note), fontSize = 11.sp)
            }
        },
        confirmButton = {
            TextButton(
                enabled = nw != null && nh != null,
                onClick = {
                    if (nw != null && nh != null) studio.resizeCanvas(nw, nh, anchor, resample)
                    onDismiss()
                },
            ) { Text(stringResource(R.string.canvas_resize)) }
        },
        dismissButton = { TextButton(onClick = onDismiss) { Text(stringResource(R.string.action_cancel)) } },
    )
}

/** Ancre 3 x 3 : où le contenu reste quand la toile grandit ou se réduit sans être étirée. */
@Composable
private fun AnchorGrid(selected: Int, onPick: (Int) -> Unit) {
    Column(verticalArrangement = Arrangement.spacedBy(4.dp)) {
        Text(stringResource(R.string.canvas_anchor), fontSize = 12.sp)
        for (row in 0 until ANCHOR_SIDE) {
            Row(horizontalArrangement = Arrangement.spacedBy(4.dp)) {
                for (col in 0 until ANCHOR_SIDE) {
                    val index = row * ANCHOR_SIDE + col
                    val label = stringResource(R.string.canvas_anchor_cell_fmt, row + 1, col + 1)
                    val shape = RoundedCornerShape(8.dp)
                    Box(
                        modifier = Modifier
                            .size(48.dp)
                            .clip(shape)
                            .background(if (index == selected) EsquisseColors.StudioAccent else EsquisseColors.StudioFloatingElevated)
                            .border(1.dp, EsquisseColors.StudioOutline, shape)
                            .selectable(index == selected, role = Role.RadioButton) { onPick(index) }
                            .semantics { contentDescription = label },
                    )
                }
            }
        }
    }
}

private const val ANCHOR_SIDE = 3
