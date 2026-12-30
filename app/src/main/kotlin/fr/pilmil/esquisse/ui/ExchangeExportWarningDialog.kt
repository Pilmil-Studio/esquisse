package fr.pilmil.esquisse.ui

import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.heading
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.em
import androidx.compose.ui.unit.sp
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.atelier.ExportFormat
import fr.pilmil.esquisse.export.ExchangeExportAuditReport
import fr.pilmil.esquisse.export.ExchangeExportIssue
import fr.pilmil.esquisse.export.ExchangeIssueCode
import fr.pilmil.esquisse.export.ExchangeIssueKind

private val AUDIT_SHAPE = RoundedCornerShape(4.dp)
private const val MAX_LISTED_NAMES = 4

/**
 * Dialogue d'avertissement pré-export PSD/ORA listant explicitement les calques, masques, groupes
 * ou modes de fusion aplatis, perdus ou adaptés avant toute écriture sur disque.
 */
@Composable
fun ExchangeExportWarningDialog(
    report: ExchangeExportAuditReport,
    onDismiss: () -> Unit,
    onProceed: () -> Unit,
) {
    val colors = MaterialTheme.colorScheme
    val titleRes = if (report.format == ExportFormat.PSD) {
        R.string.export_audit_title_psd
    } else {
        R.string.export_audit_title_ora
    }

    AlertDialog(
        onDismissRequest = onDismiss,
        shape = AUDIT_SHAPE,
        tonalElevation = 0.dp,
        containerColor = colors.surface,
        title = {
            Text(
                text = stringResource(titleRes),
                color = colors.onSurface,
                fontFamily = FontFamily.Serif,
                fontSize = 18.sp,
                fontWeight = FontWeight.SemiBold,
                modifier = Modifier.semantics { heading() },
            )
        },
        text = {
            Column(
                modifier = Modifier.fillMaxWidth().heightIn(max = 420.dp).verticalScroll(rememberScrollState()),
            ) {
                Text(
                    text = stringResource(R.string.export_audit_intro),
                    color = colors.onSurfaceVariant,
                    fontSize = 13.sp,
                    modifier = Modifier.padding(bottom = 8.dp),
                )
                HorizontalDivider(thickness = 1.dp, color = colors.outlineVariant)
                report.issues.forEach { item ->
                    ExchangeAuditRow(item)
                    HorizontalDivider(thickness = 1.dp, color = colors.outlineVariant)
                }
            }
        },
        dismissButton = {
            TextButton(
                onClick = onDismiss,
                shape = AUDIT_SHAPE,
                modifier = Modifier.heightIn(min = 48.dp),
            ) {
                Text(stringResource(R.string.action_cancel), color = colors.onSurface)
            }
        },
        confirmButton = {
            Button(
                onClick = onProceed,
                shape = AUDIT_SHAPE,
                elevation = ButtonDefaults.buttonElevation(0.dp, 0.dp, 0.dp, 0.dp, 0.dp),
                colors = ButtonDefaults.buttonColors(
                    containerColor = colors.primary,
                    contentColor = colors.onPrimary,
                ),
                modifier = Modifier.heightIn(min = 48.dp),
            ) {
                Text(stringResource(R.string.export_audit_proceed))
            }
        },
    )
}

@Composable
private fun ExchangeAuditRow(item: ExchangeExportIssue) {
    val colors = MaterialTheme.colorScheme
    val (badgeRes, badgeColor) = when (item.kind) {
        ExchangeIssueKind.FLATTENED -> R.string.export_audit_badge_flattened to colors.primary
        ExchangeIssueKind.LOST -> R.string.export_audit_badge_lost to colors.error
        ExchangeIssueKind.ADAPTED -> R.string.export_audit_badge_adapted to colors.onSurfaceVariant
    }
    Column(
        verticalArrangement = Arrangement.spacedBy(4.dp),
        modifier = Modifier.fillMaxWidth().padding(vertical = 8.dp),
    ) {
        Box(
            modifier = Modifier
                .border(1.dp, badgeColor, AUDIT_SHAPE)
                .background(colors.surfaceVariant)
                .padding(horizontal = 6.dp, vertical = 2.dp),
        ) {
            Text(
                text = stringResource(badgeRes),
                color = badgeColor,
                fontFamily = FontFamily.Monospace,
                fontSize = 11.sp,
                letterSpacing = 0.08.em,
                fontWeight = FontWeight.SemiBold,
            )
        }
        Text(
            text = stringResource(auditMessageRes(item.code), item.count),
            color = colors.onSurface,
            fontSize = 13.sp,
            modifier = Modifier.fillMaxWidth(),
        )
        if (item.names.isNotEmpty()) {
            val shown = item.names.take(MAX_LISTED_NAMES)
            val more = item.names.size - shown.size
            val namesLine = if (more > 0) "${shown.joinToString(", ")} (+$more)" else shown.joinToString(", ")
            Text(
                text = namesLine,
                color = colors.onSurfaceVariant,
                fontFamily = FontFamily.Monospace,
                fontSize = 11.sp,
            )
        }
    }
}

private fun auditMessageRes(code: ExchangeIssueCode): Int = when (code) {
    ExchangeIssueCode.VECTOR_RASTERIZED -> R.string.export_audit_vectors
    ExchangeIssueCode.ADJUSTMENT_LOST -> R.string.export_audit_adjustments
    ExchangeIssueCode.TEXT_RASTERIZED -> R.string.export_audit_texts
    ExchangeIssueCode.LINKED_FLATTENED -> R.string.export_audit_linked
    ExchangeIssueCode.ORA_LAYER_MASKS_BAKED -> R.string.export_audit_ora_masks
    ExchangeIssueCode.ORA_GROUP_MASKS_APPLIED -> R.string.export_audit_ora_group_masks
    ExchangeIssueCode.PSD_PROJECTED_MASKS_BAKED -> R.string.export_audit_psd_projected_masks
    ExchangeIssueCode.CLIPPING_BAKED -> R.string.export_audit_clipping
    ExchangeIssueCode.DISABLED_MASKS_LOST -> R.string.export_audit_disabled_masks
    ExchangeIssueCode.ORA_PASSTHROUGH_OPACITY -> R.string.export_audit_ora_passthrough
    ExchangeIssueCode.ORA_BLEND_ADD_VARIABLE -> R.string.export_audit_blend_add_ora
    ExchangeIssueCode.PSD_BLEND_ADD_MAPPED -> R.string.export_audit_blend_add_psd
    ExchangeIssueCode.BLEND_FALLBACK_NORMAL -> R.string.export_audit_blend_fallback
}
