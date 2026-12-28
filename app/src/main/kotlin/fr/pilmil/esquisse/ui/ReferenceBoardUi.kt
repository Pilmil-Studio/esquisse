package fr.pilmil.esquisse.ui

import android.graphics.Bitmap
import android.icu.text.MeasureFormat
import android.net.Uri
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.Image
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.aspectRatio
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.MutableIntState
import androidx.compose.runtime.MutableState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.produceState
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.platform.LocalConfiguration
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.heading
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.unit.dp
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.reference.ReferenceBoard
import fr.pilmil.esquisse.reference.ReferenceImageStore
import fr.pilmil.esquisse.reference.ReferenceState
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import java.io.File

/** Change l'état de la fenêtre ; une autre image affichée fait recharger son aperçu. */
internal fun applyReference(
    next: ReferenceState,
    state: MutableState<ReferenceState?>,
    bitmap: MutableState<Bitmap?>,
    revision: MutableIntState,
    persist: (ReferenceState?) -> Unit,
) {
    if (state.value?.activeFile != next.activeFile) {
        bitmap.value = null
        revision.intValue++
    }
    state.value = next
    persist(next)
}

/**
 * Sélecteur d'images de la planche, copiées une par une dans le feuillet. Planche pleine : une image choisie seule
 * remplace celle affichée, les autres sont laissées. Renvoie l'action qui l'ouvre.
 */
@Composable
internal fun rememberReferenceImporter(
    feuilletDir: File,
    state: MutableState<ReferenceState?>,
    bitmap: MutableState<Bitmap?>,
    revision: MutableIntState,
    removed: MutableState<ReferenceState?>,
    newState: () -> ReferenceState,
    persist: (ReferenceState?) -> Unit,
    onMessage: (String) -> Unit,
): () -> Unit {
    val context = LocalContext.current
    val scope = rememberCoroutineScope()
    val msgError = stringResource(R.string.reference_error)
    val msgFull = stringResource(R.string.planche_full, ReferenceBoard.MAX_IMAGES)
    val launcher = rememberLauncherForActivityResult(ActivityResultContracts.OpenMultipleDocuments()) { uris: List<Uri> ->
        if (uris.isEmpty()) return@rememberLauncherForActivityResult
        scope.launch {
            var next = state.value
            var message: String? = null
            for (uri in uris) {
                val current = next
                val file = ReferenceBoard.freeFile(current?.images.orEmpty())
                    ?: current?.activeFile?.takeIf { uris.size == 1 }
                if (file == null) {
                    message = msgFull
                    break
                }
                val ok = withContext(Dispatchers.IO) { ReferenceImageStore.import(context, uri, feuilletDir, file) != null }
                if (!ok) {
                    message = msgError
                    continue
                }
                next = if (current == null) {
                    // Planche neuve : les images d'une fermeture encore annulable sont abandonnées.
                    withContext(Dispatchers.IO) { ReferenceImageStore.deleteUnused(feuilletDir, listOf(file)) }
                    newState().copy(images = listOf(file))
                } else {
                    ReferenceBoard.add(current, file)
                }
            }
            message?.let(onMessage)
            val result = next ?: return@launch
            removed.value = null
            bitmap.value = null
            revision.intValue++
            state.value = result
            persist(result)
        }
    }
    return remember(launcher) { { launcher.launch(arrayOf("image/*")) } }
}

/** Vignettes des images, décodées une à la fois à [ReferenceBoard.THUMB_SIDE] px au plus. */
@Composable
internal fun rememberReferenceThumbs(feuilletDir: File, images: List<String>, revision: Int = 0): List<Bitmap?> {
    val thumbs by produceState(emptyList<Bitmap?>(), feuilletDir, images, revision) {
        val loaded = ArrayList<Bitmap?>(images.size)
        for (name in images) {
            loaded += withContext(Dispatchers.IO) { ReferenceImageStore.load(feuilletDir, ReferenceBoard.THUMB_SIDE, name) }
            value = loaded.toList()
        }
    }
    return thumbs
}

/** Images côte à côte ; [label] donne le texte écrit sous une image (planche contact). */
@Composable
internal fun ReferenceGrid(
    thumbs: List<Bitmap?>,
    count: Int,
    onPick: (Int) -> Unit,
    modifier: Modifier = Modifier,
    label: ((Int) -> String)? = null,
) {
    val columns = if (count <= 4) 2 else 3
    Column(modifier, verticalArrangement = Arrangement.spacedBy(2.dp)) {
        List(count) { it }.chunked(columns).forEach { row ->
            Row(
                horizontalArrangement = Arrangement.spacedBy(2.dp),
                modifier = if (label == null) Modifier.weight(1f) else Modifier,
            ) {
                row.forEach { index ->
                    val description = stringResource(R.string.planche_image, index + 1)
                    Column(Modifier.weight(1f), horizontalAlignment = Alignment.CenterHorizontally) {
                        Box(
                            modifier = Modifier
                                .then(if (label == null) Modifier.fillMaxSize() else Modifier.fillMaxWidth().aspectRatio(1f))
                                .border(1.dp, MaterialTheme.colorScheme.outline)
                                .clickable(role = Role.Button) { onPick(index) }
                                .semantics { contentDescription = description },
                        ) {
                            thumbs.getOrNull(index)?.let {
                                Image(it.asImageBitmap(), null, Modifier.fillMaxSize(), contentScale = ContentScale.Fit)
                            }
                        }
                        label?.let {
                            Text(it(index), fontFamily = FontFamily.Monospace, style = MaterialTheme.typography.labelSmall)
                        }
                    }
                }
                repeat(columns - row.size) { Spacer(Modifier.weight(1f)) }
            }
        }
    }
}

/** Planche contact d'une séance : les références vues, dans l'ordre des poses. Une image touchée est rouverte. */
@Composable
internal fun ContactSheetDialog(
    feuilletDir: File,
    images: List<String>,
    secondsPerPose: Int,
    onPick: (Int) -> Unit,
    onClose: () -> Unit,
) {
    val thumbs = rememberReferenceThumbs(feuilletDir, images)
    val locale = LocalConfiguration.current.locales[0]
    val duration = remember(locale, secondsPerPose) {
        MeasureFormat.getInstance(locale, MeasureFormat.FormatWidth.NARROW).format(poseMeasure(secondsPerPose))
    }
    AlertDialog(
        onDismissRequest = onClose,
        shape = RoundedCornerShape(4.dp),
        tonalElevation = 0.dp,
        title = { Text(stringResource(R.string.planche_contact), modifier = Modifier.semantics { heading() }) },
        text = {
            ReferenceGrid(
                thumbs = thumbs,
                count = images.size,
                onPick = onPick,
                modifier = Modifier.widthIn(max = 460.dp).verticalScroll(rememberScrollState()).padding(top = 4.dp),
                label = { "${it + 1} · $duration" },
            )
        },
        confirmButton = { TextButton(onClick = onClose) { Text(stringResource(R.string.action_close)) } },
    )
}
