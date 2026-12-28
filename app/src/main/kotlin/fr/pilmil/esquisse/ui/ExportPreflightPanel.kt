package fr.pilmil.esquisse.ui

import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.selection.selectable
import androidx.compose.foundation.selection.selectableGroup
import androidx.compose.foundation.selection.toggleable
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.material3.minimumInteractiveComponentSize
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.res.pluralStringResource
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.heading
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.em
import androidx.compose.ui.unit.sp
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.export.ExportDimensions
import fr.pilmil.esquisse.export.ExportImpactKind
import fr.pilmil.esquisse.export.ExportNoticeCode
import fr.pilmil.esquisse.export.ExportPaperReport
import fr.pilmil.esquisse.export.ExportPreflight
import fr.pilmil.esquisse.export.ExportPreflightFormat
import fr.pilmil.esquisse.export.ExportPreflightItem
import fr.pilmil.esquisse.export.ExportPreflightReport
import fr.pilmil.esquisse.export.ExportTransparencyMode
import java.util.Locale
import kotlin.math.roundToInt

private val PREFLIGHT_SHAPE = RoundedCornerShape(4.dp)
private const val MAX_DISPLAYED_NAMES = 3
private const val LARGE_FONT_SCALE = 1.3f

/**
 * Panneau réutilisable de précontrôle d'export : affiche dimensions finales, gestion du fond papier / transparence
 * et bilan structurel (calques, groupes imbriqués, masques, calques cachés, modes de fusion).
 *
 * Compatible avec [EsquisseStudioTheme] (Atelier) et [EsquisseStationeryTheme] (Galerie).
 */
@OptIn(ExperimentalLayoutApi::class)
@Composable
fun ExportPreflightPanel(
    report: ExportPreflightReport,
    modifier: Modifier = Modifier,
    formats: List<ExportPreflightFormat> = emptyList(),
    onSelectFormat: ((ExportPreflightFormat) -> Unit)? = null,
    withPaper: Boolean = report.paper.includesPaperColor,
    onWithPaperChange: ((Boolean) -> Unit)? = null,
) {
    val colors = MaterialTheme.colorScheme
    val stacked = LocalDensity.current.fontScale > LARGE_FONT_SCALE

    Column(
        verticalArrangement = Arrangement.spacedBy(10.dp),
        modifier = modifier.fillMaxWidth(),
    ) {
        if (formats.isNotEmpty() && onSelectFormat != null) {
            PreflightSectionHeader(stringResource(R.string.ux_preflight_section_format))
            FlowRow(
                horizontalArrangement = Arrangement.spacedBy(6.dp),
                verticalArrangement = Arrangement.spacedBy(6.dp),
                modifier = Modifier.fillMaxWidth().selectableGroup(),
            ) {
                formats.forEach { candidate ->
                    FormatOptionButton(
                        format = candidate,
                        selected = candidate == report.format,
                        onClick = { onSelectFormat(candidate) },
                    )
                }
            }
            HorizontalDivider(thickness = 1.dp, color = colors.outlineVariant)
        }

        PreflightSectionHeader(stringResource(R.string.ux_preflight_section_output))

        PreflightKeyValueRow(
            label = stringResource(R.string.ux_preflight_label_dimensions),
            primaryMono = formatPrimaryDimensions(report.dimensions),
            secondaryDetail = formatSecondaryDimensions(report.dimensions),
            stacked = stacked,
        )

        HorizontalDivider(thickness = 1.dp, color = colors.outlineVariant)

        PreflightKeyValueRow(
            label = stringResource(R.string.ux_preflight_label_background),
            primaryMono = null,
            secondaryDetail = formatPaperDescription(report.paper),
            stacked = stacked,
        )

        if (report.paper.canTogglePaper && onWithPaperChange != null) {
            HorizontalDivider(thickness = 1.dp, color = colors.outlineVariant)
            PaperBackgroundToggleRow(
                checked = withPaper,
                onCheckedChange = onWithPaperChange,
            )
        }

        HorizontalDivider(thickness = 1.dp, color = colors.outlineVariant)

        Row(
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.SpaceBetween,
            modifier = Modifier.fillMaxWidth(),
        ) {
            PreflightSectionHeader(
                text = stringResource(R.string.ux_preflight_section_structure),
                modifier = Modifier.weight(1f),
            )
            Text(
                text = pluralStringResource(
                    R.plurals.ux_preflight_summary_layers,
                    report.structure.visibleLayerCount,
                    report.structure.visibleLayerCount,
                ),
                color = colors.onSurfaceVariant,
                fontFamily = FontFamily.Monospace,
                fontSize = 11.sp,
            )
        }

        if (report.items.isEmpty()) {
            Text(
                text = stringResource(R.string.ux_preflight_no_change),
                color = colors.onSurfaceVariant,
                fontFamily = FontFamily.SansSerif,
                fontSize = 13.sp,
            )
        } else {
            Column(modifier = Modifier.fillMaxWidth()) {
                report.items.forEachIndexed { index, item ->
                    if (index > 0) {
                        HorizontalDivider(thickness = 1.dp, color = colors.outlineVariant)
                    }
                    PreflightNoticeRow(item = item, stacked = stacked)
                }
            }
        }
    }
}

