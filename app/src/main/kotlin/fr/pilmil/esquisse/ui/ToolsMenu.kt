package fr.pilmil.esquisse.ui

import androidx.compose.animation.core.animateFloatAsState
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.interaction.MutableInteractionSource
import androidx.compose.foundation.interaction.collectIsPressedAsState
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Icon
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.remember
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.graphicsLayer
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.heading
import androidx.compose.ui.semantics.selected
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.atelier.WorkspaceMode
import fr.pilmil.esquisse.ui.workspace.WorkspaceTool

class ToolEntry(
    val tool: WorkspaceTool,
    val icon: ImageVector,
    val label: Int,
    val active: Boolean,
    val supportingText: Int? = null,
    val onClick: () -> Unit,
)

/** Section du menu Outils (Dessiner, Guider, Revoir…). */
class ToolSection(val title: Int, val tools: List<ToolEntry>)

/** Garde ce que [mode] propose selon [WorkspaceTool] ; une section vidée disparaît. */
internal fun List<ToolSection>.availableIn(mode: WorkspaceMode): List<ToolSection> =
    map { section -> ToolSection(section.title, section.tools.filter { it.tool.availableIn(mode) }) }
        .filter { it.tools.isNotEmpty() }

@Composable
fun ToolsMenu(
    sections: List<ToolSection>,
    onQuickMenu: () -> Unit,
    onClose: () -> Unit,
    modifier: Modifier = Modifier,
) {
    val shape = RoundedCornerShape(20.dp)
    val columns = if (largeText()) 1 else 2
    Surface(
        color = EsquisseColors.StudioFloatingBg,
        shape = shape,
        tonalElevation = 6.dp,
        modifier = modifier.studioPanel(360.dp, shape),
    ) {
        Column(
            verticalArrangement = Arrangement.spacedBy(8.dp),
            modifier = Modifier
                .padding(12.dp)
                .studioPanelHeight(520.dp)
                .verticalScroll(rememberScrollState()),
        ) {
            // Dans la feuille basse, le titre et la fermeture sont déjà dans son en-tête.
            if (!LocalPanelInSheet.current) {
                Row(
                    verticalAlignment = Alignment.CenterVertically,
                    horizontalArrangement = Arrangement.spacedBy(4.dp),
                ) {
                    Text(
                        stringResource(R.string.tools_menu_title),
                        color = EsquisseColors.StudioPaperDefault,
                        fontSize = 15.sp,
                        fontWeight = FontWeight.SemiBold,
                        modifier = Modifier.weight(1f).semantics { heading() },
                    )
                    AtelierChip(stringResource(R.string.quick_menu_title), false, onClick = onQuickMenu)
                    AtelierChip(stringResource(R.string.action_close), false, onClick = onClose)
                }
            }
            sections.forEach { section ->
                Text(
                    stringResource(section.title),
                    color = EsquisseColors.StudioMutedLight,
                    fontSize = 12.sp,
                    fontWeight = FontWeight.SemiBold,
                    modifier = Modifier.padding(top = 4.dp).semantics { heading() },
                )
                section.tools.chunked(columns).forEach { pair ->
                    Row(horizontalArrangement = Arrangement.spacedBy(8.dp), modifier = Modifier.fillMaxWidth()) {
                        pair.forEach { tool -> ToolCard(tool, Modifier.weight(1f)) }
                        if (pair.size < columns) Spacer(Modifier.weight(1f))
                    }
                }
            }
        }
    }
}

@Composable
private fun ToolCard(tool: ToolEntry, modifier: Modifier) {
    val shape = RoundedCornerShape(14.dp)
    val interaction = remember { MutableInteractionSource() }
    val pressed by interaction.collectIsPressedAsState()
    // Retour visuel : la carte s'enfonce légèrement sous le doigt.
    val scale by animateFloatAsState(if (pressed) 0.95f else 1f, label = "toolPress")
    Row(
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(8.dp),
        modifier = modifier
            .graphicsLayer {
                scaleX = scale
                scaleY = scale
            }
            .heightIn(min = 48.dp)
            .clip(shape)
            .background(if (tool.active) EsquisseColors.StudioSelectedBg else EsquisseColors.StudioFloatingElevated)
            .border(if (tool.active) 1.dp else 0.dp, if (tool.active) EsquisseColors.StudioAccent else Color.Transparent, shape)
            .semantics { selected = tool.active }
            .clickable(interactionSource = interaction, indication = null, role = Role.Button, onClick = tool.onClick)
            .padding(10.dp),
    ) {
        Icon(
            tool.icon,
            contentDescription = null,
            tint = if (tool.active) EsquisseColors.StudioAccent else EsquisseColors.StudioPaperDefault,
            modifier = Modifier.size(20.dp),
        )
        Column {
            Text(
                stringResource(tool.label),
                color = if (tool.active) EsquisseColors.StudioAccent else EsquisseColors.StudioPaperDefault,
                fontSize = 13.sp,
                fontWeight = FontWeight.Medium,
            )
            tool.supportingText?.let { text ->
                Text(
                    stringResource(text),
                    color = EsquisseColors.StudioMutedLight,
                    fontSize = 11.sp,
                    lineHeight = 14.sp,
                )
            }
        }
    }
}

/** Choix du feuillet à décalquer : les autres feuillets du carnet, variantes comprises. */
@Composable
fun TracePickerDialog(
    sheets: List<fr.pilmil.esquisse.library.FeuilletEntry>,
    onPick: (fr.pilmil.esquisse.library.FeuilletEntry) -> Unit,
    onDismiss: () -> Unit,
) {
    androidx.compose.material3.AlertDialog(
        onDismissRequest = onDismiss,
        title = { Text(stringResource(R.string.trace_pick_title)) },
        text = {
            Column(
                verticalArrangement = Arrangement.spacedBy(6.dp),
                modifier = Modifier.heightIn(max = 420.dp).verticalScroll(rememberScrollState()),
            ) {
                Text(stringResource(R.string.trace_pick_explain), fontSize = 13.sp)
                if (sheets.isEmpty()) {
                    Text(stringResource(R.string.trace_pick_empty), fontSize = 13.sp)
                }
                sheets.forEach { e ->
                    Text(
                        e.meta.branchName?.let { "${e.meta.title} · $it" } ?: e.meta.title,
                        fontSize = 14.sp,
                        modifier = Modifier
                            .fillMaxWidth()
                            .clip(RoundedCornerShape(8.dp))
                            .clickable(role = Role.Button) { onPick(e) }
                            .heightIn(min = 48.dp)
                            .padding(vertical = 12.dp, horizontal = 8.dp),
                    )
                }
            }
        },
        confirmButton = {
            androidx.compose.material3.TextButton(onClick = onDismiss) { Text(stringResource(R.string.action_cancel)) }
        },
    )
}
