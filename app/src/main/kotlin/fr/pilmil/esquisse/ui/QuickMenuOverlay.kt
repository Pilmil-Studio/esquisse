package fr.pilmil.esquisse.ui

import androidx.activity.compose.BackHandler
import androidx.compose.foundation.ExperimentalFoundationApi
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.combinedClickable
import androidx.compose.foundation.interaction.MutableInteractionSource
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.selection.selectable
import androidx.compose.foundation.selection.selectableGroup
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.Add
import androidx.compose.material.icons.filled.Close
import androidx.compose.material.icons.filled.Lock
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Icon
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.prefs.QuickMenuAction

/**
 * Menu rapide personnalisable à 6 emplacements : appui pour exécuter, mode édition ou appui long pour réaffecter.
 */
@OptIn(ExperimentalFoundationApi::class)
@Composable
fun QuickMenuOverlay(
    slots: List<QuickMenuAction>,
    onAction: (QuickMenuAction) -> Unit,
    onSlotsChange: (List<QuickMenuAction>) -> Unit,
    onDismiss: () -> Unit,
    showIntroTip: Boolean = false,
    onIntroTipSeen: () -> Unit = {},
) {
    val showHint by rememberSaveable { mutableStateOf(showIntroTip) }
    LaunchedEffect(showHint) { if (showHint) onIntroTipSeen() }
    var editMode by rememberSaveable { mutableStateOf(false) }
    var editingSlotIndex by rememberSaveable { mutableIntStateOf(-1) }
    val defaultSlots = QuickMenuAction.DEFAULT_SLOTS
    val editLabel = stringResource(R.string.ux_quick_menu_edit)

    BackHandler(enabled = editingSlotIndex !in defaultSlots.indices) {
        if (editMode) editMode = false else onDismiss()
    }

    Box(
        modifier = Modifier
            .fillMaxSize()
            .background(Color(0x55000000))
            .clickable(
                interactionSource = remember { MutableInteractionSource() },
                indication = null,
                onClick = onDismiss,
            ),
        contentAlignment = Alignment.Center,
    ) {
        Surface(
            color = EsquisseColors.StudioFloatingBg,
            shape = RoundedCornerShape(24.dp),
            tonalElevation = 8.dp,
            modifier = Modifier
                .width(300.dp)
                .border(1.dp, EsquisseColors.StudioBorder, RoundedCornerShape(24.dp))
                .clickable(
                    interactionSource = remember { MutableInteractionSource() },
                    indication = null,
                    onClick = {},
                ),
        ) {
            Column(
                horizontalAlignment = Alignment.CenterHorizontally,
                verticalArrangement = Arrangement.spacedBy(10.dp),
                modifier = Modifier
                    .verticalScroll(rememberScrollState())
                    .padding(16.dp),
            ) {
                Row(
                    verticalAlignment = Alignment.CenterVertically,
                    horizontalArrangement = Arrangement.SpaceBetween,
                    modifier = Modifier.fillMaxWidth(),
                ) {
                    Text(
                        stringResource(R.string.quick_menu_title),
                        color = EsquisseColors.StudioPaperDefault,
                        modifier = Modifier.weight(1f),
                        fontSize = 13.sp,
                        fontWeight = FontWeight.SemiBold,
                    )
                    Box(
                        modifier = Modifier
                            .size(48.dp)
                            .clip(CircleShape)
                            .clickable(role = Role.Button, onClick = onDismiss),
                        contentAlignment = Alignment.Center,
                    ) {
                        Icon(
                            Icons.Default.Close,
                            contentDescription = stringResource(R.string.action_close),
                            tint = EsquisseColors.StudioMutedLight,
                            modifier = Modifier.size(18.dp),
                        )
                    }
                }
                TextButton(onClick = { editMode = !editMode }, modifier = Modifier.fillMaxWidth()) {
                    Text(
                        if (editMode) stringResource(R.string.ux_quick_menu_done) else editLabel,
                        color = EsquisseColors.StudioAccent,
                    )
                }
                for (rowIdx in 0 until 2) {
                    Row(
                        horizontalArrangement = Arrangement.spacedBy(8.dp),
                        modifier = Modifier.fillMaxWidth(),
                    ) {
                        for (colIdx in 0 until 3) {
                            val idx = rowIdx * 3 + colIdx
                            val action = slots.getOrElse(idx) { defaultSlots[idx] }
                            Surface(
                                color = EsquisseColors.StudioFloatingElevated,
                                shape = RoundedCornerShape(14.dp),
                                modifier = Modifier
                                    .weight(1f)
                                    .border(1.dp, EsquisseColors.StudioBorder, RoundedCornerShape(14.dp))
                                    .combinedClickable(
                                        onClick = {
                                            if (editMode) {
                                                editingSlotIndex = idx
                                            } else {
                                                onDismiss()
                                                onAction(action)
                                            }
                                        },
                                        onLongClickLabel = editLabel,
                                        onLongClick = { editingSlotIndex = idx },
                                        role = Role.Button,
                                    ),
                            ) {
                                Column(
                                    horizontalAlignment = Alignment.CenterHorizontally,
                                    verticalArrangement = Arrangement.spacedBy(4.dp),
                                    modifier = Modifier.padding(vertical = 10.dp, horizontal = 4.dp),
                                ) {
                                    Icon(
                                        quickMenuIcon(action),
                                        contentDescription = null,
                                        tint = EsquisseColors.StudioAccent,
                                        modifier = Modifier.size(20.dp),
                                    )
                                    Text(
                                        stringResource(quickMenuLabelRes(action)),
                                        color = EsquisseColors.StudioPaperDefault,
                                        fontSize = 11.sp,
                                        maxLines = 2,
                                        textAlign = TextAlign.Center,
                                        overflow = TextOverflow.Ellipsis,
                                    )
                                }
                            }
                        }
                    }
                }
                if (showHint) {
                    Text(
                        stringResource(R.string.quick_menu_hint),
                        color = EsquisseColors.StudioMutedLight,
                        fontSize = 11.sp,
                    )
                }
            }
        }
    }

    if (editingSlotIndex in defaultSlots.indices) {
        AlertDialog(
            onDismissRequest = { editingSlotIndex = -1 },
            containerColor = EsquisseColors.StudioFloatingBg,
            title = {
                Text(
                    stringResource(R.string.quick_menu_pick_action),
                    color = EsquisseColors.StudioPaperDefault,
                    fontSize = 15.sp,
                    fontWeight = FontWeight.SemiBold,
                )
            },
            text = {
                val currentAction = slots.getOrElse(editingSlotIndex) { defaultSlots[editingSlotIndex] }
                Column(
                    verticalArrangement = Arrangement.spacedBy(4.dp),
                    modifier = Modifier
                        .fillMaxWidth()
                        .verticalScroll(rememberScrollState())
                        .selectableGroup(),
                ) {
                    QuickMenuAction.entries.forEach { candidate ->
                        val selected = currentAction == candidate
                        Text(
                            text = stringResource(quickMenuLabelRes(candidate)),
                            color = if (selected) EsquisseColors.StudioAccent else EsquisseColors.StudioPaperDefault,
                            fontWeight = if (selected) FontWeight.SemiBold else FontWeight.Normal,
                            modifier = Modifier
                                .fillMaxWidth()
                                .heightIn(min = 48.dp)
                                .selectable(selected = selected, role = Role.RadioButton) {
                                    val updated = defaultSlots.indices.map { index ->
                                        if (index == editingSlotIndex) candidate else slots.getOrElse(index) { defaultSlots[index] }
                                    }
                                    editingSlotIndex = -1
                                    onSlotsChange(updated)
                                }
                                .padding(horizontal = 12.dp, vertical = 10.dp),
                        )
                    }
                }
            },
            confirmButton = {
                TextButton(onClick = { editingSlotIndex = -1 }) {
                    Text(stringResource(R.string.action_close), color = EsquisseColors.StudioAccent)
                }
            },
        )
    }
}

