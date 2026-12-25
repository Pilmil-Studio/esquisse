package fr.pilmil.esquisse.ui

import android.content.Context
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.input.PasswordVisualTransformation
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.backup.CarnetBackupException
import fr.pilmil.esquisse.backup.CarnetBackupVault
import kotlin.math.ceil

@Composable
internal fun BackupPassphraseDialog(
    onDismiss: () -> Unit,
    onConfirm: (CharArray) -> Unit,
) {
    var passphrase by remember { mutableStateOf("") }
    var confirmation by remember { mutableStateOf("") }

    DisposableEffect(Unit) {
        onDispose {
            passphrase = ""
            confirmation = ""
        }
    }

    val tooShort = passphrase.isNotEmpty() && passphrase.length < CarnetBackupVault.MIN_PASSPHRASE_LENGTH
    val mismatch = confirmation.isNotEmpty() && passphrase != confirmation
    val valid = passphrase.length >= CarnetBackupVault.MIN_PASSPHRASE_LENGTH && passphrase == confirmation

    AlertDialog(
        onDismissRequest = {
            passphrase = ""
            confirmation = ""
            onDismiss()
        },
        containerColor = EsquisseColors.StationeryBg,
        title = {
            Text(
                text = stringResource(R.string.backup_dialog_title),
                color = EsquisseColors.StationeryInk,
                fontWeight = FontWeight.SemiBold,
            )
        },
        text = {
            Column(
                verticalArrangement = Arrangement.spacedBy(10.dp),
                modifier = Modifier.widthIn(max = 420.dp),
            ) {
                Text(
                    text = stringResource(R.string.backup_dialog_desc),
                    color = EsquisseColors.StationeryMuted,
                    fontSize = 13.sp,
                )
                OutlinedTextField(
                    value = passphrase,
                    onValueChange = { passphrase = it },
                    singleLine = true,
                    visualTransformation = PasswordVisualTransformation(),
                    keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Password),
                    label = { Text(stringResource(R.string.backup_passphrase_label)) },
                    isError = tooShort,
                    supportingText = if (tooShort) {
                        { Text(stringResource(R.string.backup_passphrase_too_short)) }
                    } else {
                        null
                    },
                    modifier = Modifier.fillMaxWidth(),
                )
                OutlinedTextField(
                    value = confirmation,
                    onValueChange = { confirmation = it },
                    singleLine = true,
                    visualTransformation = PasswordVisualTransformation(),
                    keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Password),
                    label = { Text(stringResource(R.string.backup_passphrase_confirm_label)) },
                    isError = mismatch,
                    supportingText = if (mismatch) {
                        { Text(stringResource(R.string.backup_passphrase_mismatch)) }
                    } else {
                        null
                    },
                    modifier = Modifier.fillMaxWidth(),
                )
            }
        },
        confirmButton = {
            Button(
                enabled = valid,
                onClick = {
                    val chars = passphrase.toCharArray()
                    passphrase = ""
                    confirmation = ""
                    onConfirm(chars)
                },
                colors = ButtonDefaults.buttonColors(
                    containerColor = EsquisseColors.StationeryInk,
                    contentColor = EsquisseColors.StationeryBg,
                ),
            ) {
                Text(stringResource(R.string.backup_choose_destination))
            }
        },
        dismissButton = {
            TextButton(
                onClick = {
                    passphrase = ""
                    confirmation = ""
                    onDismiss()
                },
            ) {
                Text(stringResource(R.string.action_cancel), color = EsquisseColors.StationeryMuted)
            }
        },
    )
}

