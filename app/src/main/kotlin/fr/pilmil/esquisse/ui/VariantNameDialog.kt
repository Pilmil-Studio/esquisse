package fr.pilmil.esquisse.ui

import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.material3.TextField
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.res.stringResource
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.atelier.AtelierController
import fr.pilmil.esquisse.atelier.MAX_VARIANT_NAME
import kotlinx.coroutines.CoroutineScope

/** Nom demandé à la création d'une variante, depuis le panneau comme depuis la frise. */
@Composable
internal fun VariantNameDialog(controller: AtelierController, scope: CoroutineScope) {
    val step = controller.variantNameStep ?: return
    var name by remember(step) { mutableStateOf("") }
    AlertDialog(
        onDismissRequest = { controller.variantNameStep = null },
        title = { Text(stringResource(R.string.variant_name_title)) },
        text = {
            TextField(
                value = name,
                onValueChange = { name = it.take(MAX_VARIANT_NAME) },
                singleLine = true,
                label = { Text(stringResource(R.string.variant_name_label)) },
            )
        },
        confirmButton = {
            TextButton(onClick = {
                controller.variantNameStep = null
                controller.createVariant(step, name, scope)
            }) { Text(stringResource(R.string.variant_name_create)) }
        },
        dismissButton = {
            TextButton(onClick = { controller.variantNameStep = null }) { Text(stringResource(R.string.action_cancel)) }
        },
    )
}
