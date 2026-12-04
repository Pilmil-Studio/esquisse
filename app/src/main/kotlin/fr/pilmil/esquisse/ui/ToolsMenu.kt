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
import androidx.compose.foundation.layout.width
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
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import fr.pilmil.esquisse.R

/** Un outil du menu Outils : icône, nom, phrase d'explication, état actif. */
class ToolEntry(
    val icon: ImageVector,
    val label: Int,
    val description: Int,
    val active: Boolean,
    val onClick: () -> Unit,
)

/** Section du menu Outils (Dessiner, Guider, Revoir…). */
class ToolSection(val title: Int, val tools: List<ToolEntry>)

/**
 * Menu Outils (retour d'essai : « avoir un menu outil » ; « option/action pas au même endroit ») : tous les outils au
 * même endroit, rangés par intention, chacun avec une phrase qui dit ce qu'il fait. L'Atelier garde leurs réglages
 * détaillés.
 */
@Composable
fun ToolsMenu(
    sections: List<ToolSection>,
    onQuickMenu: () -> Unit,
    onClose: () -> Unit,
    modifier: Modifier = Modifier,
) {
    val shape = RoundedCornerShape(20.dp)
    Surface(
        color = EsquisseColors.StudioFloatingBg,
        shape = shape,
        tonalElevation = 6.dp,
        modifier = modifier
            .width(360.dp)
            .border(1.dp, EsquisseColors.StudioBorder, shape),
    ) {
        Column(
            verticalArrangement = Arrangement.spacedBy(8.dp),
            modifier = Modifier
                .padding(12.dp)
                .heightIn(max = 520.dp)
                .verticalScroll(rememberScrollState()),
        ) {
            Row(
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.spacedBy(4.dp),
            ) {
                Text(
                    stringResource(R.string.tools_menu_title),
                    color = EsquisseColors.StudioPaperDefault,
                    fontSize = 15.sp,
                    fontWeight = FontWeight.SemiBold,
                    modifier = Modifier.weight(1f),
                )
                AtelierChip(stringResource(R.string.quick_menu_title), false, onClick = onQuickMenu)
                AtelierChip(stringResource(R.string.action_close), false, onClick = onClose)
            }
            sections.forEach { section ->
                Text(
                    stringResource(section.title),
                    color = EsquisseColors.StudioMutedLight,
                    fontSize = 11.sp,
                    fontWeight = FontWeight.SemiBold,
                    modifier = Modifier.padding(top = 4.dp),
                )
                section.tools.chunked(2).forEach { pair ->
                    Row(horizontalArrangement = Arrangement.spacedBy(8.dp), modifier = Modifier.fillMaxWidth()) {
                        pair.forEach { tool -> ToolCard(tool, Modifier.weight(1f)) }
                        if (pair.size == 1) Spacer(Modifier.weight(1f))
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
    Column(
        verticalArrangement = Arrangement.spacedBy(4.dp),
        modifier = modifier
            .graphicsLayer {
                scaleX = scale
                scaleY = scale
            }
            .heightIn(min = 76.dp)
            .clip(shape)
            .background(if (tool.active) Color(0x33FFD580) else EsquisseColors.StudioFloatingElevated)
            .border(if (tool.active) 1.dp else 0.dp, if (tool.active) EsquisseColors.StudioAccent else Color.Transparent, shape)
            .clickable(interactionSource = interaction, indication = null, role = Role.Button, onClick = tool.onClick)
            .padding(10.dp),
    ) {
        Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            Icon(
                tool.icon,
                contentDescription = null,
                tint = if (tool.active) EsquisseColors.StudioAccent else EsquisseColors.StudioPaperDefault,
                modifier = Modifier.size(20.dp),
            )
            Text(
                stringResource(tool.label),
                color = if (tool.active) EsquisseColors.StudioAccent else EsquisseColors.StudioPaperDefault,
                fontSize = 13.sp,
                fontWeight = FontWeight.Medium,
                maxLines = 1,
            )
        }
        Text(stringResource(tool.description), color = EsquisseColors.StudioMutedLight, fontSize = 11.sp, lineHeight = 14.sp)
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
                            .clickable { onPick(e) }
                            .heightIn(min = 44.dp)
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
