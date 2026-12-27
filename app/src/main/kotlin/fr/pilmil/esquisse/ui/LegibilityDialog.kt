package fr.pilmil.esquisse.ui

import android.graphics.Bitmap
import androidx.compose.foundation.Image
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.produceState
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.unit.dp
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.color.ColorVision
import fr.pilmil.esquisse.color.LegibilitySample
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext

@Composable
internal fun LegibilityDialog(bitmap: Bitmap, onClose: () -> Unit) {
    var sample by remember(bitmap) { mutableStateOf<LegibilitySample?>(null) }
    var palette by remember(bitmap) { mutableStateOf(IntArray(0)) }
    var vision by remember { mutableStateOf<ColorVision?>(null) }
    LaunchedEffect(bitmap) {
        val result = withContext(Dispatchers.Default) {
            val pixels = IntArray(bitmap.width * bitmap.height)
            bitmap.getPixels(pixels, 0, bitmap.width, 0, 0, bitmap.width, bitmap.height)
            LegibilitySample.fromArgb(pixels, bitmap.width)
        }
        palette = result.palette
        sample = result
    }
    val result by produceState<Pair<Bitmap, List<fr.pilmil.esquisse.color.PaletteBoundary>>?>(null, sample, palette, vision) {
        val current = sample ?: return@produceState
        value = withContext(Dispatchers.Default) {
            Bitmap.createBitmap(current.render(palette, vision), current.width, current.height, Bitmap.Config.ARGB_8888) to
                current.warnings(palette, vision, 1.5)
        }
    }

    AlertDialog(
        onDismissRequest = onClose,
        shape = RoundedCornerShape(4.dp),
        tonalElevation = 0.dp,
        title = { Text(stringResource(R.string.legibility_title)) },
        text = {
            Column(Modifier.verticalScroll(rememberScrollState())) {
                result?.let { (preview, warnings) ->
                    Image(preview.asImageBitmap(), null, Modifier.fillMaxWidth())
                    Text(stringResource(R.string.legibility_sample, warnings.size))
                    warnings.firstOrNull()?.let { warning ->
                        TextButton(onClick = {
                            palette = palette.copyOf().apply {
                                this[warning.second] = if (this[warning.second] == -1) 0xFF000000.toInt() else -1
                            }
                        }) { Text(stringResource(R.string.legibility_trial)) }
                    }
                }
                (listOf(null) + ColorVision.entries).forEach { mode ->
                    TextButton(onClick = { vision = mode }, enabled = vision != mode) {
                        Text(stringResource(when (mode) {
                            null -> R.string.legibility_normal
                            ColorVision.PROTANOPIA -> R.string.legibility_protanopia
                            ColorVision.DEUTERANOPIA -> R.string.legibility_deuteranopia
                            ColorVision.TRITANOPIA -> R.string.legibility_tritanopia
                        }))
                    }
                }
                TextButton(onClick = { sample?.let { palette = it.palette } }) {
                    Text(stringResource(R.string.persp_reset))
                }
            }
        },
        confirmButton = { TextButton(onClick = onClose) { Text(stringResource(R.string.action_close)) } },
    )
}
