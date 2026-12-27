package fr.pilmil.esquisse.ui

import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.rememberScrollState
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
import fr.pilmil.esquisse.R
import kotlin.math.PI
import kotlin.math.atan2
import kotlin.math.cos
import kotlin.math.hypot
import kotlin.math.sin

@Composable
internal fun RasterTransformDialog(matrix: FloatArray, onDismiss: () -> Unit, onSave: (FloatArray) -> Unit) {
    var x by remember(matrix) { mutableStateOf(matrix[4].toString()) }
    var y by remember(matrix) { mutableStateOf(matrix[5].toString()) }
    var angle by remember(matrix) { mutableStateOf((atan2(matrix[1], matrix[0]) * 180.0 / PI).toFloat().toString()) }
    var scale by remember(matrix) { mutableStateOf((hypot(matrix[0], matrix[1]) * 100f).toString()) }
    val tx = x.replace(',', '.').toFloatOrNull()?.takeIf { it.isFinite() }
    val ty = y.replace(',', '.').toFloatOrNull()?.takeIf { it.isFinite() }
    val degrees = angle.replace(',', '.').toFloatOrNull()?.takeIf { it.isFinite() }
    val factor = scale.replace(',', '.').toFloatOrNull()?.div(100f)?.takeIf { it in (1f / 256f)..256f }

    AlertDialog(
        onDismissRequest = onDismiss,
        title = { Text(stringResource(R.string.sel_transform)) },
        text = {
            Column(Modifier.verticalScroll(rememberScrollState())) {
                TextField(x, { x = it.take(20) }, label = { Text("X (px)") }, singleLine = true)
                TextField(y, { y = it.take(20) }, label = { Text("Y (px)") }, singleLine = true)
                TextField(angle, { angle = it.take(20) }, label = { Text("θ (°)") }, singleLine = true)
                TextField(scale, { scale = it.take(20) }, label = { Text("× (%)") }, singleLine = true)
            }
        },
        confirmButton = {
            TextButton(
                enabled = tx != null && ty != null && degrees != null && factor != null,
                onClick = {
                    if (tx != null && ty != null && degrees != null && factor != null) {
                        val radians = degrees.toDouble() * PI / 180.0
                        val a = (cos(radians) * factor).toFloat()
                        val b = (sin(radians) * factor).toFloat()
                        onSave(floatArrayOf(a, b, -b, a, tx, ty))
                    }
                },
            ) { Text(stringResource(R.string.action_save)) }
        },
        dismissButton = { TextButton(onClick = onDismiss) { Text(stringResource(R.string.action_cancel)) } },
    )
}
