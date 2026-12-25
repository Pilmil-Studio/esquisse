package fr.pilmil.esquisse.ui

import androidx.compose.ui.semantics.heading
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import fr.pilmil.esquisse.BuildConfig
import fr.pilmil.esquisse.R

/** Fenêtre sobre affichant la version, les garanties hors ligne et les licences tierces. */
@Composable
fun AboutDialog(onDismiss: () -> Unit) {
    AlertDialog(
        onDismissRequest = onDismiss,
        containerColor = EsquisseColors.StationeryBg,
        title = {
            Text(
                text = stringResource(R.string.about_dialog_title),
                color = EsquisseColors.StationeryInk,
                fontWeight = FontWeight.SemiBold,
            )
        },
        text = {
            Column(
                verticalArrangement = Arrangement.spacedBy(10.dp),
                modifier = Modifier.verticalScroll(rememberScrollState()),
            ) {
                Text(
                    text = stringResource(R.string.about_version_fmt, BuildConfig.VERSION_NAME),
                    color = EsquisseColors.StationeryInk,
                    fontWeight = FontWeight.Medium,
                    fontSize = 13.sp,
                )
                Text(
                    text = stringResource(R.string.about_privacy_body),
                    color = EsquisseColors.StationeryInk,
                    fontSize = 13.sp,
                )
                Text(
                    text = stringResource(R.string.hardware_title),
                    color = EsquisseColors.StationeryInk,
                    fontWeight = FontWeight.SemiBold,
                    fontSize = 13.sp,
                    modifier = Modifier.semantics { heading() },
                )
                HardwareProfileBlock(labelColor = EsquisseColors.StationeryMuted, valueColor = EsquisseColors.StationeryInk)
                Text(
                    text = stringResource(R.string.about_licenses_title),
                    color = EsquisseColors.StationeryInk,
                    fontWeight = FontWeight.SemiBold,
                    fontSize = 13.sp,
                    modifier = Modifier.semantics { heading() },
                )
                Text(
                    text = stringResource(R.string.about_licenses_body),
                    color = EsquisseColors.StationeryMuted,
                    fontSize = 12.sp,
                )
            }
        },
        confirmButton = {
            TextButton(onClick = onDismiss) {
                Text(
                    text = stringResource(R.string.action_close),
                    color = EsquisseColors.StationeryInk,
                )
            }
        },
    )
}