@Composable
internal fun RestorePassphraseDialog(
    onDismiss: () -> Unit,
    onConfirm: (CharArray) -> Unit,
) {
    var passphrase by remember { mutableStateOf("") }

    DisposableEffect(Unit) {
        onDispose {
            passphrase = ""
        }
    }

    AlertDialog(
        onDismissRequest = {
            passphrase = ""
            onDismiss()
        },
        containerColor = EsquisseColors.StationeryBg,
        title = {
            Text(
                text = stringResource(R.string.restore_dialog_title),
                color = EsquisseColors.StationeryInk,
                fontWeight = FontWeight.SemiBold,
            )
        },
        text = {
            Column(
                verticalArrangement = Arrangement.spacedBy(10.dp),
                modifier = Modifier.widthIn(max = 420.dp),
            ) {
                Text(
                    text = stringResource(R.string.restore_dialog_desc),
                    color = EsquisseColors.StationeryMuted,
                    fontSize = 13.sp,
                )
                OutlinedTextField(
                    value = passphrase,
                    onValueChange = { passphrase = it },
                    singleLine = true,
                    visualTransformation = PasswordVisualTransformation(),
                    keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Password),
                    label = { Text(stringResource(R.string.backup_passphrase_label)) },
                    modifier = Modifier.fillMaxWidth(),
                )
            }
        },
        confirmButton = {
            Button(
                enabled = passphrase.isNotEmpty(),
                onClick = {
                    val chars = passphrase.toCharArray()
                    passphrase = ""
                    onConfirm(chars)
                },
                colors = ButtonDefaults.buttonColors(
                    containerColor = EsquisseColors.StationeryInk,
                    contentColor = EsquisseColors.StationeryBg,
                ),
            ) {
                Text(stringResource(R.string.restore_action))
            }
        },
        dismissButton = {
            TextButton(
                onClick = {
                    passphrase = ""
                    onDismiss()
                },
            ) {
                Text(stringResource(R.string.action_cancel), color = EsquisseColors.StationeryMuted)
            }
        },
    )
}

@Composable
internal fun BackupProgressDialog(message: String) {
    AlertDialog(
        onDismissRequest = {},
        containerColor = EsquisseColors.StationeryBg,
        text = {
            Row(
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.spacedBy(16.dp),
            ) {
                CircularProgressIndicator(
                    color = EsquisseColors.StationeryAccentInk,
                    modifier = Modifier.size(28.dp),
                )
                Text(
                    text = message,
                    color = EsquisseColors.StationeryInk,
                    fontSize = 14.sp,
                )
            }
        },
        confirmButton = {},
    )
}

@Composable
internal fun BackupResultDialog(
    title: String,
    message: String,
    onDismiss: () -> Unit,
) {
    AlertDialog(
        onDismissRequest = onDismiss,
        containerColor = EsquisseColors.StationeryBg,
        title = {
            Text(
                text = title,
                color = EsquisseColors.StationeryInk,
                fontWeight = FontWeight.SemiBold,
            )
        },
        text = {
            Text(
                text = message,
                color = EsquisseColors.StationeryMuted,
                fontSize = 14.sp,
            )
        },
        confirmButton = {
            Button(
                onClick = onDismiss,
                colors = ButtonDefaults.buttonColors(
                    containerColor = EsquisseColors.StationeryInk,
                    contentColor = EsquisseColors.StationeryBg,
                ),
            ) {
                Text(stringResource(R.string.action_close))
            }
        },
    )
}

internal fun mapBackupErrorMessage(
    context: Context,
    error: Throwable,
    isRestore: Boolean,
): String = when (error) {
    is CarnetBackupException.TooLargeException -> {
        if (isRestore) {
            context.getString(R.string.backup_error_restore_too_large)
        } else {
            val mb = ceil(error.actualBytes / (1024.0 * 1024.0)).toInt().coerceAtLeast(36)
            context.getString(R.string.backup_error_too_large, mb)
        }
    }
    is CarnetBackupException.CarnetOpenOnCanvasException ->
        context.getString(R.string.backup_error_open_canvas)
    is CarnetBackupException.InvalidPassphraseFormatException ->
        context.getString(R.string.backup_passphrase_too_short)
    is CarnetBackupException.WrongPassphraseException ->
        context.getString(R.string.backup_error_wrong_passphrase)
    is CarnetBackupException.CorruptedArchiveException ->
        context.getString(R.string.backup_error_corrupted)
    is CarnetBackupException.IoFailureException ->
        context.getString(R.string.backup_error_io)
    else -> context.getString(
        if (isRestore) R.string.backup_error_corrupted else R.string.backup_error_io,
    )
}

internal fun sanitizePilmilFileName(title: String): String {
    val cleaned = title.trim()
        .replace(Regex("[\\\\/:*?\"<>|]"), "_")
        .trim('.')
    val base = cleaned.ifEmpty { "carnet" }
    return if (base.endsWith(".pilmil", ignoreCase = true)) base else "$base.pilmil"
}
