package fr.pilmil.esquisse.ui

import android.content.Intent
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.unit.dp
import androidx.core.content.FileProvider
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.atelier.ExportRegions
import fr.pilmil.esquisse.atelier.NotebookExportRecipe
import fr.pilmil.esquisse.atelier.NotebookExportRecipes
import fr.pilmil.esquisse.atelier.NotebookRecipeExporter
import fr.pilmil.esquisse.atelier.NotebookRecipeResult
import fr.pilmil.esquisse.atelier.RecipeZone
import fr.pilmil.esquisse.library.CarnetEntry
import java.io.File
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

@Composable
internal fun NotebookRecipeDialog(carnet: CarnetEntry, onDismiss: () -> Unit) {
    val context = LocalContext.current
    val scope = rememberCoroutineScope()
    var recipes by remember(carnet.dir) { mutableStateOf<Map<String, NotebookExportRecipe>>(emptyMap()) }
    var available by remember(carnet.dir) { mutableStateOf<List<String>>(emptyList()) }
    var selected by remember(carnet.dir) { mutableStateOf<Set<String>>(emptySet()) }
    var name by remember { mutableStateOf("") }
    var width by remember { mutableStateOf("") }
    var height by remember { mutableStateOf("") }
    var busy by remember { mutableStateOf(false) }
    var failed by remember { mutableStateOf(false) }
    var loaded by remember(carnet.dir) { mutableStateOf(false) }
    var result by remember { mutableStateOf<NotebookRecipeResult?>(null) }
    LaunchedEffect(carnet.dir) {
        runCatching {
            withContext(Dispatchers.IO) {
                NotebookExportRecipes.read(carnet.dir) to carnet.feuillets
                    .flatMap { ExportRegions.read(it.dir).keys }.distinct().sorted()
            }
        }.onSuccess { (stored, zones) ->
            recipes = stored
            available = zones
            loaded = true
        }.onFailure { failed = true }
    }

    val w = width.toIntOrNull()?.takeIf { it > 0 }
    val h = height.toIntOrNull()?.takeIf { it > 0 }
    val exportTitle = stringResource(R.string.files_export)
    AlertDialog(
        onDismissRequest = { if (!busy) onDismiss() },
        shape = RoundedCornerShape(4.dp),
        tonalElevation = 0.dp,
        title = { Text(stringResource(R.string.export_recipes)) },
        text = {
            Column(Modifier.verticalScroll(rememberScrollState())) {
                if (busy) Text(stringResource(R.string.busy_export))
                if (failed) Text(stringResource(R.string.export_recipe_error))
                recipes.forEach { (label, recipe) ->
                    TextButton(enabled = !busy, onClick = {
                        busy = true
                        failed = false
                        result = null
                        scope.launch {
                            runCatching {
                                val plan = withContext(Dispatchers.IO) { recipe.plan(carnet) }
                                val dir = File(context.cacheDir, "exports/${java.util.UUID.randomUUID()}")
                                NotebookRecipeExporter.export(plan, dir)
                            }.onSuccess { result = it }.onFailure { failed = true }
                            busy = false
                        }
                    }) { Text("$exportTitle $label") }
                }
                result?.let { exported ->
                    if (exported.missing.isNotEmpty()) {
                        Text(stringResource(R.string.export_recipe_missing))
                        exported.missing.forEach { Text("${it.sheet.meta.title} / ${it.zone}") }
                    }
                    if (exported.files.isNotEmpty()) {
                        TextButton(onClick = {
                            val authority = "${context.packageName}.fileprovider"
                            val uris = ArrayList(exported.files.map { FileProvider.getUriForFile(context, authority, it) })
                            val intent = Intent(Intent.ACTION_SEND_MULTIPLE).apply {
                                type = "image/png"
                                putParcelableArrayListExtra(Intent.EXTRA_STREAM, uris)
                                addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION)
                            }
                            context.startActivity(Intent.createChooser(intent, exportTitle))
                        }) { Text(stringResource(R.string.atelier_export_share)) }
                    }
                }
                if (loaded && available.isEmpty()) Text(stringResource(R.string.export_recipe_no_zone))
                available.forEach { zone ->
                    AtelierChip(zone, zone in selected) {
                        selected = if (zone in selected) selected - zone else selected + zone
                    }
                }
                OutlinedTextField(name, { name = it.take(80) }, label = { Text(stringResource(R.string.field_name)) }, singleLine = true)
                OutlinedTextField(width, { width = it.take(5) }, label = { Text(stringResource(R.string.format_width_px)) }, singleLine = true)
                OutlinedTextField(height, { height = it.take(5) }, label = { Text(stringResource(R.string.format_height_px)) }, singleLine = true)
            }
        },
        confirmButton = {
            TextButton(
                enabled = !busy && selected.isNotEmpty() && name.isNotBlank() && w != null && h != null,
                onClick = {
                    if (w != null && h != null) {
                        val label = name.trim()
                        val updated = recipes + (label to NotebookExportRecipe(label, selected.map { RecipeZone(it, w, h) }))
                        busy = true
                        scope.launch {
                            runCatching {
                                withContext(Dispatchers.IO) { NotebookExportRecipes.write(carnet.dir, updated) }
                            }.onSuccess { recipes = updated }.onFailure { failed = true }
                            busy = false
                        }
                    }
                },
            ) { Text(stringResource(R.string.action_save)) }
        },
        dismissButton = {
            TextButton(enabled = !busy, onClick = onDismiss) { Text(stringResource(R.string.action_cancel)) }
        },
    )
}
