package fr.pilmil.esquisse.ui

import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.material3.TextField
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.unit.dp
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.atelier.RasterTransform
import kotlin.math.roundToInt

@Composable
internal fun RasterTransformDialog(
    matrix: FloatArray,
    canvasWidth: Int,
    canvasHeight: Int,
    onDismiss: () -> Unit,
    onSave: (FloatArray) -> Unit,
) {
    val initial = remember(matrix) { RasterTransform.fromMatrix(matrix, canvasWidth, canvasHeight) }
    var x by remember(matrix) { mutableStateOf(shown(initial.x)) }
    var y by remember(matrix) { mutableStateOf(shown(initial.y)) }
    var angle by remember(matrix) { mutableStateOf(shown(initial.degrees)) }
    var scale by remember(matrix) { mutableStateOf(shown(initial.percent)) }
    val tx = x.replace(',', '.').toFloatOrNull()?.takeIf { it.isFinite() }
    val ty = y.replace(',', '.').toFloatOrNull()?.takeIf { it.isFinite() }
    val degrees = angle.replace(',', '.').toFloatOrNull()?.takeIf { it.isFinite() }
    val percent = scale.replace(',', '.').toFloatOrNull()?.takeIf { it / 100f in (1f / 256f)..256f }

    AlertDialog(
        onDismissRequest = onDismiss,
        shape = RoundedCornerShape(4.dp),
        tonalElevation = 0.dp,
        title = { Text(stringResource(R.string.sel_transform)) },
        text = {
            Column(Modifier.verticalScroll(rememberScrollState())) {
                TextField(x, { x = it.take(20) }, label = { Text("X (px)") }, singleLine = true)
                TextField(y, { y = it.take(20) }, label = { Text("Y (px)") }, singleLine = true)
                TextField(angle, { angle = it.take(20) }, label = { Text(stringResource(R.string.transform_rotation)) }, singleLine = true)
                TextField(scale, { scale = it.take(20) }, label = { Text(stringResource(R.string.transform_scale)) }, singleLine = true)
            }
        },
        confirmButton = {
            TextButton(
                enabled = tx != null && ty != null && degrees != null && percent != null,
                onClick = {
                    if (tx != null && ty != null && degrees != null && percent != null) {
                        onSave(RasterTransform(tx, ty, degrees, percent).toMatrix(canvasWidth, canvasHeight))
                    }
                },
            ) { Text(stringResource(R.string.action_save)) }
        },
        dismissButton = { TextButton(onClick = onDismiss) { Text(stringResource(R.string.action_cancel)) } },
    )
}

private fun shown(value: Float): String = ((value * 100f).roundToInt() / 100f).toString()