/**
 * Dialogue modal de précontrôle avant lancement d'un export.
 */
@Composable
fun ExportPreflightDialog(
    report: ExportPreflightReport,
    onConfirm: () -> Unit,
    onDismiss: () -> Unit,
    formats: List<ExportPreflightFormat> = emptyList(),
    onSelectFormat: ((ExportPreflightFormat) -> Unit)? = null,
    withPaper: Boolean = report.paper.includesPaperColor,
    onWithPaperChange: ((Boolean) -> Unit)? = null,
) {
    val colors = MaterialTheme.colorScheme
    AlertDialog(
        onDismissRequest = onDismiss,
        shape = PREFLIGHT_SHAPE,
        tonalElevation = 0.dp,
        containerColor = colors.surface,
        title = {
            Text(
                text = stringResource(R.string.ux_preflight_title),
                color = colors.onSurface,
                fontFamily = FontFamily.Serif,
                fontSize = 18.sp,
                fontWeight = FontWeight.SemiBold,
            )
        },
        text = {
            Column(modifier = Modifier.verticalScroll(rememberScrollState())) {
                ExportPreflightPanel(
                    report = report,
                    formats = formats,
                    onSelectFormat = onSelectFormat,
                    withPaper = withPaper,
                    onWithPaperChange = onWithPaperChange,
                )
            }
        },
        confirmButton = {
            Button(
                onClick = onConfirm,
                shape = PREFLIGHT_SHAPE,
                elevation = ButtonDefaults.buttonElevation(
                    defaultElevation = 0.dp,
                    pressedElevation = 0.dp,
                    focusedElevation = 0.dp,
                    hoveredElevation = 0.dp,
                    disabledElevation = 0.dp,
                ),
                colors = ButtonDefaults.buttonColors(
                    containerColor = colors.primary,
                    contentColor = colors.onPrimary,
                ),
                modifier = Modifier.minimumInteractiveComponentSize().heightIn(min = 48.dp),
            ) {
                Text(
                    text = stringResource(R.string.ux_preflight_action_export),
                    fontFamily = FontFamily.SansSerif,
                )
            }
        },
        dismissButton = {
            TextButton(
                onClick = onDismiss,
                shape = PREFLIGHT_SHAPE,
                modifier = Modifier.minimumInteractiveComponentSize().heightIn(min = 48.dp),
            ) {
                Text(
                    text = stringResource(R.string.ux_preflight_action_cancel),
                    color = colors.onSurface,
                    fontFamily = FontFamily.SansSerif,
                )
            }
        },
    )
}

@Composable
private fun PreflightSectionHeader(text: String, modifier: Modifier = Modifier) {
    Text(
        text = text.uppercase(Locale.getDefault()),
        color = MaterialTheme.colorScheme.onSurfaceVariant,
        fontFamily = FontFamily.Monospace,
        fontSize = 11.sp,
        letterSpacing = 0.08.em,
        modifier = modifier.semantics { heading() },
    )
}

