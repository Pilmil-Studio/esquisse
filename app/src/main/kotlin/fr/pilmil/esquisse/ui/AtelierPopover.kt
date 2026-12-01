package fr.pilmil.esquisse.ui

import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.gestures.detectDragGesturesAfterLongPress
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.offset
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.Add
import androidx.compose.material.icons.filled.Delete
import androidx.compose.material.icons.filled.DragHandle
import androidx.compose.material.icons.filled.Lock
import androidx.compose.material.icons.filled.LockOpen
import androidx.compose.material.icons.filled.MoreVert
import androidx.compose.material.icons.filled.Settings
import androidx.compose.material.icons.filled.Visibility
import androidx.compose.material.icons.filled.VisibilityOff
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.Slider
import androidx.compose.material3.SliderDefaults
import androidx.compose.material3.Surface
import androidx.compose.material3.Switch
import androidx.compose.material3.SwitchDefaults
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.material3.TextField
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.IntOffset
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.compose.ui.zIndex
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.atelier.AtelierController
import fr.pilmil.esquisse.atelier.DisplayOptions
import fr.pilmil.esquisse.atelier.ExportFormat
import fr.pilmil.esquisse.atelier.FillSettings
import fr.pilmil.esquisse.atelier.LayerListModel
import fr.pilmil.esquisse.engine.EngineLayer
import fr.pilmil.esquisse.engine.EsquisseConstants
import fr.pilmil.esquisse.library.PaperTint
import kotlin.math.roundToInt

private enum class AtelierTab { LAYERS, GUIDES, ACTIONS }

/** Callbacks de l'onglet Actions qui demandent un sélecteur système ou un état de l'écran. */
class AtelierActions(
    val onPickPhoto: (extractLine: Boolean) -> Unit,
    val onImportDocument: () -> Unit,
    val onExportPdf: () -> Unit,
    val onExportTimelapse: () -> Unit,
    val onArchiveJournal: () -> Unit,
    val onToggleHistory: () -> Unit,
    val onStartFreeSketch: (minutes: Int) -> Unit,
    val onResetView: () -> Unit,
    /** Entre dans le mode Sélection, ou en sort s'il est déjà actif. */
    val onToggleSelection: () -> Unit = {},
    /** Ouvre le sélecteur d'images pour l'image de référence flottante. */
    val onOpenReference: () -> Unit = {},
)

/**
 * Popover Atelier (`specs/design-system.md` §2.2) : Calques, Guides et vérification, Actions.
 * Les réglages d'entrée (stylet, paume, corde tirée…) sont dans [SettingsPopover].
 */
@Composable
fun AtelierPopover(
    controller: AtelierController,
    paperArgb: Int,
    onPaperChange: (Int) -> Unit,
    fillActive: Boolean,
    fillSettings: FillSettings,
    onFillActive: (Boolean) -> Unit,
    onFillSettings: (FillSettings) -> Unit,
    historyOpen: Boolean,
    actions: AtelierActions,
    onOpenSettings: () -> Unit,
    modifier: Modifier = Modifier,
    selectionActive: Boolean = false,
) {
    var tab by rememberSaveable { mutableStateOf(AtelierTab.LAYERS) }
    Surface(
        color = EsquisseColors.StudioFloatingBg,
        shape = RoundedCornerShape(20.dp),
        tonalElevation = 6.dp,
        modifier = modifier
            .width(340.dp)
            .border(1.dp, EsquisseColors.StudioBorder, RoundedCornerShape(20.dp)),
    ) {
        Column(modifier = Modifier.padding(12.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
            Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                AtelierChip(stringResource(R.string.atelier_tab_layers), tab == AtelierTab.LAYERS) { tab = AtelierTab.LAYERS }
                AtelierChip(stringResource(R.string.atelier_tab_guides), tab == AtelierTab.GUIDES) { tab = AtelierTab.GUIDES }
                AtelierChip(stringResource(R.string.atelier_tab_actions), tab == AtelierTab.ACTIONS) { tab = AtelierTab.ACTIONS }
                Spacer(Modifier.weight(1f))
                IconButton(onClick = onOpenSettings, modifier = Modifier.size(48.dp)) {
                    Icon(
                        Icons.Default.Settings,
                        contentDescription = stringResource(R.string.atelier_settings),
                        tint = EsquisseColors.StudioPaperDefault,
                    )
                }
            }
            Column(
                modifier = Modifier
                    .heightIn(max = 460.dp)
                    .verticalScroll(rememberScrollState()),
                verticalArrangement = Arrangement.spacedBy(10.dp),
            ) {
                when (tab) {
                    AtelierTab.LAYERS -> LayersTab(controller)
                    AtelierTab.GUIDES -> GuidesTab(controller, paperArgb, onPaperChange)
                    AtelierTab.ACTIONS -> ActionsTab(
                        controller, fillActive, fillSettings, onFillActive, onFillSettings, historyOpen, actions,
                        selectionActive,
                    )
                }
            }
        }
    }
}