internal fun quickMenuIcon(action: QuickMenuAction): ImageVector = when (action) {
    QuickMenuAction.UNDO -> Icons.AutoMirrored.Filled.Undo
    QuickMenuAction.REDO -> Icons.AutoMirrored.Filled.Redo
    QuickMenuAction.MIRROR -> Icons.Default.Flip
    QuickMenuAction.GRAYSCALE -> Icons.Default.Palette
    QuickMenuAction.ERASER -> Icons.Default.AutoFixNormal
    QuickMenuAction.EYEDROPPER -> Icons.Default.Colorize
    QuickMenuAction.SELECTION -> Icons.Default.Gesture
    QuickMenuAction.NEW_LAYER -> Icons.Default.Add
    QuickMenuAction.RESET_VIEW -> Icons.Default.CenterFocusStrong
    QuickMenuAction.CLEAR_LAYER -> Icons.Default.DeleteSweep
    QuickMenuAction.TOOLS_MENU -> Icons.Default.Apps
    QuickMenuAction.HISTORY -> Icons.Default.History
    QuickMenuAction.VARIANTS -> Icons.Default.AccountTree
    QuickMenuAction.SAVE -> Icons.Default.Save
    QuickMenuAction.LOCK_LAYER -> Icons.Default.Lock
    QuickMenuAction.QUICK_MENU -> Icons.Default.Dashboard
    QuickMenuAction.LAYERS -> Icons.Default.Layers
    QuickMenuAction.BRUSHES -> Icons.Default.Palette
    QuickMenuAction.FULLSCREEN -> Icons.Default.CenterFocusStrong
    QuickMenuAction.LASSO_FILL -> Icons.Default.FormatColorFill
    QuickMenuAction.LASSO_ERASE -> Icons.Default.AutoFixNormal
}

internal fun quickMenuLabelRes(action: QuickMenuAction): Int = when (action) {
    QuickMenuAction.UNDO -> R.string.action_undo
    QuickMenuAction.REDO -> R.string.action_redo
    QuickMenuAction.MIRROR -> R.string.guides_mirror_short
    QuickMenuAction.GRAYSCALE -> R.string.guides_grayscale_short
    QuickMenuAction.ERASER -> R.string.tool_eraser
    QuickMenuAction.EYEDROPPER -> R.string.picker_loupe_cd
    QuickMenuAction.SELECTION -> R.string.sel_start
    QuickMenuAction.NEW_LAYER -> R.string.layer_add
    QuickMenuAction.RESET_VIEW -> R.string.action_reset_view_short
    QuickMenuAction.CLEAR_LAYER -> R.string.layer_clear
    QuickMenuAction.TOOLS_MENU -> R.string.tools_menu_title
    QuickMenuAction.HISTORY -> R.string.history_short
    QuickMenuAction.VARIANTS -> R.string.variants_title
    QuickMenuAction.SAVE -> R.string.action_save
    QuickMenuAction.LOCK_LAYER -> R.string.layer_lock
    QuickMenuAction.QUICK_MENU -> R.string.quick_menu_title
    QuickMenuAction.LAYERS -> R.string.atelier_tab_layers
    QuickMenuAction.BRUSHES -> R.string.tool_brushes_menu
    QuickMenuAction.FULLSCREEN -> R.string.ux_plaisir_fullscreen_enter
    QuickMenuAction.LASSO_FILL -> R.string.ux_plaisir_lasso_fill
    QuickMenuAction.LASSO_ERASE -> R.string.ux_lasso_erase_tool
}