@Composable
private fun FormatOptionButton(
    format: ExportPreflightFormat,
    selected: Boolean,
    onClick: () -> Unit,
) {
    val colors = MaterialTheme.colorScheme
    val borderColor = if (selected) colors.primary else colors.outlineVariant
    val borderWidth = if (selected) 1.5.dp else 1.dp
    val backgroundColor = if (selected) colors.secondaryContainer else colors.surface
    val textColor = if (selected) colors.primary else colors.onSurface

    Box(
        contentAlignment = Alignment.Center,
        modifier = Modifier
            .minimumInteractiveComponentSize()
            .heightIn(min = 48.dp)
            .clip(PREFLIGHT_SHAPE)
            .background(backgroundColor)
            .border(borderWidth, borderColor, PREFLIGHT_SHAPE)
            .selectable(selected = selected, role = Role.RadioButton, onClick = onClick)
            .padding(horizontal = 12.dp, vertical = 8.dp),
    ) {
        Text(
            text = format.name,
            color = textColor,
            fontFamily = FontFamily.Monospace,
            fontSize = 12.sp,
            fontWeight = if (selected) FontWeight.Bold else FontWeight.Normal,
        )
    }
}

@Composable
private fun PaperBackgroundToggleRow(
    checked: Boolean,
    onCheckedChange: (Boolean) -> Unit,
) {
    val colors = MaterialTheme.colorScheme
    Row(
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.SpaceBetween,
        modifier = Modifier
            .fillMaxWidth()
            .minimumInteractiveComponentSize()
            .heightIn(min = 48.dp)
            .toggleable(value = checked, role = Role.Switch, onValueChange = onCheckedChange)
            .padding(vertical = 4.dp),
    ) {
        Text(
            text = stringResource(R.string.ux_preflight_paper_toggle),
            color = colors.onSurface,
            fontFamily = FontFamily.SansSerif,
            fontSize = 13.sp,
            modifier = Modifier.weight(1f).padding(end = 8.dp),
        )
        Switch(
            checked = checked,
            onCheckedChange = null,
        )
    }
}

@Composable
private fun PreflightKeyValueRow(
    label: String,
    primaryMono: String?,
    secondaryDetail: String?,
    stacked: Boolean,
) {
    val colors = MaterialTheme.colorScheme
    if (stacked || primaryMono == null) {
        Column(
            verticalArrangement = Arrangement.spacedBy(2.dp),
            modifier = Modifier
                .fillMaxWidth()
                .padding(vertical = 2.dp)
                .semantics(mergeDescendants = true) {},
        ) {
            Text(
                text = label,
                color = colors.onSurfaceVariant,
                fontFamily = FontFamily.SansSerif,
                fontSize = 12.sp,
            )
            if (primaryMono != null) {
                Text(
                    text = primaryMono,
                    color = colors.onSurface,
                    fontFamily = FontFamily.Monospace,
                    fontSize = 13.sp,
                    fontWeight = FontWeight.Medium,
                )
            }
            if (!secondaryDetail.isNullOrBlank()) {
                Text(
                    text = secondaryDetail,
                    color = if (primaryMono == null) colors.onSurface else colors.onSurfaceVariant,
                    fontFamily = FontFamily.SansSerif,
                    fontSize = 13.sp,
                )
            }
        }
    } else {
        Column(
            verticalArrangement = Arrangement.spacedBy(2.dp),
            modifier = Modifier
                .fillMaxWidth()
                .padding(vertical = 2.dp)
                .semantics(mergeDescendants = true) {},
        ) {
            Row(
                horizontalArrangement = Arrangement.SpaceBetween,
                modifier = Modifier.fillMaxWidth(),
            ) {
                Text(
                    text = label,
                    color = colors.onSurfaceVariant,
                    fontFamily = FontFamily.SansSerif,
                    fontSize = 13.sp,
                    modifier = Modifier.weight(1f).padding(end = 8.dp).alignByBaseline(),
                )
                Text(
                    text = primaryMono,
                    color = colors.onSurface,
                    fontFamily = FontFamily.Monospace,
                    fontSize = 13.sp,
                    fontWeight = FontWeight.Medium,
                    modifier = Modifier.alignByBaseline(),
                )
            }
            if (!secondaryDetail.isNullOrBlank()) {
                Text(
                    text = secondaryDetail,
                    color = colors.onSurfaceVariant,
                    fontFamily = FontFamily.SansSerif,
                    fontSize = 12.sp,
                )
            }
        }
    }
}

