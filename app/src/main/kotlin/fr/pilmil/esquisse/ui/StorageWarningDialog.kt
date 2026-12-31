package fr.pilmil.esquisse.ui

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.export.StorageCheckResult
import fr.pilmil.esquisse.export.StorageCheckStatus

private val STORAGE_SHAPE = RoundedCornerShape(4.dp)
private const val BYTES_PER_MIB = 1024L * 1024L

@Composable
fun StorageWarningDialog(
    check: StorageCheckResult,
    onContinue: () -> Unit,
    onChooseOtherLocation: () -> Unit,
    onDismiss: () -> Unit,
) {
    val colors = MaterialTheme.colorScheme
    val requiredMb = ((check.requiredBytes + BYTES_PER_MIB - 1) / BYTES_PER_MIB).coerceAtLeast(1L)
    val availableMb = check.availableBytes?.let { (it / BYTES_PER_MIB).coerceAtLeast(0L) }

    AlertDialog(
        onDismissRequest = onDismiss,
        shape = STORAGE_SHAPE,
        tonalElevation = 0.dp,
        containerColor = colors.surface,
        title = {
            Text(
                text = stringResource(R.string.ux_stockage_title),
                color = colors.onSurface,
                fontFamily = FontFamily.Serif,
                fontSize = 18.sp,
                fontWeight = FontWeight.SemiBold,
            )
        },
        text = {
            Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
                val message = if (check.status == StorageCheckStatus.INSUFFICIENT && availableMb != null) {
                    stringResource(R.string.ux_stockage_insufficient, availableMb, requiredMb)
                } else {
                    stringResource(R.string.ux_stockage_unavailable, requiredMb)
                }
                Text(text = message, color = colors.onSurfaceVariant, fontSize = 14.sp)
            }
        },
        confirmButton = {
            Button(
                onClick = onChooseOtherLocation,
                shape = STORAGE_SHAPE,
                elevation = ButtonDefaults.buttonElevation(0.dp, 0.dp, 0.dp, 0.dp, 0.dp),
            ) {
                Text(stringResource(R.string.ux_stockage_choose_other))
            }
        },
        dismissButton = {
            TextButton(onClick = onContinue) {
                Text(stringResource(R.string.ux_stockage_continue))
            }
            TextButton(onClick = onDismiss) {
                Text(stringResource(R.string.action_cancel))
            }
        },
    )
}