// ---------------------------------------------------------------------------------------------------------------
// Calques
// ---------------------------------------------------------------------------------------------------------------

private val ROW_HEIGHT = 56.dp

@Composable
private fun LayersTab(controller: AtelierController) {
    val display = controller.layers.asReversed()
    var expandedId by rememberSaveable { mutableIntStateOf(-1) }
    var toDelete by remember { mutableStateOf<EngineLayer?>(null) }
    var dragId by remember { mutableIntStateOf(-1) }
    var dragDy by remember { mutableFloatStateOf(0f) }
    val rowPx = with(LocalDensity.current) { ROW_HEIGHT.toPx() }

    Row(verticalAlignment = Alignment.CenterVertically) {
        Text(
            stringResource(R.string.atelier_tab_layers),
            color = EsquisseColors.StudioPaperDefault,
            fontSize = 13.sp,
            fontWeight = FontWeight.SemiBold,
            modifier = Modifier.weight(1f),
        )
        IconButton(onClick = { controller.addLayer() }, modifier = Modifier.size(48.dp)) {
            Icon(Icons.Default.Add, stringResource(R.string.layer_add), tint = EsquisseColors.StudioAccent)
        }
    }
    display.forEachIndexed { index, layer ->
        val dragging = dragId == layer.id
        Column(
            modifier = Modifier
                .zIndex(if (dragging) 1f else 0f)
                .offset { IntOffset(0, if (dragging) dragDy.roundToInt() else 0) },
        ) {
            LayerRow(
                layer = layer,
                active = layer.id == controller.activeLayerId,
                thumb = controller.thumbs[layer.id],
                dragging = dragging,
                onSelect = { controller.selectLayer(layer.id) },
                onToggleVisible = { controller.updateLayer(layer.copy(visible = !layer.visible)) },
                onMore = { expandedId = if (expandedId == layer.id) -1 else layer.id },
                onDragStart = { dragId = layer.id; dragDy = 0f },
                onDrag = { dragDy += it },
                onDragEnd = {
                    val to = (index + (dragDy / rowPx).roundToInt()).coerceIn(0, display.size - 1)
                    dragId = -1
                    dragDy = 0f
                    if (to != index) controller.moveLayer(index, to)
                },
            )
            if (expandedId == layer.id && !dragging) {
                LayerDetails(
                    layer = layer,
                    canDelete = display.size > 1,
                    onChange = { controller.updateLayer(it) },
                    onRename = { controller.renameLayer(layer.id, it) },
                    onDelete = { toDelete = layer },
                )
            }
        }
    }
    toDelete?.let { l ->
        AlertDialog(
            onDismissRequest = { toDelete = null },
            title = { Text(stringResource(R.string.layer_delete)) },
            text = { Text(stringResource(R.string.layer_delete_confirm, l.name)) },
            confirmButton = {
                TextButton(onClick = { controller.removeLayer(l.id); toDelete = null; expandedId = -1 }) {
                    Text(stringResource(R.string.action_delete))
                }
            },
            dismissButton = { TextButton(onClick = { toDelete = null }) { Text(stringResource(R.string.action_cancel)) } },
        )
    }
}

