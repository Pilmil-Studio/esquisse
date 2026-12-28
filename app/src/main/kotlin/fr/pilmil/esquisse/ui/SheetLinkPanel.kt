package fr.pilmil.esquisse.ui

import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.em
import androidx.compose.ui.unit.sp
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.atelier.AtelierController
import fr.pilmil.esquisse.atelier.LayerSheetLink
import fr.pilmil.esquisse.engine.LinkableLayer
import fr.pilmil.esquisse.library.FeuilletEntry

private val LINK_SHAPE = RoundedCornerShape(4.dp)

@Composable
internal fun sheetLinkLabel(link: LayerSheetLink): String =
    if (link.readable) {
        stringResource(R.string.sheet_link_label, link.sheetTitle)
    } else {
        stringResource(R.string.sheet_link_missing)
    }.uppercase()

@Composable
internal fun SheetLinkLabel(label: String) {
    Text(
        label,
        color = EsquisseColors.StudioMutedLight,
        fontFamily = FontFamily.Monospace,
        fontSize = 11.sp,
        letterSpacing = 0.08.em,
    )
}

@Composable
private fun LinkButton(label: String, onClick: () -> Unit) {
    TextButton(onClick = onClick, shape = LINK_SHAPE, modifier = Modifier.heightIn(min = 48.dp)) { Text(label) }
}

/** Détachement d'un calque lié ; sans source lisible, le moteur ne peut pas en recopier les pixels. */
@Composable
internal fun SheetLinkDetails(controller: AtelierController, layerId: Int) {
    val link = controller.sheetLinks[layerId] ?: return
    SheetLinkLabel(sheetLinkLabel(link))
    if (link.readable) {
        LinkButton(stringResource(R.string.sheet_link_detach)) { controller.detachSheetLink(layerId) }
    }
}

/** Action « Lier » : un autre feuillet du carnet, puis l'un de ses calques. */
@Composable
internal fun SheetLinkAction(controller: AtelierController) {
    var open by remember { mutableStateOf(false) }
    AtelierChip(stringResource(R.string.sheet_link_action), false) { open = true }
    if (open) SheetLinkDialog(controller) { open = false }
}

@Composable
private fun SheetLinkDialog(controller: AtelierController, onDismiss: () -> Unit) {
    var sheets by remember { mutableStateOf<List<FeuilletEntry>?>(null) }
    var sheet by remember { mutableStateOf<FeuilletEntry?>(null) }
    var layers by remember { mutableStateOf<List<LinkableLayer>?>(null) }
    LaunchedEffect(Unit) { sheets = controller.linkableSheets() }
    LaunchedEffect(sheet) { layers = sheet?.let { controller.linkableLayers(it) } }
    val selected = sheet
    AlertDialog(
        onDismissRequest = onDismiss,
        shape = LINK_SHAPE,
        tonalElevation = 0.dp,
        title = {
            Text(stringResource(if (selected == null) R.string.sheet_link_pick_sheet else R.string.sheet_link_pick_layer))
        },
        text = {
            Column(Modifier.verticalScroll(rememberScrollState())) {
                if (selected == null) {
                    if (sheets?.isEmpty() == true) Text(stringResource(R.string.sheet_link_no_sheet))
                    sheets?.forEach { entry -> LinkRow(entry.meta.title) { sheet = entry } }
                } else {
                    if (layers?.isEmpty() == true) Text(stringResource(R.string.sheet_link_no_layer))
                    layers?.forEach { layer ->
                        LinkRow(layer.name.ifBlank { stringResource(R.string.layer_default_name, layer.rank) }) {
                            controller.addSheetLink(selected, layer.id)
                            onDismiss()
                        }
                    }
                }
            }
        },
        confirmButton = { LinkButton(stringResource(R.string.action_cancel), onDismiss) },
        dismissButton = if (selected == null) {
            null
        } else {
            {
                LinkButton(stringResource(R.string.sheet_link_back)) {
                    sheet = null
                    layers = null
                }
            }
        },
    )
}

@Composable
private fun LinkRow(label: String, onClick: () -> Unit) {
    Box(
        contentAlignment = Alignment.CenterStart,
        modifier = Modifier.fillMaxWidth().heightIn(min = 48.dp).clickable(role = Role.Button, onClick = onClick),
    ) { Text(label) }
    HorizontalDivider(thickness = 1.dp, color = EsquisseColors.StudioBorder)
}