@Composable
private fun PreflightNoticeRow(item: ExportPreflightItem, stacked: Boolean) {
    val colors = MaterialTheme.colorScheme
    val tagText = when (item.impact) {
        ExportImpactKind.LIMITED -> stringResource(R.string.ux_preflight_impact_limited)
        ExportImpactKind.FLATTENED -> stringResource(R.string.ux_preflight_impact_flattened)
        ExportImpactKind.PRESERVED -> stringResource(R.string.ux_preflight_impact_preserved)
    }.uppercase(Locale.getDefault())

    val tagColor = when (item.impact) {
        ExportImpactKind.LIMITED -> colors.error
        ExportImpactKind.FLATTENED -> colors.onSurface
        ExportImpactKind.PRESERVED -> colors.onSurfaceVariant
    }

    val message = formatNoticeMessage(item)
    val namesLine = formatNodeNames(item.nodeNames)

    Column(
        verticalArrangement = Arrangement.spacedBy(2.dp),
        modifier = Modifier
            .fillMaxWidth()
            .padding(vertical = 8.dp)
            .semantics(mergeDescendants = true) {},
    ) {
        if (stacked) {
            Text(
                text = tagText,
                color = tagColor,
                fontFamily = FontFamily.Monospace,
                fontSize = 11.sp,
                letterSpacing = 0.08.em,
                fontWeight = FontWeight.SemiBold,
            )
            Text(
                text = message,
                color = colors.onSurface,
                fontFamily = FontFamily.SansSerif,
                fontSize = 13.sp,
            )
        } else {
            Row(
                verticalAlignment = Alignment.Top,
                horizontalArrangement = Arrangement.spacedBy(10.dp),
                modifier = Modifier.fillMaxWidth(),
            ) {
                Text(
                    text = tagText,
                    color = tagColor,
                    fontFamily = FontFamily.Monospace,
                    fontSize = 11.sp,
                    letterSpacing = 0.08.em,
                    fontWeight = FontWeight.SemiBold,
                    modifier = Modifier.padding(top = 2.dp),
                )
                Text(
                    text = message,
                    color = colors.onSurface,
                    fontFamily = FontFamily.SansSerif,
                    fontSize = 13.sp,
                    modifier = Modifier.weight(1f),
                )
            }
        }
        if (namesLine != null) {
            Text(
                text = namesLine,
                color = colors.onSurfaceVariant,
                fontFamily = FontFamily.SansSerif,
                fontSize = 12.sp,
            )
        }
    }
}

@Composable
private fun formatPrimaryDimensions(dimensions: ExportDimensions): String {
    val pageW = dimensions.pageWidthPt
    val pageH = dimensions.pageHeightPt
    return if (pageW != null && pageH != null) {
        stringResource(R.string.ux_preflight_dim_pdf_pt, dimensions.widthPx, dimensions.heightPx, pageW, pageH)
    } else {
        stringResource(R.string.ux_preflight_dim_px, dimensions.widthPx, dimensions.heightPx)
    }
}

@Composable
private fun formatSecondaryDimensions(dimensions: ExportDimensions): String? {
    val parts = ArrayList<String>(3)
    if (dimensions.pageCount > 1) {
        parts.add(pluralStringResource(R.plurals.ux_preflight_pages, dimensions.pageCount, dimensions.pageCount))
    }
    dimensions.physicalPaper?.let { paper ->
        parts.add(
            stringResource(
                R.string.ux_preflight_dim_print,
                paper.widthMm.roundToInt(),
                paper.heightMm.roundToInt(),
                paper.dpi,
            ),
        )
    }
    if (dimensions.isRescaled) {
        parts.add(
            stringResource(
                R.string.ux_preflight_dim_rescaled,
                dimensions.canvasWidthPx,
                dimensions.canvasHeightPx,
            ),
        )
    }
    return parts.takeIf { it.isNotEmpty() }?.joinToString(" · ")
}

@Composable
private fun formatPaperDescription(paper: ExportPaperReport): String {
    val hex = formatRgbHex(paper.paperColorArgb)
    return when (paper.mode) {
        ExportTransparencyMode.OPAQUE_PAPER -> if (paper.includesPaperGrain) {
            stringResource(R.string.ux_preflight_paper_opaque_grain, hex)
        } else {
            stringResource(R.string.ux_preflight_paper_opaque_smooth, hex)
        }

        ExportTransparencyMode.TRANSPARENT_CANVAS ->
            stringResource(R.string.ux_preflight_paper_transparent)

        ExportTransparencyMode.LAYER_ALPHA_PAPER_PREVIEW_ONLY ->
            stringResource(R.string.ux_preflight_paper_psd)

        ExportTransparencyMode.LAYER_ALPHA_ESQUISSE_METADATA ->
            stringResource(R.string.ux_preflight_paper_ora, hex)

        ExportTransparencyMode.PAPER_FILL_NO_GRAIN ->
            stringResource(R.string.ux_preflight_paper_svg_fill, hex)
    }
}