@Composable
private fun LayerRow(
    layer: EngineLayer,
    active: Boolean,
    thumb: android.graphics.Bitmap?,
    dragging: Boolean,
    onSelect: () -> Unit,
    onToggleVisible: () -> Unit,
    onMore: () -> Unit,
    onDragStart: () -> Unit,
    onDrag: (Float) -> Unit,
    onDragEnd: () -> Unit,
) {
    val shape = RoundedCornerShape(12.dp)
    Row(
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(4.dp),
        modifier = Modifier
            .fillMaxWidth()
            .height(ROW_HEIGHT)
            .clip(shape)
            .background(if (dragging) Color(0xFF3A3A40) else EsquisseColors.StudioFloatingElevated)
            .border(if (active) 1.5.dp else 0.dp, if (active) EsquisseColors.StudioAccent else Color.Transparent, shape)
            .clickable(role = Role.Button, onClick = onSelect),
    ) {
        Box(
            modifier = Modifier
                .size(48.dp)
                .semantics { contentDescription = "" }
                .pointerInput(layer.id) {
                    detectDragGesturesAfterLongPress(
                        onDragStart = { onDragStart() },
                        onDrag = { change, amount -> change.consume(); onDrag(amount.y) },
                        onDragEnd = onDragEnd,
                        onDragCancel = onDragEnd,
                    )
                },
            contentAlignment = Alignment.Center,
        ) {
            Icon(Icons.Default.DragHandle, stringResource(R.string.layer_drag), tint = EsquisseColors.StudioMutedLight)
        }
        Box(
            modifier = Modifier
                .size(40.dp)
                .clip(RoundedCornerShape(6.dp))
                .background(Color(0xFFF7F4EE)),
        ) {
            if (thumb != null) {
                Image(thumb.asImageBitmap(), null, contentScale = ContentScale.Fit, modifier = Modifier.size(40.dp))
            }
        }
        Text(
            layer.name,
            color = if (layer.visible) EsquisseColors.StudioPaperDefault else EsquisseColors.StudioMutedLight,
            fontSize = 13.sp,
            maxLines = 1,
            modifier = Modifier.weight(1f).padding(horizontal = 6.dp),
        )
        IconButton(onClick = onToggleVisible, modifier = Modifier.size(48.dp)) {
            Icon(
                if (layer.visible) Icons.Default.Visibility else Icons.Default.VisibilityOff,
                stringResource(R.string.layer_visible),
                tint = EsquisseColors.StudioPaperDefault,
            )
        }
        IconButton(onClick = onMore, modifier = Modifier.size(48.dp)) {
            Icon(Icons.Default.MoreVert, stringResource(R.string.layer_more), tint = EsquisseColors.StudioMutedLight)
        }
    }
}

private val BLEND_MODES = listOf(
    EsquisseConstants.BLEND_NORMAL to R.string.blend_normal,
    EsquisseConstants.BLEND_MULTIPLY to R.string.blend_multiply,
    EsquisseConstants.BLEND_OVERLAY to R.string.blend_overlay,
    EsquisseConstants.BLEND_SCREEN to R.string.blend_screen,
    EsquisseConstants.BLEND_DARKEN to R.string.blend_darken,
    EsquisseConstants.BLEND_LIGHTEN to R.string.blend_lighten,
)

@Composable
private fun LayerDetails(
    layer: EngineLayer,
    canDelete: Boolean,
    onChange: (EngineLayer) -> Unit,
    onRename: (String) -> Unit,
    onDelete: () -> Unit,
) {
    var opacity by remember(layer.id) { mutableFloatStateOf(layer.opacity) }
    var name by remember(layer.id) { mutableStateOf(layer.name) }
    Column(
        verticalArrangement = Arrangement.spacedBy(6.dp),
        modifier = Modifier.fillMaxWidth().padding(start = 8.dp, top = 6.dp, bottom = 6.dp),
    ) {
        Row(verticalAlignment = Alignment.CenterVertically) {
            TextField(
                value = name,
                onValueChange = { name = it.take(60) },
                singleLine = true,
                label = { Text(stringResource(R.string.layer_rename)) },
                modifier = Modifier.weight(1f),
            )
            TextButton(onClick = { onRename(name) }, modifier = Modifier.heightIn(min = 48.dp)) {
                Text(stringResource(R.string.action_save))
            }
        }
        Text(
            stringResource(R.string.layer_opacity_fmt, (opacity * 100).roundToInt()),
            color = EsquisseColors.StudioPaperDefault,
            fontSize = 12.sp,
        )
        Slider(
            value = opacity,
            onValueChange = { opacity = it },
            onValueChangeFinished = { onChange(layer.copy(opacity = opacity)) },
            colors = SliderDefaults.colors(thumbColor = EsquisseColors.StudioAccent, activeTrackColor = EsquisseColors.StudioAccent),
        )
        BLEND_MODES.chunked(3).forEach { rowModes ->
            Row(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                rowModes.forEach { (mode, res) ->
                    AtelierChip(stringResource(res), layer.blendMode == mode) { onChange(layer.copy(blendMode = mode)) }
                }
            }
        }
        Row(horizontalArrangement = Arrangement.spacedBy(6.dp), verticalAlignment = Alignment.CenterVertically) {
            ToggleChip(stringResource(R.string.layer_alpha_lock), layer.alphaLock, Icons.Default.Lock, Icons.Default.LockOpen) {
                onChange(layer.copy(alphaLock = !layer.alphaLock))
            }
            ToggleChip(stringResource(R.string.layer_clip), layer.clip, Icons.Default.Lock, Icons.Default.LockOpen) {
                onChange(layer.copy(clip = !layer.clip))
            }
            Spacer(Modifier.weight(1f))
            IconButton(onClick = onDelete, enabled = canDelete, modifier = Modifier.size(48.dp)) {
                Icon(
                    Icons.Default.Delete,
                    stringResource(R.string.layer_delete),
                    tint = if (canDelete) Color(0xFFE57373) else EsquisseColors.StudioBorder,
                )
            }
        }
    }
}

