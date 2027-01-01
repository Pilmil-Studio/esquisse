package fr.pilmil.esquisse.ui

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalClipboardManager
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.heading
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.AnnotatedString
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
                FeedbackActions()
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
                val context = LocalContext.current
                val clipboard = LocalClipboardManager.current
                val summary = rememberHardwareSummary()
                val profileLabel = stringResource(deviceClassLabel(summary.deviceClass))
                var copied by remember { mutableStateOf(false) }
                OutlinedButton(
                    onClick = {
                        val report = DiagnosticReport.collect(
                            context = context,
                            appVersion = BuildConfig.VERSION_NAME,
                            versionCode = BuildConfig.VERSION_CODE,
                            deviceClassLabel = profileLabel,
                            summary = summary,
                        )
                        clipboard.setText(AnnotatedString(report))
                        copied = true
                    },
                    modifier = Modifier.heightIn(min = 48.dp),
                ) {
                    Text(
                        text = stringResource(
                            if (copied) R.string.about_diagnostics_copied else R.string.about_copy_diagnostics,
                        ),
                        color = EsquisseColors.StationeryInk,
                        fontSize = 13.sp,
                    )
                }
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