@Composable
private fun formatNoticeMessage(item: ExportPreflightItem): String {
    val n = item.count
    return when (item.code) {
        ExportNoticeCode.ALL_LAYERS_FLATTENED ->
            pluralStringResource(R.plurals.ux_preflight_all_layers_flattened, n, n)

        ExportNoticeCode.VECTOR_LAYERS_RASTERIZED ->
            pluralStringResource(R.plurals.ux_preflight_vector_rasterized, n, n)

        ExportNoticeCode.MASKS_PRESERVED ->
            pluralStringResource(R.plurals.ux_preflight_masks_preserved, n, n)

        ExportNoticeCode.MASKS_FLATTENED_IN_IMAGE ->
            pluralStringResource(R.plurals.ux_preflight_masks_flattened, n, n)

        ExportNoticeCode.MASKS_BAKED_INTO_LAYERS ->
            pluralStringResource(R.plurals.ux_preflight_masks_baked_ora, n, n)

        ExportNoticeCode.MASKS_RASTERIZED_IN_SVG ->
            pluralStringResource(R.plurals.ux_preflight_masks_rasterized_svg, n, n)

        ExportNoticeCode.GROUP_MASKS_DROPPED_IN_SVG ->
            pluralStringResource(R.plurals.ux_preflight_group_masks_dropped_svg, n, n)

        ExportNoticeCode.DISABLED_MASKS_DROPPED ->
            pluralStringResource(R.plurals.ux_preflight_disabled_masks_dropped, n, n)

        ExportNoticeCode.CLIPPING_MASKS_BAKED ->
            pluralStringResource(R.plurals.ux_preflight_clipping_baked, n, n)

        ExportNoticeCode.GROUPS_PRESERVED ->
            pluralStringResource(R.plurals.ux_preflight_groups_preserved, n, n, item.maxDepth)

        ExportNoticeCode.GROUPS_FLATTENED ->
            pluralStringResource(R.plurals.ux_preflight_groups_flattened, n, n, item.maxDepth)

        ExportNoticeCode.PASS_THROUGH_OPACITY_ORA ->
            pluralStringResource(R.plurals.ux_preflight_pass_through_ora, n, n)

        ExportNoticeCode.GROUPS_EXCEED_SVG_DEPTH ->
            pluralStringResource(
                R.plurals.ux_preflight_svg_depth_exceeded,
                n,
                n,
                ExportPreflight.MAX_SVG_NESTING_DEPTH,
            )

        ExportNoticeCode.HIDDEN_NODES_OMITTED ->
            pluralStringResource(R.plurals.ux_preflight_hidden_omitted, n, n)

        ExportNoticeCode.HIDDEN_NODES_INCLUDED ->
            pluralStringResource(R.plurals.ux_preflight_hidden_included, n, n)

        ExportNoticeCode.BLEND_MODES_PRESERVED ->
            pluralStringResource(R.plurals.ux_preflight_blends_preserved, n, n)

        ExportNoticeCode.BLEND_MODES_FLATTENED ->
            pluralStringResource(R.plurals.ux_preflight_blends_flattened, n, n)

        ExportNoticeCode.BLEND_MODES_WITHOUT_PAPER ->
            pluralStringResource(R.plurals.ux_preflight_blends_no_paper, n, n)

        ExportNoticeCode.BLEND_ADD_UNSUPPORTED_IN_SVG ->
            pluralStringResource(R.plurals.ux_preflight_blend_add_svg, n, n)
    }
}

@Composable
private fun formatNodeNames(names: List<String>): String? {
    if (names.isEmpty()) return null
    val shown = names.take(MAX_DISPLAYED_NAMES).joinToString(", ")
    val extra = names.size - MAX_DISPLAYED_NAMES
    return if (extra > 0) {
        stringResource(R.string.ux_preflight_names_more, shown, extra)
    } else {
        shown
    }
}

private fun formatRgbHex(argb: Int): String =
    String.format(Locale.ROOT, "#%06X", argb and 0xFFFFFF)