@Composable
private fun ToggleChip(
    label: String,
    on: Boolean,
    iconOn: androidx.compose.ui.graphics.vector.ImageVector,
    iconOff: androidx.compose.ui.graphics.vector.ImageVector,
    onClick: () -> Unit,
) {
    Row(
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(4.dp),
        modifier = Modifier
            .heightIn(min = 48.dp)
            .clip(RoundedCornerShape(10.dp))
            .background(if (on) Color(0x33FFD580) else EsquisseColors.StudioFloatingElevated)
            .clickable(role = Role.Switch, onClick = onClick)
            .padding(horizontal = 10.dp),
    ) {
        Icon(
            if (on) iconOn else iconOff, null,
            tint = if (on) EsquisseColors.StudioAccent else EsquisseColors.StudioMutedLight,
            modifier = Modifier.size(16.dp),
        )
        Text(label, color = if (on) EsquisseColors.StudioAccent else EsquisseColors.StudioMutedLight, fontSize = 12.sp)
    }
}

// ---------------------------------------------------------------------------------------------------------------
// Guides et vérification
// ---------------------------------------------------------------------------------------------------------------

@Composable
private fun GuidesTab(controller: AtelierController, paperArgb: Int, onPaperChange: (Int) -> Unit) {
    val d = controller.display
    SectionTitle(stringResource(R.string.guides_symmetry))
    val symModes = listOf(
        EsquisseConstants.SYM_NONE to R.string.sym_off,
        EsquisseConstants.SYM_VERTICAL to R.string.sym_vertical,
        EsquisseConstants.SYM_HORIZONTAL to R.string.sym_horizontal,
        EsquisseConstants.SYM_BOTH to R.string.sym_both,
        EsquisseConstants.SYM_RADIAL to R.string.sym_radial,
    )
    symModes.chunked(3).forEach { r ->
        Row(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
            r.forEach { (m, res) -> AtelierChip(stringResource(res), d.symmetryMode == m) { controller.applyDisplay(d.copy(symmetryMode = m)) } }
        }
    }
    if (d.symmetryMode == EsquisseConstants.SYM_RADIAL) {
        Text(stringResource(R.string.sym_branches_fmt, d.radialCount), color = EsquisseColors.StudioPaperDefault, fontSize = 12.sp)
        Slider(
            value = d.radialCount.toFloat(),
            onValueChange = { controller.applyDisplay(d.withRadialCount(it.roundToInt())) },
            valueRange = DisplayOptions.MIN_RADIAL.toFloat()..DisplayOptions.MAX_RADIAL.toFloat(),
            steps = DisplayOptions.MAX_RADIAL - DisplayOptions.MIN_RADIAL - 1,
            colors = SliderDefaults.colors(thumbColor = EsquisseColors.StudioAccent, activeTrackColor = EsquisseColors.StudioAccent),
        )
    }
    if (d.hasSymmetry) {
        AtelierChip(stringResource(R.string.sym_center_reset), false) { controller.applyDisplay(d.copy(centerX = null, centerY = null)) }
    }

    HorizontalDivider(color = EsquisseColors.StudioBorder)
    SectionTitle(stringResource(R.string.guides_grid))
    val grids = listOf(
        EsquisseConstants.GRID_NONE to R.string.grid_off,
        EsquisseConstants.GRID_DOTS to R.string.grid_dots,
        EsquisseConstants.GRID_SQUARES to R.string.grid_squares,
        EsquisseConstants.GRID_ISO to R.string.grid_iso,
        EsquisseConstants.GRID_THIRDS to R.string.grid_thirds,
    )
    grids.chunked(3).forEach { r ->
        Row(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
            r.forEach { (g, res) -> AtelierChip(stringResource(res), d.gridType == g) { controller.applyDisplay(d.copy(gridType = g)) } }
        }
    }
    if (d.gridType != EsquisseConstants.GRID_NONE && d.gridType != EsquisseConstants.GRID_THIRDS) {
        Text(stringResource(R.string.grid_spacing_fmt, d.gridSpacing.roundToInt()), color = EsquisseColors.StudioPaperDefault, fontSize = 12.sp)
        Slider(
            value = d.gridSpacing,
            onValueChange = { controller.applyDisplay(d.withGridSpacing(it)) },
            valueRange = DisplayOptions.MIN_GRID_SPACING..DisplayOptions.MAX_GRID_SPACING,
            colors = SliderDefaults.colors(thumbColor = EsquisseColors.StudioAccent, activeTrackColor = EsquisseColors.StudioAccent),
        )
    }

    HorizontalDivider(color = EsquisseColors.StudioBorder)
    SectionTitle(stringResource(R.string.guides_paper))
    Row(horizontalArrangement = Arrangement.spacedBy(10.dp)) {
        PaperTint.entries.forEach { tint ->
            Box(
                modifier = Modifier
                    .size(48.dp)
                    .padding(4.dp)
                    .clip(CircleShape)
                    .background(Color(tint.argb))
                    .border(
                        if (tint.argb == paperArgb) 2.5.dp else 1.dp,
                        if (tint.argb == paperArgb) EsquisseColors.StudioAccent else EsquisseColors.StudioBorder,
                        CircleShape,
                    )
                    .clickable(role = Role.Button) { onPaperChange(tint.argb) },
            )
        }
    }

    HorizontalDivider(color = EsquisseColors.StudioBorder)
    SwitchRow(stringResource(R.string.guides_mirror), d.mirror) { controller.applyDisplay(d.copy(mirror = it)) }
    SwitchRow(stringResource(R.string.guides_grayscale), d.grayscale) { controller.applyDisplay(d.copy(grayscale = it)) }
}

