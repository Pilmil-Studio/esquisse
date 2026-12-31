package fr.pilmil.esquisse.ui

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.res.pluralStringResource
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.heading
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.em
import androidx.compose.ui.unit.sp
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.library.SheetTemplate
import fr.pilmil.esquisse.library.SheetTemplateStore
import fr.pilmil.esquisse.library.TemplateLimit
import java.util.Locale
import kotlin.math.roundToInt

private val TEMPLATE_SHAPE = RoundedCornerShape(4.dp)

/**
 * Gabarits personnels : enregistrer le feuillet courant, appliquer ou supprimer un gabarit.
 * Le panneau ne touche pas au stockage ; [limitFor] signale les gabarits que l'appareil ne peut pas créer.
 */
@Composable
fun SheetTemplatesPanel(
    templates: List<SheetTemplate>,
    onSave: (name: String) -> Unit,
    onApply: (SheetTemplate) -> Unit,
    onDelete: (SheetTemplate) -> Unit,
    modifier: Modifier = Modifier,
    limitFor: (SheetTemplate) -> TemplateLimit? = { null },
) {
    val colors = MaterialTheme.colorScheme
    var pendingDelete by remember { mutableStateOf<SheetTemplate?>(null) }

    Column(modifier = modifier.fillMaxWidth()) {
        Text(
            text = stringResource(R.string.ux_gabarits_title).uppercase(Locale.getDefault()),
            color = colors.onSurfaceVariant,
            fontFamily = FontFamily.Monospace,
            fontSize = 11.sp,
            letterSpacing = 0.08.em,
            modifier = Modifier.padding(bottom = 8.dp).semantics { heading() },
        )
        SaveTemplateForm(onSave)
        HorizontalDivider(thickness = 1.dp, color = colors.outlineVariant)
        if (templates.isEmpty()) {
            Text(
                text = stringResource(R.string.ux_gabarits_empty),
                color = colors.onSurfaceVariant,
                fontSize = 13.sp,
                modifier = Modifier.padding(vertical = 12.dp),
            )
        }
        templates.forEach { template ->
            TemplateRow(
                template = template,
                limit = limitFor(template),
                onApply = { onApply(template) },
                onDelete = { pendingDelete = template },
            )
            HorizontalDivider(thickness = 1.dp, color = colors.outlineVariant)
        }
    }

    pendingDelete?.let { template ->
        DeleteTemplateDialog(
            name = template.name,
            onConfirm = {
                pendingDelete = null
                onDelete(template)
            },
            onDismiss = { pendingDelete = null },
        )
    }
}

@Composable
private fun SaveTemplateForm(onSave: (String) -> Unit) {
    var name by rememberSaveable { mutableStateOf("") }
    Column(
        verticalArrangement = Arrangement.spacedBy(8.dp),
        modifier = Modifier.fillMaxWidth().padding(bottom = 12.dp),
    ) {
        OutlinedTextField(
            value = name,
            onValueChange = { name = it.take(SheetTemplateStore.MAX_NAME_LENGTH) },
            label = { Text(stringResource(R.string.ux_gabarits_name)) },
            singleLine = true,
            shape = TEMPLATE_SHAPE,
            modifier = Modifier.fillMaxWidth(),
        )
        Button(
            onClick = {
                onSave(SheetTemplateStore.cleanName(name))
                name = ""
            },
            enabled = name.isNotBlank(),
            shape = TEMPLATE_SHAPE,
            elevation = ButtonDefaults.buttonElevation(0.dp, 0.dp, 0.dp, 0.dp, 0.dp),
            modifier = Modifier.heightIn(min = 48.dp),
        ) {
            Text(stringResource(R.string.ux_gabarits_save))
        }
    }
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
private fun TemplateRow(
    template: SheetTemplate,
    limit: TemplateLimit?,
    onApply: () -> Unit,
    onDelete: () -> Unit,
) {
    val colors = MaterialTheme.colorScheme
    val applyDescription = stringResource(R.string.ux_gabarits_apply_cd, template.name)
    val deleteDescription = stringResource(R.string.ux_gabarits_delete_cd, template.name)
    Column(
        verticalArrangement = Arrangement.spacedBy(4.dp),
        modifier = Modifier.fillMaxWidth().padding(vertical = 8.dp),
    ) {
        Text(text = template.name, color = colors.onSurface, fontSize = 15.sp)
        Text(
            text = dimensionsLabel(template),
            color = colors.onSurfaceVariant,
            fontFamily = FontFamily.Monospace,
            fontSize = 12.sp,
        )
        Text(
            text = pluralStringResource(R.plurals.ux_gabarits_layers, template.layers.size, template.layers.size),
            color = colors.onSurfaceVariant,
            fontFamily = FontFamily.Monospace,
            fontSize = 12.sp,
        )
        if (limit != null) {
            val reason = when (limit) {
                TemplateLimit.CANVAS -> R.string.ux_gabarits_limit_canvas
                TemplateLimit.LAYERS -> R.string.ux_gabarits_limit_layers
            }
            Text(text = stringResource(reason), color = colors.error, fontSize = 12.sp)
        }
        FlowRow(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            TextButton(
                onClick = onApply,
                enabled = limit == null,
                shape = TEMPLATE_SHAPE,
                modifier = Modifier.heightIn(min = 48.dp).semantics { contentDescription = applyDescription },
            ) {
                Text(stringResource(R.string.ux_gabarits_apply))
            }
            TextButton(
                onClick = onDelete,
                shape = TEMPLATE_SHAPE,
                modifier = Modifier.heightIn(min = 48.dp).semantics { contentDescription = deleteDescription },
            ) {
                Text(stringResource(R.string.ux_gabarits_delete), color = colors.onSurface)
            }
        }
    }
}

@Composable
private fun DeleteTemplateDialog(name: String, onConfirm: () -> Unit, onDismiss: () -> Unit) {
    AlertDialog(
        onDismissRequest = onDismiss,
        shape = TEMPLATE_SHAPE,
        tonalElevation = 0.dp,
        title = { Text(stringResource(R.string.ux_gabarits_delete_title), fontFamily = FontFamily.Serif) },
        text = { Text(name) },
        confirmButton = {
            TextButton(onClick = onConfirm, shape = TEMPLATE_SHAPE) {
                Text(stringResource(R.string.ux_gabarits_delete))
            }
        },
        dismissButton = {
            TextButton(onClick = onDismiss, shape = TEMPLATE_SHAPE) {
                Text(stringResource(R.string.ux_gabarits_cancel))
            }
        },
    )
}

private fun dimensionsLabel(template: SheetTemplate): String {
    val pixels = "${template.widthPx} × ${template.heightPx} px"
    val paper = template.physicalPaper ?: return pixels
    return "$pixels · ${paper.widthMm.roundToInt()} × ${paper.heightMm.roundToInt()} mm · ${paper.dpi} dpi"
}