// ---------------------------------------------------------------------------------------------------------------
// Actions
// ---------------------------------------------------------------------------------------------------------------

@Composable
private fun ActionsTab(
    controller: AtelierController,
    fillActive: Boolean,
    fill: FillSettings,
    onFillActive: (Boolean) -> Unit,
    onFill: (FillSettings) -> Unit,
    historyOpen: Boolean,
    actions: AtelierActions,
    selectionActive: Boolean,
) {
    SectionTitle(stringResource(R.string.actions_selection))
    Text(stringResource(R.string.sel_enter_hint), color = EsquisseColors.StudioMutedLight, fontSize = 11.sp)
    AtelierChip(stringResource(R.string.sel_start), selectionActive, actions.onToggleSelection)

    HorizontalDivider(color = EsquisseColors.StudioBorder)
    SectionTitle(stringResource(R.string.actions_fill))
    SwitchRow(stringResource(R.string.actions_fill), fillActive) { onFillActive(it) }
    Text(stringResource(R.string.fill_tolerance_fmt, (fill.tolerance * 100).roundToInt()), color = EsquisseColors.StudioPaperDefault, fontSize = 12.sp)
    Slider(
        value = fill.tolerance,
        onValueChange = { onFill(fill.copy(tolerance = it)) },
        colors = SliderDefaults.colors(thumbColor = EsquisseColors.StudioAccent, activeTrackColor = EsquisseColors.StudioAccent),
    )
    Text(stringResource(R.string.fill_gap_fmt, fill.gapPx), color = EsquisseColors.StudioPaperDefault, fontSize = 12.sp)
    Slider(
        value = fill.gapPx.toFloat(),
        onValueChange = { onFill(fill.copy(gapPx = it.roundToInt())) },
        valueRange = 0f..12f,
        steps = 11,
        colors = SliderDefaults.colors(thumbColor = EsquisseColors.StudioAccent, activeTrackColor = EsquisseColors.StudioAccent),
    )
    Row(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
        AtelierChip(stringResource(R.string.fill_reference_layer), !fill.referenceAll) { onFill(fill.copy(referenceAll = false)) }
        AtelierChip(stringResource(R.string.fill_reference_all), fill.referenceAll) { onFill(fill.copy(referenceAll = true)) }
    }

    HorizontalDivider(color = EsquisseColors.StudioBorder)
    SectionTitle(stringResource(R.string.actions_photo))
    Row(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
        AtelierChip(stringResource(R.string.photo_normal), false) { actions.onPickPhoto(false) }
        AtelierChip(stringResource(R.string.photo_extract), false) { actions.onPickPhoto(true) }
    }
    Row(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
        AtelierChip(stringResource(R.string.reference_open), false, actions.onOpenReference)
    }

    HorizontalDivider(color = EsquisseColors.StudioBorder)
    SectionTitle(stringResource(R.string.actions_files))
    Row(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
        AtelierChip(stringResource(R.string.export_ora), false) { controller.export(ExportFormat.ORA) }
        AtelierChip(stringResource(R.string.export_png), false) { controller.export(ExportFormat.PNG) }
        AtelierChip(stringResource(R.string.export_jpg), false) { controller.export(ExportFormat.JPG) }
    }
    Row(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
        AtelierChip(stringResource(R.string.import_ora_psd), false, actions.onImportDocument)
    }
    Row(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
        AtelierChip(stringResource(R.string.export_pdf), false, actions.onExportPdf)
        AtelierChip(stringResource(R.string.export_timelapse), false, actions.onExportTimelapse)
    }
    Row(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
        AtelierChip(stringResource(R.string.export_journal), false, actions.onArchiveJournal)
    }

    HorizontalDivider(color = EsquisseColors.StudioBorder)
    AtelierChip(stringResource(R.string.actions_history), historyOpen, actions.onToggleHistory)

    HorizontalDivider(color = EsquisseColors.StudioBorder)
    SectionTitle(stringResource(R.string.free_sketch_title))
    Text(stringResource(R.string.free_sketch_desc), color = EsquisseColors.StudioMutedLight, fontSize = 11.sp)
    Row(horizontalArrangement = Arrangement.spacedBy(8.dp), modifier = Modifier.fillMaxWidth()) {
        listOf(2, 3, 5).forEach { minutes ->
            Box(
                contentAlignment = Alignment.Center,
                modifier = Modifier
                    .weight(1f)
                    .height(48.dp)
                    .clip(RoundedCornerShape(12.dp))
                    .background(EsquisseColors.StudioFloatingElevated)
                    .border(1.dp, EsquisseColors.StudioBorder, RoundedCornerShape(12.dp))
                    .clickable(role = Role.Button) { actions.onStartFreeSketch(minutes) },
            ) {
                Text(stringResource(R.string.free_sketch_minutes_fmt, minutes), color = EsquisseColors.StudioAccent, fontSize = 13.sp)
            }
        }
    }
    AtelierChip(stringResource(R.string.action_reset_view), false, actions.onResetView)
}

// ---------------------------------------------------------------------------------------------------------------
// Éléments communs
// ---------------------------------------------------------------------------------------------------------------

@Composable
private fun SectionTitle(text: String) {
    Text(text, color = EsquisseColors.StudioPaperDefault, fontSize = 13.sp, fontWeight = FontWeight.SemiBold)
}

@Composable
internal fun SwitchRow(label: String, checked: Boolean, onChange: (Boolean) -> Unit) {
    Row(
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.SpaceBetween,
        modifier = Modifier.fillMaxWidth().heightIn(min = 48.dp),
    ) {
        Text(label, color = EsquisseColors.StudioPaperDefault, fontSize = 13.sp, modifier = Modifier.weight(1f))
        Switch(
            checked = checked,
            onCheckedChange = onChange,
            colors = SwitchDefaults.colors(
                checkedThumbColor = EsquisseColors.StationeryInk,
                checkedTrackColor = EsquisseColors.StudioAccent,
            ),
        )
    }
}

@Composable
internal fun AtelierChip(
    label: String,
    selected: Boolean,
    onClick: () -> Unit,
) {
    Box(
        contentAlignment = Alignment.Center,
        modifier = Modifier
            .heightIn(min = 48.dp)
            .clip(RoundedCornerShape(10.dp))
            .background(if (selected) Color(0x33FFD580) else EsquisseColors.StudioFloatingElevated)
            .border(
                width = if (selected) 1.dp else 0.dp,
                color = if (selected) EsquisseColors.StudioAccent else Color.Transparent,
                shape = RoundedCornerShape(10.dp),
            )
            .clickable(role = Role.Button, onClick = onClick)
            .padding(horizontal = 12.dp),
    ) {
        Text(
            text = label,
            color = if (selected) EsquisseColors.StudioAccent else EsquisseColors.StudioMutedLight,
            fontSize = 12.sp,
        )
    }
}
